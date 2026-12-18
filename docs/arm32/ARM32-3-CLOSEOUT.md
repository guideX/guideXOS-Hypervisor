# ARM32-3 closeout

## Outcome

**ARM32_EXCEPTION_LIFECYCLE_ACCEPTED_WITH_BASELINE_EXCEPTION**

The production ARM32 VM executes A32 SVC and UDF, fetches the guest vector code, and restores the interrupted context with MOVS PC, LR. The inherited IA-64 NaT assertion still fails in the shared suite.

## Repository and architectural profile

The starting revision was `be98ca7b2e87b69b7ed8eb43e21e407b5319591d` on ARM32. The worktree was clean and the cached origin/ARM32 was four commits behind. The shared .phase file and unrelated architecture implementations were left unchanged.

The implementation follows Arm DDI 0406C.d, A8.8.229 and A8.8.248 for SVC and UDF, B1.9 for exception entry, A8.8.105 and B9.3.20 for MOVS PC, LR, and A2 for BranchWritePC. The [architecture profile](ARCHITECTURE_PROFILE.md) specifies the fixed configuration.

SVC selects Supervisor mode and vector 0x08. UDF selects Undefined mode and vector 0x04. Both save the original CPSR in the destination SPSR, write the next instruction address to the destination LR and set I. The fixed profile uses A32, little endian and low vectors. The other modeled status fields remain unchanged.

MOVS PC, LR snapshots the current bank's LR and SPSR, validates the saved status, restores CPSR and aligns the return address for ARM state. User and System modes have no SPSR. Unsupported states fail before architectural changes. A failed vector fetch remains a fetch error. Unsupported instructions retain their diagnostics.

Cross-mode nesting uses separate SVC and UND banks. Same-mode entry overwrites the existing LR and SPSR. Guest software must save those values explicitly before nesting into the same mode.

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Provenance | Pass | Expected branch and starting SHA, clean preflight, Arm manual and fixed A32 profile |
| B — Entry | Pass | Both classes from all seven modes, independent physical-bank sentinels and status checks |
| C — SVC | Pass | Guest SVC, MRS, arithmetic, aligned return and resumed execution |
| D — UDF | Pass | Guest UDF, MRS, arithmetic, return and resumed execution |
| E — Vectors | Pass | Actual guest fetch at 0x04 and 0x08, checked failure without recursive delivery |
| F — Return | Pass | Active SPSR and LR, status restoration, ARM PC alignment and rejection without SPSR |
| G — Nesting | Pass | SVC → UND → SVC → User and same-mode SVC overwrite |
| H — Reference | Pass | QEMU Cortex-A15, 31 exception-fixture steps, 21 foundation steps and 88 banked steps |
| I — Serialization | Pass | GXAR v2 and v1 migration preserved, replay from every lifecycle boundary |
| J — Regression | Pass with baseline exception | Both builds pass ARM32 qualification. Shared ISAPluginTests retains the inherited NaT failure |
| K — Preservation | Pass | Profile, evidence and ARM32 phase marker updated, shared marker and unrelated code preserved |

## Independent reference

[Reference evidence](ARM32-3-reference-evidence.json) records the assembly paths, machine bytes, disassembly, tool versions, configuration, initial state and each observed boundary. LLVM independently assembles each checked fixture. QEMU runs virt-11.0 with cortex-a15 and 64 MiB, with the fixture loaded at address zero. The guest starts at 0x1000 with CPSR 0x1D3 and R6 0x10. Other visible registers start at zero. The first guest instruction selects User mode.

SVC matches 8 steps, UDF 7, nested 13 and same-mode 3. Each boundary compares all 16 visible registers and CPSR. An independently assembled MRS reads the active SPSR after each applicable boundary. The observer uses scratch RAM and restores R12 and PC before the next fixture step. Initial reset SPSR is excluded because its value is implementation-defined. Inactive banks are observed when selected and are also checked directly in focused tests. The evidence labels exception entry and return separately from ordinary instructions.

The SVC fixture deliberately adds three to LR before returning to verify the ARM-state alignment rule against QEMU. The same-mode fixture stops after the second SVC, where the original SVC bank has been overwritten.

## Builds and regression

| Check | Debug | Release with assertions |
| --- | --- | --- |
| Production ia64emu and qualification targets | Pass | Pass |
| Foundation | 515 / 515 | 515 / 515 |
| Banked state | 3,949 / 3,949 | 3,949 / 3,949 |
| Exceptions | 578 / 578 | 578 / 578 |
| Selected shared suites | 5 / 6 | 5 / 6 |
| ISAPluginTests | Inherited NaT assertion | Same assertion |

The failing expression is `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` at `tests/test_isa_plugin.cpp:1551`. Its authentic baseline reproduction is documented in [ARM32-1R1](ARM32-1R1-IA64-REGRESSION-HANDOFF.md). No assertions or IA-64 code were changed.

The 92 downstream test functions are run independently against the starting revision and candidate in both configurations. Each configuration has 83 passes and nine identical isolated failures. The [shared comparison](ARM32-3-shared-comparison.json) also checks the earlier ARM32-2 candidate outcomes, normalizing the source path printed by assertions. Isolated failures can depend on execution context. The complete shared suite still stops at the NaT assertion.

## Serialization and limits

GXAR v2 remains 156 bytes. Its existing physical registers, CPSR and five SPSRs contain all persistent exception state. V1 migration is unchanged. Fresh production VMs restore architectural state and replay each remaining instruction against identical fixture memory, comparing serialized states at every boundary. This qualifies architectural continuation with equivalent memory and does not establish a complete VM or device checkpoint.

High vectors, programmable VBAR, CP15, Thumb, Security and Virtualization Extensions, asynchronous interrupts, abort delivery, MMU, general branches and load/store families remain outside this profile.

## Reproduction

Run these commands from the repository root with the established MinGW, LLVM and QEMU installations. Repeat the build and test commands for Release.

    cmake --build build-arm32-debug --target ia64emu test_arm32_foundation test_isa_plugin ia64emu_tests test_vm_checkpoint test_riscv_decoder test_riscv_fetch_decode --parallel 4
    ctest --test-dir build-arm32-debug -R "^(BasicTests|ARM32FoundationTests|ARM32BankedTests|ARM32ExceptionTests|ISAPluginTests|VMCheckpointTests|RiscVDecoderSmokeTest|RiscVFetchDecodeTests)$" --output-on-failure
    build-arm32-debug/bin/test_arm32_foundation.exe --exceptions
    python tools/arm32_exception_qemu_reference.py --runner build-arm32-debug/bin/test_arm32_foundation.exe
    python tools/arm32_compare_foundation_trace.py --runner build-arm32-debug/bin/test_arm32_foundation.exe --reference build-arm32-debug/arm32-1-reference-rerun.json
    python tools/arm32_banked_qemu_reference.py --runner build-arm32-debug/bin/test_arm32_foundation.exe --output build-arm32-debug/arm32-2-reference-rerun.json
    python tools/arm32_shared_subtests.py --build build-arm32-debug --baseline be98ca7 --work-name arm32-3-shared-final
    python tools/arm32_compare_shared_results.py

The foundation reference can be regenerated with `python tools/arm32_qemu_reference.py --output build-arm32-debug/arm32-1-reference-rerun.json`. The shared comparison tool requires both configuration results.

## Next phase

Recommend ARM32-4 for a bounded system-control and vector configuration design. Begin with the CP15 controls needed to select supported vector bases and execution-state policy. Preserve the fixed-profile behavior and qualify changes against the reference before adding translation or fault delivery.

## Git and synchronization

The implementation commit is `fab875765f4c9ee1d27307a52654d86aed865ab8` and the reference-observation commit is `2668d85f5f68104bbb7dacdbc0b61e89b77e2545`. A bounded ordinary SSH push and a bounded SSH ls-remote both returned exit 128 with `Permission denied (publickey)`. No live remote ref was verified. At that point the clean local branch was six commits ahead of the cached origin/ARM32 tracking ref. This synchronization record is committed separately.

The remote remains SSH. No authentication configuration, history or remote URL was changed.
