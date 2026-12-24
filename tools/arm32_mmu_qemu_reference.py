#!/usr/bin/env python3
"""Run the ARM32-7 short-descriptor fixture on QEMU's Cortex-A15 MMU."""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import socket
import subprocess
import tempfile
import time


ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = ROOT / "tests/fixtures/arm32/a32_mmu.S"
BINARY = ROOT / "tests/fixtures/arm32/a32_mmu.bin"
LLVM = pathlib.Path(r"C:\Program Files\LLVM\bin")
QEMU = pathlib.Path(r"C:\Program Files\qemu\qemu-system-arm.exe")


class RSP:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.sock.settimeout(5)

    def _packet(self) -> str:
        while True:
            marker = self.sock.recv(1)
            if not marker:
                raise RuntimeError("QEMU closed the GDB remote connection")
            if marker == b"$":
                break
        body = bytearray()
        while True:
            byte = self.sock.recv(1)
            if byte == b"#":
                break
            if not byte:
                raise RuntimeError("truncated QEMU GDB remote packet")
            body.extend(byte)
        checksum = self.sock.recv(2)
        if int(checksum, 16) != (sum(body) & 0xFF):
            raise RuntimeError("QEMU GDB packet checksum mismatch")
        self.sock.sendall(b"+")
        return body.decode("ascii")

    def request(self, payload: str) -> str:
        data = payload.encode("ascii")
        self.sock.sendall(b"$" + data + b"#" + f"{sum(data) & 0xff:02x}".encode())
        return self._packet()

    def registers(self) -> dict[str, int]:
        self.request("qSupported:multiprocess+;qXfer:features:read+")
        pending = ["target.xml"]
        result: dict[str, int] = {}
        seen: set[str] = set()
        next_reg = 0
        while pending:
            annex = pending.pop(0)
            if annex in seen:
                continue
            seen.add(annex)
            offset = 0
            xml = ""
            while True:
                response = self.request(f"qXfer:features:read:{annex}:{offset:x},400")
                if not response or response[0] not in "ml":
                    raise RuntimeError(f"QEMU target XML unavailable: {annex} {response!r}")
                xml += response[1:]
                offset += len(response) - 1
                if response[0] == "l":
                    break
            import re
            pending.extend(re.findall(r"<(?:[A-Za-z0-9_]+:)?include\b[^>]*href=['\"]([^'\"]+)", xml))
            for node in re.findall(r"<(?:[A-Za-z0-9_]+:)?reg\b([^>]*)/?>", xml):
                attrs = dict(re.findall(r"([A-Za-z_][A-Za-z0-9_-]*)=['\"]([^'\"]*)", node))
                if "name" in attrs:
                    number = int(attrs.get("regnum", next_reg))
                    result[attrs["name"]] = number
                    next_reg = number + 1
        for alias, canonical in (("r13", "sp"), ("r14", "lr"), ("r15", "pc")):
            if canonical in result:
                result[alias] = result[canonical]
        return result

    def read_reg(self, number: int) -> int:
        data = self.request(f"p{number:x}")
        if data.startswith("E") or len(data) != 8:
            raise RuntimeError(f"QEMU register read failed: p{number:x} -> {data!r}")
        return int.from_bytes(bytes.fromhex(data), "little")

    def write_reg(self, number: int, value: int) -> None:
        data = (value & 0xFFFFFFFF).to_bytes(4, "little").hex()
        if self.request(f"P{number:x}={data}") != "OK":
            raise RuntimeError(f"QEMU register write failed: P{number:x}")

    def read_mem(self, address: int, size: int) -> bytes:
        data = self.request(f"m{address:x},{size:x}")
        if data.startswith("E") or len(data) != size * 2:
            raise RuntimeError(f"QEMU memory read failed at 0x{address:x}: {data!r}")
        return bytes.fromhex(data)

    def write_mem(self, address: int, data: bytes) -> None:
        if self.request(f"M{address:x},{len(data):x}:{data.hex()}") != "OK":
            raise RuntimeError(f"QEMU memory write failed at 0x{address:x}")


def u32(data: bytes) -> int:
    return int.from_bytes(data, "little")


def run(args: argparse.Namespace) -> dict:
    clang = args.llvm_bin / "clang.exe"
    objdump = args.llvm_bin / "llvm-objdump.exe"
    objcopy = args.llvm_bin / "llvm-objcopy.exe"
    with tempfile.TemporaryDirectory(prefix="arm32-mmu-qemu-") as temp_name:
        temp = pathlib.Path(temp_name)
        obj, raw = temp / "a32_mmu.o", temp / "a32_mmu.bin"
        assemble = [str(clang), "--target=armv7a-none-eabi", "-mcpu=cortex-a15", "-c",
                    str(args.source), "-o", str(obj)]
        subprocess.run(assemble, check=True, capture_output=True, text=True)
        subprocess.run([str(objcopy), "--dump-section", f".text={raw}", str(obj)],
                       check=True, capture_output=True, text=True)
        disassembly = subprocess.run(
            [str(objdump), "-d", "--triple=armv7a-none-eabi", str(obj)],
            check=True, capture_output=True, text=True).stdout
        code = raw.read_bytes()
        if code != args.binary.read_bytes():
            raise RuntimeError("independent assembly differs from checked-in MMU fixture")

        probe = socket.socket()
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        qemu_command = [str(args.qemu), "-M", args.machine, "-cpu", "cortex-a15",
            "-m", "64M", "-nodefaults", "-display", "none", "-monitor", "none",
            "-serial", "null", "-no-reboot", "-device",
            f"loader,file={raw},addr=0,cpu-num=0,force-raw=on", "-S", "-gdb",
            f"tcp:127.0.0.1:{port}"]
        qemu = subprocess.Popen(qemu_command, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        connection = None
        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if qemu.poll() is not None:
                    raise RuntimeError(f"QEMU exited before GDB connection: {qemu.returncode}")
                try:
                    connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                    break
                except OSError:
                    time.sleep(0.1)
            if connection is None:
                raise RuntimeError("timed out waiting for QEMU GDB endpoint")
            rsp = RSP(connection)
            regs = rsp.registers()
            if "cpsr" not in regs or any(f"r{i}" not in regs for i in range(16)):
                raise RuntimeError(f"QEMU register map incomplete: {regs}")
            rsp.write_reg(regs["cpsr"], 0xD3)
            for i in range(16):
                rsp.write_reg(regs[f"r{i}"], 0)
            rsp.write_reg(regs["r15"], 0x1000)
            rsp.write_mem(0x10020, (0xAABBCCDD).to_bytes(4, "little"))
            boundaries = []
            for step in range(160):
                stop = rsp.request("s")
                if not stop.startswith(("T", "S")):
                    raise RuntimeError(f"QEMU single-step failed at boundary {step}: {stop!r}")
                pc = rsp.read_reg(regs["pc"])
                cpsr = rsp.read_reg(regs["cpsr"])
                r = [rsp.read_reg(regs[f"r{i}"]) for i in range(16)]
                boundaries.append({"step": step + 1, "pc": f"0x{pc:08x}",
                    "mode": f"0x{cpsr & 31:02x}", "cpsr": f"0x{cpsr:08x}",
                    "r4": f"0x{r[4]:08x}", "r8": f"0x{r[8]:08x}",
                    "r9": f"0x{r[9]:08x}", "r10": f"0x{r[10]:08x}",
                    "r11": f"0x{r[11]:08x}", "r12": f"0x{r[12]:08x}"})
                if r[11] == 0x66:
                    break
            else:
                changes = [row for i, row in enumerate(boundaries)
                           if i == 0 or row["pc"] != boundaries[i - 1]["pc"] or
                           row["mode"] != boundaries[i - 1]["mode"]]
                try:
                    table_debug = [u32(rsp.read_mem(0x4000 + i * 4, 4)) for i in range(5)]
                except Exception as error:
                    table_debug = [str(error)]
                raise RuntimeError("QEMU MMU workload did not reach its guest signature; " +
                                   json.dumps({"changes": changes, "table": table_debug}))

            table = [u32(rsp.read_mem(0x4000 + i * 4, 4)) for i in range(5)]
            table_bytes = b"".join(rsp.read_mem(0x4000 + offset, 256)
                                     for offset in range(0, 0x4000, 256))
            physical = [u32(rsp.read_mem(0x10020, 4)), u32(rsp.read_mem(0x10024, 4))]
            fault_log = [u32(rsp.read_mem(0x6000 + i * 4, 4)) for i in range(6)]
            if table != [0x11C02, 0, 0x11C02, 0x21812, 0x11C22]:
                raise RuntimeError(f"QEMU guest page-table bytes differ: {table!r}")
            if physical != [0xAABBCCDD, 0xAABBCCDD]:
                raise RuntimeError(f"QEMU translated physical bytes differ: {physical!r}")
            if fault_log != [0x80D, 0x00310024, 0x19, 0x00400020, 5, 0x00500020]:
                raise RuntimeError(f"QEMU abort observations differ: {fault_log!r}")
            if rsp.read_reg(regs["r12"]) != 0xAABBCCDD:
                raise RuntimeError("MMU-disabled identity control read did not complete")
            version = subprocess.run([str(args.qemu), "--version"], check=True,
                                     capture_output=True, text=True).stdout.splitlines()[0]
            recorded_command = [arg.replace(str(raw), "<independently-assembled-a32_mmu.bin>")
                                for arg in qemu_command]
            recorded_command[-1] = "tcp:127.0.0.1:<ephemeral-port>"
            recorded_assembler = ["clang", "--target=armv7a-none-eabi", "-mcpu=cortex-a15", "-c",
                "tests/fixtures/arm32/a32_mmu.S", "-o", "<temporary-object>"]
            return {
                "reference_emulator": version,
                "machine": f"{args.machine}, Cortex-A15, 64 MiB, real ARM stage-1 short-descriptor MMU",
                "qemu_command": recorded_command,
                "reproduction_command": "python tools/arm32_mmu_qemu_reference.py --machine none --output build-arm32-7-debug/arm32-7-qemu-mmu.json",
                "assembler_command": recorded_assembler,
                "assembler_version": subprocess.run([str(clang), "--version"], check=True,
                    capture_output=True, text=True).stdout.splitlines()[0],
                "fixture": {"source": str(args.source.relative_to(ROOT)),
                    "binary": str(args.binary.relative_to(ROOT)), "bytes": len(code),
                    "source_sha256": hashlib.sha256(args.source.read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
                    "binary_sha256": hashlib.sha256(code).hexdigest(),
                    "disassembly": disassembly},
                "guest_page_table": {"ttbr0_base": "0x00004000", "bytes_read_from_qemu": len(table_bytes),
                    "sha256": hashlib.sha256(table_bytes).hexdigest(),
                    "populated_words": [f"0x{x:08x}" for x in table]},
                "initial_state": {"cpsr": "0x000000d3", "pc": "0x00001000",
                    "physical_0x10020": "0xaabbccdd"},
                "instruction_boundaries": boundaries,
                "observations": {"page_table_words_at_0x4000": [f"0x{x:08x}" for x in table],
                    "physical_words_at_0x10020": [f"0x{x:08x}" for x in physical],
                    "MMU_disabled_control_read_r12": "0xaabbccdd",
                    "guest_abort_log_at_0x6000": [f"0x{x:08x}" for x in fault_log],
                    "completion": "r11=0x66", "completed_steps": len(boundaries)},
                "agreement": "QEMU executed guest-configured TTBR0 sections, non-identity data access, User AP access, permission/domain/translation abort handlers, and deterministic completion.",
                "limitations": ["TTBR1 selection is intentionally unobservable because TTBCR.N=0 selects TTBR0 for all VAs.",
                    "No TLB stale-translation behavior is claimed; production policy walks each access.",
                    "The production subset excludes coarse page tables, supersections, and cacheable/shareable attribute combinations."],
            }
        finally:
            if connection:
                connection.close()
            qemu.terminate()
            try:
                qemu.wait(timeout=5)
            except subprocess.TimeoutExpired:
                qemu.kill()
                qemu.wait(timeout=5)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=pathlib.Path, default=SOURCE)
    parser.add_argument("--binary", type=pathlib.Path, default=BINARY)
    parser.add_argument("--llvm-bin", type=pathlib.Path, default=LLVM)
    parser.add_argument("--qemu", type=pathlib.Path, default=QEMU)
    parser.add_argument("--machine", default="none")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    args = parser.parse_args()
    evidence = run(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
    print(evidence["agreement"])
    print(f"Wrote {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
