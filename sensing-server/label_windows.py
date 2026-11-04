"""Export vision windows fully contained in manually reviewed annotation spans."""
import argparse
import json
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events", type=Path)
    parser.add_argument("annotations", type=Path, help="JSON list: boot_id, start_us, end_us, label")
    parser.add_argument("output", type=Path)
    parser.add_argument("--group", required=True, help="Same group for all clips from one recording/operator session")
    args = parser.parse_args()
    spans = json.loads(args.annotations.read_text(encoding="utf-8"))
    for span in spans:
        if (not isinstance(span.get("label"), str) or not span["label"] or
                not isinstance(span.get("boot_id"), str) or
                not isinstance(span.get("start_us"), int) or not isinstance(span.get("end_us"), int) or
                not 0 <= span["start_us"] < span["end_us"]):
            parser.error("Invalid annotation span")
    rows = []
    for line in args.events.read_text(encoding="utf-8").splitlines():
        item = json.loads(line)
        if item.get("kind") != "vision" or not item.get("features"):
            continue
        matches = [span for span in spans if span["boot_id"] == item["boot_id"] and
                   span["start_us"] <= item["window_start_us"] and
                   item["window_end_us"] <= span["end_us"]]
        if len(matches) > 1:
            parser.error("Overlapping annotations would assign multiple labels to a window")
        if matches:
            rows.append({"features": item["features"], "label": matches[0]["label"],
                         "recording_group": args.group})
    args.output.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
    print(f"Exported {len(rows)} reviewed windows")


if __name__ == "__main__":
    main()
