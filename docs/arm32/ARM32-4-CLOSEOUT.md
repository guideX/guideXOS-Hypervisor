# ARM32-4 closeout

**Outcome `ARM32_SYSTEM_CONTROL_ACCEPTED_WITH_BASELINE_EXCEPTION`**

The production ARM32 plugin supports bounded CP15 access and configurable exception vectors. The inherited IA-64 NaT assertion remains the sole failure in the selected shared CTest suites. The independently executed downstream outcomes match the authenticated prior record.

## Provenance

The clean starting branch was ARM32 at `eaef27157d3244ec5b68a5041b0c52f2abadc9de`. The implementation commit is `afcf8b3f07869282476f547929c6415ad68c6ca7`. The final documentation and synchronization commits follow it on the same branch. The shared `.phase` is unchanged.

The [contract](ARM32-4-CONTRACT.md) uses Arm DDI 0406C.d, particularly A8, B1, B3 and B4. The [architecture profile](ARCHITECTURE_PROFILE.md) records the implemented state and serialization layout. The single VBAR view is an intentional bounded use of the Security Extensions register definition. Security state, Monitor and Hyp execution remain outside the profile.

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Preservation | PASS | Starting revision and clean tree verified. Prior focused suites and 21/88/31-step QEMU fixtures reproduced. Seven modes, banked registers and exception return retained. |
| B — Architecture | PASS | CP15 selectors, privilege rules, unallocated primary registers, unpredictable accesses and synchronization documented in the contract. |
| C — Decode and execution | PASS | Conditional MRC/MCR fields decoded and qualified. Exact ISB SY and legacy CP15 barriers covered. |
| D — Identification | PASS | Synthetic MIDR and uniprocessor MPIDR qualified. Explicit architectural MIDR aliases covered. No feature ID registers advertised. |
| E — SCTLR | PASS | Fixed bits retained, V mutable, unsupported requests including MMU enable rejected atomically. |
| F — Vectors | PASS | Guest configures VBAR and V, executes low, relocated and high handlers, changes base, and nests exceptions. High vector precedence checked. |
| G — Privilege | PASS | All seven modes, failed conditions, User CP15 denial, unallocated primary exceptions and unpredictable operands checked. |
| H — Snapshots | PASS | GXAR v3 round trips, v1/v2 migration, malformed and truncated input rejection, and continuation at every workload boundary checked. |
| I — Reference | PASS | 41 QEMU instruction steps matched with documented identity differences. High entry is observed on QEMU and the mapped high handler runs in the production VM. |
| J — Integration | PASS | Normal, nested and high-vector workloads complete through the VM. Restored runs match uninterrupted state at each boundary. |
| K — Regression | AUTHENTICATED BASELINE EXCEPTION | Both builds pass all ARM32 suites. Shared ISAPluginTests stops at the inherited IA-64 NaT assertion. All 92 isolated downstream outcomes match the starting revision and ARM32-3 record. |
| L — Closure | PASS | Profile, contract, evidence and ARM32 marker updated. Shared marker and unrelated architecture implementations preserved. SSH result recorded below or in the subsequent synchronization commit. |

## Implemented state

| CP15 selector, opc1/CRn/CRm/opc2 | Behavior |
| --- | --- |
| 0/c0/c0/0 | MIDR, read-only, synthetic 0x000F0000 |
| 0/c0/c0/5 | MPIDR, read-only, zero |
| 0/c0/c0/4,6,7 | Unallocated principal ID aliases of MIDR |
| 0/c1/c0/0 | SCTLR, read/write V at bit 13 |
| 0/c12/c0/0 | VBAR, read/write bits 31:5 |
| 0/c7/c5/4 and 0/c7/c10/4,5 | Legacy ISB, DSB and DMB writes |

SCTLR resets to 0x00C50078. Bits 23, 22, 18, 16, 6, 5, 4 and 3 remain set. Other requested set bits stop execution with a diagnostic. MMU, cache, alignment-control, endian and Thumb exception functionality remain unimplemented. V selects 0xFFFF0000 ahead of VBAR. Otherwise VBAR selects the base, with SVC at +8 and Undefined at +4.

User accesses to CP15 enter Undefined except for the enabled legacy barriers. Unallocated primary c4, c14 and c15 accesses also enter Undefined. Unpredictable read-only writes and R15 operands stop the emulator without changing architectural state. Other unimplemented privileged selectors stop with an unsupported diagnostic. Exception return preserves system control state.

GXAR v3 is 164 bytes, appending little-endian SCTLR and VBAR at offsets 156 and 160. V1 and v2 restore with the deterministic low-vector defaults. Restore validates the complete state before committing it.

## Reference and workloads

The [reference evidence](ARM32-4-reference-evidence.json) records source and binary hashes, disassembly, tool versions, per-step state and identity differences. Clang/LLVM 22.1.8 assembled the fixtures. QEMU 11.0.0 revision `a4bb4b10c9` ran `virt-11.0` with `cortex-a15` and 64 MiB RAM.

The normal workload matches 23 steps, high-vector entry matches 8, and relocated nesting with an unallocated CP15 access matches 10. All visible registers, CPSR, applicable SPSRs, SCTLR and VBAR are compared. In User mode, control values carry forward from the last privileged observation. QEMU reports MIDR 0x414FC0F0 and MPIDR 0x80000000. The corresponding guest registers are compared using the documented synthetic identity mapping.

QEMU virt has no RAM at 0xFFFF0000, so its comparison ends at high-vector entry. The production VM executes an independently assembled high-vector ROM handler and resumes the guest. All three VM workloads produce R7=0x5A. The normal workload finishes with VBAR=0x3000, the nested workload with VBAR=0x2000, and the high workload with SCTLR.V set.

## Builds and regression

| Check | Debug | Release with assertions |
| --- | --- | --- |
| Production and qualification builds | PASS | PASS |
| Foundation | 515 | 515 |
| Banked state | 4,005 | 4,005 |
| Exceptions | 578 | 578 |
| System control | 1,408 | 1,408 |
| Selected CTest suites | 8/9 pass | 8/9 pass |
| Isolated downstream | 83/92 pass | 83/92 pass |
| Downstream differences | 0 | 0 |

The banked count includes additional checks over the enlarged serialized state. The failed CTest assertion is `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` at `tests/test_isa_plugin.cpp:1551`. ARM32-1R1 authenticated this inherited failure at `93eed2369b295eb8b67dd654e667f16be11573de`. The nine isolated failures match the starting revision and prior evidence, including their assertion expressions. Isolated results can differ from execution inside the complete shared suite. See the [shared comparison](ARM32-4-shared-comparison.json).

No C++ build warnings or skipped selected suites were observed. LLVM emitted one expected deprecation warning for the deliberately tested CP15 ISB encoding. The broader repository CTest suite was not run. No QEMU high-vector handler fetch was available on the reference machine.

## Reproduction

Run from the repository root with the established MinGW, Ninja, LLVM and QEMU installations. Repeat the build and CTest commands for `build-arm32-release`.

    cmake --build build-arm32-debug --target ia64emu test_arm32_foundation test_isa_plugin ia64emu_tests test_vm_checkpoint test_riscv_decoder test_riscv_fetch_decode --parallel 4
    ctest --test-dir build-arm32-debug -R "^(BasicTests|ARM32FoundationTests|ARM32BankedTests|ARM32ExceptionTests|ARM32SystemControlTests|ISAPluginTests|VMCheckpointTests|RiscVDecoderSmokeTest|RiscVFetchDecodeTests)$" --output-on-failure
    python tools/arm32_qemu_reference.py --output build-arm32-debug/arm32-4-foundation-reference.json
    python tools/arm32_compare_foundation_trace.py --runner build-arm32-debug/bin/test_arm32_foundation.exe --reference build-arm32-debug/arm32-4-foundation-reference.json
    python tools/arm32_banked_qemu_reference.py --runner build-arm32-debug/bin/test_arm32_foundation.exe --output build-arm32-debug/arm32-4-banked-reference.json
    python tools/arm32_exception_qemu_reference.py --runner build-arm32-debug/bin/test_arm32_foundation.exe --output build-arm32-debug/arm32-4-exception-reference.json
    python tools/arm32_system_control_qemu_reference.py --runner build-arm32-debug/bin/test_arm32_foundation.exe
    python tools/arm32_shared_subtests.py --build build-arm32-debug --baseline eaef27157d3244ec5b68a5041b0c52f2abadc9de --work-name arm32-4-shared-final

Repeat the shared subtest command for Release, then run `python tools/arm32_compare_system_control_shared.py`. The original reference runners were also checked against both builds.

## Next phase

ARM32-5 should define and qualify the next bounded memory and fault-delivery foundation. Establish the memory access contract and architectural abort behavior before claiming translation, cache or operating-system support.

## Git synchronization

Two ordinary SSH push attempts stalled and were interrupted. The SSH agent listed identities. A noninteractive SSH authentication check returned `Permission denied (publickey)`. A bounded retry using the existing configured Git SSH command returned exit 128 with `Permission denied (publickey)` and `fatal: Could not read from remote repository.` A bounded `git ls-remote origin refs/heads/ARM32` returned the same errors. Live remote state could not be verified.

The remote URL, credentials and persistent SSH configuration were unchanged. All implementation and evidence commits remain local. This synchronization record is committed separately.
