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

User is unprivileged. System is privileged and shares the User register bank. R0-R7 are shared, R8-R12 have separate FIQ and non-FIQ banks, and R13-R14 use the six banks shown above. PC is shared and stores the current instruction address. Supported data-processing reads of R15 return that address plus 8. PC writes are limited to the bounded MOVS PC, LR and SUBS PC, LR, #4/#8 exception returns.

Mode decoding is centralized. Monitor and Hyp are deferred with the Security and Virtualization Extensions. Changing mode only changes CPSR.M and the visible register selection. It does not save CPSR, alter PC, or perform exception entry.

## Status registers and instructions

The modeled CPSR and SPSR fields are NZCVQ (31:27), GE (19:16), A/I/F (8/7/6), and M (4:0). The profile fixes execution to A32 and little-endian. T, J, IT, E and unallocated bits are absent from stored state. The existing data-processing subset updates NZCV as qualified in ARM32-1 and preserves the other fields.

A32 MRS reads CPSR or the current mode's SPSR into a register other than PC. A32 MSR accepts a register other than PC or an ARM modified immediate. The nonzero four-bit field mask selects bytes c, x, s and f in ascending byte order. The implementation writes the modeled bits in those bytes. User mode may write NZCVQ and GE. Privileged modes may also write A/I/F and a supported mode. SPSR writes select the current exception-mode bank and validate the resulting status.

The architecture permits E writes through MSR in any mode. This emulator rejects requests to set E because big-endian execution is outside the profile. CPSR MSR does not change T, J or IT. SPSR writes requesting unsupported execution-state bits or an unsupported mode are rejected by this profile. Reserved input bits are ignored by the instruction write mask. Direct state setters and deserialization require valid modeled contents.

SPSR access from User or System, PC operands and zero MSR field masks have architecturally unpredictable or other encoding-specific behavior. The emulator rejects these cases explicitly. It also rejects unsupported encodings and invalid mode requests without changing architectural state. A failed condition on a supported instruction advances PC by four without applying the operation. Condition 0xF remains outside the supported conditional instruction subset.

## Synchronous exceptions

A32 SVC and the permanently undefined UDF encoding enter Supervisor and Undefined mode respectively. The original CPSR is saved in the destination SPSR, and the next instruction address is written to the destination LR. Entry sets CPSR.I, selects the destination mode and dispatches to the configured vector base plus 0x08 or 0x04. The profile fixes ARM instruction state and little-endian execution. Other modeled CPSR fields and unrelated banks are preserved.

The VM fetches vector instructions normally. Ordinary backing failures stop execution without recursive delivery. A provider explicitly signaling a synchronous external abort enters Prefetch Abort. Unsupported instructions remain emulator errors. MOVS PC, LR and SUBS PC, LR, #4/#8 restore CPSR from the active SPSR and branch to the aligned return address. User and System modes lack an SPSR and reject these operations. Unsupported status states are rejected before restoration.

Data Abort uses vector +0x10 and LR equal to the faulting instruction address plus eight. Prefetch Abort uses +0x0c and LR equal to that address plus four. Both enter ABT, save CPSR to SPSR_abt and set A and I. Same-mode nesting overwrites the active ABT bank.

Exception entry overwrites the destination bank's LR and SPSR, including on same-mode entry. Guest software must save them explicitly when nesting into the same mode. There is no hidden exception stack.

SCTLR.V selects high vectors at 0xFFFF0000. Otherwise the single modeled VBAR supplies the 32-byte-aligned base, initially zero. SVC and Undefined use offsets 0x08 and 0x04. SCTLR.TE and SCTLR.EE remain zero. The bounded VBAR view is drawn from the Security Extensions register definition. Security state, Monitor and Hyp modes remain outside the profile.

## System control

ARM32-5 extends the system control subset with writable SCTLR.A (reset zero),
bounded single transfers and synchronous abort delivery. The ARM32-4
restrictions below describe the earlier baseline where applicable. See the
[ARM32-5 contract and limits](ARM32-5-CLOSEOUT.md) for current behavior.
DFSR/DFAR and IFSR/IFAR use CP15 opc1=0, CRm=c0, with CRn=c5/c6
and opc2=0/1 for status or 0/2 for addresses. Access is privileged.
Guest translation and permission faults are implemented within the selected
ARM32-7 section-only profile below.

The bounded flat backing models normal memory for supported unaligned data
transfers when SCTLR.A is clear. ARM DDI 0406C.d B3.2 assigns Strongly-Ordered
attributes to data accesses with stage 1 disabled. Cortex-A15 QEMU aborts the
unaligned accesses in this configuration. The recovery evidence records those
differences and separately verifies the VM's bounded normal-memory behavior.
Device accesses require explicit fetch or atomic-write opt-in where applicable.

GXAR v4 appends the four fault registers to the v3 payload. The 180-byte
format accepts v1â€“v3 with deterministic zero fault-register defaults.

CP15 supports MIDR and MPIDR reads, SCTLR and VBAR reads and writes, and the deprecated CP15 ISB, DSB and DMB operations. The exact A32 ISB SY instruction is also supported. MIDR is synthetic 0x000F0000 and MPIDR is zero. No additional feature registers advertise unimplemented facilities.

SCTLR resets to 0x00C50078. A and V are mutable in the ARM32-5 baseline; ARM32-7 also makes M mutable. The fixed-one bits are 23, 22, 18, 16, 6, 5, 4 and 3. Requests to set other bits stop execution without changing architectural state. Caches, endian changes and Thumb exception entry remain unimplemented. User CP15 accesses except the enabled legacy barriers enter Undefined Instruction. Unallocated primary registers also enter Undefined Instruction. Unknown privileged selectors and unpredictable register operands or read-only writes stop execution. Control changes take effect at instruction boundaries.

The [system-control contract](ARM32-4-CONTRACT.md) records the earlier architectural scope and reference differences. The bounded IRQ/FIQ profile is described below. Thumb execution, additional load/store and branch families, Security and Virtualization Extensions, and Linux boot remain outside the profile. BIC supports immediate and unshifted register operands with PC operands excluded.

## ARM32-7 selected translation profile

This scope was selected before implementation. It is a bounded ARMv7-A
VMSAv7 stage-1 short-descriptor profile for the existing A32 PL1/PL0 model;
it is not full VMSAv7 support. The architectural reference is Arm DDI
0406C.d: B3.5.1 for short-descriptor formats (including the type-11/PXN
behavior), B3.5.4 for TTBR selection, B3.7 for translation flow, B3.8 for
permission and domain checks, B3.12 for TLB maintenance, and B3.13 for fault
reporting. The selected implementation and the Cortex-A15 QEMU reference are
separate implementations. QEMU's CPU identity, optional extensions and TLB
behavior are not adopted as guideXOS capabilities.

The exact source pages are [short-descriptor encodings, B3-1323–1324](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e#page=1324),
[N=0 TTBR selection, B3-1330](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e#page=1330),
and [short-descriptor FSR encodings, B3-1412](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e#page=1412).

| Control | Selected behavior |
| --- | --- |
| SCTLR.M | Reset 0; writable with SCTLR.A and V. When set, every instruction and data access must translate. An unavailable or unsupported translation stops with an emulator error; it never falls back to an untranslated access. |
| TTBR0 | CP15 `MRC/MCR p15,0,Rt,c2,c0,0`; reset 0; privileged read/write. The 16 KiB aligned table base is bits [31:14]. Lower bits must be zero; walk attributes are not modeled. |
| TTBR1 | CP15 `MRC/MCR p15,0,Rt,c2,c0,1`; reset 0; privileged read/write with the same base-only restriction. It is not selected by this profile. |
| TTBCR | CP15 `MRC/MCR p15,0,Rt,c2,c0,2`; reset/read value 0. Only N=0 is supported. A write with any nonzero bit is rejected without changing state. N=0 selects TTBR0 for the full 32-bit VA range and disables TTBR1 selection. |
| DACR | CP15 `MRC/MCR p15,0,Rt,c3,c0,0`; deterministic reset 0. All 16 two-bit domains are modeled: 00 no access, 01 client, 11 manager. Reserved 10 writes are rejected. |

The first-level table has 4096 four-byte entries, indexed by VA[31:20]. A
supported entry is a section descriptor (bits[1:0]=10, bit[18]=0), mapping
1 MiB with PA[31:20] from the descriptor and VA[19:0] as the offset. The
supported memory type is Normal, outer and inner non-cacheable
(TEX=001, C=0, B=0); cacheability, shareability, security, and physical
device attributes are not otherwise modeled. `AP[2:0]` follows the VMSAv7
model with SCTLR.AFE fixed to zero. Client domains enforce AP and XN;
manager domains bypass these permission checks. A permitted instruction
fetch also requires read permission.

First-level fault entries (00) produce a level-one section Translation fault
with code 5. Encoding (11) is reserved when PXN is not implemented; DDI
0406C.d specifies that an access to it generates the same Translation fault.
Coarse table descriptors (01) are recognized but unsupported because this
profile implements sections only. A no-access domain produces Domain fault
code 9. An AP or XN violation
produces section Permission fault code 13. A synchronous external abort
while reading the first-level descriptor produces short-descriptor level-one
translation-walk abort code 12. DFSR includes the domain for data domain and
permission faults; IFSR has no Domain field and contains the fault status
only. DFSR.WnR distinguishes data writes. DFAR/IFAR contain the
faulting virtual address. Existing alignment faults retain code 1 and are
checked before a walk when SCTLR.A is set. Normal non-cacheable translated
data retains the existing bounded unaligned-access behavior when A is clear.

Valid coarse page-table descriptors (01), supersections, nonzero NS or
implementation-defined section bits, unsupported section memory attributes,
and reserved AP encodings in a Client domain are emulator-level
unsupported cases, not synthesized guest translation faults. Ordinary host
backing-memory errors while fetching a descriptor or final data remain
emulator errors and do not update guest fault registers. An explicitly
signaled external abort on the final access retains code 8. A failed store
does not write memory or commit register writeback.

The guideXOS profile does not implement PXN. A CPU that implements PXN can
interpret first-level encoding (11) as a section with PXN set; the selected
Cortex-A15 QEMU model has that capability. The fixture uses type-10 sections,
so it does not compare the different type-11 behavior.

There is no TLB. Every instruction and data access performs a first-level
walk, so a descriptor write is visible on the next access. The supported
global invalidate encoding is CP15 `MCR p15,0,Rt,c8,c7,0`; with no modeled
TLB it has no cached entries to remove. The bounded A32 DSB SY, DMB SY, ISB
SY and legacy CP15 barrier forms have no deferred work in the synchronous
single-thread memory model. Guest code should still use the architectural
ordering sequence around table changes; the operations do not claim cache,
cycle or inter-processor effects.

The translation registers are mutable architectural state appended in GXAR
v6. Historical GXAR v1-v5 migration defaults these registers to zero,
preserving MMU-disabled continuation.

The [Arm ARM DDI 0406C.d](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e) defines SVC in A8.8.229, UDF in A8.8.248, exception entry in B1.9, MOV in A8.8.105 and exception return in B9.3.20. BranchWritePC is defined in A2. The fixed configuration selects the non-Hyp, non-Monitor paths.

## Interrupt delivery

IRQ and FIQ are deterministic, VM-thread-affine request lines exposed by the
ARM32 ISA state. They are a bounded source interface, not a GIC, timer, or
host-thread interrupt service. A request sets asserted and pending. Accepting
it clears pending, sets acknowledged, keeps asserted, and increments that
line's delivery count. Repeating a request while the line remains asserted
does not create another edge. Clearing a line deasserts it and clears pending
and acknowledged state. A later request can then be delivered again.

At the start of each `step`, before fetching or executing the next A32
instruction, the VM samples eligible FIQ and then IRQ. CPSR.F and CPSR.I are
one-bit masks: one suppresses the corresponding exception, while a pending
request remains pending until unmasked. FIQ has deterministic VM priority if
both lines are eligible; IRQ remains pending for a later boundary. At most one
asynchronous exception is accepted at one sampling boundary. This defines the
VM's boundary behavior and makes no cycle-timing claim.

IRQ saves the old CPSR in SPSR_irq, banks LR_irq, switches to IRQ mode, sets A
and I, and enters vector +0x18. FIQ saves SPSR_fiq, banks LR_fiq and R8-R12,
switches to FIQ mode, sets A, I and F, and enters vector +0x1c. Both save
interrupted PC + 4 to the corresponding LR; `SUBS PC, LR, #4` restores the
saved CPSR and resumes the interrupted instruction once. Nested FIQ over IRQ
is supported. A same-class nested request is masked by the exception's entry
mask and waits for a later eligible boundary.

Vector selection retains the ARM32-4 rules: SCTLR.V selects base 0xffff0000;
otherwise VBAR supplies the base, including the reset low-vector base zero.
Writable relocated VBAR is a guideXOS bounded-profile feature. The baseline
Arm ARM no-Security-Extensions vector description uses SCTLR.V for the low or
high base; the QEMU Cortex-A15 reference has VBAR. This profile difference is
reported explicitly in ARM32-6 evidence.

The request line, pending and acknowledged bits, delivery counts, and last
delivered class are included in GXAR v5. Historical v1-v4 states migrate with
both lines deasserted, no requests pending or acknowledged, zero counts, and
no last-delivered class. Memory remains covered by the existing VM checkpoint
contract.

## Serialization

GXAR v6 is 224 bytes. It retains the v5 payload and appends the selected
translation control registers. All multibyte values are little-endian.

| Offset | Size | Contents |
| ---: | ---: | --- |
| 0 | 4 | GXAR magic |
| 4 | 2 | Version 6 |
| 6 | 2 | Payload length 216 |
| 8–179 | 172 | v4 architectural state, including banks, controls and fault registers |
| 180 | 4 | IRQ flags: bit 0 asserted, bit 1 pending, bit 2 acknowledged |
| 184 | 4 | FIQ flags with the same bit definitions |
| 188 | 8 | IRQ delivery count |
| 196 | 8 | FIQ delivery count |
| 204 | 4 | Last delivered class: 0 none, 1 IRQ, 2 FIQ |
| 208 | 4 | TTBR0, 16 KiB aligned base |
| 212 | 4 | TTBR1, 16 KiB aligned base |
| 216 | 4 | TTBCR, fixed to zero |
| 220 | 4 | DACR |

GXAR v1-v5 restore with TTBR0, TTBR1, TTBCR and DACR set to zero. The MMU
therefore remains disabled after historical snapshots migrate. The restore
validates the appended fields before committing any state.

GXAR v5 is 208 bytes. It retains the v4 payload through IFAR and appends IRQ
and FIQ state. All multibyte values are little-endian.

| Offset | Size | Contents |
| ---: | ---: | --- |
| 0 | 4 | GXAR magic |
| 4 | 2 | Version 5 |
| 6 | 2 | Payload length 200 |
| 8–179 | 172 | v4 architectural state, including banks, controls and fault registers |
| 180 | 4 | IRQ flags: bit 0 asserted, bit 1 pending, bit 2 acknowledged |
| 184 | 4 | FIQ flags with the same bit definitions |
| 188 | 8 | IRQ delivery count |
| 196 | 8 | FIQ delivery count |
| 204 | 4 | Last delivered class: 0 none, 1 IRQ, 2 FIQ |

GXAR version 4 is 180 bytes. Its first 164 bytes retain the version 3 payload layout with the updated header.

| Offset | Size | Contents |
| ---: | ---: | --- |
| 0 | 4 | GXAR magic |
| 4 | 2 | Version 4 |
| 6 | 2 | Payload length 172 |
| 8 | 32 | R0-R7 |
| 40 | 20 | Non-FIQ R8-R12 |
| 60 | 20 | FIQ R8-R12 |
| 80 | 48 | SP/LR pairs in User/System, FIQ, IRQ, SVC, ABT, UND order |
| 128 | 4 | PC |
| 132 | 4 | CPSR, including the active mode |
| 136 | 20 | SPSRs in FIQ, IRQ, SVC, ABT, UND order |
| 156 | 4 | SCTLR |
| 160 | 4 | VBAR |
| 164 | 4 | DFSR |
| 168 | 4 | DFAR |
| 172 | 4 | IFSR |
| 176 | 4 | IFAR |

The plugin accepts the 180-byte version 4, 164-byte version 3, 156-byte version 2 and 76-byte version 1 SVC formats. Versions 1 through 4 migrate with zero IRQ/FIQ line state and delivery history. Versions 1 through 3 also migrate with zero fault registers. Versions 1 and 2 migrate with SCTLR=0x00C50078 and VBAR=0. Version 1 visible registers and CPSR are restored into the corresponding banks. Absent banks are zeroed and SPSRs receive the deterministic reset value. Invalid status, control or interrupt contents are rejected. The vector interface validates the exact version and length before decoding, and restoration commits only after all fields validate. The inherited pointer interface requires a complete buffer of the size indicated by the header.

## Qualification

The original ARM32-1 fixture remains unchanged. The banked fixture, independent disassembly and per-step QEMU snapshots are recorded in [ARM32-2 reference evidence](ARM32-2-reference-evidence.json). See [ARM32-2 closeout](ARM32-2-CLOSEOUT.md) for commands and results.
