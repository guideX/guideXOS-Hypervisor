#!/usr/bin/env python3
"""Inject a real GICv2 IRQ into QEMU and record A32 exception boundaries."""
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
from arm32_qemu_reference import RSP, DEFAULT_LLVM, DEFAULT_QEMU

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = ROOT / "tests/fixtures/arm32/a32_irq_fiq.S"
BINARY = ROOT / "tests/fixtures/arm32/a32_irq_fiq.bin"
GICD = 0x08000000
GICC = 0x08010000


def write32(rsp, address, value):
    data = (value & 0xffffffff).to_bytes(4, "little").hex()
    response = rsp.request(f"M{address:x},4:{data}")
    if response != "OK":
        raise RuntimeError(f"QEMU GDB memory write at 0x{address:08x} failed: {response}")


def read32(rsp, address):
    response = rsp.request(f"m{address:x},4")
    if len(response) != 8 or response.startswith("E"):
        raise RuntimeError(f"QEMU GDB memory read at 0x{address:08x} failed: {response}")
    return int.from_bytes(bytes.fromhex(response), "little")


def wait_for_gdb(process, port):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited before GDB connected (code {process.returncode})")
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=1)
        except OSError:
            time.sleep(0.1)
    raise RuntimeError("timed out waiting for QEMU GDB endpoint")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--llvm-bin", type=pathlib.Path, default=DEFAULT_LLVM)
    parser.add_argument("--qemu", type=pathlib.Path, default=DEFAULT_QEMU)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("--class", choices=("IRQ", "FIQ"), default="IRQ")
    args = parser.parse_args()
    interrupt_class = args.__dict__["class"]
    clang = args.llvm_bin / "clang.exe"
    objcopy = args.llvm_bin / "llvm-objcopy.exe"
    objdump = args.llvm_bin / "llvm-objdump.exe"
    with tempfile.TemporaryDirectory(prefix="arm32-irq-qemu-") as directory:
        temp = pathlib.Path(directory)
        obj, raw = temp / "irq.o", temp / "irq.bin"
        assemble = [str(clang), "--target=armv7a-none-eabi", "-mcpu=cortex-a15",
                    "-c", str(SOURCE), "-o", str(obj)]
        subprocess.run(assemble, check=True, capture_output=True, text=True)
        subprocess.run([str(objcopy), "--dump-section", f".text={raw}", str(obj)],
                       check=True, capture_output=True, text=True)
        code = raw.read_bytes()
        if code != BINARY.read_bytes():
            raise RuntimeError("independently assembled interrupt fixture differs from checked-in bytes")
        disassembly = subprocess.check_output(
            [str(objdump), "-d", "--triple=armv7a-none-eabi", str(obj)], text=True)

        probe = socket.socket()
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        machine = f"virt-11.0,gic-version=2,secure={'on' if interrupt_class == 'FIQ' else 'off'}"
        command = [str(args.qemu), "-M", machine,
                   "-cpu", "cortex-a15", "-m", "64M", "-nodefaults", "-display", "none",
                   "-monitor", "none", "-serial", "null", "-no-reboot", "-device",
                   f"loader,file={raw},addr=0,cpu-num=0,force-raw=on", "-S", "-gdb",
                   f"tcp:127.0.0.1:{port}"]
        process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                                   creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        connection = None
        try:
            connection = wait_for_gdb(process, port)
            connection.settimeout(15)
            rsp = RSP(connection)
            regs = rsp.register_map()
            for required in [f"r{i}" for i in range(16)] + ["cpsr"]:
                if required not in regs:
                    raise RuntimeError(f"QEMU GDB target omits required register {required}")
            rsp.write_register(regs["cpsr"], 0x13)  # SVC, IRQ/FIQ unmasked.
            for i in range(16):
                rsp.write_register(regs[f"r{i}"], 0x13 if i == 0 else 0)
            rsp.write_register(regs["r15"], 4)

            # With Security Extensions disabled, GICv2's single group signals
            # IRQ. With them enabled, secure Group 0 signals FIQ.
            irq_id = 40
            irq_bit = 1 << (irq_id % 32)
            irq_reg = irq_id // 32
            write32(rsp, GICD + 0x000, 0)
            write32(rsp, GICD + 0x100 + 4 * irq_reg, irq_bit)
            write32(rsp, GICC + 0x004, 0xff)
            write32(rsp, GICC + 0x000, 9 if interrupt_class == "FIQ" else 1)
            write32(rsp, GICD + 0x000, 1)
            write32(rsp, GICD + 0x200 + 4 * irq_reg, irq_bit)
            vector = 0x18 if interrupt_class == "IRQ" else 0x1c
            vector_hex = f"{vector:x}"
            bp = rsp.request(f"Z0,{vector_hex},4")
            if bp != "OK":
                raise RuntimeError(f"QEMU rejected IRQ vector breakpoint: {bp}")
            stop = rsp.request("c")
            if not stop.startswith(("T", "S")):
                raise RuntimeError(f"QEMU did not stop after pending IRQ: {stop}")
            pc = rsp.read_register(regs["r15"])
            cpsr = rsp.read_register(regs["cpsr"])
            lr = rsp.read_register(regs["r14"])
            expected_mode = 0x12 if interrupt_class == "IRQ" else 0x11
            expected_masks = 0x180 if interrupt_class == "IRQ" else 0x1c0
            if (pc != vector or (cpsr & 0x1f) != expected_mode or lr != 8 or
                    (cpsr & 0x1c0) != expected_masks):
                state = {f"0x{address:08x}": f"0x{read32(rsp, address):08x}" for address in
                         (GICD, GICD + 0x84, GICD + 0x104, GICD + 0x204,
                          GICC, GICC + 4, GICC + 0x0c)}
                raise RuntimeError(f"QEMU IRQ entry mismatch PC=0x{pc:08x} CPSR=0x{cpsr:08x} "
                                   f"LR=0x{lr:08x} GIC={state}")
            if rsp.request(f"z0,{vector_hex},4") != "OK":
                raise RuntimeError(f"QEMU did not remove the {interrupt_class} vector breakpoint")
            iar = read32(rsp, GICC + 0x00c)
            if (iar & 0x3ff) != irq_id:
                raise RuntimeError(f"GIC acknowledge returned ID {iar & 0x3ff}, expected {irq_id}")
            write32(rsp, GICC + 0x010, iar)

            # Observe the handler and architectural return using QEMU stepping.
            boundaries = [{"event": "exception_entry", "pc": pc, "cpsr": cpsr, "lr_exception": lr,
                           "saved_status": None, "gic_ack_id": iar & 0x3ff}]
            for _ in range(4 if interrupt_class == "IRQ" else 0):
                stop = rsp.request("s")
                if not stop.startswith(("T", "S")):
                    raise RuntimeError(f"QEMU handler step failed: {stop}")
                boundaries.append({"event": "handler_or_return",
                                   "pc": rsp.read_register(regs["r15"]),
                                   "cpsr": rsp.read_register(regs["cpsr"]),
                                   "lr_exception": rsp.read_register(regs["r14"]),
                                   "r8": rsp.read_register(regs["r8"]),
                                   "r9": rsp.read_register(regs["r9"])})
            saved_status = None
            if interrupt_class == "IRQ":
                saved_status = boundaries[-2]["r9"]
                boundaries[0]["saved_status"] = saved_status
                if saved_status != 0x13:
                    raise RuntimeError(f"QEMU saved status mismatch: 0x{saved_status:08x}; {boundaries}")
                if boundaries[-1]["pc"] != 4 or (boundaries[-1]["cpsr"] & 0x1f) != 0x13:
                    raise RuntimeError(f"QEMU IRQ exception return mismatch: {boundaries}")
            version = subprocess.check_output([str(args.qemu), "--version"], text=True).splitlines()[0]
            clang_version = subprocess.check_output([str(clang), "--version"], text=True).splitlines()[0]
            evidence = {
                "reference": f"QEMU system-mode Cortex-A15 with an actual GICv2 {interrupt_class} request",
                "qemu": version,
                "machine": machine,
                "cpu": "cortex-a15",
                "assembler": clang_version,
                "assembly_command": assemble,
                "fixture_source": str(SOURCE.relative_to(ROOT)).replace("\\", "/"),
                "fixture_source_sha256": hashlib.sha256(SOURCE.read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
                "fixture_binary_sha256": hashlib.sha256(code).hexdigest(),
                "fixture_disassembly": disassembly,
                "interrupt_class": interrupt_class,
                "gic": {"distributor": f"0x{GICD:08x}", "cpu_interface": f"0x{GICC:08x}",
                        "interrupt_id": irq_id,
                        "group": "Group 0" if interrupt_class == "FIQ" else "single; Security Extensions disabled",
                         "acknowledged_id": iar & 0x3ff},
                "observed_boundaries": boundaries,
                "agreement": (f"QEMU took IRQ before the current A32 instruction and exception return resumed it at PC 0x4"
                              if interrupt_class == "IRQ" else
                              "QEMU took FIQ before the current A32 instruction and entered FIQ mode at vector +0x1c"),
                "limitations": ["QEMU GDB single-step exposes instruction boundaries, not cycle timing.",
                                "GIC interrupt identification and acknowledgment were observed through the CPU interface.",
                                "FIQ comparison stops at exception entry; QEMU GDB did not provide a stable banked-register and SPSR observation path for this secure FIQ run. Production VM qualification covers FIQ banking, MRS and return."]
            }
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
        finally:
            if connection is not None:
                connection.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


if __name__ == "__main__":
    main()
