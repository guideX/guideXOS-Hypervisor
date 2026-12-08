# AARCH64-22 — BLR and authentic Debian Linux continuation

**Outcome:** `AARCH64_BLR_LINUX_ACCEPTED`

BLR Xn is implemented with target-before-link ordering. Focused branch tests,
the accepted Linux checkpoint, two unchanged cold boots, and the 25-suite
selected regression gate passed. Authentic Linux advanced from 29,335 to
53,937 retired instructions and stopped at an unsupported SCTLR_EL1 write.

## Starting state and preserved inputs

- Branch: `AARCH64`; starting HEAD:
  `85bea4f4f0c51df39b04f098578d0f80d986e72d`.
- Upstream: `origin/AARCH64`; starting ahead/behind: `0/0`; worktree was clean.
- The architecture-local phase marker was AARCH64-21. The repository-root
  `.phase` and other architecture checkouts were not changed.
- Historical AARCH64-21 acceptance: 24 selected suites, 303,731 represented
  checks, and Linux stopped at BLR after 29,335 retirements / 29,336 attempts.
  See `docs/aarch64/AARCH64_21_CONDITIONAL_SELECT_LINUX.md`.
- Kernel: Debian arm64 `6.12.115-2`, 37,730,816 bytes, SHA-256
  `5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E`.
- DTB: 1,154 bytes, SHA-256
  `B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA`.
- Accepted checkpoint: 134,220,186 bytes, SHA-256
  `7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C`,
  captured at PC `0x36A54` after 32 retirements.
- The exact kernel, DTB, entry profile, and checkpoint were reused without
  modification. No new 134 MB snapshot was needed.

## Decoder and implementation

The ordinary register branch forms use fixed-field mask `0xFFFFFC1F` with
separate exact values: BR `0xD61F0000` and BLR `0xD63F0000`. Rn is bits `[9:5]`.
The authentic `0xD63F0040` decodes as `blr x2`. BR and BLR are separate
operations; RET, immediate B/BL, ERET and DRPS retain separate decode paths.
Pointer-authenticated BLRAA/BLRAB and zero-modifier variants, reserved fixed
bits, and unallocated neighbors are not accepted as ordinary BLR.

BLR reads Xn into a local target before changing X30, sets X30 to original
PC+4, and installs the saved 64-bit target as PC. Rn=31 reads XZR (zero), never
SP. It does not change NZCV, either SP bank, or unrelated registers. It does
not add a second sequential PC increment. BR was added beside BLR because the
starting checkout had no BR decoder/execution case; the paired implementation
is covered alongside existing B, BL, RET and ERET behavior.

`BLR X30` is explicitly qualified with the original X30 as the target while
the new X30 receives PC+4. Direct tests cover Rn 0, 2, 16, 17, 29, 30 and 31;
PC values 0, 4, nonzero, and page-edge addresses; and a 64-bit target with
nonzero high bits. The CPU checkpoint remains version 3 with its existing
400-byte record; BLR adds no hidden branch state.

Arm specifies BLR as an indirect call with branch type `IND_CALL`. BTI,
pointer-authentication, and Guarded Control Stack enforcement/state are not
implemented or advertised by this CPU profile. The target's `bti c` hint is
handled as an ordinary instruction hint. Reference: [Arm A-profile A64
Architecture Reference Manual, DDI0487](https://developer.arm.com/documentation/ddi0487/latest).

## State, target fetch, and fault boundaries

BLR writes X30 and installs the target PC without reading target memory. The
ordinary next fetch performs alignment checks, Stage-1 translation,
execute-permission checks, and physical access using the existing fetch path.

Focused cases verified:

- Aligned RAM targets execute; a misaligned target `0x202` makes BLR succeed,
  then the next step returns `UnalignedPC` with PC still `0x202`.
- An unmapped MMU-disabled target makes BLR succeed, then the next step returns
  `InvalidFetch` with PC unchanged.
- Stage-1 valid executable targets, EL0 and EL1 mappings, and a page-edge branch
  to the next executable page fetch and execute correctly.
- Unmapped, PXN, and noncanonical virtual targets enter the existing same-EL
  instruction-abort path on the subsequent fetch: ELR/FAR contain the target,
  ESR exception class is `0x21`, and execution enters the EL1h vector. BLR's
  X30 update remains `PC+4`.
- A mapped PL011 Device target accepts the branch. The subsequent normal fetch
  reads through the physical bus and rejects the returned device word as
  `UnallocatedEncoding`; it is not misreported as a page translation fault.
- EL0 BLR stays at EL0 and preserves its PSTATE and both stack banks. EL1 tests
  likewise preserve state.

## Guest call and snapshot replay

The focused production-platform guest calls a real function with BLR X2, adds
2 in the callee, returns through RET X30, resumes in the caller, and reaches a
stable branch. It finishes with X0=42, X3=7, X30=`0x1010`, PC=`0x1014`, and
timer count 8. The pre-BLR CPU record is 400 bytes/version 3. A compatible
independent platform restores the full snapshot and produces the same CPU
serialization, RAM, timer count, and final guest state.

## Authentic Linux result

The AARCH64-21 report preserves the prior frontier evidence: PC
`0x1D23128`, word `0xD63F0040`, previously classified `UnsupportedFeature`,
with 29,335 retired instructions and 29,336 attempted steps. The phase-22
harness did not simulate the instruction or set PC/X30 manually.

Both cold runs captured and retired the authentic instruction with the same
state:

| Field | Captured result |
| --- | --- |
| PC / word | `0x1D23128` / `0xD63F0040` (`blr x2`) |
| EL / PSTATE / NZCV | EL1 / `0x600003C5` / `0x6` |
| X2 before / after | `0x36A28` / `0x36A28` |
| X30 before / after | `0x1D23110` / `0x1D2312C` |
| Target PC | `0x36A28` |
| SP_EL1 before / after | `0x24F6000` / `0x24F6000` |
| SCTLR/TCR/TTBR0/TTBR1/MAIR | all zero (MMU disabled) |
| Timer | `29335` → `29336` |
| RAM / exception / retirement | unchanged / none / one retirement |

The first target instruction was fetched at step 29,336: word
`0xD503245F`, decoded as `bti c`, and retired normally. This confirms the
target was reached through production instruction fetch.

The two 65,536-attempt bounded cold runs were identical, each ending with
53,937 retired instructions, 53,938 attempts, timer 53,937, and final PC
`0x1D2317C`. The new frontier word is `0xD5181000`, decoded by the production
decoder as `msr sctlr_el1, x0`; execution stops with `UnsupportedFeature`
because the requested SCTLR fields extend beyond the current M/WXN profile.
This is the next system-register/memory-profile boundary; it was not changed in
the BLR phase.

The cold run and the independently restored accepted checkpoint reached the
same frontier and final state. The cold trace suffix after the checkpoint's
32-step prefix contains 53,906 records and matches the 53,906-record checkpoint
continuation line-for-line. The normalized suffix SHA-256 is
`9F8D122A41358B0479E9BB4CE01C4BE0B80985DA0EA57F93E59E74EFEB7A5FAE`.
Checkpoint continuation retired 53,905 additional instructions from its
32-retirement boundary, reaching the same total timer count 53,937.

At the frontier, GIC pending/active/enabled counts are `0/0/0`, IRQ is not
asserted, and PL011 output and pending bytes are empty. No Linux console,
scheduler, userspace, or full-boot milestone is claimed.

## Regression and assertion accounting

- Focused `AArch64BranchRegisterTests`: **440 checks, 0 failures**.
- Selected CTest gate: **25/25 passed, 0 failed**, no skipped tests. It consists
  of the 24 AARCH64-21 selected suites plus `AArch64BranchRegisterTests`.
- Historical represented coverage: 303,731 checks. Adding this suite's 440
  gives **304,171 represented checks**; this is additive represented coverage,
  not a count of unique conditions.
- The selected build completed 1,354/1,354 steps. Its log contains 3,102
  warning lines from repeated builds of existing shared sources; the changed
  AArch64 CPU, ISA plugin, Linux harness, and BLR-test translation units emitted
  no warnings.
- `git diff --check` passed.

The build used the fresh Debug/Ninja directory
`E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22`; the older cached
build directory referred to a removed source path. Linux evidence used 65,536
attempt budgets for both cold execution and checkpoint continuation.

Exact configure and runtime commands:

```powershell
cmake -S D:\dev\guideXOSHypervisor_AARCH64 -B E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=C:/mingw64/bin/g++.exe -DCMAKE_MAKE_PROGRAM=C:/mingw64/bin/ninja.exe
cmake --build E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 --target test_efi_memory_map test_ia64_sal test_riscv_decoder test_aarch64_foundation test_aarch64_memory_branch test_aarch64_pc_stack test_aarch64_compiler_stack test_aarch64_exception_levels test_aarch64_mmu test_aarch64_tlb test_aarch64_snapshot test_aarch64_device_snapshot test_aarch64_pl011 test_aarch64_generic_timer test_aarch64_gicv3 test_aarch64_platform test_aarch64_linux_boot test_aarch64_cpu_identification test_aarch64_variable_shift test_aarch64_add_sub_shifted test_aarch64_move_wide test_aarch64_multiply_three_source test_aarch64_conditional_select test_aarch64_branch_register test_aarch64_cache_maintenance --parallel 12
E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22\bin\test_aarch64_linux_boot.exe --frontier-no-snapshot E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-14\Image E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-22\cold-r1-r2 65536
E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22\bin\test_aarch64_linux_boot.exe --resume E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-14\Image E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-16\linux-run-final-r2\snapshots\linux-live.snapshot E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-22\checkpoint-replay-r3 65536
ctest --test-dir E:\CodexArtifacts\guideXOS_Hypervisor\build-aarch64-22 -R "^(EfiMemoryMapTests|IA64SalTests|RiscVDecoderSmokeTest|AArch64FoundationTests|AArch64MemoryBranchTests|AArch64PcStackTests|AArch64CompilerStackTests|AArch64ExceptionLevelTests|AArch64MMUTests|AArch64TLBTests|AArch64SnapshotTests|AArch64DeviceSnapshotTests|AArch64PL011Tests|AArch64GenericTimerTests|AArch64GICv3Tests|AArch64PlatformTests|AArch64LinuxBootTests|AArch64CpuIdentificationTests|AArch64VariableShiftTests|AArch64CacheMaintenanceTests|AArch64AddSubShiftedTests|AArch64MoveWideTests|AArch64MultiplyThreeSourceTests|AArch64ConditionalSelectTests|AArch64BranchRegisterTests)$" --output-on-failure --verbose --parallel 1
git diff --check
```

## Evidence and next phase

Evidence is under
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-22`, including cold
frontiers/traces, checkpoint trace and replay report, exact trace comparison,
the focused/regression logs, build log, input identities, and SHA-256 manifest.
No historical artifact was overwritten and no new full-RAM snapshot was made.

Recommended AARCH64-23 scope: define and qualify the supported guest
`SCTLR_EL1` field profile at the observed `MSR SCTLR_EL1, X0` boundary. Keep
that system-register/memory-profile work separate from BLR and preserve the
current reproducible Linux traces as the baseline.

## Git and phase status

The verified changes were committed locally on `AARCH64`; nothing was pushed.
The architecture-local marker advances to AARCH64-22. The repository-root
IA-64 marker remains untouched. The final commit SHA and worktree status are
recorded in the evidence `source-manifest.txt`.
