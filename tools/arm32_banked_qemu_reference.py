#!/usr/bin/env python3
"""Compare production ARM32 banked fixture stepping with QEMU's GDB stub."""
import argparse
import json
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
sys.dont_write_bytecode = True
from arm32_qemu_reference import ROOT, RSP, DEFAULT_LLVM, DEFAULT_QEMU, BASE

SOURCE = ROOT / "tests/fixtures/arm32/a32_banked_fixture.S"
BINARY = SOURCE.with_suffix(".bin")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--llvm-bin", type=pathlib.Path, default=DEFAULT_LLVM)
    parser.add_argument("--qemu", type=pathlib.Path, default=DEFAULT_QEMU)
    parser.add_argument("--runner", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path, default=ROOT / "docs/arm32/ARM32-2-reference-evidence.json")
    args = parser.parse_args()
    clang, objcopy, objdump = (args.llvm_bin / (name + ".exe") for name in ("clang", "llvm-objcopy", "llvm-objdump"))
    with tempfile.TemporaryDirectory(prefix="arm32-banked-", dir=ROOT / "build-arm32-debug") as temp:
        temp = pathlib.Path(temp)
        obj, raw = temp / "fixture.o", temp / "fixture.bin"
        subprocess.run([clang, "--target=armv7a-none-eabi", "-mcpu=cortex-a15", "-c", SOURCE, "-o", obj], check=True)
        subprocess.run([objcopy, "--dump-section", f".text={raw}", obj], check=True)
        code = raw.read_bytes()
        if code != BINARY.read_bytes():
            raise RuntimeError("assembled bytes differ from checked fixture")
        disassembly = subprocess.check_output([objdump, "-d", "--triple=armv7a-none-eabi", obj], text=True)
        disassembly = disassembly.replace(str(obj), "a32_banked_fixture.o")
        production = subprocess.run([args.runner.resolve(), "--trace"], capture_output=True, text=True, check=True)
        trace = [json.loads(line[6:]) for line in production.stdout.splitlines() if line.startswith("TRACE ")]
        if len(trace) != len(code)//4 + 1:
            raise RuntimeError(f"unexpected production trace length {len(trace)}")
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        command = [args.qemu, "-M", "virt-11.0", "-cpu", "cortex-a15", "-m", "64M",
                   "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null",
                   "-no-reboot", "-device", f"loader,file={raw},addr=0x{BASE:x},cpu-num=0,force-raw=on",
                   "-S", "-gdb", f"tcp:127.0.0.1:{port}"]
        proc = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        connection = None
        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if proc.poll() is not None:
                    raise RuntimeError(f"QEMU exited: {proc.stderr.read().decode(errors='replace')}")
                try:
                    connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                    break
                except OSError:
                    time.sleep(.1)
            if connection is None:
                raise RuntimeError("QEMU GDB connection timed out")
            rsp = RSP(connection)
            regs = rsp.register_map()
            rsp.write_register(regs["cpsr"], 0x1D3)
            for i in range(16):
                rsp.write_register(regs[f"r{i}"], BASE if i == 15 else 0)
            snapshots = []
            observations = 0
            for index, expected in enumerate(trace):
                if index:
                    stop = rsp.request("s")
                    if not stop.startswith(("T", "S")):
                        raise RuntimeError(f"step {index}: {stop}")
                actual = [rsp.read_register(regs[f"r{i}"]) for i in range(16)]
                cpsr = rsp.read_register(regs["cpsr"])
                if actual != expected["registers"] or cpsr != expected["cpsr"]:
                    raise RuntimeError(f"step {index}: QEMU {actual}, CPSR {cpsr:08x}; production {expected}")
                observed = None
                if index:
                    word = int.from_bytes(code[4*(index-1):4*index], "little")
                    # Unconditional MRS SPSR observes the previous mode's SPSR.
                    if (word & 0xFFFF0FFF) == 0xE14F0000:
                        rd = (word >> 12) & 15
                        observed = actual[rd]
                        if observed != trace[index-1]["spsr"]:
                            raise RuntimeError(f"saved status mismatch at {index}")
                        observations += 1
                snapshots.append({"index": index, "registers": [f"0x{x:08x}" for x in actual],
                                  "cpsr": f"0x{cpsr:08x}", "mode": f"0x{cpsr & 31:02x}",
                                  "observed_spsr": None if observed is None else f"0x{observed:08x}"})
            evidence = {
                "profile": "ARMv7-A A32 little-endian, limited banked-state subset",
                "assembler": subprocess.check_output([clang, "--version"], text=True).splitlines()[0],
                "disassembler": subprocess.check_output([objdump, "--version"], text=True).splitlines()[1].strip(),
                "qemu": subprocess.check_output([args.qemu, "--version"], text=True).splitlines()[0],
                "machine": "virt-11.0", "cpu": "cortex-a15", "base": hex(BASE),
                "source": str(SOURCE.relative_to(ROOT)).replace("\\", "/"),
                "machine_code_hex": code.hex(" "), "disassembly": disassembly,
                "initial": snapshots[0], "steps": snapshots[1:], "final": snapshots[-1],
                "agreement": f"{len(trace)-1} steps, all visible registers and CPSR; {observations} SPSR reads observed via guest MRS",
                "limits": "Inactive banks are observed through guest mode changes and MRS. Initial inactive SPSRs are not compared before guest initialization."
            }
            args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
            print(evidence["agreement"])
        finally:
            if connection:
                connection.close()
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
