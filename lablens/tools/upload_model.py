"""Copy the Oido model to the ESP32 microSD through its USB shell."""
import argparse
import hashlib
import re
import time
from pathlib import Path
import serial

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--port", required=True)
parser.add_argument("model", type=Path)
args = parser.parse_args()
data = args.model.read_bytes()
if hashlib.sha256(data).hexdigest() != "9e8b40913f532fb44b716a1f882f38b3b21e220713e417899aba32ace8c35066":
    parser.error("File is not the expected Oido v2B model")

# Disable reset control before opening the native USB serial port.
port = serial.Serial(baudrate=115200, timeout=0.1)
port.port, port.dtr, port.rts = args.port, True, False

def command(text, expected):
    for start in range(0, len(text), 16):
        port.write(text[start:start + 16].encode())
        time.sleep(0.003)
    port.write(b"\r")
    output = bytearray()
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        output.extend(port.read(port.in_waiting or 1))
        match = re.search(rb"MODEL (OK|ERROR) (\d+) (-?\d+)\r*\n", output)
        if match:
            if match[1] != b"OK" or int(match[2]) != expected:
                raise RuntimeError(match[0].decode())
            return
        if len(output) > 32768:
            del output[:-4096]
    raise TimeoutError("No model response. Device output: " + output.decode(errors="replace"))

with port:
    # Stop on any error; rerunning starts a fresh temporary file.
    time.sleep(1)
    port.write(b"\r")
    time.sleep(0.2)
    port.reset_input_buffer()
    command("model begin", 0)
    for offset in range(0, len(data), 32):
        chunk = data[offset:offset + 32]
        command(f"model chunk {offset} {chunk.hex()}", offset + len(chunk))
        if offset % 65536 == 0:
            print(f"{offset / len(data):.0%}", flush=True)
    command("model finish", len(data))
print("Model written and verified on SD. Reset the ESP32 to load it.")
