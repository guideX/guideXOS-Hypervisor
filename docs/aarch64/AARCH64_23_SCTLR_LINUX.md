# AARCH64-23 — SCTLR_EL1 and authentic Linux continuation

**Outcome:** `AARCH64_SCTLR_LINUX_ACCEPTED`

This phase corrected the selected CPU profile's SCTLR_EL1 fixed and reserved
field behavior, executed Debian Linux's authentic SCTLR write, and advanced
the unchanged kernel to the next reproducible unsupported system-register
instruction. Full Linux boot is not claimed.

## Repository and baseline

- Host: `LEON2_RDT`; active checkout: `D:\dev\guideXOSHypervisor_AARCH64`.
- Branch: `AARCH64`; starting HEAD: `451c79427acaff703220dd5e9bac0c990c953b41`.
- Remote/upstream: `origin` / `origin/AARCH64`; starting ahead/behind: `0/0`.
- The worktree was clean before this phase. The IA-64 repository-root
  `.phase` marker was not changed.
- Architecture marker at start: `docs/aarch64/.phase` recorded
  `last_completed=AARCH64-22`, `next_expected=AARCH64-23`. It advances only
  with this accepted commit.
- Previous accepted outcome: `AARCH64_BLR_LINUX_ACCEPTED`, with the old
  unsupported SCTLR write at 53,937 retired instructions.

## Authentic inputs and entry state

The accepted Debian arm64 Linux 6.12.115-2 package and Image were reused
without modification. Image SHA-256 is
`5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E`;
package SHA-256 is
`9DAD85F0DC4861FCADE208D22ABDA477A7F3DD9417F9DD3E94BC1285562611CD`.
The 1,154-byte accepted DTB SHA-256 is
`B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA`.

The entry contract remains 128 MiB RAM at PA 0, Image and entry address 0,
DTB at `0x06000000`, EL1h, PSTATE `0x3C5`, X0=`0x06000000`, X1-X3=0, and
stage-1 translation disabled. The accepted historical checkpoint at PC
`0x36A54` is 134,220,186 bytes with SHA-256
`7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C`.

## Captured Linux request

The old phase stopped at PC `0x1D2317C`, word `0xD5181000`,
`MSR SCTLR_EL1, X0`. The production trace captured X0 before the change:
`0x30500800`. In the corrected profile, immediately before the write,
programmed and effective SCTLR_EL1 are both `0x30F00920`; TCR_EL1,
TTBR0_EL1, TTBR1_EL1 and MAIR_EL1 are all zero. SCTLR.M is clear, the live
TLB has zero valid entries, and TCR.A1 selects TTBR0_EL1 with configured
ASID zero. Stage-1 translation and stage-1 execute permissions are inactive,
so the instruction fetch uses its physical address. The instruction is at EL1
with PSTATE `0x800003C5`, X0-X3=`0x30500800/4/4/3`, and SP_EL1 `0x24F6000`.
ESR_EL1 and FAR_EL1 are both zero; timer count advances from 53,937 to 53,938.
The exact event and adjacent instruction trace are retained in
`linux-sctlr-exact-event-v7.txt` under the phase evidence directory.

Linux sets bits 29, 28, 22, 20 and 11: LSMAOE, nTLSMD, EIS, TSCXT and EOS.
The selected profile lacks the optional extensions associated with these
controls, so their architectural behavior is fixed RES1. They do not activate
unimplemented AArch32, ExS or CSV behavior. Linux leaves M, C, I, WXN, UCT,
A, SA, SA0, UCI, DZE, UMA, nTWE and nTWI clear. Thus this particular write
does not enable translation, WXN, cacheability, or EL0 CTR access.

After profile normalization, programmed SCTLR_EL1 reads as `0x30F00920`.
The MSR retires without an exception to PC `0x1D23180`. The authentic next
instruction is ISB, word `0xD5033FDF`; it retires to PC `0x1D23184` and
commits the effective context. A focused MRS after ISB returns `0x30F00920`.

Linux v6.12 source corroborates the request: `INIT_SCTLR_EL1_MMU_OFF` is
`ENDIAN_SET_EL1 | LSMAOE | nTLSMD | EIS | TSCXT | EOS`, and the following
instruction is ISB. For the little-endian build, `ENDIAN_SET_EL1` is zero.
See [Linux v6.12 sysreg.h](https://github.com/torvalds/linux/blob/v6.12/arch/arm64/include/asm/sysreg.h#L771-L831)
and [Linux v6.12 head.S](https://github.com/torvalds/linux/blob/v6.12/arch/arm64/kernel/head.S#L1694-L1704).

## SCTLR_EL1 profile

The authoritative field definitions are in the
[Arm SCTLR_EL1 register reference](https://support.arm.com/documentation/ddi0601/2026-09/AArch64-Registers/SCTLR-EL1--System-Control-Register--EL1-)
and the [Arm A-profile Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest).
The implementation is deliberately bounded to the already-supported CPU,
MMU, cacheless-memory and exception profile.

| Bit(s) | Field | Linux operand | Profile contract |
|---:|---|---:|---|
| 63:32, 31:30, 27, 17, 13, 10, 6 | Extension/reserved fields | 0 | RES0; one reads back zero. |
| 29 | LSMAOE | 1 | RES1 without FEAT_LSMAOC. |
| 28 | nTLSMD | 1 | RES1 without FEAT_LSMAOC. |
| 26 | UCI | 0 | Unsupported writable control; one is rejected. |
| 25 | EE | 0 | RES0 because this profile provides little-endian EL1 only; forced zero. |
| 24 | E0E | 0 | RES0 without FEAT_MixedEndEL0; forced zero. |
| 23 | SPAN | 0 | RES1 without FEAT_PAN. |
| 22 | EIS | 1 | RES1 without FEAT_ExS. |
| 21 | IESB | 0 | RES1 without FEAT_IESB. |
| 20 | TSCXT | 1 | RES1 without the corresponding CSV2 extension. |
| 19 | WXN | 0 | Supported; when M=1, writable mappings are execute-never under existing Stage-1 permission checks. |
| 18 | nTWE | 0 | Unsupported writable control; one is rejected. |
| 17 | Reserved | 0 | RES0. |
| 16 | nTWI | 0 | Unsupported writable control; one is rejected. |
| 15 | UCT | 0 | Supported; EL0 CTR_EL0 access stays trapped. |
| 14 | DZE | 0 | Unsupported writable control; one is rejected. |
| 13 | EnDB | 0 | RES0 without its pointer-authentication control. |
| 12 | I | 0 | Supported cacheability state; no I-cache is simulated. |
| 11 | EOS | 1 | RES1 without FEAT_ExS. |
| 10 | EnRCTX | 0 | RES0 without FEAT_SPECRES. |
| 9 | UMA | 0 | Unsupported writable control; one is rejected. |
| 8 | SED | 0 | RES1 when mixed-endian operation is absent. |
| 7 | ITD | 0 | RAZ/WI without FEAT_AA32EL0. |
| 6 | nAA | 0 | RES0 without FEAT_LSE2. |
| 5 | CP15BEN | 0 | RAO/WI without AArch32; reads one, does not enable AArch32. |
| 4 | SA0 | 0 | Unsupported writable alignment control; one is rejected. |
| 3 | SA | 0 | Unsupported writable alignment control; one is rejected. |
| 2 | C | 0 | Supported cacheability state; no data cache is simulated. |
| 1 | A | 0 | Unsupported writable alignment control; one is rejected. |
| 0 | M | 0 | Supported Stage-1 MMU control; Linux leaves it disabled here. |

The fixed RES1 and RAO/WI one mask is `0x30F00920`. EE is RES0, not RES1:
the current CPU supports little-endian accesses at EL1 and does not implement
big-endian EL1 data or table-walk behavior. Absent ITD is RAZ/WI, distinct
from the RES1 CP15BEN behavior. This distinction was checked against the Arm
register definition. Bits outside implemented M/C/I/WXN/UCT and the profile's
fixed/reserved fields are rejected as unsupported writable controls before
architectural state changes.

The CPU does not expose ID_AA64MMFR0/1/2 as readable system registers. No
feature-ID value is fabricated. Optional extension absence and the resulting
SCTLR field behavior are documented in the profile header and this report.
Accordingly there is no architectural ID_AA64MMFR register value to capture
from this CPU interface.

## Synchronization, MMU, WXN and memory behavior

MSR updates the programmed SCTLR state. The effective SCTLR/TCR/TTBR/MAIR
context remains unchanged until ISB, exception entry or ERET performs the
existing context synchronization. There is no hidden ISB. The single-PE
profile gives DSB/DMB their existing in-order no-queue behavior; TLBI retains
its existing explicit invalidation semantics. SCTLR writes do not add an
undocumented TLB flush.

Focused guest tests now cover M=0->0, M=0->1, M=1->1 and M=1->0. The M=0->1
test changes fetch from physical to translated execution after ISB; M=1->0
changes back to physical fetch after ISB. A WXN 0->1 test while M=1 confirms
the write is pending until ISB, execute permission then faults for the
writable mapping, and write permission remains available. Existing MMU/TLB,
permission, translation-fault, access-flag, ASID and platform tests remain in
the selected gate.

The profile keeps C and I as writable/readable architectural state. RAM is
cacheless and coherent, and instruction fetch reads current memory. A focused
self-modifying-code test with I=1 replaces an executed instruction and
refetches the new code. CLIDR_EL1 remains zero; CTR_EL0 remains `0xB120C000`.
Cache-maintenance behavior is unchanged; UCI is unsupported and EL0 DC IVAC
remains UNDEFINED.

SCTLR A/SA/SA0 are not implemented. Setting A is explicitly tested as an
atomic host-side unsupported configuration; SA and SA0 are rejected by the
same mask. With those controls zero, the existing unaligned Normal-memory
contract remains. No data or SP alignment-fault support is claimed.

UCT remains implemented for the existing EL0 CTR_EL0 read path. UMA is
rejected, preserving existing EL0 DAIF trap behavior. SCTLR MRS/MSR at EL0
continues to take UNDEFINED with EC=0. Unsupported EL1 control writes return
`UnsupportedFeature` in the host execution interface without advancing PC or
mutating SCTLR state; this is not described as a guest exception.

## Snapshot compatibility

The serialized CPU layout remains checkpoint version 3, 400 bytes. Restore
normalizes older zero-valued fixed/reserved fields into the current profile
without changing the stored layout. Focused coverage includes a v3 legacy CPU
record and the existing versioned AArch64/device snapshot suites. The accepted
historical 134,220,186-byte Linux snapshot was hash-verified, restored into an
independent platform and replayed. No redundant new 134 MB checkpoint was
created.

## Linux continuation and checkpoint replay

Two fresh cold runs each retired 53,950 instructions in 53,951 attempts and
stopped at PC `0x1D23934`. The authenticated SCTLR MSR at PC `0x1D2317C`
retired at trace step 53,937; the ISB immediately after it retired at step
53,938. This advances 13 retired instructions beyond the AARCH64-22 frontier.

The next genuine unsupported instruction is word `0xD518105F`, decoded as
`MSR S3_0_C1_C0_2` (`CPACR_EL1`), at PC `0x1D23934`. It does not retire and
does not take an architectural exception. The final classification remains
`UnsupportedFeature`; no complete boot, console, scheduler or userspace
milestone is inferred.

The accepted checkpoint starts at PC `0x36A54`, timer 32, and independently
replays 53,918 instructions in 53,919 attempts to the same frontier. The
cold trace has a 32-record entry prefix; its remaining 53,919 records are
byte-for-byte identical to the checkpoint trace. Both end at timer 53,950,
so there is no timer offset after the corrected profile. Final serialized
CPU bytes match exactly (SHA-256
`647D804D2065BD94B15A41191C6184C6EE3E1838DAA1DE256573FA84BB66A1F5`). The
full 128 MiB RAM fingerprints match at FNV-1a 64-bit
`0x3bcbd55f6cfe6fe5` (comparison fingerprint, not a cryptographic hash).
GIC pending/active/enabled are 0/0/0 and PL011 output is zero in both runs.

## Tests, build and assertion accounting

The final selected CTest gate passed **26/26**, 0 failed, 0 skipped. It
contains the previously accepted cross-architecture checks and 23 AArch64
suites, including the new `AArch64SctlrProfileTests`. The focused
SCTLR suite reports 105 checks, 0 failures. Four additional snapshot fixture
checks were added, giving 304,280 represented checks when added to the
AARCH64-22 recorded 304,171. This is additive reported coverage, not a count
of unique conditions.

The final selected-target build completed 144/144 steps. Later incremental
builds rebuilt the snapshot fixture and the final focused SCTLR suite. No
compiler-warning output was found in the final selected build logs for the
changed AArch64 translation units. The final Linux capture harness also built
incrementally without compiler warnings.

Commands, run from the active checkout:

```powershell
cmake --build E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 --target test_aarch64_foundation test_aarch64_memory_branch test_aarch64_pc_stack test_aarch64_compiler_stack test_aarch64_exception_levels test_aarch64_mmu test_aarch64_tlb test_aarch64_snapshot test_aarch64_device_snapshot test_aarch64_pl011 test_aarch64_generic_timer test_aarch64_gicv3 test_aarch64_platform test_aarch64_linux_boot test_aarch64_cpu_identification test_aarch64_variable_shift test_aarch64_add_sub_shifted test_aarch64_move_wide test_aarch64_multiply_three_source test_aarch64_conditional_select test_aarch64_branch_register test_aarch64_cache_maintenance test_aarch64_sctlr_profile
ctest --test-dir E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 --output-on-failure -R 'EfiMemoryMapTests|IA64SalTests|RiscVDecoderSmokeTest|AArch64.*Tests'
cmake --build E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 --target test_aarch64_linux_boot --config Release
E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22\bin\test_aarch64_sctlr_profile.exe
E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22\bin\test_aarch64_linux_boot.exe --frontier-no-snapshot E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-14\Image E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-23\cold-final-run1-v7 131072
E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22\bin\test_aarch64_linux_boot.exe --resume E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-14\Image E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-16\linux-run-final-r2\snapshots\linux-live.snapshot E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-23\checkpoint-replay-final-v7 131072
git diff --check
```

Evidence is under
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-23`. The concise
field audit, per-run frontier reports, 53,951/53,919-record traces, exact
SCTLR instruction context, suffix comparison, input identities, test output,
and hashes are retained there. The final reproducibility record is
`replay-comparison-final-v7.txt`; the final selected gate is
`test-results-final-v7.txt`.

## Remaining limits and AARCH64-24

The first remaining Linux blocker is CPACR_EL1 (`MSR S3_0_C1_C0_2`). This
phase does not add FP/SIMD, SVE, AArch32, EL2/EL3, cache hierarchies or new
MMU granules. AARCH64-24 should first audit the authentic CPACR_EL1 value and
feature dependencies, then either implement a truthful control subset or
retain precise unsupported behavior. It should also consider feature-ID
register visibility before Linux reaches broader capability discovery.
