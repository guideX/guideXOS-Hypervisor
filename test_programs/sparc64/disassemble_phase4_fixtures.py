"""Print independent SPARC V9 disassembly with Capstone 5.0.9."""
from importlib.metadata import version
from pathlib import Path
from capstone import Cs, CS_ARCH_SPARC, CS_MODE_BIG_ENDIAN, CS_MODE_V9

root = Path(__file__).resolve().parent
decoder = Cs(CS_ARCH_SPARC, CS_MODE_BIG_ENDIAN | CS_MODE_V9)
print("Capstone", version("capstone"), "SPARC V9 big endian")
for name in ("phase4_loop", "phase4_call", "phase4_call_negative"):
    print(f"\n[{name}.bin]")
    data = (root / (name + ".bin")).read_bytes()
    instructions = list(decoder.disasm(data, 0))
    if len(instructions) * 4 != len(data):
        raise ValueError(f"Incomplete disassembly of {name}")
    for insn in instructions:
        print(f"{insn.address:08x}: {insn.bytes.hex()}  {insn.mnemonic} {insn.op_str}".rstrip())

print("\n[representative instruction encodings]")
for word in (0x86804002, 0x86884002, 0x86904002, 0x86984002, 0x86a04002,
             0x02680004, 0x02400004):
    data = word.to_bytes(4, "big")
    insn = next(decoder.disasm(data, 0), None)
    if insn is None:
        raise ValueError(f"Capstone did not decode {word:08x}")
    print(f"{word:08x}  {insn.mnemonic} {insn.op_str}".rstrip())
