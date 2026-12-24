#!/usr/bin/env python3
"""Assemble the X86-4 fixture and record externally stepped Unicorn boundaries."""
import argparse
import hashlib
import re
import subprocess
import zlib
from pathlib import Path

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, __version__
from unicorn.x86_const import (
    UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
    UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI,
    UC_X86_REG_EIP, UC_X86_REG_EFLAGS,
)

ROOT = Path(__file__).resolve().parents[1]
DIR = ROOT / "tests/fixtures/x86"
SOURCE = DIR / "x86_phase4.asm"
BASE = 0x1000
MEMORY_SIZE = 0x100000
INITIAL_ESP = 0x90000
INITIAL_EFLAGS = 0x202
REGS = (UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
        UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI)
CHECKPOINTS = (
    "cp_before_taken_jcc", "cp_before_not_taken_jcc", "cp_before_call",
    "cp_after_call", "cp_nested_frame", "cp_before_ret", "cp_before_push",
    "cp_before_pop", "cp_after_stack_write", "cp_before_indirect_memory_call",
    "cp_before_ret_imm", "program_end",
)


def listing_symbols(listing: str) -> dict[str, int]:
    lines = listing.splitlines()
    symbols = {}
    for index, line in enumerate(lines):
        match = re.match(r"^\s*\d+\s+([A-Za-z_][A-Za-z0-9_]*):\s*$", line)
        if not match or match.group(1) not in CHECKPOINTS:
            continue
        for following in lines[index + 1:]:
            address = re.match(r"^\s*\d+\s+([0-9A-Fa-f]{8})\s+", following)
            if address:
                symbols[match.group(1)] = BASE + int(address.group(1), 16)
                break
    missing = set(CHECKPOINTS) - symbols.keys()
    if missing:
        raise ValueError("NASM listing omitted checkpoint symbols: " + ", ".join(sorted(missing)))
    return symbols


def generate(directory: Path) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    binary = directory / "x86_phase4.bin"
    listing_path = directory / "x86_phase4.nasm.lst"
    subprocess.run(["nasm", "-f", "bin", str(SOURCE), "-o", str(binary), "-l", str(listing_path)], check=True)
    machine_code = binary.read_bytes()
    listing = "\n".join(line.rstrip() for line in listing_path.read_text(encoding="ascii").splitlines()) + "\n"
    listing_path.write_text(listing, encoding="ascii", newline="\n")
    symbols = listing_symbols(listing)
    end_ip = symbols["program_end"]
    code_size = end_ip - BASE
    disassembly_path = directory / "x86_phase4.ndisasm"
    temp_code = directory / "x86_phase4_code.tmp.bin"
    temp_code.write_bytes(machine_code[:code_size])
    disassembly_path.write_text(
        subprocess.check_output(["ndisasm", "-b", "32", "-o", hex(BASE), str(temp_code)], text=True),
        encoding="ascii", newline="\n")
    temp_code.unlink()
    symbols_path = directory / "x86_phase4_symbols.tsv"
    symbols_path.write_text("name address\n" + "".join(f"{name} 0x{symbols[name]:08x}\n" for name in CHECKPOINTS),
                            encoding="ascii", newline="\n")

    emu = Uc(UC_ARCH_X86, UC_MODE_32)
    emu.mem_map(0, MEMORY_SIZE)
    emu.mem_write(BASE, machine_code)
    emu.reg_write(UC_X86_REG_ESP, INITIAL_ESP)
    emu.reg_write(UC_X86_REG_EFLAGS, INITIAL_EFLAGS)
    emu.reg_write(UC_X86_REG_EIP, BASE)
    rows = ["step ip next_ip eflags eax ecx edx ebx esp ebp esi edi ram_crc32"]
    while emu.reg_read(UC_X86_REG_EIP) != end_ip:
        ip = emu.reg_read(UC_X86_REG_EIP)
        emu.emu_start(ip, MEMORY_SIZE, count=1)
        next_ip = emu.reg_read(UC_X86_REG_EIP)
        if len(rows) > 20000:
            raise ValueError("fixture exceeded the external instruction budget")
        ram_crc = zlib.crc32(bytes(emu.mem_read(0, MEMORY_SIZE)))
        fields = [ip, next_ip, emu.reg_read(UC_X86_REG_EFLAGS)]
        fields.extend(emu.reg_read(register) for register in REGS)
        rows.append(f"{len(rows) - 1} " + " ".join(f"0x{value & 0xffffffff:08x}" for value in fields) +
                    f" 0x{ram_crc:08x}")
    trace_path = directory / "x86_phase4.tsv"
    trace_path.write_text("\n".join(rows) + "\n", encoding="ascii", newline="\n")

    files = (SOURCE, binary, listing_path, disassembly_path, symbols_path, trace_path)
    manifest = directory / "x86_phase4_SHA256SUMS"
    manifest.write_text("".join(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n" for path in files),
                        encoding="ascii", newline="\n")
    print(f"X86-4 fixture: {len(machine_code)} bytes, end=0x{end_ip:08x}, instructions={len(rows) - 1}")
    print(f"NASM binary SHA-256: {hashlib.sha256(machine_code).hexdigest()}")
    print(f"NDISASM listing: {disassembly_path.name}; Unicorn boundaries: {len(rows) - 1}")
    print("Checkpoint symbols: " + ", ".join(f"{name}=0x{symbols[name]:08x}" for name in CHECKPOINTS))
    print(subprocess.check_output(["nasm", "-v"], text=True).strip())
    print(subprocess.check_output(["ndisasm", "-v"], text=True).strip())
    print(f"Unicorn {__version__}")


def verify(directory: Path) -> None:
    manifest = directory / "x86_phase4_SHA256SUMS"
    count = 0
    for line in manifest.read_text(encoding="ascii").splitlines():
        digest, name = line.split("  ", 1)
        path = SOURCE if name == SOURCE.name else directory / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"hash mismatch: {path}")
        count += 1
    print(f"Verified {count} X86-4 fixture SHA-256 entries")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", type=Path, default=DIR)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    if args.verify:
        verify(args.directory)
    else:
        generate(args.directory)


if __name__ == "__main__":
    main()
