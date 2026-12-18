# LOONGARCH-5 qualification report

## Outcome

**Outcome A — LOONGARCH-5_ACCEPTED.** The qualified LA64 application-level
subset contains 70 architectural instructions. All eleven gates pass for this
subset. Two unrelated IA-64 CTest assertions remain reproducible on the
LOONGARCH-4 baseline and are recorded below.

| Gate | Evidence |
|---|---|
| A | PASS — LOONGARCH-1 through -4 rerun, 1,871,625 checks per configuration |
| B | PASS — 40 GNU-assembled probe words, 864 register-field encodings and four unsupported controls |
| C | PASS — signed and unsigned register and immediate comparisons |
| D | PASS — scaled immediate and all four shift encodings for each ALSL form |
| E | PASS — both conditional mask polarities |
| F | PASS — exhaustive register fields, immediate domains, aliases, zero and full-width boundaries |
| G | PASS — production VM at 0x10000 and 0x20000, 217 retirements each |
| H | PASS — 674 QEMU boundaries match per configuration, zero mismatches |
| I | PASS — 24 memory snapshot points and disk replay after a dependent store |
| J | PASS — both configurations pass all five LA64 suites and the prior selected regression set. Full CTest passes 15 of 17 in each configuration, with two authenticated baseline failures |
| K | PASS — fixtures, evidence, build provenance and repository integrity recorded |

The starting branch was `LOONGARCH64` at
`a7fbc1af057923de33d5568ce3ecb78da22d7bc6`. The qualified implementation
commit is `bc674d847c8a030a487d7e688ea6b03ac1cff408`. This report and the
phase marker are committed afterward. The final closure SHA is available
through Git and the engineering closeout. The shared `.phase` is unchanged.

## Instruction inventory and semantics

The requested list contains ten distinct instructions. The previous 60 remain
supported. All encodings are 32-bit little-endian instructions. The decoder
matches `(word & mask) == value`.

| Instruction | Value | Mask | Result |
|---|---:|---:|---|
| SLT | 00120000 | ffff8000 | Signed 64-bit less-than, 0 or 1 |
| SLTU | 00128000 | ffff8000 | Unsigned 64-bit less-than, 0 or 1 |
| SLTI | 02000000 | ffc00000 | Signed comparison with sign-extended si12 |
| SLTUI | 02400000 | ffc00000 | Unsigned comparison with sign-extended si12 |
| ADDU16I.D | 10000000 | fc000000 | Add sign-extended {si16, 16 zero bits} |
| ALSL.W | 00040000 | fffe0000 | Shift low word, add low word, sign-extend result |
| ALSL.WU | 00060000 | fffe0000 | Shift low word, add low word, zero-extend result |
| ALSL.D | 002c0000 | fffe0000 | Shift full rj and add rk modulo 2^64 |
| MASKEQZ | 00130000 | ffff8000 | Write zero when rk is zero, otherwise rj |
| MASKNEZ | 00138000 | ffff8000 | Write zero when rk is nonzero, otherwise rj |

ALSL bits 16:15 encode the effective shift minus one. The decoder exposes
the effective shift from 1 through 4. Register fields are rd at 4:0, rj at
9:5 and rk at 14:10 where applicable. Comparison uses a sign-bit bias for
signed ordering. Unsigned arithmetic supplies defined modular wraparound.
All sources are read before the destination is written, and writes to r0
are discarded.

The normative reference is [Loongson Volume 1 V1.11](https://www.loongson.cn/uploads/images/2025032109191292796.%E9%BE%99%E6%9E%B6%E6%9E%84%E5%8F%82%E8%80%83%E6%89%8B%E5%86%8C%E5%8D%B7%E4%B8%80_r1p11.pdf).
The [English Volume 1 V1.10](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html)
provides supplementary descriptions in sections 2.2.1 and 2.2.3. GNU
Binutils 2.42 independently assembled and disassembled the fixtures.

## Execution qualification

The new suite executes 745,472 exhaustive cases and 10,240 randomized cases.
The exhaustive cases cover all register triples for register operations,
all four ALSL shifts, all 4,096 si12 fields and all 65,536 si16 fields
with selected destinations. Additional cases cover equal values, opposite
signs, bit 31 and bit 63 differences, wraparound and mask outcomes. Each
instruction checks PC, retirement, status and every GPR. Memory sentinels
remain unchanged.

The fixed xorshift64 seed is `0x123456789abcdef1`. The independent C++
reference uses signed bit-cast comparisons, signed field reconstruction and
multiplication for scaled arithmetic. It computes the expected result from
the raw instruction fields. The new suite reports 2,503,350 checks in each
configuration.

The previous suites report 680, 561, 1,296 and 1,869,088 checks respectively.
The combined total is 4,374,975 checks per configuration. Historical decoder
controls for the newly implemented instructions were updated to expect
support. Their check counts remain unchanged.

## Production workload and checkpoints

The freestanding workload checks indices -1 through 8, constructs the data
address with PC-relative and scaled immediate arithmetic, indexes
doublewords with ALSL.D, and exercises signed and unsigned word results.
It stores and reloads scaled values, selects magnitudes with both masks,
accumulates them and terminates at the host-observed `compare_done` boundary.
The array is 8, 6, 4, 2, 0, 2, 4, 6. The sum is 32 and the rolling
checksum is `0x5a00`. The independent Python model is
`tests/fixtures/loongarch64/compare-workload-expected.py`.

The same 128 code bytes retire 217 instructions at each placement. The
production VM checks complete data and stack pages, the checksum and
relocated pointers. Snapshot replay covers before and after each new
operation, taken and untaken comparison-dependent branches, and a dependent
store. Fresh VMs reproduce the trace tail, final memory and retirement.
Disk replay after the store also matches. Existing serialization formats
remain unchanged.

## Independent reference

QEMU 8.2.2 linux-user ran with `-cpu la464`. GDB 15.1 single-stepped
240 probe cases and 217 workload instructions at each placement. Trace
comparison checks all 32 GPRs, PC, instruction word, step order and store
addresses, widths and bytes. Initial and final register state and both
8 KiB memory images match. QEMU retirement is counted from successful
single steps. Each configuration matches the same 674 independently
recorded boundaries with zero mismatches.

| Executable or reference | SHA-256 |
|---|---|
| GNU assembler | `e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d` |
| GNU objdump | `ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5` |
| QEMU | `4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596` |
| GDB | `0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07` |
| V1.11 PDF | `5a1a2b3117a1beb82155ed4f93f7be0b6ba6eb596ca6f3ba3bbd5245021707f8` |
| compare-ops.bin | `667e05ddb07e2bd60229ee136367bc87a28992f263b01c3ae1d52197c2de245d` |
| compare-registers.bin | `d2c6ad120a969fb07ae255042f31033536353f02fb4a63090cba05ff345fa523` |
| compare-workload.bin | `7aec1130a2f456bee5af78ea5a8a23a6c614ad1e2bb3d9b4d995bf129e5e0d7f` |

The tools are the authenticated Ubuntu packages retained from LOONGARCH-1.
Their executable hashes match LOONGARCH-4. The fixture build and reference
scripts are in `tests/fixtures/loongarch64`. Large evidence, disassembly,
ELFs, traces, checkpoints and logs are under
`E:/CodexArtifacts/guideXOS_Hypervisor/phase-loongarch5-a7fbc1a-20261218`.

## Build and regression provenance

Debug and Release used MinGW GNU C++ 15.2.0, C++20, with assertions enabled.
The production LA64 source and all LoongArch test harnesses were compiled
separately in each configuration with `-Wall -Wextra -Wpedantic` and
`-O0 -g` or `-O3`. No warnings were emitted for modified sources.

The builds used freshly configured isolated CMake directories and linked
new objects with 58 unchanged objects from the clean LOONGARCH-3 builds.
Their source blob identities match the starting HEAD. Per-configuration
object hashes and source identities are in `object-manifest-debug.json`
and `object-manifest-release.json`. The four unchanged selected regression
targets reused their corresponding clean LOONGARCH-3 objects. Additional
CTest harnesses were compiled and linked against the same shared objects.
The standalone ELF validation target was linked manually with the complete
shared source set, and Windows links used `ws2_32`. Existing CMake target
link omissions remain outside this phase.

All 17 registered CTests were executed in each configuration. Fifteen
passed. SyscallTests failed at
`tests/test_syscall_dispatcher.cpp:81` on
`dispatcher.IsSyscallInstruction(syscallBreak)`. DebuggerTests failed
at `tests/test_debugger.cpp:40` on `controlFlow.currentSlot == 1`.
Both failures were reproduced in Debug and Release by relinking the
same test harnesses with the accepted LOONGARCH-4 LA64 object.
The nine previously selected suites and the new suite pass. No tests
were skipped in the full CTest run. Earlier unrelated build failures,
including IA-64 NaT serialization and incomplete RISC-V execution,
remain documented in prior reports.

The final full Git integrity scan passed with
`git fsck --full --no-reflogs --no-dangling`. The current HEAD and all
reference connectivity checks also passed. An earlier scan reported missing
objects while Git writes overlapped the scan. The later scans completed
without errors.

Normal SSH publication was attempted and returned
`Permission denied (publickey)`. The configured SSH identity and agent
were available, but GitHub rejected authentication. Local commits remain
on `LOONGARCH64` and the remote configuration is unchanged.

## Limits and next phase

This remains a bounded unprivileged integer and scalar RAM subset.
Privilege, CSRs, CPUCFG, MMU/TLB, architectural exception delivery,
atomics, barriers, floating point, vectors, devices, SMP, ELF loading,
firmware and Linux boot remain deferred. The existing naturally aligned
ordinary-RAM profile remains in effect.

Recommend LOONGARCH-6 qualify integer multiplication, high-half
multiplication, division and remainder. Establish the architecture's
zero-divisor and signed-overflow behavior independently before implementing
those cases.
