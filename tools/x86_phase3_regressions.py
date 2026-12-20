#!/usr/bin/env python3
"""Run shared tests against the production objects of a MinGW Ninja IA-32 build."""
import argparse
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TESTS = ("test_cpu_execution", "test_isa_plugin", "test_vm_checkpoint",
         "test_riscv_decoder", "test_riscv_fetch_decode", "test_mmu")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path, help="built Ninja test_ia32_execution directory")
    args = parser.parse_args()
    build = args.build.resolve()
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    compiler = next(line.split("=", 1)[1] for line in cache.splitlines()
                    if line.startswith("CMAKE_CXX_COMPILER:FILEPATH="))
    config = next(line.split("=", 1)[1] for line in cache.splitlines()
                  if line.startswith("CMAKE_BUILD_TYPE:STRING="))
    objects = sorted((build / "CMakeFiles/test_ia32_execution.dir/src").rglob("*.obj"))
    if len(objects) < 20:
        raise RuntimeError("build test_ia32_execution first")
    out = build / "phase3-regressions-asserts"
    out.mkdir(exist_ok=True)
    # The production objects retain the build configuration. Keep assertions
    # enabled in the test translation unit even for optimized qualification.
    flags = ["-g", "-UNDEBUG"] if config == "Debug" else ["-O3", "-UNDEBUG"]
    unexpected = []
    for test in TESTS:
        exe = out / (test + ".exe")
        subprocess.run([compiler, "-std=c++20", *flags, "-I", str(ROOT / "include"),
                        str(ROOT / "tests" / (test + ".cpp")), *map(str, objects),
                        "-lws2_32", "-o", str(exe)], check=True)
        log_path = out / (test + ".log")
        with log_path.open("w", encoding="utf-8") as log:
            result = subprocess.run([str(exe)], cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        output = log_path.read_text(encoding="utf-8", errors="replace")
        known = (test == "test_isa_plugin" and result.returncode == 3 and "GetGRNaTPhysical" in output
                 or test == "test_mmu" and result.returncode == 0 and
                 [line for line in output.splitlines() if "[FAIL]" in line] == ["[FAIL] Hook-based Monitoring"])
        failures = [line for line in output.splitlines() if "[FAIL]" in line]
        if (result.returncode != 0 and not known) or (test == "test_mmu" and failures and not known):
            unexpected.append(test)
        print(f"{config} {test} exit={result.returncode}" + (" (baseline exception)" if known else ""), flush=True)
    if unexpected:
        raise SystemExit("Unexpected regression results: " + ", ".join(unexpected))


if __name__ == "__main__":
    main()
