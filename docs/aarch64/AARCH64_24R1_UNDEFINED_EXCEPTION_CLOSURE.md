# AARCH64-24R1 — Undefined exception closure

**Outcome:** AARCH64_CPACR_UNDEFINED_CLOSURE_ACCEPTED

## Repository and starting point

- Recovered checkout: D:\dev\guideXOSHypervisor_AARCH64
- Branch: AARCH64
- Starting HEAD: 9814e0196e79ed27d8a3cd08f9d836a1f8829106
- Upstream: origin/AARCH64; starting ahead/behind: 0/0
- Initial worktree was clean; initial architecture-local marker was AARCH64-23 complete, AARCH64-24 next.
- The prior report, AARCH64_24_CPACR_LINUX.md, remains unchanged and records the accepted partial result.
- The prior partial stopped at valid absent-feature instructions being returned to the host as UnallocatedEncoding rather than delivered to the guest.

## CPU profile and implementation

The selected CPU implements AArch64 at EL0 and EL1, no EL2 or EL3, and a GICv3 system-register interface. It has no FP, Advanced SIMD, SVE, or SME execution state. CPACR_EL1 remains the existing fixed RES0 profile: reads return zero, writes are ignored at EL1, and EL0 accesses take UNDEFINED. No vector state, permission controls, execution paths, or checkpoint fields were added.

The decoder now carries an explicit generatesUndefinedInstruction result, independent of its host Fault. Positively identified absent-feature classes and positively identified reserved encodings use that tag. Executing a tagged result takes the existing synchronous exception path with EC=0 and ISS=0. The generic valid-but-unimplemented fallback remains UnsupportedFeature. Host fetch failures, malformed untagged Decoded objects, snapshot failures, and invariants are not translated to guest exceptions.

This keeps four cases distinct:

| Case | Result |
|---|---|
| Allocated instruction requiring absent FP/SIMD/SVE/SME | Guest UNDEFINED |
| Positively identified architecturally reserved or UDF encoding | Guest UNDEFINED |
| Valid baseline instruction outside the emulator subset | Host UnsupportedFeature |
| Invalid fetch, host object, or execution invariant | Host-side error |

No fake FP/SIMD/SVE/SME execution was added. CPACR zero does not enable execution and no FPEN, ZEN, or SMEN trap is claimed.

## Feature-ID audit

Two guest-readable, read-only ID registers were added and qualified by actual MRS instructions:

| Register / field | Readback | Profile meaning |
|---|---:|---|
| ID_AA64PFR0_EL1 | 0x01FF0011 | FP=0xF and AdvSIMD=0xF absent; EL0=1 and EL1=1 AArch64; EL2=0 and EL3=0 absent; GIC=1; SVE=0 absent |
| ID_AA64PFR1_EL1 | 0x00000000 | SME field=0, absent; no PFR1 extension fields claimed |
| CPACR_EL1 | 0 | Existing fixed profile preserved |

MRS at EL1 returns these values, MSR is read-only and takes guest UNDEFINED, and EL0 MRS takes guest UNDEFINED. The implementation exposes these two registers only; it does not claim complete feature-ID system-register coverage. The values agree with the selected execution profile and do not advertise optional vector execution. Register definitions were cross-checked against the Arm ID_AA64PFR0_EL1 and ID_AA64PFR1_EL1 references and Linux's arm64 feature-register documentation.

## Independent instruction fixtures

Words and disassemblies were checked against independent Arm descriptions or assembler/disassembler references, not produced by the production decoder. The evidence manifest links each independent reference.

| Family | Word | Disassembly | Selected-profile result |
|---|---:|---|---|
| Scalar FP | 0x1E622820 | FADD D0,D1,D2 | UNDEFINED |
| Advanced SIMD | 0x4E228420 | ADD V0.16B,V1.16B,V2.16B | UNDEFINED |
| SVE | 0x2518E3E0 | PTRUE P0.B | UNDEFINED |
| SME | 0xC00800FF | ZERO {ZA} | UNDEFINED |
| SME | 0x80810000 | FMOPA ZA0.S,P0/M,P0/M,Z0.S,Z1.S | UNDEFINED |

All five decode as invalid for execution, carry the explicit architectural-event tag, and preserve a host diagnostic fault. Each was executed as a guest instruction in the EL1h handler scenario. The FP fixture was also used for EL1t and EL0-origin entry and for before/after CPU checkpoint replay.

Neighboring supported ADD-immediate, MRS, and NOP encodings remain supported. ADD extended-register, word 0x8B224020, remains a host UnsupportedFeature result. B.cond with reserved bit 4 set and UDF #0 encodings are delivered as guest UNDEFINED. A short-memory fetch and an invalid untagged decode remain host errors. The all-ones encoding is explicitly tagged in the decoder; the focused guest tests exercise the reserved B.cond and UDF neighbors.

## Exception entry, handler, and recovery

The integrated guest handler reads ESR_EL1, ELR_EL1, SPSR_EL1, and CurrentEL, advances ELR_EL1 by four bytes, writes it back, and executes ERET. Ordinary integer execution then resumes and updates a sentinel register.

For every absent-feature fixture, the guest receives ESR_EL1=0x02000000: EC=0, IL=1, ISS=0. ELR_EL1 is the faulting PC. SPSR_EL1 is the prior PSTATE. Entry selects the existing VBAR_EL1 synchronous vector for the origin: EL1t uses VBAR+0, EL1h uses VBAR+0x200, and EL0 AArch64 uses VBAR+0x400. The destination is EL1, PSTATE mode becomes EL1h and DAIF is masked. Both stack banks retain their values and the active EL1 stack is selected. FAR_EL1 remains unchanged because this is not an address fault.

Every fixture is exercised from EL1h. The FP fixture additionally exercises EL1t and EL0. The handler completes, ERET restores the prior PSTATE and privilege level, the post-return PC is the next instruction, and the following integer instruction retires. No repeated exception occurs.

Register, stack, and RAM comparisons verify that the faulting instruction has no architectural destination or memory side effect. The instruction itself does not retire; the exception step counts as an attempt. A following handler NOP retires. RunOutcome now reports instructionsRetired separately from stepsExecuted.

## Snapshot, CPACR, and Linux regression

The focused guest tests serialize CPU state before exception entry and immediately after entry. Both are CPU-state v3 records of 400 bytes. Independent Cpu instances restore each record and replay exception entry or the handler/ERET continuation. Serialized final CPU bytes and guest RAM match the uninterrupted run. The schema version and record size are unchanged; exception-classifier state is not serialized.

CPACR regression verifies EL1 MRS/MSR, fixed-zero readback, ignored XZR write, EL0 UNDEFINED, and ordinary execution after the access. The registered CPACR suite passes.

Authentic Debian arm64 Linux remains unchanged: kernel 6.12.115, Debian package 6.12.115-2, Image size 37,730,816 bytes, Image SHA-256 5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E, DTB SHA-256 B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA. No boot inputs or machine profile were changed.

Two cold runs each retire 53,952 instructions in 53,953 attempts and stop at PC 0x1D2393C on MSR MDSCR_EL1,X1 with host UnsupportedFeature. Their trace SHA-256 is identical: 6C445C1170E547ACE304880D58639B2D85F3018BB85B37B975126D386306E73E. Final RAM FNV-1a is 0x3bcbd55f6cfe6fe5 for both. The accepted 134,220,186-byte historical checkpoint, SHA-256 7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C, resumes at PC 0x36A54 and retires 53,920 instructions in 53,921 attempts to the same frontier and RAM fingerprint. Its continuation matches the cold trace after the first 32 prefix records, across 53,921 records. The MDSCR operation remains unimplemented as requested.

## Verification and accounting

- Focused AArch64UndefinedFeatureTests: 1,123 checks, 0 failures.
- Existing CPACR profile tests: 240 checks, 0 failures.
- CPU identification tests: 137 checks, 0 failures.
- Selected CTest gate: 28/28 passed, 0 failed. Includes the prior 27 suites and the new AArch64UndefinedFeatureTests suite; no selected suite was skipped.
- Historical accepted baseline: 304,508 additive represented checks. Adding the new focused 1,123 yields 305,631 additive represented checks; this is additive accounting and not a count of unique conditions.
- git diff --check passed.
- The modified AArch64 translation units built without new warnings. Existing unrelated shared-code warnings, if any, are outside this claim.
- Exact final selected-gate output and Linux logs are in E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-24R1.

## Limitations and closure decision

The CPU supports only the listed AArch64 ELs and does not expose a complete ID-register interface. Only PFR0 and PFR1 were added in this phase. FP, Advanced SIMD, SVE, and SME execution remains absent. Valid baseline operations outside the emulator subset still stop with host UnsupportedFeature. Linux still stops at MDSCR_EL1 at the previously accepted frontier.

The requested AARCH64-24 exception-delivery gap is closed for the qualified absent-feature classes and positively identified reserved/UDF cases. CPACR behavior, checkpoint compatibility, and the accepted Linux frontier are preserved. The selected regression gate and replay evidence passed, so the architecture-local phase marker advances to AARCH64-24 complete, AARCH64-25 next. Commit and final Git state are recorded in the external phase evidence manifest.

Recommended AARCH64-25 scope: implement and qualify the next authentic Linux frontier operation, MDSCR_EL1, with a narrow system-register profile and cold/checkpoint replay.

## Architectural references

- [Arm A-profile Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest)
- [ESR_EL1 encoding](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-esr_el1.html)
- [ID_AA64PFR0_EL1](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-id_aa64pfr0_el1.html)
- [ID_AA64PFR1_EL1](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-id_aa64pfr1_el1.html)
- [Linux arm64 CPU feature registers](https://www.kernel.org/doc/html/v6.12/arch/arm64/cpu-feature-registers.html)
- [LLVM Advanced SIMD ADD encoding fixture](https://sources.debian.org/src/llvm-toolchain-16/1%3A16.0.6-15~deb11u2/llvm/test/MC/AArch64/neon-add-sub-instructions.s)
- [LLVM SME ZERO encoding fixture](https://sources.debian.org/src/llvm-toolchain-23/1%3A23.1.0-rc2-1~exp1/llvm/test/MC/AArch64/SME/zero.s)
- [Arm SME disassembly guide including FMOPA](https://learn.arm.com/learning-paths/laptops-and-desktops/disassemble-arm64-binaries/verify-sme2/)
