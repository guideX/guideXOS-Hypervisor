# SPARC8-5 — Long guest streams and cross-feature integration

## Outcome and repository identity

**Outcome B — `SPARC8_LONG_STREAM_INTEGRATION_PARTIAL`.** The SPARC8 workloads, deterministic replay, and required QEMU comparisons passed. Broader Debug/Release CTest runs have unrelated failures, and the default all-target build is blocked by the optional RISC-V minimal execution target. The phase marker therefore remains on SPARC8-5.

- Repository: `guideXOS_Hypervisor`
- Branch: `SPARC8`
- Starting commit: `e3c6cbba13390d30b5ad60d20d692deef8bed127`
- Starting branch relationship: local `SPARC8` was two commits ahead of `origin/SPARC8`
- Starting worktree: clean
- Starting marker: SPARC8-4 complete, SPARC8-5 expected, `SPARC8_ICC_AND_INTEGER_BRANCHES_ACCEPTED`
- Accepted predecessor report: [SPARC8-4 ICC and integer branches](SPARC8_PHASE4_ICC_AND_INTEGER_BRANCHES.md)
- Ending repository revision: the commit that contains this report; its SHA is recorded in the final closure response and Git history
- Ending worktree and SSH synchronization: recorded in the final closure response

The shared phase marker remains unchanged until the final outcome is selected. No other architecture marker is part of this work.

## Baseline and test accounting

The accepted SPARC8-4 focused suite reported 69,844 checks and zero failures in both Debug and Release. Its checked-in `tests/sparc8_phase4_cases.h` had a malformed final token in the starting commit: the last function ended with a literal backslash followed by the letter `n`, making a fresh compile fail. The old pre-existing binaries still produced the recorded 69,844-check results. This phase removes the stray characters so fresh builds compile the accepted tests.

Before the full builds could replace them, the existing Debug/Release `test_vm_checkpoint.exe` and `test_isa_plugin.exe` files were copied under the ignored `build-mingw/sparc8-phase5-baseline` directory. Both checkpoint copies passed. The baseline plugin Debug copy exited 3 at the known IA-64 NaT assertion in `tests/test_isa_plugin.cpp:1551`; the Release copy exceeded a 30-second guard while running IA-64 EFI image tests. SPARC8-3/4 history also records this plugin assertion and a much longer Release stall. These are baseline observations; final rebuilt runtime results are reported separately below.

The SPARC8-5 focused harness adds 266 checks. The final focused count is 70,110 checks and zero failures in Debug and Release. The focused tests cover accepted SPARC8-1 through SPARC8-4 behavior plus the new workloads below.

| Configuration | SPARC focused suite | Default all-target build | CTest | `test_vm_checkpoint` | `test_isa_plugin` runtime |
| --- | ---: | --- | --- | --- | --- |
| Debug | 70,110 passed, 0 failed | Blocked by optional `test_riscv_minimal_execution` | 11 passed, 2 failed | Passed | Failed at baseline NaT assertion |
| Release | 70,110 passed, 0 failed | Blocked by optional `test_riscv_minimal_execution` | 12 passed, 1 failed | Passed | Exceeded 30-second guard |

Failure attribution uses the starting Phase 4 report as historical evidence. A test not run is not counted as a pass or called inherited without a reproduced baseline.

Focused runs use these commands:

```powershell
cmake --build build-mingw/sparc8-phase4-debug --target test_sparc8_phase1 -j 4
build-mingw/sparc8-phase4-debug/bin/test_sparc8_phase1.exe
cmake --build build-mingw/sparc8-phase4-release --target test_sparc8_phase1 -j 4
build-mingw/sparc8-phase4-release/bin/test_sparc8_phase1.exe
```

The registered test suites were run with `ctest --test-dir build-mingw/sparc8-phase4-debug --output-on-failure --timeout 300` and the equivalent `sparc8-phase4-release` command. The direct checkpoint and plugin executables were also run in both build directories.

## Workloads and instruction inventory

All four guest binaries are assembled SPARC V8 programs, linked at `0x1000`, and run by the production VM/plugin. The harness installs the image and initial architectural state. Guest instructions perform all qualified arithmetic, memory access, control flow, privileged-state changes, spills, fills, and trap returns.

### Mixed arithmetic and Bicc stream

`sparc8_phase5_mixed.bin` is a bounded four-iteration backward loop followed by forward branch paths. It uses `ADDcc`, `SUBcc`, `ANDcc`, `ANDNcc`, `ORcc`, `ORNcc`, `XORcc`, `XNORcc`, and signed/unsigned Bicc conditions. It covers signed and unsigned comparisons, carry/borrow and overflow ICC, logical ICC, `%g0`, register aliases, signed immediate operands, taken and not-taken branches, executed slots, and annulled slots. A taken backward branch checkpoint is captured between the branch and its delay instruction at `PC=0x1018,nPC=0x100c`.

The guest finishes at `PC=0x110c,nPC=0x1110`; final selected state is `PSR=0x004000a0`, `%g1=4`, `%g2=0`, `%g3=6`, `%g4=0xffffffff`, `%g5=0x33`, `%g6=0xffffffff`, and `%g7=3`. The later branch cases leave `%o0=0`, `%o1=0x61`, `%o2=1`, and `%o3=0`, proving the not-taken annul, taken conditional, and `BA,a` slot outcomes.

### Window, word-memory, and privileged-state stream

`sparc8_phase5_windows.bin` passes a caller `%o0` value into a callee `%i0`, stores through multiple windows, loads values in later windows, and restores the original window. The six words at `0x8000..0x8017` are, in order, `12345678`, `12345678`, `55667788`, `12345678`, `12345678`, `55667788` (hex).

The stream observes `PSR`, `WIM`, `TBR`, and `Y` with `RDPSR`, `RDWIM`, `RDTBR`, and `RDY`. It performs `WRY`, `WRWIM`, `WRTBR`, and `WRPSR`, with the required instruction gaps before reading or using changed fields. It finishes at `PC=0x111c,nPC=0x1120`, `CWP=0`, `PSR=0xa0`, `WIM=0`, `TBR=0x2000`, and `Y=0x13572468`.

### Repeated guest-managed window recovery

`sparc8_phase5_recovery.bin` starts at `PC=0x1500,nPC=0x1504`, deliberately overflows two windows and underflows two windows, and returns through guest `JMPL`/`RETT` sequences. The first overflow enters vector `0x2050` with `CWP=7`; the trap window saves the faulting `PC/nPC=0x1500/0x1504`. The final main-stream checkpoint is `PC=0x1544,nPC=0x1548`, `CWP=1`, `WIM=4`, and `TBR=0x2060`. The guest arithmetic/branch results are `%g1=2`, `%g2=1`, and `%g3=1`.

The guest spill/fill frame for each window uses 64 bytes at `0x8000 + CWP*64`: locals `%l0..%l7` occupy offsets `0..28`, and inputs `%i0..%i7` occupy offsets `32..60`. Initial locals/inputs use `0x51000000 | (CWP << 12) | register_number`, except `%i6/%o6` stack aliases, which point to the next window's frame. The harness pre-seeds the saved stack frames for windows 0 and 1 to model older windows that were already spilled; it does not copy window values in response to traps. Overflow handlers store both register groups with guest `ST`; underflow handlers restore them with guest `LD`. WIM changes rotate through the available circular-window masks; invalid windows are cleared during handler work, then the guest installs the next mask before retrying the faulting instruction. Both wraparound directions are exercised.

### Word boundary and fault classes

`sparc8_phase5_bounds.bin` runs in a 16 KiB production VM. An aligned access to `0x3ffc`, the final in-bounds word, succeeds. An access to `0x3fff` raises alignment trap `0x07` at vector `0x2070`. An aligned load from `0x4000` raises data-access trap `0x09` at vector `0x2090` in the production VM.

## Fixture provenance and reference tools

| Tool | Verified version |
| --- | --- |
| GNU BCC SPARC assembler/linker/objcopy/objdump | BCC 2.3.0, GNU Binutils 2.42 |
| QEMU LEON3 | 11.0.0 (`v11.0.0-12122-ga4bb4b10c9`) |
| MinGW GCC | 15.2.0 |
| CMake | 4.3.1 |
| Ninja | 1.13.2 |
| Python | 3.12.10 |

Each fixture was built with the corresponding BCC tools using this sequence (substitute the fixture stem):

```powershell
sparc-gaisler-elf-as.exe -Av8 -32 tests/fixtures/sparc8_phase5_mixed.S -o build-mingw/sparc8-phase4-tools/sparc8_phase5_mixed.o
sparc-gaisler-elf-ld.exe -m elf32_sparc -e _start -Ttext=0x1000 -o build-mingw/sparc8-phase4-tools/sparc8_phase5_mixed.elf build-mingw/sparc8-phase4-tools/sparc8_phase5_mixed.o
sparc-gaisler-elf-objcopy.exe -O binary -j .text build-mingw/sparc8-phase4-tools/sparc8_phase5_mixed.elf tests/fixtures/sparc8_phase5_mixed.bin
sparc-gaisler-elf-objdump.exe -d build-mingw/sparc8-phase4-tools/sparc8_phase5_mixed.elf
```

The same command sequence was run on the `windows`, `recovery`, and `bounds` sources. The resulting binaries match the checked-in fixtures byte-for-byte.

| Fixture | Binary size | SHA-256 |
| --- | ---: | --- |
| `sparc8_phase5_mixed.bin` | 272 | `BBE27F3F784E5282CB2820AF09E948074B55749F996E7215C96D2B1F9D7E2134` |
| `sparc8_phase5_windows.bin` | 288 | `FD6D91CF3ECD2FE810054047484CA4D23A2A18BF5BB775C4B1804CDF80DDEE9D` |
| `sparc8_phase5_recovery.bin` | 5,280 | `ECEFF1CFA9955E116AB4A17EF842CF833C6A912541B04C35CEA3247FCB8AF380` |
| `sparc8_phase5_bounds.bin` | 4,252 | `3115A1E27FD81880A8EF0442D4A5753881B09A3AC2B35930C1309CFEF37BE8A2` |

Selected bytes from GNU objdump (addresses and bytes are big-endian SPARC instruction words):

| Fixture / address | Bytes | Disassembly |
| --- | --- | --- |
| mixed `0x1000` | `82 10 20 00` | `or %g0,0,%g1` (`clr %g1` alias) |
| mixed `0x1014` | `12 bf ff fe` | backward `bne 0x100c` |
| mixed `0x1018` | `86 80 e0 01` | `addcc %g3,1,%g3` delay instruction |
| windows `0x1000` | `05 04 8d 15` | `sethi %hi(0x12345678),%g2` |
| windows `0x1004` | `84 10 a2 78` | `or %g2,0x278,%g2` |
| recovery `0x1500` | `81 e0 00 00` | `save %g0,%g0,%g0` |
| recovery `0x2050` | `81 c1 e0 00` | vector jump through `%g7` |
| recovery `0x2060` | `81 c1 a0 00` | vector jump through `%g6` |
| bounds `0x1000` | `c4 00 40 00` | `ld [%g1],%g2` |
| bounds `0x1004` | `c4 20 40 00` | `st %g2,[%g1]` |

Initial architectural state for the production runs:

| Workload | Initial state |
| --- | --- |
| Mixed | 64 KiB zeroed memory with image at `0x1000`; `PC/nPC=0x1000/0x1004`, `PSR=0xa0`, `WIM=0`, `TBR=0x2000`, `Y=0`, `CWP=0`, all GPRs zero. |
| Windows | Same CPU/memory setup, with `%g1=0x8000` for the guest data area. |
| Recovery | 64 KiB memory with image at `0x1000`; `PC/nPC=0x1500/0x1504`, `PSR=0xa0`, `WIM=0x80`, `TBR=0x2000`, `%g6=0x2400`, `%g7=0x2200`, `%g1..%g3=0`. Window locals/inputs are seeded per-window, and output stack pointers are `0x8000 + CWP*64`. |
| Bounds | 16 KiB memory with image at `0x1000` and `0x12345678` at `0x3ffc`; `PC/nPC=0x1000/0x1004`, `PSR=0xa0`, `WIM=0`, `TBR=0x2000`. `%g1` is tested at `0x3ffc`, `0x3fff`, and `0x4000`. |

The first mixed instruction at `0x1000` is `or %g0,0,%g1`; its backward `BNE` is at `0x1014`, and the checkpoint at `0x1018` is in that branch's `ADDcc` delay instruction. The windows stream builds `0x12345678` with `SETHI`/`OR`, then stores the value. The recovery vectors jump to guest handlers at `0x2200` and `0x2400`. The bounds stream starts with its assembled aligned `LD`. Full fixture instruction bytes and aliases were inspected in GNU objdump output; QEMU comparisons below exercise the assembled encodings.

## Snapshot and isolation evidence

The mixed workload snapshot is captured between the branch and delay instruction at `PC=0x1018,nPC=0x100c`. Continuing to `0x110c`, restoring the complete VM snapshot, and continuing again produces byte-identical serialized SPARC CPU state and all 64 KiB of guest memory.

The recovery snapshot is captured on entry to the first guest overflow vector at `PC=0x2050`, before the guest spill instructions run. Restoring and continuing reproduces all later handler instructions, traps, register state, and all 64 KiB of memory exactly. The trace harness emits every retired production step, including PC/nPC, PSR, WIM, TBR, Y, all visible registers, and the 512-byte recovery data area.

Each workload is also run in two independent `VirtualMachine` instances. The completed serialized CPU states and relevant memory match between instances; no shared mutable plugin state was observed.

## Independent QEMU comparisons

QEMU runs use `leon3_generic`, CPU `LEON3`, and QEMU 11.0.0. `tools/sparc8_compare_phase5_qemu.py` compares production traces through QEMU's GDB remote stub. Register comparisons include PC/nPC, masked PSR/ICC, WIM, TBR, Y, visible integer registers, and guest memory where applicable.

The Phase 5 comparisons were run with these commands (the fixture ELF is assembled with the Binutils commands above):

```powershell
$qemu = "C:\Program Files\qemu\qemu-system-sparc.exe"
$production = "build-mingw/sparc8-phase4-debug/bin/test_sparc8_phase1.exe"
foreach ($scenario in @("mixed", "windows", "recovery", "bounds")) {
    python tools/sparc8_compare_phase5_qemu.py --qemu $qemu --elf "build-mingw/sparc8-phase4-tools/sparc8_phase5_$scenario.elf" --production $production --scenario $scenario
}
```

The Phase 4 regression command was:

```powershell
python tools/sparc8_compare_phase4_qemu.py --qemu "C:\Program Files\qemu\qemu-system-sparc.exe" --elf build-mingw/sparc8-phase4-tools/icc_branches.elf --fault-elf build-mingw/sparc8-phase4-tools/icc_delay_faults.elf --production build-mingw/sparc8-phase4-debug/bin/test_sparc8_phase1.exe
```

| Workload | Direct QEMU evidence |
| --- | --- |
| Mixed arithmetic and Bicc | 63 checkpoints matched |
| Windows, memory, and privileged state | 71 checkpoints matched; guest words match. QEMU's `RDPSR` result may include implementation/version bits, so the architecturally defined PSR bits are compared. |
| Repeated recovery | 165 checkpoints matched, including all four trap entries, CPU/window state, and 512 bytes of guest RAM |
| Bounds | Final in-bounds word and misaligned trap `0x07` matched. Aligned out-of-range observation is reported separately below. |
| Accepted Phase 4 regressions | 594 cases / 963 checkpoints matched (80 CC, 880 branch/delay, 3 delay-fault checkpoints) |
| Accepted Phase 3 recovery regression | 26 scenarios / 119 checkpoints matched |

For the aligned out-of-range `LD` from `0x4000`, QEMU advanced to `PC=0x1004,nPC=0x1008`, left `TBR=0x2000`, and saved `PC/nPC=0/0`. The production VM independently enters vector `0x2090` for trap `0x09`. This is a known emulator difference and is excluded from matched fault results. The separate misaligned access comparison matches trap `0x07`.

GNU objdump spells the BA encoding as `b` or `b,a`, while the production decoder uses canonical `ba` names. The encodings match. For the windows comparison, the guest's `RDPSR` values include QEMU's implementation/version byte; comparison masks this byte and checks the architectural PSR/ICC fields. Recovery translates stack pointers between production guest addresses and QEMU's physical RAM base (`0x40000000`) before comparing memory and restored registers. After that address mapping, all 165 per-step checkpoints match directly.

## Gate matrix

| Gate | Status | Evidence / remaining item |
| --- | --- | --- |
| A — Preserve accepted phases and close test gaps | Partial | Focused SPARC suites pass at 70,110 checks each. Checkpoint tests pass. Plugin failure matches the saved baseline Debug assertion; Release exceeds the 30-second guard. CTest failures are listed below. |
| B — Mixed arithmetic and branch workloads | Pass | Independently assembled loop, logical/arithmetic ICC branches, signed/unsigned conditions, annul cases, delay checkpoint, two-VM isolation, and 63 QEMU checkpoints. |
| C — Memory across windows and traps | Pass | Multi-window stores/loads, caller/callee overlap, guest spills/fills, in-bounds word, alignment, 71 windows checkpoints, and separately recorded boundary difference. |
| D — Nested and repeated window recovery | Pass | Two overflows, two underflows, guest spill/fill handlers, circular WIM changes, wraparound, retry, JMPL/RETT, snapshot replay, and 165 QEMU checkpoints. |
| E — Privileged state and control-flow interactions | Pass across the combined workloads | RD/WR state operations with instruction gaps, trap entry, arithmetic/branches after recovery, and RETT delay-slot flow; Phase 4 delay-slot fault/annul tests retained. |
| F — Production execution and deterministic replay | Pass | Four assembled fixtures; full VM snapshot continuation and two independent VM instances. |
| G — Independent references | Pass within documented limits | Binutils 2.42 assembly/disassembly; Phase 3/4 regressions; all 299 mixed/windows/recovery QEMU checkpoints; matched bounds word and alignment fault. The aligned out-of-range case remains separate. |
| H — Regression and build qualification | Partial | Relevant targets and all registered CTest targets built. Default all-target build is blocked by the unrelated RISC-V minimal execution target. CTest has two Debug failures and one Release failure. |

### Broader regression results

The full registered CTest suite had these results:

| Configuration | Passed | Failed | Failed tests |
| --- | ---: | ---: | --- |
| Debug | 11/13 | 2 | `SyscallTests`: `dispatcher.IsSyscallInstruction(syscallBreak)` assertion at `tests/test_syscall_dispatcher.cpp:81`; `DebuggerTests`: `controlFlow.currentSlot == 1` assertion at `tests/test_debugger.cpp:40`. |
| Release | 12/13 | 1 | `DebuggerTests`: `[FAIL] debugger feature tests: No active CPU`. |

These CTest failures are recorded as failures; no starting-commit reproduction was available to attribute them to the baseline. The SPARC Phase 3 regression was reassembled with Binutils 2.42 and rerun against the final Debug production executable: all 26 scenarios and 119 checkpoints matched.

The direct `test_isa_plugin` Debug runtime exits 3 at the same `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` assertion in `tests/test_isa_plugin.cpp:1551` as the preserved pre-build binary. The Release runtime exceeded the 30-second guard in both the preserved pre-build binary and the rebuilt binary while running IA-64 EFI image tests. SPARC8-3/4 history also records the Debug assertion and a longer Release stall. The direct `test_vm_checkpoint` runtime passed in both configurations, in addition to the CTest checkpoint pass.

The default all-target build in both configurations stops at `test_riscv_minimal_execution`: the CMake target links only `src/decoder/riscv_decoder.cpp`, so the linker reports `undefined reference to WinMain`. This target is not registered with CTest. The present RISC-V test source is outside this phase's scope and was not altered. The registered test targets, production emulator, SPARC suite, checkpoint target, and plugin target were built explicitly. The local ignored build-cache setting now places `-lws2_32` after objects; the project CMake source lists for `test_watchpoint` and `test_elf_validation` were corrected to include `${ALL_SOURCES}` so those broader targets link their dependencies.

Qualification status categories:

- **Passed:** both focused SPARC suites, both checkpoint tests, 11/13 Debug CTest tests, 12/13 Release CTest tests, phase 3/4 reference regressions, and all matched SPARC8-5 QEMU checkpoints.
- **Failed:** Debug `SyscallTests`, Debug `DebuggerTests`, Release `DebuggerTests`, and Debug `test_isa_plugin` at the reproduced baseline assertion.
- **Blocked:** default all-target Debug/Release builds at the non-CTest RISC-V minimal target; Release `test_isa_plugin` did not finish within its 30-second execution guard.
- **Skipped:** none of the registered CTest tests.
- **Unrun:** the `test_riscv_minimal_execution` runtime, because its target does not link an executable.

## Remaining limitations

- QEMU LEON3 does not reproduce the production VM's aligned out-of-range data-access trap `0x09`; the mismatch is recorded separately from matched trap behavior.
- QEMU's PSR read can expose implementation/version bits not compared as architectural state.
- The default all-target build remains blocked by `test_riscv_minimal_execution`; that target is outside the registered CTest suite.
- Debug CTest `SyscallTests` and `DebuggerTests`, and Release `DebuggerTests`, failed as recorded above. The SPARC CTest passed in both configurations.
- `test_isa_plugin` Debug reproduces its saved baseline NaT assertion; Release exceeded the explicit 30-second run guard.
- No byte, halfword, doubleword, alternate-space, or additional instruction families were added or qualified.

## Proposed SPARC8-6 scope

Use SPARC8-6 to set broader compatibility limits from the accumulated program-level evidence. Prioritize the remaining memory and trap-boundary cases and broader regression stability. Keep new instruction families out of scope until a separate phase defines them.

## Closure

**Outcome B — `SPARC8_LONG_STREAM_INTEGRATION_PARTIAL`.** The four SPARC workloads execute correctly through the production VM, repeated guest-managed recovery matches QEMU, and snapshot continuation is deterministic. Broader CTest failures and the unrelated default-build target remain open. `.phase-sparc8` keeps `last_completed=SPARC8-4`, `next_expected=SPARC8-5`, and records the partial outcome; SPARC8-6 is not marked complete or started. The final commit SHA, worktree status, and ordinary SSH result are reported in the closure response.
