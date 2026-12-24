#!/usr/bin/env python3
"""Assemble X86-5 reset bytes and record bounded Unicorn 16-bit execution."""
import argparse
import hashlib
import subprocess
import zlib
from pathlib import Path

from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, __version__
from unicorn.x86_const import (
    UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
    UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI,
    UC_X86_REG_EIP, UC_X86_REG_EFLAGS, UC_X86_REG_CS, UC_X86_REG_DS,
    UC_X86_REG_ES, UC_X86_REG_SS, UC_X86_REG_FS, UC_X86_REG_GS,
)

ROOT = Path(__file__).resolve().parents[1]
DIR = ROOT / "tests/fixtures/x86"
SOURCE = DIR / "x86_phase5_reset.asm"
BASE = 0x1000
MEMORY_SIZE = 0x100000
REGS = (UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
        UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI)
SEGS = (UC_X86_REG_ES, UC_X86_REG_CS, UC_X86_REG_SS,
        UC_X86_REG_DS, UC_X86_REG_FS, UC_X86_REG_GS)


def generate(directory: Path) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    binary = directory / "x86_phase5_reset.bin"
    listing_path = directory / "x86_phase5_reset.nasm.lst"
    subprocess.run(["nasm", "-f", "bin", str(SOURCE), "-o", str(binary),
                    "-l", str(listing_path)], check=True)
    code = binary.read_bytes()
    listing_path.write_text(
        "\n".join(line.rstrip() for line in listing_path.read_text(encoding="ascii").splitlines()) + "\n",
        encoding="ascii", newline="\n")
    disassembly = directory / "x86_phase5_reset.ndisasm"
    disassembly.write_text(
        subprocess.check_output(["ndisasm", "-b", "16", "-o", "0xfffffff0", str(binary)], text=True),
        encoding="ascii", newline="\n")

    emu = Uc(UC_ARCH_X86, UC_MODE_16)
    emu.mem_map(0, MEMORY_SIZE)
    emu.mem_write(BASE, code)
    for reg in SEGS:
        emu.reg_write(reg, 0)
    emu.reg_write(UC_X86_REG_EFLAGS, 2)
    emu.reg_write(UC_X86_REG_EIP, BASE)
    rows = ["step ip next_ip eflags eax ecx edx ebx esp ebp esi edi ram_crc32"]
    for step in range(4):
        ip = emu.reg_read(UC_X86_REG_EIP) & 0xFFFF
        emu.emu_start(ip, MEMORY_SIZE, count=1)
        next_ip = emu.reg_read(UC_X86_REG_EIP) & 0xFFFF
        fields = [ip, next_ip, emu.reg_read(UC_X86_REG_EFLAGS)]
        fields.extend(emu.reg_read(register) for register in REGS)
        crc = zlib.crc32(bytes(emu.mem_read(0, MEMORY_SIZE)))
        rows.append(f"{step} " + " ".join(f"0x{value & 0xffffffff:08x}" for value in fields) +
                    f" 0x{crc:08x}")
    if emu.mem_read(0x12, 2) != b"\x34\x12":
        raise RuntimeError("Unicorn did not store the expected DS:BX+SI word")
    trace = directory / "x86_phase5_reset.tsv"
    trace.write_text("\n".join(rows) + "\n", encoding="ascii", newline="\n")
    files = (SOURCE, binary, listing_path, disassembly, trace)
    manifest = directory / "x86_phase5_reset_SHA256SUMS"
    manifest.write_text("".join(
        f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n" for path in files),
        encoding="ascii", newline="\n")
    print(f"X86-5 reset fixture: {len(code)} bytes, {len(rows) - 1} Unicorn boundaries")
    print(f"NASM binary SHA-256: {hashlib.sha256(code).hexdigest()}")
    print(subprocess.check_output(["nasm", "-v"], text=True).strip())
    print(subprocess.check_output(["ndisasm", "-v"], text=True).strip())
    print(f"Unicorn {__version__}")


def verify(directory: Path) -> None:
    manifest = directory / "x86_phase5_reset_SHA256SUMS"
    count = 0
    for line in manifest.read_text(encoding="ascii").splitlines():
        digest, name = line.split("  ", 1)
        path = SOURCE if name == SOURCE.name else directory / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"hash mismatch: {path}")
        count += 1
    print(f"Verified {count} X86-5 fixture SHA-256 entries")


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
