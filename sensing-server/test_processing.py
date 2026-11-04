import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

from processing import FEATURE_NAMES, MotionProcessor, rgb565be_to_jpeg


@unittest.skipUnless(importlib.util.find_spec("cv2") and importlib.util.find_spec("numpy"), "Install vision dependencies")
class ProcessingTests(unittest.TestCase):
    def setUp(self):
        import cv2
        import numpy as np
        self.cv, self.np = cv2, np

    def jpeg(self, x=None):
        image = self.np.zeros((240, 320), dtype=self.np.uint8)
        if x is not None:
            self.cv.rectangle(image, (x, 80), (x + 35, 130), 255, -1)
        return self.cv.imencode(".jpg", image)[1].tobytes()

    def test_idle_and_motion(self):
        processor = MotionProcessor()
        for i in range(12):
            result = processor.frame(self.jpeg(), 1000000 + i * 200000)
        self.assertEqual(result["label"], "idle")
        self.assertEqual(len(result["features"]), len(FEATURE_NAMES))
        self.assertFalse(result["trained_classifier"])
        for i in range(12, 24):
            result = processor.frame(self.jpeg((i * 15) % 250), 1000000 + i * 200000)
        self.assertEqual(result["label"], "motion")

    def test_gap_reset_and_bad_frame(self):
        processor = MotionProcessor()
        processor.frame(self.jpeg(), 1000000)
        self.assertEqual(processor.frame(self.jpeg(), 3000000)["label"], "warming_up")
        with self.assertRaises(ValueError):
            processor.frame(b"invalid", 3200000)
        with self.assertRaises(ValueError):
            processor.frame(self.jpeg(), 2000000)

    def test_rgb565_wire_format(self):
        jpeg = rgb565be_to_jpeg(b"\xf8\x00" * (320 * 240))
        image = self.cv.imdecode(self.np.frombuffer(jpeg, dtype=self.np.uint8), self.cv.IMREAD_COLOR)
        self.assertGreater(float(image[:, :, 2].mean()), 245)
        self.assertLess(float(image[:, :, 0].mean()), 5)
        with self.assertRaises(ValueError):
            rgb565be_to_jpeg(b"short")

    def test_classifier_threshold_and_schema(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "model.json"
            model = {"feature_names": FEATURE_NAMES, "mean": [0] * 16, "scale": [1] * 16,
                     "weights": [[0] * 16, [0] * 16], "bias": [0, 0], "classes": ["idle", "pipetting_like"]}
            path.write_text(json.dumps(model))
            processor = MotionProcessor(path)
            for i in range(12):
                result = processor.frame(self.jpeg(), 1000000 + i * 200000)
            self.assertEqual(result["label"], "unknown")
            self.assertAlmostEqual(result["confidence"], 0.5)
            model["scale"][0] = 0
            path.write_text(json.dumps(model))
            with self.assertRaises(ValueError):
                MotionProcessor(path)


if __name__ == "__main__":
    unittest.main()
