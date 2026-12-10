"""Real CMake reconfigure test for the consolidated SIMD options."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
OPTIONS = ("PS3RECOMP_XRD664_AVX2_INT_TO_FLOAT", "PS3RECOMP_XRD664_SSE_FLOAT_COMPARE",
           "PS3RECOMP_XRD664_X86_BYTE_MASKS", "PS3RECOMP_XRD664_AVX2_FLOAT_MUL",
           "PS3RECOMP_XRD664_AVX2_FMA_PACK")


class XrdLaneCmake(unittest.TestCase):
    def test_reconfigure(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            policy = (ROOT / "cmake/PS3RecompOptimization.cmake").as_posix()
            (p / "CMakeLists.txt").write_text(
                'cmake_minimum_required(VERSION 3.20)\nproject(flags NONE)\n'
                f'include("{policy}")\nps3recomp_resolve_runtime_optimizations()\n'
                'file(WRITE "${CMAKE_BINARY_DIR}/flags.txt" "' +
                ';'.join('${' + name + '}' for name in OPTIONS) + '")\n')
            def check(wanted, *args):
                subprocess.run(["cmake", "-S", str(p), "-B", str(p / "build"), *args],
                               check=True, capture_output=True, text=True)
                self.assertEqual((p / "build/flags.txt").read_text(), ";".join(wanted))
            check(("OFF",)*5)
            check(("OFF",)*5, "-DPS3RECOMP_OPTIMIZE=ON")
            check(("ON",)*5, "-DPS3RECOMP_XRD_OPTIMIZE=ON")
            cache = (p / "build/CMakeCache.txt").read_text()
            for name in OPTIONS:
                self.assertNotIn(name + ":", cache)
            check(("OFF", "ON", "OFF", "OFF", "OFF"), "-D"+OPTIONS[0]+"=OFF", "-D"+OPTIONS[2]+"=OFF", "-D"+OPTIONS[3]+"=OFF", "-D"+OPTIONS[4]+"=OFF")
            check(("ON",)*5, "-U"+OPTIONS[0], "-U"+OPTIONS[2], "-U"+OPTIONS[3], "-U"+OPTIONS[4])
            check(("OFF",)*5, "-DPS3RECOMP_XRD_OPTIMIZE=OFF")


if __name__ == "__main__":
    unittest.main()
