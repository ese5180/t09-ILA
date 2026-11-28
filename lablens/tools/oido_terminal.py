"""Interactive USB terminal that saves each Oido session on the PC."""
import argparse
from datetime import datetime
from pathlib import Path
import re
import threading
import time
import serial

ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
OUTPUT = Path(__file__).resolve().parents[1] / "output" / "transcripts"

class SessionLog:
    def __init__(self, directory=OUTPUT):
        self.directory = directory
        self.file = None

    def close(self, reason):
        if self.file:
            self.file.write(f"\nSession result: {reason}\n")
            self.file.close()
            print(f"\nSaved {self.file.name}", flush=True)
            self.file = None

    def feed(self, line):
        line = ANSI.sub("", line).replace("\r", "")
        if "OIDO_SESSION_BEGIN" in line:
            self.close("interrupted by new session")
            self.directory.mkdir(parents=True, exist_ok=True)
            name = datetime.now().strftime("%Y%m%d_%H%M%S_%f.txt")
            self.file = (self.directory / name).open("x", encoding="utf-8")
            self.file.write(f"Oido session: {datetime.now().isoformat()}\n\n")
        elif "OIDO_SESSION_END " in line:
            self.close(line.split("OIDO_SESSION_END ", 1)[1].strip())
        elif self.file and "Transcript: " in line:
            self.file.write(line.split("Transcript: ", 1)[1].rstrip() + "\n")
            self.file.flush()
        elif "ESP-ROM:" in line or "Image version:" in line:
            self.close("interrupted by device reboot")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    port = serial.Serial(baudrate=115200, timeout=0.1)
    port.port, port.dtr, port.rts = args.port, True, False
    done = threading.Event()
    log = SessionLog()

    def send(command):
        # Pace writes for the native USB shell receive buffer.
        for offset in range(0, len(command), 16):
            port.write(command[offset:offset + 16].encode())
            time.sleep(0.003)
        port.write(b"\r")

    def receive():
        pending = bytearray()
        try:
            while not done.is_set():
                pending.extend(port.read(port.in_waiting or 1))
                while b"\n" in pending:
                    line, _, pending = pending.partition(b"\n")
                    text = line.decode(errors="replace")
                    print(ANSI.sub("", text).replace("\r", ""), flush=True)
                    log.feed(text)
        except serial.SerialException as exc:
            print(f"Serial connection lost: {exc}", flush=True)
            done.set()
        finally:
            log.close("interrupted: terminal closed or disconnected")

    with port:
        time.sleep(1)
        reader = threading.Thread(target=receive)
        reader.start()
        send("")
        print("Commands: oido_start, oido_stop, oido_status. Stop the session before quit.")
        try:
            while not done.is_set():
                command = input().strip()
                if command == "quit":
                    break
                send(command)
        except (EOFError, KeyboardInterrupt):
            pass
        finally:
            # Also request capture stop when the terminal is closed normally.
            if not done.is_set():
                send("oido_stop")
                time.sleep(1)
            done.set()
            reader.join()

if __name__ == "__main__":
    main()
