"""Make a private local CA and a receiver TLS certificate; does not modify OS trust."""
import argparse
from datetime import datetime, timedelta, timezone
import ipaddress
from pathlib import Path


def main():
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import rsa
    from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", action="append", required=True, help="Receiver IP/DNS name; repeat for multiple names")
    parser.add_argument("--out", type=Path, default=Path(__file__).parent / "certs")
    args = parser.parse_args()
    outputs = [args.out / name for name in ("ca.pem", "server-cert.pem", "server-key.pem")]
    if any(path.exists() for path in outputs):
        parser.error("Output exists; use a new --out directory to rotate certificates")
    names = []
    for host in args.host:
        try:
            names.append(x509.IPAddress(ipaddress.ip_address(host)))
        except ValueError:
            names.append(x509.DNSName(host))
    now = datetime.now(timezone.utc)
    root_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    root_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "LabLens local CA")])
    root = (x509.CertificateBuilder().subject_name(root_name).issuer_name(root_name)
            .public_key(root_key.public_key()).serial_number(x509.random_serial_number())
            .not_valid_before(now - timedelta(days=1)).not_valid_after(now + timedelta(days=365))
            .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
            .add_extension(x509.KeyUsage(digital_signature=True, content_commitment=False,
                key_encipherment=False, data_encipherment=False, key_agreement=False,
                key_cert_sign=True, crl_sign=True, encipher_only=False, decipher_only=False), critical=True)
            .sign(root_key, hashes.SHA256()))
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    leaf = (x509.CertificateBuilder().subject_name(x509.Name([
                x509.NameAttribute(NameOID.COMMON_NAME, "LabLens receiver")]))
            .issuer_name(root_name).public_key(key.public_key()).serial_number(x509.random_serial_number())
            .not_valid_before(now - timedelta(days=1)).not_valid_after(now + timedelta(days=90))
            .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
            .add_extension(x509.SubjectAlternativeName(names), critical=False)
            .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False)
            .sign(root_key, hashes.SHA256()))
    args.out.mkdir(parents=True, exist_ok=True)
    outputs[0].write_bytes(root.public_bytes(serialization.Encoding.PEM))
    outputs[1].write_bytes(leaf.public_bytes(serialization.Encoding.PEM))
    outputs[2].write_bytes(key.private_bytes(serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    print(f"Wrote local TLS files to {args.out}. Keep server-key.pem private; no system trust settings changed.")


if __name__ == "__main__":
    main()
