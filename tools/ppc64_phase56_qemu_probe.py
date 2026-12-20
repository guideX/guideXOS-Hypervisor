"""Generate an ELFv2 PowerPC64 Linux MFOCRF probe for QEMU user mode.

Requires keystone-engine. Run the generated ELF under qemu-ppc64 -cpu power9,
redirect stdout to a file, then use --actual to compare the captured bytes.
"""
import argparse
import csv
import functools
import random
import struct
from pathlib import Path

from keystone import Ks, KS_ARCH_PPC, KS_MODE_PPC64, KS_MODE_BIG_ENDIAN


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", required=True, type=Path)
    parser.add_argument("--actual", type=Path)
    parser.add_argument("--fixture", type=Path)
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    asm = Ks(KS_ARCH_PPC, KS_MODE_PPC64 | KS_MODE_BIG_ENDIAN)

    @functools.lru_cache(None)
    def word(s):
        encoded, _ = asm.asm(s)
        assert len(encoded) == 4, s
        return bytes(encoded)

    rng = random.Random(0xC001D00D)
    vectors = []
    for rt in range(32):
        for field in range(8):
            cr = rng.getrandbits(32)
            old = rng.getrandbits(64)
            xer = (rng.getrandbits(3) << 29) | (rng.getrandbits(2) << 18) | 0x25
            vectors.append((rt, field, cr, old, xer))
    inputs = bytearray()
    expected = bytearray()
    code = bytearray()
    count = len(vectors)
    for i, (rt, field, cr, old, xer) in enumerate(vectors):
        base = 29 if rt == 30 else 30
        tmp = 1 if rt == 0 else 0
        offset = i * 24
        out = count * 24 + offset
        inputs.extend(struct.pack(">QQQ", cr, old, xer))
        selected = cr & (0xF0000000 >> (4 * field))
        expected.extend(struct.pack(">QQQ", selected, cr, xer))
        for instruction in [
            f"lis {base}, 0x20",
            f"ld {tmp}, {offset + 16}({base})",
            f"mtspr 1, {tmp}",
            f"ld {tmp}, {offset}({base})",
            f"mtcrf 255, {tmp}",
            f"ld {rt}, {offset + 8}({base})",
            f"mfocrf {rt}, {0x80 >> field}",
            f"std {rt}, {out}({base})",
            f"mfcr {tmp}",
            f"std {tmp}, {out + 8}({base})",
            f"mfspr {tmp}, 1",
            f"std {tmp}, {out + 16}({base})",
        ]:
            code.extend(word(instruction))
    for instruction in ["lis 4, 0x20", f"addi 4, 4, {count * 24}",
                        f"li 5, {count * 24}", "li 3, 1", "li 0, 4", "sc",
                        "li 3, 0", "li 0, 1", "sc"]:
        code.extend(word(instruction))
    data = inputs + bytes(len(expected))
    code_off = 0x1000
    data_off = (code_off + len(code) + 0xFFF) & ~0xFFF
    ident = b"\x7fELF" + bytes([2, 2, 1, 0]) + bytes(8)
    header = struct.pack(">16sHHIQQQIHHHHHH", ident, 2, 21, 1, 0x100000,
                         64, 0, 2, 64, 56, 2, 0, 0, 0)
    def ph(flags, off, addr, size):
        return struct.pack(">IIQQQQQQ", 1, flags, off, addr, addr, size, size, 0x1000)
    image = bytearray(data_off + len(data))
    headers = header + ph(5, code_off, 0x100000, len(code)) + ph(6, data_off, 0x200000, len(data))
    image[:len(headers)] = headers
    image[code_off:code_off + len(code)] = code
    image[data_off:] = data
    (args.directory / "probe.elf").write_bytes(image)
    (args.directory / "expected.bin").write_bytes(expected)
    if args.actual:
        actual = args.actual.read_bytes()
        if actual != expected:
            raise SystemExit(f"QEMU mismatch: expected {len(expected)} bytes, got {len(actual)}")
        if args.fixture:
            args.fixture.parent.mkdir(parents=True, exist_ok=True)
            with args.fixture.open("w", newline="", encoding="ascii") as f:
                writer = csv.writer(f, lineterminator="\n")
                writer.writerow(("rt", "fxm", "cr", "old_rt", "xer", "result", "cr_after", "xer_after"))
                for vector, observed in zip(vectors, struct.iter_unpack(">QQQ", actual)):
                    rt, field, cr, old, xer = vector
                    writer.writerow((rt, 0x80 >> field, cr, old, xer, *observed))
        print(f"QEMU verified {count} MFOCRF cases, including CR and XER")
    else:
        print(f"Generated {count} MFOCRF cases")


if __name__ == "__main__":
    main()
