# PPC64 Phase 52: NOR and Linux Frontier

## Result

Phase 52 adds the POWER9 X-form NOR instruction to the production PPC64 decoder and logical execution path. Debug and Release qualification each reported 34,403 Phase 52 checks and zero failures. The authentic Debian PPC64BE guest retired its NOR at the Phase 51 frontier and continued to a reproducible unsupported DIVW instruction.

QEMU runtime remains QEMU_REFERENCE_PENDING. No QEMU process was launched.

## Starting repository state

- Checkout: D:\dev\guideXOSHypervisor_PPC64
- Branch: PPC64
- Starting HEAD: 66f79323211da87563ac50b7dee1df13aba7ba06, Complete PPC64 Phase 51 Linux continuation
- Upstream: origin/PPC64, 0 ahead and 0 behind at start. This is the live Git result, even though an older Phase 51 report described one commit ahead.
- Starting worktree: clean, with no untracked task files.
- Existing ignored builds build/phase51-debug and build/phase51-release were retained.
- PPC64 marker at start: last_completed=PPC64-51, next_expected=PPC64-52.
- Shared IA-64 .phase at start: last_completed=IA64-POST-MADT-6, next_expected=IA64-POST-MADT-7. It is unchanged.
- Phase 51 artifact manifest: 221 entries verified; manifest SHA-256 0657008a92e7519ad3bee34a2640d04e0c945894af50531a9bdadb2951dafea9.
- Starting preflight record: E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase52\starting-preflight.txt.

NOR did not exist in the starting decoder, instruction kind, disassembler, or execution switch. The existing logical implementation handled AND, OR, and XOR. ANDC, EQV, ORC, and NAND remain unsupported.

## Decoder and operation

The authentic instruction is 0x7D2750F8 at NIP 0xC0000000013B5CF8:

| Field | Value |
|---|---:|
| Primary opcode | 31 |
| RS | 9 |
| RA | 7 |
| RB | 10 |
| XO | 124 |
| Rc | 0 |

It decodes and disassembles as nor r7,r9,r10. The dot form keeps Rc separate from XO and disassembles as nor. r7,r9,r10. Nearby AND, OR, XOR, EXTSB, EXTSH, EXTSW, and CNTLZD decode independently. ANDC, EQV, ORC, NAND, and unknown XO 125 remain unsupported.

The production logical handler snapshots both source registers before writing RA and computes the full-width result as bitwise NOT of RS OR RB. Rc=0 changes only RA and normal retirement state. Rc=1 updates CR0 from the final result and copies XER[SO]; XER itself is unchanged. It performs no memory access.

A compile definition is scoped to the archival Phase 51 test executable so its historical unsupported-NOR endpoint remains reproducible. Production and Phase 52 builds use the NOR decoder.

## Independent qualification

The test oracle independently computes ~(RS | RB). It checked all eight required 64-bit vectors, reversed asymmetric operand ordering, all bit positions 0–63 across one-hot-left, one-hot-right, identical-bit, distinct-bit, and complement cases, and 256 fixed-seed vectors. The total input set was 650 pairs. This verifies both high and low halves of the 64-bit result.

The production VM executed all 32,768 RA/RS/RB register triples, with Rc alternating across the matrix. This exercises every alias arrangement, identical source operands, GPR0, and GPR31. A separate complement case confirms nor RA,RS,RS returns the original source complement.

Record-form tests covered zero, positive, and negative results with XER.SO both clear and set. Rc=0 preserved the full CR; Rc=1 changed only CR0 and preserved CR1–CR7. XER CA, CA32, OV, OV32, and SO remained unchanged. SF=1 and SF=0, supervisor and problem state, both Rc forms, configured HV state, LPID 1, and independent VMs were exercised. Checkpoint v11 sizing remained unchanged. A single-step state test checked cycles, timebase, DEC, interrupt state, guest RAM, and fault status.

Each focused Debug and Release run reported:

- Phase 52 unique checks: 34,403
- Total program checks, including harness/artifact assertions: 34,405
- Failures: 0

The accepted PPC64 distinct-phase baseline through Phase 51 remains 1,794,890 checks: 1,794,805 through Phase 50 plus 85 Phase 51 checks. Debug and Release repetitions are not added to that baseline.

## Authentic Linux NOR and dataflow

The verified, unchanged guest inputs are:

- Kernel SHA-256: c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd
- Kernel configuration SHA-256: 592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa
- FDT SHA-256: 780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37
- POWER9 DD2.0 PVR: 0x004E1200; active LPID: 1

Two fresh production VM lifecycles reproduced the accepted Phase 51 prefix of 2,792,794 retirements. At sized_strscpy+0x88, the guest's actual operands were R9=0x636F6E736F6C653D, R10=0x7F7F7F7F7F7F7F7F, and pre-instruction R7=0x00000000000002D0. An independent oracle predicted R7=0x8080808080808080. The production VirtualMachine::step() retired the instruction and produced that exact R7. R9, R10, CR=0x44000884, XER=0x20040000, MSR=0x8000000000000002, LR=0xC000000001F22E04, CTR=7, SPRG1=0xC000000001F42380, FSCR=0x1180, PMU registers, RAM, and interrupt state were preserved. NIP advanced to 0xC0000000013B5CFC. Cycles and timebase each advanced once.

The preceding load was ldx r9,r4,r3 at effective address 0xC0000000018A8360, which translated to guest-real/backing address 0x018A8360. The loaded bytes were console=. The instruction window shows R10 constructed from 0x7F7F... and the following sequence OR/add/AND, compare-to-zero, conditional branch, and a load at the next aligned word. The first word contains no NUL. This dataflow is consistent with Linux's word-at-a-time has_zero scan; it does not establish that the string copy completed.

## Continuation and determinism

Both fresh replays continued without modifying the guest kernel, config, FDT, ELF placement, or boot profile. Each stopped after 2,861,670 retirements, 68,875 retirements after NOR, at attempted NIP 0xC000000001F21F94. The fetched word was 0x7D484BD6, primary opcode 31, XO 491, Rc 0. Independent decode identifies DIVW r10,r8,r9. The production decoder reports unsupported; fetch translation and execute permission succeeded. The runner stop classification is unsupported-or-invalid-instruction. The word is attributed to of_flat_dt_get_addr_size_prop+0x84. This is the next frontier, not a Linux boot milestone.

Run 1 and run 2 matched in NOR pre-state, NOR post-state, total retirements, final CPU state, interrupt state, next attempted NIP, final RAM fingerprint 0xf43db90885308029, and trace digest 0x18dbeadb59ae156d.

## Regression results

- Debug Phase 52: passed, 34,403 unique checks.
- Release Phase 52: passed, 34,403 unique checks.
- Full Debug CTest: 61 passed, zero executed failures, and six historical executables Not Run out of 67; CTest exit 8 is solely due to those unavailable executables.
- PPC64 Phases 1–51 were rebuilt and are covered by the full Debug CTest run.
- Phase 16 watch: 10 of 10 runs passed; each reported 1,522 checks and zero failures. No mismatch offsets, lengths, bytes, worker/pipe failure state, or seed were emitted because no failure recurred. Phase 50's prior 9/10 failure at offsets 4102–4103 remains unresolved and is not treated as fixed.
- Direct IA-64 emulator, SAL, ACPI, interrupt controller, Processor Interrupt Block, EFI memory map, and VM checkpoint runs passed. Checkpoint test reported passed.
- Supplemental test_isa_plugin run failed at the IA-64 GetGRNaTPhysical(NUM_GENERAL_REGISTERS) serialization assertion in tests/test_isa_plugin.cpp:1551. No IA-64 serializer or test code was modified. This executable is not registered in the 67-test CTest list.
- Building the optional test_vm_isolation target failed at link time on unresolved MinGW WinSock imports from WebUIServer.cpp. The full CTest run reports the corresponding historical VMIsolationTests executable as unavailable. No Winsock code was changed.
- Five other historical CTest executables are also unavailable: SyscallTests, DebuggerTests, ProfilerTests, FuzzerTests, and ELFValidationTests. They are recorded as Not Run, never as passes.

## Artifacts and references

Phase 52 evidence is under E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase52. The accepted run folders are debug-run-qualified and release-run-qualified. They contain the decoder evidence, oracle vectors, 32,768-triple matrix, CR0/XER evidence, mode and isolation results, authentic pre/post-NOR state, input hashes, dataflow, continuation evidence, and per-run SHA-256 manifests.

Additional records include starting-preflight.txt, Debug and Release build/test logs, debug-regression-build.log, debug-extra-regression-build.log, debug-full-ctest.log, shared-regressions, and phase16-watch. The top-level manifest covers 186 Phase 52 artifact files (excluding itself): E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase52\phase52-artifact-manifest.sha256. Its SHA-256 is 44f8fbc0d51f8eea90ba431df53456410b519929e469a9ebe933e26884bd8bc3. The Debug and Release accepted-run manifests each cover 25 files, have no verification mismatches, and have manifest SHA-256 93e38396de24dca306c07a815b96b19814bacb38e27a037a896edf55a9be287b.

Architectural references inspected: [OpenPOWER ISA 3.1C](https://openpowerfoundation.org/specifications/isa/), the [pinned QEMU decoder](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/insn32.decode) and [fixed-point translator](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/translate/fixedpoint-impl.c.inc), and [Linux v7.2 lib/string.c](https://github.com/torvalds/linux/blob/v7.2/lib/string.c). QEMU was used only for source inspection. Runtime comparison remains pending.

## Limits and PPC64-53

This phase does not claim a complete Linux boot or completion of sized_strscpy. The guest stops at unsupported DIVW. The historical Phase 16 exactRecovery reliability issue remains open. The optional VM isolation target is unavailable because of unrelated WinSock link errors, and the supplementary ISA plugin test exposes an IA-64 NaT serialization failure outside this task's code changes.

Recommended PPC64-53: independently decode and qualify the genuine DIVW X-form at of_flat_dt_get_addr_size_prop+0x84, then implement only that instruction with complete signed word division, divide-by-zero/overflow behavior, OE and Rc handling, and alias tests. Continue the same unchanged guest to its next reproducible frontier; do not infer successful Linux boot from this one continuation.
