"""Build Windows regression executables with shared AMD64 test production objects.

Run after building test_amd64 in a Ninja build directory. This avoids compiling
identical production sources once per test target. No source or cache is changed.
"""
from pathlib import Path
import re
import subprocess
import sys

build = Path(sys.argv[1]).resolve()
cache = (build / "CMakeCache.txt").read_text()
compiler = re.search(r"^CMAKE_CXX_COMPILER:FILEPATH=(.+)$", cache, re.M)[1].strip()
flags = ["-O3"] if "CMAKE_BUILD_TYPE:STRING=Release" in cache else ["-g"]
targets = ("ia64emu_tests", "test_new_instructions", "test_efi_memory_map",
           "test_ia64_sal", "test_vm_checkpoint", "test_syscall_dispatcher",
           "test_debugger", "test_profiler", "test_fuzzer", "test_vm_isolation",
           "test_riscv_decoder", "test_elf_validation", "test_isa_plugin")


def objects(target):
    commands = subprocess.check_output(["ninja", "-t", "commands", target], cwd=build, text=True)
    return re.findall(r"CMakeFiles/" + target + r"\.dir/[^\s]+\.obj", commands.splitlines()[-1])


base = {p.split(".dir/")[1]: p for p in objects("test_amd64") if "/src/" in p}
plans = {}
test_objects = []
for target in targets:
    original = objects(target)
    selected = []
    for obj in original:
        relative = obj.split(".dir/")[1]
        if "/tests/" in obj:
            selected.append(obj)
            test_objects.append(obj)
        elif relative in base:
            selected.append(base[relative])
        elif target != "test_elf_validation":
            raise ValueError("No shared object for " + obj)
    if target == "test_elf_validation":
        selected = [p for p in selected if "/tests/" in p] + list(base.values())
    plans[target] = selected

subprocess.run(["ninja", "-j", "6", *test_objects], cwd=build, check=True)
for target, selected in plans.items():
    subprocess.run([compiler, *flags, *selected, "-o", "bin/" + target + ".exe", "-lws2_32"],
                   cwd=build, check=True)
    print("Linked", target, flush=True)
