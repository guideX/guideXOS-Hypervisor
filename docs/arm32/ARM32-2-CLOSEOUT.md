# ARM32-2 closeout

## Outcome

**ARM32_BANKED_STATE_ACCEPTED_WITH_BASELINE_EXCEPTION**

The ARMv7-A A32 subset now supports seven processor modes, physical register banking, five SPSRs, and the documented MRS/MSR forms. The production VM executes the independently assembled fixture. The inherited IA-64 NaT serialization assertion still prevents the complete shared ISA suite from finishing.

## Qualification

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Repository and profile | Pass | ARM32 branch at b100620 on entry, clean worktree, commits 96945bf and b100620 present. Cached origin/ARM32 was two commits behind. Arm DDI 0406C and the feature boundaries are recorded in the [profile](ARCHITECTURE_PROFILE.md). |
| B — Processor modes | Pass | All seven encodings, privilege, invalid encodings and all 49 source/destination pairs tested. User-mode MSR cannot change mode. |
| C — Register banking | Pass | Distinct physical-bank sentinels, aliases and round trips tested. Production fixture observes bank changes. |
| D — CPSR and SPSRs | Pass | Five independent saved statuses, field masks, A/I/F, NZCVQ, GE and preservation tested. No implicit CPSR save on mode change. |
| E — Status instructions | Pass | Register and immediate MSR, MRS, conditions, privilege, invalid operands and unsupported states qualified. |
| F — Production execution | Pass | Registered ARM32 plugin executes both fixtures through VirtualMachine::step(). |
| G — Independent reference | Pass | Clang/LLVM 22.1.8 and QEMU 11.0.0, virt-11.0, cortex-a15. All 88 banked fixture steps match visible registers and CPSR. Ten SPSR reads are checked through guest MRS. All 21 original fixture steps also match. |
| H — Serialization | Pass | GXAR v2 preserves all physical banks and SPSRs. V1 migration, malformed input, atomic failure and production continuation from each mode pass. |
| I — Builds and regressions | Pass with baseline exception | Debug and assertion-enabled Release builds pass. Each runs 515 foundation checks and 3,949 focused checks with zero failures. Five of six selected shared CTest suites pass. ISAPluginTests stops at the inherited NaT assertion. |
| J — Documentation and preservation | Pass | Evidence and commands recorded. Shared .phase unchanged. ARM32 phase marker advances to ARM32-3. |

## Reference evidence

The [banked reference evidence](ARM32-2-reference-evidence.json) contains the assembled bytes, independent disassembly, initial state, each step and final state. Source and checked bytes are in [the fixture](../../tests/fixtures/arm32/a32_banked_fixture.S) and its adjacent binary. The reference compares visible registers and CPSR after each instruction. Guest mode changes expose inactive banks, and MRS exposes initialized SPSRs. Initial inactive QEMU SPSRs are not compared before fixture initialization.

The original 21-instruction fixture and its source remain unchanged. The original QEMU runner was rerun, then its snapshots were compared directly with production VM traces in Debug and Release. The 515 foundation checks retain their count. Checks for the old fixed SVC mode and v1 output were updated for the new state format. V1 input migration has separate coverage.

## Shared regression attribution

Both configurations ran BasicTests, ARM32FoundationTests, ISAPluginTests, VMCheckpointTests, RiscVDecoderSmokeTest and RiscVFetchDecodeTests. The additional ARM32BankedTests suite passed in both. ISAPluginTests aborts at the NaT assertion in tests/test_isa_plugin.cpp:1551. Its later tests are not reached in that run.

For additional coverage, 92 unchanged downstream test functions were executed independently against ARM32-1 at b100620 and the candidate in each configuration. In each configuration 83 passed and nine failed identically on both revisions. These isolated failures can depend on execution context. The comparison establishes matching independent outcomes, including assertion expressions, and does not establish that the complete suite passes. The [per-test comparison](ARM32-2-shared-comparison.json) records the results. Shared production objects were reused where the sources match b100620. The baseline ARM32 and registry objects were rebuilt from that revision.

No IA-64 production code or assertions were changed.

## Reproduction

From the repository root with the established MinGW, Ninja, LLVM and QEMU installations, run the following for each build configuration.

    cmake --build build-arm32-debug --target ia64emu ia64emu_tests test_arm32_foundation test_isa_plugin test_vm_checkpoint test_riscv_decoder test_riscv_fetch_decode --parallel 4
    ctest --test-dir build-arm32-debug -R '^(BasicTests|ARM32FoundationTests|ARM32BankedTests|ISAPluginTests|VMCheckpointTests|RiscVDecoderSmokeTest|RiscVFetchDecodeTests)$' --output-on-failure
    build-arm32-debug/bin/test_arm32_foundation.exe
    build-arm32-debug/bin/test_arm32_foundation.exe --banked
    python tools/arm32_shared_subtests.py --build build-arm32-debug

Repeat with build-arm32-release. Release test targets use -UNDEBUG with the MinGW compiler.

    python tools/arm32_qemu_reference.py --output build-arm32-debug/arm32-1-reference-rerun.json
    python tools/arm32_compare_foundation_trace.py --runner build-arm32-debug/bin/test_arm32_foundation.exe --reference build-arm32-debug/arm32-1-reference-rerun.json
    python tools/arm32_banked_qemu_reference.py --runner build-arm32-release/bin/test_arm32_foundation.exe

## State and limitations

GXAR v2 stores the shared and banked registers, PC, CPSR and all SPSRs. V1 input migrates the SVC-visible state and initializes absent banks deterministically. Unsupported versions, invalid modes, malformed lengths and invalid status contents fail atomically. The [profile](ARCHITECTURE_PROFILE.md) specifies the layout and supported status fields.

Mode changes preserve inactive banks. They do not perform exception entry or return. Unsupported instruction-set states and big-endian requests are rejected. Architectural unpredictable cases have explicit emulator failure behavior. Monitor, Hyp, CP15, MMU, interrupt delivery, vector dispatch, Thumb and Linux boot remain outside this phase.

## ARM32-3 recommendation

Implement architectural exception entry and return against the existing banks and SPSRs, with explicit vector and saved-status semantics. Qualify each defined transition against an independent reference before adding interrupt delivery. Keep the current A32 and extension boundaries explicit.

## Repository and synchronization

The starting commit was b1006207cb1b133469c20a50fc20559cfe166095 on ARM32. The implementation and this closeout are committed together. The final commit SHA and SSH synchronization result are reported with the final engineering report.

The implementation commit is 566a2dd4b87424904615fd2f00253ccf27357d41. A normal SSH push to origin/ARM32 returned exit 128 with "Permission denied (publickey)". A bounded SSH ls-remote returned the same error. The cached tracking ref remained three commits behind the implementation commit. Live remote state could not be verified. No HTTPS fallback, force push, history rewrite or authentication configuration change was used. This synchronization record is committed separately.
