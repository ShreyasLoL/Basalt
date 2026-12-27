import base64
import hashlib
import unittest

from scripts.dependency_sbom import build_bom, integrity_hashes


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

    def test_inventory_links_a_dev_tool_to_its_own_nested_parser_and_digest(self):
        digest = hashlib.sha512(b"nested parser")
        integrity = "sha512-" + base64.b64encode(digest.digest()).decode("ascii")
        lock = {"packages": {
            "": {"devDependencies": {"tool": "^1"}},
            "node_modules/tool": {"version": "1.0.0", "dependencies": {"parser": "^2"}},
            "node_modules/parser": {"version": "1.0.0"},
            "node_modules/tool/node_modules/parser": {"version": "2.0.0", "integrity": integrity},
        }}
        bom = build_bom({"dependencies": []}, lock, "1.0.0")
        components = {item["bom-ref"]: item for item in bom["components"]}
        edges = {edge["ref"]: edge["dependsOn"] for edge in bom["dependencies"]}
        root = bom["metadata"]["component"]["bom-ref"]
        tool, = edges[root]
        parser, = edges[tool]
        self.assertEqual(components[tool]["name"], "tool")
        self.assertEqual(components[parser]["purl"], "pkg:npm/parser@2.0.0")
        self.assertEqual(components[parser]["hashes"], [{"alg": "SHA-512", "content": digest.hexdigest()}])

    def test_invalid_integrity_identifies_the_package_without_echoing_the_value(self):
        for value in ("", "sha256", "sha512-!!!", "sha256-YQ==", "unknown-YQ==", []):
            with self.subTest(value=value):
                package = {"version": "1.0.0", "integrity": value}
                lock = {"packages": {"node_modules/example": package}}
                with self.assertRaisesRegex(SystemExit, "node_modules/example") as raised:
                    build_bom({"dependencies": []}, lock, "1.0.0")
                if value:
                    self.assertNotIn(value, str(raised.exception))
