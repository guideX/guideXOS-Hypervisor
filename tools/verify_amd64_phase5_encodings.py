"""Assemble and independently disassemble the AMD64-5 encoding matrix."""
import pathlib
import re
import subprocess
import sys

out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
regs = {
    8: ["al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil"],
    16: ["ax", "cx", "dx", "bx", "sp", "bp", "si", "di"],
    32: ["eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"],
    64: ["rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi"],
}
for width, suffix in [(8, "b"), (16, "w"), (32, "d"), (64, "")]:
    regs[width] += [f"r{i}{suffix}" for i in range(8, 16)]
sizes = {8: "byte", 16: "word", 32: "dword", 64: "qword"}
cases = []


def add(mnemonic, width, dst, src, opcode, group=-1):
    def name(reg):
        if reg == -1:
            return f"{sizes[width]} [rbx+rcx*2+0x1234]"
        if reg >= 16:
            return ["ah", "ch", "dh", "bh"][reg-16]
        return regs[width][reg]
    line = f"{mnemonic} {name(dst)}"
    if src != -2:
        line += f", {name(src)}"
    cases.append((line, mnemonic, width, dst, src, opcode, group))


for index, mnemonic in enumerate(["add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"]):
    for width in [8, 16, 32, 64]:
        base = index * 8
        add(mnemonic, width, 0, 2, base + (width != 8))
        add(mnemonic, width, -1, 2, base + (width != 8))
        add(mnemonic, width, 0, -1, base + 2 + (width != 8))
        add(mnemonic, width, 8, 15, base + (width != 8))
    add(mnemonic, 8, 16, 17, base)
    add(mnemonic, 8, 0, 16, base)
for width in [8, 16, 32, 64]:
    for mnemonic, opcode, group in [("inc", 0xfe, 0), ("dec", 0xfe, 1),
                                     ("not", 0xf6, 2), ("neg", 0xf6, 3)]:
        opcode += width != 8
        for dst in [0, -1, 15]:
            add(mnemonic, width, dst, -2, opcode, group)
    for dst, src in [(0, 2), (-1, 2), (8, 15)]:
        add("test", width, dst, src, 0x84 + (width != 8))
add("inc", 8, 16, -2, 0xfe, 0)
add("neg", 8, 19, -2, 0xf6, 3)

source = out / "encodings.asm"
binary = out / "encodings.bin"
source.write_text("bits 64\n" + "\n".join(c[0] for c in cases) + "\n")
subprocess.run(["nasm", "-f", "bin", "-o", str(binary), str(source)], check=True)
listing = subprocess.check_output(
    ["objdump", "-D", "-b", "binary", "-m", "i386:x86-64", "-M", "intel",
     "--insn-width=16", str(binary)], text=True)
(out / "encodings.txt").write_text(listing)
rows = []
for line in listing.splitlines():
    match = re.match(r"^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2}\s+)+)\s*([a-z]+)\s*(.*)$", line)
    if match:
        rows.append((int(match[1], 16), bytes.fromhex(match[2]), match[3], match[4]))
assert len(rows) == len(cases), (len(rows), len(cases))
manifest = []
for case, (offset, data, mnemonic, operands) in zip(cases, rows):
    source_line, expected, width, dst, src, opcode, group = case
    assert mnemonic == expected, (source_line, mnemonic, operands)
    pos = 0
    while data[pos] == 0x66 or 0x40 <= data[pos] <= 0x4f:
        pos += 1
    assert data[pos] == opcode, (source_line, data.hex(), hex(opcode))
    if group >= 0:
        assert (data[pos+1] >> 3) & 7 == group, source_line
    manifest.append(f"{offset} {len(data)} {expected} {width} {dst} {src}")
(out / "encodings.tsv").write_text("\n".join(manifest) + "\n")
print(f"Verified {len(rows)} instructions, {binary.stat().st_size} bytes")
