# X86-2 IA-32 arithmetic and EFLAGS qualification

## Scope and baseline

The starting repository was `D:\dev\guideXOSHypervisor_X86`, branch `X86`, at `dded0a007571ca6c57bd1b0b6e026890c4ab85f4`. The worktree was clean and `origin/X86` was the configured SSH upstream. Cached ahead/behind was 0/0. The accepted X86-1 report and `.phase-x86` identified `X86_FOUNDATION_ACCEPTED`.

This phase retains the bounded flat32 fixture, its register aliases, byte-bounded fetch and version 1 architectural-state codec. It adds register arithmetic and flags through the registered IA-32 plugin and production VM. It does not establish firmware or OS boot capability.

## Architectural references

Intel, *Intel 64 and IA-32 Architectures Software Developer’s Manual*, combined edition 325462-090US, February 2026, [official PDF](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf). Volume 1 covers general-purpose registers and EFLAGS in Chapter 3. Volume 2A Chapter 2 describes instruction format, ModR/M, prefixes and operand sizes. The Volume 2 instruction entries for ADD, ADC, SUB, SBB, CMP, AND, OR, XOR, TEST, INC, DEC, NEG and NOT define the encodings and flag effects. Appendix B identifies `40–4F` as legacy INC/DEC opcodes in IA-32 mode.

## Implementation

The [coverage matrix](coverage-matrix.md) lists forms and extensions. Register values are read before writeback, including overlapping high and low byte aliases. CMP and TEST suppress writeback. The decoder bounds every fetch, consumes the appropriate immediate and address bytes, rejects memory execution, and distinguishes known invalid group extensions from unimplemented instructions. LOCK with a register destination is invalid; lockable memory forms remain unsupported.

The shared arithmetic calculation uses unsigned 64-bit intermediates for width truncation and carry or borrow. Signed overflow is derived from operand and result sign bits, and auxiliary carry from bit 4. Result flags use the low byte for parity and the selected width for sign and zero. ADC and SBB read the original CF. INC and DEC preserve CF. NEG computes zero minus the operand. NOT preserves every flag.

Logical operations clear CF and OF, calculate PF, ZF and SF, and deterministically clear the architecturally undefined AF. Intel does not guarantee AF for these operations. Other EFLAGS fields retain their prior values and the existing reserved-bit invariants remain in force.

## Qualification evidence

The mathematical oracle in `tests/ia32_arithmetic_qualification.h` uses signed mathematical ranges and nibble arithmetic. It exercises every byte pair for nine binary operations, both carry inputs for ADC and SBB, every byte value for four unary operations with both CF states, wider boundaries, all register encodings, immediate forms and deterministic randomized cases. The xorshift seed is `0x86A2C0DE`, with 18,000 wider randomized cases. The executable reports actual case and check counts.

Seven fixture programs are assembled from `tests/fixtures/x86/x86_phase2.asm` using NASM `-DCASE=1` through `-DCASE=7`. Their binary, NDISASM listings and Unicorn traces are checked in alongside `x86_phase2_SHA256SUMS`. NASM and NDISASM 2.16.03 and Unicorn 2.1.4 were used. `tools/x86_phase2_reference.py` regenerates all artifacts. The traces record EIP, eight GPRs and EFLAGS after each instruction. The comparison mask excludes AF after logical instructions until an instruction defines it again. Defined and preserved flags remain compared.

Two independent production VMs execute each fixture to its external boundary. A third VM restores every recorded architectural checkpoint and continues through the remaining instructions. This verifies the existing 136-byte version 1 codec with the same immutable instruction memory. It establishes architectural continuation only, with no full-machine snapshot claim.

The first production VM's [instruction trace](../../tests/fixtures/x86/x86_phase2_production.tsv) records all 83 boundaries. Its SHA-256 is `0ea662bb94a0025f50a17cf49fb486471a0dc9d490e9faca94f02c57fc9d0b6c`. The trace includes the comparison mask and full production EFLAGS.

## Reproduction

From the repository root in PowerShell, install `unicorn==2.1.4` in a Python environment with NASM and NDISASM on PATH, then run

```powershell
python -B tools/x86_phase2_reference.py
cmake -S . -B "$env:TEMP\guidexos-x86-2-debug" -G Ninja -DCMAKE_BUILD_TYPE=Debug '-DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32'
cmake --build "$env:TEMP\guidexos-x86-2-debug" --target test_ia32_execution test_cpu_execution test_isa_plugin test_vm_checkpoint test_riscv_decoder test_riscv_fetch_decode -j 4
& "$env:TEMP\guidexos-x86-2-debug\bin\test_ia32_execution.exe"
cmake -S . -B "$env:TEMP\guidexos-x86-2-release" -G Ninja -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32'
cmake --build "$env:TEMP\guidexos-x86-2-release" --target test_ia32_execution -j 4
& "$env:TEMP\guidexos-x86-2-release\bin\test_ia32_execution.exe"
python -B tools/x86_phase2_ubsan.py "$env:TEMP\guidexos-x86-2-debug"
```

To regenerate the production trace, set `GUIDEXOS_IA32_TRACE_OUTPUT` to the absolute path of `tests/fixtures/x86/x86_phase2_production.tsv` before running the Debug executable. Clear the environment variable afterward.

The original X86-1 test was also built from an archive of the accepted commit. The archive can be recreated with

```powershell
$base = Join-Path $env:TEMP 'gx-x86-1-baseline-source'
New-Item -ItemType Directory -Force $base | Out-Null
git archive --format=tar --output="$env:TEMP\gx-baseline.tar" dded0a007571ca6c57bd1b0b6e026890c4ab85f4 CMakeLists.txt include src tests main.cpp debug_harness.cpp examples tools/ia64_iso_matrix.cpp
tar -xf "$env:TEMP\gx-baseline.tar" -C $base
foreach ($config in @('Debug','Release')) {
  $build = Join-Path $env:TEMP "gx-x86-1-baseline-$config"
  cmake -S $base -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$config" '-DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32'
  cmake --build $build --target test_ia32_execution -j 1
  & "$build\bin\test_ia32_execution.exe"
}
```

The focused test uses explicit checks active under `NDEBUG`. MinGW requires the build-directory Winsock link option shown above for shared targets. The existing MMU harness is outside the CMake graph and can be run with

```powershell
g++ -std=c++20 -I include tests/test_mmu.cpp src/mmu/mmu.cpp src/memory/memory.cpp src/core/cpu.cpp -o "$env:TEMP\guidexos-x86-2-debug\bin\test_mmu.exe"
& "$env:TEMP\guidexos-x86-2-debug\bin\test_mmu.exe"
```

## Acceptance gates and results

| Gate | Result | Evidence |
| --- | --- | --- |
| A — Baseline preservation | Pass | Accepted X86-1 state, decode, MOV/NOP and VM tests retained. The archived accepted commit passed independently in Debug and Release. |
| B — EFLAGS semantics | Pass | Mathematical oracle checks defined flags, preserved fields and deterministic AF policy. |
| C — Instruction coverage | Pass | All forms in the coverage matrix, including accumulator, group and legacy unary encodings. |
| D — Exhaustive and boundary coverage | Pass | 753,438 arithmetic cases and 8,287,819 active checks per configuration. |
| E — Decoder correctness | Pass | Truncation, memory forms, invalid extensions, LOCK, prefix, length and fetch boundaries checked. |
| F — Production execution | Pass | Seven programs, two independent VMs, 83 instructions per VM. |
| G — Independent reference | Pass | All 83 instruction boundaries match Unicorn on GPRs, EIP and defined/preserved flags. |
| H — Deterministic continuation | Pass | 83 serialized checkpoints resumed through the remaining 537 instructions and matched uninterrupted state. |
| I — Builds and regressions | Pass | Debug and optimized Release focused tests pass. Shared baseline failures remain as recorded below. IA-32 plugin also passes UBSan trap-mode instrumentation. |
| J — Documentation and preservation | Pass | Architecture-specific marker, fixture hashes and qualification evidence retained. |

The 8-bit binary sweep covers 720,896 cases and the unary sweep covers 2,048 cases. The remaining cases cover wider boundaries, register aliases, 18,000 seeded random comparisons, immediate forms and legacy opcodes. The active-check count includes one harness setup check and eleven checks per arithmetic case. It excludes the separate VM and X86-1 checks.

The Unicorn traces contain 14 steps with AF undefined or still undefined from an earlier logical instruction. Unicorn happened to report AF clear on those steps. The comparison masks exclude AF there because Intel leaves it undefined. No other arithmetic flag is masked. Both VMs also match each other byte-for-byte at every boundary. Checkpoints include CF before ADC and SBB, differing SF and OF, multiple arithmetic flags and four distinct high-byte aliases.

### Shared regressions

| Test | Result |
| --- | --- |
| `test_ia32_execution` | Debug and Release pass |
| `test_cpu_execution` | Debug pass |
| `test_vm_checkpoint` | Debug pass |
| `test_riscv_decoder`, `test_riscv_fetch_decode` | Debug pass |
| `test_isa_plugin` | Existing IA-64 NaT serialization assertion at `tests/test_isa_plugin.cpp:1551`, exit 3, same as baseline |
| Direct `test_mmu` harness | Ten checks pass, existing Hook-based Monitoring check fails. The harness exits 0 despite the failure. Same result at baseline. |

The shared IA-64 and MMU sources were left unchanged. These results cover the named tests only. The UBSan run instruments `IA32ISAPlugin.cpp` and links it into the focused Debug test using GCC trap mode.

## Outcome and limits

**X86_ARITHMETIC_AND_EFLAGS_ACCEPTED** for the bounded register-only profile.

Memory execution, address-size override, LOCK execution, exception delivery, paging, privilege transitions and long mode remain outside this phase. Architectural checkpoints use identical separately loaded instruction memory. Full VM snapshots remain unqualified for IA-32.

Recommended X86-3 scope is effective-address decoding and bounded memory operands, including segment selection, displacement and SIB handling, checked memory access, and precise failure behavior. Qualify these paths against independent fixtures before adding broader control flow or system execution.

## Repository handoff

The implementation and qualification commit is `7ec5b9540d4d267f874a17536315e889cd2d12f2`. A follow-up commit records this handoff. The configured upstream remains `origin/X86` using SSH. The ordinary push stalled on its first attempt. A retry with a connection timeout returned `git@github.com: Permission denied (publickey)` and `fatal: Could not read from remote repository.` No authentication settings were changed.

The local branch is two commits ahead and zero behind the cached `origin/X86` after this status commit. The remote ref could not be refreshed, so these counts describe the cached tracking ref only. Remote synchronization remains blocked. The worktree is clean after the handoff commit.
