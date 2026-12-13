# X86-1 IA-32 Foundation Qualification

## Result

Primary outcome: **X86_FOUNDATION_ACCEPTED** for the bounded X86-1 instruction fixture.

This accepts the initial architectural state, fetch/decode path, listed MOV/NOP semantics, production VM integration, and deterministic architectural-state continuation described below. It does not claim general IA-32 compatibility, operating-system boot, firmware execution, complete protected mode, or full-machine VM snapshots.

## Repository identity and preflight

| Item | Starting value |
| --- | --- |
| Repository | `D:\dev\guideXOSHypervisor_X86` |
| Branch | `X86` |
| Starting HEAD | `93eed2369b295eb8b67dd654e667f16be11573de` |
| Upstream | `origin/X86` |
| Remote | `origin git@github.com:guideX/guideXOS-Hypervisor.git` (fetch and push) |
| Starting worktree | Clean |
| Platform/toolchain | Windows, CMake 4.3.1, Ninja 1.13.2, MinGW-w64 GCC 15.2.0 |
| Independent encoding tools | NASM 2.16.03; NDISASM 2.16.03 |
| Independent execution reference | Unicorn 2.1.4, x86 32-bit mode |

The initial scan found the production `IISA` plugin registry and VM/CPU path, the IA-64 plugin, and a RISC-V decoder. It found no IA-32 execution plugin or x86-specific phase marker. The existing `.phase` belongs to IA-64 (`IA64-POST-MADT-6` / `IA64-POST-MADT-7`) and is unchanged. Initial Git status was clean; the remote's advertised state could not be refreshed during preflight, so the baseline was recorded from the local upstream tracking configuration.

Baseline regression runs before implementation:

| Target | Baseline result |
| --- | --- |
| `test_cpu_execution` | Passed after the MinGW Winsock link workaround below |
| `test_riscv_fetch_decode` | Passed |
| `test_isa_plugin` | Existing failure at the IA-64 NaT serialization assertion in `tests/test_isa_plugin.cpp:1551` (`GetGRNaTPhysical(NUM_GENERAL_REGISTERS)`) |

The existing `test_cpu_execution` link omits Winsock libraries under MinGW. Baseline and X86-1 CMake test builds therefore use `-DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32`; this is a build-directory-only workaround and does not change repository-wide linker configuration. The existing source emits unrelated compiler warnings in both configurations.

## Architectural profile and state

X86-1 defines `FLAT32_FIXTURE`, an explicit test/execution profile with CR0.PE set, a 32-bit code segment at selector `0x08`, flat base-zero segment caches with effective limit `0xffffffff`, and data selectors `0x10`. The segment caches record access rights and default-size/granularity attributes. The fixture starts EFLAGS at `0x202`, initializes all general registers to zero except ESP, and sets EIP to the fixture load address. It is deliberately configured by `configureFlat32Fixture`; plugin reset itself creates an uninitialized state and does not impersonate a hardware reset.

EAX, ECX, EDX, EBX, ESP, EBP, ESI, and EDI are the canonical 32-bit registers. The low 16-bit aliases preserve their upper halves on write. Encodings 0–3 select AL/CL/DL/BL, and encodings 4–7 select AH/CH/DH/BH within EAX/ECX/EDX/EBX. EFLAGS writes preserve only represented, writable fields and force reserved bit 1 to one. NOP and MOV do not alter EFLAGS.

The version-1 state codec is a 136-byte `GX32` record encoded byte-by-byte in little-endian order: magic/version/profile and reserved header, CR0/EIP/EFLAGS, eight GPRs, and six explicit selector/base/effective-limit/access-rights/attributes/valid segment-cache records. It contains no host pointers, padding, or host-endian structure copies. Restore validates the version, EFLAGS reserved-bit invariants, profile, and the exact flat-fixture segment layout before replacing live state.

`REAL_ADDRESS` and `PROTECTED32` are named future profile slots, not implemented execution modes. The current decoder executes only the configured flat fixture and enforces its CS cache, CS limit, 32-bit linear bounds, and guest-memory size. There is no descriptor-table loading, segment-register instruction, paging, privilege checking, interrupt or exception delivery, I/O, or long mode. This is a controlled protected-mode-shaped fixture, not a complete protected-mode implementation or authentic machine reset.

## Production integration

`IA32ISAPlugin` is registered in the existing `ISAPluginRegistry` as `IA-32`. It implements the shared `IISA` state, decode, execute, step, PC, and diagnostic interfaces. CMake includes the plugin in the normal source/header sets. The existing `CPU::readGR` and `CPU::writeGR` accessors delegate to the IA-32 architectural GPRs when that plugin is attached. The qualification test creates an actual `VirtualMachine` with the `IA-32` registry name, loads NASM-produced bytes with `VirtualMachine::loadProgram`, configures the explicit profile, and steps through `VirtualMachine::step`.

The program has 37 instructions. The test compares EIP, EFLAGS, and all eight GPRs after every VM step against an independently generated Unicorn trace. It stops at the fixture's external end address; no guest halt opcode or production test escape was introduced.

## Implemented instruction encodings

| Form | X86-1 behavior |
| --- | --- |
| `90` | NOP |
| `B0+rb ib` | MOV 8-bit register, immediate; includes AH/CH/DH/BH aliases |
| `B8+rd id` | MOV 32-bit register, immediate |
| `66 B8+rw iw` | MOV 16-bit register, immediate; upper 16 bits preserved |
| `88 /r`, `8A /r` | MOV 8-bit register to/from register, ModR/M `mod=11` only |
| `89 /r`, `8B /r` | MOV 32-bit register to/from register, ModR/M `mod=11` only |
| `66 89 /r`, `66 8B /r` | MOV 16-bit register to/from register, ModR/M `mod=11` only |

The operand-size override is implemented for applicable MOV forms. Address-size override, LOCK/REP and segment overrides are classified as unsupported prefixes. A recognized, otherwise-valid MOV memory form is classified as unsupported addressing and reports its decoded length. A known legacy instruction outside the implemented subset (including HLT) is reported as valid but unimplemented. Bytes outside the limited X86-1 opcode table are reported as unsupported; this status is not a complete IA-32 `#UD` validity determination. The decoder positively classifies only the invalid encodings it can establish from implemented forms (for example LOCK on MOV/NOP). No guest exception delivery is claimed.

Fetch is one byte at a time and validates the CS offset and limit, 32-bit linear address, and `IMemory::GetTotalSize()` before each read. No fetch reads beyond 15 bytes. A failure to finish a supported encoding reports truncation/fetch/segment status and leaves architectural state unchanged. The parser does not execute or advance EIP on decode failure. No REX or long-mode interpretation is present.

## Independent references and fixture provenance

Architectural references:

1. [Intel 64 and IA-32 Architectures Software Developer Manuals landing page](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html), version 093 as listed at qualification time. Volume 1, §§3.3–3.7 covers memory models, general-purpose and segment registers, EFLAGS, EIP, operand/address sizes, and operands. Volume 2, §2 covers instruction format and prefixes; §2.3.11 specifies the maximum instruction length. Volume 2, §4, “MOV—Move,” covers the encodings implemented here; §4, “NOP—No Operation,” covers `90`.
2. [Intel SDM combined PDF](https://cdrdv2-public.intel.com/874240/325462-sdm-vol-1-2abcd-3abcd-4.pdf), the official combined-volume reference linked from the Intel manual set.
3. Intel [Volume 2A](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf) and [Volume 2B](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf) instruction-format and instruction-entry PDFs.

The independent source is [`tests/fixtures/x86/x86_phase1.asm`](../../tests/fixtures/x86/x86_phase1.asm), assembled with NASM 2.16.03 into [`x86_phase1.bin`](../../tests/fixtures/x86/x86_phase1.bin). NDISASM 2.16.03 disassembled the fixture in 32-bit mode at origin `0x1000`; the stream occupies 107 bytes and ends at EIP `0x106b`. The fixture covers every 32-bit register, all eight byte-register encodings, high/low alias overlap, both register-direct MOV directions, 16-bit overrides, immediate zero/sign-bit/all-one patterns, and mixed lengths.

[`tools/x86_phase1_unicorn_reference.py`](../../tools/x86_phase1_unicorn_reference.py) runs the bytes in Unicorn 2.1.4 (`UC_ARCH_X86`, `UC_MODE_32`) and records post-instruction architectural state in [`x86_phase1_reference.tsv`](../../tests/fixtures/x86/x86_phase1_reference.tsv). The checked-in reference contains 37 steps, initial EFLAGS `0x202`, ESP `0x90000`, and end EIP `0x106b`. This is independent execution evidence for the listed encodings and fixture state; it is not evidence of boot capability.

SHA-256:

| Artifact | SHA-256 |
| --- | --- |
| NASM source | `C796F788BB1D09E481243A0312764CC250FF5BA58EDA21AA854423FEBE79C27E` |
| Machine code | `7B7C4C21C858E92FCAD3C9EA143BE9611D8D452BD17676146AC627FFD65C81E5` |
| Unicorn trace | `C9F57BF0E239E55DBD66F797238A56CDFD0EDA5D39B2CEDEEC9719E9F445FFBB` |

## Reproduction commands

Run from the repository root in PowerShell. Build directories are outside the repository.

```powershell
cmake -S . -B "$env:TEMP\guidexos-x86-debug" -G Ninja `
  -DCMAKE_BUILD_TYPE=Debug `
  -DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32
cmake --build "$env:TEMP\guidexos-x86-debug" --target test_ia32_execution -j 4
& "$env:TEMP\guidexos-x86-debug\bin\test_ia32_execution.exe"

cmake -S . -B "$env:TEMP\guidexos-x86-release" -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32
cmake --build "$env:TEMP\guidexos-x86-release" --target test_ia32_execution -j 4
& "$env:TEMP\guidexos-x86-release\bin\test_ia32_execution.exe"
```

To regenerate independent artifacts, use `nasm -f bin tests/fixtures/x86/x86_phase1.asm -o tests/fixtures/x86/x86_phase1.bin`, then `ndisasm -b 32 -o 0x1000 tests/fixtures/x86/x86_phase1.bin`. Install Unicorn 2.1.4 in the Python environment and run `python tools/x86_phase1_unicorn_reference.py tests/fixtures/x86/x86_phase1.bin tests/fixtures/x86/x86_phase1_reference.tsv`.

The focused test uses an always-active `require` helper rather than C `assert`, so its checks remain enabled in optimized Release builds with `NDEBUG`.

The existing MMU harness is not registered in the repository CMake graph. The direct Debug build used for its run was:

```powershell
g++ -std=c++20 -I include tests/test_mmu.cpp src/mmu/mmu.cpp `
  src/memory/memory.cpp src/core/cpu.cpp `
  -o "$env:TEMP\guidexos-x86-debug\bin\test_mmu.exe"
& "$env:TEMP\guidexos-x86-debug\bin\test_mmu.exe"
```

## Acceptance gate matrix

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Repository and architectural profile | Pass | Clean starting worktree; independent `.phase-x86`; documented bounded profile; IA-64 marker preserved |
| B — Architectural state | Pass | GPR aliases, EIP/EFLAGS, segment fixture cache, invariants, deterministic versioned codec tests |
| C — Fetch and decode | Pass | Variable-length bounded fetch; 15-byte cap; truncation, segment/memory bounds, prefix/opcode and addressing diagnostics; failed decode preservation |
| D — Instruction semantics | Pass | All register-direct combinations and required immediate/alias/flags/EIP cases in Debug and Release |
| E — Production execution | Pass | VM loads independently assembled bytes and executes via registered IA-32 plugin/CPU step path |
| F — Reference agreement | Pass | NASM/NDISASM 2.16.03 and Unicorn 2.1.4; 37 per-instruction VM state comparisons |
| G — Deterministic continuation | Pass | Versioned architectural state restored into a second VM at step 18; remainder matches uninterrupted VM and Unicorn trace |
| H — Builds and regressions | Pass for X86-1; existing shared failures remain | Focused Debug/Release pass; CPU, VM checkpoint, and RISC-V suites pass; pre-existing IA-64 ISA assertion and unchanged MMU hook-monitoring failures are recorded below |
| I — Documentation and preservation | Pass | This report and `.phase-x86`; shared IA-64 `.phase` remains unchanged |

## Test and regression results

| Target/configuration | Result |
| --- | --- |
| `test_ia32_execution` Debug | Passed |
| `test_ia32_execution` Release | Passed |
| `test_cpu_execution` | Passed (Debug) |
| `test_riscv_fetch_decode` | Passed (Debug) |
| `test_isa_plugin` | Fails at the same pre-existing IA-64 NaT assertion observed before changes (`tests/test_isa_plugin.cpp:1551`) |
| `test_mmu` (direct build; not registered with CMake) | 10 checks pass; existing `Hook-based Monitoring` check fails. The test and linked MMU, memory, and CPU state sources are unchanged by X86-1. |
| `test_vm_checkpoint` | Passed (Debug) |
| `test_riscv_decoder` | Passed (Debug) |

The IA-64 plugin failure is recorded as pre-existing because the same executable and assertion failed at baseline before IA-32 changes. The MMU hook-monitoring failure is in the existing unregistered harness and unchanged test/MMU/memory/CPU-state sources; the other ten MMU checks pass. The full-machine VM checkpoint manager remains IA-64-specific; X86-1 validates deterministic serialized architectural-state continuation by loading the same code into a second VM and restoring the IA-32 plugin state. RAM/device snapshot restore is outside this phase.

## Known limitations and deferred work

- No firmware, boot sector, bootloader, ISO, or operating system has been executed.
- No authentic reset-vector state or complete real-address/protected-mode transition exists.
- Only the listed MOV/NOP encodings execute; no arithmetic, flags-producing instructions, stack, branch, control, system, I/O, interrupt, or exception semantics exist.
- MOV memory operands are recognized but not executed. Address-size, LOCK/REP, segment overrides, and repeated operand-size prefixes are unsupported.
- There is no descriptor table, privilege enforcement, paging, TLB, A20 behavior, physical bus model, x86 device platform, or long mode.
- Unsupported opcode classification is deliberately scoped to the X86-1 table and selected known-valid legacy opcodes; it is not a complete decoder's instruction-validity verdict.
- The repository-wide VM snapshot codec does not yet checkpoint IA-32 CPU/RAM/device state.

## Recommended X86-2 scope

Build from this fixture toward a boot-capable CPU in measured layers: add memory-backed MOV operands and address-size handling; implement arithmetic/logical operations and flags with differential tests; add control flow, stack, and precise exceptions; define descriptor-table and real/protected-mode transition state; then add paging, privilege, interrupts, timers, firmware/device platform, and whole-VM snapshots. Keep independent instruction-reference tests at each layer. Do not claim firmware or OS boot until a separately sourced boot fixture succeeds end to end.

## Final repository status

The implementation and test artifacts are committed on branch `X86`, with `origin/X86` as the configured upstream. The implementation commit is `6e6e23b`; this report records the following status-only commit. Before implementation, local `HEAD` and the cached `origin/X86` ref were even (0 ahead / 0 behind). At final handoff the local branch is two commits ahead and zero behind that cached ref. The cached ref could not be refreshed: both `git fetch origin` and the normal `git push origin X86` returned `git@github.com: Permission denied (publickey).` The remote HEAD and live ahead/behind counts therefore could not be verified. The local worktree is clean after the report update commit. No build outputs are stored in the repository. The shared IA-64 `.phase` remains at `IA64-POST-MADT-6` / `IA64-POST-MADT-7`.
