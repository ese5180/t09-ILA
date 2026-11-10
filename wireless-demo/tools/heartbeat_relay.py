"""Periodically forward version-tagged Memfault heartbeats through a XIAO USB port."""
import argparse
from contextlib import ExitStack
import re
import subprocess
import time

import serial
import requests
from releases import ARTIFACTS, CLI, settings

CHUNK = re.compile(rb"MC:[A-Za-z0-9+/=]+:")


def device_info(port):
    port.reset_input_buffer()
    port.write(b"\rmflt get_device_info\r")
    response = bytearray()
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        response.extend(port.read(port.in_waiting or 1))
        clean = re.sub(rb"\x1b\[[0-?]*[ -/]*[@-~]", b"", response)
        sn = re.search(rb"S/N: ([-\w]+)\s", clean)
        version = re.search(rb"SW version: ([^\s]+)\s", clean)
        if sn and version:
            return sn[1].decode(), version[1].decode()
    raise SystemExit("Device info timed out. Open the diagnostic firmware shell and check mflt get_device_info.")


def export(port, directory):
    port.reset_input_buffer()
    port.write(b"mflt export\r")
    batch = directory / f"{time.time_ns()}.txt"
    # Store each complete SDK chunk before posting. Allow long crash exports.
    quiet_until = time.monotonic() + 3
    with ExitStack() as files:
        output = None
        while time.monotonic() < quiet_until:
            line = port.readline()
            for chunk in CHUNK.findall(line):
                if output is None:
                    output = files.enter_context(batch.open("xb"))
                output.write(chunk + b"\n")
                output.flush()
                quiet_until = time.monotonic() + 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--cycles", type=int, help="Stop after this many polls (default: continuous)")
    args = parser.parse_args()
    if args.cycles is not None and args.cycles < 1:
        parser.error("--cycles must be positive")
    env = settings()
    env["PYTHONIOENCODING"] = "utf-8"
    if not env.get("MEMFAULT_PROJECT_KEY"):
        parser.error("Set MEMFAULT_PROJECT_KEY before starting the relay")
    with serial.Serial(args.port, 115200, timeout=.3) as port:
        time.sleep(2)
        cycle = 0
        while args.cycles is None or cycle < args.cycles:
            start = time.monotonic()
            sn, version = device_info(port)
            # Memfault records this device-reported version even when symbols
            # for compressed heartbeat metrics are unavailable.
            try:
                response = requests.get("https://device.memfault.com/api/v0/releases/latest/url",
                    params=dict(device_serial=sn, current_version=version,
                                hardware_version="mp", software_type="zephyr-fw"),
                    headers={"Memfault-Project-Key": env["MEMFAULT_PROJECT_KEY"]},
                    timeout=15, allow_redirects=False)
                if response.status_code not in (200, 204):
                    raise requests.RequestException(f"HTTP {response.status_code}")
                print(f"Reported {sn} firmware {version} to Memfault", flush=True)
            except requests.RequestException as error:
                print(f"Version check failed: {error}; retrying next poll.", flush=True)
            directory = ARTIFACTS / "pending-heartbeats" / sn
            directory.mkdir(parents=True, exist_ok=True)
            export(port, directory)
            for batch in sorted(directory.glob("*.txt")):
                result = subprocess.run([str(CLI), "post-chunk", "--device-serial", sn,
                                         "--encoding", "sdk_data_export", str(batch)], env=env)
                if result.returncode:
                    print("Upload failed; saved chunks will be retried next poll.", flush=True)
                    break
                batch.unlink()
            cycle += 1
            if args.cycles is None or cycle < args.cycles:
                time.sleep(max(0, start + 60 - time.monotonic()))


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except serial.SerialException as error:
        raise SystemExit(f"USB relay stopped: {error}. Close other serial monitors and check the port.")
