#!/usr/bin/env python3
"""Assemble seven IA-32 fixtures and record Unicorn state and flag masks."""
import argparse
import hashlib
import subprocess
from pathlib import Path

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, __version__
from x86_phase1_unicorn_reference import BASE, STACK_POINTER, REGISTERS, UC_X86_REG_EIP, UC_X86_REG_EFLAGS, UC_X86_REG_ESP

ROOT = Path(__file__).resolve().parents[1]
DIR = ROOT / "tests/fixtures/x86"
ALL = 0x003F7FD7
AF = 0x10


def defined_mask(code, previous):
    i = 0
    while code[i] == 0x66:
        i += 1
    op = code[i]
    if op in (0x84, 0x85, 0xA8, 0xA9) or op in (*range(0x08, 0x0E), *range(0x20, 0x26), *range(0x30, 0x36)):
        return ALL & ~AF
    if op in (0x80, 0x81, 0x83):
        return ALL & ~AF if ((code[i + 1] >> 3) & 7) in (1, 4, 6) else ALL
    if op in (0xF6, 0xF7):
        ext = (code[i + 1] >> 3) & 7
        return ALL & ~AF if ext == 0 else previous if ext == 2 else ALL
    if op in (0xFE, 0xFF) or 0x40 <= op <= 0x4F or (op < 0x40 and op & 7 <= 5):
        return ALL
    if 0xB0 <= op <= 0xBF:
        return previous
    raise ValueError(f"unclassified fixture opcode {op:02x}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", type=Path, default=DIR)
    args = parser.parse_args()
    for case in range(1, 8):
        stem = args.directory / f"x86_phase2_{case}"
        binary = stem.with_suffix(".bin")
        subprocess.run(["nasm", "-f", "bin", f"-DCASE={case}", str(DIR / "x86_phase2.asm"), "-o", str(binary)], check=True)
        disasm = subprocess.check_output(["ndisasm", "-b", "32", "-o", "0x1000", str(binary)], text=True)
        stem.with_suffix(".ndisasm").write_text(disasm, encoding="ascii", newline="\n")
        code = binary.read_bytes()
        emu = Uc(UC_ARCH_X86, UC_MODE_32)
        emu.mem_map(BASE, 0x1000)
        emu.mem_write(BASE, code)
        emu.reg_write(UC_X86_REG_EIP, BASE)
        emu.reg_write(UC_X86_REG_EFLAGS, 0x202)
        emu.reg_write(UC_X86_REG_ESP, STACK_POINTER)
        lines = ["step\tip\tnext_ip\teflags\tmask\t" + "\t".join(n for n, _ in REGISTERS)]
        mask = ALL
        while (ip := emu.reg_read(UC_X86_REG_EIP)) < BASE + len(code):
            mask = defined_mask(code[ip - BASE:], mask)
            emu.emu_start(ip, BASE + len(code), count=1)
            next_ip = emu.reg_read(UC_X86_REG_EIP)
            if not ip < next_ip <= BASE + len(code):
                raise ValueError("unexpected control flow")
            vals = [emu.reg_read(UC_X86_REG_EFLAGS), mask] + [emu.reg_read(r) for _, r in REGISTERS]
            lines.append("\t".join([str(len(lines) - 1), f"0x{ip:08x}", f"0x{next_ip:08x}"] +
                                   [f"0x{v & 0xffffffff:08x}" for v in vals]))
        stem.with_suffix(".tsv").write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
        print(f"case {case}: {len(lines)-1} steps, sha256={hashlib.sha256(code).hexdigest()}")
    files = [DIR / "x86_phase2.asm"] + [args.directory / f"x86_phase2_{n}.{ext}"
             for n in range(1, 8) for ext in ("bin", "ndisasm", "tsv")]
    (args.directory / "x86_phase2_SHA256SUMS").write_text(
        "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in files),
        encoding="ascii", newline="\n")
    for tool in ("nasm", "ndisasm"):
        print(subprocess.check_output([tool, "-v"], text=True).strip())
    print(f"Unicorn {__version__}")


if __name__ == "__main__":
    main()
