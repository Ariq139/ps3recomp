"""Real CMake reconfigure test for the consolidated SPU definitions."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
# Independent expected production option-to-definition mapping, in target order.
MAPPING = (
    ("SPU_HALFWORD", "SPU_WIDE_HALFWORD_SHIFTS"),
    ("SMALL_DMA", "SPU_DMA_SMALL_COPY"),
    ("SSE_ESTIMATES", "SPU_SSE_ESTIMATES"),
    ("AVX2_ESTIMATES", "SPU_AVX2_ESTIMATES"),
    ("X86_BYTE_MASKS", "SPU_X86_BYTE_MASKS"),
    ("X86_INTEGER_LANES", "SPU_X86_INTEGER_LANES"),
    ("SSE_FLOAT_COMPARE", "SPU_SSE_FAST_FLOAT_COMPARE"),
    ("AVX2_FLOAT_TO_INT", "SPU_AVX2_FLOAT_TO_INT"),
    ("AVX2_FMA_PACK", "SPU_AVX2_FMA_PACK"),
    ("AVX2_FLOAT_ADD", "SPU_AVX2_FLOAT_ADD"),
    ("AVX2_FLOAT_MUL", "SPU_AVX2_FLOAT_MUL"),
    ("AVX2_INT_TO_FLOAT", "SPU_AVX2_INT_TO_FLOAT"),
    ("AVX2_FMA_EXTENDED", "SPU_AVX2_FMA_EXTENDED"),
    ("RESET_SIMD_MATCH", "SPU_JOB_RESET_SIMD_MATCH"),
)
OPTIONS = tuple("PS3RECOMP_XRD664_" + option for option, _ in MAPPING)
EXPLICIT_ONLY = frozenset(("PS3RECOMP_XRD664_AVX2_FMA_EXTENDED", "PS3RECOMP_XRD664_RESET_SIMD_MATCH"))


class XrdLaneCmake(unittest.TestCase):
    def test_reconfigure(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            policy = (ROOT / "cmake/PS3RecompOptimization.cmake").as_posix()
            (p / "CMakeLists.txt").write_text(
                'cmake_minimum_required(VERSION 3.20)\nproject(flags NONE)\n'
                f'include("{policy}")\nps3recomp_resolve_runtime_optimizations()\n'
                'ps3recomp_xrd_spu_compile_definitions(definitions)\n'
                'file(WRITE "${CMAKE_BINARY_DIR}/definitions.txt" "${definitions}")\n'
                'file(WRITE "${CMAKE_BINARY_DIR}/flags.txt" "' +
                ';'.join('${' + name + '}' for name in OPTIONS) + '")\n')

            def check(wanted, *args):
                subprocess.run(["cmake", "-S", str(p), "-B", str(p / "build"), *args],
                               check=True, capture_output=True, text=True)
                self.assertEqual((p / "build/flags.txt").read_text(), ";".join(wanted))
                expected = ";".join(definition + "=1" for (_, definition), value
                                    in zip(MAPPING, wanted) if value == "ON")
                self.assertEqual((p / "build/definitions.txt").read_text(), expected)

            n = len(OPTIONS)
            check(("OFF",)*n)
            check(("OFF",)*n, "-DPS3RECOMP_OPTIMIZE=ON")
            inherited = tuple("OFF" if name in EXPLICIT_ONLY else "ON" for name in OPTIONS)
            check(inherited, "-DPS3RECOMP_XRD_OPTIMIZE=ON")
            cache = (p / "build/CMakeCache.txt").read_text()
            for name in OPTIONS:
                self.assertNotIn(name + ":", cache)
            # Test each option separately so swapped macro names cannot pass.
            for i, name in enumerate(OPTIONS):
                check(tuple("OFF" if j == i else inherited[j] for j in range(n)), "-D"+name+"=OFF")
                check(inherited, "-U"+name)
            for i, name in enumerate(OPTIONS):
                if name in EXPLICIT_ONLY:
                    check(tuple("ON" if j == i else inherited[j] for j in range(n)), "-D"+name+"=ON")
                    check(inherited, "-U"+name)
            check(("OFF",)*n, "-DPS3RECOMP_XRD_OPTIMIZE=OFF")
            for i, name in enumerate(OPTIONS):
                check(tuple("ON" if j == i else "OFF" for j in range(n)), "-D"+name+"=ON")
                check(("OFF",)*n, "-U"+name)


if __name__ == "__main__":
    unittest.main()
