#!/usr/bin/env python3
"""Generate an instruction-by-instruction IA-32 reference trace with Unicorn."""

from __future__ import annotations

import argparse
from pathlib import Path
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, __version__ as UNICORN_VERSION
from unicorn.x86_const import (
    UC_X86_REG_EAX,
    UC_X86_REG_EBP,
    UC_X86_REG_EBX,
    UC_X86_REG_ECX,
    UC_X86_REG_EDI,
    UC_X86_REG_EDX,
    UC_X86_REG_EFLAGS,
    UC_X86_REG_EIP,
    UC_X86_REG_ESI,
    UC_X86_REG_ESP,
)


BASE = 0x1000
STACK_POINTER = 0x90000
REGISTERS = (
    ("EAX", UC_X86_REG_EAX),
    ("ECX", UC_X86_REG_ECX),
    ("EDX", UC_X86_REG_EDX),
    ("EBX", UC_X86_REG_EBX),
    ("ESP", UC_X86_REG_ESP),
    ("EBP", UC_X86_REG_EBP),
    ("ESI", UC_X86_REG_ESI),
    ("EDI", UC_X86_REG_EDI),
)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()

    code = args.binary.read_bytes()
    if not code:
        raise SystemExit("fixture binary is empty")

    emulator = Uc(UC_ARCH_X86, UC_MODE_32)
    emulator.mem_map(BASE, 0x1000)
    emulator.mem_write(BASE, code)
    emulator.reg_write(UC_X86_REG_EIP, BASE)
    emulator.reg_write(UC_X86_REG_EFLAGS, 0x202)
    emulator.reg_write(UC_X86_REG_ESP, STACK_POINTER)

    trace = ["step\tip\tnext_ip\teflags\t" + "\t".join(name for name, _ in REGISTERS)]
    end = BASE + len(code)
    step = 0
    while emulator.reg_read(UC_X86_REG_EIP) < end:
        ip = emulator.reg_read(UC_X86_REG_EIP)
        emulator.emu_start(ip, end, count=1)
        next_ip = emulator.reg_read(UC_X86_REG_EIP)
        if next_ip <= ip or next_ip > end:
            raise SystemExit(f"unexpected control flow at {ip:#x} -> {next_ip:#x}")
        values = [emulator.reg_read(reg) & 0xFFFFFFFF for _, reg in REGISTERS]
        flags = emulator.reg_read(UC_X86_REG_EFLAGS) & 0xFFFFFFFF
        fields = [str(step), f"0x{ip:08x}", f"0x{next_ip:08x}", f"0x{flags:08x}"]
        fields.extend(f"0x{value:08x}" for value in values)
        trace.append("\t".join(fields))
        step += 1

    args.trace.write_text("\n".join(trace) + "\n", encoding="ascii", newline="\n")
    print(f"Unicorn {UNICORN_VERSION}: {step} IA-32 instructions, end EIP=0x{end:08x}")
    print(f"trace={args.trace} steps={step}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
