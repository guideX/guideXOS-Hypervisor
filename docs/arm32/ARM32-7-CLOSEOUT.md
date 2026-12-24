# ARM32-7 short-descriptor translation foundation

**ARM32_MMU_TRANSLATION_ACCEPTED_WITH_BASELINE_EXCEPTION**

ARM32-7 is accepted for the documented section-only profile. The production
VM, focused Debug and Release suites, GXAR migration, and independent QEMU
workload passed. The inherited IA-64 NaT assertion and nine isolated
downstream failures remain identical to the authenticated baseline.

Started on branch `ARM32` at
`a41c48f3fe36eedad60e89af594e86f04cbffd97` with a clean worktree, four local
commits ahead of `origin/ARM32`. The implementation and test commit is
`bcd3652474f42281ff8c510014715abfb1ede80f`. The machine-readable records are
the [reference evidence](ARM32-7-reference-evidence.json) and
[authenticated downstream comparison](ARM32-7-shared-comparison.json).

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A | PASS | Repository identity, branch and starting HEAD were verified. ARM32-1 through ARM32-6 behavior and historical evidence remain in place; shared `.phase` is unchanged. |
| B | PASS | DDI 0406C.d short-descriptor formats, TTBR selection, permission/domain checks and FSR reporting are recorded in the [architecture profile](ARCHITECTURE_PROFILE.md) and evidence JSON. The selected implementation and Cortex-A15 QEMU differences are explicit. |
| C | PASS | SCTLR.M, TTBR0, TTBR1, TTBCR and DACR have deterministic reset, privilege, alignment and supported-value rules. Unsupported settings fail atomically. Translation never falls back after M is set. |
| D | PASS | Fault (`00`) and section (`10`) descriptors are implemented. Coarse tables (`01`) are recognized and rejected as an emulator unsupported case. With PXN outside this profile, `11` is reserved and generates the architectural level-one Translation fault. |
| E | PASS | Instruction fetch, table walk and data access use the production translation path. Non-identity mappings, widths, alignment, physical backing and failed-access writeback were qualified. |
| F | PASS | Client AP, privilege, XN and DACR no-access/Client/Manager behavior passed focused tests and guest workloads. |
| G | PASS | Translation, Domain, Permission, alignment, walk external-abort and final external-abort classes are distinguished. Data and prefetch abort entry, fault registers, vector dispatch and return are covered. |
| H | PASS | There is no TLB. The focused test changes a live descriptor and observes the new PA on the next access without TLBI. The guest workload executes TLBIALL and DSB/DMB/ISB sequences; no cache or inter-processor effect is claimed. |
| I | PASS | GXAR v6 is 224 bytes. Versions 1–5 migrate with zero translation state. Truncation, invalid controls, transactional restore and deterministic VM continuation at disabled, enabled, translated-success, fault and handler boundaries passed. |
| J | PASS | QEMU 11.0.0 executed the independently assembled fixture on `-M none -cpu cortex-a15 -m 64M` with its real ARM MMU. It completed in 59 single-stepped instructions and matched the production signature, mappings, physical bytes and fault log. |
| K | PASS | Guest-configured production VM workloads ran at `0x1000` and `0x2000`, included the MMU-disabled control, programmed CP15 and table memory in guest code, and reached deterministic completion. Snapshot-restored continuations matched state and memory. |
| L | AUTHENTICATED BASELINE EXCEPTION | Both Debug and Release passed all seven ARM32 suites with 7,674 checks. Each selected 12-test CTest slice passed 11 tests; the sole failure is the authenticated IA-64 NaT assertion. Both downstream comparisons passed 83/92 with zero differences from the authenticated baseline. |
| M | PASS | Implementation, fixture, tests, evidence and closeout are committed locally. `.phase-arm32` advances only after the acceptance results above; shared `.phase` is untouched. The normal SSH push returned `Permission denied (publickey)` with the existing remote and authentication configuration. |

## Selected architecture profile

This is an A32 PL1/PL0 stage-1 VMSAv7 short-descriptor subset with
`TTBCR.N=0`. It is not complete VMSAv7 support. The selected implementation
supports a 16 KiB aligned TTBR0 base and walks 4096 first-level entries using
`VA[31:20]`. TTBR1 is stored and readable/writable but is not selected while
N is fixed at zero. TTBR walk attributes are not modeled; non-base low bits
are rejected.

SCTLR.M resets to zero. With M clear, memory access remains the ARM32-5 flat
backing behavior. With M set, instruction fetches and data accesses must
translate. A missing mapping produces a guest Translation fault; an
unsupported mapping or ordinary backing error stops with an emulator error
and never falls back to VA-as-PA.

The implemented mapping is a 1 MiB section (`[1:0]=10`, bit 18 clear), with
PA `[31:20]` from the descriptor and VA `[19:0]` as the offset. The selected
memory type is Normal outer/inner non-cacheable (`TEX=001, C=0, B=0`).
Shareability and other memory attributes have no modeled effect. AP uses the
VMSAv7 `AP[2:0]` fields with AFE fixed to zero. Client domains apply AP and
XN; Manager domains bypass them. A permitted instruction fetch also requires
read permission.

| Descriptor or access | Result |
| --- | --- |
| `00` first-level fault | Section Translation fault, status 5 |
| `01` coarse page-table descriptor | Emulator unsupported case; no fabricated guest fault |
| `10` section descriptor | Supported 1 MiB mapping, subject to selected attributes and permissions |
| `11` without PXN support | Reserved by DDI 0406C.d; access generates Translation fault, status 5 |
| DACR `00` / `01` / `11` | Domain fault / Client permission checks / Manager permission bypass |
| AP or XN failure | Section Permission fault, status 13 |
| Descriptor-walk external abort | Level-one synchronous external abort, status 12 |
| Final physical external abort | Synchronous external abort, status 8 |

DFSR carries Domain on data domain and permission faults and WnR on data
writes. IFSR contains status only; it has no Domain field. DFAR and IFAR hold
the faulting VA. SCTLR.A alignment checks happen before a walk. The existing
bounded unaligned data behavior remains available when A is clear.

There is no TLB or ASID state. Every access walks the table, so a descriptor
change is visible on the next access. TLBIALL has no cached entry to remove.
The bounded A32 DSB SY, DMB SY, ISB SY and legacy CP15 barrier instructions
complete synchronously in this single-thread model.

The guideXOS subset does not implement PXN. Cortex-A15 supports PXN, so QEMU
can treat first-level `11` as a PXN section. The fixture uses only type-10
sections and does not compare this behavior. Coarse tables, large/small pages,
supersections, PXN, LPAE translation, caches, Security and Virtualization
Extensions, ASIDs, SMP translation effects and Linux boot remain outside the
profile.

## Production VM and independent QEMU results

The checked-in [A32 fixture](../../tests/fixtures/arm32/a32_mmu.S) stores its
section entries through guest instructions, programs TTBR0/TTBR1/TTBCR/DACR
and VBAR through CP15, performs an identity control read before enabling M,
then enables translation and accesses non-identity mappings. Its abort
handler records DFSR and DFAR, returns, and the guest reaches `r11=0x66`.
The production VM passed at placements `0x1000` and `0x2000`; each run
completed in 59 guest instructions. Final registers include `r10=0x6018`,
`r11=0x66`, `r12=0xaabbccdd`, in User mode. Physical words at `0x10020` and
`0x10024` are both `0xaabbccdd`.

QEMU 11.0.0 used `-M none -cpu cortex-a15 -m 64M`, which provides low RAM for
the real MMU table and exception-vector layout. LLVM clang 22.1.8 assembled
the source independently; the script verifies that the output matches the
checked-in binary. The fixture is 4,304 bytes. Source SHA-256 is
`ca8616215d41c67b5b48db9128a7ebcb59767540820e16decbf450cbec25923b`; binary
SHA-256 is
`73e5600aa7c0514f155b351f2399b64531e22c57c723f3747f256256c1b41243`. The
16 KiB guest table at TTBR0 `0x4000` hashes to
`6673167fa69a8d265e87a5900fa62333e1c134a854baa6a65e263c38fc7bfd36`.

The QEMU abort log and production VM log agree:

| Access | Status and address |
| --- | --- |
| User write to read-only section | DFSR `0x80d`, DFAR `0x00310024` |
| User access through no-access Domain 1 | DFSR `0x19`, DFAR `0x00400020` |
| User access to an unmapped section | DFSR `0x5`, DFAR `0x00500020` |

The complete QEMU command template, disassembly, source/binary hashes, table
hash, initial state and all 59 instruction boundaries are in the
[reference evidence](ARM32-7-reference-evidence.json). Re-run it with:

```powershell
python tools/arm32_mmu_qemu_reference.py --machine none --output build-arm32-7-debug/arm32-7-qemu-mmu.json
```

## Snapshot and regression qualification

GXAR v6 has the v5 state through offset 207 and appends TTBR0 at 208, TTBR1
at 212, TTBCR at 216 and DACR at 220. The total is 224 bytes with a 216-byte
payload. Versions 1–5 remain accepted and initialize all four translation
registers to zero. Tests reject malformed or truncated data without changing
the current state. Production replay compares both CPU state and memory after
the disabled start, MMU enable, successful translation, Permission and Domain
faults, and an Abort-handler boundary.

| ARM32 focused suite | Debug | Release |
| --- | ---: | ---: |
| Foundation | 515 | 515 |
| Banked state | 4,425 | 4,425 |
| Exceptions | 578 | 578 |
| System control and migration | 1,472 | 1,472 |
| Memory and faults | 392 | 392 |
| IRQ/FIQ | 121 | 121 |
| MMU translation | 171 | 171 |
| **Total** | **7,674** | **7,674** |
| ARM32 CTest suites | 7/7 | 7/7 |

Both selected Debug and Release CTest slices contained 12 tests, with 11
passing and one failing. `ISAPluginTests` fails at
`tests/test_isa_plugin.cpp:1551` on
`GetGRNaTPhysical(NUM_GENERAL_REGISTERS)`. This is the inherited IA-64 NaT
assertion. The separate downstream comparison against
`eaef27157d3244ec5b68a5041b0c52f2abadc9de` independently ran 92 subtests per
configuration: 83 pass, nine fail, zero differences and zero missing tests.
The nine failures match the authenticated baseline. No tests were skipped in
the selected CTest slices. The broader CTest suite was not run.

The pre-existing historical references remain 21/88/31/41 QEMU steps, 12 BIC
steps, and 38/40 direct memory-fixture matches with two documented
unaligned-access adjustments. No unrelated architecture was changed.

The selected shared targets emitted existing warnings for unused
parameters/functions, `NOMINMAX` redefinition, ignored MSVC `#pragma comment`,
member initialization order and a GCC/libstdc++ `stringop-overread`
diagnostic. No ARM32-specific compile warning was emitted.

## Git closure

Implementation commit:
`bcd3652474f42281ff8c510014715abfb1ede80f`. The implementation, tests and
fixture are committed separately from this evidence/marker closeout. The
normal SSH push was attempted with the existing `origin` remote; GitHub
returned `Permission denied (publickey)`. The remote URL and credential
configuration were not changed. The branch remains local and ahead of
`origin/ARM32`.

## Remaining limits and ARM32-8 direction

This phase validates the selected translation foundation only. It does not
claim page-granular mappings, device attributes, cache coherence, a TLB, PXN,
LPAE, SMP effects or Linux compatibility. TTBR1 is not selected and is kept
only as state for the documented N=0 profile.

Recommended ARM32-8 scope: add coarse second-level tables and 4 KiB small
pages, with a separately specified attribute and permission contract. Keep
large pages, cache maintenance, multicore/TLB behavior and operating-system
boot outside that scope until each has an independent reference workload.
