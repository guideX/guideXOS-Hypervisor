# IA-32 execution coverage

| Area | Implemented forms | Scope |
| --- | --- | --- |
| X86-1 NOP | `90` | Flat 32-bit fixture |
| X86-1 MOV | `B0–BF`, `88–8B` | Immediate and register-direct, 8/16/32 bits |
| X86-2 ADD, OR, ADC, SBB, AND, SUB, XOR, CMP | `00–05`, `08–0D`, `10–15`, `18–1D`, `20–25`, `28–2D`, `30–35`, `38–3D` | Register-direct and accumulator-immediate |
| X86-2 Group 1 | `80 /0–7`, `81 /0–7`, `83 /0–7` | Register-direct, with sign-extended imm8 for `83` |
| X86-2 TEST | `84–85`, `A8–A9`, `F6 /0`, `F7 /0` | Register-direct and immediate |
| X86-2 INC, DEC | `40–4F`, `FE /0–1`, `FF /0–1` | Legacy register opcodes and register-direct groups |
| X86-2 NOT, NEG | `F6 /2–3`, `F7 /2–3` | Register-direct |
| State | Eight GPRs, byte and word aliases, EIP, EFLAGS, flat segment caches | Version 1 `GX32` serialization |

Applicable wide forms default to 32 bits and accept `66` for 16 bits. Byte forms remain 8 bits. Memory forms are decoded for rejection and never executed. Other group members, prefixes, system instructions, interrupts, paging and long mode remain outside the execution profile. See the [X86-2 qualification](X86_PHASE2_ARITHMETIC_AND_EFLAGS_QUALIFICATION.md) for evidence and limits.
