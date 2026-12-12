# AARCH64-24 — CPACR_EL1 and authentic Linux continuation

**Outcome:** `AARCH64_CPACR_PARTIAL`

The production CPU now accepts EL1 CPACR_EL1 accesses using the selected
profile's fixed RES0 behavior. Debian Linux's authentic `MSR CPACR_EL1, XZR`
retires, and both cold execution and the accepted checkpoint replay reach the
same next frontier. The phase remains partial because valid instructions from
absent FP/Advanced SIMD/SVE/SME features currently stop as host-side
`UnallocatedEncoding` faults without guest UNDEFINED exception delivery.

## Repository and baseline

- Host: `LEON2_RDT`; active checkout:
  `D:\dev\guideXOSHypervisor_AARCH64`.
- Branch: `AARCH64`; starting HEAD:
  `1dd6e96b58277eb6aebe47a00bd7bee843360a87`.
- Upstream: `origin/AARCH64`; starting ahead/behind: `0/0`.
- Worktree was clean before this phase. The IA-64 root `.phase` was not
  changed. `docs/aarch64/.phase` remains at AARCH64-23 because this outcome is
  partial.
- Previous accepted result: `AARCH64_SCTLR_LINUX_ACCEPTED`, with 53,950 Linux
  instructions retired and the next frontier at `0x1D23934`.

## Authentic Debian input and original frontier

The unchanged Debian arm64 Linux 6.12.115-2 Image is 37,730,816 bytes, SHA-256
`5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E`. The
accepted package SHA-256 is
`9DAD85F0DC4861FCADE208D22ABDA477A7F3DD9417F9DD3E94BC1285562611CD`. The
unchanged DTB is 1,154 bytes, SHA-256
`B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA`.
They are stored at the historical paths recorded in
`source-manifest.txt`; no image, DTB, entry state, or feature ID value was
modified.

The previous execution stopped after 53,950 retired instructions, on attempt
53,951, at EL1 PC `0x1D23934`, word `0xD518105F`, `MSR CPACR_EL1, XZR`.
PSTATE was `0x3C5`, SP_EL1 was `0x24F6000`, SCTLR_EL1 was `0x30F00920`, TCR,
TTBR0, TTBR1, MAIR, ESR and FAR were zero, and the timer count was 53,950.
The preceding instruction at `0x1D23930` was `DSB`, word `0xD503379F`.
Register 31 in this MSR is XZR, so the requested value is exactly zero.

Before this phase, the CPU did not model CPACR_EL1 state; the old access
stopped as `UnsupportedFeature`. The selected profile now defines its initial
and effective CPACR value as fixed zero. The exact trace and pre-change
frontier are retained in `original-linux-frontier.txt` and the accepted
phase-23 report.

The pinned Debian source package is Linux `6.12.115-2`. In its arm64
`arch/arm64/mm/proc.S::__cpu_setup` sequence, Linux resets CPACR with
`msr cpacr_el1, xzr`, then prepares MDSCR_EL1. This matches the authentic
binary's instruction sequence at the captured PCs. The pinned package is
listed by [Debian Sources](https://sources.debian.org/src/linux/6.12.115-2/);
the same reset and following MDSCR access are visible in the
[Linux stable arm64 proc.S source](https://kernel.googlesource.com/pub/scm/linux/kernel/git/stable/linux.git/%2B/bdc5071d7f7bb82589737741e9bf19820ceb7a6a/arch/arm64/mm/proc.S).

## Feature profile and CPACR field audit

The virtual CPU implements A64 EL0 and EL1 and a bounded integer, memory,
system-register, MMU, timer, and interrupt subset. CTR_EL0 is fixed at
`0xB120C000`; CLIDR_EL1 is zero for the cacheless profile. No ID_AA64PFR0,
ID_AA64PFR1, ID_AA64ISAR*, ID_AA64ZFR0, ID_AA64SMFR0, or ID_AA64DFR*
read path is implemented. The CPU therefore has no feature-ID value claiming
FP, Advanced SIMD, SVE, SME, trace-register access, or FEAT_S1POE. This absence
is a profile property in code, not a positive runtime ID-register report.

The implementation has no FP/Advanced SIMD registers or execution engine,
no SVE/SME state or execution engine, no trace system-register interface, and
no FEAT_S1POE permission-overlay interface. This agrees with the profile
comment in `AArch64Cpu.h`; this phase did not alter CPU identification or
advertise new functionality.

Arm defines CPACR_EL1 fields according to optional extensions. For this
profile, every bit reads zero and writes are ignored. This includes all
reserved positions and the named fields whose controlling feature is absent.
The complete field descriptions are in the
[Arm CPACR_EL1 register reference](https://support.arm.com/documentation/ddi0601/latest/AArch64-Registers/CPACR-EL1--Architectural-Feature-Access-Control-Register)
and [Arm's detailed register field reference](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-cpacr_el1.html).

| Field | Bits | Feature dependency and selected-profile behavior |
|---|---:|---|
| TCPAC / TAM | 31 / 30 | Optional nested system-register masking / trace access masking is absent; RES0. |
| E0POE | 29 | Requires FEAT_S1POE; absent, RES0. |
| TTA | 28 | Requires implemented trace-register accesses; absent, RES0. |
| SMEN | 25:24 | Requires FEAT_SME; absent, RES0. |
| FPEN | 21:20 | Requires FP/Advanced SIMD; absent, RES0. |
| ZEN | 17:16 | Requires FEAT_SVE; absent, RES0. |
| Other positions | 63:0 | Reserved for this profile; RES0. |

If the corresponding extension existed, FPEN and ZEN values `00` and `10`
trap the covered accesses at EL0 and EL1, `01` traps EL0 only, and `11` does
not trap through that field. SMEN has the analogous access-control values for
SME and applicable streaming SVE accesses. TTA controls implemented trace
register accesses. E0POE controls EL0 POR_EL0 access when FEAT_S1POE exists.
These trap controls are not active here: their fields are RES0, and writing
ones does not enable a feature or create a trap policy.

## Decoder, privilege, and state behavior

CPACR_EL1 is decoded at `(op0, op1, CRn, CRm, op2) = (3, 0, 1, 0, 2)`.
The authentic MSR word is `0xD518105F`; MRS X1 is `0xD5381041`; MRS XZR is
`0xD538105F`. Tests verify register identity, Rt extraction, XZR source-zero
semantics, MRS destination discard, and no overlap with SCTLR_EL1.

At EL1, MRS and MSR retire through the production system-register path. MRS
returns zero; MSR accepts any source value and ignores it; PC advances by four.
At EL0, both CPACR accesses take the existing architectural UNDEFINED path
(ESR exception class EC=0), record the trapped PC in ELR_EL1, and vector to
EL1. EL0 privilege handling is separate from CPACR field behavior. EL2/EL3
redirection is not implemented.

The guest program verifies initial MRS, the Linux XZR MSR, readback, XZR
destination discard, ISB, and ordinary integer execution. It retires six
instructions from PC `0xFC` to `0x114`, leaves CPACR at zero, produces X4=1
and X1=0, preserves NZCV/SP and unrelated state, and does not change RAM.
The state snapshot remains version 3 with its 400-byte CPU record; CPACR is
fixed profile state and adds no serialized field. The focused replay captures
after the XZR write, restores independently, and repeats the four-instruction
continuation to PC `0x18`; CPU state is identical and RAM is unchanged.

The fixed read/write behavior means no hidden synchronization state is
needed. The guest still executes ISB after the write. Linux's write has no
effective permission change because the field profile is RES0. Authentic
Linux retirement uses the existing timer contract and advances the timer
once for the MSR.

## Unsupported-feature exception boundary

The focused matrix tries all-ones, individual and combined field values,
mixed patterns, zero, and repeated MSR/MRS operations. All read back zero.
EL0 MRS/MSR tests verify guest UNDEFINED delivery.

Valid sample FP (`FADD D0,D1,D2`), Advanced SIMD (`ADD V0.16B,...`), SVE
(`PTRUE P0.B`), and SME (`ZERO {ZA}`) encodings never retire and leave tested
GPRs and NZCV unchanged. The current decoder returns host
`Fault::UnallocatedEncoding` for each. It does not enter a guest exception or
set a guest EC. With these extensions absent, a real architectural execution
must be distinguished from CPACR access-control traps; this implementation
does not yet model guest UNDEFINED delivery for these valid absent-feature
instruction classes. No FPEN/ZEN/SMEN trap enforcement is claimed. This is
the remaining acceptance blocker and the reason for Outcome B.

## Authentic Linux cold execution

Two independent cold runs used the unchanged Image, DTB, 128 MiB RAM, entry
PC 0, EL1h/PSTATE `0x3C5`, MMU-off state, and 131,072-attempt bound. In both
runs:

- CPACR at `0x1D23934`, word `0xD518105F`, decoded as `msr cpacr_el1, xzr`.
- EL=1, PSTATE=`0x3C5`, XZR source=`0`.
- CPACR before/after=`0/0`; SCTLR and MMU registers unchanged; SP unchanged.
- No exception; the MSR retired once and advanced PC to `0x1D23938`.
- Timer advanced `53950 -> 53951`; RAM unchanged by the instruction.
- Linux then retired `MOVZ X1,#0x1000` at `0x1D23938`.
- Final result: 53,952 retired instructions, 53,953 attempts, timer 53,952,
  and a host `UnallocatedEncoding` at PC `0x1D2393C`.

The new frontier word is `0xD5100241`. Independent field extraction gives
`op0=2, op1=0, CRn=0, CRm=2, op2=2, Rt=1`, which identifies
`MSR MDSCR_EL1, X1`; Arm's register reference lists this exact encoding.
The current CPU does not implement MDSCR_EL1, so this instruction remains a
host-side unallocated/unsupported-subset boundary, not a guest exception.
The [Arm MDSCR_EL1 encoding reference](https://support.arm.com/documentation/ddi0601/latest/AArch64-Registers/MDSCR-EL1--Monitor-Debug-System-Control-Register)
corroborates the decode.

At the frontier ESR/FAR remain zero, PSTATE is `0x3C5`, X1 is `0x1000`,
SCTLR_EL1 is `0x30F00920`, TCR/TTBR0/TTBR1/MAIR are zero, GIC
pending/active/enabled counts are `0/0/0`, and UART output is zero bytes. No
console, scheduler, user-space, or complete-boot milestone is inferred.

## Cold-run and checkpoint replay comparison

Both cold trace files are byte-identical; each has 53,953 records and
SHA-256 `938CAE86F6624651A20D26B59B14DF36A4C272E95DAD362292425F4737EFC10D`.
The original accepted checkpoint was not modified: PC `0x36A54`, 32
retirements at capture, size 134,220,186 bytes, SHA-256
`7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C`.
Its independently restored continuation retired 53,920 instructions in
53,921 attempts and reached the same PC/word, making the total 53,952
retirements including the 32 checkpoint-prefix instructions.

The checkpoint trace's 53,921 records exactly match the cold suffix after
omitting the 32-record boot prefix. Both final CPU-state blobs hash to
`4E0FD2AB46512D72CF148A715E8D151A58C19836351348998995B3DE686AF605`, and
both final RAM fingerprints are `0x3bcbd55f6cfe6fe5`. Timer, GIC, and UART
results also match. No newer full-memory snapshot was created; the accepted
AARCH64-16 checkpoint remains preserved.

## Build, tests, assertion accounting

The changed targets were built with:

```powershell
cmake --build E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 --target test_aarch64_cpacr_profile test_aarch64_linux_boot
```

The selected regression command was:

```powershell
ctest --test-dir E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 --output-on-failure -R 'EfiMemoryMapTests|IA64SalTests|RiscVDecoderSmokeTest|AArch64.*Tests'
```

Result: **27/27 selected CTest suites passed**, including the 24 AArch64
suites and the three existing cross-architecture smoke suites. The new
focused CPACR executable passed **228 checks**. Historical represented
coverage was 304,280 checks, so additive represented coverage is **304,508**;
this sum is not a count of unique conditions because checks overlap. The
modified AArch64 translation units built without new warnings; the initial
repository build also reported warnings in unrelated existing translation
units.

## Changed files and evidence

Source changes are limited to `CMakeLists.txt`,
`include/aarch64/AArch64Cpu.h`, `src/aarch64/AArch64Cpu.cpp`,
`tests/test_aarch64_cpacr_profile.cpp`, and the Linux boot evidence checks in
`tests/test_aarch64_linux_boot.cpp`. The Linux harness records CPACR before,
requested and after values plus PC, EL, PSTATE, MMU registers, SP, timer,
RAM-change and exception/retirement status.

Evidence is under
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-24`. It includes source
and kernel manifests, feature and field audits, focused encoding/matrix/
privilege/trap records, integrated guest and CPU snapshot replay results,
original and new Linux frontier records, both cold runs, checkpoint replay,
trace/state/RAM comparison, CTest output, and SHA-256 values. Trace files are
bounded and snapshots/images are not duplicated into the repository.

## Remaining work and next phase

Outcome B is deliberate. CPACR_EL1 RES0 behavior, EL0 access, authentic Linux
retirement, cold reproducibility, checkpoint replay, and the selected
regression gate are verified. However, valid absent-feature FP/SIMD/SVE/SME
instructions currently stop as host `UnallocatedEncoding` rather than
entering guest UNDEFINED. The marker therefore remains:

```ini
last_completed=AARCH64-23
next_expected=AARCH64-24
```

Recommended AARCH64-25 scope: add precise classification and guest exception
delivery for architecturally valid instructions requiring absent features;
then audit implemented feature-ID register behavior and investigate the
observed MDSCR_EL1 frontier as a separate bounded system-register task.
