# AMD64-5 register and memory integer qualification

## Revisions and scope

The starting revision is `97dc32a15e787962efe0c7296eb623c08acc5927` on branch `AMD64`. The working tree and tracking branch matched at inspection. The accepted starting outcome was AMD64_IMMEDIATE_INTEGER_ACCEPTED.

The implementation and qualification evidence commit is `95646b9241ac697066600394e403e0b72e4d4af5`. The subsequent closure commit contains this report, the profile, inventory and AMD64 phase marker. The shared phase marker is unchanged.

**AMD64_REGISTER_MEMORY_INTEGER_ACCEPTED**. All required gates passed with the authenticated baseline exceptions below.

The production decoder supports ADD, OR, ADC, SBB, AND, SUB, XOR and CMP in both ModR/M directions, using opcode families 00–03 through 38–3B at intervals of eight. INC and DEC use FE/FF /0 and /1. NOT and NEG use F6/F7 /2 and /3. TEST uses 84/85. All support byte, word, doubleword and quadword operands as defined. Immediate TEST remains unsupported. FF /2, /4 and /6 retain their existing meanings.

The Intel SDM Volume 2 instruction entries and instruction encoding tables are the primary reference. See the [Intel manuals](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html), Volumes 2A and 2B, and the [AMD64 APM Volume 3](https://docs.amd.com/v/u/en-US/24594_3.37).

## Semantics and failure handling

The existing unsigned ALU calculates arithmetic flags. ADC and SBB consume entry CF. INC and DEC retain CF, NEG subtracts from zero, and NOT leaves flags unchanged. CMP and TEST leave operands unchanged. Logical operations and TEST clear CF and OF, calculate PF, ZF and SF, and preserve undefined AF deterministically. Native comparisons mask AF for these operations.

Operands and effective addresses use entry state. Register writes preserve unaffected bits at 8 and 16 bits and zero-extend 32-bit results. Checked ordinary-RAM writes complete before flag updates. Failed accesses leave state and retirement unchanged. The profile makes no MMIO atomicity or architectural exception-delivery guarantee. LOCK remains unsupported.

## Independent qualification

The Win64 NASM oracle executes host instructions with explicitly initialized flags and captures the result and RFLAGS. It uses no emulator arithmetic or flag helpers. Each configuration checks 722,944 exhaustive cases and 43,008 directed and randomized cases. The exhaustive set covers all byte operand pairs, both incoming CF values for ADC and SBB, and all unary byte inputs with both CF values. The wider matrix covers both register directions, memory source and destination, boundaries and deterministic random values. The xorshift seed is `0xbb67ae8584caa73b`.

NASM and GNU objdump independently verify 206 instruction boundaries in 965 bytes. The production decoder checks lengths, mnemonics, register selection, widths and SIB addressing against the generated manifest. The [disassembly](AMD64_PHASE5_ENCODING_DISASSEMBLY.txt) and [manifest](AMD64_PHASE5_ENCODING_MANIFEST.tsv) retain the encoding evidence. Directed tests cover high-byte and REX aliases, address aliasing, instruction overlap, prefix ordering, the 15-byte limit, invalid extensions and truncated fetches. Cross-page tests exercise read-only, inaccessible and unmapped memory, noncanonical addresses and failed VM retirement.

The host was an Intel Core i5-10500, GenuineIntel processor ID `BFEBFBFF000A0653`. The tools were NASM 2.16.03, GNU objdump 2.46.0.20260210, CMake 4.3.1, GNU C++ 15.2.0 and Python 3.12.10. QEMU was unavailable on PATH.

## Production workloads and continuation

| Workload | Retired | Checkpoints |
|---|---:|---:|
| Register array sum, 5050 | 503 | 0 |
| Search found, index 2 | 20 | 0 |
| Search missing, all ones | 36 | 0 |
| Multiword carry and borrow | 18 | 3 |
| Unary counter, CF preserved | 23 | 1 |
| Bit masks and TEST branch | 12 | 1 |
| Memory arithmetic | 10 | 2 |

NASM assembles the guest and native workload bodies from the same source. The production VM executes the guest bytes. Tests compare all GPRs with normalized stack and data addresses, defined status flags, data and stack memory. The outer return address is excluded from the stack comparison. Snapshots around carry, borrow, preserved CF, TEST and memory arithmetic resume with identical serialized CPU state, RAM and retirement accounting. The snapshot format is unchanged.

## Regression and acceptance

Debug used `-g`. Release used `-O3` without `NDEBUG`, retaining assertion coverage. Both configurations passed the AMD64-1 through AMD64-5 suites, including 311 foundation checks and 7,834 effective-address cases.

Full CTest passed 11/13 in both configurations. SyscallTests failed at `dispatcher.IsSyscallInstruction(syscallBreak)`, line 81. DebuggerTests failed at `controlFlow.currentSlot == 1`, line 40. Both returned exit 3 with the same assertions on the starting revision and candidate.

Isolated shared ISA testing passed 83/92 in both configurations. All nine failures matched the starting revision in exit code and assertion, and all 92 results matched the accepted AMD64-4 records. The ordinary ISA test stops at the inherited IA-64 NaT serialization assertion. The [Debug](AMD64_PHASE5_DEBUG_BASELINE_RESULTS.json) and [Release](AMD64_PHASE5_RELEASE_BASELINE_RESULTS.json) records retain the isolated results. The [Debug CTest](AMD64_PHASE5_DEBUG_CTEST_BASELINE_RESULTS.json) and [Release CTest](AMD64_PHASE5_RELEASE_CTEST_BASELINE_RESULTS.json) records retain the two other exceptions.

The baseline runner compiles the AMD64 plugin from the starting commit and links it with the unchanged shared production objects. Build-local regression helpers work around existing MinGW link omissions. No unrelated architecture or test assertions were changed.

The SSH push to `origin/AMD64` failed with `git@github.com: Permission denied (publickey).` The local commits are retained. Remote SHA identity could not be verified because SSH authentication failed. No force push or authentication bypass was used.

| Gate | Result | Evidence |
|---|---|---|
| A | PASS | AMD64-1 through AMD64-4 suites |
| B | PASS | 206 independently assembled and disassembled boundaries |
| C | PASS | Register-direct native comparisons |
| D | PASS | Memory-source comparisons |
| E | PASS | Checked memory-destination comparisons |
| F | PASS | Defined arithmetic flags against native execution |
| G | PASS | ADC and SBB with both incoming CF values |
| H | PASS | INC and DEC preserve CF |
| I | PASS | NEG and NOT native comparisons |
| J | PASS | CMP and TEST preserve operands |
| K | PASS | Width, REX, high-byte and address alias tests |
| L | PASS | Precise ordinary-RAM failure tests |
| M | PASS | NASM and GNU objdump |
| N | PASS | 765,952 native cases per configuration |
| O | PASS | Seven production workload runs |
| P | PASS | Seven continuation checkpoints per configuration |
| Q | PASS with baseline exceptions | Debug and Release CTest and isolated ISA |
| R | PASS | Report, profile, inventory, marker and committed evidence |

## Reproduction

Run from a Windows MinGW-w64 shell with NASM, GNU objdump, Python, CMake and Ninja on PATH.

```powershell
cmake -S . -B build-amd64-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake -S . -B build-amd64-release -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O3'
cmake --build build-amd64-debug --target test_amd64
cmake --build build-amd64-release --target test_amd64
python tools/build_amd64_regression_local.py build-amd64-debug
python tools/build_amd64_regression_local.py build-amd64-release
ctest --test-dir build-amd64-debug --output-on-failure
ctest --test-dir build-amd64-release --output-on-failure
python tools/run_amd64_phase4_shared_isa.py build-amd64-debug 97dc32a15e787962efe0c7296eb623c08acc5927
python tools/run_amd64_phase4_shared_isa.py build-amd64-release 97dc32a15e787962efe0c7296eb623c08acc5927
```

CTest returns nonzero for the two authenticated exceptions. The isolated runner requires the starting commit in local Git history.

## Limits and next phase

Immediate TEST, shifts and rotates, bit operations, multiplication and division, extended moves, conditional moves and SETcc remain unsupported. Paging, architectural exception delivery, privileged operations, SIMD, floating point, LOCK and boot compatibility remain outside the profile.

AMD64-6 should qualify shifts and rotates, including count masking, zero-count behavior, defined flag handling and checked memory destinations. Integer workloads establish no firmware or operating-system compatibility.
