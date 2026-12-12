# IA64 RECOVERY5 — Linux Scheduler and Task-Copy Qualification

**Outcome A — authentic task-copy integrity qualified.** This run also re-established the RECOVERY4 scheduler milestone: authentic `rest_init`, `kernel_init`, `kthreadd`, and native IA-64 task switches executed. Eight genuine 0xc70-byte task-structure copies matched their source bytes exactly, including two copies with the historical `mempolicy`/`pref_node_fork` pattern. The copies were not interrupted, so the authentic Linux run does not qualify the original interrupt-restart condition. No new emulator defect was established, and no production CPU fix was made.

## 1. Repository and phase state

- Repository: `D:\dev\guideXOSHypervisor_IA64`; branch `IA64`.
- Starting HEAD: `753d4af868489248b01ee822c2c88c7b46b633ff` (RECOVERY4 closeout).
- Validation source commit: `d07f2cec4e0a2474e01e7fd3546e181bb7f6afaf` (`IA64 recovery5: add bounded Linux continuation probes`). This is the validation end HEAD; it changes only the runner diagnostics in `tools/ia64_iso_matrix.cpp`.
- At start, the tracked worktree was clean and `IA64` matched `origin/IA64` (0 behind / 0 ahead). RECOVERY5 closeout adds this report as a separate local commit; the final closeout HEAD is the report commit at the tip of `IA64`.
- `.phase` is unchanged: `project=guideXOS_Hypervisor`, `last_completed=IA64-POST-MADT-8`, `next_expected=IA64-POST-MADT-9`.
- No history was rewritten and nothing was pushed. The final closeout is expected to leave the branch two commits ahead and zero behind its upstream.
- No pre-existing RECOVERY5 work was present. The existing RECOVERY2, RECOVERY3, RECOVERY4, R27–R30, R31, and R32 materials requested for preflight were reviewed. RECOVERY3's 54-entry manifest and RECOVERY4's 53-entry manifest verified without mismatches. The recovered kernel, guest payloads, System.map, and R4 checkpoint matched their accepted hashes.

## 2. Guest, firmware, and checkpoint identity

The immutable input was the RECOVERY4 post-`ExitBootServices` checkpoint:

`E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4\evidence\ia64-recovery4-authentic-post-ebs-heartbeat.gxcp`

Its recorded size is **574,309,223 bytes**, SHA-256 **`F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`**. The checkpoint manifest records format version 1, architecture IA-64, kind `after-ExitBootServices-kernel-handoff`, build identity `guideXOS-Hypervisor/IA64-checkpoint-v1`, checkpoint cycle `778197459`, ITC `0x2e6259d3`, raw/canonical IP `0x1fd55490`, slot 0, and the preceding caller at `0x1fd55480`, slot 2. It contains one vCPU and 512 MiB of guest RAM. The historical R29 file was not located; this is the newly generated RECOVERY4 artifact whose size and digest match the recorded historical identity, not a claim that the original file was recovered.

RECOVERY4 created this checkpoint during the accepted authentic cold EFI run, using the recovered ISO, one vCPU, 512 MiB, Enter at 300,000 guest cycles, a 1,000,000,000-step handoff bound, and the recorded ELILO compatibility environment. The R4 runner SHA-256 was `7117EAABA342B42184F8173E7A2073E2F9EF41727853864A65DC61FB48580DBF`; its build identity records baseline commit `d9f8904a2e9a297e5309b314b045b216fe5fc402` plus the RECOVERY4 working-tree MLX sequencing correction and runner changes. RECOVERY5 restored that artifact using the runner identified in §4, built from validation HEAD `753d4af868489248b01ee822c2c88c7b46b633ff` plus the read-only diagnostic instrumentation.

The accepted guest identity is:

`R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B`

Additional matching identities recorded in RECOVERY4:

| Artifact | Size | SHA-256 |
|---|---:|---|
| Debian 7.11.0 IA-64 DVD-1 ISO | 4,695,296,000 | `6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E` |
| EFI loader | 378,664 | `D1AE6A8433971EC191B86D40371CDD1CD27E4EB360B5B487089593FC394245DA` |
| Compressed `/linux` | 4,530,130 | `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` |
| Decompressed kernel | 13,035,024 | `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483` |
| `/initrd.gz` | 9,077,124 | `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B` |
| `System.map-3.2.0-4-itanium` | 1,595,223 | `A1ED660417EE3F5BF0B3701572280F8169131DE470EC94212FB97F192AB4E144` |

The accepted firmware memory identity includes the SAL table at `0x1fdb2000`; RECOVERY3's ACPI pages at `0x1fdb3000` (8,192 bytes, SHA-256 `4B5F0705C678CD612A3238D2F4350D2650ACAB0FC2A4BC5C2F031571EC1C5251`); and FACS at `0x1fdb4000` (64 bytes, SHA-256 `44341977E5B1AE7E1EE5BE50D27B4881A24DAB6C04801B34945C3E241C68CB9`). The checkpoint's restored EFI summary retains aggregate counts including 699 `File.Read`, one `GetMemoryMap`, one `ExitBootServices`, and 13,609,979 total file bytes read. Those are aggregate counters; no per-file read attribution is inferred.

## 3. Independent restore reproducibility

Two separate runner processes restored the same read-only checkpoint and each attempted 2,000,000 steps with zero failed steps. Their initial CPU probes, event logs, and full 512 MiB initial RAM dumps agree.

| Initial state | Restore A | Restore B |
|---|---|---|
| Raw IP / slot | `0x1fd55490` / 0 | same |
| ITC | `0x2e6259d3` | same |
| CFM / PFS | `0xfa4` / `0xfa4` | same |
| PSR | `0x100000000000` | same |
| RSC, BSP, BSPSTORE | `0`, `0x20`, `0x20` | same |
| RNAT / AR.UNAT | `0` / `0` | same |
| TPR, ITM, ITV, IRR0–IRR3 | all zero | same |
| Pending interrupt / in-service vector | none / `0xf` | same |
| Full initial RAM | 536,870,912 bytes; SHA-256 `11551ADD9FE2CCC6680CB3CEE3B5C7873C0FDEE1CE6B79C1BC2C1C714F0067B7` | same |
| Initial event-log SHA-256 | `22C2520ED48396E1EB240F8A3EB24D175F7DDF588AEE858AE4D1A695CE8F27BA` | same |

Both baseline replays reached the same 2,000,000-step endpoint: raw IP `0x4a21d60`, canonical VMA `0xa000000100a21d60`, with 10,974 unique instruction addresses, 3,690 unique bundles, zero failed steps, `RUNNING`, and no panic. Reproducibility was deterministic in this configuration. The required RECOVERY4 EFI compatibility environment was set to `GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT=1`; no guest state was forced.

## 4. Runner changes and probe identity

Only `tools/ia64_iso_matrix.cpp` changed. The additions are read-only runner diagnostics:

- `--dump-initial-ram` saves all RAM immediately after restore and before stepping.
- Expanded symbol probes record architectural state, timer/interrupt state, branch registers, NaT summary, and current task.
- `--capture-task-copy` snapshots source and destination bytes around guest `memcpy`, compares source-at-entry to destination-at-return, and records the first differing destination store if one occurs.
- During an active copy capture, interrupt entry/return telemetry records pre/post IP, slot, PSR.RI, IIP, IPSR, IFS, CFM/PFS, RSE, RNAT, and UNAT.

No CPU semantics, guest bytes, scheduler state, or Linux code were changed. The R5 runner is 46,627,074 bytes, SHA-256 `5A67AB37D174EF63E7DB790BF2B02E63C2EFEF45FF6A1CC625549FA55E6BF773`. It was built in `build-opt-asserts` with GNU C++ 15.2.0, Ninja, CMake `RelWithDebInfo`, `-O2 -g -std=c++20`, and no `-DNDEBUG`; assertions were enabled. Full identity is in the external `evidence\runner-build-identity.txt`.

The recovered System.map resolves the guest probes as follows:

| Symbol | Canonical VMA |
|---|---:|
| `start_kernel` | `0xa000000100a00920` |
| `rest_init` | `0xa0000001007f8310` |
| `kernel_thread` | `0xa000000100013240` |
| `copy_process` | `0xa000000100084fb0` |
| `arch_dup_task_struct` | `0xa000000100083df0` |
| `memcpy` | `0xa00000010040d540` |
| `kernel_init` | `0xa000000100a01220` |
| `kthreadd` | `0xa0000001000c7cb0` |
| `__mpol_dup` | `0xa0000001001ce6b0` |
| `default_bdi_init` | `0xa000000100a1f5d0` |
| `ia64_native_switch_to` | `0xa00000010000b380` |

The task-copy `memcpy` return address was `0xa000000100083e20`, within `arch_dup_task_struct` and before the next mapped function, `mm_alloc` at `0xa000000100083e40`. The `dup_task_struct` wrapper is static and has no separate System.map symbol; runtime entries at `copy_process`, the mapped `arch_dup_task_struct` range, and the observed copy sequence establish the actual copy path. The v3.2 source describes the generic wrapper and architecture copy hook ([`kernel/fork.c`](https://github.com/torvalds/linux/blob/v3.2/kernel/fork.c)); the matching guest binary and System.map remain the address authority.

One 150M run accidentally left the high-frequency `memcpy` address in `--probe-ip-all`, producing a 1,344,214,849-byte log and a 238,031,450-byte event file. Both remain outside Git and are covered by the external manifest. The 300M run used bounded symbol events and captured only the task-copy snapshots required for qualification.

## 5. Bounded continuation and Linux milestones

Every budget below independently restored the original RECOVERY4 checkpoint; the budgets were not cumulative saved guest state. Every run attempted the requested number of steps with zero failed steps.

| Budget | Unique instruction addresses / bundles | Endpoint raw IP | Observed progress |
|---:|---:|---:|---|
| 2M (restore A and B) | 10,974 / 3,690 | `0x4a21d60` | `_start`, `start_kernel` |
| 10M | 20,656 / 6,932 | `0x43e8990` | Authentic Linux early initialization |
| 50M | 58,562 / 19,628 | `0x47fb7f0` | Still before `rest_init` |
| 150M | 87,821 / 29,407 | `0x4013450` | `rest_init`, kernel-thread creation, scheduling, and task copies |
| 300M | 87,821 / 29,407 | `0x4013400` | Same unique-code frontier; timer interrupts continued |

The highest actual Linux milestone is scheduler-active kernel initialization after `rest_init`: `kernel_init` and `kthreadd` both ran; eight `kernel_thread` and eight `copy_process` entries were recorded; six `do_one_initcall` calls returned; a real task copy and one `__mpol_dup` entry occurred; and native task switching continued. The 300M run ended `RUNNING` without a panic or guest exit. It recorded 864 timer compare events, 864 interrupt entries, 865 interrupt returns, and zero pending or active interrupts at the endpoint.

At 300M the unique instruction and bundle counts were unchanged from 150M, the current task had returned to the boot idle task (`init_task`, `0xa000000100bc0000`, task state 0), and the interrupt timer continued to fire. This is a bounded no-new-code-progress frontier, not evidence of an architectural fault. No additional checkpoint was written; all evidence remains replayable from the immutable R4 checkpoint.

## 6. `rest_init`, kernel threads, and task switching

- `rest_init` was entered once, from the boot idle task at `init_task=0xa000000100bc0000`.
- `kernel_thread` and `copy_process` each had eight observed entries. The first two task copies produced child task addresses `0xe000000008ec0000` and `0xe000000008ee8000`.
- The first child ran `kernel_init` at `0xa000000100a01220` with task pointer `0xe000000008ec0000`. The second ran `kthreadd` at `0xa0000001000c7cb0` with task pointer `0xe000000008ee8000`. The later six task copies came from the `kthreadd` task and produced six distinct child task pointers listed in the copy table below. Their appearances as current/next task pointers and execution at the native switch probes establish successful creation and scheduling; numeric PIDs and explicit `kernel_thread` return values were not separately logged.
- `kthreadd` ran before `kernel_init` advanced through six initcalls. The later six copies demonstrate work being processed by the kthreadd task, although queue-link and completion-object writes were not separately instrumented.
- Twenty-eight entries at `ia64_native_switch_to` recorded transitions among nine task identities: `init_task`, `kernel_init`, `kthreadd`, and the six additional children. The trace shows task pointers changing at the native save/update/resume points and subsequent execution in the selected task.
- Switch probes recorded each task's IP/slot, stack pointer, CFM/PFS, BSP/BSPSTORE/RSC, RNAT, UNAT, predicate mask, PSR/interrupt state, and task pointer. `kernel_init` and `kthreadd` resumed on their own stacks and register-stack backing stores. The guest therefore demonstrated real task continuation and per-task context, not merely a `schedule` entry.
- This is not a proof of every architectural register invariant across every Linux scheduling case. The focused single-CPU IA-64 guest context-switch/RSE regression also passed; the complete regression list is in §11.

## 7. Authentic `copy_process` / `dup_task_struct` copy integrity

The 300M replay captured 45 candidate guest `memcpy` operations in the configured size range. Eight were exactly 0xc70 bytes, the task-structure length. For each one, `source-before == source-return == destination-return` byte-for-byte. The source remained unchanged across each copy window. The full external byte-level validation is `evidence\task-copy-byte-validation-300m.txt`; the per-copy source and destination snapshots are adjacent to that file.

All eight copies returned to `arch_dup_task_struct` at `0xa000000100083e20`, slot 0. The System.map entry for `memcpy` is `0xa00000010040d540`. Sources and destinations were at least 8-byte aligned; their guest physical ranges were in-bounds within 512 MiB RAM. The candidate addresses were naturally produced by Debian Linux. No task pointer, field value, or historical fault pattern was inserted by the runner.

| # | Guest cycle | Source task address | Child destination address | `mempolicy` parent→child | Neighbor qword parent→child | `pref_node_fork` parent→child | Equal-byte SHA-256 |
|---:|---:|---|---|---|---|---|---|
| 38 | 828,816,752 | `0xa000000100bc0000` (`init_task`) | `0xe000000008ec0000` (`kernel_init`) | `0xe000000000b387c0` → same | `0` → `0` | `0` → `0` | `32873FDAC352B89D6C418ABF26FE32C94D6C868992CB7053C6D1889348365583` |
| 39 | 828,850,927 | `0xa000000100bc0000` (`init_task`) | `0xe000000008ee8000` (`kthreadd`) | `0` → `0` | `0` → `0` | `0` → `0` | `7C39A37CDE16C05FBE43D4F7C9EB0927DB4D49C103EB42931FEBC4B9270D805D` |
| 40 | 828,893,822 | `0xe000000008ee8000` (`kthreadd`) | `0xe000000008ef0000` | `0` → `0` | `0` → `0` | `0` → `0` | `16948CEA68AA80EB3392B1BFE1984A9165AF9BF14B9D5B5B2499F13CCE7048CF` |
| 41 | 828,935,605 | `0xe000000008ee8000` (`kthreadd`) | `0xe000000008ef8000` | `0` → `0` | `0` → `0` | `0` → `0` | `489998E5617699AB4217DCBEB5DB4776D1F6C61104E16017763807B5E0030BAD` |
| 42 | 828,975,937 | `0xe000000008ee8000` (`kthreadd`) | `0xe000000008f00000` | `0` → `0` | `0x00000000ffff0000` → same | `-1` → `-1` | `EFF40722E6B10BA0014E45BF66C902441CA2A24C813109698548DC17610B86B3` |
| 43 | 829,210,400 | `0xe000000008ee8000` (`kthreadd`) | `0xe000000008f08000` | `0` → `0` | `0` → `0` | `0` → `0` | `90D9B4E85463B53D3FCFE8E19A379F363E2594121BD0E397751BD0BEF1CFECCA` |
| 44 | 829,238,936 | `0xe000000008ee8000` (`kthreadd`) | `0xe000000008f10000` | `0` → `0` | `0` → `0` | `0` → `0` | `69ADAF336888176C1D25BDD5A1DCD0056A9724747BD553A56DE7F851F46B173F` |
| 45 | 829,919,029 | `0xe000000008ee8000` (`kthreadd`) | `0xe000000008f18000` | `0` → `0` | `0x00000000ffff0000` → same | `-1` → `-1` | `3949FED48938732E44998F610FE1E7E1FAA96F8905BECD1CE2A7EE9C8468883B` |

The field offsets used in the authentic copied bytes are `mempolicy=0xbf0` (8 bytes), neighboring qword `0xbf8`, and signed-short `pref_node_fork=0xbfa`. Copies #42 and #45 naturally contained the R32 parent pattern: null `mempolicy`, adjacent qword `0x00000000ffff0000`, and `pref_node_fork=-1`. Both children retained null `mempolicy`, the exact adjacent qword, and `pref_node_fork=-1` at the correct offsets. There was no first mismatched byte, no incorrect destination store, and no displaced qword. Copy #38 began with a non-null parent policy pointer and copied it byte-exactly; one subsequent `__mpol_dup` entry was observed.

## 8. Interrupt-restart correlation and historical frontier

No authentic 0xc70-byte task copy was interrupted. Each of the eight copy records reports zero interrupt entries and returns between its memcpy entry and return. Therefore this run establishes authentic copy integrity for both ordinary field values and the R32-like neighboring pattern, but it does **not** establish that the repaired restart path was exercised by authentic Linux during task copying. The controlled RECOVERY2/R33/R34 production-path restart regression passed in R5; that synthetic qualification remains separate from the authentic guest result.

`default_bdi_init` at `0xa000000100a1f5d0` had no observed entry. The four observed `bdi_init` entries are a different mapped function and do not establish the default initcall. Six `do_one_initcall` entries had six returns. `acpi_init` and `acpi_bus_init` were not observed. The guest did not demonstrate completion of the historical `default_bdi_init4` kernel-thread dependency, did not reach later ACPICA/FACS progress, and did not reach userspace.

## 9. Faults, fixes, and checkpoints

- There was no new guest fault, failed architectural step, `DOEXIT`, kernel panic, or incorrect task-copy store. No earliest incorrect CPU or guest-state transition was found.
- The only unresolved frontier is no new instruction/bundle discovery from 150M to 300M while the idle task and timer interrupts continued. The precise Linux wait or queue condition causing this frontier was not identified; it is not classified as a CPU defect.
- No production CPU correction was justified or made. No Linux code or guest memory was patched.
- No additional checkpoint was created. Every replay used the exact R4 checkpoint, and the original was not modified.
- The prior RECOVERY4 MLX slot-sequencing fix remained in place and its focused regression passed again.

## 10. Bounded next step

The narrowest useful RECOVERY6 investigation is a bounded trace around the last completed `kernel_init` initcall and its transition back to the idle task: capture the initcall descriptor/function pointer, `kthreadd` request-list and completion state, task-state changes, wakeup/runqueue decisions, and the next native switch. This distinguishes a legitimate wait from a missed wakeup without raising the step budget blindly or changing scheduler/CPU behavior. Once the blocking creation request and wakeup complete, continue to the next initcall and only then evaluate `default_bdi_init` and ACPI progress. Userspace execution remains downstream of this unresolved initcall frontier.

## 11. Assertion-enabled regression results

The RECOVERY5 CMake build completed all 685 Ninja steps. The following 16 invocations passed; full logs and the result index are under the external evidence directory.

| Test | Result | Coverage |
|---|---|---|
| `test_isa_plugin` (full) | PASS | Full ISA plugin suite, including MLX sequencing and the authentic adjacent EFI bundle regression |
| `test_isa_plugin xunit` | PASS | Focused X-unit decode/execution matrix |
| `test_new_instructions` | PASS | Post-increment, predicates, counted branches, rotating registers, NaT and related instruction cases |
| `ia64emu_tests` | PASS | Basic CPU, register, memory, bundle and execution checks |
| `test_efi_memory_map` | PASS | EFI memory-map regression |
| `test_ia64_acpi` | PASS | ACPI firmware regression |
| `test_ia64_sal` | PASS | SAL/PAL firmware regression |
| `test_vm_checkpoint` | PASS | VM checkpoint regression |
| `test_ia64_checkpoint_context_continuation` | PASS | Checkpointed CPU/RSE context continuation |
| `test_ia64_rse_fault_restart` | PASS | RSE fault/restart behavior |
| `test_ia64_rse_automatic_pressure` | PASS | Automatic RSE spill/fill pressure |
| `test_ia64_call_frame_return` | PASS | CFM/PFS call-frame return behavior |
| `test_ia64_interrupt_restart` | PASS | Interrupt restart-slot and Linux memcpy production path |
| `test_ia64_interrupt_controller` | PASS | Interrupt controller behavior |
| `test_ia64_processor_interrupt_block` | PASS | Processor interrupt-block behavior |
| `test_ia64_single_cpu_context_switch` | PASS | Same-CPU IA-64 task context switch and RSE backing-store state |

The source file `tests/test_scheduler_stepping.cpp` is not registered as a CMake target and was not run. The IA-64 single-CPU context-switch regression above was built and run. The unrelated MinGW link-failure targets `test_bootstrap`, `test_debugger`, and `test_elf_validation` were not attempted in RECOVERY5; their earlier RECOVERY4 status remains the only recorded status. `git diff --check` passed.

## 12. External evidence and closeout

All guest RAM dumps, high-volume traces, task-copy byte snapshots, runner/test build records, and individual test logs remain outside Git at:

`E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY5`

The external evidence manifest `IA64_RECOVERY5_SHA256SUMS.txt` lists **688 files**, **2,868,342,106 bytes**, with per-file SHA-256 and size. Its SHA-256 is **`B4853C92749F5BED1C23F481ADC1477A644F792A4B0C569F98C9258D0A6EBF0B`** (94,828 bytes); a digest receipt is adjacent to the manifest. The manifest inventories `evidence\` and excludes build outputs under `build-opt-asserts\`.

Local RECOVERY5 validation commit: `d07f2cec4e0a2474e01e7fd3546e181bb7f6afaf`. The report is committed separately in the final local closeout commit. The final Git worktree is clean on `IA64`; the branch is two commits ahead, zero behind `origin/IA64`; nothing is pushed. `.phase` remains at POST-MADT-8.

## Required closeout answers

1. **Did the recovered post-EBS checkpoint restore reproducibly?** Yes. Two independent processes matched the initial architectural state, full 512 MiB RAM hash, event-log hash, and 2M-step result.
2. **How far did authentic Linux advance beyond `start_kernel`?** Through `rest_init`, `kernel_init`, `kthreadd`, eight task copies, six returned initcalls, and repeated native task switches. It did not reach userspace.
3. **Did `rest_init` execute?** Yes, once.
4. **Were `kernel_init` and `kthreadd` created and scheduled?** Yes. Their child task pointers and actual function-entry execution were observed; `kthreadd` ran before `kernel_init` progressed through initcalls.
5. **Were genuine task switches observed, and was CPU context preserved?** Yes. Twenty-eight native switch probe entries and nine task identities were recorded, with task-specific stack, CFM/PFS, RSE, predicate, NaT/RNAT/UNAT, PSR, and interrupt-state probes. Resumed kernel threads continued on their own stacks. The focused context-switch/RSE regression passed; full Linux register-preservation qualification remains broader than this evidence.
6. **Did `copy_process` / `dup_task_struct` execute?** Yes. Eight `copy_process` entries led to eight 0xc70-byte copies at `arch_dup_task_struct`; the generic static `dup_task_struct` wrapper is not a separately mapped symbol.
7. **Was an authentic task structure verified byte-for-byte?** Yes. All eight source-at-entry, source-at-return, and destination-at-return snapshots matched exactly.
8. **Were the child's `mempolicy` and `pref_node_fork` correct?** Yes. In the two copies with the exact R32 parent pattern, child `mempolicy` remained null, `pref_node_fork` remained -1, and the neighboring qword was copied at the correct offset. All eight structures had zero mismatched bytes.
9. **Did the authentic copy exercise the repaired interrupt-restart path?** No. Every task copy had zero interrupts in its copy interval. The controlled interrupt-restart/memcpy regression passed separately.
10. **Did `default_bdi_init4` or later initialization progress?** No. `default_bdi_init` and ACPI init entries were absent. Six earlier initcalls returned; the default BDI dependency and userspace remain ahead.
11. **What new CPU or Linux fault, if any, is now the earliest blocker?** No new fault or architectural defect was observed. The frontier is a scheduler/initialization wait after six initcall returns, with the boot idle task active and timer interrupts continuing; the exact wait/queue condition is unproven.
12. **What is the smallest next step toward userspace execution?** Capture the `kernel_init` initcall descriptor and kthreadd work/completion/wakeup state around that wait, then verify the next task switch before extending the Linux boot frontier.
