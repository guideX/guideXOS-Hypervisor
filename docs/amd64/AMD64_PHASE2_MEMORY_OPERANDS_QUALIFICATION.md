# AMD64-2 effective addresses and scalar memory operands

## Outcome

**`AMD64_MEMORY_OPERANDS_ACCEPTED`**

The controlled 64-bit execution profile now supports scalar memory operands through the production VM. The AMD64-1 baseline remains qualified with its previously authenticated IA-64 exceptions.

## Repository and build provenance

The starting revision was `d0a8f124adf3bf0d216f1d8212dcf5f9752a6fcd` on `AMD64`, with a clean working tree and one commit ahead of cached `origin/AMD64`. The configured fetch and push remote is `git@github.com:guideX/guideXOS-Hypervisor.git`. The shared `.phase` and other architecture markers remain unchanged.

The ending implementation revision is `5d9836bf0dada6ff17f5b5c14d39adb82306210d`. The following closure commit contains this report and the AMD64 phase marker. A subsequent documentation commit records the successful SSH push. The final SHA is available in the Git history and the closure response.

Builds used the existing Ninja directories `build-amd64-debug` and `build-amd64-release`. Debug used `-g`. Release used `-O3` without `NDEBUG`. Tools were CMake 4.3.1, GNU C++ 15.2.0 for MinGW-w64 x86_64, NASM 2.16.03, GNU objdump 2.46.0.20260210, and Python 3.12.10.

## Architectural profile

- The VM explicitly selects AMD64 in a controlled 64-bit context. No architectural reset, mode transition, segmentation, paging, or exception delivery is implemented.
- Address size is 64 bits. Operand sizes are 8, 16, 32, and 64 bits for MOV and 32 and 64 bits for ADD, SUB, XOR, CMP, and LEA.
- The effective address is base plus index times scale plus signed displacement, modulo 2^64. An absent base or index contributes zero. RIP-relative operands use the address immediately after the complete instruction, including any immediate.
- Linear addresses equal effective addresses in this flat profile. Dereferences require the entire range to fit without unsigned overflow and be canonical under the 48-bit canonical-address rule. LEA computes the effective address without dereferencing or checking mapping or canonicality.
- Ordinary RAM supports unaligned little-endian transfers of 1, 2, 4, and 8 bytes. Existing checked memory and MMU permissions apply. Shared RAM accesses validate every page and translation before copying. Writes stage hook data and validate all spans before changing RAM. The existing memory interface and device routing remain in use.
- Fetch uses bounded byte reads through the existing memory interface and permits at most 15 instruction bytes. Fetch uses the existing read-access contract. Execute-only fetch permissions are outside this profile.
- A decode or access failure returns an explicit internal stop. RIP, GPRs, RFLAGS, and ordinary RAM remain unchanged by the rejected instruction. The VM counts only successful steps. This contract excludes MMIO side effects, LOCK, multiprocessor ordering, and architectural fault delivery.

## Decoding and supported encodings

Decoded operands distinguish registers, immediates, and memory. Memory operands retain optional base and index registers, scale, signed displacement, RIP-relative status, and address size. Operand widths and byte aliases are retained separately.

| Family | Encodings |
|---|---|
| NOP | Canonical unprefixed `90` |
| MOV immediate to register | `B0+rb ib`, `B8+rd iw/id/io` |
| MOV register/memory | `88 /r`, `8A /r` for bytes, `89 /r`, `8B /r` for words, dwords, qwords |
| MOV immediate to r/m | `C6 /0 ib`, `C7 /0 iw/id`; qword C7 sign-extends imm32 |
| ADD | `01 /r`, `03 /r` |
| SUB | `29 /r`, `2B /r` |
| XOR | `31 /r`, `33 /r` |
| CMP | `39 /r`, `3B /r` |
| LEA | `8D /r`, memory addressing form only |

For each arithmetic family the first opcode writes or compares r/m against the register and the second reverses the operands. CMP preserves both. MOV preserves flags. A 32-bit register write clears the upper half, while 8- and 16-bit writes preserve unaffected bits. Without an effective REX prefix, byte register codes 4–7 select AH, CH, DH, and BH. With REX they select the low-byte registers.

The default operand size is 32 bits. `66` selects 16 bits where supported, and REX.W selects 64 bits. Repeated `66` and REX prefixes follow the existing decoder policy. A `66` after a REX makes that earlier REX ineffective, and the last subsequent REX is effective. Byte opcodes retain byte width. Address-size `67`, segment overrides, LOCK, REP/REPNZ, other opcodes and unsupported widths are rejected. Prefixed NOP is rejected.

ModR/M `mod=11` selects a register. The other modes select memory. `mod=01` carries signed disp8 and `mod=10` signed disp32. In `mod=00`, r/m 5 selects RIP plus disp32 even with REX.B. r/m 4 selects SIB. SIB scale encodes 1, 2, 4, or 8. SIB index 4 means no index when REX.X is clear and R12 when it is set. SIB base 5 with `mod=00` means no base and requires disp32 even with REX.B. RBP and R13 base forms use a displacement when required. RSP and R12 bases require SIB. REX.R, X, and B extend the applicable register fields.

## Execution and memory contract

The shared effective-address calculation uses instruction-entry registers. MOV loads read before writing the destination. Arithmetic reads both operands, completes any destination write, and then updates flags. A failed write leaves flags and RIP unchanged. LEA supports destination aliasing either address register and never reads operand memory.

ADD and SUB/CMP update CF, PF, AF, ZF, SF, and OF. XOR clears CF and OF and updates PF, ZF, and SF. XOR leaves architecturally undefined AF deterministic and excludes it from strict comparisons. Other flags retain the AMD64-1 normalization policy.

The shared memory correction checks each page of a range, including noncontiguous physical mappings. A later denied page or write hook leaves ordinary RAM unchanged. Device accesses and hook side effects are outside the ordinary-RAM transaction contract.

## Independent references

- [AMD64 APM Volume 1](https://www.amd.com/content/dam/amd/en/documents/processor-tech-docs/programmer-references/24592.pdf), revision 3.23, October 2020, sections 2.2.5 and 3.4.
- [AMD64 APM Volume 3](https://docs.amd.com/v/u/en-US/24594_3.37), revision 3.37, July 2025, sections 1.4–1.6 and 2.2, and the ADD, SUB, XOR, CMP, MOV, and LEA instruction entries.
- [Intel SDM Volume 2A](https://cdrdv2-public.intel.com/929353/253666-093-sdm-vol-2a.pdf), revision 093, September 2026, sections 2.1.3–2.1.5 and 2.2.1, and the ADD, CMP, LEA, MOV, SUB, and XOR entries.

The [address generator](../../tests/fixtures/generate_amd64_address_fixture.py) emits NASM cases and an independent semantic manifest. The [objdump verifier](../../tests/fixtures/verify_amd64_address_fixture.py) checks instruction boundaries, register coefficients, displacements, and RIP use against the manifest. The VM-side test computes expected addresses from the manifest and deterministic register seeds. It covers 7,834 cases, all 16 bases, all encodable indices, all scales, displacement boundaries, forced displacement widths, 500 fixed-seed cases, and explicit REX special encodings. Representative bytes, operands, and expected addresses are in [the address reference](AMD64_PHASE2_ADDRESS_REFERENCE.txt).

Generate and verify the address artifacts with the following commands.

```powershell
python tests/fixtures/generate_amd64_address_fixture.py build-amd64-debug/amd64/address
nasm -f bin -o build-amd64-debug/amd64/address/address.bin build-amd64-debug/amd64/address/address.asm
python tests/fixtures/verify_amd64_address_fixture.py build-amd64-debug/amd64/address
```

| Generated artifact | SHA-256 |
|---|---|
| Address records | `7E34BBE2403CDE1785B531910375C12BB51D3C3F010F83F0B080132573360032` |
| Address manifest | `2A6308E3F946BAA1346F22A6B0B3D86A1C73777401CB6218E8F6B1EBCE669814` |
| Packed address instructions | `D3F6870E9056330795A49949036B7C5E665DFC0174EA314D130B34ABA692914B` |

The [RIP fixture](../../tests/fixtures/amd64_phase2_rip.asm) independently assembles a RIP-relative immediate store, load, and LEA. Its [disassembly](AMD64_PHASE2_RIP_DISASSEMBLY.txt) shows the displacement based on the complete instruction. Binary SHA-256 is `C7AA4E9A746BD16E48F9831B2823D1E6C911A91E6D29CF176883711BC919DE24`.

## Native and production execution

The [shared assembly body](../../tests/fixtures/amd64_phase2_body.inc) is assembled into a flat guest fixture and a Win64 native object. The [native wrapper](../../tests/fixtures/amd64_phase2_wrapper.asm) supplies a dedicated 128-byte buffer and captures GPRs and flags. The guest uses equivalent offsets in ordinary RAM. The test compares all GPRs except RSP, normalizes RDI and R12 to buffer offsets, compares all defined final status flags, and compares every buffer byte. Native code executes only the controlled valid fixture.

The [checked binary](../../tests/fixtures/amd64_phase2_fixture.bin) matches fresh NASM output and has SHA-256 `5138EE313B5145327C75005D885106D2EDBA267DE5C2AD07DC427710A14E60ED`. The [disassembly](AMD64_PHASE2_FIXTURE_DISASSEMBLY.txt) records instruction bytes and operands.

The production VM retires exactly 31 instructions. It loads three input values, uses scaled addressing and a RIP-relative constant, performs arithmetic and XOR, stores three outputs, performs memory-destination read-modify-write operations, computes an address with LEA, and finishes with CMP. The test checks each output, input and sentinel preservation, final registers, flags, RIP, and count. Native and guest final defined RFLAGS status both equal `0x84`.

The three output words are `3478BD014589CE00`, `5DBB9977553310F1`, and `FEDCBA9876543210`. Final RAX is `EFFE89DC23324598`, R8 is `235689BCF0235678`, R9 is `6EDDCCBBAA998879`, R10 holds the constant, RDI points to the buffer, and R12 points to buffer offset 80.

After instruction 26, immediately before the first memory read-modify-write, the VM captures a debugger/runtime snapshot including guest memory and page mappings. A separate initialized VM restores that snapshot and runs five more instructions. Full memory bytes, serialized AMD64 state and diagnostic, instruction count, and cycle count match uninterrupted execution. This qualifies the in-memory VM snapshot path. The separate IA-64-specific full-machine checkpoint codec remains outside this phase.

## Acceptance matrix

| Gate | Result | Evidence |
|---|---|---|
| A | PASS | Eight AMD64-1 groups, 311 active checks per configuration, original native fixture and snapshot |
| B | PASS | Register and memory ModR/M, bounded fetch, truncation and 15-byte boundary tests |
| C | PASS | 7,834 NASM cases independently checked by objdump |
| D | PASS | RIP including immediate, displacement limits, LEA aliasing and unmapped addresses |
| E | PASS | All MOV widths, byte aliases, sign extension and zero extension |
| F | PASS | Both arithmetic directions and widths, defined flags and CMP preservation |
| G | PASS | Cross-page permissions, translation, bounds, canonicality, and denied writes |
| H | PASS | Controlled native execution and independent assembly/disassembly |
| I | PASS | 31 production VM instructions and verified output and sentinels |
| J | PASS | Separate VM continuation after stores and before RMW |
| K | PASS with baseline exceptions | Debug and optimized Release, shared regressions and independent ISA selection |
| L | PASS | Phase marker, documentation, local commits and SSH synchronization attempts |

## Regression qualification

Both configurations passed the eight AMD64-1 groups with 311 active checks and the new memory qualification. The original 27-instruction fixture retained SHA-256 `53A88C9B6C53DB0443D42FAD4835CC133127D8ADE9EA096A8ACEFE1E155689D4` and native defined RFLAGS status `0x814`.

Selected shared CTests passed 6/6 in each configuration, including AMD64FoundationTests, NewInstructionTests, IA64SalTests, VMCheckpointTests, VMIsolationTests, and RiscVDecoderSmokeTest. Direct `test_cpu_execution` and `test_riscv_fetch_decode` passed in both configurations.

The full CTest inventory contains 13 tests. With the build-local linking workaround below, 11 passed and two failed in each configuration. The passing tests were BasicTests, NewInstructionTests, EfiMemoryMapTests, IA64SalTests, VMCheckpointTests, ProfilerTests, FuzzerTests, VMIsolationTests, RiscVDecoderSmokeTest, ELFValidationTests, and AMD64FoundationTests. SyscallTests failed at `dispatcher.IsSyscallInstruction(syscallBreak)` in `test_syscall_dispatcher.cpp:81`. DebuggerTests failed at `controlFlow.currentSlot == 1` in `test_debugger.cpp:40`. Both assertions and exit code 3 were reproduced in Debug and Release using the archived, previously authenticated `93eed236` baseline source, headers and objects. These two additional baseline failures were outside the earlier selected CTest run. Their tests and IA-64 implementation remain unchanged.

The standard MinGW build of the broad test targets failed to link five executables. Four targets lack `ws2_32` and the ELF validation target lacks the implementation objects required by its test and CPU dependencies. The [local relinker](../../tools/relink_amd64_ctest_local.py) adds the socket library and uses the production objects from the AMD64 test target for ELF validation. It writes only build-directory executables. The source and CMake definitions for those unrelated targets remain unchanged. No CTest was skipped after relinking. The full CTest run remains red as described above.

The ordinary `test_isa_plugin` exits 3 at the unchanged IA-64 NaT serialization assertion at line 1551. The separately selected serialization test reproduces it. The assertion-preserving selector runs the remaining 92 functions independently. Both Debug and Release produced 83 passes and nine failures on the authenticated baseline and candidate, with matching assertion text and exit status. The nine failures are the same IA-64 shift, EFI allocation, EFI thunk, two HandleProtocol, nonlocal return, OpenVolume, and two out-of-bounds cases documented in AMD64-1R1. No IA-64 assertions or semantics were repaired.

The [selector tool](../../tools/qualify_amd64_shared_isa.py) copies the original test source before `main` and generates an isolated entry point. Link it with the corresponding `test_isa_plugin` objects, replacing only the test source object. The serialization function is tested separately. Results are recorded per process.

## Limitations and next phase

The flat profile excludes address-size overrides, segment overrides, LOCK, REP, paging, MMIO guarantees, architectural exception delivery, control transfers, stack operations, SIMD, firmware, and boot. AMD64-3 should introduce a bounded control-transfer and stack subset with explicit target and stack-access validation, retirement tests, native reference comparisons, and memory-backed continuation.

## Repository synchronization

The configured SSH remote is `git@github.com:guideX/guideXOS-Hypervisor.git` and the upstream is `origin/AMD64`. Initial OpenSSH fetch and push dry-run attempts returned `Permission denied (publickey)` and exit 128. An initial TortoiseGitPlink batch fetch also failed. A subsequent normal push through TortoiseGitPlink succeeded, and `git ls-remote` confirmed the remote branch at the closure revision. No keys, global SSH configuration, remote URLs, or history were changed.

The successful push refreshed `origin/AMD64`. The remote identity and branch tip were verified with `git ls-remote` over TortoiseGitPlink. The documentation update is also pushed through the same SSH workflow.
