"""Live LabLens browser demo: UDP camera preview, laptop YOLO, transcript and AI insights.

The device sends authenticated JPEG fragments to UDP 8081 while retaining its
normal SD recording and post-session uploads to the HTTP receiver on 8080.
"""
import argparse
from collections import OrderedDict
from html import escape
import shutil
import hmac
import json
import math
import os
from pathlib import Path
import re
import secrets
import socket
import struct
import threading
import time
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

from transcript_receiver import Receiver, make_server, load_upload_token, TOKEN_FILE, fingerprint
from cv_confidence import (TrackConfidence, DETECTOR_FLOOR, motion_confidence,
                           draw_detection, draw_motion)


MAGIC = b"LLCV"
HEADER = struct.Struct("!4sB8sIIHH")
TOKEN_SIZE = 32
ANNOUNCE, FRAME, STOP = 1, 2, 3
STATUS_MAGIC = b"LLST"
STATUS_PACKET = struct.Struct("!4s32sBBI32s")
STATUS_STALE_SECONDS = 8
# State indices match transcribe.c; the pause flag is independent of Oido state.
DEVICE_STATES = (
    "Starting up", "Checking PSRAM", "PSRAM mapping error", "Loading speech model",
    "Speech model load failed", "Initializing speech model", "Speech model initialization failed",
    "Recording", "Capture stopped", "Insufficient memory", "Idle", "Starting recording",
    "Finalizing recording", "Uploading", "SD card unavailable", "Transcribing", "Wiring test",
)
SEGMENT_RE = re.compile(r"^\[(\d+)\.(\d{3}) - (\d+)\.(\d{3}) s\]\s*(.*)$")
MAX_FRAME_BYTES = 512 * 1024
SUMMARY_MODELS = {"openai": "gpt-6.2-sol", "anthropic": "claude-sonnet-5-5"}
SUMMARY_KEYS = {"openai": "OPENAI_API_KEY", "anthropic": "ANTHROPIC_API_KEY"}


def parse_transcript(path):
    text = path.read_text(encoding="utf-8", errors="replace")
    segments = []
    for line in text.splitlines():
        match = SEGMENT_RE.match(line)
        if match:
            start = int(match.group(1)) * 1000 + int(match.group(2))
            end = int(match.group(3)) * 1000 + int(match.group(4))
            segments.append({"type": "transcript_segment", "timestamp_ms": start,
                             "end_timestamp_ms": end, "text": match.group(5)})
    return text, segments


def map_detections(segments, events):
    """Group frame observations by Oido speech window on the device clock."""
    detections = [e for e in events if e.get("type") == "object_detected"
                  and e.get("confirmation") == "confirmed"]
    for segment in segments:
        counts = {}
        for event in detections:
            if segment["timestamp_ms"] <= event["timestamp_ms"] < segment["end_timestamp_ms"]:
                label = event["label"]
                counts[label] = counts.get(label, 0) + 1
        segment["detection_counts"] = counts
    return segments


class LiveDemo:
    def __init__(self, token, output, model_path=None, model_name=None, provider="openai"):
        self.token = token.encode("ascii")
        self.output = Path(output)
        self.cv_output = Path(__file__).resolve().parents[1] / "output" / "cv" / "live"
        self.model_path = Path(model_path) if model_path else None
        self.summary_provider = provider
        self.model_name = model_name or os.environ.get(provider.upper() + "_MODEL") or SUMMARY_MODELS[provider]
        self.lock = threading.RLock()
        self.pending = None
        self.jpeg = None
        self.events = []
        self.session_id = None
        self.active = False
        self.device_statuses = OrderedDict()
        self.last_frame_at = None
        self.last_error = None
        self.detector = None
        self.previous_centers = {}
        self.confidence_history = TrackConfidence()
        self.transcript = []
        self.transcript_file = None
        self.event_file = None
        self.timeline_file = None
        self.summary = None
        self.cv2 = None
        if self.model_path:
            try:
                import cv2
                from ultralytics import YOLO
                self.cv2 = cv2
                self.detector = YOLO(str(self.model_path))
                print(f"Loaded CV model: {self.model_path}", flush=True)
            except Exception as exc:
                self.last_error = f"Could not load CV model: {exc}"
                print(self.last_error, flush=True)
        threading.Thread(target=self.inference_loop, daemon=True, name="cv-inference").start()

    def accept_packet(self, packet, assemblers):
        if packet.startswith(STATUS_MAGIC):
            self.accept_status(packet)
            return
        if len(packet) < HEADER.size + TOKEN_SIZE:
            return
        magic, kind, raw_session, sequence, timestamp_ms, index, count = HEADER.unpack_from(packet)
        if magic != MAGIC or not hmac.compare_digest(packet[HEADER.size:HEADER.size + TOKEN_SIZE], self.token):
            return
        try:
            session = raw_session.decode("ascii")
        except UnicodeDecodeError:
            return
        if not re.fullmatch(r"S\d{7}", session):
            return
        payload = packet[HEADER.size + TOKEN_SIZE:]
        with self.lock:
            if kind == ANNOUNCE:
                if self.session_id != session:
                    self.session_id = session
                    self.events = []
                    self.transcript = []
                    self.transcript_file = None
                    self.timeline_file = None
                    self.summary = None
                    self.previous_centers.clear()
                    self.confidence_history = TrackConfidence()
                    self.pending = None
                    self.cv_output.mkdir(parents=True, exist_ok=True)
                    stamp = time.strftime("%Y%m%d-%H%M%S", time.localtime())
                    self.event_file = self.cv_output / f"{session}-{stamp}.events.jsonl"
                    with self.event_file.open("w", encoding="utf-8") as stream:
                        stream.write(json.dumps({"schema_version": 1, "type": "session_info",
                            "session_id": session,
                            "timestamp_basis": "milliseconds since LabLens recording start",
                            "source": "authenticated live camera stream"}, separators=(",", ":")) + "\n")
                self.active = True
                self.last_error = None
                return
            if self.session_id != session:
                return
            if kind == STOP:
                self.active = False
                return
            if kind != FRAME or count < 1 or index >= count or count > 512:
                return
            key = (session, sequence)
            frame = assemblers.get(key)
            if frame is None:
                frame = {"timestamp_ms": timestamp_ms, "count": count, "parts": {},
                         "created": time.monotonic()}
                assemblers[key] = frame
            if frame["count"] != count or frame["timestamp_ms"] != timestamp_ms:
                assemblers.pop(key, None)
                return
            frame["parts"][index] = payload
            # Bound memory and expire incomplete UDP frames.
            while len(assemblers) > 12:
                assemblers.popitem(last=False)
            for stale in [k for k, v in assemblers.items() if time.monotonic() - v["created"] > 3]:
                assemblers.pop(stale, None)
            if len(frame["parts"]) != count:
                return
            jpeg = b"".join(frame["parts"][i] for i in range(count))
            assemblers.pop(key, None)
            if len(jpeg) > MAX_FRAME_BYTES:
                return
            self.pending = (session, sequence, timestamp_ms, jpeg)

    def accept_status(self, packet):
        if len(packet) != STATUS_PACKET.size:
            return
        _, token, state, paused, uptime, raw_id = STATUS_PACKET.unpack(packet)
        if not hmac.compare_digest(token, self.token) or state >= len(DEVICE_STATES) or paused not in (0, 1):
            return
        try:
            device = raw_id.rstrip(b"\0").decode("ascii")
        except UnicodeDecodeError:
            return
        if not re.fullmatch(r"[0-9a-f]{2,32}", device):
            return
        with self.lock:
            self.device_statuses[device] = {"device_id": device, "state": state,
                "label": DEVICE_STATES[state], "uploads_paused": bool(paused),
                "uptime_ms": uptime, "seen_at": time.monotonic()}
            self.device_statuses.move_to_end(device)
            while len(self.device_statuses) > 16:
                self.device_statuses.popitem(last=False)

    def status_snapshot(self):
        with self.lock:
            now = time.monotonic()
            statuses = []
            for status in reversed(self.device_statuses.values()):
                age = max(0, now - status["seen_at"])
                snapshot = {key: value for key, value in status.items() if key != "seen_at"}
                snapshot["age_seconds"] = round(age, 1)
                snapshot["online"] = age <= STATUS_STALE_SECONDS
                snapshot["ready"] = snapshot["online"] and status["state"] == 10
                statuses.append(snapshot)
            return statuses

    def inference_loop(self):
        processed_session = None
        last_sequence = -1
        while True:
            with self.lock:
                item, self.pending = self.pending, None
            if item is None:
                time.sleep(0.01)
                continue
            session, sequence, timestamp_ms, jpeg = item
            if session == processed_session and sequence <= last_sequence:
                continue  # Ignore duplicate or out-of-order frames.
            try:
                if self.cv2 is None:
                    import cv2
                    self.cv2 = cv2
                array = self.cv2.imdecode(__import__("numpy").frombuffer(jpeg, dtype="uint8"),
                                          self.cv2.IMREAD_COLOR)
                if array is None:
                    continue
                if self.detector is not None:
                    if processed_session != session:
                        for tracker in getattr(getattr(self.detector, "predictor", None), "trackers", []):
                            tracker.reset()
                    result = self.detector.track(array, persist=True, verbose=False, conf=DETECTOR_FLOOR)[0]
                    boxes = result.boxes
                    annotated = array.copy()
                    detections, motions = [], []
                    with self.lock:
                        if self.session_id != session:
                            continue  # A delayed inference must not write into the next session.
                        history = self.confidence_history
                        history.advance()
                        centers = {}
                        for box in boxes if boxes is not None else []:
                            cls = int(box.cls[0].item())
                            label = str(result.names.get(cls, cls))
                            confidence = float(box.conf[0].item())
                            coords = [round(float(v), 1) for v in box.xyxy[0].tolist()]
                            track_id = int(box.id[0].item()) if box.id is not None else None
                            event = {"schema_version": 1, "type": "object_detected", "session_id": session,
                                     "timestamp_ms": timestamp_ms, "label": label,
                                     "track_id": track_id, "bbox_xyxy": coords,
                                     **history.observe(track_id, label, confidence)}
                            self.record_event(event)
                            detections.append(event)
                            if track_id is not None:
                                center = ((coords[0] + coords[2]) / 2, (coords[1] + coords[3]) / 2)
                                old = self.previous_centers.get(track_id)
                                diag = math.hypot(array.shape[1], array.shape[0])
                                if old and old[0] == label:
                                    motion = math.dist(center, old[1]) / diag
                                    if motion >= 0.025:
                                        moved = {"schema_version": 1,
                                            "type": "object_moved", "session_id": session,
                                            "timestamp_ms": timestamp_ms, "label": label,
                                            "track_id": track_id,
                                            "displacement_fraction": round(motion, 4),
                                            **motion_confidence(old[2], event)}
                                        self.record_event(moved)
                                        motions.append((old[1], center, moved["confirmation"]))
                                centers[track_id] = (label, center, event)
                        # Never compare motion with a stale observation after an object vanishes.
                        self.previous_centers = centers
                    for event in detections:
                        draw_detection(self.cv2, annotated, event)
                    for start, end, quality in motions:
                        draw_motion(self.cv2, annotated, start, end, quality)
                else:
                    annotated = array
                processed_session, last_sequence = session, sequence
                ok, encoded = self.cv2.imencode(".jpg", annotated,
                                                [int(self.cv2.IMWRITE_JPEG_QUALITY), 80])
                if ok:
                    with self.lock:
                        if self.session_id == session:
                            self.jpeg = encoded.tobytes()
                            self.last_frame_at = time.time()
            except Exception as exc:
                with self.lock:
                    self.last_error = f"Frame processing error: {exc}"

    def record_event(self, event):
        """Append one observation to both the UI buffer and durable JSONL log."""
        self.events.append(event)
        if len(self.events) > 1200:
            del self.events[:200]
        if self.event_file:
            try:
                with self.event_file.open("a", encoding="utf-8") as stream:
                    stream.write(json.dumps(event, separators=(",", ":")) + "\n")
            except OSError as exc:
                self.last_error = f"Could not save CV event log: {exc}"

    def refresh_transcript(self):
        with self.lock:
            session = self.session_id
            existing = self.transcript_file
        if not session or existing:
            return
        matches = list(self.output.glob(f"*/{session}-*.txt"))
        if not matches:
            return
        path = max(matches, key=lambda p: p.stat().st_mtime)
        try:
            _, segments = parse_transcript(path)
        except OSError:
            return
        with self.lock:
            if self.session_id == session:
                self.transcript_file = str(path)
                self.transcript = segments
                try:
                    if self.event_file and self.event_file.is_file():
                        with self.event_file.open(encoding="utf-8") as stream:
                            events = [json.loads(line) for line in stream if line.strip()]
                        map_detections(segments, events)
                        timeline = [{"schema_version": 1, "type": "timeline_info",
                                     "session_id": session,
                                     "timestamp_basis": "milliseconds since LabLens recording start",
                                     "transcript_file": path.name,
                                     "cv_events_file": self.event_file.name}]
                        timeline.extend({"schema_version": 1, **segment,
                                         "session_id": session} for segment in segments)
                        timeline.extend(e for e in events if e.get("type") != "session_info")
                        timeline[1:] = sorted(timeline[1:], key=lambda e: e.get("timestamp_ms", 0))
                        self.timeline_file = self.event_file.with_name(
                            self.event_file.name.replace(".events.jsonl", ".timeline.jsonl"))
                        with self.timeline_file.open("w", encoding="utf-8") as stream:
                            for record in timeline:
                                stream.write(json.dumps(record, separators=(",", ":")) + "\n")
                except (OSError, ValueError, json.JSONDecodeError) as exc:
                    self.last_error = f"Could not merge session timeline: {exc}"

    def state(self):
        self.refresh_transcript()
        with self.lock:
            return {"session_id": self.session_id, "active": self.active,
                    "device_statuses": self.status_snapshot(),
                    "last_frame_at": self.last_frame_at, "events": list(self.events[-250:]),
                    "transcript": list(self.transcript), "transcript_file": self.transcript_file,
                    "event_file": str(self.event_file) if self.event_file else None,
                    "timeline_file": str(self.timeline_file) if self.timeline_file else None,
                    "summary": self.summary, "error": self.last_error,
                    "model": str(self.model_path) if self.model_path else None,
                    "model_loaded": self.detector is not None}

    def summarize(self, protocol):
        provider = self.summary_provider
        key_var = SUMMARY_KEYS[provider]
        key = os.environ.get(key_var, "").strip()
        if not key:
            raise ValueError(f"Set {key_var} in the terminal before starting the demo.")
        state = self.state()
        if not state["session_id"]:
            raise ValueError("No live session has been received yet.")
        evidence = {"session_id": state["session_id"], "protocol": protocol[:6000],
                    "timestamped_transcript": state["transcript"][-300:],
                    "timestamped_cv_observations": [e for e in state["events"]
                                                    if e.get("confirmation") == "confirmed"][-500:]}
        instructions = ("Summarize a lab procedure from timestamped transcript and computer-vision "
                "observations. Separate directly supported observations from hypotheses. YOLO detections "
                "and centroid motion are uncertain visual evidence; do not claim a completed action such "
                "as pipetting unless evidence supports it. Identify possible protocol deviations as "
                "questions for researcher review, cite timestamps in milliseconds, and never present "
                "inferences as confirmed experimental records.")
        evidence_text = json.dumps(evidence, ensure_ascii=False)
        if provider == "anthropic":
            service = "Claude"
            url = "https://api.anthropic.com/v1/messages"
            headers = {"x-api-key": key, "anthropic-version": "2026-10-21", "Content-Type": "application/json"}
            payload = {"model": self.model_name, "system": instructions, "max_tokens": 1200,
                       "messages": [{"role": "user", "content": evidence_text}]}
        else:
            service = "OpenAI"
            url = "https://api.openai.com/v1/responses"
            headers = {"Authorization": f"Bearer {key}", "Content-Type": "application/json"}
            payload = {"model": self.model_name, "instructions": instructions, "input": evidence_text,
                       "store": False, "max_output_tokens": 1200}
        request = Request(url, data=json.dumps(payload).encode("utf-8"), headers=headers, method="POST")
        try:
            with urlopen(request, timeout=90) as response:
                result = json.loads(response.read().decode("utf-8"))
        except HTTPError as exc:
            details = exc.read(1000).decode("utf-8", errors="replace")
            if not details.strip():
                details = ("The HTTP endpoint returned an empty error body. "
                           "Check API access from this terminal; no provider explanation was supplied.")
            raise ValueError(f"{service} API returned HTTP {exc.code}: {details.replace(key, '[redacted]')}") from exc
        except (URLError, TimeoutError) as exc:
            raise ValueError(f"Could not reach {service} API: {exc}") from exc
        if provider == "anthropic":
            output = "\n".join(block.get("text", "") for block in result.get("content", []) if block.get("type") == "text")
        else:
            output = result.get("output_text")
        if provider == "openai" and not output:
            pieces = []
            for item in result.get("output", []):
                for content in item.get("content", []):
                    if content.get("type") == "output_text":
                        pieces.append(content.get("text", ""))
            output = "\n".join(pieces)
        if not output:
            raise ValueError("The API response contained no summary text.")
        with self.lock:
            self.summary = output
        return output


HISTORY_UPLOAD_SCRIPT = r'''<script>
const bytes = n => n < 1024 ? n + ' B' : n < 1048576 ? (n / 1024).toFixed(1) + ' KB' : (n / 1048576).toFixed(2) + ' MB';
function downloadLink(upload) {
    const a = document.createElement('a');
    a.href = '/recordings/' + upload.device + '/' + upload.filename;
    a.download = '';
    a.textContent = 'Download AVI · ' + upload.filename;
    return a;
}
function renderUploads(uploads) {
    const panel = document.getElementById('upload-progress');
    panel.replaceChildren();
    if (!uploads.length) {
        panel.textContent = 'No video transfers observed since the receiver started.';
        return;
    }
    for (const upload of uploads) {
        const row = document.createElement('div');
        row.className = 'upload-row';
        const bar = document.createElement('progress');
        bar.max = upload.total;
        bar.value = upload.received;
        bar.setAttribute('aria-label', upload.session + ' upload progress');
        const percent = Math.floor(100 * upload.received / upload.total);
        let status = 'Uploading';
        if (upload.state === 'complete') status = 'Complete';
        else if (upload.state === 'failed') status = 'Not saved; retry upload';
        else if (upload.state === 'finalizing') status = 'Validating and saving';
        else if (upload.idle_seconds > 15) status = 'Waiting for data (' + Math.floor(upload.idle_seconds) + ' s idle)';
        const label = document.createElement('div');
        label.textContent = upload.session + ' · Device ' + upload.device + ' · ' + status;
        const detail = document.createElement('small');
        detail.textContent = percent + '% · ' + bytes(upload.received) + ' / ' + bytes(upload.total);
        row.append(label, bar, detail);
        if (upload.state === 'complete' && upload.filename) {
            const link = document.createElement('p');
            link.append(downloadLink(upload));
            row.append(link);
            const placeholder = document.getElementById('video-' + upload.device + '-' + upload.session);
            if (placeholder) placeholder.replaceChildren(downloadLink(upload));
        }
        panel.append(row);
    }
}
async function pollUploads() {
    try {
        const response = await fetch('/api/uploads', {cache: 'no-store'});
        if (!response.ok) throw new Error('Progress unavailable');
        renderUploads((await response.json()).uploads);
        document.getElementById('upload-connection').textContent = '';
    } catch (error) {
        document.getElementById('upload-connection').textContent = 'Receiver unavailable; reconnecting…';
    }
    setTimeout(pollUploads, 2000);
}
pollUploads();
</script>'''


class LiveHandler(Receiver):
    def local_only(self):
        return self.client_address[0] in ("127.0.0.1", "::1")

    def history(self):
        root = self.server.output
        rows = {}
        for file in root.glob("*/*"):
            match = re.fullmatch(r"(S[0-9]{7})-[0-9a-f]{16}\.(txt|avi|wav)", file.name)
            if match and re.fullmatch(r"[0-9a-f]{2,32}", file.parent.name) and file.is_file():
                key = (file.parent.name, match[1])
                rows.setdefault(key, []).append(file)
        parts = ['<!doctype html><meta charset="utf-8"><title>Recording history</title>',
                 '<style>body{font:16px system-ui;max-width:55em;margin:3em auto;padding:1em}'
                 'section{border-top:1px solid #ccc;padding:1em 0}pre{white-space:pre-wrap}'
                 '.upload-row{padding:.8em 0;border-bottom:1px solid #eee}'
                 'progress{display:block;width:100%;height:1.1em;accent-color:#1478a8;margin:.4em 0}'
                 '.upload-row small{color:#42687d;font-variant-numeric:tabular-nums}</style>',
                 '<a href="/">Back to live dashboard</a><h1>Recording history</h1>',
                 '<p>Files received on this laptop. Open a transcript or download a recording.</p>',
                 '<section><h2>Video upload progress</h2><div id="upload-progress">Checking receiver…</div>'
                 '<small id="upload-connection" role="status"></small></section>']
        if not rows:
            parts.append('<p>No recordings received yet.</p>')
        for (device, session), files in sorted(rows.items(), reverse=True):
            parts.append(f'<section><b>{session}</b> · Device {device}')
            for file in sorted(files):
                if file.suffix == ".txt":
                    transcript = escape(file.read_text(encoding="utf-8", errors="replace"))
                    parts.append(f'<details><summary>Transcript · {file.name}</summary>'
                                 f'<pre>{transcript}</pre></details>')
                else:
                    parts.append(f'<p><a href="/recordings/{device}/{file.name}" download>'
                                 f'Download {file.suffix[1:].upper()} · {file.name}</a></p>')
            if not any(file.suffix == ".avi" for file in files):
                parts.append(f'<p id="video-{device}-{session}">Video has not been received on this laptop.</p>')
            parts.append('</section>')
        parts.append(HISTORY_UPLOAD_SCRIPT)
        body = ''.join(parts).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/api/uploads":
            if not self.local_only():
                return self.reply(403, {"error": "Local access only"})
            now = time.monotonic()
            with self.server.video_progress_lock:
                uploads = [dict(item, idle_seconds=max(0, now - item["updated"]))
                           for item in self.server.video_progress.values()]
            for item in uploads:
                item.pop("updated")
            uploads.sort(key=lambda item: (item["state"] == "complete", item["device"], item["session"]))
            return self.reply(200, {"uploads": uploads})
        if self.path == "/history" or self.path.startswith("/recordings/"):
            if not self.local_only():
                return self.reply(403, {"error": "Local access only"})
            if self.path == "/history":
                return self.history()
            match = re.fullmatch(r"/recordings/([0-9a-f]{2,32})/(S[0-9]{7}-[0-9a-f]{16}\.(?:avi|wav))", self.path)
            if not match:
                return self.reply(404, {"error": "Recording not found"})
            path = self.server.output / match[1] / match[2]
            if not path.is_file():
                return self.reply(404, {"error": "Recording not found"})
            with path.open("rb") as stream:
                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Disposition", f'attachment; filename="{path.name}"')
                self.send_header("Content-Length", str(path.stat().st_size))
                self.end_headers()
                shutil.copyfileobj(stream, self.wfile)
            return
        if self.path in ("/", "/index.html", "/api/state", "/mjpeg"):
            if not self.local_only():
                self.reply(403, {"error": "Browser UI is available on this computer only"})
                return
            if self.path in ("/", "/index.html"):
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.end_headers()
                self.wfile.write(UI.encode("utf-8"))
                return
            if self.path == "/api/state":
                self.reply(200, self.server.demo.state())
                return
            self.send_response(200)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.end_headers()
            try:
                while True:
                    with self.server.demo.lock:
                        jpeg = self.server.demo.jpeg
                    if jpeg:
                        self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                                         + str(len(jpeg)).encode() + b"\r\n\r\n" + jpeg + b"\r\n")
                        self.wfile.flush()
                    time.sleep(0.12)
            except (BrokenPipeError, ConnectionResetError, OSError):
                return
        else:
            super().do_GET()

    def do_POST(self):
        if self.path != "/api/summarize" or not self.local_only():
            self.reply(404, {"error": "Not found"})
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if length > 10000:
                raise ValueError("Protocol description is too long.")
            payload = json.loads(self.rfile.read(length) or b"{}")
            summary = self.server.demo.summarize(str(payload.get("protocol", "")))
            self.reply(200, {"summary": summary})
        except (ValueError, json.JSONDecodeError) as exc:
            self.reply(400, {"error": str(exc)})


UI = r'''<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>LabLens Live Demo</title>
<style>body{font:15px system-ui;margin:0;background:#f3f5f7;color:#17212b}header{background:#12354a;color:white;padding:18px 24px}main{display:grid;grid-template-columns:minmax(0,1.4fr) minmax(320px,1fr);gap:16px;padding:16px;max-width:1400px;margin:auto}.card{background:white;border-radius:12px;padding:16px;box-shadow:0 1px 5px #0001}.video{background:#111;min-height:300px;display:grid;place-items:center;border-radius:8px;overflow:hidden}.video img{width:100%;height:auto;max-height:70vh;object-fit:contain}small,.muted{color:#687783}.pill{display:inline-block;padding:5px 10px;border-radius:99px;background:#e9eef2}.grid{display:grid;grid-template-columns:1fr 1fr;gap:16px}.scroll{height:300px;overflow:auto}.row{padding:9px 0;border-bottom:1px solid #e7ebee}button{background:#1478a8;color:white;border:0;padding:10px 14px;border-radius:7px;cursor:pointer}textarea{box-sizing:border-box;width:100%;min-height:90px;padding:10px;border:1px solid #ccd5dc;border-radius:7px}pre{white-space:pre-wrap}.event-time{font-variant-numeric:tabular-nums;color:#42687d}@media(max-width:850px){main,.grid{grid-template-columns:1fr}}.history-button{display:inline-block;background:white;color:#12354a;border-radius:7px;padding:8px 14px;text-decoration:none;font-weight:600}.history-button:hover{text-decoration:underline}</style></head><body>
<style>.device-card{grid-column:1/-1}.device-card h2{margin:0 0 10px}.device-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(240px,1fr));gap:12px}.device-tile{background:#f3f5f7;border:1px solid #e1e6ea;border-radius:9px;padding:12px}.device-phase{font-size:19px;font-weight:700;margin:5px 0}.device-tile[data-tone="ready"] .device-phase{color:#187549}.device-tile[data-tone="busy"] .device-phase{color:#a35e08}.device-tile[data-tone="recording"] .device-phase,.device-tile[data-tone="error"] .device-phase{color:#bd3434}.device-tile[data-tone="offline"] .device-phase{color:#687783}.upload-mode{font-weight:600}.device-ready{margin:7px 0 0}.device-tile small{display:block;margin-top:6px}header .pill{color:#12354a}</style>
<header><b>LabLens</b> · Live procedure demo <span id="status" class="pill">Waiting for camera…</span> · <a class="history-button" href="/history" target="_blank" rel="noopener">Recording history ↗</a></header><main>
<section class="card device-card"><h2>Device status</h2><div id="device-status" class="device-grid"><p class="muted">Waiting for device status. Connect the board to Wi-Fi and run wifi_test.</p></div></section>
<style>.cv-badge{display:inline-block;border-radius:6px;padding:2px 7px;font-weight:650;font-size:12px}.cv-confirmed{color:#146638;background:#dff5e7}.cv-tentative{color:#805600;background:#fff2c5}.cv-rejected{color:#a82029;background:#ffe3e6}.cv-legend{display:flex;gap:6px;flex-wrap:wrap;margin:10px 0}.cv-confidence{display:block;margin-top:4px;font-size:12px;color:#687783}</style>
<section class="card"><h2>Camera and CV</h2><div class="video"><img src="/mjpeg" alt="Waiting for ESP32 camera frames"></div><div class="cv-legend"><span class="cv-badge cv-confirmed">✓ Confirmed</span><span class="cv-badge cv-tentative">? Tentative</span><span class="cv-badge cv-rejected">× Rejected</span></div><p class="muted">CV runs on this laptop. Green requires a score ≥55%, at least 3 qualifying observations in the last 5 processed frames, and mean ≥55%. Confidence ranges are observed minimum–maximum scores, not statistical intervals. Session time is milliseconds from recording start.</p><div id="meta" class="muted"></div><h3>Timestamped detections and motion</h3><div id="events" class="scroll"></div></section>
<section><div class="card"><h2>Procedure insight</h2><label for="protocol">Protocol (optional)</label><textarea id="protocol" placeholder="Paste the expected steps to compare against observations…"></textarea><p><button id="summarize">Generate AI summary</button> <small>Uses the configured Claude or OpenAI API key on this computer; transcript and CV events are sent to that provider when clicked.</small></p><pre id="summary" class="muted">Summary will appear here.</pre></div><div class="card" style="margin-top:16px"><h2>Transcript</h2><div id="transcript" class="scroll muted">Waiting for the session transcript upload (it arrives after recording stops).</div></div></section></main>
<script>
const esc=s=>String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
function renderDevices(statuses){
  document.querySelector('#device-status').innerHTML=statuses.length?statuses.map(d=>{
    const error=[2,4,6,8,9,14].includes(d.state);
    const tone=!d.online?'offline':d.ready?'ready':error?'error':d.state===7?'recording':'busy';
    const phase=!d.online?'Offline / status stale':d.state===13&&d.uploads_paused?'Pausing uploads':d.label;
    const action=!d.online?'Last known state: '+d.label:d.ready?'Ready to record':d.state===7?'Recording in progress — press D0 to stop':d.state===13&&d.uploads_paused?'Waiting for upload cleanup':'Not ready for a new recording';
    const uploads=d.online?(d.uploads_paused?'Paused — files retained on SD':'Enabled'):'Unknown (last known: '+(d.uploads_paused?'paused':'enabled')+')';
    return `<div class="device-tile" data-tone="${tone}"><small>Device ${esc(d.device_id)}</small><div class="device-phase">${esc(phase)}</div><div class="upload-mode">Uploads: ${esc(uploads)}</div><p class="device-ready">${esc(action)}</p><small>Last update: ${esc(d.age_seconds)}s ago</small></div>`;
  }).join(''):'<p class="muted">Waiting for device status. Connect the board to Wi-Fi and run wifi_test.</p>';
}
function renderEvent(e){
  const quality=['confirmed','tentative','rejected'].includes(e.confirmation)?e.confirmation:null;
  const badges={confirmed:'✓ Confirmed',tentative:'? Tentative',rejected:'× Rejected'};
  const badge=quality?`<span class="cv-badge cv-${quality}">${badges[quality]}</span>`:'';
  const pct=n=>Number.isFinite(n)?(n*100).toFixed(0)+'%':'—';
  const range=Array.isArray(e.confidence_range)?e.confidence_range.map(pct).join('–'):'—';
  const detail=quality?`<small class="cv-confidence">Score ${pct(e.confidence)} · Mean ${pct(e.mean_confidence)} · Range ${range} · ${esc(e.support_frames)}/${esc(e.window_frames)} qualifying frames${e.type==='object_moved'?' · Motion score = weaker endpoint':''}</small>`:'';
  const motion=e.type==='object_moved'&&Number.isFinite(e.displacement_fraction)?' · '+(100*e.displacement_fraction).toFixed(1)+'% frame-diagonal displacement':'';
  return `<div class="row"><span class="event-time">${(e.timestamp_ms/1000).toFixed(3)}s</span> · ${esc(e.type)}${e.label?' · '+esc(e.label):''}${e.track_id!=null?' · track '+esc(e.track_id):''}${motion} ${badge}${detail}</div>`;
}
function render(s){
  let status=document.querySelector('#status');status.textContent=s.active?'Camera preview · '+s.session_id:(s.session_id?'Last camera session · '+s.session_id:'Waiting for camera…');
  renderDevices(s.device_statuses||[]);
  document.querySelector('#meta').textContent=(s.model_loaded?'Model: '+s.model:'No CV model loaded; showing camera only')+(s.error?' · '+s.error:'');
  let ev=[...s.events].reverse();document.querySelector('#events').innerHTML=ev.length?ev.map(renderEvent).join(''):'No CV events yet.';
  document.querySelector('#transcript').innerHTML=s.transcript.length?s.transcript.map(t=>`<div class="row"><span class="event-time">${(t.timestamp_ms/1000).toFixed(3)}–${(t.end_timestamp_ms/1000).toFixed(3)}s</span> · ${esc(t.text || "(no recognized speech)")}<br><small>Confirmed observations: ${esc(Object.entries(t.detection_counts || {}).map(([label,n])=>label+" × "+n).join(", ") || "None in this window")}</small></div>`).join(''):(s.transcript_file?'No timestamped segments parsed.':'Transcript appears after device upload completes.');
  if(s.summary)document.querySelector('#summary').textContent=s.summary;
}
async function poll(){try{let r=await fetch('/api/state',{cache:'no-store'});render(await r.json())}catch(e){document.querySelector('#device-status').textContent='Dashboard connection lost; device status unknown.'}setTimeout(poll,700)}
poll();document.querySelector('#summarize').onclick=async()=>{let b=document.querySelector('#summarize'),out=document.querySelector('#summary');b.disabled=true;out.textContent='Generating…';try{let r=await fetch('/api/summarize',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({protocol:document.querySelector('#protocol').value})});let j=await r.json();out.textContent=j.summary||j.error||'Request failed'}catch(e){out.textContent=String(e)}finally{b.disabled=false}};
</script></body></html>'''


def udp_listener(demo, host, port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2 * 1024 * 1024)
    sock.bind((host, port))
    print(f"Live camera UDP listener on {host}:{port}", flush=True)
    assemblers = OrderedDict()
    while True:
        try:
            packet, _ = sock.recvfrom(1600)
            demo.accept_packet(packet, assemblers)
        except OSError as exc:
            print(f"UDP receiver stopped: {exc}", flush=True)
            return


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="0.0.0.0", help="network interface for device uploads/UDP")
    parser.add_argument("--port", type=int, default=8080, help="existing transcript upload port")
    parser.add_argument("--udp-port", type=int, default=8081)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[1] / "output/transcripts/wifi")
    parser.add_argument("--model", type=Path, help="trained YOLO checkpoint (.pt); omit for camera-only preview")
    parser.add_argument("--provider", choices=("anthropic", "openai"),
                        default="anthropic" if os.environ.get("ANTHROPIC_API_KEY", "").strip() else "openai",
                        help="AI summary provider (defaults to Claude if ANTHROPIC_API_KEY is set)")
    parser.add_argument("--model-name", help="AI summary model; defaults to the selected provider's model")
    args = parser.parse_args()
    try:
        token = load_upload_token()
    except ValueError as exc:
        parser.error(str(exc))
    if not re.fullmatch(r"[0-9a-f]{32}", token):
        parser.error("Live preview expects the receiver's 32-character hex token")
    if args.model and not args.model.is_file():
        parser.error(f"CV checkpoint not found: {args.model}")
    demo = LiveDemo(token, args.output, args.model, args.model_name, args.provider)
    server = make_server(args.bind, args.port, args.output, token)
    server.RequestHandlerClass = LiveHandler
    server.demo = demo
    threading.Thread(target=udp_listener, args=(demo, args.bind, args.udp_port), daemon=True).start()
    print(f"Browser UI: http://127.0.0.1:{args.port}/", flush=True)
    print(f"Token file: {TOKEN_FILE}; fingerprint: {fingerprint(token)}", flush=True)
    print(f"AI summary provider: {demo.summary_provider} ({demo.model_name})", flush=True)
    print(f"Receiver token for wifi_setup (keep private): {token}", flush=True)
    print("Device receiver: HTTP", args.port, "UDP", args.udp_port, "(keep this process running)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("Stopping LabLens live demo.", flush=True)
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
