# LOONGARCH-0 discovery and qualification report

Audit date: 2026-12-08 (America/Los_Angeles)

## Primary outcome

**Outcome D — LOONGARCH SKELETON ONLY.** The checked-out branch is named LOONGARCH64, but the repository contains no LoongArch implementation, architecture registration, LoongArch tests, or LoongArch build target. The checkout is an IA-64 project with a RISC-V decoder and an explicitly incomplete RISC-V CPU stub. No LA32 or LA64 support is present.

No source code, test, or phase marker was changed for this audit. The only intended repository change is this report. Builds and logs are outside the checkout under E:/CodexArtifacts/guideXOS_Hypervisor/loongarch0-93eed236-20261208.

## 1. Host and repository state

Host: LEON2_RDT, Windows 11 Pro 64-bit, build 26300. Actual repository root: D:/dev/guideXOSHypervisor_LOONGARCH.

| Item | Observed state |
|---|---|
| Starting branch | LOONGARCH64 (expected name in request was LOONGARCH) |
| Starting HEAD | 93eed2369b295eb8b67dd654e667f16be11573de — Cleanup |
| Upstream | origin/LOONGARCH64 |
| Ahead / behind | 0 / 0 |
| Main relationship | HEAD is also origin/main and origin/LOONGARCH64; no branch-specific commits relative to main |
| Remote | origin = git@github.com:guideX/guideXOS-Hypervisor.git |
| Tracked paths | 450 |
| Untracked paths | 0 |
| Tracked paths matching ignore rules | 20; historical logs, Visual Studio test_elf build state, and tools/codex_ia64_dump.exe |
| Working tree | Clean before audit; no owner changes were present |
| Object integrity | git fsck --full --no-reflogs completed with exit code 0 and no reported errors |

The checkout was not switched, reset, cleaned, rebased, merged, or fetched. The remote branches include IA64, AARCH64, MIPS64, PPC64, RISCV, SPARC64, main, and LOONGARCH64. The other architecture branches were not checked out or modified.

### History and phase markers

There are no LoongArch-related commits in the available history, and no LoongArch phase sequence or phase document exists. The LOONGARCH64 and main refs point to the same Cleanup commit. The recent history on that line is IA-64 work. origin/IA64 has later IA-64 R32 commits, but that is a separate architecture history and is not a LoongArch sequence.

The tracked .phase file still says last_completed=IA64-POST-MADT-6 and next_expected=IA64-POST-MADT-7. docs/IA64_POST_MADT_7_CLOSEOUT.md already exists, so the marker is stale relative to the documentation. It was preserved unchanged. No LoongArch phase marker was advanced or created.

## 2. Repository implementation inventory

The content search over tracked files found no LoongArch, LA64, or LA32 implementation. CMakeLists.txt names the project IA64Emulator and builds IA-64 and RISC-V sources only. src/isa/ISAPluginRegistry.cpp auto-registers IA-64; it has no LoongArch factory. include/cpu_state.h defines IA-64 state with 128 general registers, predicate, branch, application, floating-point, and translation state. That state is not an LA64 register file.

RISC-V is not evidence of a LoongArch implementation. src/decoder/riscv_decoder.cpp provides decode/disassembly code; src/riscv/riscv_cpu.cpp documents that step does not execute instructions and that executeInstruction is a no-op. The RISC-V minimal execution CMake target also has no program entry point and fails to link.

src/loader/loader.cpp accepts EM_IA_64 in both ELF validation paths (lines 63 and 670); include/loader.h defines EM_IA_64 only. src/loader/KernelValidator.cpp also rejects machines other than EM_IA_64. Generic memory, VM, timer, device, snapshot, and checkpoint code exists, but it is wired to the IA-64 state/platform and has no LoongArch adaptation. It is not counted as LoongArch support.

### LoongArch subsystem coverage matrix

All statuses below describe support for the LA64 target in this repository. Code for a different architecture or a shared generic interface does not qualify as an LA64 implementation.

| Subsystem | Status | Finding |
|---|---|---|
| CPU state and register representation | MISSING | No LA64 CPU state. Existing CPU state is IA-64; the RISC-V state is separate. |
| Instruction fetch | MISSING | No LoongArch fetch path or CPU step loop. |
| Instruction decoding | MISSING | No LoongArch decoder or decoder registration. |
| Instruction dispatch and execution | MISSING | No LoongArch execution handlers. |
| GPRs and architectural zero register | MISSING | No 32-register LA64 file or r0 write suppression. |
| Integer arithmetic, logic, immediate decode, sign extension | MISSING | No LoongArch operations or operand formats. |
| Branches and control flow | MISSING | No LoongArch branch/jump behavior or PC update. |
| Loads, stores, atomics, and ordering | MISSING | No LoongArch address calculation, access widths, LL/SC, AM*, or barriers. |
| Floating-point state and instructions | MISSING | No LoongArch FPR/FCSR state or floating-point handlers. |
| LSX and LASX | MISSING | No vector state or extension handlers. |
| CSRs, privilege levels, IOCSR, cache operations | MISSING | No LoongArch control state or PLV model. |
| Exception entry and return | MISSING | No LoongArch exception causes, vectors, or return sequence. |
| Interrupt delivery and timers | MISSING | Generic timer/interrupt classes are not bound to a LoongArch CPU or platform. |
| Virtual memory, TLB, and page-table walk | MISSING | Existing MMU/translation paths are not LoongArch-compatible. |
| MMIO, platform, and device integration | MISSING | No LoongArch machine, interrupt controller, or board model. |
| ELF/ABI loading | MISSING | ELF validation is hard-coded for EM_IA_64; no EM_LOONGARCH or LA relocations. |
| Firmware and guest boot | MISSING | EFI/ACPI/SAL code is IA-64-specific; no LoongArch firmware or boot contract. |
| CPU serialization and snapshot restoration | MISSING | Checkpoint/snapshot code serializes existing IA-64 machine state; no LA state format. |
| Debugging, tracing, and disassembly | MISSING | No LoongArch disassembler, trace decoder, or debugger integration. |
| SMP and interprocessor interrupts | MISSING | No LoongArch multi-core state, interrupt delivery, or IPI model. |

No subsystem is IMPLEMENTED_AND_QUALIFIED, IMPLEMENTED_PARTIALLY_QUALIFIED, IMPLEMENTED_UNQUALIFIED, PARTIAL, or STUB for LoongArch. The absence of an LA execution path means no architectural correctness claim can be made.

## 3. Instruction coverage inventory

The coverage columns apply to every family: decoder = none; execution handler = none; implemented operand widths = none; LoongArch qualification tests = none. The examples below identify families from the architecture references, not supported instructions in guideXOS.

| Mnemonic family / examples | Decoder | Handler | Supported widths | Qualification and limitations |
|---|---|---|---|---|
| Integer arithmetic: add.w, add.d, addi.w, addi.d, sub.w, sub.d | MISSING | MISSING | None | No instruction fixture or semantic test. |
| Shifts and bit operations: sll.*, srl.*, sra.*, and/or/xor, bstrins.*, bstrpick.* | MISSING | MISSING | None | No decode or execution path. |
| Immediate and PC-relative formation: lu12i.w, lu32i.d, lu52i.d, pcalau12i | MISSING | MISSING | None | No immediate extraction, sign extension, or PC-relative tests. |
| Branches and jumps: beq, bne, blt, bge, b, bl, jirl | MISSING | MISSING | None | No control-flow or link-register behavior. |
| Scalar and boundary-checked memory: ld.*, st.*, ldgt.*, stgt.* | MISSING | MISSING | None | No LoongArch memory access semantics. |
| Atomic memory: ll.*, sc.*, amadd.*, amcas.* | MISSING | MISSING | None | No reservation, atomicity, or memory-order qualification. |
| Barriers and cache: dbar, ibar, cache operations | MISSING | MISSING | None | No barrier or cache-maintenance model. |
| CRC and miscellaneous base operations: crc.*, cpucfg, rdtime.* | MISSING | MISSING | None | No decode, implementation-defined feature handling, or timer model. |
| Base floating point: fadd.*, fsub.*, fmul.*, fdiv.*, comparisons and conversions | MISSING | MISSING | None | No FPR/FCSR state or IEEE behavior tests. |
| Privileged, CSR, IOCSR, exception, and TLB operations: csrrd, csrwr, csrxchg, ertn, tlb*, invtlb, lddir, ldpte | MISSING | MISSING | None | No privilege, CSR, exception, or translation path. |
| LSX and LASX vector families | MISSING | MISSING | None | No vector register file or vector operation path. |
| LBT and other extension families | MISSING | MISSING | None | No extension selection or feature discovery. |

Because no LoongArch decoder or handler exists, there are no LoongArch unsupported encodings whose behavior can be evaluated. In particular, this audit found no LA instruction that silently returns success, behaves as a NOP, advances the PC incorrectly, raises an incorrect exception, or corrupts unrelated state. This is an absence of an execution path, not a qualification result.

## 4. Build and test baseline

### Host toolchains

Available: CMake 4.3.1, Ninja 1.13.2, MinGW-w64 GCC/G++ 15.2.0 targeting x86_64-w64-mingw32. No MSVC/clang compiler, LoongArch cross compiler, LoongArch assembler/disassembler, or QEMU LoongArch user/system emulator was found on PATH.

### Build configurations

Both isolated CMake configurations succeeded:

| Configuration | Command | Result |
|---|---|---|
| Debug | cmake -S . -B E:/CodexArtifacts/guideXOS_Hypervisor/loongarch0-93eed236-20261208/build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug | Configure/generate passed. |
| Release | cmake -S . -B E:/CodexArtifacts/guideXOS_Hypervisor/loongarch0-93eed236-20261208/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE=-O3 -UNDEBUG | Configure/generate passed; generated compile flags contain -O3 -UNDEBUG, so assertions remain enabled. |

Debug aggregate build command: cmake --build E:/CodexArtifacts/guideXOS_Hypervisor/loongarch0-93eed236-20261208/build-debug --parallel 4. Ninja reached the link stage at 1421/1450 actions. ia64emu.exe and ia64emu_tests.exe linked. test_cpu_execution.exe and test_mov_imm.exe failed to link with 86 undefined-reference diagnostics, including Winsock imports such as __imp_WSAStartup, __imp_socket, __imp_accept, __imp_send, and __imp_recv. Those targets include RestAPIServer/WebUIServer code but do not link ws2_32. The build log contains 3,737 warning diagnostics, mainly repeated unused-parameter/function warnings, NOMINMAX redefinitions, and ignored MSVC pragmas under MinGW.

The Release aggregate build was started, then stopped at 349/1450 actions to limit additional load while unrelated architecture builds were active on the host. This is an incomplete aggregate attempt, not a pass or a build failure. The selected Release targets for the six runnable CTest suites linked successfully. A direct Release build of test_cpu_execution.exe failed at link with the same missing Winsock imports.

An isolated build of the existing test_riscv_minimal_execution target fails at link with undefined reference to WinMain: its CMake target lists only src/decoder/riscv_decoder.cpp and contains no main function. This is a project target issue, not a LoongArch failure.

The Debug selected-target build also exposed two test-target link errors. test_syscall_dispatcher.exe has unresolved Winsock imports because ws2_32 is not linked. test_elf_validation.exe has unresolved project symbols, including ComputeIa64EfiAliasBase and IA64ISAPlugin methods, because its declared source set is incomplete. The remaining unbuilt test executables were not removed or bypassed.

### CTest results

CMake registers 12 CTest suites: BasicTests, NewInstructionTests, EfiMemoryMapTests, IA64SalTests, VMCheckpointTests, SyscallTests, DebuggerTests, ProfilerTests, FuzzerTests, VMIsolationTests, RiscVDecoderSmokeTest, and ELFValidationTests. The full Debug and Release CTest invocations each reported the same state:

| Result | Count | Suites |
|---|---:|---|
| Passed | 6 | BasicTests, NewInstructionTests, EfiMemoryMapTests, IA64SalTests, VMCheckpointTests, RiscVDecoderSmokeTest |
| Failed while executing | 0 | No executed CTest suite returned a test failure. |
| Not Run | 6 | SyscallTests, DebuggerTests, ProfilerTests, FuzzerTests, VMIsolationTests, ELFValidationTests; required executables were not produced by the failed target build. |
| Marked Skipped | 0 | CTest reported these as Not Run, not Skipped. |

The BasicTests executable reports 10 internal cases, 10 passed, 0 failed. The RISC-V decoder suite calls 11 named decoder cases. NewInstructionTests reports all of its internal checks passed. These are IA-64/shared-infrastructure and RISC-V decoder checks; none qualify LoongArch.

Additional Debug executables were run directly: test_ia64_acpi.exe passed 7 named cases; test_ia64_interrupt_controller.exe passed; test_ia64_processor_interrupt_block.exe passed; test_riscv_fetch_decode.exe passed its fetch/decode traces; test_isa_plugin.exe failed at tests/test_isa_plugin.cpp:1551, where IA-64 NaT physical-register state serialization did not match the asserted value. Thus 4 of these 5 direct executable runs passed and 1 failed.

There are zero LoongArch-specific tests. The checkout has no MIPS64, PPC64, or AArch64 implementation/tests in this branch; no branch was switched to run tests from those architectures. The RISC-V checks qualify its decoder only, not the stub CPU execution path.

Assertion accounting: the CTest source set contains 118 literal assert call sites: 18 in test_main.cpp, 7 in test_efi_memory_map.cpp, 50 in test_syscall_dispatcher.cpp, and 43 in test_debugger.cpp. The other CTest sources use custom checks. The 25 assert call sites in the two passed assert-based sources ran without failure; the 93 in the two Not Run sources did not execute. Existing harnesses do not expose a global dynamic assertion count, and looped calls can execute a static call site more than once. No tests were modified.

## 5. Historical artifact inventory

E:/CodexArtifacts/guideXOS_Hypervisor exists. The prior path D:/dev/guideXOS_Hypervisor/.codex_tmp is missing. No repository-local artifacts or artifact directory were found for LoongArch; no files were deleted, moved, regenerated, or overwritten.

The only LoongArch-related historical item located was a Linux source checkout:

| Artifact | State |
|---|---|
| E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv18-linux-source/linux | Linux 6.12 source checkout at adc218676eef25575469234709c2d87185ca223a. The overall checkout has 78 pre-existing modified tracked paths; no modifications were reported under arch/loongarch. It was inspected read-only and preserved. |
| arch/loongarch subtree | 301 files, 1,216,666 bytes total. Source only; no built kernel or guest image. |
| Kernel/guest outputs | No LoongArch vmlinux/Image, initramfs, EFI firmware, ISO, disk image, checkpoint, trace, or instruction fixture was located in the artifact path/name scan. |
| Emulator | No LoongArch reference emulator binary was located; no QEMU LoongArch command is installed. |

Selected source artifact fingerprints:

| Path | Bytes | SHA-256 |
|---|---:|---|
| arch/loongarch/Makefile | 6,322 | B2D4B865EDD5616B056B7C01FA20FEBEB9EB272E6271ADAA4C96C18C44E6213B |
| arch/loongarch/kernel/entry.S | 2,140 | 490341FCB61FB1A87885A207C91203F9F14DDB0B17718D90041A2DCCBE9AFC85 |
| arch/loongarch/kernel/setup.c | 15,187 | 231745C8291E0303BE31C33CE423B352404361A58A4A3AC725FF5407B223CD23 |
| arch/loongarch/mm/tlb.c | 7,774 | DA938837AF8AA989153AF749FDE7AC805D942D275E120EF9B00A2CC89C0FE55C |

Build products and test logs from this audit are stored outside the repository at E:/CodexArtifacts/guideXOS_Hypervisor/loongarch0-93eed236-20261208. The 20 pre-existing tracked files matching ignore patterns were left unchanged.

## 6. Architectural reference inventory

No architecture revision is selected or implemented in the repository. For LOONGARCH-1, pin LA64 base behavior to LoongArch V1.1 and record the profile explicitly before implementation.

| Reference | Exact revision / snapshot | Relevant location |
|---|---|---|
| Official LoongArch Reference Manual, Volume 1: Basic Architecture | V1.11, March 2025, original Chinese Loongson manual. The official English translation hosted by the documentation project is V1.10 and should be treated as a translation/supplement. | [Official V1.11 PDF](https://loongson.cn/uploads/images/2025032109191292796.%E9%BE%99%E6%9E%B6%E6%9E%84%E5%8F%82%E8%80%83%E6%89%8B%E5%86%8C%E5%8D%B7%E4%B8%80_r1p11.pdf); [Loongson download center](https://www.loongson.cn/download/index); [English translation](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html). |
| LoongArch documentation source | Current main snapshot e0d6592229d9e00e512bd28b688a7f20b171714f; release tag 2023.04.20 is f05f84435aca5e4d166ed0f147d8e9e9cb30911c. | [Loongson/LoongArch-Documentation](https://github.com/loongson/LoongArch-Documentation/tree/e0d6592229d9e00e512bd28b688a7f20b171714f). |
| Reference Manual Volume 2: Vector Extensions | Version 1.00; documentation index labels the volume TBD, so treat as supplementary until its normative scope is confirmed. | [Volume 2 PDF](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol2-EN.pdf); [documentation index](https://loongson.github.io/LoongArch-Documentation/README-EN.html). |
| Reference Manual Volume 3: Virtualization and Binary Translation Extensions | Version 1.00, page marked TBD; insufficient alone to define a complete virtual platform. | [Volume 3 page](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol3-EN). |
| Official LoongArch ABI specifications | Source snapshot 44ef5f63e1755e1a165915ea3b2d98d35f68eed0; VERSION reports global v2.50, PCS v20251210, ELF v20251210, DWARF v20230425. | [la-abi-specs](https://github.com/loongson/la-abi-specs/tree/44ef5f63e1755e1a165915ea3b2d98d35f68eed0), especially lapcs.adoc and laelf.adoc; [VERSION](https://raw.githubusercontent.com/loongson/la-abi-specs/44ef5f63e1755e1a165915ea3b2d98d35f68eed0/VERSION). |
| QEMU reference implementation | QEMU HEAD snapshot 1774f2209b91274da1b83294a08ae1ab08995cd6. Supplementary implementation evidence, not the architectural authority. | [target/loongarch](https://github.com/qemu/qemu/tree/1774f2209b91274da1b83294a08ae1ab08995cd6/target/loongarch), including CPU and translation sources; platform sources are under hw/loongarch. |
| Upstream Linux LoongArch | Linux HEAD snapshot 36727e33dc6a7655d52370afb22696a0b418d70c. Supplementary OS integration evidence. | [arch/loongarch](https://github.com/torvalds/linux/tree/36727e33dc6a7655d52370afb22696a0b418d70c/arch/loongarch), including kernel/entry.S, kernel/traps.c, kernel/cpu-probe.c, and mm/tlb.c. |
| GNU binutils LoongArch definitions | binutils-gdb HEAD snapshot d64a8cdb92f300b7930e976343431cfeca30ecd9. | [opcodes/loongarch-opc.c](https://sourceware.org/git/?p=binutils-gdb.git;a=blob;f=opcodes/loongarch-opc.c;hb=d64a8cdb92f300b7930e976343431cfeca30ecd9), gas/config/tc-loongarch.c, and include/opcode/loongarch.h. |
| LLVM LoongArch definitions | llvm-project HEAD snapshot b7b29373cb3a75bc88a81aba8ffaf074c7b7d4b8. | [llvm/lib/Target/LoongArch](https://github.com/llvm/llvm-project/tree/b7b29373cb3a75bc88a81aba8ffaf074c7b7d4b8), plus llvm/test/MC/LoongArch and llvm/test/CodeGen/LoongArch. |

The toolchain/emulator source snapshots above are captured reference points, not locally installed tools and not proof of guideXOS behavior. The official Volume 1 manual remains the primary normative source.

## 7. Authentic guest execution readiness

| Milestone | Demonstrated for LoongArch? | Evidence |
|---|---|---|
| Individual encoded instruction | No | No decoder or LA CPU execution entry point. |
| Small assembled instruction sequence | No | No assembler, harness, or execution semantics. |
| Bare-metal ELF | No | Existing loader and validator require EM_IA_64; no EM_LOONGARCH support. |
| Freestanding guest | No | No LA CPU, memory/exception model, or loader support. |
| Authentic Linux instructions | No | Only Linux source exists; no LA execution path or reference binary/toolchain installed. |
| Linux kernel initialization | No | No LA exception/CSR/TLB, interrupt, timer, platform, firmware, or device-tree/boot integration. |
| Linux userspace | No | No kernel boot, syscall, ABI, or userspace execution path. |

Highest demonstrated LoongArch milestone: none. The Linux 6.12 source tree is not a built guest and was not treated as boot evidence. Concrete prerequisites include an LA64 state/decoder/execution core, explicit unsupported-instruction exceptions, privilege/CSR and exception behavior, LA memory ordering and atomics, virtual translation/TLB, platform interrupt/timer/MMIO integration, EM_LOONGARCH and psABI loading, firmware/boot contract, and reproducible LA64 fixtures. No Linux boot claim is made.

## 8. Recommended next phase

Recommend **LOONGARCH-1 — LA64 execution substrate and integer arithmetic slice**. This is the appropriate continuation because no LoongArch code or phase history exists. It establishes a testable architectural boundary without attempting Linux boot or the full ISA.

Acceptance criteria:

1. Pin a documented LA64 profile: LoongArch V1.1 per Volume 1 V1.11, and the selected ELF/PCS profile from the current ABI specification. Explicitly defer LA32, LSX, LASX, LBT, and virtualization extensions unless separately scoped.
2. Add an LA64 CPU state with 32 64-bit GPRs, immutable r0 semantics, a 64-bit PC, reset behavior, and a versioned state serialization round trip. Add no LA32 behavior by implication.
3. Add a memory-backed fixed-width instruction fetch and decoder interface with exact raw-word, operand, and immediate results for a bounded integer subset. Unsupported/invalid instructions must produce an explicit architectural error and must not silently succeed or corrupt state.
4. Implement and independently qualify only add/sub register and immediate forms for W and D widths (add.w, add.d, addi.w, addi.d, sub.w, sub.d), including W-result sign-extension rules, zero-register behavior, and PC progression.
5. Check encodings and semantics against Volume 1 and fixtures produced/disassembled with a pinned GNU or LLVM toolchain; compare the supported subset against a pinned QEMU reference. Keep reference tools and fixtures versioned in the evidence.
6. Add focused debug and optimized tests with assertions active, plus regression runs for the existing IA-64 and RISC-V suites that can be built. Record unsupported CMake tests separately instead of weakening them.
7. Deliver a small executable CPU qualification harness, encoded instruction fixtures, LA64 state/decoder/handler source, and an updated subsystem/instruction matrix. Do not claim ELF, firmware, bare-metal, Linux, or userspace support in LOONGARCH-1.

## 9. Changes and synchronization

This audit changed no source files, tests, build configuration, phase markers, historical artifacts, or other architecture branches. The report is the only intended tracked addition. Build products and evidence logs are external to the repository. No push or synchronization operation was performed.
