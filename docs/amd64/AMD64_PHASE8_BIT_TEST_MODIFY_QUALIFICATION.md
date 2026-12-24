# AMD64-8 bit test and modification qualification

**Outcome: AMD64_BIT_TEST_MODIFY_ACCEPTED**

AMD64-8 implements and qualifies BT, BTS, BTR and BTC in the production AMD64 VM execution path. The acceptance gates pass with the same documented baseline exceptions in the broader IA-64 regression suite.

## Repository and host

- Branch: `AMD64`
- Starting HEAD: `a08c2f3f820439f4decae69a3f0ad11022a89ced`
- Ending implementation and evidence commit: `36976c5fff528271a22c6a2cc2f76042d7cabb7b`.
- Starting cached upstream divergence: four commits ahead, zero behind `origin/AMD64`.
- The unrelated `.phase` marker and the external `E:\CodexArtifacts\guideXOS_Hypervisor` contents were preserved.
- Host CPU: Intel Core i5-10500, processor ID `BFEBFBFF000A0653`.
- Tools: CMake 4.3.1, Ninja 1.13.2, GNU C++ 15.2.0, NASM 2.16.03, GNU objdump 2.46.0.20260210 and Python 3.12.10.

## Encodings and behavior

The supported forms are `0F A3 /r` BT, `0F AB /r` BTS, `0F B3 /r` BTR, `0F BB /r` BTC, and `0F BA /4..7 ib` for the corresponding immediate forms. Operands are 16, 32 or 64 bits. There are no 8-bit forms. Unsupported group extensions `/0..3`, LOCK prefixes, truncated immediates and adjacent unsupported opcodes are rejected.

For a register base, the bit offset is reduced modulo operand width. For a register-offset memory base, the signed bit offset selects a storage unit relative to the decoded effective address: `floor(offset / width) * (width / 8)` bytes are added to that address, and the remainder selects the bit in that unit. Address arithmetic is unsigned modulo 2^64, followed by canonical-range validation. The existing ModR/M and SIB decoder supplies the effective address.

For an immediate memory base, the encoded imm8 selects within the addressed storage unit and is reduced modulo operand width. The CPU does not add an immediate-derived storage-unit displacement. Some assemblers can move high immediate bits into the encoded address displacement; the raw machine bytes, rather than source spelling, define the CPU behavior. The qualification includes raw imm8 encodings above the operand width and retains the NASM/objdump bytes. The primary architectural references are the Intel SDM [BT](https://intel.github.io/SDM/instruction/BT.html), [BTS](https://intel.github.io/SDM/instruction/BTS.html), [BTR](https://intel.github.io/SDM/instruction/BTR.html) and [BTC](https://intel.github.io/SDM/instruction/BTC.html) entries.

CF receives the original selected bit. ZF and all other non-CF bits are preserved. OF, SF, AF and PF are architecturally undefined; the interpreter deterministically preserves their entry values. BTS, BTR and BTC perform checked writes even when the result is unchanged. A failed checked access leaves RAM, flags, RIP and retirement uncommitted. No new persistent CPU state or snapshot format change was needed.

## Independent encoding evidence

NASM and GNU objdump independently checked 5,760 instruction encodings across 28,928 bytes. The matrix covers all eight opcode/group families, all supported widths, all 16 register choices, memory addressing, REX extension, SIB, signed displacements, RIP-relative addressing and immediate values including values above operand width. The recorded [manifest](AMD64_PHASE8_ENCODING_MANIFEST.tsv), [disassembly](AMD64_PHASE8_ENCODING_DISASSEMBLY.txt), [binary](AMD64_PHASE8_ENCODING.bin) and [tool versions](AMD64_PHASE8_TOOL_VERSIONS.txt) retain the emitted bytes.

The production decoder consumes the generated manifest. Directed decoder checks cover operand-size override, REX.W/R/B/X, complete immediate length, truncated immediate fetch, unsupported extensions and LOCK.

## Native reference

The Win64 NASM reference executes the actual BT-family instructions on the host and does not reuse emulator bit-selection, memory-offset or flag helpers. Comparisons check the destination or full controlled memory buffer, CF, ZF and preserved defined flag bits. The directed set covers every register bit position at every width, both selected-bit values, both ZF values, signed positive and negative memory offsets on both sides of the base, multiple storage units, all 256 immediate values, deterministic random operands, register aliasing, address/source aliasing, and R8–R15 aliases.

Debug and optimized Release each completed **28,864 native comparisons** and **1,731,840 defined flag-bit comparisons**. The deterministic xorshift seed was `0x8f12d40ac573b691`.

A contained Windows vectored exception handler captured 12 native qword permission probes: each of BT/BTS/BTR/BTC on PAGE_READONLY, PAGE_NOACCESS and PAGE_READWRITE. BT succeeds on read-only memory; modifying operations fault on read-only memory; no-access reads report a read violation and modifying operations report a write violation; read-write memory succeeds. The emulator also checks read-only, cross-page and unmapped accesses at 16, 32 and 64 bits, unchanged-value write-protection cases, canonicality and address wraparound. No architectural exception delivery or MMIO atomicity is claimed.

## Production workloads and snapshots

NASM assembled each workload as guest bytes and as a native Win64 body. The production VM executed the guest bytes, and results matched the independent host execution in registers, memory and observed CF/ZF. Retirement counts were:

| Workload | Retired | Snapshot continuations |
|---|---:|---:|
| Bitmap membership with BT and JC | 7 | 3 |
| Allocation bitmap with BTS and JC | 8 | 1 |
| Release bitmap with BTR | 6 | 1 |
| BTC toggle and restoration | 6 | 1 |
| Positive and negative multiword bitmap access | 9 | 2 |
| Register operations and aliases | 9 | 1 |
| CF-driven allocation search loop | 22 | 2 |
| **Total** | **67** | **11** |

The 11 continuations include checkpoints before register-offset BT, after BT establishes CF and before its dependent branch, during a multiword operation with a negative offset, after memory modification, and during the allocation loop. A separate four-retirement VM sequence also passed five checkpoint continuations. Every restored snapshot matched uninterrupted execution in serialized CPU state, RAM, RIP, retirement count and cycles.

## Regression results

The `test_amd64` executable passed in Debug and optimized Release with active qualification checks. This includes the AMD64-1 through AMD64-7 suites and AMD64-8.

| Regression | Debug | Release | Baseline comparison |
|---|---:|---:|---|
| Full CTest | 11/13 | 11/13 | Same two accepted failures |
| Isolated shared ISA functions | 83/92 | 83/92 | All results match accepted AMD64-6 records |
| Shared ISA baseline differences | 0 | 0 | — |

`SyscallTests` retains the accepted assertion at `test_syscall_dispatcher.cpp:81` (`dispatcher.IsSyscallInstruction(syscallBreak)`). `DebuggerTests` retains the accepted assertion at `test_debugger.cpp:40` (`controlFlow.currentSlot == 1`). The AMD64-7 shared regression runner rebuilt these cases against the accepted plugin revision and verified matching exit codes and assertions. The other nine shared ISA failures also match the accepted baseline.

## Gate matrix

| Gate | Result | Evidence |
|---|---|---|
| A — AMD64-1 through AMD64-7 preservation | PASS | Focused suite and isolated regressions match the accepted baseline |
| B — Register-offset decoding | PASS | Four opcode families, widths, REX and ModR/M matrix |
| C — Immediate-offset decoding | PASS | Group `/4..7`, all imm8 values, invalid extensions rejected |
| D — Register bit selection | PASS | Every bit position, both original bit values and ZF inputs |
| E — Signed memory bit addressing | PASS | Negative and positive offsets across multiple storage units |
| F — Immediate memory bit addressing | PASS | Raw imm8 values 0–255 at all widths |
| G — BT semantics | PASS | Destination unchanged, original bit returned in CF |
| H — BTS semantics | PASS | Set semantics and unchanged-value permission checks |
| I — BTR semantics | PASS | Reset semantics and unchanged-value permission checks |
| J — BTC semantics | PASS | Complement semantics and toggle workload |
| K — Flags | PASS | CF, preserved ZF, deterministic undefined-flag policy |
| L — Widths and aliases | PASS | 16/32/64 bits, all register encodings and R8–R15 native aliases |
| M — Permissions and precise failures | PASS | Width-specific read-only, cross-page, unmapped and overlap tests |
| N — Independent encoding verification | PASS | NASM/objdump manifest, 5,760 encodings |
| O — Native reference | PASS | 28,864 comparisons per configuration and 12 contained native probes |
| P — Production VM workloads | PASS | Seven guest workloads matched native execution |
| Q — Snapshot continuation | PASS | Eleven workload and five directed continuations |
| R — Debug/Release regressions | PASS with accepted baseline exceptions | Same 11/13 CTest and 83/92 shared ISA results |
| S — Documentation and repository closure | PASS | This report, architecture profile, inventory and AMD64 phase marker |

## Reproduction

From a Windows MinGW-w64 shell with NASM, GNU objdump, Python, CMake and Ninja on PATH:

```powershell
cmake -S . -B build-amd64-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake -S . -B build-amd64-release -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O3'
foreach ($build in @('build-amd64-debug','build-amd64-release')) {
    cmake --build $build --target test_amd64
    & "$build/bin/test_amd64.exe"
    python tools/build_amd64_regression_local.py $build
    ctest --test-dir $build --output-on-failure
    python tools/run_amd64_phase7_shared_isa.py $build
}
python tools/verify_amd64_phase8_encodings.py build-amd64-debug/amd64/phase8_encoding
```

## Limits and next phase

AMD64-8 does not implement LOCK atomicity, MMIO atomicity, paging, architectural exception delivery, privileged operations, SIMD, floating point, firmware or operating-system boot behavior. It does not establish firmware or operating-system compatibility.

Recommended AMD64-9 scope: MOVSX/MOVZX sign and zero extension for byte and word sources, with a bounded set of register and ordinary-RAM forms, exact destination-width semantics, unchanged flags, checked-memory failure behavior, independent encoding verification, native comparisons, and guest/snapshot workloads. MOVSXD can be considered only after that core matrix is stable.

## Repository synchronization

The push of the AMD64-8 implementation commit was attempted using the configured SSH remote and failed with `git@github.com: Permission denied (publickey).` Git returned 1. At the attempt, local `AMD64` was five commits ahead and zero behind cached `origin/AMD64`. Remote identity could not be verified. All local commits were retained; no force push or authentication changes were made.

