"""Guard the one build-time compatibility change without modifying its source."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("native_taa_prepare", ROOT / "prepare_native_taa_minhook.py")
PREPARE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PREPARE)
SOURCE = ROOT.parent / "UnchartedChloeGear/third_party/minhook-1.3.4/src/trampoline.c"


class CompatibilityTests(unittest.TestCase):
    def test_exact_single_change_and_original_preserved(self):
        original = SOURCE.read_bytes()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "trampoline.c"
            PREPARE.prepare(SOURCE, output)
            expected = original.decode("utf-8").replace("\r\n", "\n").replace(PREPARE.OLD, PREPARE.NEW)
            self.assertEqual(output.read_text(encoding="utf-8"), expected)
            self.assertEqual(expected.count(PREPARE.NEW), 1)
        self.assertEqual(SOURCE.read_bytes(), original)

    def test_changed_source_produces_no_output(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "changed.c"
            output = Path(directory) / "output.c"
            source.write_bytes(b"different upstream source")
            with self.assertRaises(ValueError):
                PREPARE.prepare(source, output)
            self.assertFalse(output.exists())

    def test_original_cannot_be_output(self):
        original = SOURCE.read_bytes()
        with self.assertRaises(ValueError):
            PREPARE.prepare(SOURCE, SOURCE)
        self.assertEqual(SOURCE.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
