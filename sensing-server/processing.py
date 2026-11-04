"""Local transcription and temporal motion features. No pretrained pipetting claim."""
from collections import deque
import json
import os
from pathlib import Path

FEATURE_NAMES = [f"{stat}_{name}" for stat in ("mean", "std") for name in
                 ("difference", "moving_fraction", "cx", "cy", "dx", "dy", "brightness", "edges")]


def rgb565be_to_jpeg(raw):
    """Fixed QVGA OV3660 wire format: high byte first, RGB565."""
    import cv2
    import numpy as np
    if len(raw) != 320 * 240 * 2:
        raise ValueError("Expected 320x240 RGB565BE frame")
    pixels = np.frombuffer(raw, dtype=">u2").reshape(240, 320)
    red = (((pixels >> 11) & 31) * 255 // 31).astype(np.uint8)
    green = (((pixels >> 5) & 63) * 255 // 63).astype(np.uint8)
    blue = ((pixels & 31) * 255 // 31).astype(np.uint8)
    ok, jpeg = cv2.imencode(".jpg", np.dstack((blue, green, red)), [cv2.IMWRITE_JPEG_QUALITY, 85])
    if not ok:
        raise ValueError("JPEG conversion failed")
    return jpeg.tobytes()


class MotionProcessor:
    def __init__(self, model_path=None, threshold=0.75):
        import cv2
        import numpy as np
        self.cv2, self.np = cv2, np
        self.previous = None
        self.previous_center = None
        self.previous_us = None
        self.history = deque(maxlen=60)
        self.model = None
        self.threshold = threshold
        if model_path:
            self.model = json.loads(Path(model_path).read_text(encoding="utf-8"))
            m = self.model
            count = len(FEATURE_NAMES)
            if (m.get("feature_names") != FEATURE_NAMES or
                    np.shape(m.get("mean")) != (count,) or
                    np.shape(m.get("scale")) != (count,) or
                    np.shape(m.get("weights")) != (len(m.get("classes", [])), count) or
                    np.shape(m.get("bias")) != (len(m.get("classes", [])),) or
                    len(m["classes"]) < 2 or np.any(np.array(m["scale"]) <= 0)):
                raise ValueError("Invalid motion model schema")
            for field in ("mean", "scale", "weights", "bias"):
                if not np.isfinite(np.array(m[field])).all():
                    raise ValueError("Non-finite model parameters")

    def frame(self, jpeg, capture_us):
        cv, np = self.cv2, self.np
        encoded = np.frombuffer(jpeg, dtype=np.uint8)
        image = cv.imdecode(encoded, cv.IMREAD_GRAYSCALE)
        if image is None:
            raise ValueError("Invalid JPEG")
        small = cv.GaussianBlur(cv.resize(image, (96, 96)), (5, 5), 0)
        if self.previous_us is not None and capture_us <= self.previous_us:
            raise ValueError("Frame capture time must increase")
        # A long gap starts a new temporal window; do not infer across missing video.
        if self.previous_us is None or capture_us - self.previous_us > 750_000:
            self.previous = small
            self.previous_us = capture_us
            self.previous_center = None
            self.history.clear()
            return {"label": "warming_up", "features": None}
        delta = cv.absdiff(small, self.previous)
        mask = delta > 18
        fraction = float(mask.mean())
        ys, xs = np.nonzero(mask)
        center = (float(xs.mean() / 95), float(ys.mean() / 95)) if len(xs) else (0.5, 0.5)
        dt = (capture_us - self.previous_us) / 1_000_000
        velocity = ((center[0] - self.previous_center[0]) / dt,
                    (center[1] - self.previous_center[1]) / dt) if self.previous_center else (0, 0)
        values = [float(delta.mean() / 255), fraction, *center, *velocity,
                  float(small.mean() / 255), float((cv.Canny(small, 50, 100) > 0).mean())]
        self.previous, self.previous_center, self.previous_us = small, center, capture_us
        self.history.append((capture_us, values))
        while self.history and capture_us - self.history[0][0] > 2_000_000:
            self.history.popleft()
        if len(self.history) < 3 or capture_us - self.history[0][0] < 1_000_000:
            return {"label": "warming_up", "features": None}
        matrix = np.array([item[1] for item in self.history])
        features = np.concatenate((matrix.mean(axis=0), matrix.std(axis=0)))
        result = {"label": "motion" if fraction > 0.015 else "idle",
                  "features": features.tolist(), "window_start_us": self.history[0][0],
                  "window_end_us": capture_us, "trained_classifier": False}
        if self.model:
            m = self.model
            normalized = (features - np.array(m["mean"])) / np.array(m["scale"])
            logits = np.array(m["weights"]) @ normalized + np.array(m["bias"])
            probs = np.exp(logits - logits.max())
            probs /= probs.sum()
            index = int(probs.argmax())
            confidence = float(probs[index])
            result.update(label=m["classes"][index] if confidence >= self.threshold else "unknown",
                          confidence=confidence, trained_classifier=True)
        return result


class Transcriber:
    def __init__(self, model="tiny.en"):
        os.environ.setdefault("HF_HOME", str(Path(__file__).parent / "models" / "huggingface"))
        from faster_whisper import WhisperModel
        self.model = WhisperModel(model, device="cpu", compute_type="int8")

    def transcribe(self, wav_path):
        segments, info = self.model.transcribe(str(wav_path), vad_filter=True, beam_size=5)
        return {"language": info.language, "segments": [
            {"start_s": s.start, "end_s": s.end, "text": s.text.strip()}
            for s in segments]}
