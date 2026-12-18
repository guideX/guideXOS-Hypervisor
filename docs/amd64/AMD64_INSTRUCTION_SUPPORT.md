# AMD64 instruction support inventory

| Family | Supported forms | Phase |
|---|---|---|
| NOP | 90 | 1 |
| MOV | B0?BF, 88?8B, C6 /0, C7 /0 | 1?2 |
| ADD, SUB, XOR, CMP | Existing register and memory forms 01/03, 29/2B, 31/33, 39/3B | 1?2 |
| LEA | 8D with memory addressing | 2 |
| PUSH, POP | 50?5F, 68, 6A, FF /6, 8F /0 | 3 |
| JMP, CALL, RET | EB, E9, FF /4, E8, FF /2, C3, C2 | 3 |
| Jcc | 70?7F, 0F 80?8F | 3 |
| ADD, OR, ADC, SBB, AND, SUB, XOR, CMP | 80 /0?7 ib, 81 /0?7 iw/id, 83 /0?7 ib | 4 |
| Accumulator immediate | 04/05, 0C/0D, 14/15, 1C/1D, 24/25, 2C/2D, 34/35, 3C/3D | 4 |

Group 1 and accumulator forms support operand-size override and REX.W as applicable. The 83 immediate is sign-extended to the operand width. A 64-bit operand uses a sign-extended imm32 in the full-immediate form. Opcode 82 and LOCK-prefixed forms remain unsupported. The register/memory forms retain their earlier documented width restrictions.
