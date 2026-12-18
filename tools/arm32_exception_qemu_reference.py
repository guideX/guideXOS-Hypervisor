#!/usr/bin/env python3
"""Compare production exception lifecycles against independently stepped QEMU."""
import argparse
import json
import pathlib
import socket
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
from arm32_qemu_reference import ROOT, RSP, DEFAULT_LLVM, DEFAULT_QEMU


def run_fixture(name, args, temp):
    source = ROOT / f"tests/fixtures/arm32/a32_{name}_exception.S"
    binary = source.with_suffix(".bin")
    clang, copy, dump = (args.llvm_bin / (n + ".exe") for n in
                         ("clang", "llvm-objcopy", "llvm-objdump"))
    obj, raw = temp / (name + ".o"), temp / (name + ".bin")
    subprocess.run([clang, "--target=armv7a-none-eabi", "-mcpu=cortex-a15",
                    "-c", source, "-o", obj], check=True)
    subprocess.run([copy, "--dump-section", f".text={raw}", obj], check=True)
    code = raw.read_bytes()
    if code != binary.read_bytes():
        raise RuntimeError(f"{name}: assembled bytes differ from checked fixture")
    disassembly = subprocess.check_output([dump, "-d", "--triple=armv7a-none-eabi", obj],
                                           text=True).replace(str(obj), name + ".o")
    result = subprocess.run([args.runner.resolve(), "--trace-exception", name],
                            capture_output=True, text=True, check=True)
    trace = [json.loads(line[6:]) for line in result.stdout.splitlines() if line.startswith("TRACE ")]
    if len(trace) < 2:
        raise RuntimeError(f"{name}: missing production trace")
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    command = [args.qemu, "-M", "virt-11.0", "-cpu", "cortex-a15", "-m", "64M",
               "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null",
               "-no-reboot", "-device", f"loader,file={raw},addr=0,force-raw=on",
               "-device", f"loader,file={temp / 'observer.bin'},addr=0x41000000,force-raw=on",
               "-S", "-gdb", f"tcp:127.0.0.1:{port}"]
    proc = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    connection = None
    try:
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                raise RuntimeError("QEMU exited: " + proc.stderr.read().decode(errors="replace"))
            try:
                connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                time.sleep(.1)
        if connection is None:
            raise RuntimeError("QEMU GDB connection timed out")
        rsp = RSP(connection)
        regs = rsp.register_map()
        rsp.write_register(regs["cpsr"], trace[0]["cpsr"])
        for i, value in enumerate(trace[0]["registers"]):
            rsp.write_register(regs[f"r{i}"], value)
        observations = []
        for index, expected in enumerate(trace):
            previous_pc = trace[index-1]["registers"][15] if index else None
            if index:
                stop = rsp.request("s")
                if not stop.startswith(("T", "S")):
                    raise RuntimeError(f"{name} step {index}: {stop}")
            actual = [rsp.read_register(regs[f"r{i}"]) for i in range(16)]
            cpsr = rsp.read_register(regs["cpsr"])
            if actual != expected["registers"] or cpsr != expected["cpsr"]:
                raise RuntimeError(f"{name} step {index}: QEMU {actual}, CPSR {cpsr:08x}; VM {expected}")
            reference_spsr = None
            if index and (cpsr & 31) in (0x11, 0x12, 0x13, 0x17, 0x1b):
                # Execute an independently assembled MRS in scratch RAM. Restore
                # the scratch register and PC before resuming the fixture.
                rsp.write_register(regs["r15"], 0x41000000)
                stop = rsp.request("s")
                if not stop.startswith(("T", "S")):
                    raise RuntimeError(f"{name} SPSR observation {index}: {stop}")
                reference_spsr = rsp.read_register(regs["r12"])
                rsp.write_register(regs["r12"], actual[12])
                rsp.write_register(regs["r15"], actual[15])
                if (rsp.read_register(regs["r12"]) != actual[12]
                        or rsp.read_register(regs["r15"]) != actual[15]
                        or rsp.read_register(regs["cpsr"]) != cpsr):
                    raise RuntimeError(f"{name} SPSR observation changed fixture state at {index}")
                if reference_spsr != expected["spsr"]:
                    raise RuntimeError(f"{name} step {index}: SPSR {reference_spsr:08x}; VM {expected['spsr']}")
            word = int.from_bytes(code[previous_pc:previous_pc+4], "little") if previous_pc is not None else None
            event = "initial" if word is None else "instruction"
            if word is not None and actual[15] in (4, 8):
                if (word & 0x0F000000) == 0x0F000000:
                    event = "supervisor_call_entry"
                elif (word & 0x0FF000F0) == 0x07F000F0:
                    event = "undefined_instruction_entry"
            if word is not None and (word & 0x0FFFFFFF) == 0x01B0F00E:
                if actual[15] != ((previous_pc + 4) & 0xFFFFFFFF):
                    event = "exception_return"
            observed = None
            if word is not None and (word & 0x0FFF0FFF) == 0x014F0000:
                rd = (word >> 12) & 15
                # Only count an executed MRS when it yielded the saved status.
                if actual[rd] == trace[index-1]["spsr"]:
                    observed = actual[rd]
            observations.append({"index": index, "executed_address": previous_pc,
                "instruction": None if word is None else f"0x{word:08x}",
                "event": event, "exception_lr": actual[14] if event.endswith("_entry") else None,
                "registers": [f"0x{x:08x}" for x in actual], "cpsr": f"0x{cpsr:08x}",
                "mode": f"0x{cpsr & 31:02x}", "vm_spsr": expected["spsr"],
                "reference_spsr": reference_spsr,
                "observed_spsr": observed})
        return {"source": str(source.relative_to(ROOT)).replace("\\", "/"),
                "machine_code_hex": code.hex(" "), "disassembly": disassembly,
                "boundaries": observations, "steps_matched": len(trace)-1}
    finally:
        if connection:
            connection.close()
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--llvm-bin", type=pathlib.Path, default=DEFAULT_LLVM)
    parser.add_argument("--qemu", type=pathlib.Path, default=DEFAULT_QEMU)
    parser.add_argument("--runner", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path, default=ROOT / "docs/arm32/ARM32-3-reference-evidence.json")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="arm32-exception-", dir=ROOT / "build-arm32-debug") as tmp:
        temp = pathlib.Path(tmp)
        observer = ROOT / "tests/fixtures/arm32/a32_spsr_observer.S"
        subprocess.run([args.llvm_bin / "clang.exe", "--target=armv7a-none-eabi",
                        "-mcpu=cortex-a15", "-c", observer, "-o", temp / "observer.o"], check=True)
        subprocess.run([args.llvm_bin / "llvm-objcopy.exe", "--dump-section",
                        f".text={temp / 'observer.bin'}", temp / "observer.o"], check=True)
        observer_bytes = (temp / "observer.bin").read_bytes().hex(" ")
        observer_disassembly = subprocess.check_output(
            [args.llvm_bin / "llvm-objdump.exe", "-d", "--triple=armv7a-none-eabi",
             temp / "observer.o"], text=True).replace(str(temp / "observer.o"), "observer.o")
        names = ("svc", "udf", "nested", "same_mode")
        fixtures = [run_fixture(name, args, temp) for name in names]
    evidence = {"profile": "A32 little endian, low vectors, no security or virtualization extensions",
        "assembler": subprocess.check_output([args.llvm_bin / "clang.exe", "--version"], text=True).splitlines()[0],
        "disassembler": subprocess.check_output([args.llvm_bin / "llvm-objdump.exe", "--version"], text=True).splitlines()[1].strip(),
        "qemu": subprocess.check_output([args.qemu, "--version"], text=True).splitlines()[0],
        "machine": "virt-11.0", "cpu": "cortex-a15", "memory": "64M; fixture loaded at 0",
        "initial": "CPSR=0x1d3, R6=0x10, PC=0x1000, other visible registers zero",
        "observer": {"source": "tests/fixtures/arm32/a32_spsr_observer.S",
                     "address": "0x41000000", "machine_code_hex": observer_bytes,
                     "disassembly": observer_disassembly},
        "comparison": "All visible registers and CPSR at each boundary. Current SPSR is read with an independently assembled MRS in scratch RAM after each boundary with an SPSR, except initial reset. PC and R12 are restored after observation. Inactive banks are observed when selected.",
        "fixtures": fixtures}
    args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
    print(", ".join(f"{n}: {f['steps_matched']} steps" for n, f in zip(names, fixtures)))


if __name__ == "__main__":
    main()
