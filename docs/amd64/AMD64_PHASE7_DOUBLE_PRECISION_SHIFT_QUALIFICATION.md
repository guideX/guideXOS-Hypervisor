# AMD64-7 double-precision shift qualification

**AMD64_DOUBLE_PRECISION_SHIFT_ACCEPTED**

## Revisions

Starting revision `cdcc667dfa5e907da77b5b1984404626d81b6e64` on AMD64 was clean, two commits ahead and zero behind cached origin/AMD64. The AMD64-6 qualification and phase markers were verified. Implementation revision: 6f53cd88db402bedf755a776916fd23d0d09182e. The following documentation commit closes the phase. The shared .phase marker remains unchanged.

## Instruction semantics

The primary references are SHLD and SHRD in [Intel SDM Volume 2](https://cdrdv2-public.intel.com/671110/325383-sdm-vol-2abcd.pdf), and the [Intel manual index](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).

| Instruction | Immediate | CL |
|---|---|---|
| SHLD | 0F A4 /r ib | 0F A5 /r |
| SHRD | 0F AC /r ib | 0F AD /r |

ModR/M.reg selects the source, extended by REX.R. ModR/M.r/m selects the destination or its address, with REX.B and REX.X applied as appropriate. Operand sizes are 16 with 66, 32 by default and 64 with REX.W. REX.W takes precedence. The decoder consumes the immediate before calculating RIP-relative addresses. The 15-byte limit and checked fetch path remain in effect. There is no byte form.

Counts are masked with 31 for 16/32 bits and 63 for 64 bits. For counts from one through the operand width, the result combines the shifted destination and the appropriate source bits. A count equal to the width copies the source and sets CF from the last destination bit shifted out. For a masked count greater than the width, the result and all six status flags are undefined. The emulator preserves the entry destination value and flags. The only reachable case is 16-bit counts 17 through 31. All shifts use unsigned arithmetic and the full-width case avoids shifting by the host width.

A zero masked count preserves flags. Native tests confirmed that a 32-bit register destination still clears its upper half. Memory destinations still require write permission, including at zero count. For nonzero defined counts, CF records the last bit shifted out, SF/ZF/PF describe the result, and OF is the sign change for count one. AF and multi-bit OF retain their entry values. Other RFLAGS bits are preserved.

All inputs are captured before the destination is written. Checked ordinary-RAM writes complete before flags and RIP are committed. Failures preserve destination, flags, RIP and retirement accounting. The Windows protection probe observed write access violations for both instructions on read-only pages at counts 0, 1 and 64, and no faults on writable pages. Inaccessible pages also faulted. MMIO atomicity and guest exception delivery remain outside the profile.

## Independent encoding and native evidence

NASM 2.16.03 assembled the matrix and GNU objdump 2.46.0.20260210 disassembled it. The verifier and production decoder checked 5,472 encodings across 29,568 bytes. The [manifest](AMD64_PHASE7_ENCODING_MANIFEST.tsv) and [disassembly](AMD64_PHASE7_ENCODING_DISASSEMBLY.txt) retain the evidence. Cases cover all register pairs, extended SIB addressing, signed displacement and RIP-relative resolution, both count forms and all widths. Directed negative tests cover unsupported prefixes, adjacent opcodes, truncated fields and instruction length limits.

The Windows host was an Intel Core i5-10500, processor ID BFEBFBFF000A0653. GNU C++ 15.2.0, CMake 4.3.1 and Python 3.12.10 were used. A Win64 NASM oracle executes real SHLD/SHRD instructions and captures RFLAGS immediately. Each immediate count has its own instruction. The oracle contains no emulator arithmetic helpers.

| Instruction | Width | Cases | Compared flag bits | Undefined cases |
|---|---:|---:|---:|---:|
| SHLD | 16 | 25,280 | 56,768 | 11,776 |
| SHLD | 32 | 25,984 | 107,520 | 0 |
| SHLD | 64 | 27,392 | 112,768 | 0 |
| SHRD | 16 | 25,280 | 56,768 | 11,776 |
| SHRD | 32 | 25,984 | 107,520 | 0 |
| SHRD | 64 | 27,392 | 112,768 | 0 |
| Total | | 157,312 | 554,112 | 23,552 |

Counts cover all 256 values in both forms and register and memory destinations. Directed operands include zero, all ones, single bits, alternating patterns, signed extrema and distinct values. Both flag polarities and deterministic xorshift operands use seed `0x7a12d4e9b63c508f`. The comparison mask is 0x8d5 for zero, 0x8c5 for one, 0x0c5 for other defined counts, and zero above the width. Undefined results and flags are excluded from native equality. Emulator policy is checked separately. An additional 233 native comparisons cover register and address aliases, instruction overlap and memory alignment.

## Production workloads and continuation

The same NASM source produces native and guest bodies. The production VM compares all GPRs, final defined flags, data and stack with native execution. Host stack and data pointers are normalized for comparison. Restored snapshots match uninterrupted CPU state, RAM and retirement accounting.

| Workload | Retired | Checkpoints |
|---|---:|---:|
| Multiword left | 8 | 2 |
| Multiword right | 8 | 2 |
| Packed fields | 10 | 2 |
| Variable-count loop | 27 | 3 |
| Memory destinations | 7 | 3 |
| Register and address aliases | 14 | 2 |
| Carry and branch consumers | 9 | 3 |

## Regression and gates

Debug and optimized Release passed AMD64-1 through AMD64-7. Full CTest passed 11/13 in both configurations. SyscallTests failed at `dispatcher.IsSyscallInstruction(syscallBreak)` line 81 and DebuggerTests at `controlFlow.currentSlot == 1` line 40. Isolated shared ISA passed 83/92 in both configurations. All nine failures and both CTest failures matched the starting revision and accepted AMD64-6 records in exit code and assertion.

The [Debug shared ISA](AMD64_PHASE7_DEBUG_BASELINE_RESULTS.json), [Release shared ISA](AMD64_PHASE7_RELEASE_BASELINE_RESULTS.json), [Debug CTest](AMD64_PHASE7_DEBUG_CTEST_BASELINE_RESULTS.json) and [Release CTest](AMD64_PHASE7_RELEASE_CTEST_BASELINE_RESULTS.json) records retain the comparisons. Native results are recorded for [Debug](AMD64_PHASE7_DEBUG_NATIVE_RESULTS.txt) and [Release](AMD64_PHASE7_RELEASE_NATIVE_RESULTS.txt).

| Gate | Result | Evidence |
|---|---|---|
| A | PASS | AMD64-1 through AMD64-6 suites |
| B | PASS | SHLD immediate and CL decoding |
| C | PASS | SHRD immediate and CL decoding |
| D | PASS | Width and register matrix |
| E | PASS | Count masking and zero-count native checks |
| F | PASS | SHLD native comparisons |
| G | PASS | SHRD native comparisons |
| H | PASS | Width-equal directed and native cases |
| I | PASS | Undefined count policy and bounded unsigned shifts |
| J | PASS | Per-case defined flag masks |
| K | PASS | Register and address alias tests |
| L | PASS | Checked RAM, fetch and precise failure tests |
| M | PASS | 5,472 independent encodings |
| N | PASS | 157,312 main native cases per configuration |
| O | PASS | Seven production workloads |
| P | PASS | Seventeen snapshot continuations |
| Q | PASS with baseline exceptions | Debug and Release regression |
| R | PASS | Report, profile, inventory and AMD64 marker |

## Reproduction

From a Windows MinGW-w64 shell with NASM, objdump, Python, CMake and Ninja on PATH

```powershell
cmake -S . -B build-amd64-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake -S . -B build-amd64-release -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O3'
foreach ($build in @('build-amd64-debug','build-amd64-release')) {
    cmake --build $build --target test_amd64
    python tools/build_amd64_regression_local.py $build
    ctest --test-dir $build --output-on-failure
    python tools/run_amd64_phase7_shared_isa.py $build
}
```

The build-local regression linker supplies Winsock for existing MinGW test targets. Release uses -O3 without NDEBUG so qualification assertions remain active. The shared runner compiles the starting AMD64 plugin and compares isolated results with the accepted AMD64-6 records.

## Limits and next phase

AMD64-8 should qualify bit test and modification instructions BT/BTS/BTR/BTC. Bit scans, population counts, multiplication and division, extended moves, CMOVcc, SETcc and BMI remain deferred. LOCK, paging, exception delivery, privileged operations, SIMD, floating point and boot compatibility remain outside this profile. No firmware or operating-system compatibility is established.

## Repository synchronization

The SSH push of the implementation commit failed with `git@github.com: Permission denied (publickey).` Git returned 128. At that attempt the branch was three commits ahead and zero behind cached origin/AMD64. Remote identity remains unverified. The documentation closure adds one local commit. No credentials were changed and no force push was attempted.
