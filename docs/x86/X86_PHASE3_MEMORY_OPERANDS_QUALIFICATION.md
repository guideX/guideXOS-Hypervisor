# X86-3 IA-32 memory operands qualification

## Starting point

Repository `D:\dev\guideXOSHypervisor_X86`, branch `X86`, starting HEAD `11af62b4aafe3badbd09e65b51d83dd9fac20887`. The worktree was clean. The cached `origin/X86` tracking ref matched HEAD. The configured remote uses SSH. X86-2 was accepted in `.phase-x86` and the X86-1 and X86-2 qualification reports were reviewed.

The execution profile remains the explicitly configured flat 32-bit fixture. It has no authentic reset, firmware boot, protected-mode completion, paging or OS boot capability.

## Architectural references

Intel, *Intel 64 and IA-32 Architectures Software Developer’s Manual*, Volume 2, order 325383-084US, June 2024, [official PDF](https://cdrdv2-public.intel.com/825760/325383-sdm-vol-2abcd.pdf). Section 2.1 covers legacy instruction format, prefixes, displacement and immediate fields. Section 2.1.5 and Tables 2-1 through 2-3 specify 16-bit and 32-bit ModR/M and SIB forms and default segments. The MOV, LEA, ADD, ADC, SUB, SBB, CMP, AND, OR, XOR, TEST, INC, DEC, NEG and NOT entries specify encodings, flags and protected-mode exceptions. The profile reports emulator errors without delivering architectural exceptions.

## Addressing and instructions

The decoder records register, memory and immediate operands, operand width, address width, base, index, scale, displacement width, default segment and immediate sign extension. All 32-bit ModR/M memory forms and SIB scales are supported. Mod 00 r/m 5 and SIB base 5 omit the base and consume disp32. SIB index 4 omits the index. Disp8 is sign extended. Effective-address arithmetic wraps at 32 bits.

The `67` override selects 16-bit effective addresses, including BX/SI, BX/DI, BP/SI, BP/DI, SI, DI, BP, BX and direct disp16. The offset wraps at 16 bits. The `66` override independently selects 16-bit wide operands. Byte operands remain 8 bits. The default segment is SS for an actual EBP/ESP base or a BP-based 16-bit form, and DS otherwise. The flat caches have zero base and full limits. Segment overrides and LOCK execution remain unsupported. Repeated prefixes are rejected and instruction fetch is bounded to 15 bytes.

The [coverage matrix](coverage-matrix.md) lists the supported MOV, arithmetic, comparison, logical and unary encodings. MOV includes `C6 /0` and `C7 /0`. LEA accepts memory encodings only and computes the offset without accessing RAM or validating the selected segment. CMP and TEST do not write their operands. ADC and SBB use the incoming CF. INC and DEC preserve CF, NOT preserves flags, and NEG uses the accepted subtraction rules. Logical operations retain the X86-2 deterministic clearing of undefined AF. Other opcode extensions remain unimplemented.

## Memory and failures

The checked RAM interface resolves every page and checks permissions and physical bounds before a store. Noncontiguous physical mappings are supported. Fetch requires execute permission, data reads require read permission, and stores require write permission when the MMU is enabled. The existing read and write hooks run on resolved spans. All write hooks complete before any RAM bytes are committed. Registered device ranges are rejected, including partial overlaps. Other memory implementations must explicitly provide the checked RAM operations.

Loads and stores use little-endian byte assembly and permit unaligned ordinary RAM. The effective offset wraps before access. A multi-byte access must fit the segment and 32-bit linear range and may cross mapped pages. A denied store leaves RAM, flags, registers and EIP unchanged. Fetch failure and data failure have separate diagnostics. The emulator returns an execution exception and records the memory error. It does not inject #PF, #GP or #SS.

## Independent qualification

The ten programs in `tests/fixtures/x86/x86_phase3.asm` cover array accumulation and writeback, scaled indexing, EBP and ESP addressing, absolute and no-base SIB forms, carry chains, comparisons, logical and unary operations, LEA and mixed widths. `tools/x86_phase3_reference.py` assembles each case and records NDISASM listings and Unicorn traces. The SHA-256 manifest covers the source and generated artifacts. NASM and NDISASM 2.16.03 and Unicorn 2.1.4 were used.

Two independently initialized production VMs execute each program through the registered IA-32 plugin and CPU step path. Each instruction is compared with Unicorn on EIP, all GPRs, defined and preserved flags, and the entire guest RAM image. Trace masks exclude AF only while architecturally undefined. The direct qualification exercises every ModR/M and SIB encoding, displacement boundaries, address wrapping and 20,000 seeded random cases using xorshift seed `0x86A3C0DE`.

## Checkpoint scope

The in-memory VM snapshot captures RAM, page mappings and MMU enablement. Its CPU snapshot currently carries the legacy CPU state and does not restore the IA-32 plugin register file. Qualification therefore saves the version 1 IA-32 state as a sidecar, restores the VM snapshot into an independent VM, restores the sidecar, and continues from every instruction boundary. This checks RAM effects before and after loads, stores, read-modify-write operations, LEA and carry operations. The existing diagnostic on-disk checkpoint codec accepts IA-64 CPUs only. No IA-32 on-disk checkpoint support is claimed.

## Reproduction

Run from the repository root in PowerShell with CMake, Ninja, a C++20 compiler, NASM, NDISASM and Python with `unicorn==2.1.4` available.

```powershell
python -B tools/x86_phase3_reference.py
python -B tools/x86_phase3_reference.py --verify
foreach ($config in @('Debug','Release')) {
  $build = Join-Path $env:TEMP "guidexos-x86-3-$config"
  cmake -S . -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$config" '-DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32'
  cmake --build $build --target test_ia32_execution -j 4
  & "$build\bin\test_ia32_execution.exe"
  python -B tools/x86_phase3_regressions.py $build
}
```

The focused executable uses active checks in both configurations. The standalone MMU harness can be built with

```powershell
g++ -std=c++20 -I include tests/test_mmu.cpp src/mmu/mmu.cpp src/memory/memory.cpp src/core/cpu.cpp -o "$env:TEMP\test_mmu.exe"
& "$env:TEMP\test_mmu.exe"
```

The regression helper reuses the production objects from each focused MinGW build and compiles the shared test translation units with assertions enabled. The Release production objects remain optimized. To instrument the focused test, run

```powershell
python -B tools/x86_phase3_ubsan.py "$env:TEMP\guidexos-x86-3-Debug"
```

The UBSan helper instruments the IA-32 plugin and checked RAM implementation in the Debug build and relinks the focused test in trap mode.

## Results and handoff

Debug and optimized Release both passed the focused X86-1, X86-2 and X86-3 executable. Each configuration ran 53,096 address cases, including 20,000 seeded random cases, 6,376 ModR/M decode cases and 662,069 active X86-3 checks. The X86-2 oracle ran 753,438 cases and 8,287,819 checks with seed `0x86A2C0DE`.

The ten programs retired 132 instructions per VM. Both VMs agreed with Unicorn at every boundary, including the full RAM image. The independent restored VM completed 142 checkpoint continuations. Tests also covered unaligned and page-spanning accesses, noncontiguous mappings, denied writes and hooks, read-only CMP and TEST, unmapped LEA, device rejection and execute-only fetch.

| Gate | Result | Evidence |
| --- | --- | --- |
| A — X86-1 and X86-2 | Pass | Focused state, MOV, arithmetic and flags tests in both configurations |
| B — ModR/M | Pass | 6,376 decode cases with all register fields and memory forms |
| C — SIB and displacement | Pass | All SIB bytes, displacement boundaries and truncated fields |
| D — Effective addresses | Pass | Mathematical reference, wrapping and seeded random cases |
| E — MOV and LEA | Pass | Widths, aliases, memory forms and unmapped addresses |
| F — Arithmetic, logical and unary | Pass | Register oracle and independent memory fixtures |
| G — Permissions and atomicity | Pass | Cross-page and denied-store checks, hooks and device rejection |
| H — Unicorn | Pass | 132 instruction boundaries per VM |
| I — VM and checkpoints | Pass | Two independent VMs and 142 sidecar-assisted continuations |
| J — Builds and regressions | Pass | Debug and optimized Release, UBSan and named shared tests |
| K — Documentation and preservation | Pass | Architecture marker, fixture manifest and scoped changes |

### Regression results

The original X86-1 and X86-2 focused executable passed in Debug and Release before changes. The final focused executable passed in both configurations. GCC UBSan trap-mode instrumentation of the IA-32 plugin and checked RAM implementation passed the focused suite.

The shared CPU execution, VM checkpoint, RISC-V decoder and RISC-V fetch/decode tests passed in Debug and optimized Release. The IA-64 plugin serialization test reproduced the baseline NaT assertion at `tests/test_isa_plugin.cpp:1551` and exited 3 in both configurations. The MMU harness reproduced the baseline Hook-based Monitoring failure with ten other checks passing. That harness exits 0 despite the failure. Both exceptions were reproduced on the starting build before implementation. No new failures were observed in the named tests. The full suite was not run.

## Limits and next phase

The profile excludes device accesses, segment overrides, LOCK execution, alignment-check exception delivery and architectural exception injection. Memory permissions use the existing guest MMU. A read-modify-write instruction is qualified for the single-threaded ordinary RAM path. Device side effects and concurrent atomic operations are outside this scope.

X86-4 should add bounded control flow and stack operations, including conditional branches, JMP, CALL and RET. Qualify target and stack faults, instruction boundaries and checkpoint continuation against Unicorn before extending system execution.

## Git handoff

The implementation and qualification commit is `04b31f4a712f311b7ebb37836ce50dfe511d8534`. The configured upstream remains `origin/X86` over SSH. The ordinary push stalled and returned `fatal: Could not read from remote repository.` after its SSH process was stopped. A connection-timeout retry also stalled. A verbose retry reached `Trying private key: C:\Users\guideX/.ssh/github_leon2` and timed out after 30 seconds. Authentication configuration and the remote URL were unchanged.

The local commits are retained. The remote tracking ref could not be refreshed, so the reported divergence is cached. After this handoff status commit, the expected worktree is clean and the branch is two commits ahead of the cached `origin/X86`.
