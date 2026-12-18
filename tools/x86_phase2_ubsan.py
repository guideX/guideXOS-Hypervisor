#!/usr/bin/env python3
"""Instrument the IA-32 plugin and relink the focused MinGW/Ninja Debug test."""
import argparse
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path, help="existing MinGW Ninja Debug build directory")
    args = parser.parse_args()
    build = args.build.resolve()
    obj = build / "gx-ia32-ubsan.obj"
    subprocess.run(["g++", "-std=c++20", "-O1", "-g", "-fsanitize=undefined",
                    "-fsanitize-undefined-trap-on-error", "-I", str(ROOT / "include"),
                    "-c", str(ROOT / "src/isa/IA32ISAPlugin.cpp"), "-o", str(obj)], check=True)
    commands = subprocess.check_output(["ninja", "-C", str(build), "-t", "commands",
                                        "test_ia32_execution"], text=True).splitlines()
    line = commands[-1].split("c++.exe ", 1)[1].split(" && cd .")[0].split()
    old = "CMakeFiles/test_ia32_execution.dir/src/isa/IA32ISAPlugin.cpp.obj"
    line[line.index(old)] = str(obj)
    line = [part.replace("test_ia32_execution.exe", "gx-ubsan-ia32.exe")
            .replace("libtest_ia32_execution.dll.a", "libgx-ubsan-ia32.dll.a") for part in line]
    subprocess.run(["g++", *line], cwd=build, check=True)
    subprocess.run([str(build / "bin/gx-ubsan-ia32.exe")], cwd=build, check=True)


if __name__ == "__main__":
    main()
