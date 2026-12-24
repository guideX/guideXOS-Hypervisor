#!/usr/bin/env python3
"""Run ARM32 recovery checks into a new, separate evidence directory."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
BASELINE = "eaef27157d3244ec5b68a5041b0c52f2abadc9de"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--shared", action="store_true")
    args = parser.parse_args()
    build, out = args.build.resolve(), args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=False)
    runner = build / "bin/test_arm32_foundation.exe"
    py = sys.executable
    commands = [
        ("foundation-reference", [py, "tools/arm32_qemu_reference.py", "--output", out / "foundation.json"]),
        ("foundation-compare", [py, "tools/arm32_compare_foundation_trace.py", "--runner", runner, "--reference", out / "foundation.json"]),
        ("banked-reference", [py, "tools/arm32_banked_qemu_reference.py", "--runner", runner, "--output", out / "banked.json"]),
        ("exception-reference", [py, "tools/arm32_exception_qemu_reference.py", "--runner", runner, "--output", out / "exceptions.json"]),
        ("control-reference", [py, "tools/arm32_system_control_qemu_reference.py", "--runner", runner, "--output", out / "control.json"]),
        ("memory-reference", [py, "tools/arm32_memory_qemu_reference.py", "--runner", runner, "--output", out / "memory.json"]),
        ("bic-reference", [py, "tools/arm32_bic_qemu_reference.py", "--runner", runner, "--output", out / "bic.json"]),
        ("focused-tests", ["ctest", "--test-dir", build, "-R", "^(ARM32FoundationTests|ARM32BankedTests|ARM32ExceptionTests|ARM32SystemControlTests|ARM32MemoryTests|ARM32InterruptTests)$", "--output-on-failure", "-V"]),
        ("selected-regressions", ["ctest", "--test-dir", build, "-R", "^(BasicTests|ISAPluginTests|VMCheckpointTests|RiscVDecoderSmokeTest|RiscVFetchDecodeTests)$", "--output-on-failure"]),
    ]
    if args.shared:
        commands.append(("shared", [py, "tools/arm32_shared_subtests.py", "--build", build,
                                    "--baseline", BASELINE, "--work-name", "arm32-5r1-" + out.name]))
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    results = []
    for name, command in commands:
        command = [str(x) for x in command]
        start = time.monotonic()
        try:
            run = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, timeout=600)
            code, output = run.returncode, run.stdout + b"\n" + run.stderr
        except subprocess.TimeoutExpired as error:
            code, output = 124, (error.stdout or b"") + b"\n" + (error.stderr or b"")
        (out / (name + ".log")).write_bytes(output)
        results.append({"name": name, "command": command, "exit": code,
                        "seconds": round(time.monotonic()-start, 2)})
        print(f"{name}: exit {code}", flush=True)
    if args.shared:
        shared = build / ("arm32-5r1-" + out.name) / "results.json"
        if shared.exists():
            (out / "shared.json").write_bytes(shared.read_bytes())
    hashes = {str(p.relative_to(ROOT)).replace("\\", "/"): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in sorted((ROOT / "tests/fixtures/arm32").glob("*")) if p.is_file()}
    (out / "run.json").write_text(json.dumps({"results": results, "fixture_sha256": hashes}, indent=2) + "\n", encoding="utf-8")
    return int(any(r["exit"] for r in results if r["name"] != "selected-regressions"))


if __name__ == "__main__":
    raise SystemExit(main())
