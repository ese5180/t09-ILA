"""Merge LabLens transcript segments and CV observations on session time."""
import argparse
import json
from pathlib import Path
import re


SESSION_RE = re.compile(r"(S[0-9]{7})")
SEGMENT_RE = re.compile(r"^\[(\d+)\.(\d{3}) - (\d+)\.(\d{3}) s\]\s*(.*)$")
VIDEO_OFFSET_RE = re.compile(r"^Video start offset:\s*(\d+)\s*ms\s*$", re.MULTILINE)


def session_id(path):
    match = SESSION_RE.search(path.name)
    if not match:
        raise ValueError(f"could not find LabLens session ID in {path.name}")
    return match.group(1)


def seconds_ms(seconds, milliseconds):
    return int(seconds) * 1000 + int(milliseconds)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("transcript", type=Path, help="paired LabLens .TXT transcript")
    parser.add_argument("events", type=Path, help="CV .events.jsonl from cv_analyze_video.py")
    parser.add_argument("--output", type=Path,
                        help="output path (default: <transcript>.timeline.jsonl)")
    args = parser.parse_args()

    try:
        if not args.transcript.is_file():
            raise ValueError(f"transcript not found: {args.transcript}")
        if not args.events.is_file():
            raise ValueError(f"CV events not found: {args.events}")
        transcript_id = session_id(args.transcript)
        events_id = session_id(args.events)
        if transcript_id != events_id:
            raise ValueError(f"session IDs do not match: {transcript_id} vs {events_id}")

        transcript_text = args.transcript.read_text(encoding="utf-8")
        offset = VIDEO_OFFSET_RE.search(transcript_text)
        if not offset:
            raise ValueError("transcript has no Video start offset metadata")
        transcript_offset_ms = int(offset.group(1))

        cv_records = [json.loads(line) for line in args.events.read_text(encoding="utf-8").splitlines()
                      if line.strip()]
        info = next((record for record in cv_records if record.get("type") == "session_info"), None)
        if not info or info.get("session_id") != transcript_id:
            raise ValueError("CV events are missing matching session_info")
        if info.get("timestamp_basis", "").startswith("session elapsed") is False:
            raise ValueError("CV events use video-relative time; rerun analysis with --transcript")
        if info.get("video_start_offset_ms") != transcript_offset_ms:
            raise ValueError("transcript and CV events have different video start offsets")

        timeline = [{
            "schema_version": 1,
            "type": "timeline_info",
            "session_id": transcript_id,
            "timestamp_basis": "milliseconds since LabLens recording start",
            "transcript_file": args.transcript.name,
            "cv_events_file": args.events.name,
            "video_start_offset_ms": transcript_offset_ms,
        }]
        for line in transcript_text.splitlines():
            match = SEGMENT_RE.match(line)
            if match:
                start_ms = seconds_ms(match.group(1), match.group(2))
                end_ms = seconds_ms(match.group(3), match.group(4))
                timeline.append({
                    "schema_version": 1,
                    "type": "transcript_segment",
                    "session_id": transcript_id,
                    "timestamp_ms": start_ms,
                    "end_timestamp_ms": end_ms,
                    "text": match.group(5),
                })
        timeline.extend(record for record in cv_records if record.get("type") != "session_info")
        timeline[1:] = sorted(timeline[1:], key=lambda record: record.get("timestamp_ms", 0))

        output = args.output or args.transcript.with_name(args.transcript.stem + ".timeline.jsonl")
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open("w", encoding="utf-8") as stream:
            for record in timeline:
                stream.write(json.dumps(record, separators=(",", ":")) + "\n")
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        parser.error(str(exc))

    print(f"Wrote {len(timeline) - 1} timeline records to {output}")


if __name__ == "__main__":
    main()
