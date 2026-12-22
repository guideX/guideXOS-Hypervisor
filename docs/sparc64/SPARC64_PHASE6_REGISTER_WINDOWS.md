# SPARC64-6 — Register windows

## Identity and scope

The starting branch was `SPARC64` at
`ce985fb730ad434ba757c55efc98d210438b2e30`. The tree was clean,
`74eb292` was an ancestor, and the local upstream and live SSH ref both
matched HEAD. The accepted Phase 5 outcome was `SPARC64_BPR_ACCEPTED`.
The shared `.phase` remains unchanged. Historical artifacts remain under
`E:/CodexArtifacts/guideXOS_Hypervisor`. Phase 6 build logs and reference
copies are in its `SPARC64-phase6` directory.

## Architecture and supported instructions

The [SPARC V9 manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf)
defines window state in §§5.2.10 and 6.4, instruction behavior in §6.3.6
and Appendix A.46–A.47, and trap selection and entry in §§7.5–7.6.
The [official errata](https://sparc.org/errata-for-v9/) include the
RESTORED clean-window bound correction (item 4) and reserved encoding
handling (item 77). The [UltraSPARC-IIi manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf)
§14.2.1 specifies eight windows and three-bit CWP and counter fields,
including implicit updates. WSTATE has two three-bit fields.

| Instruction | Support |
|---|---|
| SAVE, RESTORE | Format 3 register and signed simm13, non-CC |
| SAVED, RESTORED | Privileged function 0 and 1, including TL 0 |
| RDPR, WRPR | CWP, CANSAVE, CANRESTORE, CLEANWIN, OTHERWIN, WSTATE; existing trap registers retained |
| RETRY, DONE | Existing trap return path, including nonsequential PC/nPC |

The pinned [QEMU window helpers](https://github.com/qemu/qemu/blob/34e8182053c065e5e99017f798fb79259e26f583/target/sparc/win_helper.c)
were inspected for trap priority, vector selection and completion
accounting. Its internal CWP numbering runs in the opposite direction.
The [translator](https://github.com/qemu/qemu/blob/34e8182053c065e5e99017f798fb79259e26f583/target/sparc/translate.c)
was also inspected. QEMU guest execution was not performed.

## State and transitions

The physical file stores eight sets of locals and eight sets of outputs.
Inputs of window W alias outputs of (W−1) mod 8. Global banks are separate
and %g0 reads as zero. SAVE increments CWP and RESTORE decrements it,
modulo eight. Operands are read before rotation, and the sum is written
in the new window using unsigned 64-bit arithmetic. CCR is unchanged.

Consistent accounting requires CANSAVE + CANRESTORE + OTHERWIN = 6
and CLEANWIN ≥ CANRESTORE. Each implemented counter is three bits.
The simulator's deterministic reset and old-format migration choose
CANSAVE=6, CANRESTORE=0, CLEANWIN=7, OTHERWIN=0 and WSTATE=0.
This is a usable initial software state, with all physical registers
zeroed. Privileged writes mask unimplemented bits and use XOR operands.
Individual writes may temporarily break the invariant while software
reconfigures the registers. Software must restore consistency before
executing window allocation or restoration. The emulator diagnoses
inconsistent accounting at SAVE/RESTORE without changing state.
SAVED and RESTORED use three-bit implicit counter updates, including
wraparound for inconsistent software state. Hardware does not trap merely
because these completion instructions are used outside a handler.

SAVE first checks CANSAVE=0 for spill, then CLEANWIN=CANRESTORE
for clean-window entry. RESTORE checks CANRESTORE=0 for fill.
Successful SAVE transfers one count from CANSAVE to CANRESTORE.
Successful RESTORE transfers one in the opposite direction.
SAVED increments CANSAVE and decrements OTHERWIN when nonzero,
otherwise CANRESTORE. RESTORED increments CANRESTORE, increments
CLEANWIN only below seven, and decrements OTHERWIN when nonzero,
otherwise CANSAVE.

Trap entry saves the interrupted CWP in TSTATE before selecting the handler
window. Spill selects (CWP+CANSAVE+2) mod 8, fill selects (CWP−1)
mod 8, and clean selects (CWP+1) mod 8. The clean TT is 0x24.
Spill and fill start at 0x80 and 0xc0 respectively. Nonzero OTHERWIN
sets bit 5 and selects WSTATE.OTHER; otherwise WSTATE.NORMAL is used.
The selected three bits occupy TT[4:2]. The common trap path saves
TPC/TNPC, advances TL and selects alternate globals. The vector uses
TBA, the nested-table bit and TT shifted left five. TL4 to TL5 retains
the existing RED entry behavior. RETRY restores the saved CWP and
PC/nPC pair while keeping the handler's accounting changes.

## Guest evidence

The assembled image `test_programs/sparc64/phase6_windows.bin` has SHA-256
`a41b806440f0d5f462792f024995e5657c899f3e98d9426d02f7234e9b3b90a3`.
GNU SPARC binutils 2.19.51.20090520 assembled the source with `-Av9`.
The source, disassembly, hash and generation script are retained alongside
the image. Each scenario runs in two independent VMs. One VM also restores
the other VM's plugin state at every instruction boundary.

The nested call starts at 0x100. CALL at 0x104 links the caller's
output window, SAVE at 0x118 exposes its outputs as inputs, and the
inner CALL/SAVE at 0x120/0x134 creates another window. The inner
adds four, the outer adds three and the caller adds one, producing 20.
Both returns execute RESTORE in the JMPL delay slot.

The recorded transitions are in
`test_programs/sparc64/phase6.execution-traces.txt`. All scenarios
start with CCR 0xa5, zeroed registers and the reset accounting above,
except for these initial values.

| Scenario | PC | Initial changes | Expected result |
|---|---|---|---|
| 0 | 0x100 | None | Nested calls return 20, CWP 0 |
| 1 | 0x200 | None | Seventh SAVE spills, retries, then completes |
| 2 | 0x300 | None | Seventh RESTORE fills, retries, then completes |
| 3 | 0x400 | CLEANWIN 0, window 1 locals and outputs dirty | Handler cleans window 1, retry writes 9 |
| 4 | 0x500 | CANSAVE 0, CANRESTORE 6 | Delay-slot spill retries with TNPC 0x50c |
| 5 | 0x400 | CANSAVE 0, CANRESTORE 4, OTHERWIN 2 | Other spill retries |
| 6 | 0x318 | CANSAVE 4, CANRESTORE 0, OTHERWIN 2 | Other fill retries |
| 7 | 0x600 | CWP 7, local 0 = 0x77 | Wraps to 0, returns to 7 with sum 21 |

The image also exercises normal and other spill/fill accounting, clean
entry and guest cleaning, and a SAVE in a CALL delay slot. Handlers execute
SAVED or RESTORED and RETRY. The clean handler clears the new locals and
outputs and increments CLEANWIN. The faulting instruction does not retire.
The tests include a nested spill, repeated unresolved RETRY, annulled
window instructions, all WSTATE selectors and CWP values, TL5 RED entry,
and migration from serialized versions 1 and 2.

These handlers qualify entry and accounting. They perform no memory-backed
spill or fill. General loads and stores, stack memory, ASI, atomics, MMU,
interrupts, firmware, Linux boot and complete RED continuation remain deferred.
Plugin-state version 3 adds a packed window-control word and preserves the
physical file. Versions 1 and 2 migrate with the deterministic defaults above.
Full VM checkpoint support is unqualified.

## Qualification and reproduction

The operand matrix executes 589,824 instructions through `VirtualMachine::step()`,
covering all register triples, all CWP values and four simm13 boundaries.
It compares complete serialized state against an independently calculated
transition. A further 2,048 trap cases cover both WSTATE fields and
other-window selection. The fixed-seed test runs 8,192 cases.

~~~powershell
python test_programs/sparc64/generate_phase6_fixtures.py --prefix <sparc-tool-prefix>
cmake -S . -B <debug-build> -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build <debug-build> --target test_sparc64_minimal_execution
ctest --test-dir <debug-build> -R '^SPARC64' --output-on-failure
cmake -S . -B <release-build> -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PROJECT_INCLUDE=$PWD/tests/assert_test_sources.cmake"
cmake --build <release-build> --target test_sparc64_minimal_execution
ctest --test-dir <release-build> -R '^SPARC64' --output-on-failure
~~~

The SPARC test target keeps assertions enabled in both configurations.
The Release regression also enables assertions in shared test sources
through `tests/assert_test_sources.cmake`.

## Regression and acceptance

| Run | Result |
|---|---|
| Retained Phase 5 Debug and Release focused executables | 6/6 passed in each |
| Phase 6 Debug and optimized Release focused tests | 7/7 passed in each |
| Phase 6 full Debug and Release CTest | 16/19 passed in each |
| Separate `test_isa_plugin`, Debug and Release | Both fail at the existing IA-64 NaT assertion |

The full runs retain the existing `test_syscall_dispatcher.cpp:81` and
`test_debugger.cpp:40` assertions. ELFValidationTests is not run because
its target fails to link, including unresolved `ComputeIa64EfiAliasBase`
and profiler symbols. The separate NaT failure is at
`test_isa_plugin.cpp:1551`. These failures were documented and reproduced
in Phase 5. No new focused failures were observed.

| Gate | Result | Evidence |
|---|---|---|
| G0 | PASS | Clean baseline, matching live SSH ref and preserved shared phase |
| G1 | PASS | Six retained Phase 5 tests pass in both configurations |
| G2 | PASS | Counter bounds, invariant and fixed-seed cases |
| G3 | PASS | SAVE operand matrix and guest execution |
| G4 | PASS | RESTORE operand matrix and guest execution |
| G5 | PASS | Eight CWP values, overlap and wraparound |
| G6 | PASS | Window RDPR/WRPR, XOR, masks and privilege tests |
| G7 | PASS | SAVED/RESTORED normal and other paths, width boundaries |
| G8 | PASS | Precise spill entry, vector matrix and guest retry |
| G9 | PASS | Precise fill entry, vector matrix and guest retry |
| G10 | PASS | Guest clean handler clears locals and outputs |
| G11 | PASS | Handler CWP and saved CWP, nested and RED entry |
| G12 | PASS | Nested CALL/SAVE and JMPL/RESTORE returns produce 20 |
| G13 | PASS | Guest completion and RETRY, repeated unresolved faults |
| G14 | PASS | Return and CALL delay slots, nonsequential retry and annul |
| G15 | PASS | Plugin-state migration and continuation at every fixture step |
| G16 | PASS | Two independent VMs agree at every step |
| G17 | PASS | Debug and optimized assertion-enabled Release focused suites |
| G18 | PARTIAL | Existing shared assertion failures and ELF link block remain |
| G19 | PASS | Report, fixtures, phase marker and Git closeout |

**Outcome — SPARC64_REGISTER_WINDOWS_ACCEPTED**

The next bounded milestone is SPARC64-7. Memory-backed window spilling and
filling remain unimplemented until guest loads and stores are available.

## Git closeout

The implementation and qualification commit is
`9d9e1ddd2bf2ab10f6f6dc5b2bd45bacecc5e2f7`. The final closeout commit
containing this report and the phase marker is identified by
`git log -1 --format=%H` on the published branch. The implementation
was published by a normal SSH push, and the live ref was verified at
`9d9e1ddd2bf2ab10f6f6dc5b2bd45bacecc5e2f7`. Synchronization uses the
existing TortoiseGitPlink identity without changing credentials.
