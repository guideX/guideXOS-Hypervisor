# IA-32 execution coverage

| Area | Implemented forms | Scope |
| --- | --- | --- |
| X86-1 NOP | `90` | Flat 32-bit fixture |
| X86-1 MOV | `B0–BF`, `88–8B` | Immediate and register/memory, 8/16/32 bits |
| X86-3 MOV immediate | `C6 /0`, `C7 /0` | Register/memory, 8/16/32 bits |
| X86-3 LEA | `8D /r` | Memory encoding, 16/32-bit destination |
| X86-2/3 ADD, OR, ADC, SBB, AND, SUB, XOR, CMP | `00–05`, `08–0D`, `10–15`, `18–1D`, `20–25`, `28–2D`, `30–35`, `38–3D` | Register/memory and accumulator-immediate |
| Group 1 | `80 /0–7`, `81 /0–7`, `83 /0–7` | Register/memory, sign-extended imm8 for `83` |
| TEST | `84–85`, `A8–A9`, `F6 /0`, `F7 /0` | Register/memory and immediate |
| INC, DEC | `40–4F`, `FE /0–1`, `FF /0–1` | Legacy register and register/memory groups |
| NOT, NEG | `F6 /2–3`, `F7 /2–3` | Register/memory |
| Addressing | ModR/M, SIB, disp8/16/32, `67` | 32-bit default and 16-bit effective addresses |
| State | Eight GPRs, byte and word aliases, EIP, EFLAGS, flat segment caches | Version 1 `GX32` serialization |

Wide forms default to 32 bits and accept `66` for 16 bits. Byte forms remain 8 bits. Address size is independent of operand size. Default segment selection is DS or SS. Segment overrides, LOCK execution, other opcode extensions, paging, system instructions, interrupts and long mode remain outside the execution profile. Logical operations clear the undefined AF deterministically, following X86-2. See the [X86-3 qualification](X86_PHASE3_MEMORY_OPERANDS_QUALIFICATION.md) for evidence and limits.
