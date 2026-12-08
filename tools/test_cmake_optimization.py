"""Exercise shared CMake policy with real configure/reconfigure and source flags."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


def cmake_fixture_flags():
    # Match CI's Ninja + clang-cl build on Windows rather than defaulting
    # to Visual Studio/cl.exe (which cannot export compile_commands.json).
    if os.name == "nt":
        cc = shutil.which("clang-cl")
        if not cc or not shutil.which("ninja"):
            raise RuntimeError("CMake fixture needs clang-cl and Ninja on Windows")
        return ["-G", "Ninja", "-DCMAKE_C_COMPILER=" + cc,
                "-DCMAKE_CXX_COMPILER=" + cc]
    return ["-G", "Ninja"] if shutil.which("ninja") else ["-G", "Unix Makefiles"]

CPU = ["PS3RECOMP_SPU_DRAIN_FAST_RETURN", "PS3RECOMP_SPU_LOOKUP_CACHE_HASH_MIX",
       "PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE", "PS3RECOMP_PPU_VMX_SSE2",
       "PS3RECOMP_PPU_VMX_NATIVE_PERMUTE", "PS3RECOMP_AUDIO_SSE2_MIX",
       "PS3RECOMP_SPU_LOCKLINE_SRW", "PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK"]
XRD = ["PS3RECOMP_XRD664_WIDE_VMX", "PS3RECOMP_XRD664_SPU_HALFWORD",
       "PS3RECOMP_XRD664_SMALL_DMA", "PS3RECOMP_XRD664_LOCK_SHARDS",
       "PS3RECOMP_XRD664_SSE_ESTIMATES"]
SDK = CPU + XRD + ["PS3RECOMP_D3D12_GPU_UPLOAD", "PS3RECOMP_D3D12_FRAME_COUNT"]


class OptimizationOptions(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.d = Path(self.tmp.name)
        (self.d / "sdk").mkdir()
        (self.d / "main.c").write_text("int main(void) { return 0; }\n")
        (self.d / "lift.c").write_text("int lift(void) { return 1; }\n")
        (self.d / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(opt C CXX)\n'
            f'include("{(ROOT / "cmake/PS3RecompOptimization.cmake").as_posix()}")\n'
            'if(TEST_P5)\n  set(_ps3_p5_victim_default ON)\nendif()\n'
            'add_subdirectory(sdk)\n'
            'ps3recomp_select_spu_simd("${TEST_AUTO}")\n'
            'ps3recomp_optimization_value(P5_SPU_TRUNC_BITS "${PS3RECOMP_OPTIMIZE}")\n'
            'ps3recomp_spu_compiler_options()\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/hot.txt" "${P5_SPU_OPT_LEVEL};${P5_SPU_PGO};${P5_SPU_LTO};${_ps3_implicit_hot_profile}")\n'
            'add_executable(port main.c lift.c)\n'
            'ps3recomp_lifted_ls_probes(lift.c)\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/port.txt" '
            '"${P5_SPU_SIMD_MODE};${P5_SPU_AVX2};${P5_SPU_TRUNC_BITS}")\n')
        names = SDK
        (self.d / "sdk/CMakeLists.txt").write_text(
            f'include("{(ROOT / "cmake/PS3RecompOptimization.cmake").as_posix()}")\n'
            'set(WIN32 "${TEST_WIN}")\nps3recomp_resolve_runtime_optimizations()\n'
            'if(PS3RECOMP_SPU_LOCKLINE_SRW AND NOT WIN32)\n'
            '  message(FATAL_ERROR "SRW requires Windows")\nendif()\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/sdk.txt" "' +
            ';'.join('${' + name + '}' for name in names) + '")\n')

    def configure(self, *args, failure=None):
        r = subprocess.run(["cmake", "-S", str(self.d), "-B", str(self.d / "build"),
                            "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *cmake_fixture_flags(), *args],
                           capture_output=True, text=True, timeout=60)
        if failure:
            self.assertNotEqual(r.returncode, 0)
            self.assertIn(failure, r.stdout + r.stderr)
            return
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.sdk = dict(zip(SDK,
                            (self.d / "build/sdk.txt").read_text().split(';')))
        self.port = (self.d / "build/port.txt").read_text().split(';')
        self.cache = (self.d / "build/CMakeCache.txt").read_text()
        self.hot = (self.d / "build/hot.txt").read_text().split(";")
        self.commands = json.loads((self.d / "build/compile_commands.json").read_text())

    def test_profile_reconfigure(self):
        self.configure("-DTEST_AUTO=ON")
        self.assertTrue(all(self.sdk[k] == "OFF" for k in CPU))
        self.assertEqual(self.sdk["PS3RECOMP_D3D12_GPU_UPLOAD"], "ON")
        self.assertTrue(all(self.sdk[k] == "OFF" for k in XRD))
        self.assertEqual(self.sdk["PS3RECOMP_D3D12_FRAME_COUNT"], "2")
        self.assertEqual(self.port, ["LEGACY", "OFF", "OFF"])
        self.assertEqual(self.hot, ["DEFAULT", "OFF", "OFF", "OFF"])
        for k in CPU + ["P5_SPU_AVX2", "P5_SPU_TRUNC_BITS", "PS3RECOMP_D3D12_GPU_UPLOAD"]:
            self.assertNotIn(k + ":", self.cache)
        self.configure("-DPS3RECOMP_OPTIMIZE=ON")
        self.assertEqual(self.port, ["LEGACY", "OFF", "ON"])
        self.assertEqual(self.hot, ["O3", "OFF", "OFF", "ON"])
        for k in ("P5_SPU_OPT_LEVEL", "P5_SPU_PGO", "P5_SPU_LTO", "P5_SPU_HOT_IMAGES"):
            self.assertNotIn(k + ":", self.cache)
        self.assertTrue(all(self.sdk[k] == ("OFF" if k.endswith("_SRW") else "ON") for k in CPU))
        self.configure("-DTEST_WIN=ON")
        self.assertEqual(self.sdk["PS3RECOMP_SPU_LOCKLINE_SRW"], "ON")
        self.assertEqual(self.sdk["PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK"], "OFF")
        self.configure("-DPS3RECOMP_OPTIMIZE=OFF", "-DTEST_WIN=OFF", "-DTEST_P5=ON")
        self.assertEqual(self.sdk["PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE"], "ON")
        self.assertEqual(self.hot, ["DEFAULT", "OFF", "OFF", "OFF"])
        self.assertTrue(all(self.sdk[k] == "OFF" for k in CPU if not k.endswith("VICTIM_CACHE")))

    def test_xrd_profile_reconfigure_and_overrides(self):
        self.configure("-DTEST_WIN=ON", "-DPS3RECOMP_XRD_OPTIMIZE=ON")
        self.assertTrue(all(self.sdk[k] == "ON" for k in XRD))
        self.assertTrue(all(self.sdk[k] == ("OFF" if k.endswith("DEFER_CLOCK") else "ON") for k in CPU))
        self.assertEqual(self.sdk["PS3RECOMP_D3D12_FRAME_COUNT"], "3")
        self.assertEqual(self.port, ["LEGACY", "OFF", "ON"])
        self.assertEqual(self.hot, ["O3", "OFF", "OFF", "ON"])
        for k in XRD + ["PS3RECOMP_D3D12_FRAME_COUNT"]:
            self.assertNotIn(k + ":", self.cache)
        self.configure("-DPS3RECOMP_XRD664_WIDE_VMX:BOOL=OFF",
                       "-DPS3RECOMP_XRD664_LOCK_SHARDS:BOOL=OFF",
                       "-DPS3RECOMP_D3D12_FRAME_COUNT:STRING=2")
        self.assertEqual(self.sdk[XRD[0]], "OFF")
        self.assertEqual(self.sdk[XRD[3]], "OFF")
        self.assertEqual(self.sdk["PS3RECOMP_D3D12_FRAME_COUNT"], "2")
        self.configure("-UPS3RECOMP_XRD664_WIDE_VMX",
                       "-UPS3RECOMP_XRD664_LOCK_SHARDS",
                       "-UPS3RECOMP_D3D12_FRAME_COUNT", "-DTEST_WIN=OFF")
        self.assertTrue(all(self.sdk[k] == "ON" for k in XRD if k != "PS3RECOMP_XRD664_LOCK_SHARDS"))
        self.assertEqual(self.sdk[XRD[3]], "OFF")
        self.assertEqual(self.sdk["PS3RECOMP_D3D12_FRAME_COUNT"], "2")
        self.configure("-DPS3RECOMP_XRD_OPTIMIZE=OFF")
        self.assertTrue(all(self.sdk[k] == "OFF" for k in XRD + CPU))
        self.assertEqual(self.port, ["LEGACY", "OFF", "OFF"])
        self.configure("-DPS3RECOMP_OPTIMIZE=ON")
        self.assertTrue(all(self.sdk[k] == "OFF" for k in XRD))
        self.assertEqual(self.port, ["LEGACY", "OFF", "ON"])
        self.configure("-DPS3RECOMP_D3D12_FRAME_COUNT=4",
                       failure="PS3RECOMP_D3D12_FRAME_COUNT must be 2 or 3")

    def test_legacy_overrides_and_isa(self):
        self.configure("-DPS3RECOMP_OPTIMIZE=ON", "-DTEST_AUTO=ON",
                       "-DPS3RECOMP_PPU_VMX_SSE2:BOOL=OFF", "-DP5_SPU_AVX2:BOOL=ON",
                       "-DP5_SPU_TRUNC_BITS:BOOL=OFF", "-DPS3RECOMP_D3D12_GPU_UPLOAD=OFF")
        self.assertEqual(self.sdk["PS3RECOMP_PPU_VMX_SSE2"], "OFF")
        self.assertEqual(self.sdk["PS3RECOMP_D3D12_GPU_UPLOAD"], "OFF")
        self.assertIn("PS3RECOMP_PPU_VMX_SSE2-ADVANCED:INTERNAL=1", self.cache)
        self.assertEqual(self.port, ["LEGACY", "ON", "OFF"])
        self.configure("-DP5_SPU_SIMD=auto")
        self.assertEqual(self.port, ["AUTO", "OFF", "OFF"])
        self.configure("-DP5_SPU_SIMD=SSE")
        self.assertEqual(self.port, ["SSE", "OFF", "OFF"])
        self.configure("-DP5_SPU_SIMD=AVX2", "-DTEST_AUTO=OFF")
        self.assertEqual(self.port, ["AVX2", "ON", "OFF"])
        self.configure("-DP5_SPU_SIMD=AUTO", failure="not supported by this port")
        self.configure("-DP5_SPU_SIMD=INVALID", failure="Invalid P5_SPU_SIMD")

    def test_advanced_compiler_overrides(self):
        self.configure("-DPS3RECOMP_OPTIMIZE=ON", "-DP5_SPU_OPT_LEVEL=O2", "-DP5_SPU_PGO=GENERATE", "-DP5_SPU_LTO=ON")
        self.assertEqual(self.hot, ["O2", "GENERATE", "ON", "OFF"])
        self.configure("-UP5_SPU_OPT_LEVEL", "-UP5_SPU_PGO", "-UP5_SPU_LTO", "-DP5_SPU_HOT_IMAGES=ALL")
        self.assertEqual(self.hot, ["O3", "OFF", "OFF", "OFF"])
        self.configure("-UP5_SPU_HOT_IMAGES")
        self.assertEqual(self.hot, ["O3", "OFF", "OFF", "ON"])

    def test_diagnostic_scope(self):
        self.configure("-DPS3RECOMP_OPTIMIZE=ON")
        self.assertTrue(all("SPU_LS_PROBES=0" not in x["command"] for x in self.commands))
        self.configure("-DPS3RECOMP_SPU_LS_PROBES=OFF")
        for x in self.commands:
            self.assertEqual("SPU_LS_PROBES=0" in x["command"], x["file"].endswith("lift.c"))
        subprocess.run(["cmake", "--build", str(self.d / "build")], check=True,
                       capture_output=True, timeout=60)
        self.configure("-DPS3RECOMP_SPU_LS_PROBES=ON")
        self.assertTrue(all("SPU_LS_PROBES=0" not in x["command"] for x in self.commands))
        self.configure("-DPS3RECOMP_SPU_LOCKLINE_SRW=ON", failure="SRW requires Windows")


if __name__ == "__main__":
    unittest.main()
