"""Receive ESP32 transcript and raw-audio uploads over the local iPhone hotspot."""
import argparse
import hashlib
import hmac
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import secrets
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MAX_BYTES = 1024 * 1024
MAX_AUDIO_BYTES = 512 * 1024 * 1024  # about 4.6 hours of 16 kHz 16-bit mono
CHUNK = 64 * 1024

class Receiver(BaseHTTPRequestHandler):
    def reply(self, status, message):
        body = json.dumps(message).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def authorized(self):
        expected = "Bearer " + self.server.token
        return hmac.compare_digest(self.headers.get("Authorization", "").encode(), expected.encode())

    def do_GET(self):
        # /health needs no token; /auth lets wifi_test check the token without uploading.
        if self.path == "/auth":
            if self.authorized():
                self.reply(200, {"auth": "ok"})
            else:
                self.reply(401, {"error": "Invalid upload token"})
            return
        self.reply(200 if self.path == "/health" else 404, {"service": "LabLens transcript receiver"})

    def do_PUT(self):
        # Authenticate before reading a body or creating any directories.
        if not self.authorized():
            self.reply(401, {"error": "Invalid upload token"})
            return
        match = re.fullmatch(r"/upload/([0-9a-f]{2,32})/([SV][0-9]{7})\.(TXT|WAV|VSN)", self.path)
        if not match:
            self.reply(400, {"error": "Invalid device or filename"})
            return
        audio = match.group(3) == "WAV"
        limit = MAX_AUDIO_BYTES if audio else MAX_BYTES
        try:
            size = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            size = 0
        if not 0 < size <= limit or self.headers.get("Transfer-Encoding"):
            self.reply(413, {"error": f"Expected 1 to {limit} bytes with Content-Length"})
            return
        self.connection.settimeout(15)
        if audio:
            self.save_audio(match.group(1), match.group(2), size)
            return
        try:
            body = self.rfile.read(size)
            text = body.decode("utf-8")
            if len(body) != size or not text.endswith(("\nEND: ok\n", "\nEND: capture_error\n")):
                self.reply(400, {"error": "Incomplete session"})
                return
            device, name = match.group(1), match.group(2) + "." + match.group(3)
            directory = self.server.output / device
            directory.mkdir(parents=True, exist_ok=True)
            digest = hashlib.sha256(body).hexdigest()
            destination = directory / f"{Path(name).stem}-{digest[:16]}{Path(name).suffix.lower()}"
            # Identical retries are idempotent; reused MCU filenames cannot overwrite other text.
            if not destination.exists():
                temporary = None
                try:
                    with tempfile.NamedTemporaryFile(dir=directory, delete=False) as stream:
                        temporary = Path(stream.name)
                        stream.write(body)
                        stream.flush()
                        os.fsync(stream.fileno())
                    os.replace(temporary, destination)
                finally:
                    if temporary:
                        temporary.unlink(missing_ok=True)
            self.reply(201, {"saved": destination.name, "sha256": digest})
            print(f"Saved {destination}", flush=True)
        except UnicodeDecodeError:
            self.reply(400, {"error": "Expected UTF-8 text"})
        except (OSError, TimeoutError) as exc:
            self.log_error("Upload failed: %s", exc)
            try:
                self.reply(500, {"error": "Upload was not acknowledged; retry later"})
            except OSError:
                pass

    def save_audio(self, device, stem, size):
        """Stream a WAV to disk without holding it in memory; publish only if complete."""
        directory = self.server.output / device
        temporary = None
        try:
            directory.mkdir(parents=True, exist_ok=True)
            digest = hashlib.sha256()
            header = b""
            with tempfile.NamedTemporaryFile(dir=directory, suffix=".part", delete=False) as stream:
                temporary = Path(stream.name)
                remaining = size
                while remaining:
                    block = self.rfile.read(min(CHUNK, remaining))
                    if not block:
                        break
                    if len(header) < 44:
                        header += block[:44 - len(header)]
                    digest.update(block)
                    stream.write(block)
                    remaining -= len(block)
                stream.flush()
                os.fsync(stream.fileno())
            if remaining or not valid_wav_header(header, size):
                self.reply(400, {"error": "Incomplete or invalid WAV"})
                return
            sha = digest.hexdigest()
            destination = directory / f"{stem}-{sha[:16]}.wav"
            if destination.exists():
                temporary.unlink()
            else:
                os.replace(temporary, destination)
            temporary = None
            self.reply(201, {"saved": destination.name, "sha256": sha})
            print(f"Saved {destination}", flush=True)
        except (OSError, TimeoutError) as exc:
            self.log_error("Audio upload failed: %s", exc)
            try:
                self.reply(500, {"error": "Upload was not acknowledged; retry later"})
            except OSError:
                pass
        finally:
            if temporary:
                temporary.unlink(missing_ok=True)


def valid_wav_header(header, size):
    """The MCU writes final RIFF/data sizes only after a recording closes cleanly."""
    return (len(header) == 44 and size > 44 and header[:4] == b"RIFF" and header[8:12] == b"WAVE"
            and int.from_bytes(header[4:8], "little") == size - 8
            and int.from_bytes(header[40:44], "little") == size - 44)


def make_server(host, port, output, token):
    server = ThreadingHTTPServer((host, port), Receiver)
    server.output, server.token = Path(output), token
    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--output", type=Path, default=ROOT / "output/transcripts/wifi")
    args = parser.parse_args()
    token_file = ROOT / ".keys/wifi-upload-token.txt"
    token_file.parent.mkdir(exist_ok=True)
    if not token_file.exists():
        token_file.write_text(secrets.token_hex(16), encoding="ascii")
    token = token_file.read_text(encoding="ascii").strip()
    if not re.fullmatch(r"[0-9a-f]{16,64}", token):
        parser.error("Invalid token in .keys/wifi-upload-token.txt")
    print(f"Receiver: port {args.port}; destination: {args.output}")
    print(f'On ESP32: wifi_setup "LoriPhone" "lorilori" 172.20.10.2 {token}')
    print("Keep this terminal running. Use ipconfig to find the Wi-Fi adapter IPv4 address.")
    with make_server(args.bind, args.port, args.output, token) as server:
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass

if __name__ == "__main__":
    main()
