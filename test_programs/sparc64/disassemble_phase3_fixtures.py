#!/usr/bin/env python3
"""Disassemble Phase 3 guest words with Capstone's SPARC V9 mode."""

from importlib.metadata import PackageNotFoundError, version
import struct
import sys

from capstone import CS_ARCH_SPARC, CS_MODE_BIG_ENDIAN, CS_MODE_V9, Cs

sys.dont_write_bytecode = True
from generate_phase3_fixtures import IMAGES


REGISTERS = [f"%g{i}" for i in range(8)] + [f"%o{i}" for i in range(8)] + \
            [f"%l{i}" for i in range(8)] + [f"%i{i}" for i in range(8)]
PRIVILEGED_REGISTERS = {
    0: "%tpc", 1: "%tnpc", 2: "%tstate", 3: "%tt", 4: "%tick",
    5: "%tba", 6: "%pstate", 7: "%tl", 8: "%pil", 9: "%cwp",
    10: "%cansave", 11: "%canrestore", 12: "%cleanwin",
    13: "%otherwin", 14: "%wstate", 15: "%fq", 31: "%ver",
}


def manual_privileged_decode(word: int) -> str | None:
    op = (word >> 30) & 3
    op3 = (word >> 19) & 0x3F
    rd = (word >> 25) & 31
    rs1 = (word >> 14) & 31
    immediate = (word >> 13) & 1
    rs2 = word & 31

    if op != 2:
        return None
    if op3 == 0x2A:
        selector = PRIVILEGED_REGISTERS.get(rs1, f"%reserved{rs1}")
        return f"rdpr {selector}, {REGISTERS[rd]}"
    if op3 == 0x32:
        selector = PRIVILEGED_REGISTERS.get(rd, f"%reserved{rd}")
        if immediate:
            operand = word & 0x1FFF
            if operand & 0x1000:
                operand -= 0x2000
            source = str(operand)
        else:
            source = REGISTERS[rs2]
        return f"wrpr {REGISTERS[rs1]}, {source}, {selector}"
    if op3 == 0x3E:
        if rd == 0:
            return "done"
        if rd == 1:
            return "retry"
        return f"reserved done/retry function {rd}"
    return None


def main() -> None:
    try:
        package_version = version("capstone")
    except PackageNotFoundError:
        package_version = "unknown"
    disassembler = Cs(CS_ARCH_SPARC, CS_MODE_V9 | CS_MODE_BIG_ENDIAN)
    print(f"Capstone Python package metadata: {package_version}")
    print("SPARC V9 big-endian mode; words from generate_phase3_fixtures.py.")
    print("Privileged instructions missing from Capstone output are field-decoded")
    print("from SPARC V9 sections A.11, A.43, A.62 and the source fixture encoders.\n")

    for image_index, (name, instructions) in enumerate(IMAGES.items()):
        print(f"[{name}.bin]")
        for address, word in sorted(instructions.items()):
            encoded = struct.pack(">I", word)
            decoded = next(disassembler.disasm(encoded, address), None)
            text = None if decoded is None else f"{decoded.mnemonic} {decoded.op_str}".rstrip()
            if text is None:
                text = manual_privileged_decode(word) or "<Capstone did not decode word>"
            print(f"{address:08x}: {word:08x}  {text}")
        if image_index + 1 < len(IMAGES):
            print()


if __name__ == "__main__":
    main()
