"""Assemble and independently disassemble the AMD64-4 immediate encoding fixture."""
import argparse
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIX = ROOT / "tests/fixtures"
DOC = ROOT / "docs/amd64"
OPS = ("add", "or", "adc", "sbb", "and", "sub", "xor", "cmp")


def cases():
    for group, op in enumerate(OPS):
        for width, acc, reg, size in ((8, "al", "r9b", "byte"),
                                      (16, "ax", "r9w", "word"),
                                      (32, "eax", "r9d", "dword"),
                                      (64, "rax", "r9", "qword")):
            value = 0x81 if width == 8 else 0x1234 if width == 16 else 0x12345678
            yield f"{op} {acc}, {value}", group, width, "acc", value
            for dest in (reg, f"{size} [r12+r9*4+16]", f"{size} [rel $+64]"):
                strict = "byte" if width == 8 else "word" if width == 16 else "dword"
                suffix = str(value) if width == 64 else f"strict {strict} {value}"
                yield f"{op} {dest}, {suffix}", group, width, "full", value
                if width != 8:
                    yield f"{op} {dest}, strict byte -128", group, width, "short", 128
        for dest in ("ah", "ch", "dh", "bh", "spl", "bpl", "sil", "dil"):
            yield f"{op} {dest}, strict byte 1", group, 8, "full", 1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    entries = list(cases())
    source = "bits 64\n" + "".join(line + "\n" for line, *_ in entries)
    asm = FIX / "amd64_phase4_encodings.asm"
    binary = FIX / "amd64_phase4_encodings.bin"
    manifest = FIX / "amd64_phase4_encodings.tsv"
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / "fixture.asm"
        out = Path(temp) / "fixture.bin"
        path.write_text(source, encoding="ascii")
        subprocess.run(["nasm", "-f", "bin", "-o", str(out), str(path)], check=True)
        data = out.read_bytes()
        listing = subprocess.check_output(
            ["objdump", "-D", "-b", "binary", "-m", "i386:x86-64", "-M", "intel",
             "--insn-width=16", str(out)], text=True)
    records = []
    for line in listing.splitlines():
        m = re.match(r"^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2}\s+)+)\s*([a-z][a-z0-9]*)\b(.*)", line)
        if m:
            records.append((int(m[1], 16), bytes.fromhex(m[2]), m[3], m[4].strip()))
    assert len(records) == len(entries), (len(records), len(entries))
    cursor = 0
    rows, pretty = [], []
    for (offset, raw, mnemonic, operands), (_, group, width, form, value) in zip(records, entries):
        assert offset == cursor and data[offset:offset+len(raw)] == raw and mnemonic == OPS[group]
        i = 0
        while raw[i] == 0x66 or 0x40 <= raw[i] <= 0x4f:
            i += 1
        opcode = raw[i]
        expected = group*8 + (4 if width == 8 else 5) if form == "acc" else (
            0x80 if width == 8 else 0x83 if form == "short" else 0x81)
        assert opcode == expected, (offset, raw.hex(), hex(expected))
        if form != "acc":
            assert (raw[i+1] >> 3) & 7 == group
        n = 1 if width == 8 or form == "short" else 2 if width == 16 else 4
        assert int.from_bytes(raw[-n:], "little") == value, (offset, raw.hex(), value)
        immediate = value if form != "short" else (value | (((1 << 64) - 1) ^ 255))
        rows.append(f"{offset}\t{len(raw)}\t{mnemonic}\t{width}\t{immediate}\n")
        pretty.append(f"{offset:04x}  {raw.hex(' '):<47} {mnemonic} {operands}\n")
        cursor += len(raw)
    assert cursor == len(data)
    manifest_text = "".join(rows)
    if args.write:
        asm.write_text(source, encoding="ascii")
        binary.write_bytes(data)
        manifest.write_text(manifest_text, encoding="ascii")
        (DOC / "AMD64_PHASE4_ENCODING_DISASSEMBLY.txt").write_text("".join(pretty), encoding="ascii")
    else:
        assert asm.read_text(encoding="ascii") == source
        assert binary.read_bytes() == data
        assert manifest.read_text(encoding="ascii") == manifest_text
    print(f"Verified {len(records)} instructions, {len(data)} bytes")


if __name__ == "__main__":
    main()
