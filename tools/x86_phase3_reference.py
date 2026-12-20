#!/usr/bin/env python3
"""Generate NASM binaries, listings and per-instruction Unicorn RAM traces."""
import argparse
import hashlib
import subprocess
from pathlib import Path
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, __version__
from unicorn.x86_const import (
    UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
    UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI,
    UC_X86_REG_EIP, UC_X86_REG_EFLAGS,
)

ROOT = Path(__file__).resolve().parents[1]
DIR = ROOT / "tests/fixtures/x86"
REGS = (UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
        UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI)
ALL = 0x003F7FD7


def flag_mask(code, previous):
    i = 0
    while code[i] in (0x66, 0x67):
        i += 1
    op = code[i]
    if op in (0x8D, 0x88, 0x89, 0x8A, 0x8B, 0xC6, 0xC7) or 0xB0 <= op <= 0xBF:
        return previous
    if op in (0x84, 0x85, 0xA8, 0xA9) or any(start <= op <= start + 5 for start in (8, 32, 48)):
        return ALL & ~0x10
    if op in (0x80, 0x81, 0x83):
        return ALL & ~0x10 if (code[i + 1] >> 3) & 7 in (1, 4, 6) else ALL
    if op in (0xF6, 0xF7):
        ext = (code[i + 1] >> 3) & 7
        return ALL & ~0x10 if ext == 0 else previous if ext == 2 else ALL
    if op in (0xFE, 0xFF) or 0x40 <= op <= 0x4F or op < 0x40:
        return ALL
    raise ValueError(f"unclassified opcode {op:02x}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", type=Path, default=DIR)
    parser.add_argument("--verify", action="store_true", help="verify the recorded SHA-256 manifest")
    args = parser.parse_args()
    if args.verify:
        manifest = args.directory / "x86_phase3_SHA256SUMS"
        count = 0
        for line in manifest.read_text(encoding="ascii").splitlines():
            digest, name = line.split("  ", 1)
            path = (DIR if name == "x86_phase3.asm" else args.directory) / name
            if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                raise ValueError(f"hash mismatch: {path}")
            count += 1
        print(f"Verified {count} SHA-256 entries")
        return
    args.directory.mkdir(parents=True, exist_ok=True)
    files = [DIR / "x86_phase3.asm"]
    for case in range(1, 11):
        stem = args.directory / f"x86_phase3_{case}"
        binary = stem.with_suffix(".bin")
        subprocess.run(["nasm", "-f", "bin", f"-DCASE={case}", str(files[0]), "-o", str(binary)], check=True)
        listing = stem.with_suffix(".ndisasm")
        listing.write_text(subprocess.check_output(["ndisasm", "-b", "32", "-o", "0x1000", str(binary)], text=True),
                           encoding="ascii", newline="\n")
        code = binary.read_bytes()
        emu = Uc(UC_ARCH_X86, UC_MODE_32)
        emu.mem_map(0, 0x5000)
        emu.mem_write(0x1000, code)
        pattern = bytes((i * 37 + 11) & 255 for i in range(256))
        for addr in (0x2000, 0x3000):
            emu.mem_write(addr, pattern)
        emu.reg_write(UC_X86_REG_ESP, 0x3040)
        emu.reg_write(UC_X86_REG_EFLAGS, 0x202)
        emu.reg_write(UC_X86_REG_EIP, 0x1000)
        rows = ["step ip next_ip eflags mask eax ecx edx ebx esp ebp esi edi data_and_stack"]
        mask = ALL
        while (ip := emu.reg_read(UC_X86_REG_EIP)) < 0x1000 + len(code):
            mask = flag_mask(code[ip - 0x1000:], mask)
            emu.emu_start(ip, 0x1000 + len(code), count=1)
            nxt = emu.reg_read(UC_X86_REG_EIP)
            if not ip < nxt <= 0x1000 + len(code):
                raise ValueError("unexpected control flow")
            values = [ip, nxt, emu.reg_read(UC_X86_REG_EFLAGS), mask] + [emu.reg_read(r) for r in REGS]
            ram = bytes(emu.mem_read(0x2000, 256)) + bytes(emu.mem_read(0x3000, 256))
            rows.append(f"{len(rows)-1} " + " ".join(f"0x{x & 0xffffffff:08x}" for x in values) + " " + ram.hex())
        trace = stem.with_suffix(".tsv")
        trace.write_text("\n".join(rows) + "\n", encoding="ascii", newline="\n")
        files.extend((binary, listing, trace))
        print(f"case {case}: {len(rows)-1} steps, sha256={hashlib.sha256(code).hexdigest()}")
    (args.directory / "x86_phase3_SHA256SUMS").write_text(
        "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in files),
        encoding="ascii", newline="\n")
    for tool in ("nasm", "ndisasm"):
        print(subprocess.check_output([tool, "-v"], text=True).strip())
    print(f"Unicorn {__version__}")


if __name__ == "__main__":
    main()
