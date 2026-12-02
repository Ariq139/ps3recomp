import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]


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

class HotBuild(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.d=Path(self.tmp.name)
        for name in ("A96F7BFC","OTHER"):
            (self.d/name).mkdir()
            (self.d/name/"spu_recomp.c").write_text(
                "int "+name.lower()+"(int x) { return x+1; }\n")
        (self.d/"main.c").write_text("int main(void) { return 0; }\n")
        (self.d/"CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(hot C CXX)\n"
            "add_executable(hot main.c A96F7BFC/spu_recomp.c OTHER/spu_recomp.c)\n"
            'include("'+(ROOT/"cmake/PS3RecompSPUHotBuild.cmake").as_posix()+'")\n'
            'if(TEST_NO_HOT)\n'
            '  ps3recomp_spu_hot_build(hot OTHER/spu_recomp.c)\n'
            'else()\n'
            '  ps3recomp_spu_hot_build(hot A96F7BFC/spu_recomp.c OTHER/spu_recomp.c)\n'
            'endif()\n')

    def configure(self,*args,failure=None):
        result=subprocess.run(["cmake","-S",str(self.d),"-B",str(self.d/"build"),
                               "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",*cmake_fixture_flags(),*args],
                              capture_output=True,text=True,timeout=60)
        if failure:
            self.assertNotEqual(result.returncode,0)
            self.assertIn(failure,result.stdout+result.stderr)
            return
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        commands=json.loads((self.d/"build/compile_commands.json").read_text())
        self.selected=next(x["command"] for x in commands if "A96F7BFC" in x["file"])
        self.other=next(x["command"] for x in commands if "OTHER" in x["file"])

    def test_selective_compile_flags(self):
        self.configure("-DP5_SPU_OPT_LEVEL=O3","-DP5_SPU_HOT_IMAGES=A96F7BFC")
        self.assertIn("-O3",self.selected)
        self.assertIn("-ffp-contract=off",self.selected)
        self.assertNotIn("-O3",self.other)
        subprocess.run(["cmake","--build",str(self.d/"build")],check=True,timeout=60)
        subprocess.run([str(self.d/("build/hot.exe" if os.name=="nt" else "build/hot"))],check=True,timeout=10)

    def test_profile_and_reconfigure(self):
        self.configure()
        self.assertNotIn("-O3",self.selected)
        self.configure("-DPS3RECOMP_OPTIMIZE=ON")
        self.assertIn("-O3",self.selected)
        self.assertNotIn("-O3",self.other)
        self.configure("-DP5_SPU_OPT_LEVEL=O2")
        self.assertIn("-O2",self.selected)
        self.assertNotIn("-O3",self.selected)
        self.configure("-UP5_SPU_OPT_LEVEL","-DPS3RECOMP_OPTIMIZE=OFF")
        self.assertNotIn("-O3",self.selected)

    def test_missing_default_images_and_conflicts(self):
        self.configure("-DPS3RECOMP_OPTIMIZE=ON","-DTEST_NO_HOT=ON")
        self.assertNotIn("-O3",self.other)
        self.configure("-DP5_SPU_OPT_LEVEL=O3",failure="selected no generated sources")
        self.configure("-UP5_SPU_OPT_LEVEL","-DTEST_NO_HOT=OFF",
                       "-DP5_SPU_SIMD_MODE=AUTO","-DP5_SPU_LTO=ON",
                       failure="GNU-style compiler/link driver" if os.name=="nt" else "dual-ISA dispatch boundary")

if __name__=="__main__":
    unittest.main()
