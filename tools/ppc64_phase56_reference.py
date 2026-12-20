"""Verify canonical MFOCRF/MFCR encodings with Keystone and Capstone.

Requires keystone-engine 0.9.2 and capstone 5.0.9.
"""
import argparse
import csv
import io
from pathlib import Path

import capstone
import keystone


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    assembler = keystone.Ks(keystone.KS_ARCH_PPC,
                           keystone.KS_MODE_PPC64 | keystone.KS_MODE_BIG_ENDIAN)
    disassembler = capstone.Cs(capstone.CS_ARCH_PPC,
                               capstone.CS_MODE_64 | capstone.CS_MODE_BIG_ENDIAN)
    out = io.StringIO(newline="")
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(("assembly", "word", "disassembly"))
    count = 0
    for rt in range(32):
        for field in range(8):
            fxm = 0x80 >> field
            asm = f"mfocrf {rt}, {fxm}"
            encoded, _ = assembler.asm(asm)
            raw = bytes(encoded)
            expected = (31 << 26) | (rt << 21) | (1 << 20) | (fxm << 12) | (19 << 1)
            assert int.from_bytes(raw, "big") == expected, asm
            decoded = list(disassembler.disasm(raw, 0))
            assert len(decoded) == 1 and decoded[0].mnemonic == "mfocrf", asm
            reg, mask = decoded[0].op_str.split(", ")
            assert reg == f"r{rt}" and int(mask, 0) == fxm, asm
            writer.writerow((asm, raw.hex(), f"{decoded[0].mnemonic} {decoded[0].op_str}"))
            count += 1
        asm = f"mfcr {rt}"
        encoded, _ = assembler.asm(asm)
        raw = bytes(encoded)
        assert int.from_bytes(raw, "big") == ((31 << 26) | (rt << 21) | (19 << 1)), asm
        decoded = list(disassembler.disasm(raw, 0))
        assert len(decoded) == 1 and decoded[0].mnemonic == "mfcr"
        assert decoded[0].op_str == f"r{rt}"
        writer.writerow((asm, raw.hex(), f"{decoded[0].mnemonic} {decoded[0].op_str}"))
        count += 1
    # The adjacent authentic frontier remains outside Phase 56.
    next_word = bytes.fromhex("7f3929d2")
    encoded, _ = assembler.asm("mulld 25,25,5")
    assert bytes(encoded) == next_word
    decoded = list(disassembler.disasm(next_word, 0))
    assert len(decoded) == 1 and decoded[0].mnemonic == "mulld"
    assert decoded[0].op_str == "r25, r25, r5"
    writer.writerow(("mulld 25,25,5", next_word.hex(), "mulld r25, r25, r5"))
    args.output.write_bytes(out.getvalue().encode("ascii"))
    print(f"Keystone {keystone.__version__}; Capstone {capstone.__version__}; verified {count} encodings")


if __name__ == "__main__":
    main()
