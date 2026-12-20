import platform
import tempfile
import unittest
from pathlib import Path

from backend_abi_check import CheckError, validate_manifest


class ManifestTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.library = "test.dll" if platform.system() == "Windows" else "libtest.so"
        (self.root / self.library).touch()
        self.manifest = {
            "backend_id": "test",
            "library": self.library,
            "backend_abi_version": 1,
            "capabilities": ["onnx"],
        }

    def test_minimal_manifest(self):
        library, preloads, caps = validate_manifest(self.manifest, self.root)
        self.assertEqual(library, self.root / self.library)
        self.assertEqual(preloads, [])
        self.assertEqual(caps, 1)

    def test_reject_invalid_metadata(self):
        invalid = {
            "backend_abi_version": [True, 1.0, "1", 0, 2**32 + 1],
            "schema_version": [True, 1.5, "1", 2],
            "arch": [None, [], ""],
            "runtime_version": [None, 42],
            "capabilities": [[], ["onnx", "onnx"], ["unknown"]],
            "preload": ["runtime.dll", ["../other"], ["a\\b"], ["a\x00b"], [1]],
            "library": ["../" + self.library, "C:" + self.library],
            "abi_version": [1],
        }
        for key, values in invalid.items():
            for value in values:
                with self.subTest(key=key, value=value), self.assertRaises(CheckError):
                    validate_manifest({**self.manifest, key: value}, self.root)


if __name__ == "__main__":
    unittest.main()
