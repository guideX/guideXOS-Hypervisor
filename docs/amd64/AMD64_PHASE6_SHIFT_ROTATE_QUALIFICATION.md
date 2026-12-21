# AMD64-6 shift and rotate qualification

**AMD64_SHIFT_ROTATE_ACCEPTED**

## Revisions

The starting commit was `f58a4cbac0e3ae021a13ae944701c914404cef9e` on AMD64. The AMD64-5 implementation commit `95646b9241ac697066600394e403e0b72e4d4af5` and its closure commit were intact. The working tree was clean and the cached upstream matched at entry.

The implementation and evidence ending commit is `366ac136577fe65ad8a5e808e3e9d5809ad716a4`. The following closure commit records this report, the profile, inventory and AMD64 marker. The shared .phase marker remains unchanged.

## Encodings and references

The production decoder supports D0/D1 with implicit one, D2/D3 with CL and C0/C1 with imm8. The byte forms use 8 bits. The other forms use 16, 32 or 64 bits according to operand override and REX.W. Extensions /0, /1, /2, /3, /4, /5 and /7 select ROL, ROR, RCL, RCR, SHL/SAL, SHR and SAR respectively. The undocumented /6 encoding is rejected.

The primary references are the SAL/SAR/SHL/SHR and RCL/RCR/ROL/ROR entries in [Intel SDM Volume 2](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html). The [AMD APM Volume 3](https://docs.amd.com/v/u/en-US/24594_3.37) provides additional context. The profile rejects LOCK and the previously unsupported prefixes.

## Counts and flags

The raw count is captured from the decoded immediate or entry CL. Masking uses 31 for 8/16/32 bits and 63 for 64 bits. ROL/ROR reduce the masked count modulo the operand width. RCL/RCR rotate the operand and entry CF as a ring of width plus one. The implementation uses single-bit unsigned steps to avoid oversized host shifts.

A zero masked count preserves flags. Register destinations still receive the width-specific write, including clearing the upper half of a 32-bit register. Native execution verified this behavior. A memory destination still requires write access. A Windows protection probe observed write access violations for read-only and inaccessible pages at counts 0, 1 and 32 for a byte SHL.

For nonzero shifts, SF, ZF and PF follow the result. CF is defined for SAR and for SHL/SHR when the count is below the operand width. OF is defined for masked count one. SHL uses the result sign XOR CF, SHR uses the original sign and SAR clears OF. AF is undefined.

Rotates preserve SF, ZF, PF and AF. CF follows the rotated result or carry ring. ROL/ROR update CF even for a nonzero masked count that completes a full rotation. OF is defined for masked count one. Left rotates use the result sign XOR CF and right rotates use the top two result bits. Undefined OF and undefined shift CF retain their entry values. Undefined bits are excluded from native equality checks. Unrelated RFLAGS bits are preserved.

Operands, count and carry are captured before writing. Checked ordinary-RAM writes finish before flags are committed. Failed accesses preserve registers, flags, RIP, RAM and retirement accounting. Tests cover cross-page access and fetch, permissions, unmapped and noncanonical addresses, truncated immediates, and instruction/destination overlap. MMIO atomicity and architectural exception delivery remain outside the profile.

## Independent qualification

The Windows host was an Intel Core i5-10500, processor ID BFEBFBFF000A0653. NASM 2.16.03 assembled the native oracle and guest fixtures. GNU objdump 2.46.0.20260210 independently disassembled 2,017 encodings across 7,339 bytes. The production decoder checked each instruction length, operation, width, destination, count source and SIB addressing. The [manifest](AMD64_PHASE6_ENCODING_MANIFEST.tsv) and [disassembly](AMD64_PHASE6_ENCODING_DISASSEMBLY.txt) retain the evidence.

The Win64 assembly oracle executes host instructions and captures RFLAGS immediately. Byte immediate cases use a separate instruction for every immediate value. CL cases execute native CL forms. Wider and memory cases use native CL execution with equivalent counts. The oracle uses no emulator arithmetic or flag helpers.

Each configuration passed 2,359,296 exhaustive comparisons and 40,320 directed and randomized comparisons. Exhaustive cases cover all byte values and counts, both CL and immediate forms, both initial flag polarities and both carry states for RCL/RCR. Wider cases include 0, 1, width boundaries, 31, 32, 33, 63, 64, 65 and 255, register and unaligned cross-page RAM forms. The xorshift seed is `0x3c6ef372fe94f82b`. Directed tests cover high bytes, REX byte aliases, extended registers, CL destination and address aliases, and 15-byte instruction limits.

## Production workloads

| Workload | Retired | Checkpoints |
|---|---:|---:|
| Packed field extraction | 10 | 0 |
| Packed field construction | 9 | 0 |
| Signed arithmetic shifts | 8 | 0 |
| Rotate round trip | 7 | 0 |
| Carry rotation and ADC | 11 | 3 |
| Memory shifts and rotates | 7 | 2 |
| Flag-driven variable-count loop | 38 | 2 |

The same NASM sources produce native and guest bodies. The production VM compares all GPRs, defined final flags, data and stack contents with native execution. Stack and data addresses are normalized, and the outer return address is excluded from stack comparison. Seven checkpoints cover entry carry, outgoing carry, ADC, memory operations, a shift-dependent branch and the variable-count loop. Restored execution matches uninterrupted serialized CPU state, RAM and retirement accounting. The snapshot format is unchanged.

## Regression and acceptance

Debug and Release passed AMD64-1 through AMD64-6. Release used `-O3` without `NDEBUG`. CMake 4.3.1, GNU C++ 15.2.0 and Python 3.12.10 were used.

Full CTest passed 11/13 in each configuration. SyscallTests failed at `dispatcher.IsSyscallInstruction(syscallBreak)` line 81 and DebuggerTests at `controlFlow.currentSlot == 1` line 40. Isolated shared ISA passed 83/92 in each configuration. The nine failures and both CTest failures matched the starting revision in exit code and assertion. All result records also matched the accepted AMD64-5 records. The runner compiles the starting AMD64 plugin and links unchanged shared production objects. No unrelated architecture or test assertions were changed.

Evidence is retained in the Debug and Release [shared ISA](AMD64_PHASE6_DEBUG_BASELINE_RESULTS.json) and [Release shared ISA](AMD64_PHASE6_RELEASE_BASELINE_RESULTS.json) records, plus the [Debug CTest](AMD64_PHASE6_DEBUG_CTEST_BASELINE_RESULTS.json) and [Release CTest](AMD64_PHASE6_RELEASE_CTEST_BASELINE_RESULTS.json) records.

| Gate | Result | Evidence |
|---|---|---|
| A | PASS | AMD64-1 through AMD64-5 suites |
| B | PASS | Shift opcode groups and widths |
| C | PASS | Rotate opcode groups and widths |
| D | PASS | Count masks and rotation rings |
| E | PASS | SHL/SAL native comparisons |
| F | PASS | SHR native comparisons |
| G | PASS | SAR native comparisons |
| H | PASS | ROL/ROR native comparisons |
| I | PASS | RCL/RCR with both carry states |
| J | PASS | Defined masks and preserved flags |
| K | PASS | Width and alias tests |
| L | PASS | Checked RAM and precise failure tests |
| M | PASS | 2,017 NASM/objdump encodings |
| N | PASS | 2,399,616 native comparisons per configuration |
| O | PASS | Seven production workloads |
| P | PASS | Seven restored checkpoints |
| Q | PASS with baseline exceptions | Debug and Release regression results |
| R | PASS | Report, profile, inventory, marker and evidence |

## Reproduction

From a Windows MinGW-w64 shell with NASM, objdump, Python, CMake and Ninja on PATH

```powershell
cmake -S . -B build-amd64-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake -S . -B build-amd64-release -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O3'
foreach ($build in @('build-amd64-debug','build-amd64-release')) {
    cmake --build $build --target test_amd64
    python tools/build_amd64_regression_local.py $build
    ctest --test-dir $build --output-on-failure
    python tools/run_amd64_phase6_shared_isa.py $build
}
```

CTest returns nonzero for the two authenticated failures. The shared runner checks the accepted AMD64-5 records and requires the starting commit in local Git history.

## Limits and next phase

SHLD/SHRD, bit test and scan instructions, multiplication and division, extended moves, conditional moves, SETcc and BMI remain deferred. Paging, exception delivery, privileged operations, SIMD, floating point, LOCK and boot compatibility remain outside this profile. AMD64-7 should qualify SHLD/SHRD with independent count, flag, alias and memory tests. No firmware or operating-system compatibility is established.

## Repository synchronization

The SSH push to `origin/AMD64` failed with `git@github.com: Permission denied (publickey).` The two local commits were retained. The branch was two commits ahead and zero behind the cached upstream. Remote SHA identity remains unverified. No credentials were changed and no force push was attempted.
