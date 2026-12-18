"""Authenticate the AMD64-3 decode-only fixture using NASM and GNU objdump."""
import argparse
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIX = ROOT / "tests/fixtures"
DOC = ROOT / "docs/amd64"
CC = {"jo", "jno", "jb", "jae", "je", "jne", "jbe", "ja",
      "js", "jns", "jp", "jnp", "jl", "jge", "jle", "jg"}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        binary = Path(temp) / "encoding.bin"
        subprocess.run(["nasm", "-f", "bin", "-o", str(binary),
                        str(FIX / "amd64_phase3_encodings.asm")], check=True)
        data = binary.read_bytes()
        checked = FIX / "amd64_phase3_encodings.bin"
        if args.write:
            checked.write_bytes(data)
        elif data != checked.read_bytes():
            raise ValueError("NASM output differs from checked fixture")
        listing = subprocess.check_output(
            ["objdump", "-D", "-b", "binary", "-m", "i386:x86-64", "-M", "intel",
             "--insn-width=16", str(binary)], text=True)
    records = []
    for line in listing.splitlines():
        match = re.match(r"^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2}\s+)+)\s*([a-z][a-z0-9]*)\b(.*)", line)
        if match:
            offset = int(match[1], 16)
            raw = bytes.fromhex(match[2])
            records.append((offset, raw, match[3], match[4].strip()))
    cursor = 0
    for offset, raw, mnemonic, _ in records:
        if offset != cursor or data[offset:offset+len(raw)] != raw:
            raise ValueError("disassembly boundary mismatch")
        if mnemonic not in CC | {"push", "pop", "jmp", "call", "ret"}:
            raise ValueError("unexpected mnemonic " + mnemonic)
        cursor += len(raw)
    if cursor != len(data) or not CC.issubset({r[2] for r in records}):
        raise ValueError("incomplete disassembly")
    for cc in CC:
        sizes = {len(raw) for _, raw, mnemonic, _ in records if mnemonic == cc}
        if sizes != {2, 6}:
            raise ValueError("missing Jcc encoding " + cc)
    manifest = "".join(f"{offset}\t{len(raw)}\t{mnemonic}\n" for offset, raw, mnemonic, _ in records)
    dest = FIX / "amd64_phase3_encodings.tsv"
    if args.write:
        dest.write_text(manifest, encoding="ascii")
        (DOC / "AMD64_PHASE3_ENCODING_DISASSEMBLY.txt").write_text(
            "".join(f"{offset:04x}  {raw.hex(' '):<47} {mnemonic} {operands}".rstrip() + "\n"
                    for offset, raw, mnemonic, operands in records), encoding="ascii")
    elif dest.read_text(encoding="ascii") != manifest:
        raise ValueError("disassembly differs from checked manifest")
    print(f"Verified {len(records)} instructions, {len(data)} bytes")


if __name__ == "__main__":
    main()
