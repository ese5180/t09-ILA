"""Generate ignored Zephyr receiver settings. Provision Wi-Fi via the USB shell."""
import argparse
import getpass
import json
import os
import re
from pathlib import Path
from urllib.parse import urlsplit


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", required=True, help="Bare receiver origin, e.g. https://192.168.1.100:8443")
    parser.add_argument("--ca", type=Path)
    parser.add_argument("--allow-insecure-http", action="store_true")
    parser.add_argument("--fps", type=int, default=2, choices=range(1, 6))
    parser.add_argument("--version", default="3.0.0+0", help="Signed sensing firmware version")
    args = parser.parse_args()
    if not re.fullmatch(r"\d+\.\d+\.\d+\+\d+", args.version):
        parser.error("Version must use MAJOR.MINOR.PATCH+BUILD")
    url = urlsplit(args.url)
    if (url.path or url.query or url.fragment or url.username or url.password or
            not url.hostname or not re.fullmatch(r"[A-Za-z0-9.-]{1,253}", url.hostname)):
        parser.error("Use an IPv4/DNS origin without a trailing slash")
    try:
        port = url.port if url.port is not None else (443 if url.scheme == "https" else 80)
        if not 1 <= port <= 65535:
            parser.error("Port must be 1..65535")
    except ValueError as exc:
        parser.error(str(exc))
    ca = ""
    if url.scheme == "https":
        if not args.ca:
            parser.error("HTTPS requires --ca")
        ca = args.ca.read_text(encoding="ascii")
        if "BEGIN CERTIFICATE" not in ca:
            parser.error("Expected a PEM certificate")
    elif url.scheme != "http" or not args.allow_insecure_http:
        parser.error("HTTP requires explicit --allow-insecure-http")
    token = os.environ.get("LABLENS_TOKEN") or getpass.getpass("Receiver LABLENS_TOKEN: ")
    if not 32 <= len(token) <= 200 or not all(32 < ord(c) < 127 for c in token):
        parser.error("Token must be 32..200 printable non-space ASCII characters")
    root = Path(__file__).resolve().parents[1]
    settings = (
        f"CONFIG_LABLENS_RECEIVER_HOST={json.dumps(url.hostname)}\n"
        f"CONFIG_LABLENS_RECEIVER_PORT={port}\n"
        f"CONFIG_LABLENS_RECEIVER_TOKEN={json.dumps(token)}\n"
        f"CONFIG_LABLENS_RECEIVER_TLS={'y' if url.scheme == 'https' else 'n'}\n"
        f"CONFIG_LABLENS_ALLOW_HTTP={'y' if url.scheme == 'http' else 'n'}\n"
        f"CONFIG_LABLENS_CAMERA_FPS={args.fps}\n"
        f"CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION={json.dumps(args.version)}\n"
    )
    (root / "sensing.local.conf").write_text(settings, encoding="utf-8")
    (root / "src" / "receiver_ca.local.h").write_text(
        "#pragma once\nstatic const char receiver_ca[] = " + json.dumps(ca) + ";\n", encoding="utf-8")
    print("Wrote ignored sensing.local.conf and src/receiver_ca.local.h; keep build artifacts private.")


if __name__ == "__main__":
    main()
