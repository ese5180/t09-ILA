"""Download and unpack the public ChemEq25 YOLO object-detection dataset."""
import argparse
import json
from pathlib import Path
import subprocess
import shutil
import urllib.request
import zipfile


FIGSHARE_API = "https://api.figshare.com/v2/articles/29110433"
DEFAULT_OUTPUT = Path(__file__).resolve().parents[1] / "output" / "cv" / "chemeq25"
ATTRIBUTION = """ChemEq25 dataset
Source: https://doi.org/10.6084/m9.figshare.29110433.v3
Paper: https://doi.org/10.1038/s41597-025-05952-3
License: CC BY 4.0
Downloaded files are data assets; do not commit them to the repository.
"""


def download(url, destination):
    request = urllib.request.Request(url, headers={"User-Agent": "LabLens-CV-prototype/1.0"})
    with urllib.request.urlopen(request, timeout=60) as response, destination.open("wb") as output:
        shutil.copyfileobj(response, output)


def safe_extract(archive, destination):
    destination.mkdir(parents=True, exist_ok=True)
    root = destination.resolve()
    if zipfile.is_zipfile(archive):
        with zipfile.ZipFile(archive) as bundle:
            for member in bundle.infolist():
                target = (destination / member.filename).resolve()
                if target != root and root not in target.parents:
                    raise ValueError(f"Unsafe path in dataset archive: {member.filename}")
            bundle.extractall(destination)
        return

    # Figshare currently publishes ChemEq25 as RAR. macOS ships bsdtar, which
    # can read this RAR5 archive; validate member paths before extraction.
    listing = subprocess.run(["bsdtar", "-tf", str(archive)], check=True,
                             capture_output=True, text=True).stdout.splitlines()
    for name in listing:
        target = (destination / name).resolve()
        if target != root and root not in target.parents:
            raise ValueError(f"Unsafe path in dataset archive: {name}")
    subprocess.run(["bsdtar", "-xf", str(archive), "-C", str(destination)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT,
                        help=f"Dataset directory (default: {DEFAULT_OUTPUT})")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)

    request = urllib.request.Request(FIGSHARE_API, headers={"User-Agent": "LabLens-CV-prototype/1.0"})
    with urllib.request.urlopen(request, timeout=30) as response:
        metadata = json.load(response)

    files = metadata.get("files", [])
    if not files:
        parser.error("Figshare returned no files for ChemEq25")

    for item in files:
        filename = Path(item["name"]).name
        archive = args.output / filename
        if archive.exists() and archive.stat().st_size == item.get("size"):
            print(f"Already downloaded: {archive}")
        else:
            print(f"Downloading {filename} ({item.get('size', 0):,} bytes)")
            download(item["download_url"], archive)
        if zipfile.is_zipfile(archive) or archive.suffix.lower() == ".rar":
            print(f"Extracting {archive.name}")
            safe_extract(archive, args.output / "dataset")

    (args.output / "DATASET_SOURCE.txt").write_text(ATTRIBUTION, encoding="utf-8")
    yamls = list(args.output.rglob("data.yaml"))
    if yamls:
        print(f"YOLO dataset config: {yamls[0]}")
    else:
        print("No data.yaml found; inspect the extracted train/valid/test folders before training.")
    print(f"Dataset files are under {args.output}")


if __name__ == "__main__":
    main()
