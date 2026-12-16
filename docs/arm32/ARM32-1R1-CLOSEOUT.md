# ARM32-1R1 closeout — baseline regression attribution

## Primary outcome

**`ARM32_FOUNDATION_ACCEPTED_WITH_BASELINE_EXCEPTION`**

The ARM32-1 foundation passed focused Debug and Release qualification and matched the independent QEMU reference. The IA-64 `ISAPluginTests` NaT assertion failure was reproduced with identical behavior at the authentic pre-ARM32 baseline and current candidate. No ARM32-introduced shared regression was found. This is baseline-relative acceptance; it does not mean the full shared regression suite is clean.

## Repository and baseline provenance

| Item | Evidence |
| --- | --- |
| Repository | `D:\dev\guideXOSHypervisor_ARM32` |
| Branch / expected branch | `ARM32` / `ARM32` |
| Candidate HEAD before R1 changes | `dea5719b674f6bf57e66be2939fc5b9ea6b0486a` (expected HEAD) |
| Pre-ARM32 baseline | `93eed2369b295eb8b67dd654e667f16be11573de` |
| Prior ARM32 implementation commit | `3dbb6136ceb4051ae9c8098e73b0baf4716010f4` |
| Preflight worktree | Clean; no user changes or local commits were discarded |
| Cached tracking state at preflight | `ARM32` matched cached `origin/ARM32`; live remote state requires SSH and could not be verified (see Git status below) |

The baseline was built from a detached worktree at `C:\Users\guideX\.codex\worktrees\arm32-1r1\guideXOSHypervisor_ARM32`. Its Debug and Release build directories were separate from the candidate's `build-arm32-debug` and `build-arm32-release` directories.

Compiler/build environment: MinGW-w64 GCC 15.2.0, CMake 4.3.1, Ninja 1.13.2, C++20. The exact assertion-enabled Release flags and baseline commands are recorded in the [IA-64 regression handoff](ARM32-1R1-IA64-REGRESSION-HANDOFF.md).

## Regression reproduction matrix

| Revision | Debug | Release with assertions | Attribution |
| --- | --- | --- | --- |
| Baseline `93eed2369b295eb8b67dd654e667f16be11573de` | Build 0; test exit 3; fails at `tests/test_isa_plugin.cpp:1551` | Build 0; test exit 3; same expression and behavior | Independently reproduced baseline failure |
| Candidate `dea5719b674f6bf57e66be2939fc5b9ea6b0486a` | Build 0; test exit 3; same expression and behavior | Build 0; test exit 3; same expression and behavior | No new regression |

Failing expression:

```cpp
assert(state2.getCPUState().GetGRNaTPhysical(NUM_GENERAL_REGISTERS));
```

The test sets the physical GR value to `0xB016` and its NaT bit true. The GR value survives restoration; its NaT bit is observed false. `IA64ISAState::serialize` omits NaT metadata, and `CPUState::SetGRPhysical` clears the bit during deserialization. The baseline-to-candidate diff changes no IA-64 production serialization, NaT representation, common state interface, or test code. The candidate adds ARM32 plugin registration and test/build configuration only.

**Failure classification: independently reproduced inherited baseline defect.** The detailed source analysis, reproduction commands, and maintenance recommendation are in the [handoff report](ARM32-1R1-IA64-REGRESSION-HANDOFF.md).

## ARM32 qualification

| Check | Debug | Release |
| --- | --- | --- |
| `test_arm32_foundation` | Exit 0; 515 checks, 0 failures | Exit 0; 515 checks, 0 failures |
| Selected CTest set | 5/6 passed; only `ISAPluginTests` failed | 5/6 passed; only `ISAPluginTests` failed |

The six selected CTest suites were `BasicTests`, `ARM32FoundationTests`, `ISAPluginTests`, `VMCheckpointTests`, `RiscVDecoderSmokeTest`, and `RiscVFetchDecodeTests`. In each configuration, the two ARM32-relevant gates passed: the foundation test and deterministic continuation coverage within it. `ISAPluginTests` failed with the baseline-matched assertion. This count reports the actual failure and does not describe all six as passing.

| Selected CTest suite | Debug | Release |
| --- | --- | --- |
| `BasicTests` | Pass | Pass |
| `ARM32FoundationTests` | Pass | Pass |
| `ISAPluginTests` | Fail — inherited NaT assertion | Fail — inherited NaT assertion |
| `VMCheckpointTests` | Pass | Pass |
| `RiscVDecoderSmokeTest` | Pass | Pass |
| `RiscVFetchDecodeTests` | Pass | Pass |

The existing 515 checks cover ARM32 state and serialization, checked little-endian instruction fetch and invalid addresses, supported and unsupported encodings, condition execution including a failed condition, immediate rotation, arithmetic/logical flags, register results and PC progression, production plugin execution, and deterministic serialize/restore continuation.

## Independent reference

The reference runner was repeated using the checked 21-instruction A32 fixture, Clang 22.1.8, LLVM `llvm-objdump` 22.1.8, and QEMU `v11.0.0-12122-ga4bb4b10c9` (`virt-11.0`, `cortex-a15`). The runner assembled the fixture independently and single-stepped QEMU. All 21 steps matched every one of the 16 expected register values and CPSR snapshot. The script checks the complete register array and CPSR after each instruction, including condition-passed/failed cases and flag results.

## Acceptance gates

| Gate | Status | Evidence |
| --- | --- | --- |
| A — Repository and baseline provenance | Pass | Expected branch and candidate HEAD; clean preflight; baseline pinned and checked out separately |
| B — Authentic baseline reproduction | Pass | Baseline `ISAPluginTests` built and failed identically in assertion-enabled Debug and Release |
| C — Candidate reproduction and attribution | Pass | Candidate fails identically; source diff shows no IA-64 serialization or NaT changes |
| D — ARM32 focused regression qualification | Pass | 515/515 checks pass in Debug and Release |
| E — Independent reference agreement | Pass | QEMU matched all 21 complete register/CPSR snapshots |
| F — Deterministic continuation | Pass | Existing serialize/restore continuation checks pass in both ARM32 configurations |
| G — No newly introduced shared regression | Pass with baseline exception | Five of six selected CTest suites pass in each configuration; the sole failure is independently reproduced at baseline and recorded above |
| H — Documentation and repository preservation | Pass | Handoff and R1 closeout added; ARM32 phase marker updated; shared `.phase` preserved; no IA-64 production behavior changed |

## Limitations and next phase

The shared `ISAPluginTests` suite remains red due to the inherited NaT serialization defect. It is not skipped, disabled, or weakened. This acceptance is baseline-relative, not a claim that all shared tests pass. ARM32 remains limited to the ARMv7-A A32 data-processing subset in fixed SVC mode; it does not add branches, load/store, Thumb, banked registers/SPSRs, exception delivery, CP15/MMU, or Linux boot.

Recommend **ARM32-2** next, beginning with banked mode registers and SPSRs, architectural exception state and vectors, then CP15/MMU translation and fault delivery. Keep the IA-64 NaT format repair as a separate shared Hypervisor Main maintenance item using the handoff coverage.

## Git and phase status

The configured remote remains SSH `git@github.com:guideX/guideXOS-Hypervisor.git`. SSH agent identities were present, but `ssh -T -o BatchMode=yes -o ConnectTimeout=10 git@github.com` returned `Permission denied (publickey)` (exit 255). The bounded ordinary push, `git -c core.sshCommand='ssh -o BatchMode=yes -o ConnectTimeout=10' push origin ARM32`, also returned `Permission denied (publickey)` (Git exit 128); no remote update occurred. Therefore no live remote ref was verified. At closeout, local `ARM32` is clean and two commits ahead, zero behind, relative to the cached `origin/ARM32` tracking ref. That count is cached information, not live remote verification. No HTTPS fallback, force push, history rewrite, or authentication change was used.

`.phase-arm32` records ARM32-1 complete, the baseline exception, and ARM32-2 next. The shared `.phase` marker was not modified.

