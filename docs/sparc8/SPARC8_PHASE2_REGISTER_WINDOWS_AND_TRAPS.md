# SPARC8-2 — Register windows and traps

## Repository and scope

The independent checkout is `D:/dev/guideXOSHypervisor_SPARC8` on
`SPARC8`. The starting commit was
`dc7a55e8f0c8c63fa89cc153c89b9172d51a4498`, the accepted SPARC8-1
foundation. The working tree was clean and the local branch tracked
`origin/SPARC8`. The shared phase marker and other architectures are outside
this change. The ending identity is the SPARC8 commit containing this report,
with the starting commit as its parent. Synchronization is reported in the
engineering closure accompanying that commit.

**SPARC8_REGISTER_WINDOWS_AND_TRAPS_ACCEPTED**

## Architectural references

- [SPARC Architecture Manual V8](https://www.cs.utexas.edu/~novak/sparcv8.pdf),
  revision SAV080SI9308, §§4.1–4.2, §5.2, §§7.4–7.6, Appendix B.20 and
  Appendix C.8 and C.9 (SAVE and RESTORE). These define the register mapping,
  instruction formats, trap transitions and error mode.
- [SPARC International technical documents](https://sparc.org/technical-documents/)
  lists the V8 manual and V8E supplement. Its online errata list is for V9.
  No applicable V8 erratum was identified in that index.
- [QEMU SPARC window helpers](https://github.com/qemu/qemu/blob/a4bb4b10c9d43d416f6e8bc9bb5c8f372fd80769/target/sparc/win_helper.c)
  and [SPARC32 trap helper](https://github.com/qemu/qemu/blob/a4bb4b10c9d43d416f6e8bc9bb5c8f372fd80769/target/sparc/int32_helper.c)
  at revision a4bb4b10c9d43d416f6e8bc9bb5c8f372fd80769.
- [GNU assembler SPARC options](https://sourceware.org/binutils/docs/as/Sparc_002dOpts.html).
- [Gaisler BCC 2.3.0](https://download.gaisler.com/anonftp/bcc2/bin/)
  supplied GNU Binutils 2.42 for Windows, including the
  independent assembler, linker and disassembler. The SPARC8-1 WSL tools
  were unresponsive, so this used the same Binutils release on Windows.
  The independently assembled text matched the checked-in fixture byte for
  byte. The fixture SHA-256 is
  `650d492dfe69dcf8f3d01bdc24127cca2bf6ae799fea0fda50ddcdc7077d7f0e`.

## Implementation

The PSR CWP field is the sole window index. Eight windows remain the
production default. Each window owns eight locals and eight inputs. Outputs
alias the inputs of the preceding window modulo the window count. Globals
remain separate and g0 remains hardwired to zero.

SAVE and RESTORE use format 3 with op=2 and op3=0x3c and 0x3d respectively.
The register form uses rs1 and rs2, with bits 12:5 unused and zero in
assembler output. The immediate form sign-extends simm13. Operands are read
before rotation, the addition wraps at 32 bits, and the destination is
written after rotation. Neither instruction changes ICC.

SAVE decrements CWP and RESTORE increments it modulo the window count.
Only the candidate WIM bit is tested. WIM bits outside the implemented
window count are discarded. A faulting instruction performs no destination
write or sequential retirement.

With ET set, trap entry saves the old PC and nPC in the new window's l1
and l2, decrements CWP without testing WIM, copies S to PS, sets S, clears
ET, writes TT into TBR and transfers PC/nPC to TBR/TBR+4. Window overflow
uses TT 0x05 and underflow uses TT 0x06. The VM counts the delivery as a
step without counting the faulting instruction as retired. A following VM
step fetches the actual handler instruction.

With ET clear, a precise window fault enters processor error mode. The
architectural registers, TBR and PC/nPC remain unchanged. Further steps
perform no execution. The VM pauses and exposes the processor error state
through the CPU and ISA interfaces. Reset clears it. No platform reset
controller or automatic recovery is modeled.

## Snapshots

The SPV8 state image is version 2. It includes all physical windows, PSR,
WIM, TBR, Y, PC/nPC and a 32-bit error-mode flag. Version 1 images are
rejected explicitly because they lack the error-mode field. Invalid images
are rejected transactionally. CPU runtime and VM snapshots use the plugin
image. The legacy disk checkpoint codec remains outside this scope.
Continuation tests capture states before and after SAVE and RESTORE, before
each window trap, after delivery, during handler execution and in error mode.
Replayed execution is compared with uninterrupted serialized state. VM reset
clears error mode and permits execution to resume.

## Qualification

Both Debug and Release built the production and focused test targets. Each
run passed 67,687 checks, including the 1,464 foundation checks. The test
checks use an explicit failure counter in both configurations. Coverage
includes all 65,536 register-form field combinations, every CWP, immediate
boundaries, WIM masks, user and supervisor trap entry, ET-clear error mode,
handler execution, checkpoint continuation and independent VM instances.

The fixture in `tests/fixtures/sparc8_windows.S` contains nested windows,
aliases, immediate boundaries, faulting instructions and real handler
instructions. The checked-in `.bin` is its linked text image. The QEMU
comparison uses the debugger to establish initial state, then single-steps
the guest. It compares PC/nPC, PSR, WIM, TBR, Y and all 32 visible registers
at 23 checkpoints in six scenarios. Implementation/version bits in PSR are
excluded from comparison. Both trap types were exercised from user and
supervisor mode, including both handler instructions after delivery. The
second instruction reads the saved PC or nPC into a global register.

The fixture was assembled and checked with the following GNU commands.
The Gaisler Windows distribution uses the `sparc-gaisler-elf-` prefix in
place of `sparc64-linux-gnu-`.

```sh
sparc64-linux-gnu-as -32 -Av8 -o windows.o tests/fixtures/sparc8_windows.S
sparc64-linux-gnu-ld -m elf32_sparc -e _start -Ttext=0x1000 -o windows.elf windows.o
sparc64-linux-gnu-objcopy -O binary -j .text windows.elf windows.bin
sparc64-linux-gnu-objdump -dr -M v8 windows.elf
python tools/sparc8_compare_qemu.py --qemu qemu-system-sparc \
  --elf windows.elf --production path/to/test_sparc8_phase1 --observe-error-mode
```

The comparison launches QEMU 11.0.0 (`v11.0.0-12122-ga4bb4b10c9`)
with `-M leon3_generic -cpu LEON3`, using its GDB remote interface for
initial-state injection and observation. The production executable supplies
its trace through `--reference-trace`. The trap transitions and handler
instructions execute independently in both machines.

For example, the nested production trace moves CWP 0 → 7 → 6 → 7 → 0
at PCs 0x1000, 0x1004, 0x1008, 0x100c and 0x1010. An overflow at
PC 0x1100 with nPC 0x1120 enters PC 0x2050, nPC 0x2054, CWP 7 and
TBR 0x2050. The handler reads the saved PC from l1. An underflow at
PC 0x1104 with nPC 0x1120 enters PC 0x2060, nPC 0x2064, CWP 6 and
TBR 0x2060. Its handler reads the saved nPC from l2.

QEMU reports fatal error state for both ET-clear window traps and terminates
the emulator. Its GDB stub cannot expose a stopped CPU after that exit.
The unchanged architectural state, deterministic subsequent steps, reset and
snapshot restoration are therefore qualified by specification-based tests.

The complete CTest runs retain the baseline results. Debug has 10 passed,
2 failed and 1 not run. Release has 11 passed, 1 failed and 1 not run.
The Debug Syscall and Debug/Release Debugger failures were reproduced in
the pre-change baseline. ELF validation cannot link and is not run.
The `test_watchpoint` target also fails to link on its existing missing
dependencies. Both link failures were reproduced from the starting commit.
A direct Debug `test_isa_plugin` run additionally fails its IA-64 NaT
serialization assertion on both the starting commit and this phase. The
Release direct run did not finish after approximately 35 minutes and was
stopped during the IA-64 initial EFI image test. Its result is incomplete.
The starting commit also failed to finish that test within 60 seconds at
the same test boundary.
These direct plugin tests are outside the registered CTest set.

Of 14 direct targets per configuration, Debug had 9 passes, 3 test failures
and 2 link failures. Release had 10 passes, 1 test failure, 1 stopped run
and 2 link failures. The RISC-V decoder and IA-64 suite passed in both.

### Requalification

The recheck began at `9d8c859a05dc23e482a8aadd41235239d96d11d4`,
the SPARC8-2 acceptance commit, with a clean tree and local tracking counts
of 0 ahead and 0 behind. The SPARC8-1 commit remains its parent. GNU
Binutils 2.42 reproduced the checked-in fixture from source. QEMU 11.0.0
matched all 23 checkpoints, including execution of the saved-PC/nPC reads.
Both ET-clear cases produced QEMU's fatal error-state diagnostic.
The ordinary SSH push returned `Permission denied (publickey)`.
Fresh Debug and Release builds of `ia64emu` and `test_sparc8_phase1` passed
67,687 checks each, with zero failures. The broader regression and baseline
results above are from the original acceptance run and were not repeated in
this recheck.

Focused builds used CMake/Ninja with MinGW GCC 15.2.0 and an external
`-lws2_32` build setting for Windows. The focused targets are `ia64emu`
and `test_sparc8_phase1`. The latter retains its original target name and
now runs both phases.

### Gate matrix

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Foundation | Pass | 1,464 foundation checks retained in both builds |
| B — Decode | Pass | Both forms, aliases and signed boundaries; GNU assembly |
| C — Execution | Pass | Exhaustive register fields, wraparound and nested fixture |
| D — WIM | Pass | Candidate-window tests and no faulting destination write |
| E — Trap entry | Pass | Both privilege levels, saved PC/nPC and executed handlers |
| F — Error mode | Pass | ET-clear tests, repeat steps, reset and snapshots |
| G — Reference | Pass | QEMU LEON3 matches 23 checkpoints across six scenarios |
| H — Lifecycle | Pass | Versioned snapshots, replay and separate VM instances |
| I — Regressions | Pass with baseline limitations | Focused builds and tests pass; existing failures listed above |

## Limitations and next phase

This phase does not implement RETT, privileged register instructions,
automatic spill/fill, general condition codes, delayed control transfers,
memory instructions, MMU, devices or OS boot. A handler can execute supported
instructions, but complete operating-system window recovery requires later
spill/fill and return-from-trap qualification.

The next phase should implement and independently qualify the minimum
privileged register and delayed return machinery needed for guest-managed
window recovery, with explicit tests for trap-disabled RETT error cases.
