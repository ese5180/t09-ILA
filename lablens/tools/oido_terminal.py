"""Interactive USB terminal that saves each Oido session on the PC."""
import argparse
from datetime import datetime
from pathlib import Path
import re
import signal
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
    port = serial.Serial(baudrate=115200, timeout=0.1, write_timeout=2)
    port.port, port.dtr, port.rts = args.port, True, False
    done = threading.Event()
    log = SessionLog()
    ready = threading.Event()
    session_done = threading.Event()
    session_done.set()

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
                    if "Oido:" in text:
                        ready.set()
                    if "OIDO_SESSION_BEGIN" in text:
                        session_done.clear()
                    if "OIDO_SESSION_END " in text:
                        session_done.set()
        except (serial.SerialException, OSError) as exc:
            print(f"Serial connection lost: {exc}", flush=True)
            done.set()
        finally:
            log.close("interrupted: terminal closed or disconnected")

    reader = None
    try:
        port.open()
        time.sleep(1)
        reader = threading.Thread(target=receive)
        reader.start()
        # Verify the shell responds before accepting recording commands.
        for attempt in range(3):
            send("")
            time.sleep(0.2)
            send("oido_status")
            if ready.wait(5):
                break
            if done.is_set():
                return
        else:
            print("No oido_status response. Check the board and close other serial monitors.")
            return
        print(f"Connected. Transcripts: {OUTPUT}")
        print("Commands: oido_start, oido_stop, oido_status, quit.")
        while not done.is_set():
            command = input().strip()
            if command == "quit":
                break
            send(command)
    except (EOFError, KeyboardInterrupt):
        print("\nClosing terminal...")
    except (serial.SerialException, OSError) as exc:
        print(f"Serial error: {exc}")
    finally:
        # Keep the handle open until the reader exits, even on repeated Ctrl+C.
        previous = signal.signal(signal.SIGINT, signal.SIG_IGN)
        try:
            if port.is_open and ready.is_set() and not done.is_set():
                try:
                    send("oido_stop")
                    if not session_done.wait(30):
                        print("Session did not finish within 30 seconds; marking file interrupted.")
                except (serial.SerialException, OSError):
                    pass
            done.set()
            if reader is not None:
                reader.join()
            port.close()
        finally:
            signal.signal(signal.SIGINT, previous)

if __name__ == "__main__":
    main()
