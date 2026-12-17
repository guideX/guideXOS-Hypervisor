"""Cross-check generated address records with GNU objdump's independent decoder."""
import re
import subprocess
import sys
from pathlib import Path

directory = Path(sys.argv[1])
objdump = sys.argv[2] if len(sys.argv) > 2 else "objdump"
records = (directory / "address.bin").read_bytes()
cases = [tuple(map(int, line.split())) for line in (directory / "address.tsv").read_text().splitlines()]
assert len(records) == len(cases) * 16
lengths = [records[i + 15] for i in range(0, len(records), 16)]
packed = b"".join(records[i * 16:i * 16 + length] for i, length in enumerate(lengths))
(directory / "packed.bin").write_bytes(packed)
output = subprocess.check_output([objdump, "-D", "-b", "binary", "-m", "i386:x86-64",
                                  "-M", "intel", "--insn-width=15", str(directory / "packed.bin")], text=True)
(directory / "disassembly.txt").write_text(output)
lines = {}
for line in output.splitlines():
    match = re.match(r"\s*([0-9a-f]+):\s*([0-9a-f ]+)\s*\t(.*)", line)
    if match:
        lines[int(match[1], 16)] = (len(match[2].split()), match[3])

registers = "rax rcx rdx rbx rsp rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15".split()
offset = 0
for n, ((base, index, scale, displacement, rip), length) in enumerate(zip(cases, lengths)):
    actual_length, text = lines[offset]
    assert actual_length == length and text.startswith("lea    rax,"), (n, text)
    expression = text.split(",", 1)[1].split("#")[0].strip()
    expression = expression.removeprefix("ds:").strip("[]")
    coefficients = {}
    constant = 0
    for sign, term in re.findall(r"([+-]?)([^+-]+)", expression):
        multiplier = -1 if sign == "-" else 1
        if term.startswith("0x"):
            constant += multiplier * int(term, 16)
        else:
            parts = term.split("*")
            reg = parts[0]
            coefficients[reg] = coefficients.get(reg, 0) + multiplier * (int(parts[1]) if len(parts) == 2 else 1)
    expected = {}
    if base >= 0:
        expected[registers[base]] = 1
    if index >= 0:
        expected[registers[index]] = expected.get(registers[index], 0) + scale
    if rip:
        expected["rip"] = 1
    mask = (1 << 64) - 1
    assert coefficients == expected and (constant & mask) == (displacement & mask), (n, text, cases[n], coefficients)
    offset += length
assert offset == len(packed)
print(f"objdump verified {len(cases)} LEA encodings and operands")
