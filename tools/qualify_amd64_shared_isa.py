"""Generate an assertion-preserving ISA selector or run it in separate processes.

Usage
  python tools/qualify_amd64_shared_isa.py generate tests/test_isa_plugin.cpp BUILD/selector.cpp
  python tools/qualify_amd64_shared_isa.py run SELECTOR.exe BUILD/selector.json BUILD/results.json
"""
import json
import re
import subprocess
import sys
from pathlib import Path


def generate(source, destination):
    text = Path(source).read_text()
    prefix, main = text.split("int main(", 1)
    ordinary = main.split("\n        testISAStateSerialization();\n", 1)[1].split("    } catch", 1)[0]
    names = re.findall(r"^\s*(test\w+)\(\);", ordinary, re.MULTILINE)
    names.append("testIA64PeRelocationOwnership")  # separately selected by the original main
    assert len(names) == len(set(names))
    selector = '\nint main(int argc, char** argv) {\n'
    selector += '    if (argc != 2) return 2;\n'
    for name in names:
        selector += f'    if (std::string(argv[1]) == "{name}") {{ {name}(); return 0; }}\n'
    selector += '    return 2;\n}\n'
    Path(destination).write_text(prefix + selector)
    Path(destination).with_suffix(".json").write_text(json.dumps(names, indent=2))


def run(executable, manifest, destination):
    results = {}
    for name in json.loads(Path(manifest).read_text()):
        try:
            result = subprocess.run([str(Path(executable).resolve()), name], capture_output=True,
                                    text=True, errors="replace", timeout=60)
            results[name] = {"exit": result.returncode, "stderr": result.stderr[-2000:]}
        except subprocess.TimeoutExpired:
            results[name] = {"exit": None, "stderr": "timeout"}
    Path(destination).write_text(json.dumps(results, indent=2))
    failures = sum(item["exit"] != 0 for item in results.values())
    print(f"{len(results)} functions, {len(results) - failures} passed, {failures} failed")
    return int(failures != 0)


if __name__ == "__main__":
    if sys.argv[1] == "generate":
        generate(*sys.argv[2:])
    elif sys.argv[1] == "run":
        sys.exit(run(*sys.argv[2:]))
    else:
        sys.exit("expected generate or run")
