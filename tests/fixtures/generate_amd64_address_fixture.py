"""Generate NASM address cases and independent semantic expectations."""
import itertools
import random
import sys
from pathlib import Path

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
regs = "rax rcx rdx rbx rsp rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15".split()
cases = []


def add(expression, base, index, scale, displacement, rip=False, raw=None):
    cases.append((expression, base, index, scale, displacement, rip, raw))


def term(value):
    return (" + " if value >= 0 else " - ") + str(abs(value))


disps = [0, 127, -128, 128, -129, -(1 << 31), (1 << 31) - 1]
for base in range(16):
    add(regs[base], base, -1, 1, 0)
    for disp in disps:
        for force in ("byte", "dword"):
            if force == "byte" and not -128 <= disp <= 127:
                continue
            add(force + " " + regs[base] + term(disp), base, -1, 1, disp)
        for index, scale in itertools.product((i for i in range(16) if i != 4), (1, 2, 4, 8)):
            force = "byte " if -128 <= disp <= 127 else "dword "
            add(force + regs[base] + " + " + regs[index] + "*" + str(scale) + term(disp),
                base, index, scale, disp)
for index, scale, disp in itertools.product((i for i in range(16) if i != 4), (1, 2, 4, 8), disps):
    add("nosplit " + regs[index] + "*" + str(scale) + term(disp), -1, index, scale, disp)
for disp in disps:
    add("abs " + str(disp), -1, -1, 1, disp)
    # LEA RAX,[RIP+disp32] is seven bytes.
    add("rel $ + " + str(7 + disp) if 7 + disp >= 0 else "rel $ - " + str(-7 - disp),
        -1, -1, 1, disp, True)

rng = random.Random(0xA64_0002)
for _ in range(500):
    base, index, scale = rng.randrange(16), rng.choice([i for i in range(16) if i != 4]), rng.choice([1, 2, 4, 8])
    disp = rng.randint(-(1 << 31), (1 << 31) - 1)
    add("dword " + regs[base] + " + " + regs[index] + "*" + str(scale) + term(disp),
        base, index, scale, disp)

# Explicit special encodings verify that REX.B does not turn mod=00
# r/m=5 into R13 or SIB base=5 into R13, and REX.X makes index=4 R12.
add("", -1, -1, 1, 0, True, "49 8d 05 00 00 00 00")
add("", -1, -1, 1, 0, False, "49 8d 04 25 00 00 00 00")
add("", 0, 12, 2, 0, False, "4a 8d 04 60")
add("", 13, -1, 1, 0, False, "49 8d 45 00")

with (out / "address.asm").open("w", newline="\n") as asm, (out / "address.tsv").open("w", newline="\n") as manifest:
    asm.write("bits 64\ndefault rel\n")
    for n, (expr, base, index, scale, disp, rip, raw) in enumerate(cases):
        asm.write(f"case_{n}:\n")
        asm.write("db " + ",".join("0x" + b for b in raw.split()) + "\n" if raw
                  else f"lea rax, [{expr}]\n")
        asm.write(f"end_{n}:\ntimes 15-($-case_{n}) db 0x90\ndb end_{n}-case_{n}\n")
        manifest.write(f"{base} {index} {scale} {disp} {int(rip)}\n")
