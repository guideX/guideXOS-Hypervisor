# LOONGARCH LA64 coverage matrix

## LOONGARCH-7 bit counting and fields

The application-level subset contains 96 qualified instructions. The 12
additions are CLO, CLZ, CTO, CTZ, BSTRINS and BSTRPICK in W and D forms.
The [LOONGARCH-7 report](phase-loongarch-7-report.md) records opcode masks,
field handling, independent traces and checkpoint results.

| Subsystem | Coverage |
|---|---|
| Counts | Leading and trailing zero or one counts across 32 or 64 bits |
| Insertion | Inclusive fields, preserved destination bits, aliases and word sign extension |
| Extraction | Inclusive fields, zero extension and word-result sign extension |
| Invalid bounds | Reversed bounds fault without retirement under the emulator policy |
| Production | 113 retirements at each of two placements, checksum `0x85ea` |
| Reference | 386 matching QEMU boundaries per configuration |

## LOONGARCH-5 comparisons and scaled arithmetic

The qualified application-level subset contains 70 architectural instructions.
The ten additions are SLT, SLTU, SLTI, SLTUI, ADDU16I.D, ALSL.W, ALSL.WU,
ALSL.D, MASKEQZ and MASKNEZ. Both relocated workloads retire 217 instructions
and produce checksum `0x5a00`. All 674 QEMU boundaries match per configuration.
The [LOONGARCH-5 report](phase-loongarch-5-report.md) records the encodings,
checkpoint results and regression qualifications.

## LOONGARCH-4 integer operations

The application-level subset now contains 60 architectural instructions. The
32 additions cover register and immediate logic, word and doubleword shifts
and rotations, constant construction, and PC-relative address construction.
The exact opcode masks, semantics, independent reference results and evidence
are recorded in [the LOONGARCH-4 report](phase-loongarch-4-report.md).

| Subsystem | LOONGARCH-4 coverage |
|---|---|
| Logical operations | AND, OR, XOR, NOR, ANDN, ORN, ANDI, ORI, XORI |
| Shifts and rotations | SLL, SRL, SRA and ROTR in word and doubleword register and immediate forms |
| Constant construction | LU12I.W, LU32I.D, LU52I.D |
| PC-relative construction | PCADDI, PCADDU12I, PCADDU18I, PCALAU12I |
| Production execution | 456 instructions at each of two placements, with deterministic checkpoint replay |
| Reference execution | QEMU 8.2.2 la464 linux-user, 384 probe steps and both program placements |
| Memory and state | Existing scalar RAM protection and checkpoint formats retained |

The historical sections below retain their original phase coverage.

This matrix preserves the accepted LOONGARCH-1 and LOONGARCH-2 coverage and records current LOONGARCH-3 results. It describes only the explicitly qualified LA64 subset, not the complete LoongArch architecture.

## LOONGARCH-3 scalar memory status

| Subsystem | LOONGARCH-3 status | Scope and limits |
|---|---|---|
| Scalar integer loads and stores | Implemented and qualified | Adds exactly eleven immediate-offset instructions, bringing the supported subset from 17 to 28. Ordinary guest RAM only. |
| Typed memory path | Implemented in shared `IMemory` and production `Memory` | Explicit little-endian widths of 1, 2, 4, and 8 bytes; MMU permissions, translation, bounds, and hooks are checked through the production VM path. No MMIO transaction semantics are claimed. |
| Alignment profile | Naturally aligned profile implemented | Byte accesses allow any alignment; halfword, word, and doubleword accesses fault when misaligned. Fault delivery and CPUCFG/CSR configuration remain deferred. The pinned QEMU `la464` has `CPUCFG1.UAL=1`; comparison runs use aligned operations and a separate unaligned QEMU probe documents the profile difference. |
| Data faults | Implemented and qualified for ordinary RAM | Structured alignment, read/write permission, bounds, and unmapped-page faults preserve PC, retirement, destination/source registers, and memory as applicable. The shared typed path checks hooks and rejects MMIO overlap; hook denial and device behavior are not separately qualified. No architectural vector delivery is implemented. |
| Memory-backed program | Implemented and qualified | Independently assembled 43-instruction body stores and sums 1 through 100 from guest RAM, reaches 5050, exercises all eleven new operations, and makes nested stack calls using r3/r1. It retires 1,033 instructions and stops at PC 0x100ac. |
| Full VM checkpoint replay | Preserved and extended | Ten in-memory boundaries replay the same trace tail, final state, full RAM, and permission metadata after live CPU/RAM mutation. A disk checkpoint created after guest stores restores RAM and page metadata without a format change. |

The eleven new opcodes use immediate match mask `0xffc00000`; operands are `rd[4:0]`, `rj[9:5]`, and signed `si12[21:10]`. For stores, `rd` is the source register. Effective addresses use the original 64-bit base plus sign-extended immediate with defined modulo-2^64 arithmetic. Loads assemble bytes explicitly in little-endian order before sign or zero extension. See [phase-loongarch-3-report.md](phase-loongarch-3-report.md) for full fault precedence, test results, provenance, and evidence.

| Instruction | Match value | Width and result | Qualification |
|---|---:|---|---|
| LD.B | 0x28000000 | 1 byte, sign-extend to 64 bits | Independent Binutils fixture; sign and zero boundary patterns; QEMU trace |
| LD.BU | 0x2a000000 | 1 byte, zero-extend to 64 bits | Independent Binutils fixture; same bytes as LD.B; QEMU trace |
| LD.H | 0x28400000 | 2 bytes, sign-extend to 64 bits | Independent Binutils fixture; 0x8000 boundary; QEMU trace |
| LD.HU | 0x2a400000 | 2 bytes, zero-extend to 64 bits | Independent Binutils fixture; same bytes as LD.H; QEMU trace |
| LD.W | 0x28800000 | 4 bytes, sign-extend to 64 bits | Independent Binutils fixture; 0x80000000 boundary; QEMU trace |
| LD.WU | 0x2a800000 | 4 bytes, zero-extend to 64 bits | Independent Binutils fixture; same bytes as LD.W; QEMU trace |
| LD.D | 0x28c00000 | 8 bytes, preserve 64 bits | Independent Binutils fixture; extrema and base/destination alias checks; QEMU trace and separate alias probe |
| ST.B | 0x29000000 | Store source bits 7:0 | Exact-width sentinel check; QEMU effective-address/byte trace |
| ST.H | 0x29400000 | Store source bits 15:0 | Exact-width sentinel check; QEMU effective-address/byte trace |
| ST.W | 0x29800000 | Store source bits 31:0 | Exact-width sentinel check; QEMU effective-address/byte trace |
| ST.D | 0x29c00000 | Store all 64 source bits | Exact-width sentinel and source/base alias checks; QEMU trace and separate alias probe |

The LOONGARCH-3 memory suite executes 1,296 checks in Debug and optimized Release. With the unchanged LOONGARCH-1 count of 680 and LOONGARCH-2 count of 561, the current total is 2,537 checks per configuration. All six previously selected regression CTests pass; this phase also runs the EFI memory-map test and the new memory qualification, for eight selected CTests in each configuration.

## LOONGARCH-2 subsystem status

| Subsystem | LOONGARCH-2 status | Scope and limits |
|---|---|---|
| Sequential arithmetic and architectural GPRs | Preserved and requalified | All six LOONGARCH-1 arithmetic operations remain covered by the unchanged 680-check suite in Debug and optimized Release. 32 64-bit GPRs; r0 remains hardwired zero. |
| Integer control flow | Implemented and qualified | B, BL, JIRL, BEQ, BNE, BLT, BGE, BLTU, BGEU, BEQZ, BNEZ. Correct 16/21/26-bit split immediate reconstruction, sign extension, four-byte scale, PC-relative base, full-width compares and links. |
| Instruction fetch permission | Implemented and qualified | Memory::Fetch checks execute permission for each covered page when the existing host MMU is enabled. Denials become structured LA64 fetch faults. MMU-disabled legacy behavior remains direct fetch without permission checks. |
| In-memory full VM snapshots | Implemented and qualified | Captures plugin identity/state, CPU runtime, RAM, memory map/permissions, VM state/counters and scheduler. Restore stages plugin and memory validation before applying. |
| Generic on-disk VM checkpoints | Implemented and qualified for LA64 | Generic GXVMCKPT v2 stores architecture/plugin state, guest identity, RAM, page metadata, VM/CPU/scheduler state and existing shared device snapshot records. Malformed, truncated, wrong-guest and incompatible-version data are rejected. |
| Legacy IA-64 checkpoint compatibility | Preserved and regression tested | Existing GXIA64VM v1 path and handoff format remain. VMCheckpointTests passes. |
| Generic delta snapshots | Not supported for LA64 | Current delta representation contains IA-64 assumptions; generic LA64 delta operations are explicitly rejected. |
| Exceptions and privileged behavior | Partial / deferred | Alignment, bounds, mapping and execute-denial fetch faults are structured host faults. Architectural exception vectors, privilege, CSR, MMU/TLB and interrupt delivery are not implemented. |
| Devices and platform | Not qualified for LA64 | Shared generic checkpoint records existing host device state, but no LoongArch platform/device model or guest-visible device semantics are claimed. |
| LA32, FP, LSX/LASX, LBT, virtualization, SMP, firmware, ELF, Linux | Deferred | No execution or platform support is provided. |

## LOONGARCH-2 instruction subset

All branch match values use mask 0xfc000000. Immediate fields are sign-extended and scaled by four. Relative branch targets use the address of the current instruction. See [phase-loongarch-2-report.md](phase-loongarch-2-report.md) for full operation rules, qualification details, fixture provenance and tool hashes.

| Instruction | Match value | Immediate and operands | Qualification |
|---|---:|---|---|
| B | 0x50000000 | offs26 = {word[9:0], word[25:10]} | Independent boundary encodings; forward/backward production paths; exact PC checks. |
| BL | 0x54000000 | offs26 = {word[9:0], word[25:10]} | Boundary encodings; link r1=PC+4; direct-call fixture and checkpoint after call. |
| JIRL | 0x4c000000 | rd[4:0], rj[9:5], offs16[25:10] | Boundary offsets, rj/rd aliasing, rd=r0, link address, indirect call/return, subsequent misaligned/unmapped fetch faults. |
| BEQ | 0x58000000 | rj[9:5], rd[4:0], offs16[25:10] | Equality and inequality, taken/untaken, offsets, full-width values. |
| BNE | 0x5c000000 | rj[9:5], rd[4:0], offs16[25:10] | Equality and inequality, taken/untaken, offsets, full-width values. |
| BLT | 0x60000000 | rj[9:5], rd[4:0], offs16[25:10] | Signed extrema and upper-32-bit distinctions. |
| BGE | 0x64000000 | rj[9:5], rd[4:0], offs16[25:10] | Signed extrema, equal operands and upper-32-bit distinctions. |
| BLTU | 0x68000000 | rj[9:5], rd[4:0], offs16[25:10] | Unsigned extrema and comparisons differing from signed results. |
| BGEU | 0x6c000000 | rj[9:5], rd[4:0], offs16[25:10] | Unsigned extrema, equality and comparisons differing from signed results. |
| BEQZ | 0x40000000 | rj[9:5], offs21 = {word[4:0], word[25:10]} | Signed min/max/zero offsets, r0, taken/untaken. |
| BNEZ | 0x44000000 | rj[9:5], offs21 = {word[4:0], word[25:10]} | Signed min/max/zero offsets, r0, taken/untaken. |

The production fixture is 54 static instructions and 216 bytes. It sums 1..100 to 5050, performs all eleven new instruction identities, and skips its error and poison paths. It retires 331 dynamic instructions through PC 0x100d8. The full VM trace is identical to QEMU 8.2.2 for the same seeded architectural state. New qualification count: 561 checks; preserved arithmetic qualification: 680 checks in each Debug and Release configuration.

## LOONGARCH-1 coverage (historical accepted baseline)

The following subsystem and arithmetic tables remain as the LOONGARCH-1 historical coverage record. Current LOONGARCH-2 status is summarized above.

## Subsystems

| Subsystem | LOONGARCH-1 status | Scope and limits |
|---|---|---|
| Architectural GPR state | Implemented and qualified | 32 64-bit GPRs; architectural reads of r0 return zero and writes are discarded. Invalid indices fail explicitly. |
| PC and initialization | Implemented and qualified | 64-bit PC; emulator reset initializes state to zero. The harness supplies the execution entry point. No hardware reset values are asserted. |
| State serialization | Implemented and qualified | Version 1, 273-byte, explicit little-endian format. Includes PC, run status, retirement bookkeeping, and r1-r31; r0 is omitted. Restore is transactional and validates size, magic, version, and status. |
| Instruction fetch | Implemented and qualified | Reads four bytes through `ia64::IMemory::Read`, checks four-byte alignment and memory bounds, assembles little-endian word, and returns structured faults with PC attribution. The current `IMemory` API has read permission but no execute-specific access method. |
| Instruction decode | Implemented and qualified | Supports exactly ADD.W, ADD.D, ADDI.W, ADDI.D, SUB.W, SUB.D. A small opcode table recognizes selected unsupported neighbors; all other encodings are unclassified. |
| Arithmetic execution | Implemented and qualified | 32-bit modulo arithmetic with sign extension for W results; 64-bit modulo arithmetic for D results; signed 12-bit immediates. Overflow is not trapped. |
| Production stepping | Implemented and qualified | Registry selection creates the LA64 `IISA` plugin. Execution runs through `VirtualMachine::step()` → `CPU::step()` → plugin fetch/decode/execute. |
| VM register access | Implemented and qualified | Existing VM `readGR`, `writeGR`, `getIP`, and `setEntryPoint` reach LA64 state through a small generic GPR access hook on `IISA`. |
| VM machine snapshots and IA-64 debug state | Not implemented for LA64 | `VirtualMachine::getCPUState`, diagnostic machine checkpoints, and the existing MMU CPU-state reference remain IA-64-specific. LOONGARCH-1 qualifies the plugin's versioned CPU state save/restore and continuation, not full VM snapshot serialization. |
| Exceptions and faults | Partial | Fetch, invalid encoding, recognized unsupported encoding, and stale decode are structured LA64 faults. The VM stops a failed step; complete architectural exception delivery is deferred. |
| LA32, FP, LSX/LASX, LBT, virtualization | Deferred | No state or execution support is provided. |
| Privilege, MMU/TLB, SMP, firmware, loaders, ELF, Linux | Deferred | No architectural or platform support is provided. |

## Instruction subset

Register-register encoding fields are `rd[4:0]`, `rj[9:5]`, and `rk[14:10]`. The supported register opcode mask is `0xffff8000`. Immediate encoding fields are `rd[4:0]`, `rj[9:5]`, and signed `si12[21:10]`; the supported immediate opcode mask is `0xffc00000`.

| Instruction | Match value | Architectural operation in LA64 | Qualification |
|---|---:|---|---|
| ADD.W | `0x00100000` | `GR[rd] = SignExtend32(GR[rj][31:0] + GR[rk][31:0])` | Independent GNU assembled fixture; explicit and fixed-seed arithmetic checks; QEMU register comparison |
| ADD.D | `0x00108000` | `GR[rd] = (GR[rj] + GR[rk]) mod 2^64` | Independent GNU assembled fixture; explicit and fixed-seed arithmetic checks; QEMU register comparison |
| ADDI.W | `0x02800000` | `GR[rd] = SignExtend32(GR[rj][31:0] + SignExtend32(si12))` | Independent GNU assembled fixture; immediate boundaries; explicit and fixed-seed arithmetic checks; QEMU register comparison |
| ADDI.D | `0x02c00000` | `GR[rd] = (GR[rj] + SignExtend64(si12)) mod 2^64` | Independent GNU assembled fixture; negative immediate and fixed-seed arithmetic checks; QEMU register comparison |
| SUB.W | `0x00110000` | `GR[rd] = SignExtend32(GR[rj][31:0] - GR[rk][31:0])` | Independent GNU assembled fixture; overflow/underflow and fixed-seed checks; QEMU register comparison |
| SUB.D | `0x00118000` | `GR[rd] = (GR[rj] - GR[rk]) mod 2^64` | Independent GNU assembled fixture; underflow and fixed-seed checks; QEMU register comparison |

The encoding values and fields are checked against the pinned GNU Binutils LoongArch opcode definitions and independently generated by the recorded GNU assembler package. The operation rules and overflow behavior follow LoongArch Reference Manual Volume 1, V1.11 (March 2025); the official English V1.10 text is supplementary.

Recognized but unsupported encodings include selected register integer operations such as SLT and selected immediates such as ANDI. This list is intentionally incomplete. An encoding not covered by the supported decoder or recognition table is classified as invalid or unclassified, not as a comprehensive architectural invalid-encoding determination.
