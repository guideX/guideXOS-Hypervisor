#!/usr/bin/env python3
"""Instrument the IA-32 and checked RAM objects of a MinGW Ninja Debug build."""
import argparse
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path, help="configured and built Ninja Debug directory")
    args = parser.parse_args()
    build = args.build.resolve()
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    compiler = next(line.split("=", 1)[1] for line in cache.splitlines()
                    if line.startswith("CMAKE_CXX_COMPILER:FILEPATH="))
    commands = subprocess.check_output(["ninja", "-t", "commands", "test_ia32_execution"],
                                       cwd=build, text=True).splitlines()
    link = commands[-1]
    for source in ("src/isa/IA32ISAPlugin.cpp", "src/memory/memory.cpp"):
        obj = f"CMakeFiles/test_ia32_execution.dir/{source}.obj"
        if obj not in link:
            raise RuntimeError(f"missing object in link command: {obj}")
        instrumented = build / (Path(source).stem + "_ubsan.obj")
        subprocess.run([compiler, "-std=c++20", "-g", "-I", str(ROOT / "include"),
                        "-fsanitize=undefined", "-fsanitize-undefined-trap-on-error",
                        "-c", str(ROOT / source), "-o", str(instrumented)], check=True)
        link = link.replace(obj, subprocess.list2cmdline([str(instrumented)]))
    link = link.replace("bin\\test_ia32_execution.exe", "bin\\test_ia32_ubsan.exe")
    link = link.replace("libtest_ia32_execution.dll.a", "libtest_ia32_ubsan.dll.a")
    subprocess.run(link, shell=True, cwd=build, check=True)
    subprocess.run([str(build / "bin" / "test_ia32_ubsan.exe")], cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
