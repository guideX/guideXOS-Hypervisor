"""Compare isolated shared ISA tests with the accepted AMD64 starting revision."""
from pathlib import Path
import json
import re
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
build = Path(sys.argv[1]).resolve()
out = build / "phase6-qualification"
out.mkdir(exist_ok=True)
baseline = out / "baseline"
baseline.mkdir(exist_ok=True)
revision = "f58a4cbac0e3ae021a13ae944701c914404cef9e"
cache = (build / "CMakeCache.txt").read_text()
compiler = re.search(r"^CMAKE_CXX_COMPILER:FILEPATH=(.+)$", cache, re.M)[1].strip()
flags = ["-O3"] if "CMAKE_BUILD_TYPE:STRING=Release" in cache else ["-g"]
for path in ("include/AMD64ISAPlugin.h", "src/isa/AMD64ISAPlugin.cpp"):
    (baseline / Path(path).name).write_bytes(subprocess.check_output(["git", "show", revision + ":" + path], cwd=root))
subprocess.run([compiler, *flags, "-std=c++20", "-I" + str(baseline), "-I" + str(root / "include"),
                "-c", str(baseline / "AMD64ISAPlugin.cpp"), "-o", str(baseline / "plugin.obj")], check=True)
subprocess.run([sys.executable, str(root / "tools/qualify_amd64_shared_isa.py"), "generate",
                str(root / "tests/test_isa_plugin.cpp"), str(out / "selector.cpp")], check=True)
subprocess.run([compiler, *flags, "-std=c++20", "-I" + str(root / "include"), "-c",
                str(out / "selector.cpp"), "-o", str(out / "selector.obj")], check=True)
commands = subprocess.check_output(["ninja", "-t", "commands", "test_amd64"], cwd=build, text=True)
objects = re.findall(r"CMakeFiles/test_amd64\.dir/src/[^\s]+\.obj", commands.splitlines()[-1])
assert objects and all((build / p).is_file() for p in objects)
for label in ("baseline", "candidate"):
    inputs = [str(baseline / "plugin.obj") if label == "baseline" and p.endswith("/src/isa/AMD64ISAPlugin.cpp.obj")
              else p for p in objects]
    subprocess.run([compiler, *flags, str(out / "selector.obj"), *inputs, "-o",
                    str(out / (label + ".exe")), "-lws2_32"], cwd=build, check=True)

def run(exe, args):
    p = subprocess.run([str(exe), *args], cwd=root, capture_output=True, text=True, errors="replace", timeout=60)
    assertion = next((l.strip() for l in p.stderr.splitlines() if "Assertion failed:" in l), "")
    assertion = re.sub(r", file .*?, line ", ", line ", assertion)
    return {"exit": p.returncode, "assertion": assertion}

results = {}
for name in json.loads((out / "selector.json").read_text()):
    results[name] = {label: run(out / (label + ".exe"), [name]) for label in ("baseline", "candidate")}
# Authenticate the two CTest failures using the same accepted plugin revision.
ctest_results = {}
for target in ("test_syscall_dispatcher", "test_debugger"):
    commands = subprocess.check_output(["ninja", "-t", "commands", target], cwd=build, text=True)
    original = re.findall(r"CMakeFiles/" + target + r"\.dir/[^\s]+\.obj", commands.splitlines()[-1])
    shared = {p.split(".dir/")[1]: p for p in objects}
    inputs = [str(baseline / "plugin.obj") if p.endswith("/src/isa/AMD64ISAPlugin.cpp.obj")
              else shared.get(p.split(".dir/")[1], p) for p in original]
    executable = out / (target + "-baseline.exe")
    subprocess.run([compiler, *flags, *inputs, "-o", str(executable), "-lws2_32"], cwd=build, check=True)
    ctest_results[target] = {"baseline": run(executable, []),
                            "candidate": run(build / "bin" / (target + ".exe"), [])}
(out / "ctest-baseline-results.json").write_text(json.dumps(ctest_results, indent=2))
(out / "shared-isa-results.json").write_text(json.dumps(results, indent=2))
mismatches = [name for name, pair in results.items() if pair["baseline"] != pair["candidate"]]
failed = [name for name, pair in results.items() if pair["candidate"]["exit"] != 0]
print(f"{len(results)} functions, {len(results)-len(failed)} passed, {len(failed)} failed, {len(mismatches)} baseline differences")
if any(pair["baseline"] != pair["candidate"] for pair in ctest_results.values()):
    print("CTest baseline differences", ctest_results)
    sys.exit(1)
if mismatches:
    print("Differences", mismatches)
    sys.exit(1)

config = "RELEASE" if "CMAKE_BUILD_TYPE:STRING=Release" in cache else "DEBUG"
for filename, suffix in (("shared-isa-results.json", "BASELINE_RESULTS.json"),
                         ("ctest-baseline-results.json", "CTEST_BASELINE_RESULTS.json")):
    accepted = root / "docs" / "amd64" / ("AMD64_PHASE5_" + config + "_" + suffix)
    if json.loads((out / filename).read_text()) != json.loads(accepted.read_text()):
        raise SystemExit("Results differ from accepted AMD64-5 evidence: " + filename)
print("All results match accepted AMD64-5 evidence")
