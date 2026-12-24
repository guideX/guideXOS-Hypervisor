# SPARC8-4 — ICC operations and integer branches

## Outcome and repository identity

**Outcome A — `SPARC8_ICC_AND_INTEGER_BRANCHES_ACCEPTED`.** The accepted phase 3 commit was the starting `HEAD`; its report is [SPARC8 phase 3](SPARC8_PHASE3_PRIVILEGED_RETURN_AND_WINDOW_RECOVERY.md). The work was performed on branch `SPARC8` at starting commit `7fc41bec9fc8724ce7b92e8ad7a39c29a7677704`, tracking `origin/SPARC8` over SSH. The starting worktree was clean and the phase marker named SPARC8-4 as the next phase.

## Architecture rules implemented

The primary reference is the [SPARC Architecture Manual, Version 8](https://www.cs.utexas.edu/~novak/sparcv8.pdf), specifically PSR ICC bits 23:20, Appendix B.11, B.13, B.15, B.21, and Chapter 5. The branch condition table and delayed-transfer annul rules were checked against that manual. Independent encodings and execution were checked with GNU Binutils and QEMU LEON3.

Format 3 uses `op=10`, `rd=29:25`, `op3=24:19`, `rs1=18:14`, and either register `rs2=4:0` or signed `simm13=12:0` when `i=1`.

| Instruction | op3 |
| --- | ---: |
| ADDcc | `0x10` |
| SUBcc | `0x14` |
| ANDcc | `0x11` |
| ANDNcc | `0x15` |
| ORcc | `0x12` |
| ORNcc | `0x16` |
| XORcc | `0x13` |
| XNORcc | `0x17` |

ADDcc sets N/Z from the 32-bit result, V from signed overflow, and C from unsigned carry out. SUBcc sets N/Z from the result, V from signed overflow, and C when the subtraction borrows. Logical CC forms set N/Z from the result and clear V/C. The implementation preserves every non-ICC PSR bit, masks writes to `%g0`, and leaves ICC unchanged for existing non-CC arithmetic/logical forms.

Format 2 Bicc uses `op2=010`, annul bit 29, condition bits 28:25, and signed `disp22` bits 21:0. Its target is 32-bit `PC + (sign_extend(disp22) << 2)`. All conditions are implemented: BN, BE, BLE, BL, BLEU, BCS, BNEG, BVS, BA, BNE, BG, BGE, BGU, BCC, BPOS, and BVC.

The branch operation puts the old nPC into PC and puts either the computed target or old nPC+4 into nPC. The delay instruction executes for a taken conditional branch and for an ordinary not-taken branch. BA,a and BN,a skip the delay instruction; a not-taken conditional annulled branch also skips it. The pending skip is serialized so a snapshot between the branch and slot resumes deterministically. The decoder prints canonical BA names. GNU objdump prints the BA encoding as `b` and `b,a`; this alias difference is recorded and the encodings match.

## Implementation and snapshot format

The production SPARC V8 plugin now decodes and executes the eight listed CC operations and all Bicc conditions. CC operations accept register and signed simm13 operands. Branch target calculation wraps at 32 bits, and the annulled slot is retired without fetch, side effects, or a possible instruction/data trap.

The SPV8 serialized state version is now 3 and includes the pending-annul bit. Version 2 snapshots remain loadable with no pending annul state. Trap entry and reset clear a pending annul. SPARC8-1 through SPARC8-3 state, eight-window mapping, SAVE/RESTORE, WIM, traps, error mode, privileged state, JMPL, RETT, LD/ST, and guest spill/fill recovery remained covered by the focused suite.

## Reference tools and fixtures

| Tool | Version |
| --- | --- |
| GNU assembler / Binutils | 2.42 (`bcc-v2.3.0`) |
| QEMU | 11.0.0 (`v11.0.0-12122-ga4bb4b10c9`) |
| MinGW GCC | 15.2.0 |
| CMake | 4.3.1 |
| Ninja | 1.13.2 |
| Python | 3.12.10 |

The `.S` files in `tests/fixtures` are assembler inputs; their committed `.bin` files are generated with GNU Binutils 2.42. The ICC fixture has 16 CC instructions (8 register and 8 immediate) and all 16 branch conditions in annul-clear and annul-set forms. The delay fault fixture has an executing misaligned load in a BA delay slot, a not-taken BNE,a with a misaligned load in its skipped slot, and a data-access vector. The recovery fixture runs a guest load fault into a BA,a handler.

| Fixture binary | Size | SHA-256 |
| --- | ---: | --- |
| `sparc8_icc_branches.bin` | 324 bytes | `64F9B7286244F970F95D1A97F343555A5FF54B9AAF3D0BE31FCECEDAA14B6899` |
| `sparc8_icc_delay_faults.bin` | 4,244 bytes | `4F17A191C79F1673F2B275AFD46D781FD759FE16B437058648BB48BF19975AF7` |
| `sparc8_phase4.bin` | 156 bytes | `27DC49EB07BF0CC8B0EC71DCE4285A41721FB98A415419D0AEE574FEA73DCD0D` |

The fixtures were assembled and inspected with these commands (tool paths shortened here to the extracted BCC `bin` directory):

```powershell
sparc-gaisler-elf-as.exe -Av8 -32 tests/fixtures/sparc8_icc_branches.S -o build-mingw/sparc8-phase4-tools/icc_branches.o
sparc-gaisler-elf-ld.exe -m elf32_sparc -e _start -Ttext=0x1000 -o build-mingw/sparc8-phase4-tools/icc_branches.elf build-mingw/sparc8-phase4-tools/icc_branches.o
sparc-gaisler-elf-objcopy.exe -O binary -j .text build-mingw/sparc8-phase4-tools/icc_branches.elf tests/fixtures/sparc8_icc_branches.bin
sparc-gaisler-elf-objdump.exe -d build-mingw/sparc8-phase4-tools/icc_branches.elf
```

The delay-fault fixture uses the same assemble/link/objcopy sequence with `sparc8_icc_delay_faults.S` and `-Ttext=0x1000`. The recovery fixture uses `sparc8_phase4.S` and `-Ttext=0x2000`.

## Gate results

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Preserve earlier phases | Pass | The combined SPARC8-1/2/3/4 suite passed in Debug and Release. |
| B — ICC operations | Pass | Register aliases including `%g0`, all eight op3 values, simm13 boundaries `-4096..4095`, wraparound, carry/borrow, overflow, sign/zero, logical flags, PSR preservation, and non-CC flag preservation. |
| C — Bicc conditions | Pass | All 16 conditions against all 16 ICC combinations in both annul modes; independently assembled fixture bytes and disassembly aliases checked. |
| D — Delay and annul | Pass | Taken/not-taken, BA/BN, all specified annul cases, forward/backward and displacement limits, address wrap, distinct PC/nPC, executing and skipped faulting slots, production recovery handler, and JMPL/RETT follow-on sequences. |
| E — Independent references | Pass with noted limits | GNU Binutils 2.42 assembly/disassembly; QEMU matched arithmetic/logical outcomes, ICC, branch flow, delay effects, and alignment-fault behavior. See the comparison totals below. |
| F — Snapshots | Pass | Pre/post snapshots for every CC operation, pre-branch and pending-slot snapshots on taken/fall-through and annul cases, post-fault trap snapshot, memory equality, and isolated VM state. Version 2 snapshot compatibility passed. |
| G — Builds and regressions | Pass for required suites | Focused Debug and Release builds and runs passed. Selected broader build/checkpoint results are listed below. |

### Debug and Release

Both builds used CMake/Ninja with MinGW GCC 15.2.0. Release checks use the test program's always-active `check()` counter rather than C `assert`, so test predicates remain active under `NDEBUG`.

```powershell
cmake --build build-mingw/sparc8-phase4-debug --target test_sparc8_phase1 -j 4
build-mingw/sparc8-phase4-debug/bin/test_sparc8_phase1.exe
cmake --build build-mingw/sparc8-phase4-release --target test_sparc8_phase1 -j 4
build-mingw/sparc8-phase4-release/bin/test_sparc8_phase1.exe
```

| Configuration | Result |
| --- | ---: |
| Debug | 69,844 checks, 0 failures |
| Release | 69,844 checks, 0 failures |

### QEMU comparison

`tools/sparc8_compare_phase4_qemu.py` drives QEMU's GDB stub and compares production traces for PC, nPC, masked PSR/ICC, relevant operands/results, and delay-slot registers. Run it with QEMU 11.0.0, the two assembled ELFs, and the focused production executable. The normal fixture uses `leon3_generic`, `LEON3`, 128 MiB. The fault fixture uses the same machine and CPU with 16 KiB so the fault vector remains mapped and a misaligned load traps.

| Comparison | Cases/checkpoints | Result |
| --- | ---: | --- |
| CC register and immediate instructions | 80 checkpoints | Match |
| Bicc branches and delay behavior | 512 conditions/ICC/annul cases; 880 observable checkpoints | Match |
| Executing and annulled delay faults | 3 checkpoints | Match |
| Total | 594 cases; 963 checkpoints | Match |

Representative production trace values: `BA` at `PC=0x1080` with annul clear moves to `PC=0x1084,nPC=0x1140`; after its delay instruction the state is `PC=0x1140,nPC=0x1144` and `%g5` is `0x41`. The executing misaligned delay load leaves `PC=0x1004,nPC=0x1020` after BA and then traps to `PC=TBR=0x2070,nPC=0x2074`, saving `0x1004` and `0x1020` in the trap window. The annulled BNE,a fault case advances from the slot address `0x1034` to fall-through `0x1038` without a trap or `%g2` change.

The comparison command was:

```powershell
python tools/sparc8_compare_phase4_qemu.py --qemu "C:\Program Files\qemu\qemu-system-sparc.exe" --elf build-mingw/sparc8-phase4-tools/icc_branches.elf --fault-elf build-mingw/sparc8-phase4-tools/icc_delay_faults.elf --production build-mingw/sparc8-phase4-debug/bin/test_sparc8_phase1.exe
```

For an annulled slot, QEMU's GDB single-step advances across the skipped slot. The comparison therefore checks QEMU against the production state after the skip; the production-only intermediate state with `annulNextInstruction` pending is covered by snapshot/replay tests.

An aligned load from `0x10000` is out of the production test VM's 16 KiB memory and correctly raises SPARC data-access trap 0x09. QEMU LEON3 returned to the branch target for the same out-of-range load, even with `-m 16K`, so this access-class difference is not reported as emulator agreement. The cross-emulator fault comparison uses a misaligned load, which both systems report as trap 0x07. The production out-of-range data-access fault and its trap frame remain independently tested.

### Broader builds and tests

The selected broader targets were `ia64emu`, `test_vm_checkpoint`, and `test_isa_plugin` in both configurations. `ia64emu` and all three target builds completed in Debug and Release. `test_vm_checkpoint.exe` passed in both configurations. The `test_isa_plugin` runtime was not used as a qualification result because SPARC8-3 recorded an unrelated IA-64 NaT assertion and requested baseline confirmation before attributing it; this phase makes no inherited-failure claim. The complete repository test suite and GTest-dependent VM isolation target were not run.

## Test accounting and limitations

**Passed:** Debug and Release focused runs (69,844 checks each); Debug and Release `test_vm_checkpoint`; Debug and Release builds of `ia64emu` and `test_isa_plugin`; Binutils fixture assembly/disassembly; QEMU comparison (80 CC + 880 Bicc/delay + 3 fault checkpoints); SPARC production recovery fixture and snapshot tests.

**Failed:** None in the required SPARC8-4 suite or matching QEMU comparisons.

**Blocked:** None. QEMU's out-of-range load behavior is a documented reference limitation, not a blocker for the matched alignment-fault comparison.

**Skipped:** The `test_isa_plugin` runtime was built but not run as a phase acceptance result because SPARC8-3 recorded an unrelated IA-64 NaT assertion and requested baseline confirmation before attribution.

**Unrun:** The full repository CTest suite and GTest-dependent VM isolation runtime. No prior baseline failure is described as inherited without a baseline comparison.

## Next phase proposal

SPARC8-5 should qualify longer integer guest streams built from the accepted arithmetic, branch, memory, window, and privileged instructions. Prioritize nested window recovery and broader memory-operation interaction, then use the resulting program-level evidence to set compatibility limits. Keep floating-point and coprocessor branches, CALL, and unimplemented instruction families outside this phase.
