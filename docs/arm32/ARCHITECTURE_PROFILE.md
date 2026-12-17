# guideXOS ARM32 architectural profile

## Scope

The production ARM32 plugin implements a limited ARMv7-A A32, little-endian profile. Cortex-A15 and QEMU are qualification references. This profile does not claim complete Cortex-A15 compatibility.

The architectural reference is the [Arm Architecture Reference Manual ARMv7-A and ARMv7-R edition, DDI 0406C](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e). Relevant sections include [ARM core registers and banking](https://support.arm.com/documentation/ddi0406/c/System-Level-Architecture/The-System-Level-Programmers--Model/ARM-processor-modes-and-ARM-core-registers/ARM-core-registers), [status-register access](https://support.arm.com/documentation/ddi0406/cb/Application-Level-Architecture/The-Instruction-Sets/Status-register-access-instructions), and [MSR register](https://support.arm.com/documentation/ddi0406/b/System-Level-Architecture/System-Instructions/Alphabetical-list-of-instructions/MSR--register-). The reference defines additional optional extensions and behavior outside this implementation.

## Processor state

Reset starts in SVC with CPSR 0x000001D3 and PC zero, preserving ARM32-1. The emulator clears physical registers and initializes each SPSR to 0x000001D3. These values are deterministic emulator initialization, not hardware reset guarantees.

| Mode | CPSR.M | SP/LR bank | SPSR |
| --- | --- | --- | --- |
| User | 0x10 | User/System | None |
| FIQ | 0x11 | FIQ | FIQ |
| IRQ | 0x12 | IRQ | IRQ |
| Supervisor | 0x13 | SVC | SVC |
| Abort | 0x17 | ABT | ABT |
| Undefined | 0x1B | UND | UND |
| System | 0x1F | User/System | None |

User is unprivileged. System is privileged and shares the User register bank. R0-R7 are shared, R8-R12 have separate FIQ and non-FIQ banks, and R13-R14 use the six banks shown above. PC is shared and stores the current instruction address. Supported data-processing reads of R15 return that address plus 8. Writes to PC through data processing remain unsupported.

Mode decoding is centralized. Monitor and Hyp are deferred with the Security and Virtualization Extensions. Changing mode only changes CPSR.M and the visible register selection. It does not save CPSR, alter PC, or perform exception entry.

## Status registers and instructions

The modeled CPSR and SPSR fields are NZCVQ (31:27), GE (19:16), A/I/F (8/7/6), and M (4:0). The profile fixes execution to A32 and little-endian. T, J, IT, E and unallocated bits are absent from stored state. The existing data-processing subset updates NZCV as qualified in ARM32-1 and preserves the other fields.

A32 MRS reads CPSR or the current mode's SPSR into a register other than PC. A32 MSR accepts a register other than PC or an ARM modified immediate. The nonzero four-bit field mask selects bytes c, x, s and f in ascending byte order. The implementation writes the modeled bits in those bytes. User mode may write NZCVQ and GE. Privileged modes may also write A/I/F and a supported mode. SPSR writes select the current exception-mode bank and validate the resulting status.

The architecture permits E writes through MSR in any mode. This emulator rejects requests to set E because big-endian execution is outside the profile. CPSR MSR does not change T, J or IT. SPSR writes requesting unsupported execution-state bits or an unsupported mode are rejected by this profile. Reserved input bits are ignored by the instruction write mask. Direct state setters and deserialization require valid modeled contents.

SPSR access from User or System, PC operands and zero MSR field masks have architecturally unpredictable or other encoding-specific behavior. The emulator rejects these cases explicitly. It also rejects unsupported encodings and invalid mode requests without changing architectural state. A failed condition on a supported instruction advances PC by four without applying the operation. Condition 0xF remains outside the supported conditional instruction subset.

No exception entry, exception return, vector dispatch, interrupt delivery, SVC execution, CP15, MMU, Thumb execution, general load/store or Linux boot is implemented.

## Serialization

GXAR version 2 is 156 bytes. All multibyte values are little-endian.

| Offset | Size | Contents |
| ---: | ---: | --- |
| 0 | 4 | GXAR magic |
| 4 | 2 | Version 2 |
| 6 | 2 | Payload length 148 |
| 8 | 32 | R0-R7 |
| 40 | 20 | Non-FIQ R8-R12 |
| 60 | 20 | FIQ R8-R12 |
| 80 | 48 | SP/LR pairs in User/System, FIQ, IRQ, SVC, ABT, UND order |
| 128 | 4 | PC |
| 132 | 4 | CPSR, including the active mode |
| 136 | 20 | SPSRs in FIQ, IRQ, SVC, ABT, UND order |

The plugin accepts the 76-byte GXAR version 1 SVC format. Its visible registers and CPSR are restored into the corresponding banks. Absent banks are zeroed and SPSRs receive the deterministic reset value. Version 1 states outside the supported status profile are rejected. The vector interface validates the exact version and length before decoding, and restoration commits only after all fields validate. The inherited pointer interface requires a complete buffer of the size indicated by the header.

## Qualification

The original ARM32-1 fixture remains unchanged. The banked fixture, independent disassembly and per-step QEMU snapshots are recorded in [ARM32-2 reference evidence](ARM32-2-reference-evidence.json). See [ARM32-2 closeout](ARM32-2-CLOSEOUT.md) for commands and results.
