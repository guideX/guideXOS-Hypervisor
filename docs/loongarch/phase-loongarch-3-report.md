# LOONGARCH-3 — scalar memory operations, stack execution, and deterministic replay

Audit date: 2026-12-14 (America/Los_Angeles)

## Primary outcome

**Outcome A — LOONGARCH-3_ACCEPTED.** All ten acceptance gates pass for the documented LA64 application-level profile. The supported integer subset grows from 17 to 28 instructions. The new scalar memory operations run through the existing production `VirtualMachine::step()` → `CPU::step()` → LA64 plugin → shared `IMemory`/`Memory` path. The independently assembled array and stack program retires 1,033 instructions, computes 5,050 from guest RAM, and matches QEMU 8.2.2 instruction-by-instruction over the qualified interval. Ten generic in-memory checkpoints and a generic disk checkpoint preserve real memory effects and permissions.

| Gate | Result | Evidence |
|---|---|---|
| A — Baseline preservation | PASS | The unchanged LOONGARCH-1 arithmetic suite passes 680 checks and LOONGARCH-2 control-flow suite passes 561 checks in Debug and optimized Release. The existing six-test CTest group passes in both configurations. |
| B — Decoder correctness | PASS | GNU Binutils 2.42 independently assembled 22 encodings for all 11 new operations, including register and immediate boundaries. Five indexed, atomic, and privileged controls remain unsupported. |
| C — Load semantics | PASS | Seven loads pass exact-width, LE, sign/zero extension, alias, r0, boundary-value, register-preservation, access-hook-width, and fixed-seed checks. |
| D — Store semantics | PASS | Four stores pass exact-width, truncation, LE byte ordering, sentinel preservation, r0 source, alias, rejected-store preservation, and fixed-seed checks. |
| E — Protection and faults | PASS for the selected RAM profile | Misalignment, R/W permissions, NX data access, bounds, high addresses, wraparound, unmapped pages, full-range store preflight, fault attribution, and no-retirement behavior are qualified. Architectural exception delivery and MMIO transactions are not claimed. |
| F — Production program | PASS | The linked 172-byte body executes through the production VM, stores and reloads 1..100, produces 5,050, checks complete data/array/stack pages, calls nested functions, and stops at PC `0x100ac`. |
| G — Independent reference | PASS for matching conditions | All 1,033 dynamic steps, all GPRs, PCs, instruction words, store addresses/widths/bytes, initial state, and final 12 KiB match QEMU. QEMU's unaligned-access capability differs and is documented separately. |
| H — Checkpoint replay | PASS | Ten in-memory boundaries replay the exact trace tail, final GPRs/PC/retirements, full RAM, and page metadata after the source VM is mutated. A post-store GXVMCKPT v2 disk round-trip restores those values and permissions. A restored pre-fault checkpoint repeats the same rejected read. |
| I — Builds and regressions | PASS with a reproduced baseline defect | Focused Debug and Release builds and all eight selected CTests pass. The separately run Debug ISA-plugin executable reproduces the known IA-64 NaT assertion at line 1551. The Release ISA-plugin executable was built but not run in this phase; its prior LOONGARCH-2 run exceeded five minutes. |
| J — Documentation and preservation | PASS | This report, the coverage matrix, and fixture provenance are updated. Historical evidence and accepted commits remain intact; `.phase` is unchanged. |

## Starting repository and preservation

- Host: `LEON2_RDT`.
- Repository: `D:\dev\guideXOSHypervisor_LOONGARCH`.
- Branch: `LOONGARCH64`.
- Starting HEAD: `a6ec00735c607c75496f3a6e77a7b67feddce285` (accepted LOONGARCH-2).
- Upstream: `origin/LOONGARCH64`; the cached tracking ref also pointed at `a6ec00735c607c75496f3a6e77a7b67feddce285`, so the local ahead/behind count against that cached ref was `0/0`.
- Starting worktree: clean. Starting `.phase-loongarch`: LOONGARCH-2 accepted, LOONGARCH-3 next. The shared `.phase` marker was not changed.
- Live remote status: unavailable at qualification time. The configured remote is `git@github.com:guideX/guideXOS-Hypervisor.git`; the existing OpenSSH attempt returned `Permission denied (publickey)`. Therefore, the cached tracking ref is not represented as a verified live remote SHA.
- LOONGARCH-1 and LOONGARCH-2 commits and reports remain ancestors. No reset, clean, rebase, force push, unrelated merge, or shared architecture repair was performed.
- Existing phase artifacts remain in their original directories. New evidence is isolated under `E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch3-a6ec007-20261213`; generated ELF files, disassemblies, traces, memory images, checkpoint files, and build products are outside the repository.

The repository integrity check reports no corrupt objects. The repository has a pre-existing unreachable commit, `43aded4dcb4754e545bc7a0383513bead82fa592`, also recorded by the prior phase; it was preserved.

## Supported instruction inventory

The 28-instruction LA64 subset consists of:

- Arithmetic, preserved from LOONGARCH-1: `ADD.W`, `ADD.D`, `ADDI.W`, `ADDI.D`, `SUB.W`, `SUB.D`.
- Control flow, preserved from LOONGARCH-2: `B`, `BL`, `JIRL`, `BEQ`, `BNE`, `BLT`, `BGE`, `BLTU`, `BGEU`, `BEQZ`, `BNEZ`.
- New scalar memory operations: `LD.B`, `LD.BU`, `LD.H`, `LD.HU`, `LD.W`, `LD.WU`, `LD.D`, `ST.B`, `ST.H`, `ST.W`, `ST.D`.

All new forms use match mask `0xffc00000`, with `rd[4:0]`, `rj[9:5]`, and signed `si12[21:10]`. The independent fixture covers `rd` and `rj` values including r0 and r31, zero, +2047, -2048, positive and negative offsets, and five neighboring unsupported controls. For stores, encoded `rd` is the source register.

| Instruction | Match value | Memory result |
|---|---:|---|
| LD.B | `0x28000000` | Read 1 byte and sign-extend to 64 bits |
| LD.BU | `0x2a000000` | Read 1 byte and zero-extend to 64 bits |
| LD.H | `0x28400000` | Read 2 bytes and sign-extend to 64 bits |
| LD.HU | `0x2a400000` | Read 2 bytes and zero-extend to 64 bits |
| LD.W | `0x28800000` | Read 4 bytes and sign-extend to 64 bits |
| LD.WU | `0x2a800000` | Read 4 bytes and zero-extend to 64 bits |
| LD.D | `0x28c00000` | Read and preserve all 8 bytes |
| ST.B | `0x29000000` | Write source bits 7:0 |
| ST.H | `0x29400000` | Write source bits 15:0 |
| ST.W | `0x29800000` | Write source bits 31:0 |
| ST.D | `0x29c00000` | Write all 64 source bits |

For every instruction, the effective address is the original 64-bit base plus the sign-extended 12-bit immediate using unsigned modulo-2^64 arithmetic. Loads targeting r0 still perform the access; a load destination is committed only after a successful read. Stores capture source and base before any architectural update. Tests cover base r0, destination/base and source/base aliasing, minimum and maximum immediates, a valid address wrap from `UINT64_MAX + 1` to zero, and rejection of high addresses without 32-bit truncation.

## Production memory path and faults

`IMemory` now provides explicit little-endian scalar reads and writes for widths 1, 2, 4, and 8. Its default methods assemble bytes rather than using host-native casts. Production `Memory` overrides these methods and uses its existing RAM, MMU mappings, page permissions, and hooks. It checks the complete requested range, rejects any overlap with MMIO for LA64 scalar operations, checks every page and translated physical range, and assembles/disassembles bytes explicitly. Stores stage their bytes and run all page and hook checks before copying any byte to RAM, so a rejected ordinary-RAM store does not partially modify memory.

The selected profile allows byte accesses at any address and requires natural alignment for 2-, 4-, and 8-byte accesses. The plugin emits structured faults carrying the faulting PC, raw instruction, full effective address, width, and read/write direction. A failed access leaves PC, retirement count, GPRs, and guest bytes unchanged; the execution status records that the plugin is faulted.

Implementation fault precedence is: instruction fetch/decode first; then the scalar natural-alignment check; then the shared memory layer's full-range bounds check and unsupported-MMIO overlap check; then, for each page segment in ascending address order, mapping/permission checks followed by translated-range checks; then hooks. Read and write permission page faults map to their distinct fault kinds; other memory failures map to read/write access failure. For stores, the final RAM commit follows all successful checks. This is the host VM profile's precedence, not a claim of full architectural exception-priority or vector delivery.

The focused suite qualifies readable and writable RAM, read-only write rejection, unreadable read rejection, data access to NX memory, end-of-RAM and high-address faults, unmapped-page rejection, address wrap, and preservation on failure. It also tests the shared scalar API across a page boundary and confirms write permission preflight prevents partial commits. The implementation invokes existing hooks and maps hook failures to data-access failures, but hook denial and device side effects are not separately qualified. MMIO device semantics, guest VA translation/PALEN, architectural exception entry/CSRs/vectors, CPUCFG exposure, SMP ordering, and atomicity beyond the bounded RAM path remain deferred.

### Alignment profile

LoongArch Volume 1 V1.11 describes ordinary load/store unaligned support as implementation-dependent and identifies UAL in `CPUCFG1`; an implementation supporting it can also apply alignment checks through `CSR.MISC.ALCL0–ALCL3`. This emulator does not yet expose CPUCFG, privilege levels, or `CSR.MISC`, so the scalar execution slice adopts one fixed naturally aligned profile. The normative V1.11 manual is available from [Loongson's official documentation mirror](https://www.loongson.cn/uploads/images/2025032109191292796.%E9%BE%99%E6%9E%B6%E6%9E%84%E5%8F%82%E8%80%83%E6%89%8B%E5%86%8C%E5%8D%B7%E4%B8%80_r1p11.pdf); the [official English Volume 1 text](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html) is supplementary.

The pinned QEMU `la464` probe reports `CPUCFG1=0x3f2f2fe`, with UAL bit 20 set, and accepts an unaligned `LD.W`. That separate probe records the profile difference; the main QEMU comparison uses only naturally aligned operations. No QEMU behavior was changed to force agreement.

## Independently assembled program and QEMU comparison

`tests/fixtures/loongarch64/memory-ops.S` and `memory-backed.S` were assembled independently with GNU Binutils 2.42. `memory-backed.bin` is the exact 172-byte linked body at `0x10000`, with local branches and calls resolved. The host-controlled stop boundary is `0x100ac`; the QEMU-only exit wrapper starts there and is not part of the qualified interval. The body contains 43 static instructions and uses only the supported subset.

The program initializes an aligned array, writes the 64-bit values 1 through 100 in a counted loop, reads them back in a second loop, and reaches `r5=5050` (`0x13ba`). It exercises all seven loads and four stores, sign/zero extension, truncating byte/halfword/word stores, and sentinel preservation. The independent full-page models verify the array, the entire test-data page, and the entire stack page.

The nested call uses r3 as SP and r1 as RA. The caller and nested callee save their return addresses to guest RAM and restore them before returning. The final stack pointer is `0x18000`, array base `r4=0x15008`, and nested-call count `r20=1`. The saved return addresses are checked at `0x17ff8` (`0x10078`) and `0x17fe8` (`0x10088`); surrounding stack bytes match their sentinel pattern.

The reference run used QEMU linux-user static 8.2.2 with `-cpu la464` and GDB multiarch 15.1 remote single-step. GNU Binutils 2.42 generated the fixtures and linked harness. SHA-256 identities:

| Reference artifact | SHA-256 |
|---|---|
| GNU Binutils 2.42 assembler | `e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d` |
| GNU Binutils 2.42 objdump | `ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5` |
| QEMU linux-user static 8.2.2 | `4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596` |
| GDB multiarch 15.1 | `0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07` |
| Linked QEMU ELF | `889cb6c8cca59bfd76ab1819175c39e1ecd84142bd551d25da5c61b5ca561226` |
| Linked disassembly | `ae2b1e38110a97de77e3cbd628632331ba96fe637a0e713a4fc686b77ce361c5` |

The raw logs and full comparison remain in `qemu-memory-backed-comparison.txt` and adjacent files in the external evidence directory.

| Comparison | Result |
|---|---|
| Dynamic instruction steps | 1,033 guideXOS / 1,033 QEMU |
| Per-step instruction word, PC, next PC, all 32 GPRs | Exact 1,033-row match |
| Per-step store address, width, and stored bytes | Exact match |
| Initial architectural state | All 32 GPRs and PC match |
| Initial memory | All 12,288 bytes match; SHA-256 `d8d1ce38944e5bec30ff6729b610fef2adb3ac6d50272d44fb01461aee8788c9` |
| Final state | All 32 GPRs and PC match; PC `0x100ac`, `r5=5050`, `r3=0x18000` |
| Final memory | All 12,288 array/test-data/stack bytes match; SHA-256 `1c558348a2d19171cd10cf93febf93470faad60700fb09401f536b8e0d6efe9c` |

The comparison is the same in both Debug and Release VM traces. A separate GDB probe in a copied QEMU ELF checks `LD.D rd==rj` and `ST.D rd==rj` behavior; it is outside the main program body. The probe result, alignment probe, full traces, disassembly, state text, and memory images are preserved under `E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch3-a6ec007-20261213`.

Fixture hashes and sizes are recorded in [the fixture README](../../tests/fixtures/loongarch64/README.md). The production source and linked binary are respectively 2,196 and 172 bytes; the decoder source and binary are 907 and 108 bytes.

## Generic checkpoint replay

Ten named in-memory boundaries are qualified: before the first array store; after the first array store; partway through array initialization; before the first array load; inside summation; after a stack frame is created; after saving a return address; inside the nested call; before stack restoration; and before the completion boundary.

At each boundary the test captures a generic VM snapshot, records the original continuation through completion, then changes the source VM's array base register, array bytes, and array-page permission. A fresh VM restores the snapshot and replays through the production step path. The remaining instruction/register/store trace, remaining retirement count, final GPRs, PC, total retirements, complete RAM image, and page-table permissions/metadata match the original continuation.

A generic `GXVMCKPT` v2 disk checkpoint is written after the guest performs its stores. The test then changes a GPR, guest RAM, and array-page permission, reads the checkpoint back, and compares CPU state, retirement count, every RAM byte, and the page table. Existing `VMCheckpointTests` continues to pass, preserving generic v2 and legacy IA-64 `GXIA64VM` v1 compatibility. No checkpoint version changed. A separate valid pre-fault snapshot is restored into a fresh VM; the same denied load repeats with identical fault kind, PC, raw instruction, effective address, width, direction, registers, and no retirement.

## Builds, qualification, and regressions

Fresh isolated build trees are under the phase-3 evidence directory. The optimized LA64 test targets keep assertions enabled with `-UNDEBUG`; the Release cache uses `-O3 -UNDEBUG`.

| Configuration | LOONGARCH-1 | LOONGARCH-2 | LOONGARCH-3 | Total LA64 checks | Selected CTests |
|---|---:|---:|---:|---:|---:|
| Debug | 680 / 0 failures | 561 / 0 failures | 1,296 / 0 failures | 2,537 | 8 / 8 passed |
| Release | 680 / 0 failures | 561 / 0 failures | 1,296 / 0 failures | 2,537 | 8 / 8 passed |

The eight selected CTests are `NewInstructionTests`, `EfiMemoryMapTests`, `IA64SalTests`, `VMCheckpointTests`, `RiscVDecoderSmokeTest`, `LoongArch64Qualification`, `LoongArch64ControlFlowQualification`, and `LoongArch64MemoryQualification`. All corresponding targets built in Debug and Release. The CTest logs and direct per-suite qualification logs are in the evidence directory.

`test_isa_plugin.exe` was run in Debug and reproduced the known baseline assertion at `tests/test_isa_plugin.cpp:1551`: `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` in the IA-64 NaT serialization test. The Release target built but was not executed in this phase because the accepted LOONGARCH-2 report records that its prior run exceeded five minutes without a completed result. It is unverified here, not counted as a pass. The focused CTests and all LA64 suites passed in both configurations; no new regression was observed.

## Phase marker, repository state, and next scope

After acceptance, `.phase-loongarch` records `last_completed=LOONGARCH-3`, `next_expected=LOONGARCH-4`, and `primary_outcome=LOONGARCH-3-ACCEPTED`. The shared `.phase` marker remains unchanged. Final commit ancestry, worktree cleanliness, live remote status, and the normal SSH push attempt are recorded in the completion record; publication is separate from technical phase acceptance.

Recommended LOONGARCH-4 scope: add one bounded logical/bitwise and shift subset (`AND`, `OR`, `XOR`, immediate logical forms, and shifts) with independent encoding fixtures, fixed-seed semantic tests, QEMU step comparison, and checkpoint replay at representative loop boundaries. Keep privileged execution, CSRs, MMU/TLB, atomics, FP/vector instructions, ELF loading, firmware, and Linux boot deferred until their own acceptance plans are ready.
