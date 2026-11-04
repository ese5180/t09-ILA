import http.client
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading
import unittest

from server import Receiver, Server


class TlsTests(unittest.TestCase):
    def test_trusted_receiver_and_hostname_verification(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            subprocess.run([sys.executable, str(Path(__file__).with_name("make_cert.py")),
                            "--host", "127.0.0.1", "--out", str(root / "certs")], check=True, capture_output=True)
            receiver = Receiver(root / "recordings", "t" * 32)
            server = Server(("127.0.0.1", 0), receiver)
            tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            tls.minimum_version = ssl.TLSVersion.TLSv1_2
            tls.load_cert_chain(root / "certs/server-cert.pem", root / "certs/server-key.pem")
            server.tls_context = tls
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                context = ssl.create_default_context(cafile=str(root / "certs/ca.pem"))
                connection = http.client.HTTPSConnection(*server.server_address, context=context, timeout=5)
                connection.request("GET", "/v1/devices", headers={"Authorization": "Bearer " + "t" * 32})
                response = connection.getresponse()
                self.assertEqual(response.status, 200)
                response.read()
                connection.close()
                connection = http.client.HTTPSConnection("localhost", server.server_address[1], context=context, timeout=5)
                with self.assertRaises(ssl.SSLCertVerificationError):
                    connection.request("GET", "/v1/devices")
                connection.close()
            finally:
                server.shutdown()
                server.server_close()
                thread.join()
                receiver.close()


if __name__ == "__main__":
    unittest.main()
