import http.client
import json
from pathlib import Path
import tempfile
import threading
import unittest
import wave

from server import Receiver, Server


class ReceiverTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.receiver = Receiver(self.directory.name, "t" * 32)
        self.session = self.receiver.control("board", True, True)["session_id"]

    def tearDown(self):
        self.receiver.close()
        self.directory.cleanup()

    def metadata(self, sequence=1, capture=1000000, session=None, boot="boot"):
        return {"boot_id": boot, "session_id": session or self.session,
                "sequence": str(sequence), "capture_us": str(capture), "sample_rate": "16000"}

    def test_audio_aggregation_and_wav(self):
        for i in range(5):
            self.assertTrue(self.receiver.ingest("board", "audio", self.metadata(i + 1, (i + 1) * 1000000), b"\x01\x00" * 16000))
        wavs = list(Path(self.directory.name).rglob("*.wav"))
        self.assertEqual(len(wavs), 1)
        with wave.open(str(wavs[0])) as wav:
            self.assertEqual((wav.getnchannels(), wav.getsampwidth(), wav.getframerate(), wav.getnframes()), (1, 2, 16000, 80000))

    def test_stop_flushes_partial_audio_and_rejects_late_packet(self):
        self.receiver.ingest("board", "audio", self.metadata(), bytes(32000))
        self.receiver.stop("board")
        self.assertEqual(len(list(Path(self.directory.name).rglob("*.wav"))), 1)
        self.assertFalse(self.receiver.ingest("board", "audio", self.metadata(2, 2000000), bytes(32000)))

    def test_start_rejects_old_session(self):
        self.receiver.control("board", True, False)
        self.assertFalse(self.receiver.ingest("board", "audio", self.metadata(), bytes(32000)))

    def test_duplicate_is_idempotent(self):
        for _ in range(2):
            self.receiver.ingest("board", "audio", self.metadata(), bytes(32000))
        self.assertEqual(len(self.receiver.devices["board"].audio_data), 32000)
        with self.assertRaises(ValueError):
            self.receiver.ingest("board", "audio", self.metadata(), b"\x01\x00" * 16000)

    def test_missing_sequence_count(self):
        self.receiver.ingest("board", "audio", self.metadata(), bytes(32000))
        self.receiver.ingest("board", "audio", self.metadata(4, 4000000), bytes(32000))
        self.assertEqual(self.receiver.devices["board"].gaps, 2)
        self.assertEqual(len(list(Path(self.directory.name).rglob("*.wav"))), 1)

    def test_reboot_separates_audio(self):
        self.receiver.ingest("board", "audio", self.metadata(), bytes(32000))
        self.receiver.ingest("board", "audio", self.metadata(1, 100000, boot="newboot"), bytes(32000))
        self.assertEqual(len(list(Path(self.directory.name).rglob("*.wav"))), 1)
        self.receiver.stop("board")
        self.assertEqual(len(list(Path(self.directory.name).rglob("*.wav"))), 2)

    def test_invalid_metadata(self):
        for key, value in (("boot_id", "../bad"), ("session_id", "../bad"),
                           ("sequence", "-1"), ("capture_us", "-1"), ("sample_rate", "8000")):
            with self.subTest(key=key):
                data = self.metadata()
                data[key] = value
                with self.assertRaises(ValueError):
                    self.receiver.ingest("board", "audio", data, bytes(32000))

    def test_invalid_media(self):
        for body in (b"", b"x", bytes(32002)):
            with self.assertRaises(ValueError):
                self.receiver.ingest("board", "audio", self.metadata(), body)
        with self.assertRaises(ValueError):
            self.receiver.ingest("board", "frame", self.metadata(), b"notjpeg")

    def test_stale_timestamps(self):
        self.receiver.ingest("board", "audio", self.metadata(), bytes(32000))
        with self.assertRaises(ValueError):
            self.receiver.ingest("board", "audio", self.metadata(2, 900000), bytes(32000))

    def test_transcription_offsets(self):
        class Fake:
            def transcribe(self, path):
                return {"language": "en", "segments": [{"start_s": 0.2, "end_s": 0.5, "text": "test"}]}
        self.receiver.transcriber = Fake()
        self.receiver.ingest("board", "audio", self.metadata(), bytes(32000))
        self.receiver.stop("board")
        self.receiver.audio_jobs.join()
        event = next(e for e in self.receiver.devices["board"].events if e["kind"] == "transcript")
        self.assertEqual(event["segments"][0]["capture_start_us"], 1200000)
        self.assertEqual(event["segments"][0]["capture_end_us"], 1500000)


class HttpTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.receiver = Receiver(self.directory.name, "t" * 32)
        self.server = Server(("127.0.0.1", 0), self.receiver)
        self.thread = threading.Thread(target=self.server.serve_forever)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
        self.receiver.close()
        self.directory.cleanup()

    def request(self, method, route, body=None, headers=None, authenticated=True):
        headers = dict(headers or {})
        if authenticated:
            headers["Authorization"] = "Bearer " + "t" * 32
        connection = http.client.HTTPConnection(*self.server.server_address, timeout=5)
        connection.request(method, route, body, headers)
        response = connection.getresponse()
        result = response.status, response.read()
        connection.close()
        return result

    def test_authentication(self):
        self.assertEqual(self.request("GET", "/v1/devices", authenticated=False)[0], 401)
        self.assertEqual(self.request("GET", "/")[0], 200)

    def test_control_and_media_roundtrip(self):
        status, body = self.request("GET", "/v1/control?device_id=board")
        self.assertEqual(status, 200)
        self.assertFalse(json.loads(body)["audio"])
        status, body = self.request("POST", "/v1/control", json.dumps(
            {"device_id": "board", "action": "start", "audio": True, "camera": True}))
        session = json.loads(body)["session_id"]
        headers = {"X-Device-ID": "board", "X-Boot-ID": "boot", "X-Session-ID": session,
                   "X-Sequence": "1", "X-Capture-Us": "1000000", "Content-Type": "image/jpeg"}
        jpeg = b"\xff\xd8test\xff\xd9"
        self.assertEqual(self.request("POST", "/v1/frame", jpeg, headers)[0], 200)
        self.assertEqual(self.request("GET", "/v1/latest?device_id=board"), (200, jpeg))
        self.request("POST", "/v1/control", json.dumps({"device_id": "board", "action": "stop"}))
        self.assertEqual(self.request("POST", "/v1/frame", jpeg, headers)[0], 409)

    def test_bad_control_and_paths(self):
        self.assertEqual(self.request("POST", "/v1/control", '{"device_id":"../bad"}')[0], 400)
        self.assertEqual(self.request("POST", "/v1/control", '[]')[0], 400)
        self.assertEqual(self.request("POST", "/v1/control", '{"device_id":"board","action":"start","audio":"yes","camera":true}')[0], 400)
        self.assertEqual(self.request("GET", "/v1/control?device_id=../bad")[0], 400)

    def test_board_health_headers(self):
        headers = {"X-Boot-ID": "boot", "X-Local-Paused": "1", "X-Audio-Dropped": "3",
                   "X-Frame-Dropped": "4", "X-Upload-Errors": "2"}
        self.assertEqual(self.request("GET", "/v1/control?device_id=board", headers=headers)[0], 200)
        status, body = self.request("GET", "/v1/devices")
        device = json.loads(body)[0]
        self.assertEqual(device["health"]["local_paused"], 1)
        self.assertEqual(device["health"]["audio_dropped"], 3)
        headers["X-Audio-Dropped"] = "-1"
        self.assertEqual(self.request("GET", "/v1/control?device_id=board", headers=headers)[0], 400)

    @unittest.skipUnless(__import__("importlib.util").util.find_spec("cv2"), "Install vision dependencies")
    def test_zephyr_raw_frame_roundtrip(self):
        self.receiver.control("board", False, True)
        session = self.receiver.devices["board"].session_id
        headers = {"X-Device-ID": "board", "X-Boot-ID": "boot", "X-Session-ID": session,
                   "X-Sequence": "1", "X-Capture-Us": "1000000", "Content-Type": "application/x-rgb565be"}
        raw = b"\xf8\x00" * (320 * 240)
        self.assertEqual(self.request("POST", "/v1/frame", raw, headers)[0], 200)
        status, jpeg = self.request("GET", "/v1/latest?device_id=board")
        self.assertEqual(status, 200)
        self.assertTrue(jpeg.startswith(b"\xff\xd8"))
        self.assertEqual(len(list(Path(self.directory.name).rglob("*.rgb565be"))), 1)


if __name__ == "__main__":
    unittest.main()
