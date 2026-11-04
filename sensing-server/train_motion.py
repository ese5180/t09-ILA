"""Train on reviewed temporal windows; hold out entire recording sessions."""
import argparse
import json
from pathlib import Path
import numpy as np
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import classification_report
from sklearn.model_selection import GroupShuffleSplit
from sklearn.preprocessing import StandardScaler
from processing import FEATURE_NAMES


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("labels", type=Path, help="JSONL: features, label, recording_group")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    rows = [json.loads(line) for line in args.labels.read_text(encoding="utf-8").splitlines() if line.strip()]
    x = np.array([r["features"] for r in rows], dtype=float)
    y = np.array([r["label"] for r in rows])
    groups = np.array([r["recording_group"] for r in rows])
    if x.ndim != 2 or x.shape[1] != len(FEATURE_NAMES) or not np.isfinite(x).all():
        raise SystemExit("Invalid features")
    if len(set(groups)) < 3 or len(set(y)) < 2:
        raise SystemExit("Need at least three recording groups and two reviewed classes")
    train, test = next(GroupShuffleSplit(n_splits=1, test_size=0.3, random_state=42).split(x, y, groups))
    if set(y[train]) != set(y) or set(y[test]) != set(y):
        raise SystemExit("Every class must occur in training and held-out groups; collect more sessions")
    scaler = StandardScaler().fit(x[train])
    model = LogisticRegression(max_iter=2000, class_weight="balanced").fit(scaler.transform(x[train]), y[train])
    print(classification_report(y[test], model.predict(scaler.transform(x[test])), zero_division=0))
    weights, bias = model.coef_, model.intercept_
    # sklearn stores a single logit for binary models; softmax needs [0, logit].
    if len(model.classes_) == 2:
        weights = np.vstack([np.zeros_like(weights[0]), weights[0]])
        bias = np.array([0.0, bias[0]])
    data = {"feature_names": FEATURE_NAMES, "classes": model.classes_.tolist(),
            "mean": scaler.mean_.tolist(), "scale": scaler.scale_.tolist(),
            "weights": weights.tolist(), "bias": bias.tolist(),
            "held_out_groups": sorted(set(groups[test])), "training_groups": sorted(set(groups[train]))}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(data, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
