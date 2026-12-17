#!/usr/bin/env python3
"""Compare production VM snapshots with the original ARM32-1 QEMU evidence."""
import argparse
import json
import pathlib
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--runner", type=pathlib.Path, required=True)
parser.add_argument("--reference", type=pathlib.Path, required=True)
args = parser.parse_args()
reference = json.loads(args.reference.read_text(encoding="utf-8"))
output = subprocess.check_output([args.runner.resolve(), "--trace-foundation"], text=True)
trace = [json.loads(line[6:]) for line in output.splitlines() if line.startswith("TRACE ")]
expected = [{"registers": reference["initial_registers"], "cpsr": reference["initial_cpsr"]}]
expected += reference["instruction_results"]
if len(trace) != len(expected) or len(trace) != 22:
    raise SystemExit("Unexpected trace length")
for i, (actual, ref) in enumerate(zip(trace, expected)):
    if actual["registers"] != [int(x, 16) for x in ref["registers"]] or actual["cpsr"] != int(ref["cpsr"], 16):
        raise SystemExit(f"Production/QEMU mismatch at snapshot {i}")
print("21 production VM steps match QEMU registers and CPSR")
