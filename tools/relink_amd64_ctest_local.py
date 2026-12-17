"""Build-local workaround for existing MinGW CTest link omissions.

Run after building the test objects with Ninja. This leaves source and CMake
configuration unchanged and replaces only the named executables in the build.
"""
from pathlib import Path
import re
import subprocess
import sys

build = Path(sys.argv[1]).resolve()
cache = (build / "CMakeCache.txt").read_text()
assert "CMAKE_GENERATOR:INTERNAL=Ninja" in cache
assert "CMAKE_CXX_COMPILER:FILEPATH=" in cache
compiler = re.search(r"^CMAKE_CXX_COMPILER:FILEPATH=(.+)$", cache, re.MULTILINE)[1].strip()
flags = ["-O3"] if "CMAKE_BUILD_TYPE:STRING=Release" in cache else ["-g"]


def objects(target):
    commands = subprocess.check_output(["ninja", "-t", "commands", target], cwd=build, text=True)
    return re.findall(r"CMakeFiles/" + target + r"\.dir/[^\s]+\.obj", commands.splitlines()[-1])


for target in ("test_syscall_dispatcher", "test_debugger", "test_profiler", "test_fuzzer", "test_elf_validation"):
    inputs = objects(target)
    if target == "test_elf_validation":
        inputs = [p for p in inputs if "/tests/" in p] + [p for p in objects("test_amd64") if "/src/" in p]
    assert inputs and all((build / p).is_file() for p in inputs)
    subprocess.run([compiler, *flags, *inputs, "-o", "bin/" + target + ".exe", "-lws2_32"],
                   cwd=build, check=True)
    print("Linked", target)
