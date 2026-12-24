# PPC64 Phase 58 — MULLI

## Outcome

**Outcome B — implementation and focused checks pass, but the authentic Linux
continuation did not reach its next unsupported instruction.** The MULLI
frontier retired correctly. A one-million-instruction continuation ended on a
supported `or r31,r15,r15`; exploratory continuations of two and five million
instructions also ended on supported instructions. This does not meet the
requested authentic-frontier acceptance gate.

## Baseline and implementation

Work began on branch `PPC64` at
`7557d72dedddb90445e7f6da4c348c8a7f3355ca`, with a clean tree tracking
`origin/PPC64` at zero divergence. The shared `.phase` SHA-256 remained
`3acac5add0240f2910a5c91ec8ffcd4afe772353e5f1ec1786a9e92521dff461`.
Accepted PPC64-56 and PPC64-57 changes and authenticated guest inputs were
preserved.

The production decoder recognizes primary opcode 7 and extracts RT, RA, and
the signed 16-bit SI field. Execution reads GPR[RA] (including GPR0), sign
extends SI, stores the low 64 bits of the product in GPR[RT], and advances NIP
by four. It leaves CR, XER, and other unrelated state alone. The target
specific legacy definition keeps the accepted earlier phase test targets at
their historical unsupported boundary. Neighboring primary-opcode encodings
remain unsupported.

The applicable Power ISA MULLI definition specifies opcode 7, sign extension
of SI, and the low 64-bit product with no special-register updates. See
[OpenPOWER ISA v3.1C, Book I, MULLI](https://wiki.raptorcs.com/w/images/5/5f/OPF_PowerISA_v3.1C.pdf#page=115).

## Focused qualification

Debug and Release each exited 0 with 232,667 reported checks, including 2
harness checks. The phase contributes 232,665 unique checks. The cumulative
focused count through Phase 58 is 2,475,247 (Phase 57 baseline 2,242,582 plus
Phase 58 once).

Coverage includes the authentic encoding, all 65,536 SI patterns, all RT/RA
register pairs with signed boundary immediates, r0 and alias cases, zero and
positive/negative immediates, low-64-bit wraparound, state preservation, and
8,192 deterministic fixed-seed VM-step cases. Checkpoint encode/decode and
replay preserve the existing format and reproduce sequential MULLI results.

## Independent references

The Phase 57 authenticated GNU PowerPC64 binutils 2.42 disassembly for the
Linux frontier decodes bytes `1e 7e 00 03` as `mulli r19,r30,3`; that captured
reference is included in the evidence directory. The ISA text independently
confirms the semantics. No PowerPC GNU assembler/disassembler, QEMU binary, or
LLVM PowerPC tool was available for a fresh Phase 58 reference run on this
host. QEMU did not test MULLI cases or the authentic Linux kernel in this
phase. Phase 57 QEMU coverage was for MULLD.

## Authenticated Linux frontier

The kernel, configuration, and FDT hashes matched the authenticated Phase 57
inputs:

| Input | SHA-256 |
| --- | --- |
| Kernel | `c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd` |
| Config | `592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa` |
| FDT | `780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37` |

| State | Before | After |
| --- | ---: | ---: |
| NIP | `0xC000000000BA0E4C` | `0xC000000000BA0E50` |
| Word / decode | `0x1E7E0003` / `mulli r19,r30,3` | retired |
| GPR[30] | `0x10` | `0x10` |
| GPR[19] | `0x0` | `0x30` |
| CR | `0x84000484` | `0x84000484` |
| XER | `0x0` | `0x0` |
| Retirements | 2,866,794 | 2,866,795 |
| Cycles / timebase | 2,866,794 | 2,866,795 |
| RAM fingerprint | `0x053CE765FD990569` | `0x053CE765FD990569` |

MSR, LR, CTR, LPID 1 and interrupt state also matched across the instruction.
Two fresh replays in each build compared the full before/after/final CPU views,
interrupt snapshots, RAM fingerprints, retirement counters, and captured trace.
The state artifact stores both runs' full register views and all interrupt
snapshot fields at the MULLI boundary and continuation endpoint. The generated
Debug and Release state, checkpoint, focused-check, and trace files have
matching SHA-256 values; the trace is retained compressed in the evidence
directory.

The bounded 1,000,000-instruction continuation stopped at total retirement
3,779,293, NIP `0xC000000000BA0E9C`, word `0x7DFF7B78`, supported decode
`or r31,r15,r15`. Debug and Release produced the same endpoint, trace digest
`0x4AF6BDFAB4C34133`, and final RAM fingerprint `0xC0C38AA50A35013B`.
Exploratory one-run probes reached supported `bc 12,0` at 4,779,293 total
retirements (two-million continuation) and supported `bcctrl 20,0` at
7,779,293 total retirements (five-million continuation). No genuine next
unsupported frontier was reached within these budgets.

## Regressions, replay, and manifests

The current focused Phase 58 Debug and Release checks passed. The full
72-test historical Debug CTest selection ran from the existing
`build/phase55-debug` tree: 65 passed, six were unavailable, and PPC64Phase16
failed; CTest exited 8. The unavailable entries were Syscall, Debugger,
Profiler, Fuzzer, VMIsolation, and ELFValidation. PPC64Phase16 failed at
`exactRecovery`, first mismatch byte 4103. Its CTest log and exit code are in
`phase58-evidence`. The Release full-selection attempt from the existing
`build/phase55-release` tree had five passes (Phase 41 and Phases 54–57), 66
tests not run because executables were absent, and one redirected-stdio smoke
test failed because `ppc64_console_demo.exe` was absent; CTest exited 8. An
additional targeted Release selection passed Phases 51–53 (3/3, exit 0). The
available Release regression targets checked here (41 and 51–57) passed. The
accepted Phase 57 report remains the full-selection evidence for earlier
Release phases. These are existing historical build trees, not a rebuild of
every historical target against Phase 58; the new Phase 58 target was freshly
built and passed in both configurations. The Phase 16 exactRecovery
intermittency was also rechecked from the repository working directory: one
of five Debug runs passed, and four failed at exactRecovery byte 4103,
consistent with the inherited baseline issue. The IA-64 supplemental test
exited 3 at the
known `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` serialization assertion
(test_isa_plugin.cpp:1551). Historical Phase 54/55/56 manifests were
previously verified with 321/602/914 entries and no mismatches.

The 24-file evidence manifest verified with the Phase 58 verifier, including
the Debug/Release file comparisons and compressed trace. Its SHA-256 is
`440d03f832e6bbcf31a73827b0535c5859875d18bbd32623af074c4b2fc90c53`.
No push or merge was performed; `.phase` was not changed.
