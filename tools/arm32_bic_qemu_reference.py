#!/usr/bin/env python3
"""Compare the independently assembled BIC qualification workload with QEMU."""
import argparse
import hashlib
import json
import pathlib
import socket
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
from arm32_qemu_reference import ROOT, RSP, DEFAULT_LLVM, DEFAULT_QEMU
from arm32_system_control_qemu_reference import assemble


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--runner", required=True, type=pathlib.Path)
    parser.add_argument("--llvm-bin", type=pathlib.Path, default=DEFAULT_LLVM)
    parser.add_argument("--qemu", type=pathlib.Path, default=DEFAULT_QEMU)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    output = subprocess.check_output([args.runner.resolve(), "--trace-bic"], text=True)
    trace = [json.loads(line[6:]) for line in output.splitlines() if line.startswith("TRACE ")]
    with tempfile.TemporaryDirectory() as directory:
        code, raw, dump = assemble("bic_qualification", args, pathlib.Path(directory))
        if len(trace) != len(code) // 4 + 1:
            raise RuntimeError("Unexpected production trace length")
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        command = [args.qemu, "-M", "virt-11.0", "-cpu", "cortex-a15", "-m", "64M",
                   "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null",
                   "-device", f"loader,file={raw},addr=0,force-raw=on", "-S",
                   "-gdb", f"tcp:127.0.0.1:{port}"]
        proc = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        conn = None
        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if proc.poll() is not None:
                    raise RuntimeError(proc.stderr.read().decode(errors="replace"))
                try:
                    conn = socket.create_connection(("127.0.0.1", port), timeout=1)
                    break
                except OSError:
                    time.sleep(.1)
            if conn is None:
                raise RuntimeError("QEMU connection timed out")
            rsp = RSP(conn)
            regs = rsp.register_map()
            rsp.write_register(regs["cpsr"], 0x1d3)
            for r in range(16):
                rsp.write_register(regs[f"r{r}"], 0)
            boundaries = []
            for i, expected in enumerate(trace):
                if i and not rsp.request("s").startswith(("T", "S")):
                    raise RuntimeError(f"QEMU failed to step at {i}")
                actual = [rsp.read_register(regs[f"r{r}"]) for r in range(16)]
                cpsr = rsp.read_register(regs["cpsr"])
                if actual != expected["registers"] or cpsr != expected["cpsr"]:
                    raise RuntimeError(f"BIC mismatch at {i}: {actual}, {cpsr:x}; VM {expected}")
                boundaries.append({"index": i, "registers": actual, "cpsr": cpsr})
            evidence = {"machine": "virt-11.0", "cpu": "cortex-a15", "steps_matched": len(trace)-1,
                        "qemu": subprocess.check_output([args.qemu, "--version"], text=True).splitlines()[0],
                        "assembler": subprocess.check_output([args.llvm_bin / "clang.exe", "--version"], text=True).splitlines()[0],
                        "source_sha256_lf": hashlib.sha256((ROOT / "tests/fixtures/arm32/a32_bic_qualification.S").read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
                        "binary_sha256": hashlib.sha256(code).hexdigest(), "disassembly": dump,
                        "command": [str(x).replace(str(raw), "<assembled-fixture>") for x in command],
                        "boundaries": boundaries}
            args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
            print(f"{len(trace)-1} BIC qualification steps matched")
        finally:
            if conn:
                conn.close()
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


if __name__ == "__main__":
    main()
