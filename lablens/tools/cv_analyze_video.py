"""Run object detection and lightweight track-motion analysis on a LabLens AVI.

This laptop-side tool writes one JSON object per detection or tracked movement.
Pass the paired transcript to map video-relative timestamps onto the recording's
session clock. Detector scores describe object detections; movement records are
geometric observations, not recognized actions such as "picked up" or "pipetted".
"""
import argparse
import json
import math
from pathlib import Path
import re


SESSION_RE = re.compile(r"(S[0-9]{7})")
VIDEO_OFFSET_RE = re.compile(r"^Video start offset:\s*(\d+)\s*ms\s*$", re.MULTILINE)


def clamp01(value):
    return max(0.0, min(1.0, float(value)))


def get_session_id(video_path):
    match = SESSION_RE.search(video_path.name)
    return match.group(1) if match else video_path.stem


def get_video_start_offset(transcript_path, session_id):
    if transcript_path is None:
        return None
    if not transcript_path.is_file():
        raise ValueError(f"transcript not found: {transcript_path}")
    transcript_session = get_session_id(transcript_path)
    if transcript_session != session_id:
        raise ValueError(f"transcript session {transcript_session} does not match video session {session_id}")
    match = VIDEO_OFFSET_RE.search(transcript_path.read_text(encoding="utf-8"))
    if not match:
        raise ValueError("transcript has no 'Video start offset' metadata; rebuild/record with updated firmware")
    return int(match.group(1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path, help="A completed LabLens .AVI session")
    parser.add_argument("--model", required=True,
                        help="Ultralytics model/checkpoint, preferably trained on lab objects")
    parser.add_argument("--transcript", type=Path,
                        help="matching LabLens TXT transcript; enables session-clock timestamps")
    parser.add_argument("--output", type=Path,
                        help="Output JSONL path (default: <video>.events.jsonl)")
    parser.add_argument("--frame-stride", type=int, default=1,
                        help="Run detection on every Nth video frame (default: 1)")
    parser.add_argument("--min-motion-fraction", type=float, default=0.025,
                        help="Emit movement when a track moves this fraction of frame diagonal")
    args = parser.parse_args()

    if not args.video.is_file():
        parser.error(f"video not found: {args.video}")
    if args.frame_stride < 1:
        parser.error("--frame-stride must be at least 1")
    if not 0.0 <= args.min_motion_fraction <= 1.0:
        parser.error("--min-motion-fraction must be between 0 and 1")
    session_id = get_session_id(args.video)
    try:
        video_offset_ms = get_video_start_offset(args.transcript, session_id)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))

    try:
        import cv2
        from ultralytics import YOLO
    except ImportError as exc:
        parser.error("install the optional laptop dependencies with: "
                     "python -m pip install ultralytics opencv-python "
                     f"(import error: {exc})")

    detector = YOLO(args.model)
    capture = cv2.VideoCapture(str(args.video))
    if not capture.isOpened():
        parser.error(f"could not open video: {args.video}")

    fps = float(capture.get(cv2.CAP_PROP_FPS))
    width = int(capture.get(cv2.CAP_PROP_FRAME_WIDTH))
    height = int(capture.get(cv2.CAP_PROP_FRAME_HEIGHT))
    if not math.isfinite(fps) or fps <= 0 or width <= 0 or height <= 0:
        capture.release()
        parser.error("video has invalid frame rate or dimensions")

    output = args.output or args.video.with_name(args.video.stem + ".events.jsonl")
    output.parent.mkdir(parents=True, exist_ok=True)
    previous_centers = {}
    frame_index = detection_count = movement_count = 0
    diagonal = math.hypot(width, height)

    try:
        with output.open("w", encoding="utf-8") as stream:
            def write_record(record):
                stream.write(json.dumps(record, separators=(",", ":")) + "\n")

            write_record({
                "schema_version": 1,
                "type": "session_info",
                "session_id": session_id,
                "video": args.video.name,
                "fps": fps,
                "width": width,
                "height": height,
                "video_start_offset_ms": video_offset_ms,
                "timestamp_basis": ("session elapsed milliseconds; transcript recording start"
                                    if video_offset_ms is not None else
                                    "video elapsed milliseconds; first saved frame is zero"),
            })

            while True:
                ok, frame = capture.read()
                if not ok:
                    break

                if frame_index % args.frame_stride == 0:
                    # persist=True lets the track IDs continue across these frames.
                    result = detector.track(frame, persist=True, verbose=False)[0]
                    video_timestamp_ms = round(frame_index * 1000.0 / fps)
                    timestamp_ms = video_timestamp_ms + (video_offset_ms or 0)
                    boxes = result.boxes
                    if boxes is not None:
                        ids = boxes.id
                        for index, box in enumerate(boxes):
                            coords = [float(v) for v in box.xyxy[0].tolist()]
                            x1, y1, x2, y2 = coords
                            class_id = int(box.cls[0].item())
                            label = str(result.names[class_id])
                            confidence = float(box.conf[0].item())
                            track_id = int(ids[index].item()) if ids is not None else None
                            center = ((x1 + x2) / 2.0, (y1 + y2) / 2.0)
                            normalized_box = [
                                clamp01(x1 / width), clamp01(y1 / height),
                                clamp01(x2 / width), clamp01(y2 / height),
                            ]
                            write_record({
                                "schema_version": 1,
                                "type": "detection",
                                "session_id": session_id,
                                "timestamp_ms": timestamp_ms,
                                "video_timestamp_ms": video_timestamp_ms,
                                "label": label,
                                "confidence": round(confidence, 5),
                                "track_id": track_id,
                                "bbox_norm": [round(v, 5) for v in normalized_box],
                            })
                            detection_count += 1

                            if track_id is not None:
                                old = previous_centers.get(track_id)
                                if old is not None and old[0] == label:
                                    distance_px = math.hypot(center[0] - old[1], center[1] - old[2])
                                    fraction = distance_px / diagonal
                                    if fraction >= args.min_motion_fraction:
                                        write_record({
                                            "schema_version": 1,
                                            "type": "object_moved",
                                            "session_id": session_id,
                                            "timestamp_ms": timestamp_ms,
                                            "video_timestamp_ms": video_timestamp_ms,
                                            "label": label,
                                            "confidence": round(confidence, 5),
                                            "track_id": track_id,
                                            "from_center_norm": [round(old[1] / width, 5),
                                                                  round(old[2] / height, 5)],
                                            "to_center_norm": [round(center[0] / width, 5),
                                                                round(center[1] / height, 5)],
                                            "displacement_fraction": round(fraction, 5),
                                        })
                                        movement_count += 1
                                previous_centers[track_id] = (label, center[0], center[1])

                frame_index += 1
    finally:
        capture.release()

    print(f"Analyzed {frame_index} frames; wrote {detection_count} detections and "
          f"{movement_count} movement observations to {output}")


if __name__ == "__main__":
    main()
