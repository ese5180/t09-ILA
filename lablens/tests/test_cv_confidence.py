"""Validate temporal confidence, conservative motion and evidence filtering."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from cv_confidence import TrackConfidence, motion_confidence
from lablens_live_demo import map_detections


class ConfidenceTests(unittest.TestCase):
    def test_three_reliable_frames_confirm_and_expose_range(self):
        history = TrackConfidence()
        for score, expected in [(0.82, "tentative"), (0.93, "tentative"), (0.86, "confirmed")]:
            history.advance()
            info = history.observe(4, "beaker", score)
            self.assertEqual(info["confirmation"], expected)
        self.assertEqual(info["confidence_range"], [0.82, 0.93])
        self.assertEqual(info["mean_confidence"], .87)
        self.assertEqual(info["support_frames"], 3)

    def test_missed_frames_age_out_and_low_score_is_rejected(self):
        history = TrackConfidence()
        for _ in range(3):
            history.advance()
            history.observe(1, "flask", .8)
        history.advance()
        self.assertEqual(history.observe(1, "flask", .4)["confirmation"], "rejected")
        for _ in range(5):
            history.advance()
        self.assertEqual(history.observe(1, "flask", .9)["confirmation"], "tentative")

    def test_untracked_and_relabelled_objects_do_not_confirm(self):
        history = TrackConfidence()
        for _ in range(3):
            history.advance()
            self.assertEqual(history.observe(None, "beaker", .99)["confirmation"], "tentative")
            history.observe(7, "beaker", .85)
        history.advance()
        self.assertEqual(history.observe(7, "flask", .95)["support_frames"], 1)

    def test_duplicate_frame_and_mean_rule(self):
        history = TrackConfidence()
        history.advance()
        for _ in range(3):
            info = history.observe(1, "beaker", .55)
        self.assertEqual(info["support_frames"], 1)
        for score in [.25, .25, .55, .55]:
            history.advance()
            info = history.observe(1, "beaker", score)
        self.assertEqual(info["support_frames"], 3)
        self.assertEqual(info["confirmation"], "tentative")

    def test_motion_never_stronger_than_weakest_endpoint(self):
        history = TrackConfidence()
        history.advance()
        first = history.observe(2, "tube", .4)
        for _ in range(3):
            history.advance()
            second = history.observe(2, "tube", .9)
        self.assertEqual(second["confirmation"], "confirmed")
        motion = motion_confidence(first, second)
        self.assertEqual(motion["confirmation"], "rejected")
        self.assertEqual(motion["confidence"], .4)
        self.assertEqual(motion_confidence(second, second)["confirmation"], "confirmed")

    def test_only_confirmed_detections_count_as_transcript_evidence(self):
        segments = [{"timestamp_ms": 0, "end_timestamp_ms": 500}]
        events = [{"type": "object_detected", "timestamp_ms": 100, "label": "beaker", "confirmation": label}
                  for label in ("confirmed", "tentative", "rejected")]
        self.assertEqual(map_detections(segments, events)[0]["detection_counts"], {"beaker": 1})


if __name__ == "__main__":
    unittest.main()
