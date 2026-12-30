"""Refresh the embedded github.com CA from its currently served TLS chain."""

import argparse
import hashlib
from pathlib import Path
import re
import socket
import ssl
import subprocess
import sys
import tempfile
from urllib.request import urlopen


HOST = "github.com"
PORT = 443
SOURCE_PATH = Path(__file__).resolve().parent / "src" / "functions" / "ota_operations.cpp"
OPENSSL_TIMEOUT_SECONDS = 20
CANONICAL_ROOT_URLS = {
    "ISRG Root X2": "https://letsencrypt.org/certs/isrg-root-x2.pem",
}
CERTIFICATE_PATTERN = re.compile(
    r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----",
    re.DOTALL,
)
COMMON_NAME_PATTERN = re.compile(r"(?:^|,)CN=([^,]+)")
CA_CONSTANT_PATTERN = re.compile(
    r'(constexpr char OTA_GITHUB_CA_CERT\[\] = R"PEM\()(.*?)(\)PEM";)',
    re.DOTALL,
)


def verify_tls(host: str) -> None:
    context = ssl.create_default_context()
    with socket.create_connection((host, PORT), timeout=OPENSSL_TIMEOUT_SECONDS) as connection:
        with context.wrap_socket(connection, server_hostname=host):
            pass


def fetch_certificate_chain(host: str) -> list[str]:
    result = subprocess.run(
        [
            "openssl",
            "s_client",
            "-connect",
            f"{host}:{PORT}",
            "-servername",
            host,
            "-showcerts",
        ],
        input="",
        text=True,
        capture_output=True,
        timeout=OPENSSL_TIMEOUT_SECONDS,
        check=False,
    )
    certificates = CERTIFICATE_PATTERN.findall(result.stdout + result.stderr)
    if result.returncode != 0 or not certificates:
        raise RuntimeError(
            f"OpenSSL failed to retrieve the {host} certificate chain "
            f"(exit code {result.returncode})."
        )
    return certificates


def inspect_certificate(certificate: str) -> tuple[str, str, str, str]:
    with tempfile.TemporaryDirectory(prefix="regen-ca-") as directory:
        certificate_path = Path(directory) / "certificate.pem"
        certificate_path.write_text(certificate, encoding="ascii")

        result = subprocess.run(
            [
                "openssl", "x509", "-in", str(certificate_path), "-noout",
                "-subject", "-issuer", "-nameopt", "RFC2253",
                "-fingerprint", "-sha256", "-ext", "basicConstraints",
            ],
            text=True,
            capture_output=True,
            timeout=OPENSSL_TIMEOUT_SECONDS,
            check=False,
        )
        if result.returncode != 0:
            raise RuntimeError("OpenSSL rejected a certificate.")
        if "CA:TRUE" not in result.stdout:
            raise RuntimeError("The selected certificate is not a CA.")

        expiry = subprocess.run(
            ["openssl", "x509", "-in", str(certificate_path), "-noout", "-checkend", "0"],
            text=True,
            capture_output=True,
            timeout=OPENSSL_TIMEOUT_SECONDS,
            check=False,
        )
        if expiry.returncode != 0:
            raise RuntimeError("The selected CA has expired or expires immediately.")

        public_key = subprocess.run(
            ["openssl", "x509", "-in", str(certificate_path), "-noout", "-pubkey"],
            text=True,
            capture_output=True,
            timeout=OPENSSL_TIMEOUT_SECONDS,
            check=True,
        )
        public_key_der = subprocess.run(
            ["openssl", "pkey", "-pubin", "-outform", "DER"],
            input=public_key.stdout.encode("ascii"),
            capture_output=True,
            timeout=OPENSSL_TIMEOUT_SECONDS,
            check=True,
        ).stdout

    subject = re.search(r"^subject=(.+)$", result.stdout, re.MULTILINE)
    issuer = re.search(r"^issuer=(.+)$", result.stdout, re.MULTILINE)
    if subject is None or issuer is None:
        raise RuntimeError("OpenSSL did not return the certificate subject and issuer.")
    return (
        subject.group(1),
        issuer.group(1),
        hashlib.sha256(public_key_der).hexdigest(),
        result.stdout.strip(),
    )


def canonicalize_root(certificate: str) -> tuple[str, str]:
    subject, issuer, public_key_hash, details = inspect_certificate(certificate)
    if subject == issuer:
        return certificate, details

    common_name_match = COMMON_NAME_PATTERN.search(subject)
    common_name = common_name_match.group(1) if common_name_match else ""
    root_url = CANONICAL_ROOT_URLS.get(common_name)
    if root_url is None:
        raise RuntimeError(
            f"{common_name or 'The cross-signed CA'} has no configured canonical self-signed root."
        )

    with urlopen(root_url, timeout=OPENSSL_TIMEOUT_SECONDS) as response:
        canonical_certificate = response.read().decode("ascii")
    canonical_certificates = CERTIFICATE_PATTERN.findall(canonical_certificate)
    if len(canonical_certificates) != 1:
        raise RuntimeError(f"Expected one canonical root certificate from {root_url}.")

    canonical_certificate = canonical_certificates[0] + "\n"
    canonical_subject, canonical_issuer, canonical_key_hash, canonical_details = (
        inspect_certificate(canonical_certificate)
    )
    if (
        canonical_subject != subject
        or canonical_issuer != canonical_subject
        or canonical_key_hash != public_key_hash
    ):
        raise RuntimeError(
            f"The canonical root from {root_url} does not match the CA in the {HOST} chain."
        )
    return canonical_certificate, canonical_details


def get_chain_ca(host: str) -> tuple[str, str]:
    verify_tls(host)
    certificates = fetch_certificate_chain(host)
    for certificate in reversed(certificates):
        try:
            inspect_certificate(certificate)
        except RuntimeError as error:
            if "not a CA" in str(error):
                continue
            raise
        return canonicalize_root(certificate)
    raise RuntimeError(f"No unexpired CA certificate was found in the {host} chain.")


def replace_ca(source: str, certificate: str) -> str:
    matches = list(CA_CONSTANT_PATTERN.finditer(source))
    if len(matches) != 1:
        raise RuntimeError(
            f"Expected exactly one OTA_GITHUB_CA_CERT constant; found {len(matches)}."
        )

    match = matches[0]
    newline = "\r\n" if "\r\n" in source else "\n"
    pem = certificate.strip().replace("\n", newline) + newline
    return source[:match.start(2)] + pem + source[match.end(2):]


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Update OTA_GITHUB_CA_CERT from github.com's verified TLS chain."
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="show the certificate that would be installed without modifying source",
    )
    args = parser.parse_args()

    try:
        certificate, details = get_chain_ca(HOST)
        source = SOURCE_PATH.read_bytes().decode("utf-8")
        updated_source = replace_ca(source, certificate)
        print(f"Verified {HOST} TLS chain. Selected CA:")
        print(details)

        if args.dry_run:
            print(f"Dry run: {SOURCE_PATH} was not modified.")
            return 0
        if updated_source == source:
            print(f"{SOURCE_PATH} already contains this CA.")
            return 0

        SOURCE_PATH.write_bytes(updated_source.encode("utf-8"))
        print(f"Updated OTA_GITHUB_CA_CERT in {SOURCE_PATH}.")
        return 0
    except (OSError, RuntimeError, subprocess.SubprocessError, ssl.SSLError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
