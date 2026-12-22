# ARM32-5R1 qualification recovery

**ARM32_MEMORY_FAULTS_ACCEPTED_WITH_BASELINE_EXCEPTION**

## Repository and changes

The clean starting revision was `9a051b86e857bd212c5835d5cef73ca8315b81af` on `ARM32`. The historical starting revision was `5f359504b4d399442c933f3e9817ea4a110d9f03`. Implementation `6ad02fe` and the committed BIC correction `ccfc2b3` were present. The prior closeout recorded partial qualification. Its original results remain below the current closeout and in Git history.

The recovery implementation and tests are in `1d34f0ac39cb1cc64b47d5c328b5c3a9096e14ec`. The shared `.phase` was unchanged. The ARM32 marker advanced after the qualification results were available.

The release blocker was `E3C00002`, `BIC r0, r0, #2`, used to clear SCTLR.A. The correction decoded opcode 0xE and computed `Rn & ~operand`. The bounded decoder now excludes PC sources for BIC. Tests cover rotated immediates and carry, unshifted registers, aliasing, conditions, S-bit flags, PC and shifted forms, and neighboring encodings. LLVM independently assembled the 12-step BIC fixture. QEMU matched all 12 steps. Earlier decoder precedence is unchanged.

The memory audit also reproduced a mapped-device rejection falling through to flat RAM. Three focused checks failed before the fix. Device reads and writes now report rejection to the caller when the device owns the range. The ARM32 path classifies this as a backing failure. The underlying RAM remains unchanged. This shared backing fix was included in both downstream comparisons.

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A | PASS | Branch, HEAD and clean initial tree verified. Existing commits and artifacts preserved. |
| B | PASS | Exact Release instruction, immediate rotation, flags, conditions, aliases and decoder exclusions tested. Independent BIC fixture matched 12 QEMU steps. |
| C | PASS | Byte, halfword and word transfers, address calculation, indexing, writeback and PC-relative reads tested. Fetch and data access are classified separately. |
| D | PASS | SCTLR.A alignment faults and bounded normal-backing unaligned transfers tested. QEMU differences are described below. |
| E | PASS | Data Abort entry, write status, fault address and suppressed writeback tested. Rejected writes preserve memory. |
| F | PASS | Explicit external Prefetch Abort and data abort tested through the production decoder. Host backing failures do not generate guest faults. |
| G | PASS | DFSR, DFAR, IFSR and IFAR access, status masks and preservation tested. QEMU observes data fault registers and unchanged instruction fault registers. |
| H | PASS | ABT LR, SPSR, CPSR, low, relocated and high vectors, nested entry and exception return tested. Same-mode nesting overwrites the active bank. |
| I | PASS | GXAR v4, v1/v2/v3 migration, malformed and truncated input, transactional restore and continuation tested. Format unchanged. |
| J | PASS | Fresh QEMU comparisons in both configurations. Two memory accesses require documented reference adjustments. High-vector handler execution is covered by the VM. |
| K | PASS | Production memory and BIC workloads completed. Memory workload checks every restored boundary and device contents. |
| L | PASS | Debug and assertion-enabled Release builds and all five ARM32 suites passed. The selected shared suite retains the authenticated NaT failure. |
| M | authenticated baseline exception | Both configurations matched all 92 prior isolated outcomes. 83 passed and nine failed identically. |
| N | PASS | Local evidence and phase closure recorded. Normal SSH push and remote query returned public-key denial. Local commits retained. |

## Memory and snapshots

The bounded profile supports single LDR/STR, byte and halfword forms with immediate or unshifted register offsets. Writeback occurs after successful access. A synchronous fault preserves the base and destination. Address arithmetic wraps at 32 bits and transfers crossing the top of the address space are unsupported. Device writes require atomic-write opt-in. Providers must leave memory unchanged on failure. The MMU remains disabled.

Data Abort saves CPSR to SPSR_abt, writes LR_abt as the faulting instruction address plus eight, sets A and I, and dispatches to vector +0x10. Prefetch Abort uses the faulting instruction address plus four for LR and vector +0x0c. Synchronous external aborts require an explicit provider signal. Ordinary allocation and backing failures stop execution. The VM separately verifies external aborts and high-vector execution where the reference platform cannot supply those cases.

GXAR v4 is 180 bytes with fault registers at offsets 164â€“179. V1, v2 and v3 migrate with zero fault registers. Tests cover modified control state, every truncated v4 length, invalid status, abort entry, handler execution, return and nested abort continuation. The memory workload restores both architectural state and backing memory at every instruction boundary.

## Independent reference results

LLVM 22.1.8 assembled the fixtures. QEMU 11.0.0 revision `a4bb4b10c9` ran `virt-11.0`, `cortex-a15`, with 64 MiB RAM. Debug and Release produced identical reference observations. The [reference evidence](ARM32-5-reference-evidence.json) includes disassembly, hashes, versions, commands and boundary states.

| Fixture | Steps | Result |
| --- | ---: | --- |
| Foundation | 21 | matched |
| Banked state | 88 | matched, including ten guest SPSR reads |
| Exceptions | 31 | matched across SVC, UDF and nesting |
| System control | 41 | matched across 23 normal, 8 high-entry and 10 relocated/nested steps |
| Memory and faults | 40 | 38 matched directly, two adjusted as described below |
| BIC | 12 | matched |

The memory reference observed aborts at boundaries 18 and 31 for unaligned loads with A clear. ARM DDI 0406C.d B3.2 and B3.12.4 describe Strongly-Ordered data attributes with stage 1 disabled and alignment checking. Cortex-A15 faults in this configuration. The VM models its bounded flat backing as normal memory. The reference runner verifies the QEMU abort entry and fault registers, reads the actual backing bytes, then explicitly restores the prior mode and fault registers, loads the destination and advances PC. The VM independently tests the unaligned word and halfword results. The adjusted steps are not direct QEMU matches. QEMU high-vector comparison ends at entry because `virt` has no RAM at the high vector. The production VM executes the mapped handler and return. Synthetic identity registers are mapped explicitly in the comparisons.

The production memory workload ends with R7 `0x5A`, DFSR `1`, DFAR `0x40001001`, and bytes `5a0000005a005a00` at `0x40001000`. It executes the abort handler, returns and continues. The BIC workload ends with R0 `0xFB` and R7 `0x5A`.

## Builds and regression results

| Check | Debug | Release |
| --- | ---: | ---: |
| Foundation | 515 | 515 |
| Banked state | 4,117 | 4,117 |
| Exceptions | 578 | 578 |
| System control | 1,423 | 1,423 |
| Memory and faults | 348 | 348 |
| ARM32 checks passed | 6,981 | 6,981 |
| Selected CTest suites | 9/10 | 9/10 |
| Isolated downstream passed | 83/92 | 83/92 |
| Isolated differences | 0 | 0 |

Release tests use `-UNDEBUG` after `-DNDEBUG`. Both builds used CMake 4.3.1, Ninja 1.13.2 and MinGW GCC 15.2.0. The selected CTest failure is the inherited IA-64 `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` assertion at `tests/test_isa_plugin.cpp:1551`. All nine isolated failures match the authenticated `eaef27157d3244ec5b68a5041b0c52f2abadc9de` baseline and ARM32-4 evidence. See the [shared comparison](ARM32-5-shared-comparison.json). No selected tests were skipped. The broader CTest suite was not run.

The clean build attempts emitted repeated existing compiler warnings. Raw warning-line counts across the recorded builds are given in the closeout. LLVM reports one expected deprecated CP15 barrier warning per reference run. The recorded build attempts emitted 861 Debug and 792 Release compiler warning lines, including repeated diagnostics across targets and rebuilds. An additional, unselected ELF validation target failed to link in the first Debug build due to missing `ComputeIa64EfiAliasBase` and IA-64 symbols. The established qualification targets then built successfully. No unrelated architecture implementation was changed.

## Reproduction and synchronization

Configure separate Ninja Debug and Release build directories with MinGW. Build `ia64emu`, `test_arm32_foundation`, `test_isa_plugin`, `ia64emu_tests`, `test_vm_checkpoint`, `test_riscv_decoder` and `test_riscv_fetch_decode`. Run `python tools/arm32_qualification_recovery.py --build <build> --output-dir <new-directory> --shared` for each configuration. Bundle references with `tools/arm32_recovery_reference_bundle.py` and compare shared results with `tools/arm32_recovery_shared_compare.py`. The reference bundle records the actual commands and fixture hashes.

The ordinary SSH push and `ls-remote` returned exit 128 with `git@github.com: Permission denied (publickey)` and `fatal: Could not read from remote repository.` The existing SSH agent was available. No credentials, remote URL or persistent SSH settings were changed. Live remote state could not be verified. Local commits are retained.

## ARM32-6 scope

Implement a bounded translation and permission model next. Define translation regimes, page-table formats, access permissions, fault classification and maintenance behavior before enabling the MMU. Preserve the existing flat mode and abort contracts.
