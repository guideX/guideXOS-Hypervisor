# PPC64 Phase 51 — BCLR Continuation and Linux Frontier

**Outcome: PPC64-51 complete.** The accepted Phase 50 boundary was reproduced, the authentic `bclr 20,0` retired through `VirtualMachine::step()`, and the unchanged Debian kernel advanced to a reproducible decoder frontier in `sized_strscpy`. The frontier is a valid Power ISA `nor r7,r9,r10` instruction that this emulator does not yet implement. Phase 51 does not implement it.

## Repository and starting state

- Checkout: `D:\dev\guideXOSHypervisor_PPC64`
- Branch: `PPC64`
- Starting HEAD: `4cc02f60278986b3cdf05381c7d306cd882e2e7a` (`Implement PPC64 EXTSH and qualify Linux frontier`)
- Starting divergence: 0 ahead / 0 behind `origin/PPC64`; worktree clean.
- Starting `.phase-ppc64`: `PPC64-50` complete, `PPC64-51` next.
- Shared `.phase` remains `IA64-POST-MADT-6` complete, `IA64-POST-MADT-7` next.
- The checkout initially had no `build/` directory. Debug and Release Ninja trees were configured with GNU 15.2.0.
- No branch switch, reset, rebase, merge, stash, clean, push, or QEMU runtime was performed.

## Authentic artifacts and Phase 50 boundary

The unchanged Linux 7.2.14 PPC64BE kernel, configuration, and FDT were authenticated:

| Artifact | SHA-256 |
| --- | --- |
| Kernel | `c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd` |
| Configuration | `592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa` |
| FDT | `780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37` |

The POWER9 DD2.0 PVR is `0x004E1200`, with LPID 1. The Phase 50 prefix again ended after 2,779,293 retired instructions at the valid BCLR in `fdt_offset_ptr+0x64`:

```text
last retired NIP:  0xC000000001388400
next attempted:   0xC000000001388404
raw word:         0x4E800020
decode:           bclr 20,0
classification:   bounded-continuation-limit
```

The Phase 50 manifest was verified without rewriting it: 169 entries, manifest SHA-256 `b52144b18b48e4e55e531065c841b12a1a2fd5a62afc1bf2ddefaecbe8cfba62`, all 169 listed files matched. Phase 51's fresh Phase 50 test runs were written into new timestamped directories; the accepted manifest and its historical files remain unchanged.

## Production BCLR execution

The test independently decoded the live instruction as primary opcode 19, XO 16, BO 20, BI 0, BH 0, LK 0. Its recorded pre-instruction state was:

```text
NIP = 0xC000000001388404
LR  = 0xC000000001388544
CTR = 0xC0000000013884E0
CR  = 0x0000000084000844
MSR = 0x8000000000000002
```

BO 20 disables the CR and CTR tests, so the branch is taken without changing either register. The target was calculated from the live LR using the architectural two-bit alignment rule, `LR & ~3 = 0xC000000001388544`. `VirtualMachine::step()` observed that target; LK=0 preserved LR. CR and CTR matched their pre-state, the instruction retired, cycle/timebase each advanced once, guest RAM fingerprint was unchanged, and the interrupt snapshot was preserved. The retirement count advanced from 2,779,293 to 2,779,294.

The Phase 50 replay helper gained an optional continuation-budget argument whose default is zero, preserving its original 65,536-instruction final stage and accepted endpoint. Phase 51 supplies an additional upper bound of 1,000,000 instructions. It starts two fresh VMs at the authenticated kernel entry; no checkpoint or synthesized state is used.

## Continued execution and next frontier

The two Phase 51 VMs each retired 2,792,794 instructions, 13,501 beyond the Phase 50 boundary. The upper budget was not exhausted. Both stopped at the same instruction during decode:

```text
NIP:          0xC0000000013B5CF8
raw word:     0x7D2750F8
classification: A — unsupported by the current emulator decoder
decode stage: production PPC64 decoder returned unsupported
fetch:        translated and executable, backing address 0x00000000013B5CF8
LPID:         1
ELF symbol:   sized_strscpy+0x88 (entry 0xC0000000013B5C70)
```

The word fields are primary opcode 31, X-form XO 124, RS 9, RA 7, RB 10, Rc 0. Power ISA 3.1C defines this encoding as `nor r7,r9,r10`, with `RA ← ~(RS | RB)`. The live values were R9=`0x636F6E736F6C653D`, R10=`0x7F7F7F7F7F7F7F7F`, R7=`0x00000000000002D0`, CR=`0x0000000044000884`, XER=`0x0000000020040000`, MSR=`0x8000000000000002`, LR=`0xC000000001F22E04`, CTR=7, SPRG1=`0xC000000001F42380`, FSCR=`0x1180`. The independent NOR oracle would produce `0x8080808080808080`; the instruction was not executed and R7 was not changed by the test.

The trace window immediately before the stop records `ldx r9,r4,r3`, `addic. r5,r5,-8`, and `add r11,r12,r3`. The invalid-instruction stop is a current emulator implementation gap, not a Power ISA-invalid encoding, guest exception, translation defect, platform stop, or retirement-budget stop. No Linux boot-completion or guest-console-message claim is made.

The architectural classification uses Power ISA 3.1C from the [OpenPOWER ISA page](https://openpowerfoundation.org/specifications/isa/) and a static inspection of the [pinned QEMU PPC64 decoder](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/insn32.decode). QEMU was not run; runtime parity remains `QEMU_REFERENCE_PENDING`.

## Two-run determinism and state

Both fresh runs matched on the Phase 50 prefix, EXTSH retirement, BCLR pre/post registers and LR-derived target, continued trace, final stop, total retirement count, final CPU registers, RAM fingerprint, interrupts, cycles, and timebase:

```text
total retired:       2,792,794 / 2,792,794
trace digest:        0xA2BE0939538FF5B6 / 0xA2BE0939538FF5B6
final NIP:           0xC0000000013B5CF8 / 0xC0000000013B5CF8
final RAM fingerprint: 0x7623190FA54DE333 / 0x7623190FA54DE333
```

The Phase 51 test reports 85 unique assertions with zero failures. The accepted distinct-phase baseline was 1,794,805 checks; Phase 51 adds 85, for 1,794,890.

## Harness and regression updates

- `tests/test_ppc64_phase33.cpp` now captures the exact dynamic BCLR occurrence, its live before/after state, cycles, timebase, RAM, and interrupt state. Earlier BCLR occurrences at the same NIP are not mistaken for the Phase 50 endpoint.
- `tests/test_ppc64_phase50.cpp` guards its `main()` when embedded by the Phase 51 test. The standalone Phase 50 test and its expected budget endpoint are unchanged.
- The first reconstructed full sweep exposed stale Phase 34 and Phase 48 expectations that `0x7C000734` remain unsupported. Since Phase 50 implements EXTSH, those checks now require a supported `EXTSH` decode. The independent EXTSW reserved-field checks remain unchanged. Both updated targets passed individually and in the final full suite.
- No production ISA implementation, guest kernel, FDT, boot profile, or checkpoint schema changed.

## Build and test results

Configuration commands:

```text
cmake -S . -B build/phase51-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake -S . -B build/phase51-release -G Ninja -DCMAKE_BUILD_TYPE=Release
```

Focused Phase 51 CTest passed in Debug and Release. Phase 50 CTest passed with the historical endpoint. The final sequential Debug CTest run registered 66 tests: 60 passed, 0 executed failures, and 6 were `Not Run`; CTest returned exit code 8 because the six executables were unavailable. The unavailable entries were `SyscallTests`, `DebuggerTests`, `ProfilerTests`, `FuzzerTests`, `VMIsolationTests`, and `ELFValidationTests`. They are not counted as passes.

The final full-suite log also records passing PPC64 Phases 1–51, including Phase 16, and passing `BasicTests`, EFI memory map, IA-64 SAL, and VM checkpoint tests. Separate IA-64 ACPI, interrupt-controller, and Processor Interrupt Block executables all passed. No Phase 51-caused IA-64/shared regression was demonstrated.

The all-target Debug build stopped at the unregistered `test_io_devices` target with unresolved MinGW WinSock symbols (`WSAStartup`, `accept`, and related imports). Attempts to build `test_fuzzer` and `test_vm_isolation` also encountered missing WinSock imports. Per task scope, no unrelated MinGW/WinSock build repair was made. The selected regression build completed for the registered PPC64 Phase 1–51 targets and the requested IA-64/EFI/checkpoint targets; the six generic tests above remained unavailable.

## Phase 16 `exactRecovery`

The unchanged Phase 16 test passed in the final full CTest run and in an additional ten-run watch (10/10 passed, no mismatch). This does not resolve the historical intermittent failure: the preserved Phase 50 watch contains nine failing runs and one pass, with mismatch offsets 4102 and 4103. It reports no seed. The unchanged diagnostic includes actual/expected lengths and pipe/worker state, but does not print the actual and expected byte values. The current watch did not reproduce the mismatch. Keep this as an unresolved, separate Phase 16 reliability investigation; do not attribute it to the PPC64 continuation.

## Artifacts and remaining work

Phase 51 replay, BCLR state, frontier registers, ELF attribution, nearby trace, Debug/Release results, full CTest, IA-64 checks, and Phase 16 watch are under `E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase51`; its recursive manifest is `phase51-artifact-manifest.sha256`. The historical Phase 50 tree and original manifest were preserved.

Phase 51 is complete with `.phase-ppc64` advanced to:

```ini
project=guideXOS_Hypervisor_PPC64
last_completed=PPC64-51
next_expected=PPC64-52
```

PPC64-52 should implement the defined opcode-31 X-form NOR instruction (XO 124) in the production decoder/executor, including Rc=0 and Rc=1 behavior, CR0/XER[SO] record semantics, register aliasing, and GPR0 cases. Then resume the same authenticated Linux profile and capture the next frontier. Do not extend firmware or platform behavior based on this instruction stop alone.
