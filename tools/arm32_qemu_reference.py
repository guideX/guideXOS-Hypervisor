#!/usr/bin/env python3
"""Assemble, disassemble and single-step the ARM32-1 fixture on pinned QEMU."""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import socket
import subprocess
import tempfile
import time


ROOT = pathlib.Path(__file__).resolve().parents[1]
FIXTURE_SOURCE = ROOT / "tests/fixtures/arm32/a32_dp_fixture.S"
FIXTURE_BINARY = ROOT / "tests/fixtures/arm32/a32_dp_fixture.bin"
DEFAULT_LLVM = pathlib.Path(r"C:\Program Files\LLVM\bin")
DEFAULT_QEMU = pathlib.Path(r"C:\Program Files\qemu\qemu-system-arm.exe")
BASE = 0x1000
RESET_CPSR = 0x000001D3

STEPS = [
    (0, 0x00000000, 0x40000000, "MOVS R0,#0"),
    (1, 0x00000000, 0x60000000, "ADDS R1,R1,#1"),
    (2, 0xFFFFFFFF, 0x80000000, "SUBS R2,R2,#1"),
    (3, 0x80000000, 0x90000000, "ADDS R3,R3,#1"),
    (4, 0x00000080, 0x10000000, "MOVS R4,#0x80"),
    (5, 0xFF000000, 0xB0000000, "MOVS R5,#0xff000000"),
    (6, 0x00000000, 0x70000000, "ADDS R6,R6,R6"),
    (4, 0x00000080, 0x30000000, "MOVS R4,#0x80 (unrotated carry preservation)"),
    (None, None, 0x60000000, "CMP R8,R8"),
    (7, 0x00000011, 0x60000000, "MOVEQ R7,#0x11"),
    (None, None, 0x60000000, "MOVNE R9,#0x22 (failed condition)"),
    (10, 0x000000F0, 0x20000000, "ANDS R10,R11,#0xf0"),
    (12, 0x5F0F5F0F, 0x20000000, "ORRS R12,R12,R13"),
    (14, 0x00000000, 0x60000000, "EORS R14,R14,R14"),
    (10, 0x000000F1, 0x60000000, "ORR R10,R10,#1"),
    (10, 0x00000001, 0x60000000, "EOR R10,R10,#0xf0"),
    (0, 0x00000000, 0x60000000, "MOV R0,R1"),
    (2, 0x80000080, 0x60000000, "ADD R2,R3,R4"),
    (5, 0xFFFFFF80, 0x60000000, "SUB R5,R3,R2"),
    (None, None, 0x60000000, "CMP R3,R3"),
    (0, 0x00001058, 0x60000000, "ADD R0,PC,R1"),
]


class RSP:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.sock.settimeout(5)

    def _packet(self) -> str:
        while True:
            marker = self.sock.recv(1)
            if not marker:
                raise RuntimeError("QEMU closed the GDB remote connection")
            if marker == b"+":
                continue
            if marker == b"-":
                continue
            if marker == b"$":
                break
        body = bytearray()
        while True:
            byte = self.sock.recv(1)
            if not byte:
                raise RuntimeError("truncated QEMU GDB remote packet")
            if byte == b"#":
                break
            body.extend(byte)
        checksum = self.sock.recv(2)
        expected = sum(body) & 0xFF
        if len(checksum) != 2 or int(checksum, 16) != expected:
            raise RuntimeError("QEMU GDB remote packet checksum mismatch")
        self.sock.sendall(b"+")
        return body.decode("ascii")

    def request(self, payload: str) -> str:
        data = payload.encode("ascii")
        packet = b"$" + data + b"#" + f"{sum(data) & 0xff:02x}".encode("ascii")
        self.sock.sendall(packet)
        return self._packet()

    def read_xml(self, annex: str) -> str:
        result = ""
        offset = 0
        while True:
            response = self.request(f"qXfer:features:read:{annex}:{offset:x},400")
            if not response or response[0] not in "ml":
                raise RuntimeError(f"QEMU did not provide target description {annex}: {response!r}")
            result += response[1:]
            offset += len(response) - 1
            if response[0] == "l":
                return result

    def register_map(self) -> dict[str, int]:
        self.request("qSupported:multiprocess+;qXfer:features:read+")
        pending = ["target.xml"]
        seen: set[str] = set()
        registers: dict[str, int] = {}
        self.features = {}
        next_regnum = 0
        while pending:
            annex = pending.pop(0)
            if annex in seen:
                continue
            seen.add(annex)
            xml_text = self.read_xml(annex)
            self.features[annex] = xml_text
            pending.extend(re.findall(r"<(?:[A-Za-z0-9_]+:)?include\b[^>]*href=['\"]([^'\"]+)", xml_text))
            for node in re.findall(r"<reg\b([^>]*)/?>", xml_text):
                attributes = dict(re.findall(r"([A-Za-z_][A-Za-z0-9_-]*)=['\"]([^'\"]*)", node))
                if "name" in attributes:
                    number = int(attributes["regnum"]) if "regnum" in attributes else next_regnum
                    registers[attributes["name"]] = number
                    next_regnum = number + 1
        for alias, canonical in (("r13", "sp"), ("r14", "lr"), ("r15", "pc")):
            if canonical in registers:
                registers[alias] = registers[canonical]
        return registers

    def read_register(self, number: int) -> int:
        response = self.request(f"p{number:x}")
        if not response or response.startswith("E") or len(response) != 8:
            raise RuntimeError(f"failed to read ARM32 register {number}: {response!r}")
        return int.from_bytes(bytes.fromhex(response), "little")

    def write_register(self, number: int, value: int) -> None:
        value_bytes = (value & 0xFFFFFFFF).to_bytes(4, "little").hex()
        response = self.request(f"P{number:x}={value_bytes}")
        if response != "OK":
            raise RuntimeError(f"failed to set ARM32 register {number}: {response!r}")


def run(args: argparse.Namespace) -> dict:
    llvm = args.llvm_bin
    clang = args.clang or (llvm / "clang.exe")
    objdump = args.objdump or (llvm / "llvm-objdump.exe")
    objcopy = args.objcopy or (llvm / "llvm-objcopy.exe")
    qemu = args.qemu
    source = args.source

    with tempfile.TemporaryDirectory(prefix="arm32-qemu-") as temp_name:
        temp = pathlib.Path(temp_name)
        obj = temp / "a32_dp_fixture.o"
        raw = temp / "a32_dp_fixture.bin"
        command = [
            str(clang), "--target=armv7a-none-eabi", "-mcpu=cortex-a15", "-c",
            str(source), "-o", str(obj),
        ]
        subprocess.run(command, check=True, capture_output=True, text=True)
        subprocess.run([str(objcopy), "--dump-section", f".text={raw}", str(obj)],
                       check=True, capture_output=True, text=True)
        disassembly = subprocess.run(
            [str(objdump), "-d", "--triple=armv7a-none-eabi", str(obj)],
            check=True, capture_output=True, text=True,
        ).stdout
        machine_code = raw.read_bytes()
        checked_in_code = FIXTURE_BINARY.read_bytes()
        if machine_code != checked_in_code:
            raise RuntimeError("assembled machine code differs from checked-in fixture bytes")
        if len(machine_code) != 4 * len(STEPS):
            raise RuntimeError(f"fixture has {len(machine_code) // 4} instructions, expected {len(STEPS)}")

        probe = socket.socket()
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        qemu_command = [
            str(qemu), "-M", "virt-11.0", "-cpu", "cortex-a15", "-m", "64M",
            "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null",
            "-no-reboot", "-device",
            f"loader,file={raw},addr=0x{BASE:x},cpu-num=0,force-raw=on",
            "-S", "-gdb", f"tcp:127.0.0.1:{port}",
        ]
        creationflags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        process = subprocess.Popen(qemu_command, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL, creationflags=creationflags)
        connection = None
        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before GDB connection (code {process.returncode})")
                try:
                    connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                    break
                except OSError:
                    time.sleep(0.1)
            if connection is None:
                raise RuntimeError("timed out waiting for QEMU GDB endpoint")
            rsp = RSP(connection)
            registers = rsp.register_map()
            required = [f"r{i}" for i in range(16)] + ["cpsr"]
            missing = [name for name in required if name not in registers]
            if missing:
                sample = {name: text[:1200] for name, text in rsp.features.items()}
                raise RuntimeError(f"QEMU register XML lacks required registers: {missing}; got {registers}; XML={sample}")

            initial = [0] * 16
            initial[1] = 0xFFFFFFFF
            initial[3] = 0x7FFFFFFF
            initial[6] = 0x80000000
            initial[8] = 0x456789AB
            initial[11] = 0xF0F0F0F0
            initial[12] = 0x0F0F0F0F
            initial[13] = 0x55005500
            initial[15] = BASE
            initial_registers = list(initial)
            rsp.write_register(registers["cpsr"], RESET_CPSR)
            for index, value in enumerate(initial):
                rsp.write_register(registers[f"r{index}"], value)
            rsp.write_register(registers["r15"], BASE)

            rows = []
            for index, (destination, value, nzcv, name) in enumerate(STEPS):
                stop = rsp.request("s")
                if not stop.startswith("T") and not stop.startswith("S"):
                    raise RuntimeError(f"QEMU single-step failed at {name}: {stop!r}")
                if destination is not None:
                    initial[destination] = value
                initial[15] = BASE + 4 * (index + 1)
                actual = [rsp.read_register(registers[f"r{reg}"]) for reg in range(16)]
                actual_cpsr = rsp.read_register(registers["cpsr"])
                expected_cpsr = RESET_CPSR | nzcv
                mismatches = [
                    f"R{reg}: actual=0x{actual[reg]:08x}, expected=0x{expected:08x}"
                    for reg, expected in enumerate(initial) if actual[reg] != expected
                ]
                if actual_cpsr != expected_cpsr:
                    mismatches.append(
                        f"CPSR: actual=0x{actual_cpsr:08x}, expected=0x{expected_cpsr:08x}"
                    )
                if mismatches:
                    raise RuntimeError(f"QEMU reference mismatch after {name}: " + "; ".join(mismatches))
                rows.append({
                    "index": index,
                    "instruction": name,
                    "pc": f"0x{actual[15]:08x}",
                    "changed_register": None if destination is None else f"r{destination}",
                    "register_value": None if value is None else f"0x{value:08x}",
                    "cpsr": f"0x{actual_cpsr:08x}",
                    "registers": [f"0x{reg:08x}" for reg in actual],
                })
            version = subprocess.run([str(qemu), "--version"], check=True,
                                     capture_output=True, text=True).stdout.splitlines()[0]
            clang_version = subprocess.run([str(clang), "--version"], check=True,
                                           capture_output=True, text=True).stdout.splitlines()[0]
            return {
                "profile": "ARMv7-A A32, little-endian, Cortex-A15 compatible reference CPU",
                "assembler": clang_version,
                "assembler_command": command,
                "machine_code_hex": machine_code.hex(" "),
                "independent_disassembly": disassembly,
                "reference_emulator": version,
                "reference_machine": "virt-11.0",
                "reference_cpu": "cortex-a15",
                "initial_registers": [f"0x{reg:08x}" for reg in initial_registers],
                "initial_cpsr": f"0x{RESET_CPSR:08x}",
                "instruction_results": rows,
                "agreement": f"all {len(STEPS)} instructions matched register and CPSR state after each step",
                "qemu_commit": "v11.0.0-12122-ga4bb4b10c9",
            }
        finally:
            if connection is not None:
                connection.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=pathlib.Path, default=FIXTURE_SOURCE)
    parser.add_argument("--clang", type=pathlib.Path)
    parser.add_argument("--objdump", type=pathlib.Path)
    parser.add_argument("--objcopy", type=pathlib.Path)
    parser.add_argument("--llvm-bin", type=pathlib.Path, default=DEFAULT_LLVM)
    parser.add_argument("--qemu", type=pathlib.Path, default=DEFAULT_QEMU)
    parser.add_argument("--output", type=pathlib.Path, default=ROOT / "docs/arm32/reference-evidence.json")
    args = parser.parse_args()
    evidence = run(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8", newline="\n") as evidence_file:
        evidence_file.write(json.dumps(evidence, indent=2) + "\n")
    print(evidence["agreement"])
    print(f"Wrote {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
