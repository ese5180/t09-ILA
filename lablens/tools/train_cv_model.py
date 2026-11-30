"""Fine-tune a small Ultralytics YOLO model on a YOLO-format lab dataset."""
import argparse
import json
from pathlib import Path


DEFAULT_PROJECT = Path(__file__).resolve().parents[1] / "output" / "cv" / "training"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True,
                        help="Dataset data.yaml (train/val paths and class names)")
    parser.add_argument("--weights", default="yolo11n.pt",
                        help="Small pretrained Ultralytics checkpoint (default: yolo11n.pt)")
    parser.add_argument("--epochs", type=int, default=30)
    parser.add_argument("--imgsz", type=int, default=320,
                        help="Training image size; lower uses less memory")
    parser.add_argument("--batch", type=int, default=8)
    parser.add_argument("--device", default="cpu",
                        help="cpu, mps, or cuda device (default: cpu)")
    parser.add_argument("--project", type=Path, default=DEFAULT_PROJECT)
    parser.add_argument("--name", default="chemeq25-yolo11n")
    args = parser.parse_args()

    if not args.data.is_file():
        parser.error(f"dataset config not found: {args.data}")
    if args.epochs < 1 or args.imgsz < 32 or args.batch < 1:
        parser.error("epochs, image size, and batch must be positive (image size >= 32)")

    try:
        from ultralytics import YOLO
        from ultralytics.utils import YAML
    except ImportError as exc:
        parser.error("install the optional CV dependencies with: "
                     "python -m pip install ultralytics opencv-python "
                     f"(import error: {exc})")

    try:
        dataset = YAML.load(args.data)
    except (OSError, ValueError) as exc:
        parser.error(f"could not read dataset YAML: {exc}")
    names = dataset.get("names") if isinstance(dataset, dict) else None
    if not names:
        parser.error("dataset YAML must provide class names")

    # Dataset archives can contain a Roboflow YAML with paths from its original
    # export environment. Rebuild the paths from the extracted YOLO folder tree.
    candidates = [args.data.resolve().parent, *args.data.resolve().parents]
    dataset_root = next((root for root in candidates
                         if (root / "train" / "images").is_dir()
                         and (root / "valid" / "images").is_dir()), None)
    if dataset_root is None:
        dataset_root = next((train_dir.parent for train_dir in args.data.resolve().parent.rglob("train")
                             if (train_dir / "images").is_dir()
                             and (train_dir.parent / "valid" / "images").is_dir()), None)
    if dataset_root is None:
        parser.error("could not find train/images and valid/images next to data.yaml")
    if isinstance(names, dict):
        names = [names[key] for key in sorted(names, key=lambda item: int(item))]
    args.project.mkdir(parents=True, exist_ok=True)
    training_yaml = args.project / f"{args.name}-data.yaml"
    # JSON is valid YAML and avoids adding a YAML writer dependency.
    training_yaml.write_text(json.dumps({
        "path": str(dataset_root),
        "train": "train/images",
        "val": "valid/images",
        "test": "test/images",
        "names": names,
    }, indent=2) + "\n", encoding="utf-8")

    model = YOLO(args.weights)  # initialize from pretrained nano weights
    model.train(
        data=str(training_yaml),
        epochs=args.epochs,
        imgsz=args.imgsz,
        batch=args.batch,
        device=args.device,
        workers=0,
        project=str(args.project),
        name=args.name,
        patience=8,
        pretrained=True,
        plots=True,
    )

    best = args.project / args.name / "weights" / "best.pt"
    print(f"Training finished. Best checkpoint: {best}")
    print("Run it on a LabLens AVI with:")
    print(f"  python lablens/tools/cv_analyze_video.py path/to/session.avi --model {best}")


if __name__ == "__main__":
    main()
