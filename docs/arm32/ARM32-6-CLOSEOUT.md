# ARM32-6 bounded IRQ/FIQ delivery closeout

**ARM32_INTERRUPTS_ACCEPTED_WITH_BASELINE_EXCEPTION**

ARM32-6 is accepted. The IRQ/FIQ path, snapshot migration, production VM workloads and independent QEMU entry evidence passed. The existing IA-64 NaT assertion and nine isolated downstream failures remain identical to the authenticated baseline; no new shared-test differences were found.

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A | PASS | Started at `16684b65ac66ef741efc2b9f8e535b65b391e72d` on `ARM32` with a clean tree. ARM32-1 through ARM32-5 history and fixtures remain present. Shared `.phase` is unchanged. |
| B | PASS | Arm ARM DDI 0406C.d sections B1.8.6, B1.8, B1.9.10 and B1.9.12 are recorded in the [reference evidence](ARM32-6-reference-evidence.json). CPSR masks and the relocated-VBAR profile difference are explicit. |
| C | PASS | Same-thread asserted, pending and acknowledged line state, deassertion, duplicate assertion and masked persistence are implemented and tested. Paused or stopped VMs do not sample; restored pending requests wait for the next VM step. |
| D | PASS | CPSR.I and CPSR.F masks, privileged MSR, User control-field restrictions, conditional MSR, masked pending requests and delivery after unmask were exercised through production instructions. |
| E | PASS | IRQ enters IRQ mode at vector +0x18, captures SPSR_irq and banked LR_irq, sets A/I and acknowledges one pending request. |
| F | PASS | FIQ enters FIQ mode at vector +0x1c, captures SPSR_fiq, banks R8-R12 and LR_fiq, sets A/I/F, and wins the documented VM priority when both classes are eligible. |
| G | PASS | `SUBS PC,LR,#4` restores CPSR and resumes the interrupted instruction once. Nested FIQ, pending IRQ after return and requests during handlers are covered. |
| H | PASS | Production VM checks low vectors, relocated VBAR at `0x2000`, and high vectors at `0xffff0000`. |
| I | PASS | GXAR v5 round trips no request, masked IRQ/FIQ, both pending, active IRQ/FIQ and a request pending after return. v1-v4 migration, malformed input, truncation, transactional restore and deterministic continuation are checked. |
| J | PASS | QEMU 11.0.0 Cortex-A15 accepted real GICv2 IRQ and FIQ requests. IRQ entry, SPSR observation, four handler instructions and return match. FIQ entry matches; QEMU's secure FIQ GDB register view limits its banked-state comparison, which the VM checks independently. |
| K | PASS | Deterministic production workloads check masked IRQ continuation, FIQ banking and return, simultaneous FIQ/IRQ ordering and nested delivery. Counts and last-delivered class are part of the state and snapshot. |
| L | PASS | Clean selected-target Debug and assertion-enabled Release builds passed. Each configuration passed all six ARM32 suites and 7,356 ARM32 checks. The combined selected CTest slice passed 10/11; its only failure is the inherited IA-64 NaT assertion. The 92-test downstream comparison has zero differences. |
| M | PASS | Implementation, qualification evidence and docs are committed locally. The ARM32 marker advanced after qualification. A normal SSH push was attempted using existing configuration and returned `Permission denied (publickey)`; no remote or credential settings were changed. |

## Interrupt behavior

The request interface is a bounded line source, not a GIC or timer. `requestIRQ` and `requestFIQ` assert their line and set pending. Acceptance clears pending, sets acknowledged and leaves asserted. Repeating a request while asserted does not retrigger. `clearIRQ` or `clearFIQ` deasserts the line and clears pending and acknowledged state. Counts are retained. A new request can be made after deassertion.

At the beginning of each `step`, before instruction fetch or execution, the VM samples FIQ and then IRQ. CPSR.F masks FIQ and CPSR.I masks IRQ. A masked request remains pending. If both classes are eligible, the VM policy accepts FIQ and leaves IRQ pending. This is a deterministic instruction-boundary contract; it makes no cycle-timing claim and does not claim an architectural tie-break.

IRQ entry saves the previous CPSR in SPSR_irq, saves interrupted PC + 4 in LR_irq, switches to IRQ mode, sets CPSR.A and CPSR.I, and enters vector +0x18. FIQ performs the corresponding actions with SPSR_fiq and LR_fiq, banks R8-R12, sets A/I/F and enters +0x1c. `SUBS PC,LR,#4` restores the saved CPSR and returns to the interrupted instruction. FIQ can preempt IRQ because IRQ entry leaves F clear; same-class requests remain masked until a later eligible boundary.

SCTLR.V selects high base `0xffff0000`; otherwise VBAR supplies the base. Reset VBAR zero gives low vectors. The writable relocated-VBAR behavior is a guideXOS profile feature: the Arm ARM no-Security-Extensions vector description specifies low/high through SCTLR.V, while the Cortex-A15 QEMU model used here provides VBAR.

The [architecture profile](ARCHITECTURE_PROFILE.md) documents these capabilities and the GXAR v5 layout. The current format is 208 bytes with a 200-byte payload. Offsets 180 and 184 hold IRQ/FIQ asserted, pending and acknowledged flags; offsets 188 and 196 hold 64-bit delivery counts; offset 204 holds the last class. v1 through v4 restore with deasserted lines, no pending or acknowledged requests, zero counts and no last class.

## Independent reference results

The checked-in `a32_irq_fiq.S` and binary were independently assembled with LLVM clang 22.1.8. QEMU 11.0.0 `virt-11.0`, Cortex-A15 and GICv2 used interrupt ID 40. With Security Extensions disabled, QEMU entered IRQ at PC `0x18`, CPSR `0x192`, LR_irq `0x8`, and reported acknowledged ID 40. The guest read SPSR_irq `0x13`; four handler instructions ended in `SUBS PC,LR,#4`, restoring CPSR `0x13` at PC `0x4`.

With Security Extensions enabled, Group 0 interrupt ID 40 entered FIQ at PC `0x1c`, CPSR `0x1d1`, LR_fiq `0x8`. QEMU GDB did not provide a stable banked-register and SPSR view for that secure FIQ run, so the reference stops at entry. Production VM tests execute the FIQ handler, read SPSR_fiq, verify R8-R12 banking and return.

The production trace starts with an asserted masked IRQ, executes MSR atomically at PC zero, accepts IRQ at the next boundary, executes the handler, returns to PC `0x4`, and completes at PC `0x0c` with R1=1 and R2=2. The priority workload records delivery order `[FIQ, IRQ]`; the nested workload records `[IRQ, FIQ, IRQ]`. Machine-readable states, source hashes and reproduction commands are in the [reference evidence](ARM32-6-reference-evidence.json).

ARM32-1 through ARM32-5 reference results remain preserved: 21 foundation, 88 banked, 31 exception, 41 system-control, 40 memory and 12 BIC steps. The memory result still has 38 direct matches and two documented unaligned-access adjustments in [ARM32-5 evidence](ARM32-5-reference-evidence.json).

## Qualification and regression results

| Check | Debug | Release |
| --- | ---: | ---: |
| Foundation | 515 | 515 |
| Banked state | 4,313 | 4,313 |
| Exceptions | 578 | 578 |
| System control | 1,453 | 1,453 |
| Memory and faults | 376 | 376 |
| Interrupts | 121 | 121 |
| ARM32 checks passed | 7,356 | 7,356 |
| Focused ARM32 suites | 6/6 | 6/6 |
| Combined selected CTest slice | 10/11 | 10/11 |
| Authenticated downstream subtests | 83/92 | 83/92 |
| Downstream differences | 0 | 0 |

The combined selected slice includes five existing regression suites and six ARM32 suites. Its only failure is `ISAPluginTests` at `tests/test_isa_plugin.cpp:1551`, the inherited `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)` assertion. The nine isolated downstream failures also match baseline `eaef27157d3244ec5b68a5041b0c52f2abadc9de`; see the complete [shared comparison](ARM32-6-shared-comparison.json). No test was skipped. The broader CTest suite was not run.

The clean selected-target builds recorded 783 Debug and 788 Release compiler warning lines. They are existing warnings in the selected targets; the final incremental rebuild of the added v3 migration assertion emitted none. The new QEMU IRQ/FIQ fixture and independent reference checks produced no mismatches in the cases compared.

## Git closure and remaining limits

The implementation and production tests are in local commit `b491eca` (full SHA recorded in Git history). The documentation/evidence closeout is committed separately. The branch retains all earlier local commits. The attempted SSH push returned `Permission denied (publickey)`, matching the prior ARM32-5 synchronization result. No credentials, remote URLs, or shared `.phase` were changed.

The VM request source is synchronous and VM-thread-affine; it is not a concurrent host interrupt API. There is no GIC model, timer, cycle timing, MMU, or Security Extensions implementation. QEMU FIQ banked-state visibility remains limited as described above.

Recommended ARM32-7 scope: a bounded A32 short-descriptor stage-1 translation subset with section and small-page mappings, access permission and execute-never checks, deterministic translation-maintenance behavior, fault-state qualification and GXAR v6 migration. Keep caches and Linux boot out of that phase.
