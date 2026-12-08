# SPARC64 Phase 1 — Architecture and Execution Foundation

**Date:** 2026-12-08

**Outcome:** `SPARC64_FOUNDATION_PARTIAL`

**Worktree:** `D:\dev\guideXOSHypervisor_SPARC64`, branch `SPARC64`

## Assessment

The starting branch had no SPARC64 implementation, SPARC tests, SPARC documentation, or SPARC phase marker. It did have a generic ISA plugin interface, but it was wired to IA-64 state and timing in several shared paths. This phase adds a small SPARC V9 plugin and qualifies a deterministic integer fixture through `VirtualMachine::step()`.

The qualified profile executes `NOP`/`SETHI`, `ADD`, `SUB`, `AND`, `OR`, `XOR`, `SLLX`, `SRLX`, and `SRAX`. It has 64-bit integer registers, hardwired `%g0`, an eight-window register mapping, an 8-bit CCR, and sequential PC/nPC progression. It does not boot firmware or an operating system. The source branch and VM are still IA-64-oriented; generic MMU, debugger, snapshot, and panic inspection paths remain incomplete for SPARC.

## Repository identity and preservation

At discovery, `HEAD` was `93eed2369b295eb8b67dd654e667f16be11573de`; branch `SPARC64` tracked `origin/SPARC64` with zero ahead/behind commits. `origin` was `git@github.com:guideX/guideXOS-Hypervisor.git`. The initial worktree was clean and no SPARC-specific commits were found in the branch history. The shared `.phase` file recorded `IA64-POST-MADT-6`; it was not changed.

The expected checkout existed on host `LEON2_RDT`. No alternate checkout or remote branch discovery was needed, and no work was performed on `main`. The former `D:\dev\guideXOS_Hypervisor\.codex_tmp` path was absent; recovered files under `E:\CodexArtifacts\guideXOS_Hypervisor` were inspected and left intact. Drive `E:` had about 5.4 TB free. New reference copies, test logs, and isolated builds were placed outside the source tree under `E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-*`. No guest disk, kernel image, firmware image, checkpoint, or trace was overwritten or deleted.

The artifact scan found Linux 3.2.78 source with `arch/sparc` sources, but no built SPARC64 `vmlinux`, kernel configuration tied to such a binary, SPARC boot ISO, SPARC firmware, or SPARC execution trace. Other recovered IA-64, RISC-V, and MIPS artifacts remain unrelated to SPARC boot qualification.

## Host and tools

- Windows host: `LEON2_RDT`; development checkout is on `D:`. `E:` had ample free space for isolated outputs.
- GNU C++/MinGW 15.2.0, CMake 4.3.1, Ninja 1.13.2, Git 2.56.1, Python 3.12.10.
- WSL Ubuntu 24.04 was available, but neither it nor Windows had a SPARC cross-assembler/compiler or QEMU `sparc64` system emulator installed.
- No SPARC-capable `objdump` was present. Capstone Python 6.0.0-alpha11 was installed under the external reference-artifact directory solely to independently disassemble the fixture; it is not a project dependency.
- The project CMake name remains `IA64Emulator`; before this phase it defined no SPARC target.

## Architectural reference and platform scope

The primary ISA reference used was SPARC International’s **SPARC V9 Architecture Manual**, publication `SAV09R1459912`, revision R1.4.5 (1999), plus the official V9 errata page checked on 2026-12-08. The relevant material is the instruction formats, Appendix E opcode maps (Tables 31–33), and §5.1.1.3 on overlapping register windows. Local reference copies and opcode-map renders are in `E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-references-93eed23`.

Reference artifact SHA-256: `SPARCV9.pdf` = `72CD5534F2C5826CEA3AFA5A1B778EA289A0A7E3386F4F2CF0C3169714740D62`; captured errata page = `C2D33AB85D021B42739EBFC28116A09F95468FC0679ACEDE24FD26ED57ADD760`.

- [SPARC International specifications and V9 manual](https://sparc.org/technical-documents/specifications/)
- [SPARC V9 errata](https://sparc.org/errata-for-v9/)
- [QEMU SPARC64 system emulation](https://www.qemu.org/docs/master/system/target-sparc64.html)
- [Linux SPARC documentation](https://docs.kernel.org/arch/sparc/index.html)
- [Capstone architecture support](https://www.capstone-engine.org/arch)

The repository had not selected a SPARC platform. SPARC V9 is the ISA; `sun4u` and `sun4v` are different platform models and are not interchangeable. For future Linux boot work, target **sun4u with an UltraSPARC IIi-compatible machine profile** first: QEMU documents `sun4u` as the mature SPARC64 model that can run Linux and BSD guests, while `sun4v` remains less complete. QEMU was unavailable here, so this is a documented recommendation, not differential execution evidence. Firmware and boot-device behavior will need to match that platform.

## Implementation inventory

| Area | Starting SPARC64 state | Result of this phase |
|---|---|---|
| CPU state and register access | Not implemented; only IA-64 `CPUState` existed | SPARC state with 64-bit registers, `%g0`, CWP, 8-bit CCR, PC/nPC; generic VM register access now delegates through optional ISA methods |
| Register windows | Not implemented | Eight-window globals/locals/outs mapping with overlapping in-registers; direct CWP mapping is tested |
| Fetch and decode | Not implemented | Four-byte instruction fetch with explicit big-endian assembly; initial format and opcode subset; reserved and valid-but-unsupported distinction |
| Integer execution | Not implemented | `SETHI`/`NOP`, `ADD`, `SUB`, `AND`, `OR`, `XOR`, `SLLX`, `SRLX`, `SRAX` |
| PC and nPC | Not implemented | Successful sequential instruction retires `PC <- old nPC`, `nPC <- old nPC + 4` |
| Condition codes | Not implemented | Full 8-bit CCR storage and serialization; current non-cc instructions preserve it; cc-setting instructions remain unsupported |
| Memory and byte order | Generic host-endian helpers only | Instruction bytes are decoded explicitly as big-endian. No SPARC data load/store or address translation is implemented |
| Privileged registers, traps, interrupts, MMU, ASIs | Not implemented | Not implemented |
| Atomics and floating point | Not implemented | Not implemented |
| Machine/platform initialization and firmware | IA-64-oriented | No SPARC platform, firmware interface, or boot path |
| ELF, debugger, disassembler, snapshots | Generic/IA-64 paths | Plugin has a narrow disassembler and versioned state serialization; VM ELF loading, debugger inspection, and full checkpoint restore remain IA-64-oriented |

The VM now exposes `getISAPluginForCPU()` for architecture-specific inspection. Generic `readGR`/`writeGR` calls are routed through optional ISA register accessors, allowing the SPARC plugin to service the normal VM API. `CPU::getState()`, `VirtualMachine::getCPUState()`, MMU translation state, and debugger snapshots still expose IA-64 structures; the fixture therefore uses the VM’s normal scheduler/CPU execution path with MMU disabled for flat memory and inspects the SPARC plugin state directly.

The initial state is an explicit test profile: all integer storage zeroed, `%g0` hardwired to zero, `CWP=0`, `CCR=0`, `PC=0`, `nPC=4`, and eight configured windows. Eight windows is a profile choice, not a claim that SPARC V9 fixes `NWINDOWS`. The plugin’s state format is versioned, fixed-size, and serialized in explicit big-endian byte order. VM-wide checkpoint integration is not qualified.

## Authentic instruction fixture

The fixture is `test_programs/sparc64/phase1_integer.s` plus its 64-byte big-endian `phase1_integer.bin`. No SPARC assembler was installed, so the words were manually encoded from the V9 format/opcode tables. Capstone 6.0.0-alpha11 in SPARC V9 big-endian mode independently decoded all 16 words; its disassembly matched the source listing. This is independent decode verification, not an assembler-produced object or an emulator differential.

Binary SHA-256: `BF742CAAFF32802CE2021463A1AADF2B37EA6BFAB60511B25944E2DF3FFBE16B`.
The independent Capstone disassembly is preserved at `E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-references-93eed23\phase1_integer.disassembly.txt`.

The test starts each fresh VM with `PC=0`, `nPC=4`, `CWP=0`, and zero integer registers. Before execution it writes `%g0` through the VM API and verifies it remains zero. A `CCR=0xA5` sentinel verifies that these non-cc operations leave both V9 CCR nibbles unchanged. Expected and actual changed state after every instruction matched:

| # | Instruction | Expected and observed result | PC / nPC after retirement |
|---:|---|---|---|
| 1 | `nop` | `%g0=0` | `0x4 / 0x8` |
| 2 | `sethi 0x48d14,%g1` | `%g1=0x12345000` | `0x8 / 0xc` |
| 3 | `or %g1,0x678,%g1` | `%g1=0x12345678` | `0xc / 0x10` |
| 4 | `add %g1,-1,%g2` | `%g2=0x12345677` | `0x10 / 0x14` |
| 5 | `add %g0,-1,%g0` | `%g0=0` | `0x14 / 0x18` |
| 6 | `and %g1,%g2,%g3` | `%g3=0x12345670` | `0x18 / 0x1c` |
| 7 | `xor %g3,%g2,%g4` | `%g4=7` | `0x1c / 0x20` |
| 8 | `sub %g1,%g2,%l0` | `%l0=1` | `0x20 / 0x24` |
| 9 | `sllx %g2,1,%g5` | `%g5=0x2468acee` | `0x24 / 0x28` |
| 10 | `srlx %g5,1,%g6` | `%g6=0x12345677` | `0x28 / 0x2c` |
| 11 | `sethi 0x200000,%g7` | `%g7=0x80000000` | `0x2c / 0x30` |
| 12 | `sllx %g7,32,%g7` | `%g7=0x8000000000000000` | `0x30 / 0x34` |
| 13 | `srax %g7,63,%o0` | `%o0=0xffffffffffffffff` | `0x34 / 0x38` |
| 14 | `srlx %g7,63,%o1` | `%o1=1` | `0x38 / 0x3c` |
| 15 | `add %o0,1,%o2` | `%o2=0` (64-bit wraparound) | `0x3c / 0x40` |
| 16 | `sllx %g7,0,%g4` | `%g4=0x8000000000000000` | `0x40 / 0x44` |

The focused test creates two independent VMs, runs all 16 instructions through `VirtualMachine::step()`, checks each step’s state, and compares serialized state after each retirement. Separate checks cover `%g0` write suppression, 64-bit preservation, CWP window overlap, local-register separation, state serialization/restoration, positive and negative immediates, logical operations, wraparound, and shift counts 0, 1, 32, and 63.

Valid-but-unsupported `MULX`, `ADDcc`, and `LDUBA` encodings return an observable exception without advancing PC/nPC. Reserved opcodes (`op3=0x19`, load/store `op3=0x31`, and format-2 `op2=7`) are rejected as invalid and also do not retire. SAVE/RESTORE, delay-slot branches/calls/returns, trap delivery, spill/fill, and constrained operand-field validation outside this initial subset are not implemented.

## Build and test evidence

Fresh isolated build directories were placed on `E:`:

```powershell
cmake -S . -B E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-focused-debug-93eed23 -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-focused-debug-93eed23 --target test_sparc64_minimal_execution
ctest --test-dir E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-focused-debug-93eed23 --output-on-failure -R 'SPARC64MinimalExecution|BasicTests|RiscVDecoderSmokeTest'
```

The same commands were used with the `...focused-release-93eed23` directory and `-DCMAKE_BUILD_TYPE=Release`. The new qualification test target explicitly undefines `NDEBUG`; its source also has a compile-time error if `NDEBUG` is present, so its assertions remain active in optimized Release.

| Configuration / test | Result |
|---|---|
| Debug `test_sparc64_minimal_execution` | PASS; 16 instructions, two fresh VMs |
| Release `test_sparc64_minimal_execution` | PASS; 16 instructions, two fresh VMs; assertions active |
| Debug and Release `BasicTests` (`ia64emu_tests`) | PASS |
| Debug and Release RISC-V decoder smoke test | PASS |
| Debug and Release RISC-V guest-memory fetch/decode harness | PASS |
| Debug `test_isa_plugin` | FAIL at the existing IA-64 NaT serialization assertion in `tests/test_isa_plugin.cpp:1551`; reproduced after these changes |
| Release `test_isa_plugin` | NOT COMPLETED: the baseline run remained CPU-bound without output and was stopped; standard Release flags disable its assertions, so it was not treated as valid qualification evidence |
| AArch64, PPC64, MIPS64 regression suites | UNAVAILABLE in this checkout; those sources/tests are not in this branch and no branch switching was done |

The broad project build was not used as a qualification target: it schedules roughly 1,450 objects and includes IA-64-only targets. It was safely interrupted before source changes. The focused Debug and Release SPARC execution target each built successfully. Existing shared-source warnings remain in unrelated IA-64, loader, storage, and API translation units.

Run logs are preserved at `E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1-focused-debug-93eed23\sparc64-qualification.log`, `...focused-release-93eed23\sparc64-qualification.log`, and the matching `final-focused-ctest.log` files.

## Acceptance gates

| Gate | Status | Evidence |
|---|---|---|
| T0 — Repository identity and preservation | PASS | Branch/HEAD/upstream recorded; initial worktree clean; recovered artifacts retained; no shared `.phase` edit |
| T1 — Existing implementation audited | PASS | No SPARC code or target existed; generic ISA and IA-64 couplings documented above |
| T2 — References and platform scope established | PASS | V9 R1.4.5 and errata recorded; repository had no platform; `sun4u` recommendation distinguished from `sun4v` |
| T3 — Baseline build/tests evaluated | PARTIAL | No SPARC target existed; relevant IA-64/RISC-V suites evaluated; pre-existing plugin failure and incomplete Release plugin run recorded |
| T4 — Minimum CPU state qualified | PASS | 64-bit state, `%g0`, CCR, PC/nPC, CWP and windowed register mapping; reset and serialization checks |
| T5 — Initial decode qualified | PASS | Big-endian bytes, format/register/immediate fields, implemented subset, and representative reserved/unsupported distinction tested |
| T6 — Integer execution qualified | PASS | 16-instruction real VM fixture covers the supported integer subset and wraparound |
| T7 — Sequential PC/nPC qualified | PASS | Every retirement checks both values and the `old nPC` progression rule |
| T8 — Register windows audited/qualified | PASS | Overlap and locals tested; SAVE/RESTORE and trap-driven management remain explicitly unimplemented |
| T9 — Authentic fixture through VM path | PASS | Manually encoded V9 words independently decoded by Capstone and executed through `VirtualMachine::step()` |
| T10 — Two-instance determinism | PASS | Two independent fresh VMs produce identical serialized state after each instruction |
| T11 — Focused Debug/Release qualification | PASS | Both builds and tests pass; Release asserts are explicitly enabled |
| T12 — Cross-architecture regressions evaluated | PARTIAL | IA-64 and RISC-V tests run; existing IA-64 plugin test fails; AArch64/PPC64/MIPS64 suites absent |
| T13 — Documentation/evidence/phase tracking | PASS | This report, fixture, external logs, and an in-progress `.phase-sparc64` marker are present |

## Remaining work and next milestone

This phase makes no Linux boot claim. The next precise milestone should be **SPARC64-2: architectural exception and trap entry for the selected sun4u CPU profile**, including illegal-instruction and misaligned-fetch traps with trap-level PC/nPC state, before adding delayed branches or firmware behavior. Register-window SAVE/RESTORE and spill/fill requirements should be designed against that implementation profile rather than faked in the integer subset.

For eventual authentic Linux qualification, acquire a matching SPARC64 Linux source revision and configuration, its built `vmlinux`, a small initramfs, and firmware compatible with the selected sun4u machine. Install a SPARC cross-toolchain and QEMU system SPARC64 to assemble fixtures and provide differential support. QEMU remains supporting evidence; architectural decisions stay tied to the V9 specification.

`Outcome B — SPARC64_FOUNDATION_PARTIAL` is selected because the initial integer execution boundary is qualified, while the baseline ISA plugin regression and platform/MMU/trap/checkpoint integration remain incomplete. `.phase-sparc64` records the in-progress phase without advancing `last_completed`.

At closeout the work is committed locally on `SPARC64`, which continues to track `origin/SPARC64`; no push, merge, or rebase was performed. The final commit identifier and Git status are reported in the handoff.
