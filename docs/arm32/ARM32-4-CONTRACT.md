# ARM32-4 system control contract

The baseline remains the bounded ARMv7-A A32 little-endian execution profile. Arm DDI 0406C.d describes MRC/MCR in A8, exception entry in B1 and CP15 identification, SCTLR and VBAR in B4. See the [Arm ARM](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e) and [VBAR description](https://support.arm.com/documentation/ddi0406/cb/System-Level-Architecture/System-Control-Registers-in-a-VMSA-implementation/VMSA-System-control-registers-descriptions--in-register-order/VBAR--Vector-Base-Address-Register--Security-Extensions).

A32 conditional MRC/MCR uses bits 27:24 = 1110, bit 4 = 1, bit 20 for direction, bits 23:21 for opc1, 19:16 for CRn, 15:12 for Rt, 11:8 for coprocessor, 7:5 for opc2 and 3:0 for CRm. Condition 1111 belongs to a separate encoding space. Only CP15 selectors listed below are implemented.

| Register | opc1, CRn, CRm, opc2 | Access |
| --- | --- | --- |
| MIDR | 0, c0, c0, 0 | RO |
| MPIDR | 0, c0, c0, 5 | RO |
| SCTLR | 0, c1, c0, 0 | RW |
| VBAR | 0, c12, c0, 0 | RW |

MIDR is a synthetic implementation identifier with architecture format 0xF and no claimed Arm core implementer or part number. MPIDR is zero, with no Multiprocessing Extensions. No feature ID registers are supplied because the full feature fields cannot honestly describe the current instruction and memory implementation. QEMU Cortex-A15 reports its own MIDR and Multiprocessing Extensions in MPIDR. Its identity is not adopted.

The unimplemented principal ID selectors c0,c0,4/6/7 map to MIDR as specified by DDI 0406C.d B3. Other unallocated encodings in allocated primary registers are unpredictable at PL1 and stop as unsupported. Primary c4, c14 and c15 are unallocated in this profile and generate Undefined Instruction.

VBAR is architecturally part of the Security Extensions. The emulator models a single vector-base view for the existing modes, without Security Extensions state, Monitor, Hyp or banked secure registers. This bounded view is an intentional extension of the prior profile. Its deterministic reset is zero. Bits 31:5 hold the base and writes discard bits 4:0. SCTLR.V selects 0xFFFF0000 ahead of VBAR; otherwise VBAR supplies the base. SVC and Undefined use offsets 0x08 and 0x04.

SCTLR resets to 0x00C50078. Bits 23, 22, 18, 16, 6, 5, 4 and 3 are retained as fixed ones for this bounded model. Bit 13 (V) is mutable. Other bits read zero. Writes requesting other set bits stop as unsupported before any architectural state changes, including M, A, C, I, EE and TE. Fixed-one bits are preserved. The reset value is implementation defined; it does not establish cache, translation, alignment or endian functionality. No MMU activation is available.

CP15BEN is fixed enabled. The deprecated CP15 ISB, DSB and DMB writes (c7,c5,4 and c7,c10,4/5) are accepted in all modes. Their execution has no deferred effects in this synchronous subset. Other User-mode CP15 accesses, including unallocated selectors, enter Undefined Instruction. Unknown privileged selectors in allocated primary registers and other coprocessors stop as unsupported. A failed condition has no effect except PC advancement. Arm DDI 0406C.d B3 makes MCR writes to read-only registers, CP15 MRC to APSR_nzcv and MCR from R15 unpredictable. The emulator rejects these in privileged mode. The exact ISB SY encoding is accepted; control writes become effective immediately at instruction boundaries. Software should use the architecturally required synchronization sequence, including ISB after relevant system-control changes. No cache or memory-barrier timing is modeled.
