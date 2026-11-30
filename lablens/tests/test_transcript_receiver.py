import http.client
import importlib.util
from pathlib import Path
import tempfile
import threading
import unittest

spec = importlib.util.spec_from_file_location("receiver", Path(__file__).resolve().parents[1] / "tools/transcript_receiver.py")
receiver = importlib.util.module_from_spec(spec)
spec.loader.exec_module(receiver)

class ReceiverTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.server = receiver.make_server("127.0.0.1", 0, self.root, "a" * 32)
        self.worker = threading.Thread(target=self.server.serve_forever)
        self.worker.start()

    def tearDown(self):
        self.server.shutdown()
        self.worker.join()
        self.server.server_close()
        self.temp.cleanup()

    def put(self, body, path="/upload/1234abcd/S0000001.TXT", token=None, length=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
        headers = {"Authorization": "Bearer " + (token if token is not None else "a" * 32)}
        if length is not None:
            headers["Content-Length"] = str(length)
        conn.request("PUT", path, body, headers)
        response = conn.getresponse()
        status = response.status
        response.read()
        conn.close()
        return status

    def test_completed_upload_and_retry(self):
        body = b"Transcript test\nEND: ok\n"
        self.assertEqual(self.put(body), 201)
        self.assertEqual(self.put(body), 201)
        files = list(self.root.rglob("*.txt"))
        self.assertEqual(len(files), 1)
        self.assertEqual(files[0].read_bytes(), body)

    def test_vision_upload_and_retry(self):
        body = b"[0.000 - 1.200 s] hand movement (confidence 0.62)\nEND: ok\n"
        path = "/upload/1234abcd/V0000001.VSN"
        self.assertEqual(self.put(body, path=path), 201)
        self.assertEqual(self.put(body, path=path), 201)
        files = list(self.root.rglob("*.vsn"))
        self.assertEqual(len(files), 1)
        self.assertEqual(files[0].read_bytes(), body)

    def test_reused_name_preserves_both_sessions(self):
        self.assertEqual(self.put(b"first\nEND: ok\n"), 201)
        self.assertEqual(self.put(b"second\nEND: ok\n"), 201)
        self.assertEqual(len(list(self.root.rglob("*.txt"))), 2)

    def test_wrong_token(self):
        self.assertEqual(self.put(b"x\nEND: ok\n", token="wrong"), 401)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_path_traversal(self):
        self.assertEqual(self.put(b"x\nEND: ok\n", path="/upload/../outside.TXT"), 400)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_incomplete_and_invalid_utf8(self):
        self.assertEqual(self.put(b"unfinished"), 400)
        self.assertEqual(self.put(b"\xff\nEND: ok\n"), 400)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_size_limit(self):
        self.assertEqual(self.put(b"", length=receiver.MAX_BYTES + 1), 413)
        self.assertEqual(list(self.root.iterdir()), [])

    def get(self, path, token=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
        conn.request("GET", path, headers={"Authorization": "Bearer " + token} if token else {})
        status = conn.getresponse().status
        conn.close()
        return status

    def test_health_and_auth_check(self):
        self.assertEqual(self.get("/health"), 200)
        self.assertEqual(self.get("/auth", "a" * 32), 200)
        self.assertEqual(self.get("/auth", "b" * 32), 401)
        self.assertEqual(self.get("/auth"), 401)

    @staticmethod
    def wav(samples=b"\x01\x00" * 1000, data_size=None):
        data_size = len(samples) if data_size is None else data_size
        header = (b"RIFF" + (data_size + 36).to_bytes(4, "little") + b"WAVEfmt " +
                  (16).to_bytes(4, "little") + b"\x01\x00\x01\x00" + (16000).to_bytes(4, "little") +
                  (32000).to_bytes(4, "little") + b"\x02\x00\x10\x00data" + data_size.to_bytes(4, "little"))
        return header + samples

    def test_audio_upload_and_retry(self):
        body = self.wav()
        path = "/upload/1234abcd/S0000002.WAV"
        self.assertEqual(self.put(body, path=path), 201)
        self.assertEqual(self.put(body, path=path), 201)
        files = list(self.root.rglob("*.wav"))
        self.assertEqual(len(files), 1)
        self.assertEqual(files[0].read_bytes(), body)
        self.assertEqual(list(self.root.rglob("*.part")), [])

    def test_unfinished_audio_rejected(self):
        self.assertEqual(self.put(self.wav(data_size=0), path="/upload/1234abcd/S0000002.WAV"), 400)
        self.assertEqual(self.put(b"not a wav file" * 10, path="/upload/1234abcd/S0000002.WAV"), 400)
        self.assertEqual(list(self.root.rglob("*.wav")), [])
        self.assertEqual(list(self.root.rglob("*.part")), [])

if __name__ == "__main__":
    unittest.main()
