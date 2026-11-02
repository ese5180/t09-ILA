#!/usr/bin/env python3
"""Minimal signed BLE-FOTA build helper. Never flashes or changes chip eFuses."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import struct

ROOT = Path(__file__).resolve().parents[1]
ZEPHYR = Path(os.environ.get("ZEPHYR_BASE", Path.home() / "zephyrproject/zephyr")).resolve()
WS = ZEPHYR.parent
PYTHON = WS / ".venv/bin/python"
WEST = WS / ".venv/bin/west"
IMGTOOL = WS / "bootloader/mcuboot/scripts/imgtool.py"
KEY = ROOT / ".keys/lablens-signing.pem"

def run(*args, check=True):
    env = os.environ.copy()
    env["ZEPHYR_BASE"] = str(ZEPHYR)
    env["PATH"] = str(PYTHON.parent) + os.pathsep + env["PATH"]
    return subprocess.run([str(x) for x in args], cwd=ROOT.parent, env=env, check=check)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["keygen", "build", "verify"])
    parser.add_argument("--version", type=int, choices=[1, 2], default=1)
    args = parser.parse_args()
    image = ROOT / f"build-fota-v{args.version}/wireless-demo/zephyr/zephyr.signed.bin"
    if args.action == "keygen":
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
        run(WEST, "build", "--sysbuild", "-b", "xiao_esp32s3/esp32s3/procpu/sense",
            "-d", ROOT / f"build-fota-v{args.version}", ROOT, "--",
            f'-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE="{KEY}"',
            f"-DEXTRA_CONF_FILE={ROOT / f'version-{args.version}.conf'}")
    else:
        run(PYTHON, IMGTOOL, "verify", "-k", KEY, image)
        if args.version == 2:
            artifacts = ROOT / "artifacts"
            artifacts.mkdir(exist_ok=True)
            data = image.read_bytes()
            (artifacts / "lablens-v2-signed.bin").write_bytes(data)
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
            invalid = artifacts / "lablens-v2-INVALID-SIGNATURE.bin"
            invalid.write_bytes(damaged)
            if run(PYTHON, IMGTOOL, "verify", "-k", KEY, invalid, check=False).returncode == 0:
                sys.exit("ERROR: invalid signature was accepted.")
            print("PASS: valid v2 accepted; altered signature rejected locally.")
            print("Phone files prepared in wireless-demo/artifacts (Git-ignored).")

if __name__ == "__main__":
    main()
