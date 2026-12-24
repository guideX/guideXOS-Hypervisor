# X86-4 IA-32 control flow and stack qualification

## Outcome

`X86_CONTROL_FLOW_AND_STACK_ACCEPTED`

Starting repository: `guideXOS_Hypervisor`, branch `X86`, starting HEAD
`4bde3f0f228eb8cdea06d19c0079257cd020a558`. The starting worktree was
clean, and the cached `origin/X86` ref matched that HEAD. The configured
remote is `git@github.com:guideX/guideXOS-Hypervisor.git`. X86-1 through
X86-3 focused suites passed in Debug and Release before the implementation.
The existing contents of `E:\CodexArtifacts\guideXOS_Hypervisor` were
checked; no X86-4 fixture artifacts existed there. The IA-64 `.phase` marker
was preserved.

This phase extends the registered production IA-32 plugin in the bounded
flat32 fixture. It does not implement a real-mode boot, protected-mode
transition, paging, privilege transitions, interrupts, or long mode.

## Architectural reference and profile

Reference: Intel, *Intel 64 and IA-32 Architectures Software Developer's
Manual*, set version 093 (December 2026), [Intel SDM landing
page](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).
The instruction-format and ModR/M material in Volume 2A, the JMP, Jcc and
CALL entries in Volume 2A, and the PUSH, POP and RET entries in Volume 2B
were used for encodings, operand widths, branch targets, and stack behavior.
Volume 1's register and EFLAGS descriptions were used for state semantics;
Volume 3A's exception material was consulted to distinguish architectural
faults from this emulator's execution diagnostics. Unicorn is used as an
independent implementation reference, with Intel behavior governing where
the implementations disagree.

The execution fixture has 32-bit default operand and address sizes. Its flat
CS, DS and SS caches have base zero and full 32-bit limits; SS has the 32-bit
stack-address attribute. `66` independently selects 16-bit wide operands and
`67` selects 16-bit effective-address calculation. Neither prefix changes
the stack-address size. Stack-pointer arithmetic wraps at 32 bits, including
for 16-bit stack operands. Relative displacements are signed and added to
the post-instruction EIP; near targets are then wrapped to the selected
operand width. Data references use the decoder's DS/SS default selection.
Segment overrides and far control transfers are unsupported.

## Implemented encodings

| Operation | Encodings | Implemented behavior |
| --- | --- | --- |
| Near JMP | `EB rel8`, `E9 rel16/rel32`, `FF /4` | Relative and register/memory indirect; EFLAGS preserved |
| Jcc | `70–7F rel8`, `0F 80–8F rel16/rel32` | All 16 conditions, with flags preserved |
| Near CALL | `E8 rel16/rel32`, `FF /2` | Relative and register/memory indirect; correct return address is pushed |
| Near RET | `C3`, `C2 imm16` | Operand-width return address and optional unsigned stack cleanup |
| PUSH | `50–57`, `68`, `6A`, `FF /6` | 16/32-bit register, immediate and memory operands |
| POP | `58–5F`, `8F /0` | 16/32-bit register and memory operands |

Indirect control-transfer targets are resolved from the pre-instruction
register state. `PUSH ESP` reads the original ESP. `POP [ESP]` computes its
destination using the incremented ESP. Sixteen-bit POP register writes retain
the upper half of the register; `POP SP` applies the increment before the
loaded low word. Operand width, address width, and stack-address width remain
separate. Segment-register stack operations, PUSHA/POPA, PUSHF/POPF, far
calls/jumps/returns, and privilege-changing transfers are not implemented.

## Failure behavior

The decoder validates the complete instruction, including the 15-byte limit,
before execution. Invalid extensions, truncated instructions, unsupported
prefixes, and known but deferred far-transfer encodings return diagnostics.
Control-flow and stack operations stage register updates until the required
ordinary-RAM reads and writes succeed. The checked memory path validates
multi-byte permissions and bounds before committing a store, so a failed
stack write or POP destination write leaves ordinary RAM and architectural
state unchanged. Device-memory side effects are outside this guarantee and
are rejected by the checked RAM operations. Failures are emulator execution
diagnostics; this phase does not deliver architectural #SS, #GP, or #PF.

Direct qualification covers truncated displacement, ModR/M, SIB and
immediate encodings; invalid Group 5 and `8F` extensions; unsupported far
transfers and prefixes; unmapped stack and indirect-target reads; CALL return
address writes; read-only and unmapped stack writes; POP destination writes;
cross-page accesses; unaligned RAM; and EIP/ESP wrapping.

## Independent fixtures and results

`tests/fixtures/x86/x86_phase4.asm` is assembled as genuine IA-32 code. It
includes forward/backward and zero-displacement branches, all short Jcc
conditions, near Jcc taken and not-taken cases, a 1-through-100 loop, nested
EBP frames, bounded recursion, signed and unsigned comparisons, register and
memory indirect calls, register preservation, 16/32-bit stack operands,
sign-extended immediate pushes, and `RET imm16` cleanup.

NASM and NDISASM 2.16.03 and Unicorn 2.1.4 generated the reference artifacts.
The manifest at `tests/fixtures/x86/x86_phase4_SHA256SUMS` records the SHA-256
of the assembly source and generated binary, NASM listing, NDISASM output,
symbol table and Unicorn trace. The source SHA-256 is
`4c843a78677a5c3e9b79a7878dfe56905ef3b19d911d6b42555fcc065f470af8`; the
binary SHA-256 is `155853a3103f20ce32451caad8cf2a6e466d7c24901a587a82bf6100ae130d29`.
The binary is 32,806 bytes and the reference contains 509 retired
instructions. `py -3.12 -B tools/x86_phase4_reference.py --verify` verified
all six digest entries.

For each retired instruction, the production VM was compared against the
independent Unicorn trace for EIP, all eight GPRs, defined/preserved EFLAGS,
and CRC32 of the complete 1 MiB guest RAM image. Two independently initialized
production VMs matched at all 509 boundaries (1,018 VM-boundary comparisons).
Eleven requested continuation points were reached; resumed independent VMs
matched the uninterrupted reference for 956 subsequent instruction steps.
Checkpoints include before taken and not-taken Jcc, before and immediately
after CALL, inside a nested frame, before RET, before PUSH and POP, after a
stack write, before indirect memory CALL, and before RET imm16. The test
copies full guest RAM and restores the serialized IA-32 architectural state
into a fresh production VM; it does not claim an on-disk IA-32 snapshot or
device-state checkpoint implementation.

Final guest-memory signatures were:

| Workload | Signature |
| --- | ---: |
| Sum 1 through 100 | `5050` |
| Nested framed call | `5053` |
| `PUSH imm8 -128` sign extension | `0xFFFFFF80` |
| 16-bit immediate push | bytes `FF 80` |
| Signed and unsigned comparisons | `1`, `1` |
| Register and memory indirect calls | `0xB16B00B5`, `0xC0DEC0DE` |
| RET imm16 cleanup | `0x33` |

The final ESP matched the initial stack pointer, and both VMs had identical
serialized architectural state at each reference boundary.

## Test results

The Debug and optimized Release `test_ia32_execution` suites passed with
active checks. The direct X86-4 qualification reported 622 cases and 2,518
assertions. Its condition tests checked every one of the 16 short Jcc
conditions against all 32 combinations of CF, PF, ZF, SF and OF (512
condition/flag combinations), and also exercised every near Jcc condition.
The shared prior-phase checks reported:

| Suite | Cases | Checks |
| --- | ---: | ---: |
| X86-1/3 addressing and decode | 53,096 address; 6,376 decode | 662,069 |
| X86-2 arithmetic | 753,438 | 8,287,819 |
| X86-4 control flow and stack | 622 | 2,518 |

The X86-1/3 seeded address run used 20,000 random cases with seed
`0x86A3C0DE`; X86-2 used seed `0x86A2C0DE`. The X86-4 fixture comparison
reported 509 reference instructions, 1,018 two-VM boundaries, 11 checkpoint
continuations and 956 continuation steps.

UBSan trap-mode instrumentation of `IA32ISAPlugin.cpp` and checked RAM
implementation `memory.cpp` completed without a diagnostic, and the focused
suite passed under instrumentation.

Shared regressions ran against production objects from both build types:

| Regression | Debug | Release |
| --- | --- | --- |
| `test_cpu_execution` | pass | pass |
| `test_isa_plugin` | baseline exception (exit 3, IA-64 `GetGRNaTPhysical`) | baseline exception (exit 3, IA-64 `GetGRNaTPhysical`) |
| `test_vm_checkpoint` | pass | pass |
| `test_riscv_decoder` | pass | pass |
| `test_riscv_fetch_decode` | pass | pass |
| `test_mmu` | baseline exception (only `Hook-based Monitoring` reports `[FAIL]`; exit 0) | baseline exception (only `Hook-based Monitoring` reports `[FAIL]`; exit 0) |

These are the already documented X86-3 baseline exceptions, reproduced with
the X86-4 objects; no new regression was reported.

The repository-wide `ia64emu_tests`/CTest suite and a real guest boot were
not run. Validation is limited to the focused IA-32 suite, the listed shared
regressions, sanitizer instrumentation, the fixture oracle, and the
production executable link.

## Reproduction commands

Run at the repository root in PowerShell with CMake, Ninja, MinGW C++20,
NASM, NDISASM and Python 3.12 with `unicorn==2.1.4` installed:

```powershell
py -3.12 -B tools/x86_phase4_reference.py
py -3.12 -B tools/x86_phase4_reference.py --verify

foreach ($config in @('Debug','Release')) {
  $build = "E:\CodexArtifacts\guideXOS_Hypervisor\X86-4-baseline-$($config.ToLower())"
  cmake -S . -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$config" `
    '-DCMAKE_CXX_STANDARD_LIBRARIES=-lws2_32'
  cmake --build $build --target test_ia32_execution -j 4
  & "$build\bin\test_ia32_execution.exe"
  py -3.12 -B tools/x86_phase3_regressions.py $build
}

py -3.12 -B tools/x86_phase3_ubsan.py `
  'E:\CodexArtifacts\guideXOS_Hypervisor\X86-4-baseline-debug'
cmake --build 'E:\CodexArtifacts\guideXOS_Hypervisor\X86-4-baseline-release' `
  --target ia64emu -j 4
```

The emulator build is included to verify the production executable links the
registered X86-4 plugin. The project remains on its existing MinGW/Ninja
profile; no authentication or remote configuration is changed.

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A — X86-1 through X86-3 preservation | PASS | Focused suites passed before edits and again in Debug/Release |
| B — Direct and indirect JMP | PASS | `EB`, `E9`, `FF /4`, including register, SIB/memory, sign and wrap cases |
| C — All 16 Jcc conditions | PASS | 512 short condition/flag combinations; near conditions and both outcomes |
| D — CALL and return-address handling | PASS | Direct/register/memory, 16/32-bit width, ESP alias, atomic failure |
| E — RET and stack cleanup | PASS | `C3`, `C2`, nested/recursive calls, wrapping and rejected reads |
| F — PUSH and POP semantics | PASS | Register/immediate/memory, alias, overlap, timing and failed-write cases |
| G — Operand widths, aliases and stack addressing | PASS | `66`/`67`, all GPR forms, independent 32-bit stack-address size |
| H — Failure atomicity and decoder boundaries | PASS | Truncation, invalid extensions, access failures and RAM preservation |
| I — NASM/Unicorn agreement | PASS | 509 per-instruction boundaries and full-RAM CRC comparisons |
| J — Production workloads and continuation | PASS | Two production VMs, seven signatures, 11 resumed checkpoints |
| K — Debug, Release and regressions | PASS | Focused and UBSan pass; only two reproduced baseline exceptions |
| L — Documentation and repository integrity | PASS | Coverage/report updated; `.phase` preserved; phase marker advanced |

## Limits and next phase

This phase does not add far transfers, segment-register stack operations,
flags stack instructions, interrupt/privilege behavior, architectural fault
delivery, paging or long mode. VM continuation evidence is limited to
serialized IA-32 architectural state plus a full guest-RAM copy. The
recommended X86-5 scope is bounded IA-32 interrupt and exception entry/return
semantics, beginning with explicit interrupt-shadow and fault-atomicity
design; privilege changes and paging should remain deferred until their
required architectural state and VM checkpoint support are specified.

## Git handoff

The X86-4 implementation, qualification tests, fixture artifacts, primary
report, coverage matrix and `.phase-x86` change were committed as
`c18a9c550f1661e3e6fb8a77d3fc64dfd9c5188a`. Immediately afterward,
`git push origin X86` produced no output for about 120 seconds and was
interrupted; the command exited 1. The cached comparison then showed one
local commit ahead and zero behind `origin/X86`; no remote update was
confirmed. The remote remains `git@github.com:guideX/guideXOS-Hypervisor.git`.
No remote URL or authentication setting was changed.

This Git handoff section was recorded in a separate local documentation
follow-up commit after the push attempt; no retry was run after that
follow-up. At final verification the working tree is clean, and the branch
is two commits ahead and zero behind the cached `origin/X86` ref. The shared
IA-64 `.phase` marker is unchanged.
