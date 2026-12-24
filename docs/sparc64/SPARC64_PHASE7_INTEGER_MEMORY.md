# SPARC64-7 — Integer memory

## Identity and scope

Phase 7 started from the accepted Phase 6 worktree at
`009b1813624fdf4111dc92597cc71daf2185b162` on branch `SPARC64`.
The starting tree was clean. Phase 6 focused tests were reproduced before
implementation: 7/7 passed in Debug and optimized Release. Existing Phase 6
sources, fixtures, report and the artifact directory
`E:/CodexArtifacts/guideXOS_Hypervisor/SPARC64-phase6` were preserved. The
Phase 7 build and test artifacts are under
`E:/CodexArtifacts/guideXOS_Hypervisor/SPARC64-phase7`.

This phase adds ordinary scalar integer data access through
`VirtualMachine::step()` for the selected UltraSPARC-IIi-compatible profile.
It does not implement Linux boot, floating-point memory operations, prefetch,
alternate-space accesses, atomics, CAS, SWAP, LDSTUB, MMU/TLB translation,
interrupts, or architectural delivery of data-access permission faults.

## Architecture and encoding

The [SPARC V9 Architecture Manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf)
defines format-3 integer loads/stores, alignment, trap behavior, and PSTATE
endianness. The [official SPARC V9 errata](https://sparc.org/errata-for-v9/)
were checked for reserved-encoding behavior. The
[UltraSPARC-IIi User's Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf)
defines the selected profile's 44-bit virtual-address ranges and address
masking behavior. These references define the architectural and profile rules;
the finite guest backing store and current `IMemory` fault behavior are VM
implementation limits.

| Operation | op3 | Result |
|---|---:|---|
| LDUW | 0x00 | 32-bit zero-extended load |
| LDUB | 0x01 | 8-bit zero-extended load |
| LDUH | 0x02 | 16-bit zero-extended load |
| LDSW | 0x08 | 32-bit sign-extended load |
| LDSB | 0x09 | 8-bit sign-extended load |
| LDSH | 0x0a | 16-bit sign-extended load |
| LDX | 0x0b | 64-bit load |
| STW, STB, STH, STX | 0x04, 0x05, 0x06, 0x0e | Low 32, 8, 16, or 64 source bits |

The production disassembler names all supported scalar operations. LDD and
STD are recognized as valid, disassembled encodings but remain unsupported at
execution because register-pair behavior is not qualified. An odd LDD
destination and reserved register-form bits decode as illegal; valid ASI
encodings remain distinguishable from illegal encodings and report as
unsupported. Unsupported operations do not silently alias a scalar load or
store.

## Address, memory, and byte order

Both register-index and signed simm13 forms are implemented. The base and
index/source values are captured before side effects. Addition uses defined
unsigned 64-bit wraparound. With PSTATE.AM set, the effective data address is
masked to 32 bits. With AM clear, the address must be a canonical
sign-extended 44-bit UltraSPARC-IIi virtual address and outside the profile's
virtual-address hole. The address is then passed to the production
`IMemory::Read` or `IMemory::Write` interface; no host pointer is used by the
instruction implementation. Most guest fixtures use a 64 KiB flat guest
memory image with the MMU disabled. A separate `%g0` load test enables the MMU
and observes the mapped read hook.

At TL0, implicit data access byte order follows PSTATE.CLE. At TL greater than
zero it follows PSTATE.TLE. Instruction fetch remains big-endian. The fixture
checks the byte images for both data modes, including a doubleword, while
retaining the same big-endian instruction image.

SPARC V9 requires TSO or a stronger memory model. The qualification uses the
TSO PSTATE.MM setting. Although PSO/RMO field values can be represented,
distinct PSO/RMO ordering is not implemented or qualified. Each tested
instruction calls `IMemory` synchronously in single-CPU `step()` order. This
qualifies the observed single-CPU sequence only; it does not qualify
multiprocessor ordering, device ordering, MEMBAR, or atomic operations.

An aligned address outside the mapped backing memory currently produces a
host-side `IMemory` exception result: the instruction does not retire and no
destination is written, but no guest data-access exception is delivered.
Permission and translation faults therefore remain outside this phase's
qualified scope. Malformed externally initialized instruction PC state also
returns a host diagnostic and is not relabeled as a guest trap.

## Alignment traps and state

Halfword, word, and doubleword accesses require alignment to 2, 4, and 8 bytes;
byte accesses allow every address. Misalignment delivers the common trap
`TT=0x34` through the existing SPARC trap path. For all 26 nonzero low-bit
residues across the tested halfword/word/doubleword load and store forms, the
tests check exact TPC/TNPC, saved TSTATE CWP/CCR/ASI, non-retirement, unchanged
load destination and unchanged store bytes. The test also covers nested TL1
entry and the established TL4-to-TL5 RED boundary.

A genuine guest handler repairs an unaligned base and executes RETRY. A
second scenario raises the same exception in a JMPL delay slot: the trap saves
TPC `0x504` and TNPC `0x540`; handler RETRY restores the pending target, the
repaired load completes, and execution then continues at `0x540`. The two
independent VMs are compared after every step in these scenarios.

## Guest fixtures

The flat fixture is `test_programs/sparc64/phase7_integer_memory.s`, assembled
with GNU SPARC binutils 2.19.51.20090520 using `-Av9`. Its binary SHA-256 is
`2fa58a3ff4f2af6f03f96566d37701bc98cf53a75782c00a80bdd6b07bf05046`.
The checked-in `.bin`, `.disassembly.txt`, `.sha256.txt`, `.tools.txt`, and
`generate_phase7_fixtures.py` preserve the encoding evidence and reproduction
path. The available assembler did not support the `setx` pseudo-instruction;
the fixture constructs 64-bit values with V9 `sllx` and `or` instead.

The scalar scenario stores and reloads byte, halfword, word, and doubleword
values; checks signed and unsigned extension, truncation, endianness, and
adjacent bytes. The tests also cover the last aligned location for each width,
every supported global bank and CWP, `%g0` access, base/index/destination
aliases, signed negative simm13, AM=1, TL1 TLE, and unsigned wraparound.

The stack scenario starts at `0x800` with `%sp=0x1800` and argument 10. A
non-leaf CALL at `0x808` enters the outer SAVE at `0x81c`; it stores values at
`0x17e0` and `0x17e4`, then calls the nested function at `0x844`, which saves
another frame and stores at `0x1780`. The nested callee reads its outgoing
argument from the caller's stack slot through `%i6+68`, then adds 4. The outer
adds 3 and reloads its saved 10. Both functions return with JMPL and RESTORE
in the delay slot. The caller observes 27 and CWP returns to 0.

| PC / action | Observed effect |
|---|---|
| `0x808` CALL, `0x80c` delay slot | Transfers to outer function at `0x81c` |
| `0x81c` SAVE | Enters CWP 1; stack pointer becomes `0x17a0` |
| `0x820`, `0x82c` STW | Writes local at `0x17e0` and outgoing argument at `0x17e4` |
| `0x828` CALL, `0x82c` delay slot | Enters nested function at `0x844` |
| `0x844` SAVE, `0x848` STW | Enters CWP 2 and writes nested local at `0x1780` |
| `0x84c` LD `[%i6 + 68]` | Reloads 10 from outer frame into `%l0`; inner result becomes 14 |
| `0x854` JMPL, `0x858` RESTORE | Returns to `0x830`, forwarding result 14 |
| `0x830` ADD, `0x834` LD, `0x838` ADD | Computes 17, reloads 10, then computes 27 |
| `0x83c` JMPL, `0x840` RESTORE | Returns to caller at `0x810`; final CWP is 0 |

Memory-backed spill and fill are exercised through actual guest trap handlers.
The spill case forces SAVE at PC `0x200` to trap with CANSAVE=0. Its handler
sets CWP 7, stores all eight locals and eight outputs with STX to
`0x3000..0x3078`, executes SAVED and RETRY, and the original SAVE completes.
The fill case restores the resulting Memory snapshot into two new VMs, forces
RESTORE at PC `0x240` to trap with CANRESTORE=0, loads all 16 values with LDX,
executes RESTORED and RETRY, and verifies the restored window values. This
qualifies the exercised seeded spill/fill lifecycle; it does not claim broader
window policy, stack layout, or OS behavior.

The executable tests run each scalar, stack, trap, spill, and fill scenario in
two independently initialized VMs and compare serialized plugin state,
retirement state, and all guest memory after every paired step.
The asserted checkpoint trace is retained in
`test_programs/sparc64/phase7.execution-traces.txt`.

## Serialization and continuation

Continuation checks copy serialized SPARC plugin state and the real
`Memory::CreateSnapshot` between paired VMs after every step. They cover a
store followed by a load, a load before a branch, a memory operation in a
pending delay slot, and a repaired alignment trap with RETRY. This is scoped
plugin-state plus memory-state restoration. The complete VM checkpoint path
is not claimed or qualified.

## Qualification and regression

The `SPARC64IntegerMemory` CTest covers the new Phase 7 matrix. The SPARC
focused suite contains eight tests including all accepted Phase 6 tests.
Debug and optimized Release were configured with assertions enabled for the
Release test sources.

| Run | Result |
|---|---|
| Accepted Phase 6 focused baseline, Debug | 7/7 passed before changes |
| Accepted Phase 6 focused baseline, optimized Release | 7/7 passed before changes |
| Phase 7 focused SPARC suite, Debug | 8/8 passed |
| Phase 7 focused SPARC suite, optimized Release | 8/8 passed |
| Full Debug CTest | 17/20 passed; only the two retained assertions failed and ELFValidation was not run |
| Full optimized Release CTest baseline (Phase 6) | 16/19 passed; same two retained assertions and ELFValidation link block |
| Separate `test_isa_plugin`, Debug | Fails at the retained IA-64 NaT assertion in `test_isa_plugin.cpp:1551` |
| Separate `test_isa_plugin`, optimized Release | Fails at the retained IA-64 NaT assertion in `test_isa_plugin.cpp:1551` |

The Phase 6 full Debug/Release baseline had 16/19 tests pass. Its retained
failures were `SyscallTests` at `test_syscall_dispatcher.cpp:81`,
`DebuggerTests` at `test_debugger.cpp:40`, and `ELFValidationTests` not run
because its executable could not link. Phase 7 full Debug CTest again passed
all unrelated available tests and all SPARC tests; the same two assertions
failed and ELFValidation remained unavailable. The separate Debug
`test_isa_plugin` again failed at the existing IA-64 NaT assertion at line
1551 in both Debug and optimized Release. The complete Debug all-target build
also stops on unrelated link errors
in `test_elf_validation`, `test_watchpoint`, `test_mov_imm`, and
`test_cpu_execution`; the CTest targets that do build were completed
separately so the 20-test CTest run could execute.

## Acceptance gates

| Gate | Result | Evidence |
|---|---|---|
| G0 — Repository and Phase 6 baseline preserved | PASS | Clean starting tree; Phase 6 focused baseline reproduced; historical artifacts retained |
| G1 — Supported load/store decoding independently verified | PASS | GNU V9 assembler output and disassembly; valid unsupported and illegal encodings separated |
| G2 — Address calculation and aliases qualified | PASS | Signed simm13, register index, wraparound, AM=1, base/index/destination aliases |
| G3 — Width, extension, truncation and endianness qualified | PASS | Byte through doubleword guest fixture in BE and CLE modes; TL1 TLE checked |
| G4 — Alignment exceptions are precise and failure-atomic | PASS | 26 residues, exact TPC/TNPC/TSTATE, no retirement, destination/store state preserved |
| G5 — Register windows and `%g0` behavior qualified | PASS | Eight CWPs, four global banks, overlapping registers, MMU read hook for `%g0` |
| G6 — Genuine stack-frame fixture passes | PASS | Nested CALL/SAVE, guest stack slots, JMPL/RESTORE returns, result 27 |
| G7 — Memory-backed spill/fill scope accurately qualified | PASS | Guest handlers transfer all 16 locals/outputs with STX/LDX and complete RETRY |
| G8 — Delay-slot memory exceptions preserve PC/nPC | PASS | TPC/TNPC `0x504/0x540`; RETRY resumes the pending transfer |
| G9 — Serialization and continuation qualified within scope | PASS | Plugin serialization plus MemorySnapshot after store/load/branch/delay/fault |
| G10 — Independent VM runs match | PASS | Per-step plugin state, retirement, and guest memory comparisons |
| G11 — Debug and Release focused tests pass | PASS | Eight focused SPARC tests in each configuration; Release assertions enabled |
| G12 — Shared regression baseline reconciled | PARTIAL | Full Debug 17/20; only Phase 6 syscall/debugger assertions and unavailable ELFValidation remain; Phase 7 CTest passed |
| G13 — Report and Git closeout complete | PASS | Report, phase marker, local commit, and actual SSH publication status recorded below |

**Outcome — SPARC64_INTEGER_MEMORY_ACCEPTED**

## Git closeout

The implementation, fixtures, tests, report, and Phase 7 marker are committed
locally. The implementation commit is
`41e031b987110ba2637d7c5b32146c43dcf367ba`. The final report and remote-status
closeout are committed in the following local commit; `git rev-parse HEAD`
identifies its SHA. At the start of this phase, the cached
`origin/SPARC64` tracking ref matched the local baseline
`009b1813624fdf4111dc92597cc71daf2185b162`. A live SSH ref query at closeout
could not authenticate: TortoiseGitPlink reported that no public-key method
was available. The live remote SHA is therefore unverified and no push was
made. No credentials were changed and no HTTPS fallback was used.

## Reproduction

~~~powershell
python test_programs/sparc64/generate_phase7_fixtures.py --prefix <sparc-tool-prefix>
cmake -S . -B <debug-build> -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build <debug-build> --target test_sparc64_minimal_execution
ctest --test-dir <debug-build> -R '^SPARC64' --output-on-failure
cmake -S . -B <release-build> -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PROJECT_INCLUDE=$PWD/tests/assert_test_sources.cmake"
cmake --build <release-build> --target test_sparc64_minimal_execution
ctest --test-dir <release-build> -R '^SPARC64' --output-on-failure
~~~
