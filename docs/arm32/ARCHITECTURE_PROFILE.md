# guideXOS ARM32 architectural profile

## ARM32-1 target

The initial profile targets the ARMv7-A Application profile with A32 instruction execution and little-endian instruction fetch. Cortex-A15 is the reference CPU profile for qualification. This implementation is a small ARM32-1 subset; the name and reference CPU do not imply complete Cortex-A15 compatibility.

The architectural source is the [Arm Architecture Reference Manual ARMv7-A and ARMv7-R edition, DDI 0406C](https://documentation-service.arm.com/static/5f8db1f7f86e16515cdba551). Arm describes ARMv7-A as the application profile with ARM and Thumb instruction sets and a virtual memory architecture. The selected execution subset below deliberately implements only a small part of that architecture. The [Arm Cortex-A Series Programmer's Guide](https://support.arm.com/documentation/den0013/0400/ARM-Thumb-Unified-Assembly-Language-Instructions/Instruction-set-basics/Conditional-execution) is also used for conditional execution and flag behavior.

The pinned independent reference is QEMU `v11.0.0-12122-ga4bb4b10c9`, machine `virt-11.0`, CPU `cortex-a15`. The `virt-11.0` machine and Cortex-A15 CPU are listed in [QEMU's Arm `virt` documentation](https://www.qemu.org/docs/master/system/arm/virt.html). The qualification uses QEMU's [generic loader](https://qemu.readthedocs.io/en/stable/system/generic-loader.html) and GDB single-step interface to compare all general registers and CPSR after each fixture instruction.

## State model

`ARM32ISAState` is separate from the IA-64 `CPUState` and contains 16 32-bit registers plus a 32-bit CPSR:

- R0–R12 are general registers; R13 is SP and R14 is LR.
- Stored R15 is the current instruction address. A supported A32 data-processing read of R15 returns the current instruction address plus 8. This is the A32 PC value used by the data-processing instructions; it is not a normal stored GPR operand.
- Writes to R15 by the supported data-processing subset are rejected because branch and exception-return behavior is not implemented.
- CPSR N, Z, C, and V are bits 31–28. Reset starts with `CPSR=0x000001D3`: A32, SVC mode, asynchronous abort/IRQ/FIQ masks set, and N/Z/C/V clear.
- The state retains the CPSR but accepts only A32 SVC mode. T32 selection and other processor modes are rejected. The state has no banked register file or SPSRs yet.

The public plugin serialization format is exactly 76 bytes, encoded in little-endian order:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | ASCII magic `GXAR` |
| 4 | 2 | Version, currently 1 |
| 6 | 2 | Payload length, currently 68 bytes |
| 8 | 64 | R0–R15, one 32-bit word each |
| 72 | 4 | CPSR |

The vector deserializer rejects unknown versions, wrong total or payload lengths, unaligned R15, T32 state, and a mode other than SVC. It validates before replacing the live state.

## Implemented A32 behavior

The supported encodings are the standard A32 data-processing class for MOV, ADD, SUB, CMP, AND, ORR, and EOR. Each supports modified immediate operands and unshifted register operands. R15 is permitted as a source and reads as current instruction address plus 8; R15 as a destination is rejected. MOV requires its reserved Rn field to be zero. CMP requires S=1 and Rd=0. Shifted-register operands and special/unsupported encodings are rejected.

For modified immediates, `imm32 = ROR32(imm8, 2 * rotate_imm)`. Logical flag-setting operations update N and Z; C comes from the expanded immediate when its rotation is nonzero and is preserved when the rotation is zero or the operand is an unshifted register. V is preserved by logical operations. ADD/SUB/CMP use 32-bit arithmetic; ADD sets C on unsigned carry, and SUB/CMP set C when no borrow occurs. V uses signed overflow semantics. CMP discards the subtraction result.

Conditions EQ through LE and AL (condition fields 0x0 through 0xE) are evaluated from CPSR N/Z/C/V. A failed condition changes only normal instruction progression: R15 advances by four, while GPRs and CPSR remain unchanged. Condition field 0xF is rejected and is never treated as ordinary unconditional execution.

## Fetch and failure behavior

Fetch uses the production `IMemory::Read` path. A32 words are assembled little-endian from four bytes. Fetch rejects a non-four-byte-aligned address, an address beyond the 32-bit ARM address range, and any four-byte range outside `IMemory::GetTotalSize()`. Memory-read errors are returned as decode failure. A failed fetch or unsupported encoding does not advance architectural state. `step()` returns `ISAExecutionResult::EXCEPTION`; no guest exception vectoring is synthesized.

The shared VM memory currently supplies a flat identity-mapped address space. This phase does not add ARM instruction permissions, an ARM MMU, or ARM address translation.

## Behavioral classification

| Classification | ARM32-1 treatment |
| --- | --- |
| Architecturally required and implemented | A32 fixed-width instruction size and alignment; little-endian fetch; R15 data-processing read as instruction address + 8; supported operation results; modified immediate expansion; N/Z/C/V updates; condition evaluation; failed-condition state preservation; invalid encodings fail explicitly. |
| Implementation-defined and not claimed | Cortex-A15 reset integration beyond the deterministic SVC reset state used here; CPU identification values; cache and TLB choices; timing; platform interrupt-controller behavior; device and boot firmware behavior. |
| Architecturally present but unsupported | Thumb/Thumb-2; privileged and exception modes other than the fixed SVC state; banked registers and SPSRs; exception entry/return; CP15; MMU, TLB and page attributes; IRQ/FIQ delivery; load/store, branch, coprocessor, VFP/NEON, exclusive, and system instructions; all unsupported data-processing encodings and shifted register operands. |
| Temporary ARM32-1 limit | The production plugin executes only the seven listed data-processing operations. It does not implement a complete ARMv7-A or Cortex-A15 processor and has not booted a guest Linux kernel. |

## Intended extension path

ARM32-2 should add the mode-aware architectural state around a banked-register model, SPSRs, exception entry/return, and privileged state access before adding Linux boot support. Thumb/Thumb-2 needs an explicit state and variable-width fetch design. CP15 and the ARM MMU need a separate translation/fault contract integrated with VM memory permissions. Interrupt delivery should follow once exception state and vectors are implemented. None of those behaviors are inferred from the ARM32-1 SVC/A32 subset.
