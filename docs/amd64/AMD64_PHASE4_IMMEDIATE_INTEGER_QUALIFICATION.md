# AMD64-4 immediate integer qualification

## Outcome and revisions

**AMD64_IMMEDIATE_INTEGER_ACCEPTED**. All required gates passed with the authenticated shared regression exceptions below.

Starting commit `f508162b5af425162cee52fcbe70296f1c66661b`, branch `AMD64`, clean and matched the remote. Ending implementation and test evidence commit `0217a025f245a5ab68cee0b6d29dc299206a266a`. The subsequent closure commit contains this report, the profile, inventory and AMD64 phase marker. The shared `.phase` remains unchanged.

## Implementation

The production decoder accepts Group 1 `80 /0?7 ib`, `81 /0?7 iw/id` and `83 /0?7 ib`, and the accumulator opcodes listed in the [inventory](AMD64_INSTRUCTION_SUPPORT.md). The selector order is ADD, OR, ADC, SBB, AND, SUB, XOR, CMP. Operand sizes are 8, 16, 32 and 64 bits where defined. REX.W selects 64 bits, with sign extension of imm32. The 83 form sign-extends imm8. Opcode 82 and LOCK remain unsupported.

The existing ModR/M, SIB and RIP-relative decoder supplies the destination. RIP-relative evaluation uses the end of the complete instruction. Legacy high-byte aliases and REX low-byte aliases retain the existing register rules. The arithmetic uses unsigned width-masked results. ADC and SBB consume entry CF. CMP leaves the destination unchanged.

CF, PF, AF, ZF, SF and OF are calculated for arithmetic and comparison. Logical operations clear CF and OF and calculate PF, ZF and SF. Undefined AF is preserved deterministically and excluded from native agreement checks. Unrelated flags are preserved. Checked RAM writes precede flag changes. Failed operations preserve architectural state and retirement accounting.

## Architectural references

- [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html), Volume 2 instruction entries ADD, OR, ADC, SBB, AND, SUB, XOR and CMP, and instruction encoding.
- [AMD64 APM Volume 3](https://docs.amd.com/v/u/en-US/24594_3.37), instruction encoding and the corresponding general-purpose instruction entries.

## Independent qualification

Windows native reference ran on Intel Core i5-10500, GenuineIntel processor ID `BFEBFBFF000A0653`. The NASM Win64 oracle executes hardware instructions on independent register operands and captures RFLAGS. It does not call emulator arithmetic helpers. The comparison checks the full destination, defined status flags, unaffected flags, an unrelated register and RIP.

Each configuration passed 655,360 exhaustive byte cases, including both carry states for ADC and SBB, and 33,792 directed and deterministic randomized cases across 8, 16, 32 and 64 bits. The xorshift seed is `0x6a09e667f3bcc909`. Boundary values include signed extrema and unsigned wraparound. Register, accumulator and Group 1 forms are exercised.

NASM 2.16.03 and GNU objdump 2.46.0.20260210 verified 264 independently assembled instruction boundaries in 1,544 bytes. The verifier checks opcode, group selector, immediate bytes, mnemonic and boundaries. The production decoder checks widths, lengths, mnemonic and decoded immediate against the manifest. [Encoding listing](AMD64_PHASE4_ENCODING_DISASSEMBLY.txt) and [workload listing](AMD64_PHASE4_WORKLOAD_DISASSEMBLY.txt) retain the disassembly. QEMU was unavailable on the host.

Memory tests cover aligned and unaligned access, page crossings, read-only CMP, denied and unmapped writes, noncanonical addresses, instruction overlap, RIP-relative immediates, SIB aliasing, truncated and cross-page fetches, unsupported prefixes and opcode 82. A rejected VM read-modify-write preserves registers, flags, RIP, RAM and both instruction and cycle counters.

## Production workloads and snapshots

| Workload | Result | Retired | Continuation checkpoints |
|---|---|---:|---:|
| Immediate loop | 5050 | 404 | 0 |
| Nested stack frames | 42, original RSP restored | 19 | 1 |
| Multiword arithmetic | Carry and borrow propagated, then cleared | 17 | 2 |
| Memory arithmetic | 86, comparison succeeds | 10 | 1 |
| Flag-driven branches | 1, signed and unsigned branches succeed | 15 | 1 |

NASM produces guest binaries and Win64 native bodies from the same sources. Guest bytes match the checked binaries. The production VM executes the guest code. Native comparisons cover all GPRs, defined status flags, data and stack memory, with host addresses normalized and the outer return address excluded. Snapshots capture established CF, the boundary before ADC, CMP before Jcc, an active stack frame and memory arithmetic. Restored execution matches uninterrupted RAM, serialized CPU state, instruction counts and cycles. Snapshot format is unchanged.

## Acceptance matrix

| Gate | Result | Evidence |
|---|---|---|
| A | PASS | AMD64-1/2/3 regression suites |
| B | PASS | 80/81/83 selectors and negative decoding |
| C | PASS | All eight accumulator forms |
| D | PASS | Widths and immediate extension |
| E | PASS | Native ADD/SUB flag comparisons |
| F | PASS | Native ADC/SBB with both carry states |
| G | PASS | Logical defined flags and deterministic AF policy |
| H | PASS | CMP destination preservation and read-only memory |
| I | PASS | Partial, high-byte, REX and extended registers |
| J | PASS | Checked memory and precise failures |
| K | PASS | NASM and objdump, 264 encodings |
| L | PASS | Native hardware, 689,152 cases per configuration |
| M | PASS | Five production workloads and native comparisons |
| N | PASS | Five memory-backed continuation checkpoints |
| O | PASS with baseline exceptions | Debug and optimized Release regressions |
| P | PASS | Profile, inventory, report, marker and committed evidence |

## Regression and baseline exceptions

CMake 4.3.1, Ninja, GNU C++ 15.2.0, MinGW-w64, Python 3.12.10. Debug used `-g`. Release used `-O3` without `NDEBUG`, keeping assertions active.

Both configurations passed 311 foundation checks, 7,834 effective-address cases, the AMD64-3 control suite and the AMD64-4 suite. Full CTest passed 11/13 in both configurations. SyscallTests failed at `dispatcher.IsSyscallInstruction(syscallBreak)`, line 81. DebuggerTests failed at `controlFlow.currentSlot == 1`, line 40. Both failures returned exit 3 on the accepted baseline and candidate.

The ordinary ISA test exited 3 at the IA-64 NaT serialization assertion, line 1551, on baseline and candidate. Isolated execution ran 92 functions per configuration, with 83 passes and nine failures. All nine exit codes and assertion expressions and lines matched the accepted starting revision. The [Debug](AMD64_PHASE4_DEBUG_BASELINE_RESULTS.json) and [Release](AMD64_PHASE4_RELEASE_BASELINE_RESULTS.json) records contain the comparisons. The baseline runner compiles the AMD64 implementation from the starting commit and links it with the unchanged shared production objects.

Existing MinGW link omissions affect the default all-target build. The Debug CTest executables used the established build-local relinker. The Release regression helper reused the corresponding production objects from the AMD64 target and linked the original test entry points. No test assertions or unrelated architecture sources were changed.

## Reproduction

Run from the repository root in a MinGW-w64 Windows shell with NASM and objdump on PATH.

```powershell
cmake -S . -B build-amd64-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake -S . -B build-amd64-release -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O3'
python tools/verify_amd64_phase4_encodings.py
cmake --build build-amd64-debug --target test_amd64
cmake --build build-amd64-release --target test_amd64
python tools/build_amd64_regression_local.py build-amd64-debug
python tools/build_amd64_regression_local.py build-amd64-release
ctest --test-dir build-amd64-debug --output-on-failure
ctest --test-dir build-amd64-release --output-on-failure
python tools/run_amd64_phase4_shared_isa.py build-amd64-debug
python tools/run_amd64_phase4_shared_isa.py build-amd64-release
```

The shared ISA runner requires the starting commit in local Git history. The ordinary ISA executable can be run separately to reproduce its baseline assertion. The CTest command returns nonzero for the two authenticated exceptions.

## Limits and next phase

The profile excludes architectural exception delivery, paging, mode transitions, interrupt controllers, MMIO atomicity, LOCK, SIMD, floating point, multiplication, division and boot compatibility. Memory-backed VM snapshots are qualified. The separate IA-64 full-machine checkpoint codec remains outside this profile.

AMD64-5 is next. A focused expansion of register-to-register integer operations is recommended, with independent native flag and alias qualification. Its exact scope remains to be selected.
