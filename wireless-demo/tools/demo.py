#!/usr/bin/env python3
"""Signed BLE-FOTA build and explicit USB flash helper (no eFuse changes)."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import re
import struct
import json

ROOT = Path(__file__).resolve().parents[1]
ZEPHYR = Path(os.environ.get("ZEPHYR_BASE", Path.home() / "zephyrproject/zephyr")).resolve()
WS = ZEPHYR.parent
PYTHON = WS / (".venv/Scripts/python.exe" if os.name == "nt" else ".venv/bin/python")
IMGTOOL = WS / "bootloader/mcuboot/scripts/imgtool.py"
KEY = ROOT / ".keys/lablens-signing.pem"

def run(*args, check=True):
    env = os.environ.copy()
    env["ZEPHYR_BASE"] = str(ZEPHYR)
    env["PATH"] = str(PYTHON.parent) + os.pathsep + env["PATH"]
    return subprocess.run([str(x) for x in args], cwd=ROOT.parent, env=env, check=check)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["keygen", "build", "verify", "flash", "ports", "monitor"])
    parser.add_argument("--version", help="Firmware version, e.g. 1.0.1 (default: firmware-version.txt)")
    parser.add_argument("--port", help="Explicit USB serial port, e.g. COM8 or /dev/cu.usbmodem1101")
    parser.add_argument("--pristine", action="store_true", help="Recreate only this version's build directory")
    args = parser.parse_args()
    if not PYTHON.is_file():
        sys.exit(f"Workspace Python not found: {PYTHON}. Set ZEPHYR_BASE to your workspace's zephyr directory.")
    if args.action in ("flash", "monitor") and not args.port:
        parser.error("--port is required; use the ports action to identify your board")
    version = args.version or (ROOT / "firmware-version.txt").read_text().strip()
    if version.isdecimal():  # Preserve the original major-version shorthand.
        version += ".0.0"
    if not re.fullmatch(r"(?:0|[1-9][0-9]*)(?:[.](?:0|[1-9][0-9]*)){2}", version):
        parser.error("expected a version such as 1.0.1")
    build_dir = ROOT / f"build-fota-v{version}"
    image = build_dir / "wireless-demo/zephyr/zephyr.signed.bin"
    if args.action in ("verify", "flash") and image.is_file():
        with image.open("rb") as signed:
            header = signed.read(28)
        if len(header) < 28 or struct.unpack_from("<BBHI", header, 20) != (
            *map(int, version.split(".")), 0
        ):
            sys.exit(f"Signed image does not contain the requested version {version}+0.")
    if args.action == "ports":
        run(PYTHON, "-m", "serial.tools.list_ports", "-v")
    elif args.action == "monitor":
        run(PYTHON, "-m", "serial.tools.miniterm", args.port, "115200")
    elif args.action == "flash":
        if not image.is_file() or not (build_dir / "domains.yaml").is_file():
            sys.exit("Build and verify this version first; the complete sysbuild output is required.")
        run(PYTHON, IMGTOOL, "verify", "-k", KEY, image)
        run(PYTHON, "-m", "west", "flash", "-d", build_dir, "--no-rebuild",
            "--esp-device", args.port)
    elif args.action == "keygen":
        if KEY.exists():
            print("Existing signing key retained; not overwritten.")
            return
        KEY.parent.mkdir(mode=0o700, exist_ok=True)
        previous = os.umask(0o077)
        try:
            run(PYTHON, IMGTOOL, "keygen", "-k", KEY, "-t", "ecdsa-p256")
            KEY.chmod(0o600)
        finally:
            os.umask(previous)
        print("Generated local signing key. Back it up privately; never commit it.")
    elif args.action == "build":
        if not KEY.is_file():
            sys.exit("Run keygen first; preserve the key for your installed bootloader.")
        pristine = ["--pristine=always"] if args.pristine else []
        run(PYTHON, "-m", "west", "build", "--sysbuild", *pristine,
            "-b", "xiao_esp32s3/esp32s3/procpu/sense", "-d", build_dir, ROOT, "--",
            f'-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE="{KEY.as_posix()}"',
            f"-DLABLENS_VERSION={version}")
    else:
        run(PYTHON, IMGTOOL, "verify", "-k", KEY, image)
        artifacts = ROOT / "artifacts"
        artifacts.mkdir(exist_ok=True)
        bootloader = build_dir / "mcuboot/zephyr/zephyr.bin"
        report = {
            "board": "xiao_esp32s3/esp32s3/procpu/sense",
            "version": version + "+0",
            "bootloader_bytes": bootloader.stat().st_size,
            "signed_application_bytes": image.stat().st_size,
            "signature_verified_locally": True,
            "hardware_tests": "Not established by this command",
        }
        for name, path in (("zephyr", ZEPHYR), ("mcuboot", IMGTOOL.parents[1])):
            result = subprocess.run(["git", "-C", str(path), "rev-parse", "HEAD"],
                                    capture_output=True, text=True)
            report[f"{name}_revision"] = result.stdout.strip() if result.returncode == 0 else "unknown"
        (artifacts / f"build-v{version}.json").write_text(json.dumps(report, indent=2) + "\n")
        print(json.dumps(report, indent=2))
        data = image.read_bytes()
        (artifacts / f"lablens-v{version}-signed.bin").write_bytes(data)
        # Change only the ECDSA signature TLV, retaining a valid image hash.
        header_size, protected_size, body_size = struct.unpack_from("<HHI", data, 8)
        offset = header_size + body_size + protected_size
        magic, total = struct.unpack_from("<HH", data, offset)
        if magic != 0x6907:
            sys.exit("Unexpected image format; no negative fixture generated.")
        end = offset + total
        offset += 4
        damaged = bytearray(data)
        while offset < end:
            kind, unused, length = struct.unpack_from("<BBH", data, offset)
            if kind == 0x22:  # MCUboot ECDSA-P256 signature TLV.
                damaged[offset + 4 + length - 1] ^= 1
                break
            offset += 4 + length
        else:
            sys.exit("ECDSA signature not found.")
        invalid = artifacts / f"lablens-v{version}-INVALID-SIGNATURE.bin"
        invalid.write_bytes(damaged)
        if run(PYTHON, IMGTOOL, "verify", "-k", KEY, invalid, check=False).returncode == 0:
            sys.exit("ERROR: invalid signature was accepted.")
        print(f"PASS: valid {version} accepted; altered signature rejected locally.")
        print("Phone files prepared in wireless-demo/artifacts (Git-ignored).")

if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as exc:
        sys.exit(exc.returncode)
