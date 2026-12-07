"""Exercise the actual grouped capture-loop option resolver on reconfigure."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class LoopOptions(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name)
        module = (ROOT / "cmake/PS3RecompLoopOptions.cmake").as_posix()
        (self.path / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(loop_options NONE)\n'
            f'include("{module}")\n'
            'ps3recomp_geometry_loop_options()\nps3recomp_release_loop_options()\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/resolved.txt" '
            '"${P5_SPU_MAIN40_LOOP_MODE};${P5_SPU_MAIN40_LOOP2_MODE};${release_loop_mode}")\n')

    def configure(self, *args, error=None):
        r = subprocess.run(["cmake", "-S", str(self.path), "-B", str(self.path / "build"), *args],
                           text=True, capture_output=True, timeout=30)
        if error:
            self.assertNotEqual(r.returncode, 0)
            self.assertIn(error, r.stdout + r.stderr)
            return
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.resolved = (self.path / "build/resolved.txt").read_text().split(";")
        self.cache = (self.path / "build/CMakeCache.txt").read_text()

    def test_fresh_and_reconfigure(self):
        self.configure()
        self.assertEqual(self.resolved, ["OFF", "OFF", "OFF"])
        for key in ("P5_SPU_MAIN40_LOOP_MODE", "P5_SPU_MAIN40_LOOP2_MODE", "P5_RELEASE_SPU_LOOP_MODE", "P5_RELEASE_SPU_LOOP_SOURCE"):
            self.assertNotIn(key + ":", self.cache)
        self.configure("-DP5_SPU_GEOMETRY_LOOP_MODE=capture")
        self.assertEqual(self.resolved, ["CAPTURE", "CAPTURE", "OFF"])
        self.configure("-DP5_SPU_MAIN40_LOOP_MODE=OFF")
        self.assertEqual(self.resolved, ["OFF", "CAPTURE", "OFF"])
        self.assertIn("P5_SPU_MAIN40_LOOP_MODE-ADVANCED:INTERNAL=1", self.cache)
        self.configure("-UP5_SPU_MAIN40_LOOP_MODE", "-DP5_SPU_GEOMETRY_LOOP_MODE=NATIVE")
        self.assertEqual(self.resolved, ["NATIVE", "NATIVE", "OFF"])
        self.configure("-DP5_SPU_GEOMETRY_LOOP_MODE=OFF")
        self.assertEqual(self.resolved, ["OFF", "OFF", "OFF"])
        self.configure("-DP5_SPU_GEOMETRY_LOOP_MODE=invalid", error="Invalid P5_SPU_GEOMETRY_LOOP_MODE")

    def test_legacy_release_or_manifest(self):
        self.configure("-DP5_RELEASE_SPU_LOOP_MODE=capture", "-DP5_RELEASE_SPU_LOOP_SOURCE=lift.c")
        self.assertEqual(self.resolved, ["OFF", "OFF", "CAPTURE"])
        self.assertIn("P5_RELEASE_SPU_LOOP_SOURCE-ADVANCED:INTERNAL=1", self.cache)
        self.configure("-DP5_SPU_VERIFIED_LOOP_MANIFEST=loops.json", error="Select either P5_SPU_VERIFIED_LOOP_MANIFEST")
        self.configure("-UP5_RELEASE_SPU_LOOP_MODE")
        self.assertEqual(self.resolved, ["OFF", "OFF", "OFF"])
        self.configure("-DP5_RELEASE_SPU_LOOP_MODE=invalid", error="Invalid P5_RELEASE_SPU_LOOP_MODE")


if __name__ == "__main__":
    unittest.main()
