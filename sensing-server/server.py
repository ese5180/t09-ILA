"""Authenticated LAN receiver for LabLens audio/JPEG uploads and local processing."""
import argparse
from collections import deque
from dataclasses import dataclass, field
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import hmac
import json
import logging
import os
from pathlib import Path
import queue
import re
import secrets
import ssl
import threading
import time
from urllib.parse import parse_qs, urlsplit
import wave

LOG = logging.getLogger("lablens")
IDENTIFIER = re.compile(r"^[A-Za-z0-9_-]{1,64}$")
MAX_BODY = 512 * 1024


def identifier(value):
    if not isinstance(value, str) or not IDENTIFIER.fullmatch(value):
        raise ValueError("Invalid identifier")
    return value


@dataclass
class Device:
    session_id: str = ""
    audio: bool = False
    camera: bool = False
    last_seen: float = 0
    latest: Path | None = None
    sequences: dict = field(default_factory=dict)
    audio_data: bytearray = field(default_factory=bytearray)
    audio_start_us: int = 0
    audio_end_us: int = 0
    audio_boot: str = ""
    audio_part: int = 0
    gaps: int = 0
    health: dict = field(default_factory=dict)
    events: deque = field(default_factory=lambda: deque(maxlen=30))


class Receiver:
    def __init__(self, root, token, transcriber=None, motion_factory=None):
        self.root = Path(root)
        self.root.mkdir(parents=True, exist_ok=True)
        self.token = token
        self.devices = {}
        self.lock = threading.RLock()
        self.transcriber = transcriber
        self.motion_factory = motion_factory
        self.audio_jobs = queue.Queue(maxsize=8)
        self.video_jobs = queue.Queue(maxsize=8)
        self.stopping = threading.Event()
        self.workers = []
        for name, target in (("transcription", self._audio_worker), ("vision", self._video_worker)):
            worker = threading.Thread(target=target, name=name, daemon=True)
            worker.start()
            self.workers.append(worker)

    def device(self, name):
        identifier(name)
        with self.lock:
            if name not in self.devices:
                if len(self.devices) >= 32:
                    raise ValueError("Device limit reached")
                self.devices[name] = Device()
            return self.devices[name]

    def event(self, name, session, data):
        with self.lock:
            item = {"device_id": name, "session_id": session, "received_utc_s": time.time(), **data}
            folder = self.root / identifier(name) / identifier(session)
            folder.mkdir(parents=True, exist_ok=True)
            with (folder / "events.jsonl").open("a", encoding="utf-8") as stream:
                stream.write(json.dumps(item) + "\n")
            device = self.device(name)
            if device.session_id == session:
                device.events.append(item)

    def control(self, name, audio=None, camera=None):
        with self.lock:
            d = self.device(name)
            if audio is not None:
                # Every start gets a new session, even when replacing an active one.
                self._flush_audio(name, d)
                d.session_id = secrets.token_hex(16)
                d.audio, d.camera = audio, camera
                d.sequences.clear()
                d.audio_boot = ""
                d.audio_part = 0
                d.latest = None
                d.gaps = 0
                d.events.clear()
                self.event(name, d.session_id, {"kind": "session", "audio": audio, "camera": camera})
            return {"session_id": d.session_id, "audio": d.audio, "camera": d.camera}

    def stop(self, name):
        with self.lock:
            d = self.device(name)
            d.audio = d.camera = False
            self._flush_audio(name, d)
            if d.session_id:
                self.event(name, d.session_id, {"kind": "session_stopped"})
            return self.control(name)

    def _flush_audio(self, name, d):
        if not d.audio_data:
            return
        folder = self.root / name / d.session_id
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / f"{d.audio_boot}-speech-{d.audio_part:08d}.wav"
        d.audio_part += 1
        with wave.open(str(path), "wb") as wav:
            wav.setnchannels(1)
            wav.setsampwidth(2)
            wav.setframerate(16000)
            wav.writeframes(d.audio_data)
        start, boot = d.audio_start_us, d.audio_boot
        d.audio_data.clear()
        if self.transcriber:
            try:
                self.audio_jobs.put_nowait((name, d.session_id, boot, start, path))
            except queue.Full:
                self.event(name, d.session_id, {"kind": "transcription_queue_full", "file": path.name})

    def ingest(self, name, kind, metadata, body):
        boot, session = identifier(metadata["boot_id"]), identifier(metadata["session_id"])
        sequence, capture = int(metadata["sequence"]), int(metadata["capture_us"])
        if not 0 <= sequence <= 0xFFFFFFFF or not 0 <= capture <= 2**63 - 1:
            raise ValueError("Invalid sequence or timestamp")
        if kind == "audio":
            if metadata.get("sample_rate") != "16000" or len(body) % 2 or not 0 < len(body) <= 32000:
                raise ValueError("Audio must be <=1 second of 16 kHz mono signed PCM16LE")
        elif kind == "frame":
            if metadata.get("pixel_format") == "rgb565be":
                from processing import rgb565be_to_jpeg
                jpeg = rgb565be_to_jpeg(body)
            elif not body.startswith(b"\xff\xd8") or not body.endswith(b"\xff\xd9"):
                raise ValueError("Expected JPEG")
            else:
                jpeg = body
        else:
            raise ValueError("Unknown media type")
        with self.lock:
            d = self.device(name)
            d.last_seen = time.time()
            if session != d.session_id or not (d.audio if kind == "audio" else d.camera):
                return False
            key = (boot, kind)
            old = d.sequences.get(key)
            digest = hashlib.sha256(body).hexdigest()
            if old:
                old_sequence, old_capture, old_digest = old
                if sequence == old_sequence and digest == old_digest and capture == old_capture:
                    return True  # Safe retry of the last acknowledged upload.
                if sequence <= old_sequence or capture <= old_capture:
                    raise ValueError("Out-of-order media")
                if sequence != old_sequence + 1:
                    d.gaps += sequence - old_sequence - 1
            elif len(d.sequences) >= 16:
                raise ValueError("Too many reboots in one session")
            folder = self.root / name / session
            folder.mkdir(parents=True, exist_ok=True)
            suffix = "pcm" if kind == "audio" else ("rgb565be" if metadata.get("pixel_format") == "rgb565be" else "jpg")
            path = folder / f"{boot}-{kind}-{sequence:010d}.{suffix}"
            path.write_bytes(body)
            d.sequences[key] = (sequence, capture, digest)
            self.event(name, session, {"kind": kind, "boot_id": boot, "sequence": sequence,
                       "capture_us": capture, "file": path.name, "bytes": len(body),
                       "missing_sequences": d.gaps})
            if kind == "audio":
                if d.audio_data and (boot != d.audio_boot or abs(capture - d.audio_end_us) > 100_000):
                    self._flush_audio(name, d)
                if not d.audio_data:
                    d.audio_start_us, d.audio_boot = capture, boot
                d.audio_data.extend(body)
                d.audio_end_us = capture + len(body) * 1_000_000 // 32000
                if len(d.audio_data) >= 160000:
                    self._flush_audio(name, d)
            else:
                if metadata.get("pixel_format") == "rgb565be":
                    d.latest = path.with_suffix(".jpg")
                    d.latest.write_bytes(jpeg)
                else:
                    d.latest = path
                if self.motion_factory:
                    try:
                        self.video_jobs.put_nowait((name, session, boot, capture, jpeg))
                    except queue.Full:
                        self.event(name, session, {"kind": "vision_queue_full", "capture_us": capture})
            return True

    def _audio_worker(self):
        while not self.stopping.is_set() or not self.audio_jobs.empty():
            try:
                name, session, boot, capture, path = self.audio_jobs.get(timeout=0.2)
            except queue.Empty:
                continue
            try:
                result = self.transcriber.transcribe(path)
                for segment in result["segments"]:
                    segment["capture_start_us"] = capture + int(segment["start_s"] * 1e6)
                    segment["capture_end_us"] = capture + int(segment["end_s"] * 1e6)
                self.event(name, session, {"kind": "transcript", "boot_id": boot,
                           "file": path.name, **result})
            except Exception as exc:
                LOG.exception("Transcription failed")
                self.event(name, session, {"kind": "transcription_error", "error": str(exc)})
            finally:
                self.audio_jobs.task_done()

    def _video_worker(self):
        processors = {}
        while not self.stopping.is_set() or not self.video_jobs.empty():
            try:
                name, session, boot, capture, body = self.video_jobs.get(timeout=0.2)
            except queue.Empty:
                continue
            try:
                key = (session, boot)
                if name not in processors or processors[name][0] != key:
                    processors[name] = (key, self.motion_factory())
                result = processors[name][1].frame(body, capture)
                self.event(name, session, {"kind": "vision", "boot_id": boot,
                           "capture_us": capture, **result})
            except Exception as exc:
                LOG.exception("Vision failed")
                self.event(name, session, {"kind": "vision_error", "error": str(exc)})
            finally:
                self.video_jobs.task_done()

    def close(self):
        with self.lock:
            for name in self.devices:
                self._flush_audio(name, self.devices[name])
        self.stopping.set()
        for worker in self.workers:
            worker.join(timeout=30)


class Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address, receiver):
        self.receiver = receiver
        self.tls_context = None
        self.slots = threading.BoundedSemaphore(16)
        super().__init__(address, Handler)

    def get_request(self):
        request, address = super().get_request()
        request.settimeout(10)
        if self.tls_context:
            try:
                # Perform the bounded handshake in a request worker on first I/O,
                # so an incomplete ClientHello cannot block the accept loop.
                request = self.tls_context.wrap_socket(request, server_side=True, do_handshake_on_connect=False)
            except Exception:
                request.close()
                raise
        return request, address

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except Exception:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()


class Handler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(10)

    def log_message(self, fmt, *args):
        LOG.debug(fmt, *args)

    def reply(self, status, data, content_type="application/json"):
        body = json.dumps(data).encode() if content_type == "application/json" else data
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(body)

    def authorized(self):
        expected = "Bearer " + self.server.receiver.token
        return hmac.compare_digest(self.headers.get("Authorization", "").encode(), expected.encode())

    def body(self):
        if self.headers.get("Transfer-Encoding"):
            raise ValueError("Chunked transfer is not supported")
        size = int(self.headers.get("Content-Length", "-1"))
        if not 0 < size <= MAX_BODY:
            raise ValueError("Missing or invalid Content-Length")
        body = self.rfile.read(size)
        if len(body) != size:
            raise ValueError("Incomplete body")
        return body

    def do_GET(self):
        try:
            route = urlsplit(self.path)
            if route.path == "/":
                return self.reply(200, Path(__file__).with_name("index.html").read_bytes(), "text/html; charset=utf-8")
            if not self.authorized():
                return self.reply(401, {"error": "Bearer token required"})
            receiver = self.server.receiver
            if route.path == "/v1/devices":
                with receiver.lock:
                    devices = [{"device_id": name, "session_id": d.session_id,
                                "audio": d.audio, "camera": d.camera, "last_seen": d.last_seen,
                                "missing_sequences": d.gaps, "health": d.health, "events": list(d.events)}
                               for name, d in receiver.devices.items()]
                return self.reply(200, devices)
            name = identifier(parse_qs(route.query).get("device_id", [""])[0])
            if route.path == "/v1/control":
                with receiver.lock:
                    device = receiver.device(name)
                    device.last_seen = time.time()
                    if self.headers.get("X-Boot-ID"):
                        health = {"boot_id": identifier(self.headers["X-Boot-ID"])}
                        for key, header in (("local_paused", "X-Local-Paused"), ("audio_dropped", "X-Audio-Dropped"),
                                            ("frames_dropped", "X-Frame-Dropped"), ("upload_errors", "X-Upload-Errors")):
                            value = int(self.headers.get(header, "0"))
                            if not 0 <= value <= 0x7FFFFFFF:
                                raise ValueError("Invalid health counter")
                            health[key] = value
                        device.health = health
                return self.reply(200, receiver.control(name))
            if route.path == "/v1/latest":
                with receiver.lock:
                    path = receiver.device(name).latest
                    body = path.read_bytes() if path else None
                return self.reply(200, body, "image/jpeg") if body else self.reply(404, {"error": "No frame"})
            return self.reply(404, {"error": "Unknown route"})
        except (ValueError, KeyError, UnicodeError) as exc:
            self.reply(400, {"error": str(exc)})

    def do_POST(self):
        try:
            if not self.authorized():
                return self.reply(401, {"error": "Bearer token required"})
            route = urlsplit(self.path).path
            receiver = self.server.receiver
            body = self.body()
            if route == "/v1/control":
                data = json.loads(body)
                name = identifier(data["device_id"])
                if data.get("action") == "stop":
                    return self.reply(200, receiver.stop(name))
                if data.get("action") != "start" or type(data.get("audio")) is not bool or type(data.get("camera")) is not bool:
                    raise ValueError("Expected action=start, audio/camera booleans, or action=stop")
                return self.reply(200, receiver.control(name, data["audio"], data["camera"]))
            if route in ("/v1/audio", "/v1/frame"):
                kind = route.rsplit("/", 1)[1]
                expected = ("application/octet-stream",) if kind == "audio" else ("image/jpeg", "application/x-rgb565be")
                if self.headers.get("Content-Type") not in expected:
                    raise ValueError("Incorrect media Content-Type")
                metadata = {key: self.headers.get(header, "") for key, header in (
                    ("boot_id", "X-Boot-ID"), ("session_id", "X-Session-ID"),
                    ("sequence", "X-Sequence"), ("capture_us", "X-Capture-Us"),
                    ("sample_rate", "X-Sample-Rate"))}
                if self.headers.get("Content-Type") == "application/x-rgb565be":
                    metadata["pixel_format"] = "rgb565be"
                ok = receiver.ingest(identifier(self.headers.get("X-Device-ID", "")), kind, metadata, body)
                return self.reply(200 if ok else 409, {"accepted": ok})
            self.reply(404, {"error": "Unknown route"})
        except (ValueError, KeyError, TypeError, UnicodeError) as exc:
            self.reply(400, {"error": str(exc)})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8443)
    parser.add_argument("--cert", type=Path)
    parser.add_argument("--key", type=Path)
    parser.add_argument("--allow-insecure-http", action="store_true", help="Explicit isolated-LAN development mode")
    parser.add_argument("--recordings", type=Path, default=Path(__file__).parent / "recordings")
    parser.add_argument("--no-transcription", action="store_true")
    parser.add_argument("--no-vision", action="store_true")
    parser.add_argument("--speech-model", default="tiny.en", help="faster-whisper model name or local model directory")
    parser.add_argument("--motion-model", type=Path)
    args = parser.parse_args()
    token = os.environ.get("LABLENS_TOKEN", "")
    if len(token) < 32 or not token.isascii() or any(c.isspace() for c in token):
        parser.error("Set LABLENS_TOKEN to at least 32 non-whitespace ASCII characters")
    if bool(args.cert) != bool(args.key) or (not args.cert and not args.allow_insecure_http):
        parser.error("Provide --cert and --key, or explicitly select --allow-insecure-http")
    logging.basicConfig(level=logging.INFO)
    from processing import MotionProcessor, Transcriber
    transcriber = None if args.no_transcription else Transcriber(args.speech_model)
    motion = None if args.no_vision else lambda: MotionProcessor(args.motion_model)
    if motion:
        motion()  # Validate optional dependencies/model before accepting recordings.
    receiver = Receiver(args.recordings, token, transcriber, motion)
    server = Server((args.host, args.port), receiver)
    if args.cert:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.minimum_version = ssl.TLSVersion.TLSv1_2
        context.load_cert_chain(args.cert, args.key)
        server.tls_context = context
    LOG.info("Receiver listening on %s:%d; recording starts only from dashboard", args.host, args.port)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
        receiver.close()


if __name__ == "__main__":
    main()
