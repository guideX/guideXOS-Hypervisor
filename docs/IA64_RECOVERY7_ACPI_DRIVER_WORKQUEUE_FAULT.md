# IA64 RECOVERY7 — Predicate Nullification, Workqueue Oops, and ACPI Registration

**Date:** 2026-12-15

**Branch:** `IA64`

**Primary outcome:** **A — first emulator failure corrected and authentic Linux passes the formerly failing devtmpfs path.**

**Also established:** the earlier Oops is downstream of that emulator defect; the later ACPI failure is independent and remains. The machine-level `driver_register` guard is proven, with a source/binary field-offset reconciliation still open. Outcome F is not reached.

## Result

The first incorrect transition was a nullified IA-64 `.unc` compare in Linux's `__strncpy_from_user` loop. The instruction runner used a per-group predicate snapshot and skipped a false-predicate non-branch instruction outright. For `.unc` compares, that omitted architectural predicate-output clearing. A stale `p8=1` therefore survived after the NUL byte, and Linux's following branch looped past the end of the mount target.

The resulting bad string made `sys_mount("devtmpfs", "/", ...)` return `-ENAMETOOLONG` (`-36`). During `kdevtmpfsd` task exit, namespace cleanup called `__put_net()` before `net_ns_init` had initialized the static `netns_wq`; `queue_work_on()` passed `wq=NULL` and Linux correctly delivered a guest page fault at `__queue_work+0x1`. Thus the NULL workqueue was legitimate pre-initialization state, while the earlier string-copy predicate was the first emulator defect that caused the premature cleanup.

The narrow correction routes skipped non-branch instructions through the existing architectural nullification effects in `InstructionEx`. The red regression failed with stale `p8`; the fixed assertion-enabled suite passed. Two independent 65-million-step restores from the accepted checkpoint now print `devtmpfs: initialized`, execute `net_ns_init` successfully, and do not reproduce the old `kdevtmpfsd` Oops. Both then reach the same later Linux BUG at `driver_register+0x70`.

The later ACPI path is separate. The recovered R29 ACPI table chain and FACS are present, but the FADT still advertises zero PM1a event, PM1a control, and PM timer registers. The guest's printk ring reports those fields as required, rejects register width zero with `AE_SUPPORT`, and says it cannot start the ACPI interpreter. `acpi_init` returns `-ENODEV` before it calls `acpi_scan_init`; consequently `bus_register(&acpi_bus_type)` never runs. A later `acpi_pci_root_init` registers its driver against that uninitialized bus and hits the authentic Linux BUG path. This sequence still occurs after the workqueue Oops is eliminated.

No kernel, checkpoint, firmware table, `.phase`, or unrelated architecture was changed. No userspace boot or Phase 9 completion is claimed.

## 1. Repository and accepted-baseline preflight

| Item | Verified state |
|---|---|
| Repository / branch | `D:\dev\guideXOSHypervisor_IA64`, `IA64` |
| Starting HEAD | `7e1c8fd8319107ecf32a8b3243518b3f4f9f1195` (expected RECOVERY6 closeout) |
| Starting worktree | Tracked clean; no nonignored untracked files; existing external and ignored artifacts preserved |
| Starting `.phase` | `project=guideXOS_Hypervisor`; `last_completed=IA64-POST-MADT-8`; `next_expected=IA64-POST-MADT-9` |
| Live GitHub `IA64` before R7 commits | `7533d6de00a28fbd5624e01cda1d530f3def6e29`; independently read from the GitHub API, not inferred from the tracking ref |
| Local tracking ref | `origin/IA64` at the same `7533d6de00a28fbd5624e01cda1d530f3def6e29` |
| RECOVERY6 commits in starting HEAD | implementation `e80a1e58ebf3e2d0021ecd40cf3407ac6b9e813a`; closeout/report `7e1c8fd8319107ecf32a8b3243518b3f4f9f1195` |
| RECOVERY6 verification | 111 files / 2,218,990,762 bytes; manifest SHA-256 `e03f4df9161caead58a001d97d535e1d83fda973549ce8f567987807859f88a9`; prior verification passed |
| RECOVERY5 task-copy evidence | 688 files / 2,868,342,106 bytes; manifest receipt `B4853C92749F5BED1C23F481ADC1477A644F792A4B0C569F98C9258D0A6EBF0B`; eight authentic 0xc70-byte copies remain qualified |

The R4, R5, and R6 reports and manifests were retained. The repository was not reset, rebased, merged, cherry-picked, stashed, cleaned, or pruned. The original ISO remains unavailable; as documented in RECOVERY6, the checkpoint path is supplied only as the required read-only positional disk placeholder. The checkpoint supplies the guest state.

## 2. Guest, checkpoint, and replay identity

The replay restored the accepted RECOVERY4 post-ExitBootServices checkpoint:

- `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4\evidence\ia64-recovery4-authentic-post-ebs-heartbeat.gxcp`
- 574,309,223 bytes; SHA-256 `F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`
- checkpoint cycle 778,197,459; IA-64 checkpoint v1; one vCPU; 512 MiB
- matching `System.map-3.2.0-4-itanium`: 1,595,223 bytes; SHA-256 `A1ED660417EE3F5BF0B3701572280F8169131DE470EC94212FB97F192AB4E144`
- Debian Linux 3.2.78 identity retained from RECOVERY6: `LINUX.gz` SHA-256 `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C`; decompressed kernel ELF `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483`; `INITRD.GZ` `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B`; reconstructed ISO identity `6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E`
- environment: `GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT=1`; strict checkpoint recovery; no guest RAM edits

The assertion-enabled R7 runner was built in the external `build-opt-asserts` Ninja / `RelWithDebInfo` tree with GNU C++ 15.2.0 and `-O2 -g`; the test compile command has no `-DNDEBUG`. Runner `ia64_iso_matrix.exe` SHA-256 is `FAA6B85E24FE307D8B4738026046F6DAF8DAABB1678BF816BD007A8DA1CD5531`; `test_isa_plugin.exe` SHA-256 is `BA706F0B2D6EE701F05B9DDF20F34E6E1A5BDC6838816D6F7E4A23422DC5D9B0`. The replay budget was 65,000,000 post-checkpoint guest steps per process, from cycle 778,197,459 to 843,197,459. Two independent processes were run after the fix. No new checkpoint was created.

## 3. Earlier workqueue Oops and first incorrect transition

### Guest fault timeline

The unpatched bounded replay confirmed this order:

1. `relay_init` was the last accepted initcall before the failure path; its result was zero. `driver_init` and `devtmpfs_init` then ran through kernel-thread setup.
2. `kdevtmpfsd` was Linux task `kdevtmpfs[10]`, task pointer `0xe000000008f28000`. At the last recorded scheduler boundary before the fault window, cycle `0x3185dfa0`, the selected task was the same `kdevtmpfs` task. The captured path does not implicate a missing completion.
3. The false-predicate `.unc` compare in `__strncpy_from_user` first left a stale predicate true. Linux copied past the NUL in the mount target.
4. `sys_mount("devtmpfs", "/", "devtmpfs", MS_SILENT, ...)` returned `-ENAMETOOLONG` (`-36`); `devtmpfsd` entered `do_exit(-36)`.
5. During exit cleanup, `free_nsproxy()` released `init_net` through `__put_net()`, which called `queue_work_on(cpu=0, wq=netns_wq, work=net_cleanup_work)` before the `net_ns_init` initcall.
6. `queue_work_on()` and `__queue_work()` received `wq=NULL`; the guest faulted at `__queue_work+0x1`. Linux delivered the page fault and Oops. Its exit path later entered `do_exit(SIGSEGV)` for the task. The emulator recorded no failed instruction.
7. The guest continued after the Oops, later entered `net_ns_init`, and then progressed through ordinary initcalls to ACPI. The Oops did not prevent the later ACPI initcall from running.

The task and memory evidence is in the retained R6 console excerpt and R7 unpatched event/progress logs. `net_cleanup_work` is the static work item at `0xa000000100c79820`; the queue pointer, not the work item, was null. `netns_wq` is a static BSS global at `0xa000000100cbf6f0`. Its initialization belongs to `net_ns_init`, which had not run at the Oops. No prior nonnull value or corrupting write was observed. In the fixed replay `net_ns_init` returned zero and the terminal sample contains `netns_wq=0xe000000008f32ac0`.

At the original workqueue fault, the authentic Debian bundle at VMA `0xa0000001000bba70` / PA `0x040bba70` was `095041188005E000842020200500C400` (template 9). Slot 1 raw value `0x08082100380` is `ld8 r14=[r33]`; `r33=0`, so the data fault address was zero. Linux's saved state reports `IP=0xa0000001000bba71`, `IFA=0`, `ISR=0x400000000`, `SP=0xe000000008f2fde0`, `PR=0x5981`, and no relevant NaT indication. The task's pre-Oops `do_exit(-36)` and the later page-fault/Oops exit are guest Linux behavior, not an emulator execution failure.

### Earliest mismatch

The first bad architectural transition is earlier than that dereference. In the unpatched R7 progress trace, `__strncpy_from_user` processes `"/\0"` from `0xa00000010095a9b0`:

| Decimal cycle | IP / raw slot | Observed state |
|---:|---|---|
| 830450459 | `0xa0000001003e8e00`, `0x1c0300101c0` | `cmp.eq p7,p6=r8,r0`; `r8=0`, so `p6` becomes false |
| 830450460 | `0xa0000001003e8e10`, `0x1c040a43006` | `.unc` compare, q=`p6=0`; runner skipped the non-branch and left `PR=0x5981`, including stale `p8=1` |
| 830450462 | `0xa0000001003e8e10`, `0x97ffffe008` | `br.cond` tests stale `p8=1` and loops after NUL |

With q false, the `.unc` compare's predicate outputs must be cleared; in particular `p8` must become false, giving mask `0x5881`. The bug was the runner's predicate-snapshot skip bypassing those architectural nullification effects. It was not a bad guest load, memory-translation error, overwritten `netns_wq`, `xchg8` failure, or RSE/NaT corruption. The exact bounded trace and expected/observed state are preserved in `evidence/r7-first-mismatch.txt`.

## 4. Minimal correction and regression

`InstructionEx::ApplyNullification(CPUState&)` now contains the nullification effects already used inside `InstructionEx::Execute`: `.unc` comparison outputs are cleared, and FRCPA/FRSQRTA predicate outputs are cleared. When `IA64ISAPlugin`'s instruction-group snapshot skips a non-branch instruction, it invokes those effects before continuing. `Execute` itself calls the same method for its own false-predicate path. No guest address or Linux-specific behavior was added.

`testIA64NullifiedUnconditionalCompareClearsPredicates` constructs a false-q `.unc` compare followed by a branch on the output predicate. Before the implementation change it failed at `assert(!PR8)` (`tests/test_isa_plugin.cpp:2012`); after the change it passes and the stale-predicate branch does not take. The fixture isolates the predicate-snapshot path using the decoded instruction fields corresponding to the authentic raw slot. The before/after logs are `r7-failing-focused-regression.log` and `r7-fixed-full.log`.

The RECOVERY6 PSR-read and `xchg8` changes were inspected and left unchanged. Their focused tests run in `NewInstructionTests` (`test_new_instructions`), which passed. The raw `mov r47=psr` fixture checks that only PSR bits 36:35 and 31:0 are visible, preventing the restart field from leaking into fresh thread state. The authentic `xchg8 r14=[r38],r43` slot `0x082ca656380` fixture checks the address and value registers, the old 64-bit result, and the stored value. The implementation also clears the destination NaT bit.

Intel specifies an atomic exchange with acquire ordering, natural alignment regardless of PSR.ac, read/write access, and a register NaT consumption fault for NaT operands. The current single-vCPU implementation uses translated read then write and clears the destination NaT; its `XCHG8` case has no explicit alignment or source NaT checks. The selected fixture checks the normal aligned value exchange; it does not independently qualify concurrent atomicity, acquire ordering across vCPUs, unaligned accesses, NaT inputs, or all fault paths. The interrupt, scheduler, and atomic regression gates also passed; none of those unqualified cases was implicated in the observed first mismatch. The R7 suite additionally covers the prior MLX sequencing, restart/memcpy, post-increment memory, RSE, and CFM/PFS regressions.

## 5. ACPI initcall and `driver_register` BUG

### ACPI bus lifecycle

The fixed replay's guest printk ring shows:

- FADT `Pm1aEventBlock`, `Pm1aControlBlock`, and `PmTimerBlock` have zero addresses and lengths.
- ACPICA reports `Unsupported register bit width: 0x0`, then `AE_SUPPORT, Unable to initialize fixed events` and `ACPI: Unable to start the ACPI Interpreter`.
- `acpi_init` entered at `0xa000000100a3d710` (cycle `0x31dd1ead`) and its dynamic initcall returned `-ENODEV` (`r8=0xffffffffffffffed`, cycle `0x31e5d8ad`).
- The matching Linux v3.2 source has `acpi_bus_init()` fail through `acpi_enable_subsystem()` on that path; it returns `-ENODEV`, and `acpi_init()` disables ACPI and returns the observed error before calling `acpi_scan_init()`. The enclosing `acpi_init` return was captured directly; `acpi_bus_init` was not separately return-probed.
- The `acpi_scan_init` probe had no hit. In the matching source, it is called from `acpi_init()` only after `acpi_bus_init()` succeeds, and it contains `bus_register(&acpi_bus_type)`. Therefore `bus_register` was not entered: no private registration allocation, store, successful registration, or cleanup occurred in this replay.

The separately printed `ACPI: bus type pci registered` is the PCI bus, not proof that `acpi_bus_type`'s private registration pointer was initialized.

The `acpi_bus_type` object is at `0xa000000100c6ce30`. Its compiled private field at +0x78 is zero in the terminal sample; the qword at +0x68 is also zero. The observed initialization path never reaches bus registration. An exhaustive write trace was not captured.

### Exact later BUG path

`acpi_pci_root_init` entered at `0xa000000100a3f3d0` (cycle `0x31e61900`). It calls `driver_register` at `0xa000000100580ea0` (entry cycle `0x31e61918`) with `drv=0xa000000100c6d300`; `drv+0x08` contains `0xa000000100c6ce30`, the `acpi_bus_type` address. The compiled guard site is `driver_register+0x70`, IP `0xa000000100580f10`, observed at cycle `0x31e68996`. Guest printk identifies `/drivers/base/driver.c:227`, where matching v3.2 source says `BUG_ON(!drv->bus->p)`.

The raw guard sequence qualified in RECOVERY7 loads the qword at `drv->bus+120` (`+0x78`), compares it with zero, and branches around the BUG only when it is nonzero. The sampled qword is zero; the guard falls through to the authentic `break.m 0`. Linux correctly handles the guest BUG and panics with `Attempted to kill init!`; the emulator reports zero failed steps.

**Compiled field provenance:** fresh disassembly of the authenticated kernel shows `__bus_register` at `0xa00000010057e440` computing `r10 = r32 + 120` at `0xa00000010057e480`, then storing the allocated pointer from `r8` through `r10` at `0xa00000010057e4d0`. The preceding call resolves to `kmem_cache_alloc` at `0xa0000001001dc270`. The code also stores the bus backpointer in the allocation. The driver guard loads the bus from `drv+8`, then loads and tests `bus+120` at `0xa000000100580eb0`–`0xa000000100580ed0`. This identifies the compiled private-pointer field at +0x78. The upstream v3.2.78 header places `p` at +0x68, so its layout cannot be applied directly to this Debian binary. The precise source-build layout difference remains unverified.

The second fixed replay's raw printk excerpt is preserved as `evidence/r7-confirmation-printk-excerpt.txt`; driver and bus memory samples are `r7-confirmation-acpi-root-driver.bin` and `r7-confirmation-acpi-bus.bin`.

## 6. Causality and R28–R30 comparison

The workqueue Oops did **not** cause the later ACPI BUG. After the `.unc` correction, both independent 65M restores print `devtmpfs: initialized`, run `net_ns_init` to return zero, and contain no `devtmpfs: unable to create ... -36`, NULL Oops, or early `do_exit(-36)`. Both still fail later at the same `driver_register+0x70` address and same Linux source BUG line. No shared damaged bus memory, uncompleted ACPI dependency, or task ownership link was found.

The recovered R29/R30 table work is present, not reversed. R28's missing-FADT/FACS/DSDT failure family involved a null FACS descriptor and `AE_NO_MEMORY`. The R7 runtime chain contains FADT and DSDT, and a 64-byte FACS at `0x1fdb4000` with the previously verified digest. R7's distinct ACPI blocker is the absent fixed PM-register model: the generated FADT leaves those addresses/lengths zero, and the guest explicitly rejects them during fixed-event initialization. The generator source in `src/vm/IA64AcpiFirmware.cpp` documents that this model has no fixed PM blocks, SCI, or SMI. Thus the recovered firmware contributes to the later ACPI interpreter failure, but not to the earlier workqueue Oops. No table was changed in RECOVERY7.

R6's terminal printk reported `AE_BAD_ADDRESS`; the corrected R7 guest ring reports `AE_SUPPORT` due register width zero. This is a more specific current observation and should guide the next ACPI repair; it does not make the FACS invalid. Runtime table identities and the corrected root-page digest are in `evidence/r7-runtime-fadt-facs-verification.txt`.

## 7. Fixed authentic continuation and initcall results

The two post-fix independent processes restored the same checkpoint and ran the same bounded 65M budget. They recorded matching event histories and the same terminal milestones. In both, the prior `strncpy_from_user` / devtmpfs path succeeds, the early workqueue Oops does not recur, and the later ACPI BUG remains. The guest printk ring, rather than EFI console telemetry, proves Linux's messages. The fixed replay event summary is in `evidence/r7-fixed-milestone-timeline.txt`.

The six pre-SMP initcalls each returned zero: `migration_init`, `spawn_ksoftirqd`, `init_workqueues`, `cpu_stop_init`, `rcu_scheduler_really_started`, and `relay_init`. Across the replay, including those six, the fixed run recorded 59 dynamic `do_one_initcall` returns: 57 zero results and two `-ENODEV` results. `net_ns_init` entered and returned zero; `default_bdi_init` entered at `0x31c73893` and its descriptor returned zero at `0x31cf74f3`; `acpi_init` returned `-ENODEV` at `0x31e5d8ad`. The other `-ENODEV` descriptor (`0xa0000001009f80c0`) resolves to `dmi_id_init` at `0xa000000100a4f510` by reading its function entry from the authenticated kernel segment and matching System.map. `acpi_pci_root_init` reached the BUG and did not return.

At the 65M endpoint the host runner reported `RUNNING` / `panic=no` for its host-side state, while its guest panic detector had seen Linux's `Attempted to kill init!`. Timer telemetry recorded 80 compare events, 80 interrupt entries, and 81 returns; no pending interrupt remained in the capture. The highest guest milestone is the `acpi_pci_root_init` driver registration BUG. `init_post`, userspace entry, and a new checkpoint were not observed. The accepted RECOVERY5 eight-copy task-integrity qualification remains valid; R7 did not naturally interrupt a task copy, so interrupted-copy qualification remains open.

The two fixed event files have the same SHA-256, `97E344193DD53013E55E6A3511503D697BCF977B7BF24A4C61F90DE7EC33D5F7`. This comparison applies to these two single-vCPU restores, not to runs with different scheduling histories.

To reproduce the fixed event and memory captures, use a fresh output prefix:

```powershell
$root = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY7'
$cp = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4\evidence\ia64-recovery4-authentic-post-ebs-heartbeat.gxcp'
$runner = Join-Path $root 'build-opt-asserts\bin\ia64_iso_matrix.exe'
$identity = 'R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B'
$env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT = '1'
$header = Get-Content (Join-Path $root 'evidence\r7-fixed-65m.events.txt') -TotalCount 2 | Select-Object -Last 1
$ips = ($header -replace '^# probe_ips=', '').TrimEnd(',').Split(',')
$probeArgs = @(foreach ($ip in $ips) { '--probe-ip-all'; $ip })
$out = Join-Path $root ('repro-' + [guid]::NewGuid().ToString('N'))
$replayArgs = @($cp, '--memory-mib', '512', '--checkpoint-read', $cp,
  '--guest-identity', $identity, '--post-checkpoint-cycles', '65000000',
  '--progress-log', "${out}.progress.txt", '--probe-event-log', "${out}.events.txt") + $probeArgs + @(
  '--dump-memory-range', '0x04cfa870', '0x20000', "${out}.printk.bin",
  '--dump-memory-range', '0x04c6ce30', '0x100', "${out}.bus.bin",
  '--dump-memory-range', '0x04c6d300', '0x100', "${out}.driver.bin",
  '--dump-memory-range', '0x04cbf6f0', '0x8', "${out}.netns-wq.bin")
& $runner @replayArgs
```

## 8. Regression matrix and limits

All runs below used the assertion-enabled R7 build. **16 selected invocations passed; 0 failed; 0 skipped within the selected matrix.**

| Run | Result |
|---|---|
| Full `test_isa_plugin` (including the new `.unc`, restart/memcpy, MLX, atomic and instruction regressions) | PASS |
| `test_ia64_interrupt_controller` | PASS |
| `test_ia64_processor_interrupt_block` | PASS |
| `test_ia64_single_cpu_context_switch` | PASS |
| Selected CTest: `BasicTests`, `NewInstructionTests` (RECOVERY6 PSR and `xchg8`), `IA64XUnitDecodeTests`, `EfiMemoryMapTests`, `IA64AcpiFirmwareTests`, `IA64SalTests`, `VMCheckpointTests`, `IA64CheckpointContextContinuationTests`, `IA64RSEFaultRestartTests`, `IA64CallFrameReturnTests`, `IA64InterruptRestartTests`, `IA64AutomaticRSEPressureTests` | 12/12 PASS |
| `git diff --check` | PASS |

This is not a full CTest claim. `test_bootstrap`, `test_debugger`, and `test_elf_validation` were not run in R7; their known MinGW linker limitations remain separately documented. The unregistered `tests/test_scheduler_stepping.cpp` was also not run. No interrupted authentic task copy occurred in the bounded guest replay.

## 9. Evidence, commits, and closeout state

The original R4 checkpoint is unchanged. Raw traces, RAM captures, runner logs, and test outputs remain outside Git under `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY7\evidence`. The SHA-256 manifest is `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY7\IA64_RECOVERY7_SHA256SUMS.txt`; it covers 82 evidence files totaling 167,393,370 bytes, SHA-256 `019554f94afd27685db37184ffbe855e43d307ec5a73580503547796332f107d`. All 82 entries rehashed successfully. The adjacent `.sha256` receipt records the same count, byte total, and digest. R6's manifest was left intact.

Starting `.phase` was:

```text
project=guideXOS_Hypervisor
last_completed=IA64-POST-MADT-8
next_expected=IA64-POST-MADT-9
```

It remains unchanged. The production fix and focused regression are committed locally as `d4d9b9173ef9b0429dc5727a682528edcb43ea56`. The report is committed as the final RECOVERY7 closeout commit (its SHA is in the closeout response because a commit cannot embed its own hash). Ending branch remains `IA64`; after the report commit it is four commits ahead of the live `IA64` branch at `7533d6de00a28fbd5624e01cda1d530f3def6e29`, zero behind. No push was made. Final tracked and nonignored-untracked state is clean; existing ignored builds and external evidence are preserved.

## 10. Required answers

1. **What was the exact first NULL workqueue-related fault?** Linux task `kdevtmpfs[10]` (`0xe000000008f28000`) faulted at `__queue_work+0x1`, executing `ld8 r14=[r33]` with `r33=0`; `IFA=0`, `ISR=0x400000000`. `queue_work_on()` had CPU 0, `wq=NULL`, and the valid static `net_cleanup_work` pointer.
2. **Which guest pointer or architectural value first became incorrect?** The first wrong value was stale predicate `p8=1` after a false-q `.unc` compare in `__strncpy_from_user`; expected p8=0. The later `netns_wq=NULL` was legitimate before its initcall, not corrupted.
3. **Was the early Oops causally related to the later ACPI BUG?** No. The correction removes the failed mount/exit/Oops path; two fixed replays still reach the same ACPI BUG.
4. **What exact `driver_register` invariant failed?** The binary guard reads `*(u64 *)(drv->bus+0x78)` and requires it nonzero; it was zero, so the guard reached `break.m 0`. Matching source line 227 intends `BUG_ON(!drv->bus->p)`. The compiled `__bus_register` store confirms the private field at +0x78. The upstream header differs at +0x68.
5. **Was the ACPI bus registered successfully?** No. `acpi_scan_init` / `bus_register(&acpi_bus_type)` was not entered.
6. **If its private pointer was NULL, was it never initialized, cleared by an error path, or corrupted?** The compiled `acpi_bus_type.p` at +0x78 was zero. ACPI setup failed before `acpi_scan_init`, so the observed path never initialized it. No bus-registration cleanup or corruption was observed.
7. **Did recovered R29 firmware contribute to either failure?** It did not cause the workqueue Oops. It did contribute to the separate ACPI initialization failure: the valid table chain has zero PM fixed-register addresses/lengths, and ACPICA rejects them with `AE_SUPPORT`.
8. **Were the RECOVERY6 PSR read and `xchg8` corrections requalified?** Their normal-path regressions passed in `NewInstructionTests` within the selected assertion-enabled matrix. The single-vCPU fixture does not qualify all alignment, NaT, fault, or concurrent ordering cases.
9. **Was a new emulator defect independently proven?** Yes. The snapshot skip omitted `.unc` predicate-output clearing. The authentic failing slot, stale p8 state, architecture-defined expected state, and red/green regression agree.
10. **Did a justified correction allow the authentic guest to pass either failure?** It passed the earlier mount/devtmpfs operation: printk says `devtmpfs: initialized`; `net_ns_init` returns zero; the old Oops does not recur. It did not pass the later ACPI BUG.
11. **Which initcalls actually returned?** All six named pre-SMP calls returned 0. Across 59 dynamic returns, 57 returned 0 and two returned `-ENODEV`; these include `net_ns_init` 0, `default_bdi_init` 0, and `acpi_init` -19. The second -19 is `dmi_id_init`. `acpi_pci_root_init` did not return before the BUG.
12. **Was `default_bdi_init` reached and completed?** Yes; entry at `0x31c73893`, return value 0 at `0x31cf74f3`.
13. **Was ACPI initialization completed?** No. Fixed-event setup failed with `AE_SUPPORT`; `acpi_init` returned `-ENODEV`; `acpi_scan_init` and ACPI bus registration did not run.
14. **Did the guest reach userspace?** No. It panicked during the PID 1 ACPI PCI-root driver registration path; `init_post` was not observed.
15. **What is the smallest next step toward completing Phase 9?** Reconcile the FADT with modeled IA-64 fixed PM hardware so ACPICA can initialize fixed events, then restore the same checkpoint and prove `acpi_scan_init`/`bus_register` lifecycle. In that run, capture the compiled bus guard field alongside the exact Debian build headers to resolve +0x78 versus `struct bus_type.p` at +0x68. Do not force a bus pointer or skip the BUG.

## RECOVERY8 scope

Model and advertise a coherent ACPI fixed-event/timer register set (or define a standards-consistent reduced-hardware profile supported by this Linux guest), then replay the unchanged authenticated checkpoint. Instrument the actual bus private-pointer allocation/store and the compiled `driver_register` guard so the +120 field offset is reconciled with the matching build. Keep kernel, checkpoint, and guest state unmodified. Once ACPI bus registration returns, continue with scheduler/task-copy qualification and userspace milestones; Phase 9 stays open until its established acceptance checks pass.

## References

- [Linux v3.2 `strncpy_from_user.S`](https://github.com/torvalds/linux/blob/v3.2/arch/ia64/lib/strncpy_from_user.S)
- [Linux v3.2 `drivers/base/driver.c`](https://github.com/torvalds/linux/blob/v3.2/drivers/base/driver.c)
- [Linux v3.2 ACPI scan path](https://github.com/torvalds/linux/blob/v3.2/drivers/acpi/scan.c)
- [ACPI Specification 3.0a](https://uefi.org/sites/default/files/resources/ACPI_3_Errata_B.pdf)
- [Intel Itanium Architecture Software Developer's Manual, Volume 3](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-vol-3-manual.pdf)

## 11. Independent closeout verification

The checkout already contained the RECOVERY7 implementation and report at
`c636daa0ca75553df381589bfad6ea3c45782467` when this verification began.
The expected RECOVERY6 commit `7e1c8fd8319107ecf32a8b3243518b3f4f9f1195`
and implementation `e80a1e58ebf3e2d0021ecd40cf3407ac6b9e813a` are ancestors.
The existing fix is `d4d9b9173ef9b0429dc5727a682528edcb43ea56`.
The live GitHub branch was independently read at
`7533d6de00a28fbd5624e01cda1d530f3def6e29`, matching the local tracking
ref. At verification start the checkout was four commits ahead and zero
behind, with a clean worktree. No push was made.

The R5, R6 and R7 manifests were rehashed in full with zero mismatches,
respectively 688 files / 2,868,342,106 bytes, 111 files / 2,218,990,762
bytes, and 82 files / 167,393,370 bytes. The R4 checkpoint, matching
System.map and R7 runner and ISA-test executable hashes were rechecked.
The standalone ISO and compressed payloads were not rehashed in this
verification. Their accepted identities come from the checkpoint and prior
qualification records.

Two fresh strict restores ran 65,000,000 steps each with one vCPU and
512 MiB. Both detected the guest panic and produced event logs with SHA-256
`97E344193DD53013E55E6A3511503D697BCF977B7BF24A4C61F90DE7EC33D5F7`,
identical to the original fixed replays. Each logged 59 dynamic initcall
returns. The corrected replay example uses `--probe-ip-all` to populate
the event-log probe list. The initial verification attempt used
`--probe-ip`, which produced console probes but omitted the event probes;
its second run was stopped. The two successful runs used the corrected flags.

The assertion-enabled validation was rerun with 16 passing invocations,
zero failures and zero skips in the selected matrix. The three historical
linker targets remain unrun. No production code changed during this
verification. The source-layout difference described above remains open.

The supplementary manifest `IA64_RECOVERY7_SUPPLEMENT_SHA256SUMS.txt`
under the external RECOVERY7 directory covers 41 new verification files,
including the disassemblies, test logs and replay outputs. All entries
were rehashed successfully. Manifest SHA-256
`8FABD91853A87798CDB69BEA1659FFCCD4598F014A13558AE90AFFC550C6D4DD`.
The original RECOVERY6 and RECOVERY7 manifests remain unchanged.
