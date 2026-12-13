"""Receive ESP32 transcript, raw-audio and session-video uploads over the local iPhone hotspot."""
import argparse
import hashlib
import hmac
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import secrets
import socket
import struct
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
TOKEN_FILE = ROOT / ".keys/wifi-upload-token.txt"
MAX_BYTES = 1024 * 1024
MAX_AUDIO_BYTES = 512 * 1024 * 1024  # about 4.6 hours of 16 kHz 16-bit mono
MAX_VIDEO_BYTES = 1024 * 1024 * 1024  # MJPEG AVI from the session camera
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
        supplied = self.headers.get("Authorization", "")
        accepted = hmac.compare_digest(supplied.encode(), expected.encode())
        if not accepted:
            value = supplied.removeprefix("Bearer ")
            self.log_error("Token mismatch: received length=%d fingerprint=%s; expected length=%d fingerprint=%s",
                           len(value), fingerprint(value), len(self.server.token), fingerprint(self.server.token))
        return accepted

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
        match = re.fullmatch(r"/upload/([0-9a-f]{2,32})/(S[0-9]{7})\.(TXT|WAV|AVI)", self.path)
        if not match:
            self.reply(400, {"error": "Invalid device or filename"})
            return
        kind = match.group(3)
        limit = {"WAV": MAX_AUDIO_BYTES, "AVI": MAX_VIDEO_BYTES}.get(kind, MAX_BYTES)
        try:
            size = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            size = 0
        if not 0 < size <= limit or self.headers.get("Transfer-Encoding"):
            self.reply(413, {"error": f"Expected 1 to {limit} bytes with Content-Length"})
            return
        self.connection.settimeout(15)
        if kind == "AVI" and self.headers.get("Content-Range"):
            return self.save_video_chunk(match.group(1), match.group(2), size)
        if kind != "TXT":
            self.save_binary(match.group(1), match.group(2), size, kind)
            return
        try:
            body = self.rfile.read(size)
            text = body.decode("utf-8")
            if len(body) != size or not text.endswith(("\nEND: ok\n", "\nEND: capture_error\n")):
                self.reply(400, {"error": "Incomplete session"})
                return
            device, name = match.group(1), match.group(2) + ".TXT"
            directory = self.server.output / device
            directory.mkdir(parents=True, exist_ok=True)
            digest = hashlib.sha256(body).hexdigest()
            destination = directory / f"{Path(name).stem}-{digest[:16]}.txt"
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

    chunk_lock = threading.Lock()

    def record_video_progress(self, device, stem, received, total, state, filename=None):
        with self.server.video_progress_lock:
            self.server.video_progress[(device, stem)] = {
                "device": device, "session": stem, "received": received, "total": total,
                "state": state, "filename": filename, "updated": time.monotonic(),
            }

    def save_video_chunk(self, device, stem, size):
        """Acknowledge small pieces so the MCU can release its TCP buffers."""
        bounds = re.fullmatch(r"bytes (\d+)-(\d+)/(\d+)", self.headers["Content-Range"])
        if not bounds:
            return self.reply(400, {"error": "Invalid range"})
        start, end, total = map(int, bounds.groups())
        if not (size <= 4096 and end - start + 1 == size and start <= end < total <= MAX_VIDEO_BYTES):
            return self.reply(400, {"error": "Invalid chunk size"})
        directory = self.server.output / device
        directory.mkdir(parents=True, exist_ok=True)
        partial = directory / (stem + ".avi.part")
        body = self.rfile.read(size)
        if len(body) != size:
            return self.reply(400, {"error": "Incomplete chunk"})
        with self.chunk_lock:
            if start and (not partial.exists() or partial.stat().st_size != start):
                return self.reply(409, {"error": "Restart upload"})
            with partial.open("ab" if start else "wb") as stream:
                stream.write(body)
            received = end + 1
            if end + 1 < total:
                self.record_video_progress(device, stem, received, total, "receiving")
                return self.reply(200, {"received": end + 1})
            # Reuse the complete-file validator, hash, index and atomic publication.
            self.record_video_progress(device, stem, received, total, "finalizing")
            original = self.rfile
            try:
                with partial.open("rb") as self.rfile:
                    filename = self.save_binary(device, stem, total, "AVI")
                self.record_video_progress(device, stem, received, total,
                                           "complete" if filename else "failed", filename)
            finally:
                self.rfile = original
                partial.unlink(missing_ok=True)

    def save_binary(self, device, stem, size, kind):
        """Stream a WAV or AVI to disk without holding it in memory; publish only if complete."""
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
            valid = valid_wav_header if kind == "WAV" else valid_avi_header
            if remaining or not valid(header, size):
                self.reply(400, {"error": f"Incomplete or invalid {kind}"})
                return
            # The hash covers the bytes as sent, so retries stay idempotent.
            sha = digest.hexdigest()
            destination = directory / f"{stem}-{sha[:16]}.{kind.lower()}"
            if kind == "AVI" and not destination.exists() and not add_avi_index(temporary):
                self.reply(400, {"error": "Invalid AVI frame list"})
                return
            if destination.exists():
                temporary.unlink()
            else:
                os.replace(temporary, destination)
            temporary = None
            self.reply(201, {"saved": destination.name, "sha256": sha})
            print(f"Saved {destination}", flush=True)
            return destination.name
        except (OSError, TimeoutError) as exc:
            self.log_error("%s upload failed: %s", kind, exc)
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


def valid_avi_header(header, size):
    """The MCU writes the final RIFF size only after the video closes cleanly."""
    return (len(header) >= 12 and size > 224 and header[:4] == b"RIFF" and header[8:12] == b"AVI "
            and int.from_bytes(header[4:8], "little") == size - 8)


def add_avi_index(path):
    """Append the idx1 index the MCU leaves out, so ordinary players can seek."""
    with open(path, "r+b") as stream:
        data = stream.read()
        movi = data.find(b"LIST", 12, 512)
        while movi >= 0 and data[movi + 8:movi + 12] != b"movi":
            movi = data.find(b"LIST", movi + 4, 512)
        if movi < 0:
            return False
        end = movi + 8 + int.from_bytes(data[movi + 4:movi + 8], "little")
        if end != len(data):
            return False
        index, offset = [], movi + 12
        while offset + 8 <= end:
            chunk, length = data[offset:offset + 4], int.from_bytes(data[offset + 4:offset + 8], "little")
            if offset + 8 + length > end:
                return False
            if chunk == b"00dc":
                index.append(struct.pack("<4sIII", chunk, 0x10, offset - (movi + 8), length))
            offset += 8 + length + (length & 1)
        if not index:
            return False
        idx1 = b"idx1" + struct.pack("<I", 16 * len(index)) + b"".join(index)
        stream.seek(0, os.SEEK_END)
        stream.write(idx1)
        stream.seek(4)
        stream.write(struct.pack("<I", len(data) + len(idx1) - 8))
        avih = data.find(b"avih", 12, 64)
        if avih >= 0:  # AVIF_HASINDEX
            flags = int.from_bytes(data[avih + 20:avih + 24], "little") | 0x10
            stream.seek(avih + 20)
            stream.write(struct.pack("<I", flags))
        stream.flush()
        os.fsync(stream.fileno())
    return True


def fingerprint(token):
    return hashlib.sha256(token.encode()).hexdigest()[:12]


def load_upload_token():
    TOKEN_FILE.parent.mkdir(exist_ok=True)
    if not TOKEN_FILE.exists():
        TOKEN_FILE.write_text(secrets.token_hex(16), encoding="ascii")
    token = TOKEN_FILE.read_text(encoding="ascii").strip()
    if not re.fullmatch(r"[0-9a-f]{16,64}", token):
        raise ValueError(f"Invalid upload token in {TOKEN_FILE}")
    return token


class UploadServer(ThreadingHTTPServer):
    def server_bind(self):
        # Windows must reject a second receiver instead of sharing the same port.
        if os.name == "nt":
            self.allow_reuse_address = False
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def make_server(host, port, output, token):
    server = UploadServer((host, port), Receiver)
    server.output, server.token = Path(output), token
    server.video_progress = {}
    server.video_progress_lock = threading.Lock()
    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--output", type=Path, default=ROOT / "output/transcripts/wifi")
    args = parser.parse_args()
    try:
        token = load_upload_token()
    except ValueError as exc:
        parser.error(str(exc))
    with make_server(args.bind, args.port, args.output, token) as server:
        print(f"Receiver: PID {os.getpid()}; port {server.server_port}; destination: {args.output}", flush=True)
        print(f"Token file: {TOKEN_FILE}; fingerprint: {fingerprint(token)}", flush=True)
        print(f'On ESP32: wifi_setup "IPHONE_NAME" "HOTSPOT_PASSWORD" PC_IPV4 {token}', flush=True)
        print("Keep this terminal running. Use ipconfig to find the Wi-Fi adapter IPv4 address.", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass

if __name__ == "__main__":
    main()
