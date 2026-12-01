import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
class HotBuild(unittest.TestCase):
    def test_selective_compile_flags(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp)
            for name in ("A96F7BFC","OTHER"):
                (d/name).mkdir()
                (d/name/"spu_recomp.c").write_text(
                    "int "+name.lower()+"(int x) { return x+1; }\n")
            (d/"main.c").write_text("int main(void) { return 0; }\n")
            (d/"CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(hot C CXX)\n"
                "add_executable(hot main.c A96F7BFC/spu_recomp.c OTHER/spu_recomp.c)\n"
                'include("'+(ROOT/"cmake/PS3RecompSPUHotBuild.cmake").as_posix()+'")\n'
                'ps3recomp_spu_hot_build(hot A96F7BFC/spu_recomp.c OTHER/spu_recomp.c)\n')
            subprocess.run(["cmake","-S",str(d),"-B",str(d/"build"),
                            "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON","-DP5_SPU_OPT_LEVEL=O3",
                            "-DP5_SPU_HOT_IMAGES=A96F7BFC"],check=True)
            commands=json.loads((d/"build/compile_commands.json").read_text())
            selected=next(x["command"] for x in commands if "A96F7BFC" in x["file"])
            other=next(x["command"] for x in commands if "OTHER" in x["file"])
            self.assertIn("-O3",selected)
            self.assertIn("-ffp-contract=off",selected)
            self.assertNotIn("-O3",other)
            subprocess.run(["cmake","--build",str(d/"build")],check=True)
            subprocess.run([str(d/"build/hot")],check=True)

if __name__=="__main__":
    unittest.main()
