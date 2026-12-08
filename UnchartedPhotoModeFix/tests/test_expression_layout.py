"""Rebuild face ownership from original assets and compare the shipped layout."""
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "ExpressionLibrary"))
from export_native_face_metadata import write_cpp_layout


class LayoutTest(unittest.TestCase):
    def test_generated_layout_matches_original_archive(self):
        with tempfile.TemporaryDirectory(prefix="chloe-expression-layout-") as directory:
            actual = Path(directory) / "layout.hpp"
            write_cpp_layout(actual)
            expected = ROOT / "UnchartedPhotoModeFix/src/expression_pose_layout.generated.hpp"
            self.assertEqual(expected.read_bytes(), actual.read_bytes())


if __name__ == "__main__":
    unittest.main()
