#!/usr/bin/env python3
"""Compare guest system-control workloads with independently stepped QEMU."""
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

FIXTURES = ROOT / "tests/fixtures/arm32"
SCRATCH = 0x41000000


def sha(data):
    return hashlib.sha256(data).hexdigest()


def assemble(name, args, temp):
    source = FIXTURES / f"a32_{name}.S"
    obj, raw = temp / f"{name}.o", temp / f"{name}.bin"
    subprocess.run([args.llvm_bin / "clang.exe", "--target=armv7a-none-eabi",
                    "-mcpu=cortex-a15", "-c", source, "-o", obj], check=True)
    subprocess.run([args.llvm_bin / "llvm-objcopy.exe", "--dump-section",
                    f".text={raw}", obj], check=True)
    code = raw.read_bytes()
    checked = FIXTURES / f"a32_{name}.bin"
    if checked.exists() and code != checked.read_bytes():
        raise RuntimeError(f"{name}: assembled bytes differ from checked fixture")
    dump = subprocess.check_output([args.llvm_bin / "llvm-objdump.exe", "-d",
        "--triple=armv7a-none-eabi", obj], text=True).replace(str(obj), obj.name)
    return code, raw, dump


def compare(name, args, temp, observer):
    code, raw, dump = assemble(name, args, temp)
    run = subprocess.run([args.runner.resolve(), "--trace-system-control", name],
                         capture_output=True, text=True, check=True)
    trace = [json.loads(line[6:]) for line in run.stdout.splitlines() if line.startswith("TRACE ")]
    if len(trace) < 2:
        raise RuntimeError("missing production trace")
    if name == "high_vectors":
        # virt-11.0 has no physical RAM at the high vector. The VM separately
        # executes the mapped vector ROM and verifies restored continuation.
        entry = next(i for i, row in enumerate(trace) if row["registers"][15] == 0xffff0008)
        trace = trace[:entry + 1]
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    cmd = [args.qemu, "-M", "virt-11.0", "-cpu", "cortex-a15", "-m", "64M",
           "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null",
           "-no-reboot", "-device", f"loader,file={raw},addr=0,force-raw=on",
           "-device", f"loader,file={observer},addr=0x41000000,force-raw=on",
           "-S", "-gdb", f"tcp:127.0.0.1:{port}"]
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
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
        def step():
            stop = rsp.request("s")
            if not stop.startswith(("T", "S")):
                raise RuntimeError(f"QEMU step: {stop}")
        def read(n):
            return rsp.read_register(regs[n])
        def write(n, v):
            rsp.write_register(regs[n], v)
        def observe(offset):
            cpsr, pc, r12 = read("cpsr"), read("r15"), read("r12")
            write("r15", SCRATCH + offset)
            step()
            if read("r15") != SCRATCH + offset + 4:
                raise RuntimeError(f"observer trapped at {read('r15'):x}, cpsr={read('cpsr'):x}, original={cpsr:x}")
            value = read("r12")
            write("cpsr", cpsr)
            write("r12", r12)
            write("r15", pc)
            if read("cpsr") != cpsr or read("r15") != pc or read("r12") != r12:
                raise RuntimeError("observer changed guest state")
            return value
        # Set the established emulator initialization state independently of its trace.
        write("cpsr", 0x1d3)
        for n in range(16):
            write(f"r{n}", 0)
        midr, mpidr = observe(0), observe(4)
        observations, differences = [], []
        initialized_spsr = set()
        sctlr, vbar = None, None
        for i, expected in enumerate(trace):
            if i:
                step()
            actual = [read(f"r{n}") for n in range(16)]
            cpsr = read("cpsr")
            mode = cpsr & 31
            if i and mode in (0x11, 0x12, 0x13, 0x17, 0x1b):
                prev = trace[i-1]
                address = prev["registers"][15]
                word = int.from_bytes(code[address:address+4], "little")
                if (prev["cpsr"] & 31 != mode or
                    word & 0x0f000000 == 0x0f000000 or
                    word & 0x0ff000f0 == 0x07f000f0):
                    initialized_spsr.add(mode)
            # User mode cannot modify these registers. Carry the last privileged
            # observation through user boundaries without changing guest mode.
            if mode != 0x10:
                sctlr, vbar = observe(8), observe(12)
            spsr = observe(16) if mode in initialized_spsr else None
            comparable = actual.copy()
            # R4 holds the guest's MIDR read throughout both workloads.
            if i and actual[4] == midr and expected["registers"][4] == 0x000f0000:
                comparable[4] = 0x000f0000
                differences.append({"boundary": i, "register": "r4",
                                    "qemu": midr, "guideXOS": 0x000f0000})
            if name == "system_control" and i >= 7 and actual[6] == mpidr and expected["registers"][6] == 0:
                comparable[6] = 0
                differences.append({"boundary": i, "register": "r6", "qemu": mpidr, "guideXOS": 0})
            if (comparable != expected["registers"] or cpsr != expected["cpsr"]
                or sctlr != expected["sctlr"] or vbar != expected["vbar"]
                or (spsr is not None and spsr != expected["spsr"])):
                raise RuntimeError(f"{name} boundary {i}: QEMU {actual}, cpsr={cpsr:x}, "
                    f"sctlr={sctlr:x}, vbar={vbar:x}, spsr={spsr}; VM {expected}")
            address = trace[i-1]["registers"][15] if i else None
            instruction = int.from_bytes(code[address:address+4], "little") if i else None
            observations.append({"index": i, "executed_address": address,
                                 "instruction": instruction, "registers": actual, "cpsr": cpsr,
                                 "sctlr": sctlr, "vbar": vbar, "spsr": spsr,
                                 "guideXOS": expected})
        return {"source": f"tests/fixtures/arm32/a32_{name}.S",
                "source_sha256_lf": sha((FIXTURES / f"a32_{name}.S").read_bytes().replace(b"\r\n", b"\n")),
                "sha256": sha(code),
                "disassembly": dump, "steps_matched": len(trace)-1,
                "qemu_midr": midr, "qemu_mpidr": mpidr,
                "identity_differences": differences, "boundaries": observations}
    finally:
        if conn:
            conn.close()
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
    parser.add_argument("--output", type=pathlib.Path,
                        default=ROOT / "docs/arm32/ARM32-4-reference-evidence.json")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="arm32-control-", dir=ROOT / "build-arm32-debug") as directory:
        temp = pathlib.Path(directory)
        observer_code, observer, observer_dump = assemble("cp15_observer", args, temp)
        handler_code, _, handler_dump = assemble("high_handler", args, temp)
        fixtures = [compare(n, args, temp, observer)
                    for n in ("system_control", "high_vectors", "relocated_nested")]
    evidence = {"profile": "ARMv7-A A32 bounded single VBAR view",
        "assembler": subprocess.check_output([args.llvm_bin / "clang.exe", "--version"], text=True).splitlines()[0],
        "disassembler": subprocess.check_output([args.llvm_bin / "llvm-objdump.exe", "--version"], text=True).splitlines()[1].strip(),
        "qemu": subprocess.check_output([args.qemu, "--version"], text=True).splitlines()[0],
        "machine": "virt-11.0", "cpu": "cortex-a15", "memory": "64M",
        "observer": {"source": "tests/fixtures/arm32/a32_cp15_observer.S",
                     "sha256": sha(observer_code), "disassembly": observer_dump},
        "high_vector_handler": {"source": "tests/fixtures/arm32/a32_high_handler.S",
                     "sha256": sha(handler_code), "disassembly": handler_dump,
                     "qualification": "Production VM executes this mapped ROM after high-vector entry."},
        "reproduction": "python tools/arm32_system_control_qemu_reference.py --runner build-arm32-debug/bin/test_arm32_foundation.exe",
        "limitations": ["MIDR is synthetic in guideXOS; QEMU identity is retained in observations.",
                        "MPIDR is 0 in guideXOS and 0x80000000 in QEMU, which implements MP extensions.",
                        "High-vector QEMU comparison ends at entry because virt has no RAM at 0xffff0000.",
                        "The production VM executes the high handler using a mapped ROM and verifies snapshot continuation.",
                        "User-mode control values are carried from the last privileged observation.",
                        "SPSR is observed after a mode-changing exception entry; reset SPSR is excluded."],
        "fixtures": fixtures}
    args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
    print(", ".join(f"{f['steps_matched']} steps" for f in fixtures))


if __name__ == "__main__":
    main()
