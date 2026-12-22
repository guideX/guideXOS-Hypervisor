# SPARC8-3 — Privileged return and window recovery

**SPARC8_PRIVILEGED_RETURN_AND_WINDOW_RECOVERY_ACCEPTED**

## Repository

The starting commit was `edc07dc41529e8da98588e35f08a99a852407f38` on
`SPARC8`, tracking `origin/SPARC8` with zero commits ahead or behind.
The working tree was clean. Git integrity checks completed successfully,
with dangling objects reported. The SPARC8-1 commit `dc7a55e` and
SPARC8-2 acceptance commit `9d8c859` are ancestors. The ending identity
is the commit containing this report. Its parent is the starting commit.
The shared phase marker and other architecture markers remain unchanged.

## Authority and implementation

The primary authority is the [SPARC V8 manual](https://www.cs.utexas.edu/~novak/sparcv8.pdf),
chapters 4 and 7, Appendix B.1, B.2, B.25, B.26, B.28 and B.29,
and Appendix D. The secondary reference is
[QEMU SPARC at a4bb4b10c9d43d416f6e8bc9bb5c8f372fd80769](https://github.com/qemu/qemu/tree/a4bb4b10c9d43d416f6e8bc9bb5c8f372fd80769/target/sparc).
GNU Binutils 2.42 independently assembled the checked-in fixtures.
The SHA-256 values are
`08d5fcc462e0756ae1a7bc31e0492c0ce398551eb073c7385b006aa235e68eea`
for the recovery image and
`5e650bb9ed0dc8b6f6a4d1de27ccec8669a3016523fadd010fd4d9af5ff931df`
for the privileged encoding image.

| Instructions | Format and op3 | Access |
| --- | --- | --- |
| RDY, RDPSR, RDWIM, RDTBR | format 3, 0x28–0x2b | Y is user accessible, the others require supervisor mode |
| WRY, WRPSR, WRWIM, WRTBR | format 3, 0x30–0x33 | Y is user accessible, the others require supervisor mode |
| JMPL, RETT | format 3, 0x38–0x39 | RETT has the exception priorities below |
| LD, ST | format 3, op=3, op3 0x00 and 0x04 | aligned word access |

Writes XOR the first operand with the register operand or sign-extended
simm13. PSR writes preserve implementation/version and reserved bits,
mask writable fields, and reject unimplemented CWP values. WIM retains
only implemented window bits. WRTBR replaces TBA and preserves TT.
The architectural Y encodings are distinguished from ASR encodings,
which remain unsupported. Global register zero is hardwired.

State writes take effect immediately. V8 permits zero through three
delay instructions. Software must still respect the manual’s three
following-instruction restrictions when it depends on a changed field
or writes an overlapping field. The implementation makes the resulting
state visible immediately, including ET and PIL. No pending write state
is required in snapshots.

JMPL calculates its target before writing the current PC to rd. On
success, PC becomes the old nPC and nPC becomes the target. A misaligned
target traps before the link is written. RETT calculates its target in
the original window, checks the incremented CWP, restores S from PS,
sets ET, and uses the same delayed PC/nPC transition.

| RETT condition in priority order | Result |
| --- | --- |
| ET=1, S=0 | privileged instruction trap |
| ET=1, S=1 | illegal instruction trap |
| ET=0, S=0 | error mode, TT=0x03 |
| ET=0, destination WIM bit set | error mode, TT=0x06 |
| ET=0, target unaligned | error mode, TT=0x07 |
| ET=0, remaining conditions valid | return |

Only a failing RETT writes TT on entry to error mode. Other ET-clear
traps preserve TBR and the interrupted state. Failed RETT never rotates
the window or completes the return.

LD and ST use 32-bit wrapping address arithmetic and big-endian words.
The memory interface enforces permissions. Alignment and access faults
enter the architectural trap path. A load to g0 still reads memory.
The production flat memory implementation checks permissions before
copying a word.

## Guest recovery

The assembly fixture uses g7 and g6 as the overflow and underflow handler
addresses. Its overflow handler
clears WIM, saves into the victim window, stores its locals and inputs,
restores the trap window, sets the new WIM bit, and executes JMPL/RETT
to retry SAVE. Its underflow handler clears WIM, restores twice to the
victim, loads locals and inputs, saves twice back to the trap window,
sets WIM, and returns to retry RESTORE. All transfers execute as guest
instructions. No host spill or fill occurs.

The fixture assumes eight windows, a valid victim stack pointer and
fixed initial WIM values. Overflow starts at CWP 0 with WIM 0x80 and
spills CWP 6 to 0x8000–0x803f in the production test. The first word
is 0x10000610 and the input block begins with 0x10000618 at 0x8020.
Underflow starts at CWP 7 with WIM 1 and fills CWP 0 from the same
range, beginning with 0x10000010 and 0x10000018. The QEMU harness
places that stack at 0x40008000 in LEON3 RAM. These controlled handlers
do not establish operating-system compatibility.

Each WIM write in the recovery fixture is followed by three NOPs before
any instruction uses the changed WIM. A further guest sequence triggers
overflow and underflow in the same VM and verifies both transfers.

The production VM test checks the retry, WIM, victim locals and inputs,
memory bytes and global handler address. It replays every instruction
boundary with independent memory and a serialized processor state.
Existing VM snapshot tests cover independent instances and reset.

## Reproduction

```sh
sparc-gaisler-elf-as -Av8 -I tests/fixtures -o recovery.o tests/fixtures/sparc8_recovery.S
sparc-gaisler-elf-ld -e _start -Ttext=0x1000 -o recovery.elf recovery.o
sparc-gaisler-elf-objcopy -O binary -j .text recovery.elf recovery.bin
sparc-gaisler-elf-as -Av8 -o privileged.o tests/fixtures/sparc8_privileged.S
sparc-gaisler-elf-objcopy -O binary -j .text privileged.o privileged.bin
python tools/sparc8_compare_phase3_qemu.py --qemu qemu-system-sparc \
  --elf recovery.elf --production path/to/test_sparc8_phase1
```

## Snapshots and limits

SPV8 version 2 remains compatible. All new operations commit within one
step and PC/nPC already represent the delayed transfer. The tests replay
before and after writes and returns, during spill and fill, and before
retry. Error-mode snapshots remain stable. Older or malformed images
are rejected by the existing transactional decoder.

Only ordinary word loads and stores are implemented. Byte, halfword,
doubleword, alternate-space operations, ASRs, branch families, MMU
translation specific to SPARC, interrupts and operating-system boot
remain outside this phase. QEMU may differ in RETT exception ordering
and error-mode handling. Specification tests cover those cases.

## Qualification

The predecessor recorded 67,687 checks per configuration and 23 QEMU
checkpoints. Debug and Release each pass 68,114 checks. The 427 additional
checks cover the new instruction semantics, assembled return sequences,
memory permissions, guest recovery and continuation. The original checks
remain enabled in both configurations.

The pinned QEMU 11.0.0 LEON3 build runs 26 scenarios with 119
checkpoints, including 33 overflow and 35 underflow checkpoints.
The comparison captures PC, nPC, PSR, CWP, WIM, TBR, Y, all visible
registers and 64 bytes of RAM. QEMU physical debug memory mode is used
because its SPARC virtual debug reads can synthesize stack windows.
The PSR implementation/version fields are excluded from comparison.
WRTBR has one explicitly checked difference. QEMU writes the entire
TBR value while V8 preserves TT. The remaining fields at that checkpoint
match. The WRTBR TT behavior is tested against the specification.

RETT error cases are checked against the manual across all combinations
of ET, S, WIM and target alignment. QEMU's helper can enter a normal
window-underflow trap after setting ET, where V8 requires error mode.
The reference observations are reported separately from matched
checkpoints. QEMU's fatal error diagnostics do not expose a resumable
CPU state.

| Gate | Status | Evidence |
| --- | --- | --- |
| A — Foundation | Pass | SPARC8-1/2 checks retained |
| B — State registers | Pass | GNU encodings, privilege, masks and XOR tests |
| C — JMPL | Pass | Delay, alias, wrap and precise fault tests |
| D — RETT | Pass | Return sequences and full priority combinations |
| E — Word memory | Pass | Endianness, permissions, bounds and fault tests |
| F — Recovery | Pass | Guest overflow and underflow through the production VM |
| G — Independent comparison | Pass with documented differences | 26 scenarios, 119 checkpoints, including one explicit WRTBR TT difference |
| H — Snapshots | Pass | Version 2 replay and independent memory |
| I — Qualification | Pass with baseline limitations | Debug and Release focused suites, RISC-V and VM checkpoint tests |

The prior report and its baseline logs reproduce Debug Syscall,
Debug and Release Debugger, unavailable ELF validation, and the
watchpoint link failure. The current Debug Syscall again fails its
instruction detection assertion and Debug Debugger fails its
control-flow assertion. Release Syscall passes. Release Debugger
reports a failed feature test and was stopped at the 30-second limit.
ELF validation and watchpoint still fail to
link on missing dependencies. The standalone Debug ISA plugin test
reproduces the IA-64 NaT serialization assertion. The Release
ISA plugin test was stopped after its existing long-running initial
EFI image test. RISC-V decoder, fetch/decode and VM checkpoint tests
pass in both configurations.

Focused builds use CMake, Ninja and MinGW GCC 15.2.0. The broader
test targets use an external `ws2_32` standard library setting to
link their Windows socket references. The standalone
`test_riscv_minimal_execution` target fails to link because its
target contains no test entry point.

## Next phase

SPARC8-4 should extend the instruction and exception coverage needed
for longer guest programs, including conditional control transfers
and condition codes. Qualify nested window recovery and broader
memory operations before making operating-system compatibility claims.
