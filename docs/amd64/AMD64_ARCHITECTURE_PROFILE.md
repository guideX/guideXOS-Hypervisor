# guideXOS AMD64 execution profile

The AMD64 plugin runs an explicitly initialized 64-bit integer context with sixteen GPRs, RIP and RFLAGS. It uses flat linear addresses and the existing checked ordinary-RAM interface. The profile has no reset or mode transition implementation.

## Supported behavior

- AMD64-1 supplies register aliases, scalar moves and the original integer subset.
- AMD64-2 supplies ModR/M, SIB, displacement and RIP-relative addressing, LEA, and checked memory operands.
- AMD64-3 supplies near control transfers, conditional branches and 64-bit stack operations.
- AMD64-4 supplies Group 1 and accumulator immediate ADD, OR, ADC, SBB, AND, SUB, XOR and CMP. The decoder supports 8, 16, 32 and 64 bits where defined. RIP-relative addressing uses the complete instruction length, including the immediate.
- AMD64-5 supplies both ModR/M directions for binary integer operations, unary INC, DEC, NEG and NOT, and register/memory TEST. These forms support 8, 16, 32 and 64 bits. FF /2, /4 and /6 retain their control and stack meanings.

Arithmetic updates CF, PF, AF, ZF, SF and OF. Logical operations clear CF and OF, compute PF, ZF and SF, and preserve AF as a deterministic policy for its undefined value. ADC and SBB consume the entry CF. CMP never writes its destination. Register writes preserve unaffected bits for 8 and 16 bits and zero-extend 32-bit results.

INC and DEC preserve CF. NEG updates arithmetic flags as subtraction from zero. NOT preserves all flags. TEST computes logical flags without writing either operand. Logical AF is preserved and excluded from native comparisons. Immediate TEST remains unsupported.

Failed checked ordinary-RAM operations preserve architectural state and retirement accounting. Instruction fetch is bounded to 15 bytes. Unsupported prefixes and opcodes stop with diagnostics. Architectural exception delivery, paging, MMIO atomicity, LOCK, floating point, SIMD and boot compatibility remain outside this profile.

The [instruction inventory](AMD64_INSTRUCTION_SUPPORT.md) lists the supported encodings. Qualification evidence appears in the phase reports under this directory.
