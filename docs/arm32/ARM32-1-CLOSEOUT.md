# ARM32-1 closure report

**Initial ARM32-1 outcome: `ARM32_FOUNDATION_PARTIAL`. Current outcome after ARM32-1R1: `ARM32_FOUNDATION_ACCEPTED_WITH_BASELINE_EXCEPTION`.** ARM32-1R1 reproduced the IA-64 NaT serialization assertion at the authentic pre-ARM32 baseline and candidate, in Debug and assertion-enabled Release, with identical behavior. No ARM32-introduced regression was found. See [ARM32-1R1 closeout](ARM32-1R1-CLOSEOUT.md) and the [IA-64 regression handoff](ARM32-1R1-IA64-REGRESSION-HANDOFF.md). This is baseline-relative acceptance; the shared suite still has one inherited failure.

## Acceptance gates

| Gate | Status | Evidence |
| --- | --- | --- |
| A — Architectural state | Pass | Deterministic 16-register/CPSR state, reset, access validation, version 1 serialization, round trip and malformed-state rejection in `test_arm32_foundation`. |
| B — Fetch and decode | Pass | Memory-backed LE fetch, alignment/bounds checks, all supported decode forms, shifted operand / R15 destination / reserved-field / condition-0xF rejection, and no synthetic guest exception delivery. |
| C — Instruction semantics | Pass | 21-step production fixture covers zero, carry, borrow, overflow, negative result, immediate rotation/carry, aliasing, conditions, all seven operations, and R15+8. Every register and CPSR snapshot matched the hand-recorded expectation. |
| D — Production execution | Pass | Registered `ARM32` VM executes via `VirtualMachine::step()` → `CPU::step()` → the production ISA plugin. |
| E — Independent reference | Pass | Clang 22.1.8 assembly and LLVM disassembly; QEMU `v11.0.0-12122-ga4bb4b10c9`, `virt-11.0`, `cortex-a15`; all 21 single-step register and CPSR states agree. See [reference-evidence.json](reference-evidence.json). |
| F — Deterministic continuation | Pass | Serialize after six retired instructions, restore into a fresh VM's ARM32 plugin, resume through production VM stepping, and compare final serialized states. Truncated, unsupported-version, unaligned-PC and unsupported-mode states are rejected. |
| G — Builds and regressions | Pass with baseline exception | ARM32 tests pass 515 checks in Debug and Release. Five of six selected CTest suites pass in both configurations; `ISAPluginTests` has the NaT assertion failure at `tests/test_isa_plugin.cpp:1551`. ARM32-1R1 independently reproduces the same failure at the pre-ARM32 baseline in both configurations, so it is an inherited baseline exception rather than a new regression. |
| H — Documentation and preservation | Pass | Architecture profile, reproducible reference evidence, baseline attribution handoff and R1 closeout are recorded. ARM32 tracking is isolated in `.phase-arm32`; the shared `.phase` and unrelated pre-existing work remain unchanged. See the R1 closeout for final SSH synchronization status. |

## Independent fixture and reference

Fixture source: [`tests/fixtures/arm32/a32_dp_fixture.S`](../../tests/fixtures/arm32/a32_dp_fixture.S). Checked machine bytes: [`tests/fixtures/arm32/a32_dp_fixture.bin`](../../tests/fixtures/arm32/a32_dp_fixture.bin).

Assembler: Clang 22.1.8 integrated ARM assembler, target `armv7a-none-eabi`, CPU `cortex-a15`. Disassembler: LLVM `llvm-objdump` 22.1.8. Reference emulator: QEMU 11.0.0, build revision `v11.0.0-12122-ga4bb4b10c9`, machine `virt-11.0`, CPU `cortex-a15`. The reproducible runner is [`tools/arm32_qemu_reference.py`](../../tools/arm32_qemu_reference.py).

The full fixture begins with R0–R14 zero except R1=`FFFFFFFF`, R3=`7FFFFFFF`, R6=`80000000`, R8=`456789AB`, R11=`F0F0F0F0`, R12=`0F0F0F0F`, R13=`55005500`; R15=`00001000`; CPSR=`000001D3`. Machine bytes and independent disassembly are recorded in the JSON evidence. Each row below records the changed register when applicable, NZCV after execution, and next A32 PC. CPSR retains its low reset value `0x1D3`.

| Address | Instruction | Result / state change | NZCV | Next PC |
| ---: | --- | --- | :---: | ---: |
| 1000 | `MOVS r0,#0` | r0=00000000 | 0100 | 1004 |
| 1004 | `ADDS r1,r1,#1` | r1=00000000 | 0110 | 1008 |
| 1008 | `SUBS r2,r2,#1` | r2=FFFFFFFF | 1000 | 100C |
| 100C | `ADDS r3,r3,#1` | r3=80000000 | 1001 | 1010 |
| 1010 | `MOVS r4,#0x80` | r4=00000080 | 0001 | 1014 |
| 1014 | `MOVS r5,#0xff000000` | r5=FF000000 | 1011 | 1018 |
| 1018 | `ADDS r6,r6,r6` | r6=00000000 | 0111 | 101C |
| 101C | `MOVS r4,#0x80` | r4=00000080; C preserved | 0011 | 1020 |
| 1020 | `CMP r8,r8` | compare equal | 0110 | 1024 |
| 1024 | `MOVEQ r7,#0x11` | r7=00000011 | 0110 | 1028 |
| 1028 | `MOVNE r9,#0x22` | condition false; r9 unchanged | 0110 | 102C |
| 102C | `ANDS r10,r11,#0xf0` | r10=000000F0; C preserved | 0010 | 1030 |
| 1030 | `ORRS r12,r12,r13` | r12=5F0F5F0F; C preserved | 0010 | 1034 |
| 1034 | `EORS r14,r14,r14` | r14=00000000 | 0110 | 1038 |
| 1038 | `ORR r10,r10,#1` | r10=000000F1 | 0110 | 103C |
| 103C | `EOR r10,r10,#0xf0` | r10=00000001 | 0110 | 1040 |
| 1040 | `MOV r0,r1` | r0=00000000 | 0110 | 1044 |
| 1044 | `ADD r2,r3,r4` | r2=80000080 | 0110 | 1048 |
| 1048 | `SUB r5,r3,r2` | r5=FFFFFF80 | 0110 | 104C |
| 104C | `CMP r3,r3` | compare equal | 0110 | 1050 |
| 1050 | `ADD r0,pc,r1` | r0=00001058 (R15 operand is address + 8) | 0110 | 1054 |

QEMU agreed with all 16 stored register values and CPSR after each instruction. This comparison covers the fixture's states only; it does not qualify the unimplemented architecture features listed in [ARCHITECTURE_PROFILE.md](ARCHITECTURE_PROFILE.md).

## Known limitations and recommendation

ARM32-1 implements A32 data processing only, fixed SVC mode, no banked registers/SPSRs, no Thumb, no CP15/MMU, no exception or IRQ/FIQ delivery, and no Linux boot. Unsupported encodings fail without state advancement or invented guest exception delivery.

ARM32-2 should introduce banked mode registers and SPSRs, architectural exception state and vectors, then CP15/MMU translation and fault delivery. Keep guest Linux boot outside scope until those architectural dependencies and the required load/store, branch, Thumb and system instruction sets are qualified against QEMU.

## Repository closure

Preflight began at `93eed2369b295eb8b67dd654e667f16be11573de` on branch `ARM32`, tracking `origin/ARM32`, with a clean working tree. The implementation commit is `3dbb6136ceb4051ae9c8098e73b0baf4716010f4`. ARM32-1R1's final acceptance, the inherited baseline exception, local/remote Git state and phase marker are recorded in [ARM32-1R1-CLOSEOUT.md](ARM32-1R1-CLOSEOUT.md). The shared `.phase` marker is preserved.

A normal `git push origin ARM32` was attempted over the configured SSH remote and stalled without output; the idle client was interrupted after its socket entered `CloseWait`. A bounded retry using the same SSH authentication setup returned `Permission denied (publickey)`. The first attempt received no acknowledgment, so remote acceptance cannot be determined. A follow-up `git ls-remote origin refs/heads/ARM32` failed with the same authentication error; live remote verification is unavailable. No HTTPS fallback, force push, history rewrite, or authentication configuration change was used. The local implementation commit remains preserved. The final local HEAD and tracking-ref ahead/behind count are reported with this closeout.
