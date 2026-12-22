# ARM32-5 bounded memory and fault qualification

**ARM32_MEMORY_FAULTS_ACCEPTED_WITH_BASELINE_EXCEPTION**

The [recovery report](ARM32-5R1-QUALIFICATION-RECOVERY.md) records the post-fix qualification, gates A–N, limitations and SSH result. The original partial closeout is preserved below.

Both Debug and assertion-enabled Release passed all five ARM32 suites, with 6,981 checks per configuration. The selected CTest result was 9/10 in each configuration. The inherited IA-64 NaT assertion remains. All 92 isolated downstream outcomes match the authenticated baseline and ARM32-4 evidence, with 83 passes and nine inherited failures per configuration.

Fresh [reference evidence](ARM32-5-reference-evidence.json) records 21 foundation, 88 banked, 31 exception, 41 system-control, 40 memory and 12 BIC steps. Two memory steps required explicit reference adjustments for MMU-disabled unaligned accesses. The VM independently tests its bounded normal-memory behavior. [Shared comparison](ARM32-5-shared-comparison.json) contains the isolated outcomes.

The recorded build attempts emitted 861 Debug and 792 Release compiler warning lines, including repeated diagnostics across targets and rebuilds. LLVM emitted one expected CP15 barrier deprecation warning per control-reference run. No selected tests were skipped. The broader CTest suite was not run. An extra ELF validation target failed to link in the initial Debug attempt. The established qualification targets built successfully afterward.

SSH push and remote query returned `Permission denied (publickey)`. Local commits remain intact. The shared phase marker was unchanged.

## Historical partial closeout

# ARM32-5 bounded memory and fault delivery

**ARM32_MEMORY_FAULTS_PARTIAL**

The starting revision was 5f359504b4d399442c933f3e9817ea4a110d9f03 on a clean ARM32 branch. The shared phase marker and unrelated architectures are preserved. The phase marker remains at ARM32-4 until qualification is complete.

## Contract

The reference is [Arm DDI 0406C.d](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e), A3 alignment, A8 LDR/STR and halfword instruction descriptions, B1.9 exception descriptions and B4 VMSA fault registers. See also [alignment rules](https://support.arm.com/documentation/ddi0406/cb/Application-Level-Architecture/Instruction-Details/Alphabetical-list-of-instructions/LDR--literal-), [Data Abort](https://support.arm.com/documentation/ddi0406/c/System-Level-Architecture/The-System-Level-Programmers--Model/Exception-descriptions/Data-Abort-exception), [Prefetch Abort](https://support.arm.com/documentation/ddi0406/c/System-Level-Architecture/The-System-Level-Programmers--Model/Exception-descriptions/Prefetch-Abort-exception), and [fault status registers](https://support.arm.com/documentation/ddi0406/b/System-Level-Architecture/Virtual-Memory-System-Architecture--VMSA-/CP15-registers-for-a-VMSA-implementation/CP15-c5--Fault-status-registers).

The model supports A32 LDR/STR, LDRB/STRB and LDRH/STRH with immediate or unshifted register offsets, pre/post indexing and writeback. PC-relative immediate loads are supported. PC transfers, unprivileged transfer encodings, shifted offsets, multiple transfers, doubleword, exclusive and other complex forms remain outside the subset. Unpredictable operand combinations are rejected. Address arithmetic wraps at 32 bits; accesses crossing the top of the address space are unsupported.

Instruction fetch requires four-byte alignment. SCTLR.A resets to zero and is writable. Normal-memory halfword and word accesses may be unaligned when A is clear. With A set, misaligned accesses generate a synchronous alignment Data Abort. Bytes have no alignment requirement. No legacy rotated loads are used. MMU, translation, permission faults and memory attributes are deferred. Ordinary backing failures stop execution without changing guest fault registers. An explicitly signaled synchronous external abort from a backing provider delivers the corresponding architectural abort. Device fetch and writes require explicit opt-in, with atomic writes required.

Abort entry selects ABT, saves CPSR to SPSR_abt, sets I and A, preserves other modeled fields and selects the existing vector base. Prefetch Abort uses vector +0x0c and LR=instruction address+4. Data Abort uses vector +0x10 and LR=instruction address+8. SUBS PC,LR,#4/#8 restores CPSR and retries the appropriate address. Supported single transfers commit register writeback after successful access. Same-mode nesting overwrites the ABT bank.

CP15 DFSR/DFAR and IFSR/IFAR are privileged read/write. The bounded short-format status values are 1 for alignment and 8 for synchronous external abort. DFSR.WnR records writes. Address registers hold the faulting address. Unsupported translation and permission faults are never synthesized. Fault-register reset values are deterministic emulator defaults.

GXAR v4 is 180 bytes. The v3 payload through offset 163 is retained with the updated header. Four little-endian words at offsets 164, 168, 172 and 176 hold DFSR, DFAR, IFSR and IFAR. Versions 1â€“3 migrate with zero fault registers. Restore validates the complete payload before committing.

## Gates

| Gate | Result | Scope |
| --- | --- | --- |
| A | PASS | Starting revision and clean tree verified |
| B | PASS | Bounded contract recorded above |
| C | IMPLEMENTED | Classified access and backing policy |
| D | IMPLEMENTED | Single transfers |
| E | IMPLEMENTED | SCTLR.A and alignment |
| F | IMPLEMENTED | Data Abort |
| G | IMPLEMENTED | Explicit external Prefetch Abort |
| H | IMPLEMENTED | Four fault registers |
| I | IMPLEMENTED | Abort return and banking |
| J | PENDING | Full compatibility qualification |
| K | PENDING | Independent QEMU comparison |
| L | PENDING | Workload and replay qualification |
| M | PENDING | Debug, Release and downstream comparison |
| N | PENDING | Final qualification and synchronization |

Acceptance requires completion of the pending qualification gates. ARM32-6 should follow successful qualification and can address a bounded translation and permission model.

## Qualification status

The assertion-enabled Release build completed. The initial run passed three
of five ARM32 suites. Exception tests reported 578 checks with one failure.
The new memory suite reported 201 checks with 61 failures, cascading from
the missing BIC instruction in the workload. BIC support was added afterward
and requires a fresh qualification run. The initial QEMU runner stopped
before comparison because the production trace failed.

The inherited NaT failure and nine downstream failures remain documented in
ARM32-4 evidence. A fresh downstream comparison is outstanding. The ordinary
SSH push returned Permission denied (publickey). No remote or credential
configuration was changed. The phase marker remains unchanged.
