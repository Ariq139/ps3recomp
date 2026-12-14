#!/usr/bin/env python3
"""Build and execute the standalone real-header matrix, ON then OFF.

Use a fresh output directory. No game data, runtime build or graphics SDK
is needed. CTest 3.21+ writes a separate JUnit report for each phase.
"""
import argparse
from collections import Counter
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
BASE_TESTS = frozenset((
    "xrd_spu_float_scalar", "xrd_spu_float_sse2", "xrd_spu_float_sse41",
    "xrd_spu_float_avx2", "xrd_spu_integer_sse41", "xrd_spu_integer_avx2",
    "xrd_spu_estimate_avx2",
))
SSE_ESTIMATES = frozenset(("xrd_spu_estimate_sse2", "xrd_spu_estimate_sse41"))


def check_report(path, profile_on, allow_isa_skips=False):
    """Reject missing, extra, duplicate, failed, disabled or unexpected skipped tests."""
    expected = BASE_TESTS | (SSE_ESTIMATES if profile_on else frozenset())
    cases = list(ET.parse(path).getroot().iter("testcase"))
    names = Counter(case.attrib.get("name", "") for case in cases)
    if names != Counter(expected):
        raise ValueError(f"unexpected tests: expected {sorted(expected)}, got {dict(names)}")
    passed, skipped = 0, []
    for case in cases:
        name = case.attrib["name"]
        if case.find("failure") is not None or case.find("error") is not None:
            raise ValueError(f"failed test: {name}")
        if case.find("skipped") is not None:
            # Only the separate CPU-admission launcher can legitimately skip.
            # A disabled test, filtered test or unrecognised skip is not a pass.
            reason = case.find("skipped").attrib.get("message", "")
            if not (allow_isa_skips and name.endswith(("_sse41", "_avx2"))
                    and reason == "SKIP_RETURN_CODE=77"):
                raise ValueError(f"unexpected skipped test: {name} ({reason})")
            skipped.append(name)
        elif case.attrib.get("status") != "run":
            raise ValueError(f"test did not run: {name}")
        else:
            passed += 1
    return passed, skipped


def run(*args):
    print("+", subprocess.list2cmdline([str(arg) for arg in args]), flush=True)
    subprocess.run([str(arg) for arg in args], check=True, cwd=ROOT)


def run_profiles(out, jobs, allow_isa_skips):
    build = out / "cmake"
    failures = []
    for profile in ("ON", "OFF"):
        report = out / f"xrd-{profile.lower()}.xml"
        try:
            run("cmake", "-S", ROOT / "tests/xrd_spu_profile", "-B", build,
                "-DCMAKE_BUILD_TYPE=Release", "-DPS3RECOMP_OPTIMIZE=OFF",
                f"-DPS3RECOMP_XRD_OPTIMIZE={profile}")
            run("cmake", "--build", build, "--config", "Release", "--parallel", jobs)
            run("ctest", "--test-dir", build, "-C", "Release", "--parallel", jobs,
                "--output-on-failure", "--no-tests=error", "--output-junit", report)
            passed, skipped = check_report(report, profile == "ON", allow_isa_skips)
            print(f"XRD {profile}: {passed} passed, {len(skipped)} ISA skips; {report}", flush=True)
            if skipped:
                print("Skipped:", ", ".join(skipped), flush=True)
        except (OSError, ValueError, ET.ParseError, subprocess.CalledProcessError) as exc:
            # Still attempt the baseline if ON fails, to distinguish a
            # profile regression from a general compiler/test failure.
            failures.append(profile)
            print(f"XRD {profile} failed: {exc}", file=sys.stderr, flush=True)
    if failures:
        print("Failed profiles:", ", ".join(failures), file=sys.stderr, flush=True)
        return 1
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True,
                        help="fresh, empty directory for build and retained reports")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--allow-isa-skips", action="store_true",
                        help="allow launcher exit 77 on older hosts (never for CI)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if any(out.iterdir()):
        parser.error(f"output directory is not empty: {out}")
    return run_profiles(out, args.jobs, args.allow_isa_skips)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, ET.ParseError, subprocess.CalledProcessError) as exc:
        print(f"XRD profile validation failed: {exc}", file=sys.stderr)
        sys.exit(1)
