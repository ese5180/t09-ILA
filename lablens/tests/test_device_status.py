"""Exercise device status telemetry independently of camera packets."""
from collections import OrderedDict
from pathlib import Path
import sys
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import lablens_live_demo as live


class DeviceStatusTests(unittest.TestCase):
    def setUp(self):
        self.demo = object.__new__(live.LiveDemo)
        self.demo.token = b"a" * 32
        self.demo.lock = threading.RLock()
        self.demo.device_statuses = OrderedDict()
        self.demo.active = False

    def packet(self, state=10, paused=0, token=None, device=b"1cdbd45c5768"):
        return live.STATUS_PACKET.pack(live.STATUS_MAGIC, token or self.demo.token,
                                       state, paused, 1000, device)

    def test_recording_upload_pause_and_idle(self):
        for state, paused, label, ready in [(7, 0, "Recording", False),
                (15, 0, "Transcribing", False), (13, 1, "Uploading", False),
                (10, 1, "Idle", True)]:
            self.demo.accept_packet(self.packet(state, paused), OrderedDict())
            status = self.demo.status_snapshot()[0]
            self.assertEqual(status["label"], label)
            self.assertEqual(status["uploads_paused"], bool(paused))
            self.assertEqual(status["ready"], ready)
        self.assertFalse(self.demo.active)  # Status never creates a camera session.

    def test_invalid_packets_are_ignored(self):
        for packet in [self.packet(token=b"b" * 32), self.packet(state=99),
                       self.packet(paused=2), self.packet(device=b"invalid!"), self.packet()[:-1]]:
            self.demo.accept_packet(packet, OrderedDict())
        self.assertEqual(self.demo.status_snapshot(), [])

    def test_stale_idle_is_not_ready(self):
        with patch.object(live.time, "monotonic", return_value=100):
            self.demo.accept_packet(self.packet(), OrderedDict())
        with patch.object(live.time, "monotonic", return_value=109):
            status = self.demo.status_snapshot()[0]
        self.assertFalse(status["online"])
        self.assertFalse(status["ready"])

    def test_multiple_devices_keep_separate_status(self):
        self.demo.accept_packet(self.packet(device=b"aa"), OrderedDict())
        self.demo.accept_packet(self.packet(state=7, device=b"bb"), OrderedDict())
        statuses = {s["device_id"]: s for s in self.demo.status_snapshot()}
        self.assertTrue(statuses["aa"]["ready"])
        self.assertFalse(statuses["bb"]["ready"])


if __name__ == "__main__":
    unittest.main()
