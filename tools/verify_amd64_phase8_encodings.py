"""Assemble, disassemble and inspect AMD64-8 BT-family encodings."""
import pathlib
import re
import subprocess
import sys


out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
registers = {
    16: ["ax", "cx", "dx", "bx", "sp", "bp", "si", "di"],
    32: ["eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"],
    64: ["rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi"],
}
for width, suffix in ((16, "w"), (32, "d"), (64, "")):
    registers[width] += [f"r{index}{suffix}" for index in range(8, 16)]
sizes = {16: "word", 32: "dword", 64: "qword"}
ops = (("bt", 0xA3, 4), ("bts", 0xAB, 5), ("btr", 0xB3, 6), ("btc", 0xBB, 7))
cases = []

for mnemonic, opcode, group in ops:
    for width in (16, 32, 64):
        for source in range(16):
            for destination in range(16):
                cases.append((f"{mnemonic} {registers[width][destination]}, {registers[width][source]}",
                              mnemonic, width, 0, destination, source, 0, 0))
            for address_id, address in enumerate(("rbx+rcx*2+0x1234", "r13+r12*4-128",
                                                   "rbp-8", "rel $+0x1234"), 1):
                cases.append((f"{mnemonic} {sizes[width]} [{address}], {registers[width][source]}",
                              mnemonic, width, address_id, -1, source, 0, 0))
        immediates = (0, 1, width - 1, width, width + 1, 127, 128, 255)
        for destination in range(16):
            for immediate in immediates:
                cases.append((f"{mnemonic} {registers[width][destination]}, {immediate}",
                              mnemonic, width, 0, destination, -1, 1, immediate))
        for address_id, address in enumerate(("rbx+rcx*2+0x1234", "r13+r12*4-128",
                                               "rbp-8", "rel $+0x1234"), 1):
            for immediate in immediates:
                cases.append((f"{mnemonic} {sizes[width]} [{address}], {immediate}",
                              mnemonic, width, address_id, -1, -1, 1, immediate))

source = out / "encodings.asm"
binary = out / "encodings.bin"
source.write_text("bits 64\n" + "\n".join(case[0] for case in cases) + "\n", encoding="ascii")
subprocess.run(["nasm", "-f", "bin", "-o", str(binary), str(source)], check=True)
listing = subprocess.check_output(
    ["objdump", "-D", "-b", "binary", "-m", "i386:x86-64", "-M", "intel",
     "--insn-width=16", str(binary)], text=True)
(out / "encodings.txt").write_text(listing, encoding="utf-8")
rows = []
for line in listing.splitlines():
    match = re.match(r"^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2}\s+)+)\s*([a-z]+)\s*(.*)$", line)
    if match:
        rows.append((int(match[1], 16), bytes.fromhex(match[2]), match[3], match[4]))
assert len(rows) == len(cases), (len(rows), len(cases))

manifest = []
cursor = 0
for case, row in zip(cases, rows):
    asm, mnemonic, width, address_id, destination, source_reg, immediate_form, immediate = case
    offset, encoded, disassembled, _ = row
    assert offset == cursor and disassembled == mnemonic, (asm, row)
    position = 0
    rex = 0
    while encoded[position] == 0x66 or 0x40 <= encoded[position] <= 0x4F:
        if encoded[position] != 0x66:
            rex = encoded[position]
        position += 1
    assert encoded[position] == 0x0F, (asm, encoded.hex())
    second = encoded[position + 1]
    assert second == (0xBA if immediate_form else dict((name, opcode) for name, opcode, _ in ops)[mnemonic]), (
        asm, encoded.hex())
    modrm = encoded[position + 2]
    if immediate_form:
        assert ((modrm >> 3) & 7) == dict((name, group) for name, _, group in ops)[mnemonic], (asm, encoded.hex())
        assert encoded[-1] == (immediate & 0xFF), (asm, encoded.hex())
    else:
        assert (((modrm >> 3) & 7) + (8 if rex & 4 else 0)) == source_reg, (asm, encoded.hex())
        if destination >= 0:
            assert modrm >> 6 == 3 and ((modrm & 7) + (8 if rex & 1 else 0)) == destination, (asm, encoded.hex())
    manifest.append("{} {} {} {} {} {} {} {} {} {}".format(
        offset, len(encoded), mnemonic, width, address_id, destination,
        source_reg, immediate_form, immediate, encoded.hex()))
    cursor += len(encoded)

(out / "encodings.tsv").write_text("\n".join(manifest) + "\n", encoding="ascii")
nasm_version = subprocess.check_output(["nasm", "-v"], text=True).strip()
objdump_version = subprocess.check_output(["objdump", "--version"], text=True).splitlines()[0]
(out / "tool_versions.txt").write_text(nasm_version + "\n" + objdump_version + "\n", encoding="ascii")
print(f"Verified {len(rows)} AMD64-8 encodings, {cursor} bytes; {nasm_version}; {objdump_version}")
