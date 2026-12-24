# AMD64 instruction support inventory

| Family | Supported forms | Phase |
|---|---|---|
| NOP | 90 | 1 |
| MOV | B0–BF, 88–8B, C6 /0, C7 /0 | 1–2 |
| ADD, OR, ADC, SBB, AND, SUB, XOR, CMP | 00–03, 08–0B, 10–13, 18–1B, 20–23, 28–2B, 30–33, 38–3B | 5 |
| INC, DEC | FE /0, /1 and FF /0, /1 | 5 |
| NOT, NEG | F6 /2, /3 and F7 /2, /3 | 5 |
| TEST | 84 /r, 85 /r | 5 |
| ROL, ROR, RCL, RCR, SHL/SAL, SHR, SAR | D0/D1 implicit one, D2/D3 CL, C0/C1 imm8; /0, /1, /2, /3, /4, /5, /7 | 6 |
| SHLD, SHRD | 0F A4 /r ib, 0F A5 /r, 0F AC /r ib, 0F AD /r | 7 |
| BT, BTS, BTR, BTC | 0F A3/AB/B3/BB /r; 0F BA /4–7 ib | 8 |
| LEA | 8D with memory addressing, 32 or 64 bits | 2 |
| PUSH, POP | 50–5F, 68, 6A, FF /6, 8F /0 | 3 |
| JMP, CALL, RET | EB, E9, FF /4, E8, FF /2, C3, C2 | 3 |
| Jcc | 70–7F, 0F 80–8F | 3 |
| Immediate ADD, OR, ADC, SBB, AND, SUB, XOR, CMP | 80 /0–7 ib, 81 /0–7 iw/id, 83 /0–7 ib | 4 |
| Accumulator immediate | 04/05, 0C/0D, 14/15, 1C/1D, 24/25, 2C/2D, 34/35, 3C/3D | 4 |

Binary ModR/M forms support both operand directions and 8, 16, 32 and 64 bits. TEST immediate remains unsupported. Group 1 opcode 82 and LOCK-prefixed forms remain unsupported. The 83 immediate is sign-extended. The 64-bit full-immediate form sign-extends imm32.

Group 2 extension /6 is unsupported. Group 2 supports 8, 16, 32 and 64 bits, including register and ordinary-RAM destinations.

BT, BTS, BTR and BTC support 16-, 32- and 64-bit register or ordinary-RAM bases with register or imm8 offsets. There is no 8-bit form. Register offsets on register bases are reduced modulo operand width. For register-offset memory operands, a signed offset selects a storage unit before or after the effective address. Immediate memory offsets select within the addressed storage unit and are reduced modulo operand width. Unsupported 0F BA extensions /0–/3 and LOCK prefixes remain rejected. See the [AMD64-8 qualification](AMD64_PHASE8_BIT_TEST_MODIFY_QUALIFICATION.md).
