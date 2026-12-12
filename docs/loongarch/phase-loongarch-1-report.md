# LOONGARCH-1 — LA64 execution substrate and foundational integer arithmetic

Audit date: 2026-12-11 (America/Los_Angeles)

## Primary outcome

**Outcome A — LOONGARCH-1 ACCEPTED.** All eight acceptance gates pass. guideXOS executes and qualifies a 15-instruction LA64 arithmetic program through the production `VirtualMachine::step()` path, with independent GNU assembly fixtures and matching QEMU architectural register results.

| Gate | Result | Evidence |
|---|---|---|
| A — Architectural state | PASS | 32 GPRs, immutable r0, explicit emulator initialization/entry PC, versioned serialization, malformed-state rejection, and direct access tests. |
| B — Fetch and decode | PASS | Bounded memory-backed four-byte fetch and six supported decoder identities checked against the independent fixture; boundary and fault cases pass. |
| C — Arithmetic semantics | PASS | All six operations, width wrapping, W sign extension, signed immediate bounds, aliasing, r0, isolation, and fixed-seed arithmetic checks pass. |
| D — Production execution | PASS | Registry selects LA64 and a fixture runs through `VirtualMachine::step()` → `CPU::step()` → plugin fetch/decode/execute. |
| E — Reference agreement | PASS | Binutils-generated instruction bytes/disassembly and QEMU/GDB architectural GPR values agree with guideXOS for the implemented sequence. |
| F — Deterministic continuation | PASS | Two independent VM runs match; versioned state restored in a second VM continues to the same final serialized state. |
| G — Builds and regressions | PASS, with disclosed baseline defect | Debug and optimized Release qualification targets pass. IA-64 SAL and RISC-V decoder regressions pass in both builds. The known IA-64 NaT serialization assertion reproduces at the same baseline line. |
| H — Documentation and preservation | PASS | Scope and matrices are documented; `.phase` and LOONGARCH-0 evidence remain untouched; `.phase-loongarch` advances independently. |

## Starting repository state

- Repository: `D:\dev\guideXOSHypervisor_LOONGARCH`
- Starting branch: `LOONGARCH64`
- Starting HEAD and accepted LOONGARCH-0 baseline: `ce8a6269c0aba64e885e60fc81aa1b3ae30cb4a0` (`docs(loongarch): record LOONGARCH-0 baseline`)
- Upstream: `origin/LOONGARCH64`; starting ahead/behind: `0/0`
- Starting worktree: clean; `git fsck --full --no-reflogs` passed with no reported errors.
- No branch switch, reset, clean, rebase, merge, or change to another architecture branch was performed.

The LOONGARCH-0 report was read in full. Its historical report and artifacts were preserved. The earlier Linux source checkout at `E:\CodexArtifacts\guideXOS_Hypervisor\phase-riscv18-linux-source` was not modified.

## Architectural profile and references

The selected target is **LA64 application-level integer execution**. The normative profile is LoongArch V1.1, Reference Manual Volume 1, V1.11, official Chinese edition, March 2025. The official English V1.10 translation is supplementary: [Volume 1 English reference](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html); [official Chinese V1.11 PDF](https://loongson.cn/uploads/images/2025032109191292796.%E9%BE%99%E6%9E%B6%E6%9E%84%E5%8F%82%E8%80%83%E6%89%8B%E5%86%8C%E5%8D%B7%E4%B8%80_r1p11.pdf).

Supplementary revisions retained from LOONGARCH-0 include the [official ABI specification snapshot](https://github.com/loongson/la-abi-specs/tree/44ef5f63e1755e1a165915ea3b2d98d35f68eed0), [QEMU LoongArch source snapshot](https://github.com/qemu/qemu/tree/1774f2209b91274da1b83294a08ae1ab08995cd6), and [GNU Binutils LoongArch opcode source snapshot](https://github.com/bminor/binutils-gdb/tree/d64a8cdb92f300b7930e976343431cfeca30ecd9). The actual independent runtime comparison used the separately version-pinned Ubuntu QEMU 8.2.2 package listed below.

Implemented subset: ADD.W, ADD.D, ADDI.W, ADDI.D, SUB.W, SUB.D. The [coverage matrix](coverage-matrix.md) lists masks, field positions, operations, and subsystem scope. This milestone does not advertise support for the complete LA64 ISA.

Explicitly deferred: LA32, floating point, LSX/LASX, LBT, virtualization extensions, privileged execution, architectural exception delivery, MMU/TLB, SMP, firmware, ELF loading, Linux boot, and userspace execution. The machine/OS ABI and Linux kernel are not implemented.

## Source implementation inventory

| File | Change |
|---|---|
| `include/loongarch64.h` | LA64 state, decode/fetch/fault result types, and the `IISA` plugin interface. |
| `src/loongarch64/loongarch64.cpp` | Little-endian memory fetch, bounded decoder, explicit serialization, arithmetic handlers, structured faults, and versioned plugin state. |
| `include/IISA.h` | Optional architecture-neutral GPR read/write hooks, defaulting to unsupported. |
| `src/core/cpu_core.cpp` | Route generic GPR access to non-IA-64 ISA plugins; do not apply IA-64 timer, predicate, branch-register, CFM, or interrupt-enable defaults to other plugins. |
| `src/isa/ISAPluginRegistry.cpp` | Register the `LA64` factory in the existing ISA registry. |
| `src/vm/VirtualMachine.cpp` | Do not attach the IA-64 MMU CPU-state view to generic ISA plugins. |
| `CMakeLists.txt` | Add LA64 source, fixture-aware Debug/Release qualification target, and CTest registration. |
| `tests/test_loongarch64.cpp` | 680 dynamically executed checks covering state, decoder, fetch, semantics, faults, VM integration, replay, and continuation. |
| `tests/fixtures/loongarch64/*` | GNU-assembled raw instruction fixture, source, and QEMU reference wrapper with provenance. |
| `docs/loongarch/coverage-matrix.md` | LA64 subsystem and instruction implementation matrix. |

### Shared-interface boundary

The generic `IISA` plugin, `CPU::step()`, and VM scheduler are reusable. A small optional GPR access hook makes the VM's existing `readGR` and `writeGR` interfaces useful for LA64. The VM's production step reaches the plugin without changing IA-64 bundle execution.

Some older VM surfaces remain IA-64-specific: `VirtualMachine::getCPUState`, full VM snapshot/checkpoint records, the MMU CPU-state reference, and panic diagnostic state. The bounded arithmetic program does not need data-memory translation or full machine checkpoints. LOONGARCH-1 therefore qualifies the architecture plugin's versioned state save/restore and VM execution, not the legacy full-machine snapshot API. Future generic snapshot work is identified for LOONGARCH-2.

## State, fetch, decode, and execution

The state owns 32 64-bit GPR slots and a 64-bit PC. r0 is read as zero, discarded on writes, omitted from the serialization payload, and remains zero after reset and restoration. Invalid direct register indices throw. Reset creates zeroed **emulator execution state** and is not a claim about physical LoongArch reset values; the harness sets the program entry PC separately.

Serialization is a fixed 273-byte, explicit little-endian encoding:

| Byte offset | Size | Contents |
|---:|---:|---|
| 0 | 4 | ASCII `LA64` magic |
| 4 | 2 | Format version, currently 1 |
| 6 | 2 | Payload size, 265 bytes |
| 8 | 8 | PC |
| 16 | 1 | Emulator execution status (`Ready`, `Running`, `Faulted`) |
| 17 | 8 | Retired-instruction bookkeeping |
| 25 | 248 | r1-r31, 64-bit values |

The retired counter is harness bookkeeping, not an LA64 architectural register. No host structure, pointer, padding, or native-endian layout is serialized. Restore validates exact size, magic, version, payload size, and status into temporary state before commit; malformed input leaves live state unchanged.

Fetch checks four-byte PC alignment and four complete bytes inside `IMemory::GetTotalSize()`, reads through the existing `IMemory::Read()` abstraction, and interprets bytes in little-endian order. It returns explicit faults attributed to the PC for misalignment, bounds, and memory access failure. Failed fetch does not advance PC or retire. The legacy `IMemory` interface has no execute-specific access method, so fetch uses its read-access validation; this limitation is documented in the matrix.

The register-register match mask is `0xffff8000`; opcode values are ADD.W `0x00100000`, ADD.D `0x00108000`, SUB.W `0x00110000`, and SUB.D `0x00118000`. Fields are `rd[4:0]`, `rj[9:5]`, `rk[14:10]`. ADDI.W and ADDI.D use mask `0xffc00000`, values `0x02800000` and `0x02c00000`, and signed immediate `si12[21:10]`.

W operations calculate modulo 2^32 and sign-extend the low 32-bit result to 64 bits. D operations calculate modulo 2^64. ADDI sign-extends its 12-bit immediate before arithmetic. No arithmetic overflow exception is raised. Unsigned fixed-width operations avoid host signed-overflow undefined behavior. The decoder labels selected known neighbors as recognized-but-unsupported; it does not claim complete invalid-encoding classification. Unsupported and unclassified words stop the step, retain faulting PC and raw word where fetched, do not advance PC, and are not retired.

## Independent fixture and reference emulator

`tests/fixtures/loongarch64/arithmetic.S` is the independently assembled 15-instruction program. It uses only the six supported instructions and produces the 60-byte raw file `arithmetic.bin`, which is loaded into VM memory via the existing memory interface. The fixture SHA-256 is `d88249bffe0d9cd913c80d39a0633378de39a807778f5d712321b12165b46ce8`; source SHA-256 is `0032742a42d467385779857a614c2a3477122fe21e6dd4d2904f762d56619f69`.

The tool packages were downloaded from Ubuntu Noble/Noble Updates into the isolated LOONGARCH-1 evidence directory and extracted there; they were not installed into the WSL distribution or configured machine-wide:

| Tool | Exact package version | SHA-256 of downloaded package |
|---|---|---|
| LoongArch GNU Binutils assembler/objdump | `binutils-loongarch64-linux-gnu 2.42-4ubuntu2.11` | `938e1caae40f202dbc6bd984a9a0e600e0d95d0a6f379b87f5618291e134ae65` |
| QEMU LoongArch user-mode emulator | `qemu-user-static 1:8.2.2+ds-0ubuntu1.20` | `e94a0792dcb65442162635e5c59edde797de30e883e3b6f41927cb9fcdd1dcb2` |
| GDB multi-architecture debugger | `gdb-multiarch 15.1-1ubuntu1~24.04.1` | `40d0579432589631c8a59f9d6dcba737a15b2d6c72263650d06c9c646e9e3e06` |

Package sources were `binutils`, `qemu`, and `gdb`; the Ubuntu archive package versions and `.deb` hashes pin the exact local binaries. The raw fixture was separately disassembled with Binutils 2.42. `qemu-reference.S` includes the exact arithmetic source, exposes a stop label immediately after instruction 15, then uses a test-only Linux exit sequence so QEMU user mode can terminate after GDB detaches. The stop PC is `0x1003c` in that standalone ELF.

QEMU 8.2.2 ran that static LoongArch ELF successfully. GDB remote execution stopped at `0x1003c` after the 15 arithmetic instructions. The captured architectural GPRs matched guideXOS results: r0=0; r1=5; r2=7; r3=12; r4=12; r5=`0xfffffffffffffffe`; r6=`0xfffffffffffffffe`; r7=2; r8=24; r9=`0x7ff`; r10=`0xfffffffffffff800`; r11=`0xfffffffffffffff6`; r12-r27=0; r28=`0xfffffffffffff800`; r29=0; r30=`0x7ff`; r31=0. GDB detached, and QEMU exited normally with status 0. The captured GDB output SHA-256 is `4573fa7177a21bea84a52c71ba51f3f072d59724aeaf60f9e5100aac616312ec`; the ELF SHA-256 is `360e2afd3048b94dcde3e4e4f5099c21bf818658f2d935d671f0c2012473697e`.

The host package QEMU revision is Ubuntu's versioned 8.2.2 source package build, not the later QEMU HEAD snapshot noted as supplementary source in LOONGARCH-0. The runtime package is pinned by version and hash and was used as an independent reference. No differential results are fabricated: these are the actual GDB-observed guest register values.

## First arithmetic program and deterministic continuation

The production CTest harness selects `LA64` from `ISAPluginRegistry`, initializes the VM, writes `arithmetic.bin` into shared VM memory, sets PC=0 explicitly, and invokes exactly 15 production `VirtualMachine::step()` calls under a host-side budget. It does not use a fake HALT instruction.

| Result | Expected and observed |
|---|---|
| Instructions retired | 15 |
| Final PC | 60 (`0x3c`) |
| Final registers | Match the QEMU register values above; r0 remains zero |
| Unsupported/fetch-failure retirement | 0; PC unchanged; structured fault retained |
| Repeat execution | A second independent VM run serializes to the same final state |
| Snapshot restore and continuation | A 5-instruction plugin-state snapshot restored in a second VM; 10 further steps produced byte-identical final serialized state |
| Randomized checks | Fixed seed `0x4c4136345f563131`; 64 samples for each of the six instructions (384 checks) against independent fixed-width expected expressions |

## Builds and qualification results

The isolated build directories and logs are outside the tracked repository under `E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch1-ce8a626-20261211`.

| Configuration | Compiler | LA64 target | CTest | Runtime checks |
|---|---|---|---|---:|
| Debug | MinGW-w64 GCC 15.2.0, CMake 4.3.1, Ninja 1.13.2 | `test_loongarch64` built and linked | 1/1 passed | 680 passed, 0 failed |
| Optimized Release | MinGW-w64 GCC 15.2.0; `-O3 -UNDEBUG` | `test_loongarch64` built and linked | 1/1 passed | 680 passed, 0 failed |

The LA64 target also passes in a direct executable run in both configurations. Release keeps assertions enabled with `-UNDEBUG`; the qualification test uses explicit dynamically counted checks rather than relying only on source-level `assert` sites. The two full-source build targets each completed 61 Ninja actions. The Debug and Release qualification logs and QEMU artifacts remain in the external evidence directory.

## Existing architecture regressions

| Regression or known baseline issue | LOONGARCH-1 result |
|---|---|
| `IA64SalTests` | Pass in Debug and Release (2/2 representative regression suites per configuration together with RISC-V below). |
| `RiscVDecoderSmokeTest` | Pass in Debug and Release. This qualifies the decoder smoke suite, not the incomplete RISC-V execution stub. |
| `test_isa_plugin` NaT serialization at `tests/test_isa_plugin.cpp:1551` | Reproduced in Debug at the same assertion: `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)`. This is the known LOONGARCH-0 baseline failure and is unchanged by the new generic GPR hook; it is not a LoongArch failure. |
| Existing Winsock link failures in `test_cpu_execution`, `test_mov_imm`, and `test_syscall_dispatcher` | Known baseline issue; those targets were not rebuilt in LOONGARCH-1, so post-change status is unverified. The new qualification target links `ws2_32` and passes. |
| Six baseline CTest executables unavailable in LOONGARCH-0 | The full aggregate CTest matrix was not rerun; status remains unverified for this phase. They were not reported as LoongArch failures. |
| `test_riscv_minimal_execution` missing entry point | Known baseline issue; not rerun in this phase. |

No unrelated baseline repair was included. No other architecture branch was checked out or changed.

## Remaining limitations and recommended LOONGARCH-2 scope

The implementation has no branch, load/store, exception-vector, privilege, TLB, or firmware support. The legacy `IISA`/VM stack still exposes IA-64-specific `CPUState` through `getCPUState()` and full VM checkpoints; LA64's own CPU state format is qualified separately. `IMemory` currently provides read validation but not an execute-specific access operation. QEMU comparison covers the implemented 15-instruction arithmetic sequence; it does not establish wider ISA conformance.

Recommended LOONGARCH-2 work:

1. Introduce a generic architectural-state snapshot/restore contract so LA64 can use VM snapshots without IA-64 `CPUState` casts.
2. Add a separate, independently assembled control-flow slice (BEQ/BNE plus B/JIRL) with target alignment, PC updates, and explicit faults.
3. Extend memory access with an architecture-neutral execute permission operation before adding scalar loads/stores; keep LA64 effective-address and exception behavior separate from IA-64 translation rules.
4. Continue pinning assembler and QEMU packages/source snapshots and add new fixture provenance and differential architectural-state captures per instruction family.

## Marker, artifacts, and synchronization

The tracked shared `.phase` marker was not modified. A distinct `.phase-loongarch` marker records LOONGARCH-1 as accepted and LOONGARCH-2 as next. The historical LOONGARCH-0 report and artifact directory remain intact. Large builds, downloaded packages, QEMU ELF, GDB capture, and build/test logs remain outside the repository in the isolated LOONGARCH-1 evidence directory.

Changes were committed on `LOONGARCH64`. A normal fast-forward push to `origin/LOONGARCH64` was attempted, but GitHub rejected SSH authentication with `Permission denied (publickey)`; the local commit is preserved and ready to push once an authorized SSH key is available. No force push or merge to `main` was performed. The final commit and final HEAD are recorded in the completion response.
