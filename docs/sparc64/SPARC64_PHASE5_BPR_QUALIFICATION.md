# SPARC64-5 — BPr qualification

## Baseline and scope

The starting branch was `SPARC64` at `74eb292611b27d9d9129423931eae0d48ebbe443`.
The tracked tree was clean, `652ac18a6eba9e4c64a06217fe57e4ef82f12887` was
an ancestor, and the live SSH ref and local tracking ref both matched HEAD.
The accepted Phase 4 report and `.phase-sparc64` establish
`SPARC64_INTEGER_CONTROL_FLOW_ACCEPTED`. The shared `.phase` is unchanged.
Existing artifacts were retained. New builds and logs are under
`E:/CodexArtifacts/guideXOS_Hypervisor/SPARC64-phase5`.

## Architecture

- [SPARC V9 Architecture Manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf)
  §5.2.1.7, §6.3.4 and Table 13, Appendix A.3 describe BPr, address
  masking and delayed transfers.
- [Official V9 errata](https://sparc.org/errata-for-v9/) item 81 specifies
  bit 28 as zero and recommends illegal-instruction handling when it is one.
  This profile traps for bit 28 set. Reserved rcond values 0 and 4 trap.
- [UltraSPARC-IIi User’s Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf)
  §§12, 14.1.5, 14.1.7 and 14.1.11 describe the V9 instruction set,
  precise traps, 44-bit virtual addressing and address masking.
- [QEMU SPARC translator](https://github.com/qemu/qemu/blob/34e8182053c065e5e99017f798fb79259e26f583/target/sparc/translate.c)
  at revision `34e8182053c065e5e99017f798fb79259e26f583` was inspected for
  split displacement construction, signed comparisons and delayed branches.
  QEMU masks the branch target under AM. V9 §5.2.1.7 permits
  implementation-dependent high target bits. This profile retains the full
  PC/nPC target and masks instruction fetch addresses under AM, consistent
  with the accepted Phase 4 profile. No QEMU guest execution was performed.

Format 2 uses op2=3, annul bit 29, zero bit 28, rcond bits 27:25,
displacement high bits 21:20, prediction bit 19, rs1 bits 18:14 and
displacement low bits 13:0. The concatenated 16-bit word displacement is
sign-extended, scaled by four and added to the current PC. The six predicates
are zero, signed less-or-equal, signed less, nonzero, signed greater and
signed greater-or-equal. All use the full 64-bit source register. ICC and XCC
are unchanged. Prediction is a hint with no architectural state effect.

For incoming nPC `N` and target `T`, a taken branch sets `(PC,nPC)` to
`(N,T)` with either annul value. A not-taken branch sets it to `(N,N+4)`
without annul or `(N+4,N+8)` with annul. The skipped instruction is never
fetched or executed. Reserved encodings deliver TT `0x10` before changing
the continuation. Existing trap entry saves the actual PC/nPC pair.

## Qualification

The production `VirtualMachine::step()` path is exercised by
`SPARC64BPr`. The independent signed comparison oracle uses `int64_t` values
copied from the source bit patterns. The matrix covers 111,744 cases,
including all register numbers and CWP values, global banks, %g0, signed
boundaries, fixed-seed random values, both hints and annul settings, both AM
modes, nonsequential nPC and displacement boundaries. Sampled complete
serialized states verify that only PC/nPC change. Reserved selectors and bit
28 are tested separately. Six independently assembled words verify the
encoding and disassembly at split-field boundaries.

GNU SPARC binutils 2.19.51 assembled the guest and encoding fixtures with
`-Av9` into ELF32 objects. `generate_phase5_fixtures.py` extracts `.text`,
records objdump disassembly and generates SHA-256 hashes. The ELF container
width does not change the V9 instruction words. The source, binaries,
disassembly and hashes are in `test_programs/sparc64`.

| Binary | SHA-256 |
|---|---|
| `phase5_bpr.bin` | `71c13b9498aa65b1fd4f5dda12d1a5b7dd6390620c34bb60765fb738b5242db3` |
| `phase5_bpr_retry.bin` | `79e40da0243a7b3f1bfcafc642ea675f461a6f3de28254f0b581284dcd9a3e20` |
| `phase5_bpr_encodings.bin` | `b625c831febfb1faf001d71e9f64673d7a2d11f290da696095ffecac67d8b73a` |

The guest paths run in two independently initialized VMs and a third VM
restored from serialized plugin state before each step. They cover a loop
that leaves CCR unchanged, positive and negative 64-bit values, a BRNZ
decision that differs from ICC BNE, precise delay-slot ILLTRAP, DONE,
RETRY with a repaired slot, annulled ILLTRAP, and taken and annulled BPr
control-transfer couples with nonsequential nPC. The execution trace records
PC/nPC, CCR, TL, registers and trap frames. The retry fixture’s slot is
repaired by the test harness after RETRY restores the saved pair.

Representative transitions from `phase5.execution-traces.txt` follow.

| Path | Observed transition |
|---|---|
| Loop | Three iterations produce `%g2=6`, with CCR `0xa5` throughout. |
| Signed | BRNZ takes `%g1=0x100000000` while ICC BNE is false. BRLZ takes `%g3=0x8000000000000000`. |
| DONE | `(0x104,0x110)` traps with TPC `0x104` and TNPC `0x110`. DONE resumes at `(0x110,0x114)`. |
| RETRY | `(0x144,0x150)` traps with TPC `0x144` and TNPC `0x150`. RETRY restores the pair. |
| Annul | A false BRZ,a skips ILLTRAP at `0x184` and advances to `(0x188,0x18c)`. |
| Couple | The second BPr advances from incoming `(0x1a4,0x1b0)` to `(0x1b0,0x1b8)`. |

Reproduce fixtures and focused tests from the repository root

~~~powershell
python test_programs/sparc64/generate_phase5_fixtures.py --prefix C:/tools/bin/sparc-elf-
cmake -S . -B <debug-build> -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build <debug-build> --target test_sparc64_minimal_execution
ctest --test-dir <debug-build> -R '^SPARC64' --output-on-failure
cmake -S . -B <release-build> -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -UNDEBUG'
cmake --build <release-build> --target test_sparc64_minimal_execution
ctest --test-dir <release-build> -R '^SPARC64' --output-on-failure
~~~

The SPARC test target undefines NDEBUG and rejects builds with assertions
disabled. For the full optimized regression, configure with
`-DCMAKE_PROJECT_INCLUDE=<absolute-path>/tests/assert_test_sources.cmake`.
This enables assertions in each test source while retaining normal Release
flags in the core. Build the registered CTest targets and `test_isa_plugin`,
then run `ctest --output-on-failure` and the separate plugin executable.
The ELF target requires `ninja -k 0` to continue the remaining build after
its known link failure.

## Regression and gates

| Run | Result |
|---|---|
| Baseline snapshot, focused Debug and Release | 5/5 passed in each configuration |
| Phase 5 focused Debug and optimized Release | 6/6 passed in each configuration |
| Phase 5 full Debug | 15/18 passed. SyscallTests and DebuggerTests failed. ELFValidationTests was link-blocked. |
| Phase 5 full optimized Release | 15/18 passed with test assertions enabled. The same two assertions failed and ELFValidationTests was link-blocked. |
| Separate `test_isa_plugin`, Debug and Release | Both failed at the existing IA-64 NaT serialization assertion, `test_isa_plugin.cpp:1551`. |

The accepted Phase 4 full inventory was 14/17 in Debug and 15/17 in
Release. Its Release shared test assertions were disabled. The Phase 5
Release regression used normal optimized core flags and `-UNDEBUG` on
test sources via `tests/assert_test_sources.cmake`. The SPARC target also
enforces assertions in its own compilation options. The earlier baseline
focused Release used the same assertion-enforced SPARC target.

The shared failures are `test_syscall_dispatcher.cpp:81` and
`test_debugger.cpp:40`. The baseline Phase 4 executables reproduce both
Debug assertions and the separate NaT assertion. ELF linking still reports
unresolved IA-64, profiler and related symbols, including
`ComputeIa64EfiAliasBase`. The ELF test never ran. The additional CTest
entry is SPARC64BPr. No new failure appeared in the focused SPARC tests.

| Gate | Result | Evidence |
|---|---|---|
| Baseline and ancestry | PASS | Clean initial tree, accepted SHA and live SSH ref verified |
| Architecture and encoding | PASS | V9 A.3, erratum 81, IIi manual, pinned QEMU inspection and GNU assembly |
| Predicate and target | PASS | Independent signed oracle, 111,744 cases, split displacement and AM coverage |
| Annul and traps | PASS | Skipped writes and ILLTRAP, precise TPC/TNPC, DONE and RETRY |
| Continuation | PASS | Seven guest paths, 46 steps per VM, serialized restoration at each boundary |
| Regressions | PASS | Both focused suites pass. Shared failures and ELF link block are documented above. |
| Evidence and tracking | PASS | Sources, binaries, hashes, disassembly, traces and phase marker retained |

## Limitations and next milestone

This is a flat-memory, functional CPU qualification. QEMU source was
inspected and the independent GNU assembler supplied instruction words.
No QEMU guest or physical IIi run was performed. Prediction timing, MMU
fault delivery, SAVE/RESTORE, window spill/fill, integer memory access, ASI,
atomics, interrupts, firmware and Linux boot remain deferred. Serialization
covers plugin state and the PC/nPC continuation, without full VM checkpoints.

The next bounded milestone is SPARC64-6 SAVE/RESTORE window rotation and
window-counter accounting, with precise window-trap entry qualification.

## Outcome

**SPARC64_BPR_ACCEPTED**
