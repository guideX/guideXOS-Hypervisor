# guideXOS Hypervisor AMD64-1 Foundation Qualification

## Outcome

**Primary outcome: `AMD64_FOUNDATION_PARTIAL` (Outcome B).** The AMD64-1 implementation, independent native reference, and runtime snapshot continuation pass. Gate G remains partial because the existing broad ISA plugin executable fails in an IA-64 NaT serialization assertion. The failure is in an unchanged IA-64-only test path; it was not run on the pristine starting revision, so this report does not label it pre-existing. AMD64-1 is therefore not advanced to completed, and the shared `.phase` marker is untouched.

## Repository and environment

- Repository: `D:\dev\guideXOSHypervisor_AMD64`
- Branch/upstream: `AMD64` / `origin/AMD64`
- Starting revision: `93eed2369b295eb8b67dd654e667f16be11573de`
- Starting status: clean; `HEAD` matched `origin/AMD64` (0 ahead, 0 behind).
- Checkout: the only listed worktree for this repository; no linked worktree.
- Remote: `git@github.com:guideX/guideXOS-Hypervisor.git` for fetch and push.
- Existing AMD64 implementation: none found in the ISA sources or registration path; this phase adds the first AMD64 plugin.
- Tools: CMake 4.3.1; GNU C++ 15.2.0 (MinGW-w64 x86_64); NASM 2.16.03; GNU objdump 2.46.0.20260210.
- QEMU was unavailable. The independent reference is native x64 execution through a NASM Win64 harness.
- CMake Debug configuration succeeded. The initial targeted build exposed missing `ws2_32` links in the pre-existing `test_cpu_execution` and `test_vm_isolation` targets; both target link declarations were corrected so the Windows test executables could link.
- No baseline test run was captured on pristine HEAD. In particular, the later IA-64 serialization failure cannot be claimed as a proven pre-existing failure.

## Architectural profile and implementation

The plugin initializes an explicit 64-bit controlled execution context. It does not implement CPU reset, protected-mode entry, long-mode activation, firmware, paging, or a general architectural boot path. Reset initializes the sixteen integer registers and RIP to zero and RFLAGS to bit 1 set. The state holds RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, and R8–R15, plus RIP and RFLAGS. Register writes implement 64-, 32-, 16-, low-byte, and legacy high-byte aliases. A 32-bit write zero-extends; 16- and 8-bit writes preserve unaffected bits. Effective REX byte forms select SPL/BPL/SIL/DIL or extended low-byte registers and make AH/CH/DH/BH unavailable.

RFLAGS writes force bit 1 to one and clear reserved bits 3, 5, 15, and bits above 21. Arithmetic and comparison implement CF, PF, AF, ZF, SF, and OF. XOR sets CF and OF to zero and computes PF, ZF, and SF; AF is architecturally undefined for XOR and is preserved deterministically, so strict reference checks exclude that undefined value.

Instruction fetch reads one byte at a time from guest memory, stops at the first fetch error, and enforces the 15-byte maximum without requiring a 15-byte readable window. The decoder exposes instruction length, disassembly, and failure details. Only register-direct ModR/M operands (`mod=3`) are accepted. Execution advances RIP by the decoded length. Unsupported, truncated, overlength, or failed fetches stop with an explicit internal diagnostic; they do not deliver an architectural guest exception.

### Exact supported encodings

| Operation | Encodings and width |
|---|---|
| NOP | Canonical unprefixed `90` only. |
| MOV immediate to byte register | `B0+rb ib`, with legacy AH/CH/DH/BH selection for opcode register codes 4–7 when no effective REX prefix is present. |
| MOV immediate to word/dword/qword register | `B8+rd iw/id/io`; default 32-bit, `66` selects 16-bit, and REX.W selects 64-bit. REX.B extends the destination register. |
| MOV register-direct byte | `88 /r`, `8A /r`, ModR/M `mod=3` only. |
| MOV register-direct word/dword/qword | `89 /r`, `8B /r`, ModR/M `mod=3` only; 16-bit with `66`, 64-bit with REX.W, otherwise 32-bit. |
| ADD | `01 /r`, `03 /r`, ModR/M `mod=3`; 32-bit or REX.W 64-bit. |
| SUB | `29 /r`, `2B /r`, ModR/M `mod=3`; 32-bit or REX.W 64-bit. |
| XOR | `31 /r`, `33 /r`, ModR/M `mod=3`; 32-bit or REX.W 64-bit. |
| CMP | `39 /r`, `3B /r`, ModR/M `mod=3`; 32-bit or REX.W 64-bit; operands are unchanged. |

For the selected register forms, REX.R and REX.B extend ModR/M registers. REX.W selects 64-bit operands. A `66` operand-size override selects 16-bit MOV but 16-bit arithmetic is explicitly rejected. Immediate arithmetic, `C7 /0`, memory operands, SIB, RIP-relative addressing, and other opcodes are unsupported. The implementation does not advertise SIMD, MMX, AVX, virtualization, or other unimplemented facilities.

The AMD64 plugin is registered as `AMD64` through `ISAPluginRegistry`; the normal VM architecture-selection path creates it and `CPU::step` executes its `IISA` implementation. The CPU diagnostic dump exposes AMD64 state. The shared stepping path only services the existing IA-64 interrupt and ITC mechanisms for IA-64 plugin instances, avoiding IA-64 decode/state handling for AMD64.

AMD64 state and its current execution diagnostic are serialized in the CPU runtime snapshot. The test compares uninterrupted execution to execution restored from an intermediate `VirtualMachine` runtime snapshot. The full-machine `VMCheckpointCodec` remains IA-64-specific; this phase qualifies the existing in-memory VM snapshot path rather than extending that codec.

## Independent reference

The fixture source is [amd64_phase1_body.inc](../../tests/fixtures/amd64_phase1_body.inc), assembled as a flat binary and as a native Win64 body by NASM. A wrapper captures the native GPR results and RFLAGS. GNU objdump independently disassembles the checked-in binary in [AMD64_PHASE1_FIXTURE_DISASSEMBLY.txt](AMD64_PHASE1_FIXTURE_DISASSEMBLY.txt). The test also verifies that the current NASM output matches the checked-in binary before comparing results.

- Binary SHA-256: `53A88C9B6C53DB0443D42FAD4835CC133127D8ADE9EA096A8ACEFE1E155689D4`
- Reference sequence: 27 guest-subset instructions before the native-only `RET`.
- Native result: `RAX=8000000000000000`, `RCX=FFFFFFFFFFFFFFFF`, `RDX=1122334455665678`, `RBX=1`, `RBP=5566778899AABBCC`, `RSI=1020304050607080`, `RDI=8877665544332211`, `R8=FFFFFFFF`, `R9=0123456789ABCDEF`, `R10=0`, `R11=0F1E2D3C4B5A6978`, `R12=8877665544332200`, `R13=89ABCDEF`, `R14=FFFFFFFF`, `R15=0`, `RFLAGS-status=0x814`.
- RSP is excluded because the native wrapper and controlled VM use different stacks. RIP is excluded because the native wrapper and guest have different instruction addresses. The final CMP supplies defined values for all six compared status flags; XOR's undefined AF is not used as an oracle result.
- The sequence covers a 64-bit unsigned carry and wrap, unsigned borrow, signed overflow, parity, zero/max-width operands, 8-/16-/32-/64-bit aliases, a legacy high-byte register, R8–R15, 32-bit zero-extension, same-register XOR, and mixed instruction lengths.

Architectural references: [AMD64 Architecture Programmer's Manual, Volume 1, revision 3.24](https://docs.amd.com/v/u/en-US/24592_3.24); [AMD64 Architecture Programmer's Manual, Volume 3, revision 3.37](https://docs.amd.com/v/u/en-US/24594_3.37); [Intel 64 and IA-32 Software Developer Manuals](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).

## Acceptance gates

| Gate | Result | Evidence |
|---|---|---|
| A — Architectural state and aliases | PASS | State and alias group covers all 16 GPRs, RIP/RFLAGS normalization, byte aliases, zero-extension, and upper-bit preservation. |
| B — Bounded fetch and decoding | PASS | Fetch-boundary, truncation, 15-byte limit, instruction lengths, unsupported opcode, and register-direct decode coverage. |
| C — Instruction semantics and RFLAGS | PASS | ADD/SUB/XOR/CMP widths, directions, carry/borrow, overflow, parity, AF behavior, and CMP operand preservation. |
| D — Production virtual CPU execution | PASS | Architecture selected as `AMD64` through a production `VirtualMachine`; guest memory is executed through normal CPU stepping and state dump. |
| E — Independent reference agreement | PASS | NASM binary and native Win64 harness agree on all compared GPRs and defined final status flags; objdump output is recorded. |
| F — Deterministic snapshot continuation | PASS | Runtime VM snapshot restore agrees with uninterrupted architectural state, diagnostics, and counters. |
| G — Builds and regression qualification | PARTIAL | Debug and Release AMD64 suites pass; selected shared regression suites pass 5/5; `test_isa_plugin` fails at an IA-64 NaT assertion (details below). |
| H — Documentation and repository preservation | PASS after close-out | This report and `.phase-amd64` record the partial result; `.phase` remains untouched. Commit and upstream sync are recorded in the repository history and close-out response. |

## Build and regression results

- Debug: `AMD64FoundationTests` passed 1/1; the executable reported 8 qualification groups passed.
- Optimized Release: `AMD64FoundationTests` passed 1/1; the executable reported 8 qualification groups passed. Test checks use throwing requirements rather than `assert`, so they remain active with `NDEBUG`.
- Shared CTest subset passed 5/5: `NewInstructionTests`, `IA64SalTests`, `VMCheckpointTests`, `VMIsolationTests`, and `RiscVDecoderSmokeTest`.
- Direct `test_cpu_execution` and `test_riscv_fetch_decode` runs exited successfully.
- Direct `test_isa_plugin` fails before reaching AMD64 plugin tests: `tests/test_isa_plugin.cpp:1551`, `state2.getCPUState().GetGRNaTPhysical(NUM_GENERAL_REGISTERS)`. This is an IA-64 NaT serialization assertion in an unchanged IA-64 test. It was not run against pristine HEAD before implementation, so its baseline status is unknown. Gate G remains partial until this failure is independently triaged or the broad suite passes.
- The earlier exploratory attempt to add the carry case first assembled an unsupported `C7 /0` form; that fixture was replaced with supported `B8+rd` and register-direct encodings. The final Debug and Release AMD64 suites passed after regeneration.

## Known limits and next work

This phase does not implement general instruction addressing, full decoder exception/fault delivery, guest interrupt delivery, full-machine checkpoint encoding for AMD64, architectural reset or mode transitions, paging, firmware, floating-point/SIMD, SMP, JIT, or AMD-V/VT-x. The CPU runtime snapshot captures the AMD64 plugin state and diagnostic but does not claim that every whole-machine subsystem has AMD64 checkpoint semantics.

Recommended AMD64-2 scope: first resolve or baseline the IA-64 serialization regression separately; then add the next bounded addressing and instruction increments behind explicit decode coverage, extend state/snapshot versioning as needed, and qualify memory/fault behavior before broader guest execution. Do not begin mode transitions or boot support until the architectural exception, paging, and whole-machine checkpoint contracts are designed.

## Revision close-out

- Starting revision: `93eed2369b295eb8b67dd654e667f16be11573de`.
- Ending implementation and test revision: `015fd06991a6c117d0b9f4f1e5c1f61bff79d8d3` (AMD64 foundation commit; the following close-out commit only updates this report).
- The configured SSH fetch was attempted. The bounded retry returned `Permission denied (publickey)` and `fatal: Could not read from remote repository.` The fetch could not update `origin/AMD64`, so normal synchronization stopped before push; the local commit is preserved. The cached tracking ref remains the starting revision `93eed2369b295eb8b67dd654e667f16be11573de`; the implementation branch was one commit ahead and zero behind that cached ref when fetch failed. Current remote commit identity could not be verified.
- Phase marker: `.phase-amd64` records `AMD64_FOUNDATION_PARTIAL`, with gate G incomplete and AMD64-1 still expected. The shared `.phase` marker is unchanged.
- Final branch, local working-tree status, close-out revision, and the final synchronization attempt are reported in the engineering close-out response.
