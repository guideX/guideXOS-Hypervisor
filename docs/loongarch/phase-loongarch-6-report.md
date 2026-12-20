# LOONGARCH-6 qualification report

## Outcome

**LOONGARCH-6_ACCEPTED**. The qualified LA64 application subset contains
84 instructions. The two existing IA-64 CTest failures remain reproducible
on the accepted LOONGARCH-5 baseline.

Starting branch `LOONGARCH64`, HEAD
`22e06110a51ea72422d3ed1479f7f97b9ad3a3ef`.
Implementation commit `e542e2636841694e859891651c048076352f4f99`.
The documentation closure commit containing this report and the phase marker
is the ending HEAD. Its identity is recorded by Git.

| Gate | Evidence |
|---|---|
| A | PASS — LOONGARCH-1 through -5 rerun with the new backend |
| B | PASS — GNU assembly of 56 probes and 1,344 register encodings, plus three unsupported neighbors |
| C | PASS — word low and signed/unsigned high products, including sign extension |
| D | PASS — doubleword products and independent bit-serial 128-bit oracle |
| E | PASS — signed quotients, remainder polarity and overflow |
| F | PASS — unsigned quotients and remainders, including word sign extension |
| G | PASS — boundaries, aliases, r0, upper word bits, zero divisors and overflow |
| H | PASS — production VM at 0x10000 and 0x20000, 176 retirements each, checksum 0xb196 |
| I | PASS — 436 QEMU boundaries per configuration, 20 zero-divisor cases classified separately, zero unexplained differences |
| J | PASS — 17 workload snapshot points and an exceptional-operand snapshot, with disk replay for both |
| K | PASS — Debug and Release qualification and regression runs, with two authenticated IA-64 baseline failures per configuration |
| L | PASS — fixture hashes, build provenance, local commits and Git integrity recorded |

## Instructions and arithmetic

The fourteen additions are MUL.W, MULH.W, MULH.WU, MUL.D, MULH.D,
MULH.DU, DIV.W, DIV.WU, DIV.D, DIV.DU, MOD.W, MOD.WU, MOD.D and MOD.DU.
All use mask `ffff8000`, with rd at bits 4:0, rj at 9:5 and rk at 14:10.

| Instruction | Value |
|---|---|
| MUL.W | 001c0000 |
| MULH.W | 001c8000 |
| MULH.WU | 001d0000 |
| MUL.D | 001d8000 |
| MULH.D | 001e0000 |
| MULH.DU | 001e8000 |
| DIV.W | 00200000 |
| MOD.W | 00208000 |
| DIV.WU | 00210000 |
| MOD.WU | 00218000 |
| DIV.D | 00220000 |
| MOD.D | 00228000 |
| DIV.DU | 00230000 |
| MOD.DU | 00238000 |

The [Loongson reference manual](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html)
sections 2.2.1.11 and 2.2.1.13 define the arithmetic. Word results,
including unsigned high products and unsigned division results, are sign
extended. The high doubleword product uses four unsigned 32-bit limbs;
Signed high products apply two's-complement corrections. Division uses
unsigned magnitudes and restores the quotient or remainder sign, giving
truncation toward zero and the dividend's remainder sign.

The manual permits any result for a zero divisor without an exception.
guideXOS returns zero for both quotient and remainder. Signed MIN / -1
returns MIN and remainder zero at the operand width. The doubleword
overflow result is the chosen wrapping behavior and agrees with QEMU;
no unsafe host signed division is performed. Source operands are read
before destination writes and r0 remains immutable.

## Test evidence

Each configuration runs 3,159,699 new checks, including 1,477,504
exhaustive and boundary cases and 57,344 randomized cases. The previous
4,374,975 checks remain, for 7,534,674 combined checks per configuration.
The xorshift64 seed is 0x79bde1352468ac01. A bit-serial 128-bit product
oracle is independent of the production limb helper. Signed division
uses guarded native signed arithmetic in the test oracle. Separate
quotient/remainder checks verify the identity, magnitude bound and
polarity. The identity seed is 0x13e594af9c7702b1.

The freestanding workload terminates at the host-observed `multiply_done` boundary. It stores eight products, calculates signed word
and unsigned doubleword quotients and remainders, uses both high
doubleword products and takes both branch outcomes. The independent
Python model yields 0xb196. Both placements retire 176 instructions.
The QEMU comparison checks all 32 GPRs, PC, instruction words, step
order, stores and initial/final memory and state. QEMU single steps
supply the retirement count. Zero-divisor destination values are
excluded from architectural comparison and the guideXOS policy is
checked separately. Signed minimum/-1 cases agree with QEMU.

Snapshot replay compares trace tails and memory at 17 workload points
covering high multiplication, division, remainder, branch and store
boundaries. An additional snapshot covers overflow and zero divisors.
Both the workload and exceptional cases also replay from disk.
Checkpoint formats and existing compatibility tests remain unchanged.

## Reference identities

| Executable | SHA-256 |
|---|---|
| GNU assembler 2.42 | `e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d` |
| GNU objdump 2.42 | `ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5` |
| QEMU 8.2.2 la464 | `4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596` |
| GDB 15.1 | `0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07` |

| Fixture | SHA-256 |
|---|---|
| ops | `7d8ec7178c3aa39b4f0e07d38d6c6451976fe9c3337591d483db7c6485e8d650` |
| registers | `e8fb07ac5b990bc5f08acd39d944a943446a8e91b1f5f3e00de0348945396162` |
| probe | `e0290e1a1a5fd83f7dea01a62d81f8bba320fa82ef63c2b9c8da9e4ac7419e4f` |
| workload | `08581a0fd99fefcc4bc1b31468f6e0088302aef9f0091824d046a10ab949e7e2` |

Assembly, disassembly, ELF files, traces, snapshots and logs are retained
under `E:/CodexArtifacts/guideXOS_Hypervisor/phase-loongarch6-22e0611-20261220`.
The fixture scripts document reproduction.

## Builds and regressions

Debug uses MinGW GNU C++ 15.2.0 with -O0 -g and Release uses -O3.
Both use C++20, -UNDEBUG, -Wall, -Wextra and -Wpedantic for the
modified sources. The production object and changed test harnesses were
compiled independently. Unchanged clean phase-3 objects were reused
after source blob and SHA-256 verification. The verified object manifests
are retained with the build logs. Unchanged non-LA CTest executables
were copied from the accepted phase-5 build. The LA tests and VM
checkpoint harness were linked against the new production object.

The final full CTest runs passed 16 of 18 tests in Debug and 16 of 18 in Release.
The new suite and all five previous LA suites passed in both configurations.
The first full CTest runs exposed a stale unsupported-control expectation
for MUL.D in the phase-4 test. It was corrected and both configurations
were rebuilt. The two IA-64 failures reproduce in both configurations
using the accepted phase-5 executables: SyscallTests at
`dispatcher.IsSyscallInstruction(syscallBreak)` and DebuggerTests at
`controlFlow.currentSlot == 1`. No failures were suppressed.

## Remaining scope

MULW.D.W and MULW.D.WU remain unsupported. Privileged execution, CSRs,
MMU/TLB, architectural exception delivery, atomics, barriers, floating
point, vectors, devices, SMP, ELF loading, firmware and Linux boot remain
deferred. The naturally aligned ordinary-RAM profile is unchanged.

Recommend LOONGARCH-7 qualify basic bit-manipulation instructions,
starting with EXT.WB/WH, CLO/CLZ and CTO/CTZ word and doubleword forms.
