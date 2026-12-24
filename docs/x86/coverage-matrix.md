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
| X86-4 near JMP | `EB rel8`, `E9 rel16/rel32`, `FF /4` | Relative and register/memory indirect |
| X86-4 Jcc | `70–7F rel8`, `0F 80–8F rel16/rel32` | All 16 conditions; flags preserved |
| X86-4 near CALL | `E8 rel16/rel32`, `FF /2` | Relative and register/memory indirect; return address pushed |
| X86-4 near RET | `C3`, `C2 imm16` | Operand-width pop and optional unsigned stack cleanup |
| X86-4 PUSH | `50–57`, `68`, `6A`, `FF /6` | 16/32-bit register, immediate and memory forms |
| X86-4 POP | `58–5F`, `8F /0` | 16/32-bit register and memory forms, including ESP timing |

The flat32 fixture defaults operand size, address size and stack-address size to 32 bits. `66` selects a 16-bit wide operand and `67` independently selects 16-bit effective-address calculation for memory operands. The SS cache has its 32-bit stack-address attribute set; stack pointer arithmetic wraps at 32 bits even when the stack operand is 16 bits. Relative branches use the post-instruction EIP and signed displacement, then wrap to the selected near operand width. Data addresses default to DS or SS based on the decoded base register. Segment overrides and far control transfers are rejected as unsupported. Interrupts, privilege transitions, paging and long mode remain outside this execution profile. Ordinary-RAM stack and control-transfer operations validate the complete access before state commit. Device memory is rejected by the checked RAM interface. Logical operations retain the X86-2 deterministic clearing of undefined AF. See the [X86-3 qualification](X86_PHASE3_MEMORY_OPERANDS_QUALIFICATION.md) and [X86-4 qualification](X86_PHASE4_CONTROL_FLOW_AND_STACK_QUALIFICATION.md) for evidence and limits.
