"""Confidence policy for live LabLens tracking; scores are not calibrated probabilities."""
from collections import deque
import math


DETECTOR_FLOOR = 0.25
CONFIRM_THRESHOLD = 0.55
WINDOW_FRAMES = 5
REQUIRED_FRAMES = 3
QUALITY_ORDER = {"rejected": 0, "tentative": 1, "confirmed": 2}
COLORS = {"rejected": (55, 55, 240), "tentative": (0, 215, 255), "confirmed": (55, 210, 65)}


class TrackConfidence:
    def __init__(self):
        self.frame = 0
        self.tracks = {}

    def advance(self):
        """Advance once per processed frame, even when no boxes are detected."""
        self.frame += 1
        for track, (_, samples) in list(self.tracks.items()):
            while samples and samples[0][0] <= self.frame - WINDOW_FRAMES:
                samples.popleft()
            if not samples:
                del self.tracks[track]

    def observe(self, track_id, label, score):
        samples = deque([(self.frame, score)])
        if track_id is not None:
            old = self.tracks.get(track_id)
            if old and old[0] == label:
                samples = old[1]
                if samples and samples[-1][0] == self.frame:
                    samples.pop()  # A repeated observation cannot count as another frame.
                samples.append((self.frame, score))
            self.tracks[track_id] = (label, samples)
        values = [value for _, value in samples]
        mean = math.fsum(values) / len(values)
        support = sum(value >= CONFIRM_THRESHOLD for value in values)
        if score < CONFIRM_THRESHOLD:
            quality = "rejected"
        elif track_id is not None and support >= REQUIRED_FRAMES and mean >= CONFIRM_THRESHOLD:
            quality = "confirmed"
        else:
            quality = "tentative"
        return {
            "confidence": round(score, 4), "mean_confidence": round(mean, 4),
            "confidence_range": [round(min(values), 4), round(max(values), 4)],
            "observed_frames": len(values), "support_frames": support,
            "window_frames": WINDOW_FRAMES, "confirmation": quality,
        }


def motion_confidence(previous, current):
    """A motion event cannot be stronger evidence than either endpoint."""
    result = {key: current[key] for key in ("mean_confidence", "confidence_range",
              "observed_frames", "support_frames", "window_frames")}
    result["confidence"] = min(previous["confidence"], current["confidence"])
    result["confirmation"] = min((previous["confirmation"], current["confirmation"]),
                                 key=QUALITY_ORDER.get)
    return result


def draw_indicator(cv2, image, x, y, quality):
    """Draw an icon rather than relying on OpenCV's ASCII-only text font."""
    color = COLORS[quality]
    cv2.rectangle(image, (x, y), (x + 14, y + 14), (22, 22, 22), -1)
    if quality == "confirmed":
        cv2.line(image, (x + 2, y + 7), (x + 6, y + 11), color, 2, cv2.LINE_AA)
        cv2.line(image, (x + 6, y + 11), (x + 12, y + 3), color, 2, cv2.LINE_AA)
    elif quality == "tentative":
        cv2.putText(image, "?", (x + 3, y + 11), cv2.FONT_HERSHEY_SIMPLEX, .42, color, 1, cv2.LINE_AA)
    else:
        cv2.line(image, (x + 3, y + 3), (x + 11, y + 11), color, 2, cv2.LINE_AA)
        cv2.line(image, (x + 3, y + 11), (x + 11, y + 3), color, 2, cv2.LINE_AA)


def draw_detection(cv2, image, event):
    height, width = image.shape[:2]
    x1, y1, x2, y2 = map(int, event["bbox_xyxy"])
    x1, x2 = max(0, min(width - 1, x1)), max(0, min(width - 1, x2))
    y1, y2 = max(0, min(height - 1, y1)), max(0, min(height - 1, y2))
    quality = event["confirmation"]
    color = COLORS[quality]
    cv2.rectangle(image, (x1, y1), (x2, y2), color, 2)
    lo, hi = event["confidence_range"]
    lines = [f'{event["label"]} {event["confidence"]:.0%}',
             f'avg {event["mean_confidence"]:.0%} [{lo:.0%}-{hi:.0%}] {event["support_frames"]}/{WINDOW_FRAMES}']
    scale = .36
    font = cv2.FONT_HERSHEY_SIMPLEX
    box_width = min(width, max(cv2.getTextSize(line, font, scale, 1)[0][0] for line in lines) + 20)
    x = max(0, min(x1, width - box_width))
    y = y1 - 30 if y1 >= 30 else min(y2 + 1, max(0, height - 30))
    cv2.rectangle(image, (x, y), (x + box_width, y + 28), (22, 22, 22), -1)
    draw_indicator(cv2, image, x + 2, y + 1, quality)
    for i, line in enumerate(lines):
        cv2.putText(image, line, (x + 18, y + 11 + i * 12), font, scale, color, 1, cv2.LINE_AA)


def draw_motion(cv2, image, old_center, center, quality):
    start = tuple(map(int, old_center))
    end = tuple(map(int, center))
    cv2.arrowedLine(image, start, end, COLORS[quality], 2, cv2.LINE_AA, tipLength=.25)
    x = max(0, min(image.shape[1] - 15, end[0]))
    y = max(0, min(image.shape[0] - 15, end[1]))
    draw_indicator(cv2, image, x, y, quality)
