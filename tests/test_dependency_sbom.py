import base64
import hashlib
import unittest

from scripts.dependency_sbom import integrity_hashes


class NpmIntegrityTests(unittest.TestCase):
    def test_cyclonedx_uses_hex_for_every_supported_sri_digest(self):
        tokens = []
        expected = []
        for algorithm in ("sha1", "sha256", "sha384", "sha512"):
            digest = hashlib.new(algorithm, b"test package")
            encoded = base64.b64encode(digest.digest()).decode("ascii")
            tokens.append(f"{algorithm}-{encoded}")
            expected.append({"alg": "SHA-" + algorithm[3:], "content": digest.hexdigest()})

        self.assertEqual(integrity_hashes(" ".join(tokens)), expected)

    def test_bundled_packages_can_omit_integrity(self):
        self.assertEqual(integrity_hashes(None), [])
