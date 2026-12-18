"""Assemble the small, explicitly supported SPARC V9 fixture subset."""
from pathlib import Path
import hashlib
import re

ROOT = Path(__file__).resolve().parent
OPS = {"add": 0x00, "or": 0x02, "subcc": 0x14}
CONDS = {"bne": 9, "bl": 3}


def register(text):
    match = re.fullmatch(r"%([goli])([0-7])", text)
    if not match:
        raise ValueError(text)
    return "goli".index(match[1]) * 8 + int(match[2])


def assemble(path):
    instructions, labels = [], {}
    for line in path.read_text().splitlines():
        line = line.split("!", 1)[0].strip()
        if not line:
            continue
        if line.endswith(":"):
            labels[line[:-1]] = len(instructions) * 4
        else:
            instructions.append(line)
    words = []
    for index, line in enumerate(instructions):
        mnemonic, *rest = line.split(None, 1)
        args = [x.strip() for x in rest[0].split(",")] if rest else []
        if mnemonic in OPS:
            a, b, dst = args
            immediate = not b.startswith("%")
            operand = int(b, 0) if immediate else register(b)
            if immediate and not -4096 <= operand <= 4095:
                raise ValueError(b)
            word = (2 << 30) | (register(dst) << 25) | (OPS[mnemonic] << 19)
            word |= register(a) << 14
            word |= ((1 << 13) | (operand & 0x1fff)) if immediate else operand
        elif mnemonic in CONDS:
            delta = (labels[args[0]] - index * 4) // 4
            if not -(1 << 21) <= delta < (1 << 21):
                raise ValueError(delta)
            word = (CONDS[mnemonic] << 25) | (2 << 22) | (delta & 0x3fffff)
        elif mnemonic == "call":
            delta = (labels[args[0]] - index * 4) // 4
            word = (1 << 30) | (delta & 0x3fffffff)
        elif mnemonic == "retl":
            word = 0x81c3e008
        elif mnemonic == "nop":
            word = 0x01000000
        else:
            raise ValueError(line)
        words.append(word)
    return b"".join(word.to_bytes(4, "big") for word in words)


if __name__ == "__main__":
    hashes = []
    for name in ("phase4_loop", "phase4_call", "phase4_call_negative"):
        data = assemble(ROOT / (name + ".s"))
        (ROOT / (name + ".bin")).write_bytes(data)
        hashes.append(f"{hashlib.sha256(data).hexdigest()}  {name}.bin")
    (ROOT / "phase4.sha256.txt").write_text("\n".join(hashes) + "\n")
