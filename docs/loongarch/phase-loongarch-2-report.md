# LOONGARCH-2 — integer control flow, VM checkpoints, and fetch protection

Audit date: 2026-12-12 (America/Los_Angeles)

## Primary outcome

**Outcome A — LOONGARCH-2_ACCEPTED.** All nine acceptance gates pass. The existing 680-check arithmetic qualification remains intact. Eleven branch and jump instructions now execute through the production LA64 plugin path. An independently assembled loop and call fixture retires exactly 331 instructions, computes 5050, and reaches its host-controlled completion PC. The VM and QEMU 8.2.2 produce identical per-instruction traces and final architectural registers for the same initial state and program interval.

| Gate | Result | Evidence |
|---|---|---|
| A — Baseline preservation | PASS | The accepted LOONGARCH-1 arithmetic fixture and 680 checks pass unchanged in Debug and Release. |
| B — Decoder correctness | PASS | Eleven new instructions match independently GNU-assembled boundary and production fixtures. The fixture checks split fields, signed extrema, zero offsets, r0 and unsupported neighboring encodings. |
| C — Control-flow execution | PASS | Taken and untaken branches, 64-bit signed and unsigned comparisons, PC-relative targets, BL/JIRL links, aliasing, r0, wraparound and fetch-fault attribution pass. |
| D — Production program | PASS | The 216-byte program executes through VirtualMachine::step() and CPU::step(); 331 instructions retire, r4 is 5050, and final PC is 0x100d8. |
| E — Independent reference | PASS | QEMU 8.2.2 single-step trace matches all 331 instruction identities and PCs; seeded initial state and all final GPRs/PC match. |
| F — Generic checkpoints | PASS | Six full VM checkpoints replay to the same trace tail, instruction count, memory and final CPU state. Generic disk checkpoints round-trip into a fresh VM and malformed inputs are rejected without changing live CPU or RAM. |
| G — Fetch protection | PASS | Execute-denied pages fault through the production fetch path; a branch to NX memory retires the branch and faults on the following fetch. Restored snapshots retain NX permissions. |
| H — Builds and regressions | PASS, with a reproduced baseline defect | Six selected CTests, including both LA64 suites and four shared regressions, pass in Debug and Release. test_isa_plugin reproduces the known IA-64 NaT assertion at line 1551 in Debug. |
| I — Documentation and preservation | PASS | This report and the coverage matrix record implementation, tests, reference provenance and limits. The shared .phase marker and historical LOONGARCH-0/1 artifacts are unchanged. |

## Starting repository state and preservation

- Repository: D:\dev\guideXOSHypervisor_LOONGARCH
- Host: LEON2_RDT
- Branch: LOONGARCH64
- Accepted LOONGARCH-1 HEAD: 44c8fc16e40b1a4874024869e147e36b116e707b
- Upstream: origin/LOONGARCH64
- At start: clean worktree, ahead 1 / behind 0. The remote branch SHA was independently checked as ce8a6269c0aba64e885e60fc81aa1b3ae30cb4a0, the LOONGARCH-0 documentation commit; the local accepted LOONGARCH-1 commit descends from it.
- Initial .phase-loongarch: last_completed=LOONGARCH-1, next_expected=LOONGARCH-2, primary_outcome=LOONGARCH-1-ACCEPTED.
- Repository integrity: git fsck --full --no-reflogs passes. It reports the same pre-existing dangling commit, 43aded4dcb4754e545bc7a0383513bead82fa592, recorded at the start.

No reset, clean, rebase, force push, branch switch, or unrelated architecture repair was performed. LOONGARCH-1 report and evidence under E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch1-ce8a626-20261211 were preserved. LOONGARCH-2 build outputs, traces and generated artifacts are isolated under E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch2-44c8fc1-20261212, outside the repository.

## Architectural profile and encodings

The implemented profile remains LA64 application-level integer execution. Encoding and semantics follow LoongArch V1.1, Reference Manual Volume 1 V1.11. The official English V1.10 reference is available at [LoongArch Reference Manual Volume 1](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html); package-pinned GNU Binutils 2.42 opcode tables and independently assembled fixtures provide encoding cross-checks.

All branch match values below use mask 0xfc000000. Branch displacements are signed instruction counts, sign-extended before multiplication by four. Relative branches use the current instruction PC, not PC+4. Conditional compare registers are rj and rd.

| Instruction | Match value | Encoded immediate | Semantics |
|---|---:|---|---|
| B | 0x50000000 | offs26 = {word[9:0], word[25:10]} | PC = current PC + SignExtend(offs26) × 4 |
| BL | 0x54000000 | offs26 = {word[9:0], word[25:10]} | r1 = PC+4; PC = current PC + SignExtend(offs26) × 4 |
| JIRL | 0x4c000000 | rd[4:0], rj[9:5], offs16[25:10] | Save original GR[rj]; rd = PC+4; PC = saved GR[rj] + SignExtend(offs16) × 4 |
| BEQ | 0x58000000 | rj, rd, offs16[25:10] | Branch if full-width GR[rj] == GR[rd] |
| BNE | 0x5c000000 | rj, rd, offs16[25:10] | Branch if full-width GR[rj] != GR[rd] |
| BLT | 0x60000000 | rj, rd, offs16[25:10] | Branch if full-width signed GR[rj] < GR[rd] |
| BGE | 0x64000000 | rj, rd, offs16[25:10] | Branch if full-width signed GR[rj] >= GR[rd] |
| BLTU | 0x68000000 | rj, rd, offs16[25:10] | Branch if full-width unsigned GR[rj] < GR[rd] |
| BGEU | 0x6c000000 | rj, rd, offs16[25:10] | Branch if full-width unsigned GR[rj] >= GR[rd] |
| BEQZ | 0x40000000 | rj[9:5], offs21 = {word[4:0], word[25:10]} | Branch if GR[rj] == 0 |
| BNEZ | 0x44000000 | rj[9:5], offs21 = {word[4:0], word[25:10]} | Branch if GR[rj] != 0 |

The offset decoder reconstructs each split field, sign-extends its encoded width, then multiplies by the four-byte instruction size using defined integer arithmetic. Signed comparisons transform the sign bit and compare as unsigned, avoiding host signed-overflow behavior. The main production decoder plus arithmetic now support 17 instructions total: ADD.W, ADD.D, ADDI.W, ADDI.D, SUB.W, SUB.D and the eleven rows above.

Taken branches bypass sequential PC advancement; untaken branches advance by four. No delay slot is implemented. BL and JIRL links use the sequential PC and obey the r0 write invariant. JIRL computes its target from the saved source value when rd aliases rj. Targets are not masked or checked at the control-flow instruction; a later fetch reports misalignment, bounds, mapping or execute-permission failure through the structured LA64 fault mechanism. Failed fetches do not advance PC or retire.

## Execute permission model

IMemory adds Fetch with a default implementation delegating to Read, preserving existing memory implementations. Production Memory overrides Fetch. When its existing MMU is enabled, Fetch checks EXECUTE for each page covered by the fetch, translates each chunk, checks physical bounds, invokes the existing read hooks and copies the bytes. A denied execute permission becomes a distinct LA64 instruction-fetch execute-permission fault. The VM’s existing default identity map remains RWX; the qualification explicitly sets NX pages. With the MMU disabled, the legacy direct-memory behavior is retained and execute permissions are not enforced.

LA64 fetch also retains four-byte PC alignment and bounds checks, including rejection of truncated instruction bytes at the end of memory. The production instruction width is four bytes and configured page sizes are at least 256 bytes, so a four-byte aligned instruction cannot straddle a page boundary in the tested memory model. There is no guest-controlled LA64 MMU or architectural page-table implementation here: this is host VM memory-region policy only.

## Generic VM snapshots and checkpoint formats

The CPU runtime snapshot now records ISA identity and plugin state. Generic VM snapshots capture CPU runtime state, LA64 architectural state, RAM, page mappings and permissions, VM execution counters/state, and scheduler state. Restore stages and validates architecture/plugin state and memory metadata before mutating the destination. In-memory full snapshots were qualified through both VirtualMachine and VMSnapshotManager. The existing delta representation is IA-64-specific, so generic LA64 delta snapshot capture/restore is explicitly refused rather than mis-serialized.

The production checkpoint codec preserves its existing IA-64 format: GXIA64VM, version 1, and its existing kernel-handoff checkpoint kind. LA64 uses the new GXVMCKPT version 2 generic format, with payload version 1 and build identity guideXOS-Hypervisor/generic-vm-checkpoint-v2. The generic record carries guest and architecture identity, payload length and SHA-256, RAM and CPU dimensions, MMU configuration, plugin state, CPU and VM runtime counters/state, memory bytes, page mappings/permissions, scheduler state, and the codec’s existing shared console/timer/interrupt-controller/framebuffer records. Restore requires a compatible target VM configuration and validates the entire payload, CPU plugin serialization, guest identity, page metadata and payload hash before applying it.

Current generic codec limits remain: homogeneous plugin CPUs and SimpleCPUScheduler only; architecture support is explicitly IA-64 legacy or generic LA64; only full VM snapshots are supported for LA64. LA64’s current execution does not interpret privilege, interrupts, MMU/TLB, device registers or platform state. The presence of existing shared device snapshot records in the VM file format is not a claim of LoongArch platform/device qualification. LA64 checkpoints are captured at an instruction boundary; IA-64 bundle-specific slot state must be zero.

## Independent fixture and QEMU evidence

The tracked fixture tests/fixtures/loongarch64/control-flow.S is a 216-byte, 54-static-instruction body assembled at 0x10000 with GNU Binutils 2.42. It uses only the 17 implemented instructions, including a counted backward loop, sum of 1 through 100, taken and untaken conditions, signed and unsigned decisions, BL, JIRL return and an indirect call, plus branches that skip error and poison paths. A host instruction budget stops at 0x100d8; the program has no fabricated halt. The production VM retires exactly 331 dynamic instructions, leaves r4=0x13ba (5050), r1=0x10070, r13=0x100d0, r14=0x10074 and r0=0, and reaches PC 0x100d8. All 32 final GPRs are asserted. No poison path or unsupported instruction executes.

The independent branch-bounds fixture contains 16 assembled encodings for minimum, maximum, zero and forward offsets across B, BL, BEQZ, BNEZ, BEQ, BNE and JIRL. Its source SHA-256 is 5286e5fea3ae1cefaaa029f0d25b394c883208d40f7b4bb54e328e49682e53b4 and raw binary SHA-256 is d853eb5ee52ae7210bcc4d992f9fea7da96b21da85cb4d51b3bcc4db01beaaa5. The fixture plus main program cover all eleven new decoder identities. The test also rejects neighboring unsupported BCNEZ/BCEQZ-family encodings. Complete disassemblies and symbols are preserved outside the repository.

Pinned reference tools from the preserved LOONGARCH-1 artifact were reused without installing or replacing packages:

| Tool | Package identity and package SHA-256 | Executable SHA-256 used in LOONGARCH-2 |
|---|---|---|
| GNU LoongArch Binutils | binutils-loongarch64-linux-gnu 2.42-4ubuntu2.11; 938e1caae40f202dbc6bd984a9a0e600e0d95d0a6f379b87f5618291e134ae65 | assembler e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d; objdump ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5 |
| QEMU LoongArch user static | qemu-user-static 1:8.2.2+ds-0ubuntu1.20; e94a0792dcb65442162635e5c59edde797de30e883e3b6f41927cb9fcdd1dcb2 | 4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596 |
| GDB multiarch remote step frontend | gdb-multiarch 15.1-1ubuntu1~24.04.1; 40d0579432589631c8a59f9d6dcba737a15b2d6c72263650d06c9c646e9e3e06 | 0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07 |

The raw production binary SHA-256 is 105060cbb3c1038751e3470f73e719fa9fbbe2898670061fcea31a57edc0c425. Its tracked source SHA-256 is 6b688af3720e41cd17d72cdbaec08afd94c6ea597c6fd7c8318b04e466a24904. The QEMU-only wrapper source SHA-256 is 9b22d0de85098ee27f2228000a9b34875398d90479bd76b275284df70743bc20; wrapper setup and exit instructions lie outside the 54-instruction qualified body.

QEMU was initialized through its GDB remote stub with all GPRs zero except r13=0x100d0, and PC=0x10000, matching the VM. Single-step traces stop at the body boundary before wrapper instructions. VM and QEMU each expose 331 body steps; the captured comparison found zero instruction/PC mismatches, zero initial-state differences and zero final-state differences. Both end at PC 0x100d8 with r4=0x13ba and identical values in r0-r31. QEMU’s GDB target-description warning did not block register access or remote stepping; QEMU performed the guest instruction execution.

Separate QEMU probes clarify target-fault timing. A JIRL to 0x10001 completes the JIRL step, leaves PC=0x10001, then the next fetch stops with SIGILL. A JIRL to unmapped 0x20000000 likewise completes the JIRL step; the following fetch stops with SIGSEGV. guideXOS reports the corresponding subsequent fetch as its structured misalignment or access fault. No early target-access check or address masking is introduced.

## Deterministic continuation evidence

Full VM snapshots are taken at program entry (0x10000), immediately before a conditional decision (0x1002c), inside the backward loop, immediately after BL returns to 0x10070, immediately before the JIRL return at 0x100cc, and immediately before the final completion branch at 0x1009c. For each checkpoint, the source VM continues to 0x100d8. A fresh LA64 VM restores it and replays the remaining production steps. The comparisons cover exact remaining instruction/PC trace, retirement count, all final GPRs, guest memory and page permissions. The original VM’s live CPU and RAM are changed after checkpoint creation in the in-memory restore tests, proving replay reads saved snapshot contents. Independent full fixture executions also match.

The on-disk generic checkpoint was written and restored into a fresh, compatible LA64 VM. It restores architectural registers and PC, counters, RAM and NX mapping metadata. Wrong guest identity, truncated payload and unsupported format version are rejected; CPU state and RAM are verified unchanged after each rejected restore. The legacy IA-64 checkpoint regression suite still passes.

## Build and regression results

Isolated build and test evidence is under E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch2-44c8fc1-20261212. Debug and optimized Release use separate Ninja build directories. Release keeps assertions enabled for the qualification targets using -UNDEBUG.

| Configuration | Existing arithmetic suite | New control-flow suite | LA64 CTest |
|---|---:|---:|---:|
| Debug | 680 passed, 0 failed | 561 passed, 0 failed | 2/2 passed |
| Optimized Release | 680 passed, 0 failed | 561 passed, 0 failed | 2/2 passed |

The new test performs 561 dynamically counted checks; with the preserved 680-check LOONGARCH-1 suite this is 1,241 checks per configuration. The existing arithmetic expected values and tests were not weakened or replaced.

| Shared regression | Debug / Release result |
|---|---|
| NewInstructionTests | Pass / Pass |
| IA64SalTests | Pass / Pass |
| VMCheckpointTests | Pass / Pass |
| RiscVDecoderSmokeTest | Pass / Pass |
| Selected CTest group including both LA64 suites | 6/6 passed / 6/6 passed |
| test_isa_plugin | Debug reproduces known IA-64 NaT serialization assertion at tests/test_isa_plugin.cpp:1551, GetGRNaTPhysical(NUM_GENERAL_REGISTERS); exit 3 |

The ISA plugin failure is the pre-existing IA-64 NaT serialization defect documented in LOONGARCH-1; no LA64 assertion or new failing CTest regression was observed. The direct Release test_isa_plugin run did not complete within five minutes and was interrupted; its target is compiled with -DNDEBUG and without -UNDEBUG, so no Release result is claimed. The known Winsock link issues and unavailable/incomplete tests from the previous report were not retested. Existing shared compiler warnings are unrelated and unchanged.

## Source and test inventory

| File | Purpose |
|---|---|
| CMakeLists.txt | Add LA64 control-flow test target and CTest entry, keep Release assertions enabled for qualification, and make the evidence directory a configurable cache path. |
| include/IMemory.h, include/memory.h, src/memory/memory.cpp | Add fetch access and execute checks with page-boundary chunk handling; validate memory snapshots. |
| include/loongarch64.h, src/loongarch64/loongarch64.cpp | Add eleven decoded instructions, semantics, structured execute-denial fault and 64-bit safe comparison/offset logic. |
| include/cpu.h, src/core/cpu_core.cpp | Capture and restore plugin identity/state with generic CPU runtime snapshots. |
| include/VMSnapshot.h, src/vm/VirtualMachine.cpp, src/vm/VMSnapshotManager.cpp | Capture, stage-validate, restore generic LA64 VM state; route full snapshots through production VM capture/restore. |
| include/VMCheckpoint.h, src/vm/VMCheckpoint.cpp | Preserve IA-64 v1 checkpoint compatibility and add generic LA64 v2 checkpoint serialization and validation. |
| tests/test_loongarch64_control_flow.cpp | 561 dynamically counted checks for decoding, execution, fetch faults, in-memory/disk checkpoint restore, and replay. |
| tests/fixtures/loongarch64/branch-bounds.S and branch-bounds.bin | Independent split-immediate and boundary encodings. |
| tests/fixtures/loongarch64/control-flow.S, control-flow.bin, control-flow-qemu.S | Independent production body and external QEMU harness. |
| docs/loongarch/coverage-matrix.md | Preserve LOONGARCH-1 matrix and add current LOONGARCH-2 coverage. |

## Remaining limits and recommended LOONGARCH-3 scope

The branch target can be any 64-bit value; alignment, mapping and execute faults are discovered on the following fetch. Faults stop execution through the host’s structured fault channel; architectural exception vectors and delivery do not exist. Execute permissions come from host MMU page metadata, not guest-controlled LA64 translation. Generic full VM snapshots are qualified only for the supported homogeneous LA64 configuration; generic delta snapshots remain unsupported. Shared checkpoint device records do not implement LoongArch device or platform semantics.

Still deferred: load/store operations, logical/bitwise and general shift families, atomics/barriers, floating point, LSX/LASX, privilege/CSRs, complete exception handling, guest MMU/TLB, firmware, ELF loading, devices, interrupts/timers, SMP, authentic Linux boot and Linux execution.

Recommended LOONGARCH-3 scope: implement aligned integer load/store operations through the typed VM memory path with explicit effective-address and access faults; add independently assembled tests for sign/zero extension, width, alignment, bounds, read/write and execute-permission interactions; compare results against the pinned QEMU; retain precise checkpoint/replay coverage around memory side effects. Keep architectural exceptions and guest virtual memory as separate later phases.

## Marker and completion

After all gates passed, .phase-loongarch is advanced to last_completed=LOONGARCH-2, next_expected=LOONGARCH-3, primary_outcome=LOONGARCH-2-ACCEPTED. The shared .phase marker remains untouched. The LOONGARCH-0 and LOONGARCH-1 reports, commits and evidence remain preserved.

Git commit and remote synchronization are recorded in the phase completion response after the normal push attempt.
