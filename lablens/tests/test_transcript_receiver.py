import http.client
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("receiver", Path(__file__).resolve().parents[1] / "tools/transcript_receiver.py")
receiver = importlib.util.module_from_spec(spec)
spec.loader.exec_module(receiver)
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from lablens_live_demo import LiveHandler
import lablens_live_demo
import transcript_receiver as shared_receiver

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

    def put(self, body, path="/upload/1234abcd/S0000001.TXT", token=None, length=None, content_range=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
        headers = {"Authorization": "Bearer " + (token if token is not None else "a" * 32)}
        if length is not None:
            headers["Content-Length"] = str(length)
        if content_range is not None:
            headers["Content-Range"] = content_range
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

    def test_reused_name_preserves_both_sessions(self):
        self.assertEqual(self.put(b"first\nEND: ok\n"), 201)
        self.assertEqual(self.put(b"second\nEND: ok\n"), 201)
        self.assertEqual(len(list(self.root.rglob("*.txt"))), 2)

    def test_wrong_token(self):
        self.assertEqual(self.put(b"x\nEND: ok\n", token="wrong"), 401)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_auth_probe_accepts_only_matching_token(self):
        for token, expected in (("a" * 32, 200), ("b" * 32, 401), (None, 401)):
            conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
            headers = {} if token is None else {"Authorization": "Bearer " + token}
            conn.request("GET", "/auth", headers=headers)
            response = conn.getresponse()
            self.assertEqual(response.status, expected)
            response.read()
            conn.close()

    def test_live_demo_and_receiver_share_persisted_token(self):
        self.assertIs(lablens_live_demo.load_upload_token, shared_receiver.load_upload_token)
        token_file = self.root / "shared.keys" / "wifi-upload-token.txt"
        with patch.object(shared_receiver, "TOKEN_FILE", token_file):
            first = shared_receiver.load_upload_token()
            self.assertEqual(len(first), 32)
            self.assertEqual(lablens_live_demo.load_upload_token(), first)
            token_file.write_text("b" * 32, encoding="ascii")
            self.assertEqual(lablens_live_demo.load_upload_token(), "b" * 32)

    def test_second_listener_is_rejected(self):
        with self.assertRaises(OSError):
            receiver.make_server("127.0.0.1", self.server.server_port, self.root, "b" * 32)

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

    @staticmethod
    def avi(frames, final=True):
        """Same layout as camera.c: 224-byte header, 00dc chunks, no idx1."""
        movi = b""
        for frame in frames:
            movi += b"00dc" + len(frame).to_bytes(4, "little") + frame + b"\0" * (len(frame) & 1)
        p = lambda *v: b"".join(x.to_bytes(4, "little") for x in v)
        h = lambda *v: b"".join(x.to_bytes(2, "little") for x in v)
        avih = p(100000, 0, 0, 0, len(frames), 0, 1, 0, 320, 240, 0, 0, 0, 0)
        strh = b"vidsMJPG" + p(0) + h(0, 0) + p(0, 100000, 1000000, 0, len(frames), 0, 0xFFFFFFFF, 0) + h(0, 0, 320, 240)
        strf = p(40, 320, 240) + h(1, 24) + b"MJPG" + p(320 * 240 * 3, 0, 0, 0, 0)
        strl = b"strl" + b"strh" + p(len(strh)) + strh + b"strf" + p(len(strf)) + strf
        hdrl = b"hdrl" + b"avih" + p(len(avih)) + avih + b"LIST" + p(len(strl)) + strl
        body = b"AVI " + b"LIST" + p(len(hdrl)) + hdrl + b"LIST" + p(4 + len(movi)) + b"movi" + movi
        assert len(body) + 8 == 224 + len(movi)
        return b"RIFF" + p(len(body) if final else 0) + body

    def test_video_upload_gets_index(self):
        frames = [b"\xff\xd8" + bytes([i]) * (100 + i) + b"\xff\xd9" for i in range(3)]
        body = self.avi(frames)
        path = "/upload/1234abcd/S0000003.AVI"
        self.assertEqual(self.put(body, path=path), 201)
        self.assertEqual(self.put(body, path=path), 201)
        files = list(self.root.rglob("*.avi"))
        self.assertEqual(len(files), 1)
        saved = files[0].read_bytes()
        expected = bytearray(body)
        expected[44] |= 0x10  # receiver sets AVIF_HASINDEX
        self.assertEqual(saved[8:len(body)], bytes(expected[8:]))
        self.assertEqual(int.from_bytes(saved[4:8], "little"), len(saved) - 8)
        idx = saved[len(body):]
        self.assertEqual(idx[:4], b"idx1")
        self.assertEqual(int.from_bytes(idx[4:8], "little"), 16 * len(frames))
        first_offset = int.from_bytes(idx[16:20], "little")
        movi = body.find(b"movi")
        self.assertEqual(saved[movi + first_offset:movi + first_offset + 4], b"00dc")
        self.assertEqual(int.from_bytes(saved[32 + 12:32 + 16], "little") & 0x10, 0x10)
        self.assertEqual(list(self.root.rglob("*.part")), [])

    def test_unfinished_video_rejected(self):
        frames = [b"\xff\xd8abc\xff\xd9"]
        self.assertEqual(self.put(self.avi(frames, final=False), path="/upload/1234abcd/S0000003.AVI"), 400)
        self.assertEqual(list(self.root.rglob("*.avi")), [])
        self.assertEqual(list(self.root.rglob("*.part")), [])

    def upload_progress(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
        conn.request("GET", "/api/uploads")
        response = conn.getresponse()
        self.assertEqual(response.status, 200)
        progress = json.loads(response.read())["uploads"]
        conn.close()
        return progress

    def test_chunked_video_progress_and_completed_download(self):
        self.server.RequestHandlerClass = LiveHandler
        path = "/upload/1234abcd/S0000003.AVI"
        body = self.avi([b"\xff\xd8" + b"x" * 5000 + b"\xff\xd9"])
        total = len(body)
        self.assertEqual(self.upload_progress(), [])
        self.assertEqual(self.put(body[:4096], path=path, content_range=f"bytes 0-4095/{total}"), 200)
        progress = self.upload_progress()[0]
        self.assertEqual((progress["received"], progress["total"], progress["state"]), (4096, total, "receiving"))
        self.assertIsNone(progress["filename"])
        self.assertEqual(list(self.root.rglob("*.avi")), [])
        # An upload restarted at byte zero must reset displayed progress.
        self.assertEqual(self.put(body[:512], path=path, content_range=f"bytes 0-511/{total}"), 200)
        self.assertEqual(self.upload_progress()[0]["received"], 512)
        self.assertEqual(self.put(body[512:4096], path=path, content_range=f"bytes 512-4095/{total}"), 200)
        self.assertEqual(self.put(body[4096:], path=path, content_range=f"bytes 4096-{total-1}/{total}"), 201)
        progress = self.upload_progress()[0]
        self.assertEqual((progress["received"], progress["total"], progress["state"]), (total, total, "complete"))
        self.assertTrue((self.root / "1234abcd" / progress["filename"]).is_file())
        self.assertEqual(list(self.root.rglob("*.part")), [])
        self.assertEqual(self.get(f"/recordings/1234abcd/{progress['filename']}"), 200)


class ProgressUnitTests(unittest.TestCase):
    """Exercise upload state without needing a listening TCP port."""

    def test_progress_lifecycle_and_local_access(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            handler = object.__new__(LiveHandler)
            handler.server = SimpleNamespace(output=root, video_progress={}, video_progress_lock=threading.Lock())
            handler.client_address = ("127.0.0.1", 1234)
            replies = []
            handler.reply = lambda status, body: replies.append((status, body))
            device, session = "1234abcd", "S0000003"
            body = ReceiverTests.avi([b"\xff\xd8" + b"x" * 5000 + b"\xff\xd9"])

            def send(start, end):
                handler.headers = {"Content-Range": f"bytes {start}-{end-1}/{len(body)}"}
                handler.rfile = io.BytesIO(body[start:end])
                handler.save_video_chunk(device, session, end - start)
                return replies[-1][0]

            def progress():
                handler.path = "/api/uploads"
                handler.do_GET()
                self.assertEqual(replies[-1][0], 200)
                return replies[-1][1]["uploads"][0]

            self.assertEqual(send(0, 4096), 200)
            self.assertEqual(progress()["received"], 4096)
            self.assertEqual(progress()["state"], "receiving")
            self.assertEqual(send(0, 512), 200)
            self.assertEqual(progress()["received"], 512)
            self.assertEqual(send(512, 4096), 200)
            self.assertEqual(send(4096, len(body)), 201)
            done = progress()
            self.assertEqual((done["received"], done["total"], done["state"]), (len(body), len(body), "complete"))
            self.assertTrue((root / device / done["filename"]).is_file())
            self.assertEqual(list(root.rglob("*.part")), [])
            handler.client_address = ("172.20.10.4", 1234)
            handler.do_GET()
            self.assertEqual(replies[-1][0], 403)

if __name__ == "__main__":
    unittest.main()
