"""Publish and retrieve the signed LabLens application using Memfault Releases."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

import requests
ROOT = Path(__file__).resolve().parents[1]
PYTHON = Path(sys.executable)
KEY = ROOT / ".keys/lablens-signing.pem"
IMGTOOL = Path(os.environ["ZEPHYR_BASE"]).parent / "bootloader/mcuboot/scripts/imgtool.py"

ARTIFACTS = ROOT / "artifacts"
CLI = Path(sys.executable).with_name("memfault.exe" if os.name == "nt" else "memfault")
LOCAL = ROOT / ".keys/memfault-local.json"


def settings():
    local = json.loads(LOCAL.read_text()) if LOCAL.exists() else {}
    return {**local, **os.environ}


def verify(image):
    subprocess.run([str(PYTHON), str(IMGTOOL), "verify", "-k", str(KEY), str(image)], check=True)
    with image.open("rb") as stream:
        header = stream.read(32)
    major, minor, patch, build = struct.unpack_from("<BBHI", header, 20)
    return f"{major}.{minor}.{patch}+{build}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    upload = commands.add_parser("upload")
    upload.add_argument("image", type=Path)
    lookup = commands.add_parser("fetch")
    lookup.add_argument("serial")
    lookup.add_argument("current_version")
    args = parser.parse_args()
    env = settings()
    if args.action == "upload":
        version = verify(args.image)
        subprocess.run([str(CLI), "upload-ota-payload", "--hardware-version", "mp",
                        "--software-type", "zephyr-fw", "--software-version", version,
                        str(args.image)], env=env, check=True)
        return
    params = dict(hardware_version="mp", software_type="zephyr-fw",
                  current_version=args.current_version, device_serial=args.serial)
    response = requests.get("https://device.memfault.com/api/v0/releases/latest",
        params=params, headers={"Memfault-Project-Key": env["MEMFAULT_PROJECT_KEY"]},
        timeout=30, allow_redirects=False)
    if response.status_code == 204:
        print("No update available:", response.headers.get("memfault-reason", "204"))
        return
    response.raise_for_status()
    release = response.json()
    candidates = [item for item in release["artifacts"] if item["type"] == "firmware"
                  and item["hardware_version"] == params["hardware_version"]
                  and item["software_type_name"] == params["software_type"]]
    if len(candidates) != 1:
        raise ValueError("Expected one full firmware payload for the XIAO")
    artifact = candidates[0]
    url = artifact["url"]
    if response.status_code != 200 or urlsplit(url).scheme != "https":
        raise ValueError("Expected an HTTPS payload URL from Memfault")
    ARTIFACTS.mkdir(exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=ARTIFACTS, delete=False) as output:
        temp = Path(output.name)
    try:
        with requests.get(url, stream=True, timeout=60) as payload:
            payload.raise_for_status()
            with temp.open("wb") as output:
                for chunk in payload.iter_content(65536):
                    output.write(chunk)
        if hashlib.sha256(temp.read_bytes()).hexdigest() != artifact["sha256"]:
            raise ValueError("Downloaded payload does not match the release SHA-256")
        version = verify(temp)
        if version != release["version"] or version != artifact["version"]:
            raise ValueError(f"Signed image {version} differs from release {release['version']}")
        dest = ARTIFACTS / f"memfault-{version}.signed.bin"
        temp.replace(dest)
        print("Verified update:", dest)
    finally:
        temp.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
