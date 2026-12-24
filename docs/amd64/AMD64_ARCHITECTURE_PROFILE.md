# guideXOS AMD64 execution profile

The AMD64 plugin runs an explicitly initialized 64-bit integer context with sixteen GPRs, RIP and RFLAGS. It uses flat linear addresses and the existing checked ordinary-RAM interface. The profile has no reset or mode transition implementation.

## Supported behavior

- AMD64-1 supplies register aliases, scalar moves and the original integer subset.
- AMD64-2 supplies ModR/M, SIB, displacement and RIP-relative addressing, LEA, and checked memory operands.
- AMD64-3 supplies near control transfers, conditional branches and 64-bit stack operations.
- AMD64-4 supplies Group 1 and accumulator immediate ADD, OR, ADC, SBB, AND, SUB, XOR and CMP. The decoder supports 8, 16, 32 and 64 bits where defined. RIP-relative addressing uses the complete instruction length, including the immediate.
- AMD64-5 supplies both ModR/M directions for binary integer operations, unary INC, DEC, NEG and NOT, and register/memory TEST. These forms support 8, 16, 32 and 64 bits. FF /2, /4 and /6 retain their control and stack meanings.

- AMD64-7 supplies SHLD and SHRD for 16-, 32- and 64-bit register or ordinary-RAM destinations, register sources, and imm8 or CL counts.
- AMD64-8 supplies BT, BTS, BTR and BTC for 16-, 32- and 64-bit register or checked ordinary-RAM bases, with register or imm8 bit offsets. Register-base offsets are reduced modulo the operand width. For register-offset memory forms, the signed offset selects the corresponding storage unit relative to the effective address. For immediate memory forms, the imm8 selects a bit within the addressed storage unit and is reduced modulo the operand width.

- AMD64-6 supplies Group 2 SHL/SAL, SHR, SAR, ROL, ROR, RCL and RCR for register and checked ordinary-RAM destinations. Counts may be implicit one, CL or imm8. Extension /6 and LOCK remain unsupported.

Double-precision shifts mask counts to five bits, or six bits for 64-bit operands. A zero count preserves flags and follows the existing width-specific destination write and RAM permission checks. Counts greater than the operand width preserve the destination value and flags as a deterministic policy. For defined nonzero counts, CF records the last bit shifted out and SF, ZF and PF describe the result. OF is updated for a one-bit shift. AF and undefined OF retain their entry values. See the [AMD64-7 qualification](AMD64_PHASE7_DOUBLE_PRECISION_SHIFT_QUALIFICATION.md).

Group 2 masks counts to five bits, or six bits for 64-bit operands. Rotates use the operand width or the width plus one for the carry ring. A zero masked count preserves flags while the destination write still follows the operand-width and checked-memory rules. Undefined flags retain their entry values. See the [AMD64-6 qualification](AMD64_PHASE6_SHIFT_ROTATE_QUALIFICATION.md) for the flag rules and native evidence.

Arithmetic updates CF, PF, AF, ZF, SF and OF. Logical operations clear CF and OF, compute PF, ZF and SF, and preserve AF as a deterministic policy for its undefined value. ADC and SBB consume the entry CF. CMP never writes its destination. Register writes preserve unaffected bits for 8 and 16 bits and zero-extend 32-bit results.

INC and DEC preserve CF. NEG updates arithmetic flags as subtraction from zero. NOT preserves all flags. TEST computes logical flags without writing either operand. Logical AF is preserved and excluded from native comparisons. Immediate TEST remains unsupported.

BT-family operations copy the original selected bit to CF and preserve ZF. OF, SF, AF and PF are undefined architecturally; this interpreter deterministically preserves their entry values. BT does not write its base. BTS, BTR and BTC use the width-specific checked write path even when the resulting value is unchanged. Failed checked accesses leave flags, RIP, RAM and retirement uncommitted. The [AMD64-8 qualification](AMD64_PHASE8_BIT_TEST_MODIFY_QUALIFICATION.md) records native, encoding, workload and snapshot evidence.

Failed checked ordinary-RAM operations preserve architectural state and retirement accounting. Instruction fetch is bounded to 15 bytes. Unsupported prefixes and opcodes stop with diagnostics. Architectural exception delivery, paging, MMIO atomicity, LOCK, floating point, SIMD and boot compatibility remain outside this profile.

The [instruction inventory](AMD64_INSTRUCTION_SUPPORT.md) lists the supported encodings. Qualification evidence appears in the phase reports under this directory.
