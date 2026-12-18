# SPARC64-4 — Integer control flow

## Scope and repository

The checkout is `D:\dev\guideXOSHypervisor_SPARC64` on `SPARC64`, starting at
`0d56ab268056ea41ab5eaedbb012978aa1ae57f0`. The accepted Phase 3 implementation
is `f1d5d39020b2f8586acf7e63354d73f6840f4e8a`. The initial tracked tree was
clean and the branch was two commits ahead and zero behind the locally
fetched `origin/SPARC64` at `5a1bf76bf0726b939bf2ebcfa167c0bd35e5fc53`.
The upstream is `origin/SPARC64` and the remote uses SSH. No history was
rewritten. The shared `.phase` was preserved.

The implementation commit is `652ac18a6eba9e4c64a06217fe57e4ef82f12887`.
The closeout commit contains this report and phase tracking. The live
SSH reference was verified at the original tracking SHA before publication.
Publication status is recorded below.

## Architectural basis

- [SPARC V9 Architecture Manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf)
  §5.1.5, §5.2.1.7, §6.3.4 and Table 13, Chapter 7, and Appendix A sections
  A.2, A.6–A.8, A.31 and A.56.
- [V9 errata](https://sparc.org/errata-for-v9/) erratum 5 clarifies the
  different annul behavior of taken conditional and unconditional branches.
- [UltraSPARC-IIi User’s Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf)
  §§14.1.5, 14.1.7, 14.1.11 and 15.4.2 describe precise traps, the 44-bit
  address space and the zero-extended link choice under AM.
- The [pinned QEMU translator](https://fuchsia.googlesource.com/third_party/qemu/%2B/34e8182053c065e5e99017f798fb79259e26f583/target/sparc/translate.c)
  was inspected as supplementary implementation evidence. No QEMU guest
  execution was performed.

## Instruction behavior

| Instruction | Encoding and behavior |
|---|---|
| ADDcc, ANDcc, ORcc, XORcc, SUBcc | Format 3, op3 `10`–`14` hexadecimal in that order. Register or sign-extended simm13. Full 64-bit result, independently computed ICC and XCC. |
| CALL | Format 1, op=1, signed disp30 times four added to PC. Writes the original PC to the current window’s %o7. No window rotation. |
| Bicc | Format 2, op2=2, signed disp22 times four, tests ICC. |
| BPcc | Format 2, op2=1, signed disp19 times four, cc=0 selects ICC and cc=2 selects XCC. cc=1 and cc=3 trap with TT 0x10. The prediction bit is a hint. |

The CCR low nibble holds ICC and the high nibble XCC. Within each nibble
bits 3, 2, 1 and 0 hold N, Z, V and C. Addition sets C on unsigned carry
out and subtraction sets C on unsigned borrow. Signed overflow is detected
at the sign bit of each width. Logical operations clear V and C. Writes to
%g0 are suppressed while CCR updates still occur. Non-cc instructions leave
CCR unchanged. The qualification oracle uses a bit-serial adder and
subtractor, independently of the production flag helpers.

### Integer branch predicates

| cond | mnemonic | predicate |
|---:|---|---|
| 0 | bn | false |
| 1 | be | Z |
| 2 | ble | Z or (N xor V) |
| 3 | bl | N xor V |
| 4 | bleu | C or Z |
| 5 | bcs | C |
| 6 | bneg | N |
| 7 | bvs | V |
| 8 | ba | true |
| 9 | bne | not Z |
| 10 | bg | not Z and N equals V |
| 11 | bge | N equals V |
| 12 | bgu | not C and not Z |
| 13 | bcc | not C |
| 14 | bpos | not N |
| 15 | bvc | not V |

The matrix executes every selector with all ICC and XCC combinations,
both annul values, both BPcc groups and both prediction values. BPN may
hint at an instruction prefetch. The functional VM performs no prefetch
or branch prediction.

### PC and nPC transitions

Let P and N denote the incoming PC and nPC, and T the PC-relative target.
All additions wrap at 64 bits.

| Instruction or case | New PC | New nPC |
|---|---|---|
| Ordinary instruction | N | N+4 |
| CALL or JMPL | N | T |
| Conditional taken, either annul value | N | T |
| Conditional not taken, annul clear | N | N+4 |
| Conditional not taken, annul set | N+4 | N+8 |
| Always, annul clear | N | T |
| Always, annul set | T | T+4 |
| Never, annul clear | N | N+4 |
| Never, annul set | N+4 | N+8 |

The incoming nPC is used directly. V9 Table 13 applies successively to
delayed control-transfer couples. Tests cover CALL and branch followed by
CALL, JMPL or branch. An annulled transfer is never dispatched. The
architectural PC/nPC pair carries the pending continuation without extra
serialized state. An annulled slot is skipped before fetch, including when
its address is outside flat memory. V9 permits this behavior. Instruction
access exceptions and MMU translation remain outside the VM’s scope.

AM=0 retains 64-bit targets. AM=1 masks instruction fetch addresses to
32 bits and zero-extends the CALL link as specified for IIi. The stored
PC/nPC and relative target retain their full width. Fetches in the IIi
virtual-address hole or outside available flat memory remain diagnosable.
The VM does not emulate the IIi instruction-access fault machinery.

## Guest programs and evidence

The loop initializes the accumulator and counter, sums 1 through 100,
compares with SUBcc, branches backward with BNE and increments the counter
in the delay slot. It ends with 5050, counter 101, 99 taken branches, one
not taken, 100 slot executions, CCR `44`, PC 28, nPC 32 and 403 retirements.
The call fixture runs positive and negative input paths through CALL,
conditional BL and RETL. Both paths return to the caller without SAVE or
RESTORE. Each stream is compared step by step in two independently
initialized VMs. A third VM restores version 2 plugin state at each step
and executes the next instruction.

Guest ILLTRAP fixtures verify precise CALL and branch delay-slot frames,
DONE and RETRY continuation, skipped exceptions, and CCR restoration after
handler arithmetic. A separate fixture verifies that a slot’s CCR update
does not change an earlier branch decision. The serialized format remains
version 2, with prior version 1 compatibility unchanged. This is plugin
state continuation, without full VM checkpoint support.

Sources, binaries, SHA-256 hashes and independent Capstone 5.0.9
disassembly are in `test_programs/sparc64`. The small Python assembler
supports only the fixture instructions. No SPARC cross-assembler or
reference emulator was on PATH. Capstone verifies the resulting words and
representative new encodings. The actual execution trace is
`phase4.execution-traces.txt` in the same directory.

Each fixture starts with reset PC 0, nPC 4, zero CCR and zero registers.
Trace addresses and register values are hexadecimal. The trace contains
the loop, positive call and negative call streams in that order. The test
checks expected PC/nPC and loop state at every step.

Reproduction from the repository root

~~~powershell
python test_programs/sparc64/generate_phase4_fixtures.py
python test_programs/sparc64/disassemble_phase4_fixtures.py
cmake -S . -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build <build> --target test_sparc64_minimal_execution
ctest --test-dir <build> -R '^SPARC64' --output-on-failure
~~~

Repeat with `CMAKE_BUILD_TYPE=Release`. The SPARC test target explicitly
undefines NDEBUG and rejects builds with assertions disabled. The Release
configuration uses the compiler’s optimized Release flags.
Run the full inventory with `ctest --test-dir <build> --output-on-failure`
after building the registered targets with Ninja’s `-k 0`. The
`test_isa_plugin` executable is run separately.

~~~powershell
$build = "E:/CodexArtifacts/guideXOS_Hypervisor/SPARC64-phase4/work-debug"
$targets = @("ia64emu_tests", "test_new_instructions", "test_efi_memory_map",
    "test_ia64_sal", "test_vm_checkpoint", "test_syscall_dispatcher",
    "test_debugger", "test_profiler", "test_fuzzer", "test_vm_isolation",
    "test_riscv_decoder", "test_elf_validation", "test_isa_plugin",
    "test_sparc64_minimal_execution")
cmake --build $build --target $targets -j 4 -- -k 0
ctest --test-dir $build --output-on-failure
& "$build/bin/test_isa_plugin.exe"
& "$build/bin/test_sparc64_minimal_execution.exe" --phase4 test_programs/sparc64
~~~

Repeat with the Release build directory. The baseline was built from a
`git archive` of `0d56ab268056ea41ab5eaedbb012978aa1ae57f0` in a separate
source directory. Its focused filter was
`^(BasicTests|VMCheckpointTests|VMIsolationTests|RiscVDecoderSmokeTest|SPARC64.*)$`.

## Qualification and regression

The clean Phase 3 snapshot passed all eight focused CTest entries in Debug
and optimized Release.
The eight comprise BasicTests, VMCheckpointTests, VMIsolationTests,
RiscVDecoderSmokeTest and the four SPARC64 entries. The new focused test
adds SPARC64IntegerControlFlow.

The Phase 4 run executed 194,845 arithmetic cases and 40,960 branch
combinations through the VM. Arithmetic includes all register-field
combinations, signed immediate boundaries, nine operand boundary values
and 5,000 fixed-seed random cases. Sampled cases compare the complete
serialized state against an independently updated expected state.
The three guest paths execute 423 instructions per VM stream, or 1,269
retirements across three VMs. The complete Phase 4 test recorded 237,149
VM steps, 237,142 retirements and seven traps per configuration.

| Run | Result |
|---|---|
| Phase 3 focused Debug | 8/8 passed |
| Phase 3 focused Release | 8/8 passed |
| Phase 4 focused Debug | 5/5 SPARC entries passed |
| Phase 4 focused Release | 5/5 SPARC entries passed |
| Phase 4 full Debug | 14/17 passed. Existing SyscallTests and DebuggerTests assertions failed. ELFValidationTests could not run because its executable failed to link. |
| Phase 4 full Release | 15/17 passed. DebuggerTests reported No active CPU. ELFValidationTests could not run because its executable failed to link. |
| Separate Debug test_isa_plugin | Existing IA-64 NaT serialization assertion at test_isa_plugin.cpp:1551 |
| Separate Release test_isa_plugin | Same existing IA-64 NaT serialization assertion |

The Debug syscall failure is at `test_syscall_dispatcher.cpp:81` and the
debugger failure at `test_debugger.cpp:40`. The ELF target has unresolved
IA-64 and profiler symbols. The accepted Phase 3 report records the same
shared failures and link block. The new SPARC test accounts for the
additional CTest entry.

The toolchain is CMake 4.3.1, Ninja 1.13.2 and MinGW-w64 GCC 15.2.0.
The fixture disassembler requires Capstone 5.0.9. The qualification
builds and logs are under
`E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase4`.

## Acceptance gates

| Gate | Status | Evidence |
|---|---|---|
| G0 | PASS | Clean starting branch and ancestry verified, existing evidence retained |
| G1 | PASS | Phase 3 snapshot focused tests passed in Debug and Release |
| G2 | PASS | V9, errata and IIi references above |
| G3 | PASS | Encoded arithmetic executed through VM steps |
| G4 | PASS | Bit-serial oracle, boundaries, fixed-seed cases and register-field combinations |
| G5 | PASS | ANDcc, ORcc and XORcc included in the arithmetic matrix |
| G6 | PASS | CALL displacement, link, window and delay slot checked |
| G7 | PASS | Two leaf-call result paths return through JMPL |
| G8 | PASS | All 16 Bicc predicates and ICC combinations |
| G9 | PASS | Both BPcc groups and hints, with contradictory flags |
| G10 | PASS | Conditional, always and never annul cases |
| G11 | PASS | Skipped sentinel, illegal instruction and unavailable fetch |
| G12 | PASS | Nonsequential pairs and supported DCTI couples |
| G13 | PASS | Guest sum 5050 and exact retirement count |
| G14 | PASS | Two genuine subroutine result paths |
| G15 | PASS | Delay-slot ILLTRAP, DONE and RETRY |
| G16 | PASS | Handler modifies CCR and DONE restores it |
| G17 | PASS | AM=0 and AM=1 target, fetch and link cases |
| G18 | PASS | Version 2 round trips with continued execution |
| G19 | PASS | Independent VM state compared after each instruction |
| G20 | PASS | Focused Debug and optimized Release runs |
| G21 | PASS | No new shared failures compared with Phase 3 |
| G22 | PASS | Sources, binaries, hashes, traces, report and phase tracking committed |

## Limitations and next milestone

No BPr, SAVE/RESTORE, window spill/fill, load/store, MMU, interrupts,
floating point, firmware or OS boot is implemented in this phase. RED-state
continuation and complete privileged state remain deferred. BPr is the
next candidate for SPARC64-5, subject to independent qualification.

## Outcome and publication

**SPARC64_INTEGER_CONTROL_FLOW_ACCEPTED**

SSH publication of the implementation was verified at
`652ac18a6eba9e4c64a06217fe57e4ef82f12887` using the existing
TortoiseGitPlink and PuTTY identity. OpenSSH authentication returned
public-key denial. No credentials or global Git settings were changed.
The closeout commit is published by a subsequent normal SSH push.
