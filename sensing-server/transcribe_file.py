"""Transcribe an existing recording locally using the same receiver pipeline."""
import argparse
import json
from pathlib import Path
from processing import Transcriber


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audio", type=Path)
    parser.add_argument("--model", default="tiny.en")
    args = parser.parse_args()
    if not args.audio.is_file():
        parser.error("Audio file does not exist")
    print(json.dumps(Transcriber(args.model).transcribe(args.audio), indent=2))


if __name__ == "__main__":
    main()
