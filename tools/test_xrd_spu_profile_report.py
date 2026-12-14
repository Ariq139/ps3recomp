"""Test the strict report gate independently of compiler/CPU availability."""
from pathlib import Path
import tempfile
import subprocess
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

from run_xrd_spu_profile import BASE_TESTS, SSE_ESTIMATES, check_report, run_profiles


class ReportGate(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.report = Path(self.temp.name) / "junit.xml"

    def write(self, names, skip=None, reason="SKIP_RETURN_CODE=77", fail=None, status=None):
        root = ET.Element("testsuite")
        for name in sorted(names):
            case = ET.SubElement(root, "testcase", name=name, status="run")
            if name == skip:
                case.set("status", "notrun")
                ET.SubElement(case, "skipped", message=reason)
            if name == fail:
                ET.SubElement(case, "failure")
            if name == status:
                case.set("status", "notrun")
        ET.ElementTree(root).write(self.report)

    def test_profiles(self):
        self.write(BASE_TESTS | SSE_ESTIMATES)
        self.assertEqual(check_report(self.report, True), (9, []))
        self.write(BASE_TESTS)
        self.assertEqual(check_report(self.report, False), (7, []))

    def test_empty_missing_extra_duplicate(self):
        for names in ([], list(BASE_TESTS)[1:], list(BASE_TESTS) + ["other"],
                      list(BASE_TESTS) + [next(iter(BASE_TESTS))]):
            with self.subTest(names=names):
                self.write(names)
                with self.assertRaises(ValueError):
                    check_report(self.report, False)

    def test_strict_skip(self):
        self.write(BASE_TESTS, skip="xrd_spu_float_avx2")
        with self.assertRaises(ValueError):
            check_report(self.report, False)
        self.assertEqual(check_report(self.report, False, True), (6, ["xrd_spu_float_avx2"]))

    def test_other_skip_is_failure(self):
        for name, reason in (("xrd_spu_float_scalar", "SKIP_RETURN_CODE=77"),
                             ("xrd_spu_float_avx2", "Disabled")):
            self.write(BASE_TESTS, skip=name, reason=reason)
            with self.assertRaises(ValueError):
                check_report(self.report, False, True)

    def test_failure_and_notrun(self):
        for kwargs in ({"fail": "xrd_spu_float_scalar"}, {"status": "xrd_spu_float_scalar"}):
            self.write(BASE_TESTS, **kwargs)
            with self.assertRaises(ValueError):
                check_report(self.report, False)

    def test_baseline_attempted_after_on_failure(self):
        calls = []

        def fake_run(*args):
            calls.append(args)
            if "-DPS3RECOMP_XRD_OPTIMIZE=ON" in args:
                raise subprocess.CalledProcessError(1, args)

        with patch("run_xrd_spu_profile.run", side_effect=fake_run), \
                patch("run_xrd_spu_profile.check_report", return_value=(7, [])):
            self.assertEqual(run_profiles(Path(self.temp.name), 2, False), 1)
        self.assertTrue(any("-DPS3RECOMP_XRD_OPTIMIZE=OFF" in args for args in calls))
        self.assertTrue(any(args[0] == "ctest" for args in calls))

    def test_malformed_report(self):
        self.report.write_text("<invalid")
        with self.assertRaises(ET.ParseError):
            check_report(self.report, False)


if __name__ == "__main__":
    unittest.main()
