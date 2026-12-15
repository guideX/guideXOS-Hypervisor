# IA64 RECOVERY6 — Initcall Stall Isolation and ACPI Continuation

**Date:** 2026-12-14
**Branch:** `IA64`
**Outcome:** A is primary; D and E are also established. G remains for the
unresolved early network-namespace cleanup and exact R6 ACPI cause. Phase 9
remains open.

## 1. Result

The first stall was an emulator defect, not an idle Linux wait: `mov r=psr`
returned internal PSR restart bits that the Itanium architecture makes
unreadable. Linux used that value to construct a fresh kernel thread's IPSR.
The emulator therefore restored the child at restart slot 2, skipped the
thread-start argument setup, and faulted before it could signal the waiting
`kernel_init` completion. Masking the result of `MOV_FROM_PSR` to the
architecturally readable fields fixed that transition.

Authentic replays then showed the thread function run, the completion signal,
the waiting task resume, all six pre-SMP initcalls return, `devtmpfsd` signal
its setup completion, and additional ordinary initcalls progress. The guest
returned from `default_bdi_init` and entered `acpi_init`.

The longer replay first stopped after **59,142,263 successful steps** at a
valid Linux `xchg8` that the decoder did not implement. RECOVERY6 adds that
instruction and a focused regression. With both corrections, the same
checkpoint completed **300,000,000 steps with zero failed instructions**.
Linux progressed beyond the original completion wait and the `xchg8` frontier,
then reported a NULL workqueue dereference in `kdevtmpfsd`, failed ACPI fixed
event initialization, hit the known `driver_register+0x70` Linux BUG in PID 1,
and panicked with `Attempted to kill init!`. The terminal CPU position is the
panic spin in `ia64_itc_udelay`; the emulator raised no execution exception.

Thus the original blockage is cleared (Outcome A), the PSR and `xchg8`
emulator defects are corrected (Outcome D), and authentic Linux execution
advanced substantially (Outcome E). The latest stop is a guest Linux BUG; the
cause of the earlier network cleanup call remains unresolved. No userspace
boot or Phase 9 acceptance is claimed.

## 2. Repository and integrity preflight

| Item | RECOVERY6 finding |
|---|---|
| Starting HEAD | `7533d6de00a28fbd5624e01cda1d530f3def6e29` |
| Starting branch | `IA64` |
| Starting ancestry | RECOVERY5 report and probes were in the expected ancestry; no later work was present |
| Starting working tree | Clean: no tracked, untracked, or ignored changes |
| Starting upstream | `origin/IA64` and the live GitHub `IA64` branch matched the starting HEAD; zero ahead/behind |
| `.phase` | `project=guideXOS_Hypervisor`; `last_completed=IA64-POST-MADT-8`; `next_expected=IA64-POST-MADT-9` |
| Final HEAD | To be filled from the local RECOVERY6 commit |
| Final upstream divergence | The two local RECOVERY6 commits are not pushed; local ahead by two, behind by zero |
| Push | None |

The final `.phase` remains byte-for-byte unchanged. The original
RECOVERY4 checkpoint was read-only throughout. No ISO, initrd, kernel image,
firmware input, or checkpoint was patched.

The RECOVERY5 evidence manifest was rehashed independently: **688/688 files**
matched, totaling **2,868,342,106 bytes**. Its SHA-256 is
`B4853C92749F5BED1C23F481ADC1477A644F792A4B0C569F98C9258D0A6EBF0B`.
RECOVERY5's eight byte-for-byte task-copy comparisons remain valid. RECOVERY6
does correct the older report's interpretation of the later thread lifecycle:
the pre-fix child faulted before the creation completion was signaled.

## 3. Guest and replay identity

The checkpoint is the RECOVERY4 post-ExitBootServices artifact, not the
historical original file:

- Path: `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4\evidence\ia64-recovery4-authentic-post-ebs-heartbeat.gxcp`
- Size: 574,309,223 bytes
- SHA-256: `F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`
- Configuration: one vCPU, 512 MiB RAM, checkpoint cycle 778,197,459

The matching guest kernel is Debian IA-64 Linux 3.2.78. The compressed
`LINUX.gz` SHA-256 is
`F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C`; its
decompressed ELF SHA-256 is
`F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483`. The
matching `System.map` SHA-256 is
`A1ED660417EE3F5BF0B3701572280F8169131DE470EC94212FB97F192AB4E144`. The
exact source files under `E:\CodexArtifacts\guideXOS_Hypervisor\src-linux-3.2.78`
were used where source-level layout or call-path interpretation was needed.

The original Debian ISO was unavailable. As in prior recoveries, the checkpoint
path was passed as the required read-only positional disk placeholder while the
checkpoint supplied the VM state. Therefore this replay authenticates the
checkpoint's recorded guest identity and kernel bytes, but does not
re-establish the original ISO's authenticity.

The runner was built in the existing external assertion-enabled
`build-opt-asserts` CMake `RelWithDebInfo` tree with GNU C++ 15.2.0, Ninja, and
no `-DNDEBUG`. It restores strictly with the recorded identity:

```text
R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B
```

The required environment was `GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT=1`.
Large logs and RAM dumps are outside Git under
`E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY6\evidence`.
The external manifest and digest receipt are
`IA64_RECOVERY6_SHA256SUMS.txt` and `IA64_RECOVERY6_SHA256SUMS.txt.sha256` at
the RECOVERY6 artifact root. The manifest was verified after writing; its
file/byte totals and digest are recorded in the receipt and in the final commit
version of this report.

The final replay runner is 46,630,658 bytes with SHA-256
`4DA557143A14D60C4AB080E0F1CE16160EF9B86B16A9E895CBF7827E0C16859C`, built
after both production changes in the existing assertion-enabled configuration.

## 4. Six-call pre-SMP initcall frontier

All six calls were dispatched by `do_pre_smp_initcalls`, from the compiled
Debian `__initcall_start` through `__early_initcall_end` range. Each returned
zero (`r8=0`) in `kernel_init`, task pointer `0xe000000008ec0000`. Cycle values
below are guest execution counters in hexadecimal. The iterator addresses are
the observed post-call positions.

| # | Descriptor | Function address / identity | Entry cycle | Return cycle | Result | Iterator after return |
|---:|---|---|---:|---:|---:|---|
| 1 | `0xa0000001009f4040` | `0xa000000100a12c30` `migration_init` | `0x3167d4cb` | `0x3167d8da` | 0 | `0xa000000100acd548` |
| 2 | `0xa0000001009f52f0` | `0xa000000100a14750` `spawn_ksoftirqd` | `0x3167d8e0` | `0x316835d0` | 0 | `0xa000000100acd550` |
| 3 | `0xa0000001009f6470` | `0xa000000100a154e0` `init_workqueues` | `0x316835d6` | `0x316c9b4f` | 0 | `0xa000000100acd558` |
| 4 | `0xa0000001009fa820` | `0xa000000100a1a490` `cpu_stop_init` | `0x316c9b55` | `0x316d17a0` | 0 | `0xa000000100acd560` |
| 5 | `0xa0000001009ef5c0` | `0xa000000100a1b400` `rcu_scheduler_really_started` | `0x316d17a6` | `0x316d17f1` | 0 | `0xa000000100acd568` |
| 6 | `0xa0000001009fbf80` | `0xa000000100a1bb10` `relay_init` | `0x316d17f7` | `0x316d1a22` | 0 | `0xa000000100acd570` |

The next descriptor in that array is `ipc_ns_init` at
`0xa0000001009f06d0`, resolving to `0xa000000100a2bca0`. It was not the
operation blocking `kernel_init`: after the pre-SMP array, Linux enters
`smp_prepare_cpus` and `do_basic_setup`/`driver_init` before ordinary
`do_initcalls`. The baseline was blocked inside workqueue setup in this
intervening path. The fixed replay later passed the setup path and entered
ordinary initcalls.

## 5. Original wait, kthreadd request, and first incorrect transition

In the pre-fix 53M replay, `kernel_init` reached
`kthread_create_on_node` at IP `0xa0000001000c7910` from
`__alloc_workqueue_key`, requesting a `rescuer_thread` for the workqueue
descriptor at `0xa0000001009f6440`.

The request at `0xe000000008ec7db0` was for function descriptor
`0xa0000001009f6440` (`rescuer_thread` code at `0xa0000001000bdac0`), data
`0xe000000008e439c0`, and node `-1`. Its completion was at
`0xe000000008ec7dd0`; the waitqueue head at `0xe000000008ec7de0` linked the
waiter node at `0xe000000008ec7d90`, whose private task was `kernel_init`.
The `kthread_create_list` head at `0xa000000100c55538` was self-linked after
`kthreadd` removed the request; the request list node at `request+0x40` was
also self-linked. The completion was still unsignaled because the newly
created child failed before its startup routine could call `complete()`.
There was no write-level trace of every list-link update; queue consumption
was established by the self-linked endpoint plus actual `kthreadd`,
`copy_process`, child scheduling, and startup evidence.

`kthreadd` (`0xe000000008ee8000`) ran, called `copy_process`, created child
`0xe000000008f18000`, and the scheduler selected it. This was not a missing
queue insertion or a failure to schedule `kthreadd`. The child began at
`start_kernel_thread` with `CR.IPSR.RI=2`. Linux's fresh-thread setup reads PSR
with `mov r=psr`, ORs in `IA64_PSR_BN`, then restores that value through IPSR.
The pre-fix emulator copied the internal restart field into the general
register. The child resumed at slot 2, skipped the `alloc` and argument setup,
entered `kernel_thread_helper` with `r32=0`, and faulted on its first request
load. It exited without signaling the creation completion, leaving
`kernel_init` in state 2 (`TASK_UNINTERRUPTIBLE`) in
`wait_for_completion`, with the waiter enrolled and the completion unsignaled.

The exact Debian source in `arch/ia64/kernel/process.c` documents bits 32–34
and 37–45 as unreadable and constructs the new IPSR from `ia64_getreg(PSR)`.
`arch/ia64/include/asm/gcc_intrin.h` expands that read to `mov r=psr`. The
authoritative Itanium manual states that `mov r=psr` returns only PSR{36:35}
and PSR{31:0}; other PSR fields read as zero. See [Linux v3.2 process.c](https://github.com/torvalds/linux/blob/v3.2/arch/ia64/kernel/process.c),
[Linux v3.2 kthread.c](https://github.com/torvalds/linux/blob/v3.2/kernel/kthread.c),
and [Intel Itanium Architecture Software Developer's Manual, Volume 3](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-vol-3-manual.pdf#page=194).

The production correction in `MOV_FROM_PSR` now returns
`PSR{36:35,31:0}` only. Its test injects stale RI/BN/unreadable bits and checks
that only the readable fields reach the destination register. The fix does
not hardcode Linux addresses or alter guest state.

After rebuilding, the same child started with `RI=0`, `r32` equal to the
kthread function descriptor, and `r33` equal to the request. It entered
`kernel_thread_helper`, called the requested function, signaled the request
completion, and allowed `kernel_init` to resume. A later `devtmpfsd` task
(`0xe000000008f28000`) signaled the `setup_done` completion awaited by
`devtmpfs_init`; `kernel_init` resumed from that wait too.

The resulting dependency graph was:

```text
kernel_init
  -> kthread_create_on_node / workqueue rescuer request
  -> kthreadd removes request and creates child
  -> child reads PSR and restores fresh-thread IPSR
  -> [pre-fix only] leaked RI=2 skips start setup; child faults; no complete()
  -> [fixed] kernel_thread_helper runs; complete(request); kernel_init resumes
  -> driver_init / devtmpfs_init requests devtmpfsd and waits
  -> devtmpfsd initializes backing store; complete(setup_done)
  -> kernel_init resumes and continues ordinary initcalls
```

No completion, waitqueue, task-state, scheduler, or iterator field was modified
by the host. The initial missing completion was a consequence of the child
architectural-state defect, not a spontaneous lost wakeup.

## 6. Task state and scheduler evidence

The exact Debian Linux 3.2.78 source places `task_struct.state` at offset zero;
the probes read it directly from guest RAM using that source layout. The
observed encodings were state 0 for `TASK_RUNNING`, state 1 for sleeping
`kthreadd` and completed child threads, state 2 for the original blocked
`kernel_init`, and state 64 for the pre-fix child in exit. The original
`kernel_init` continuation was in `wait_for_completion`; its saved frame and
waiter pointed at the request's completion object.

At the initial wait, `kthreadd` was state 1 and the kthread-creation queue
head was empty after the request was consumed. That is consistent with the
Linux v3.2 kthreadd loop waiting for work. The later fixed replay shows the
request was consumed and completed and the requester ran again. The
`devtmpfsd` setup wait also completed normally.

Task pointers, names, direct state values, the last captured native switch,
and the requested follow-up limit are summarized here:

| Observation | Evidence |
|---|---|
| `kernel_init` | `0xe000000008ec0000`; state 2 while blocked pre-fix; state 0 and executing at the later ACPI fault boundary |
| `kthreadd` | `0xe000000008ee8000`; state 1 with an empty creation queue at the initial wait |
| Failed child | `0xe000000008f18000`; state 64 after pre-fix startup fault; state 1 after fixed startup and ordinary sleep |
| `devtmpfsd` | `0xe000000008f28000`; state 0 when it ran the setup completion producer |
| Last captured native switch before later fault | Pointer updates switched `kernel_init` to task `0xe000000008fb8000`, then back to `kernel_init`; the latter was the active task at the failure boundary |

The investigation did **not** capture a complete `rq.nr_running`, runnable
task list, per-task `on_rq`, scheduling class/policy, affinity, PID, signal
state, `need_resched`, or full runqueue inventory. The observed switches,
queue handling, and completion-driven resumes are evidence of real scheduling,
not an exhaustive proof that the runqueue agrees with every task state.
There is no evidence that `kernel_init` became runnable and was then missed by
the scheduler. At the later terminal point it was the executing task, not a
sleeping or unscheduled task.

The earlier RECOVERY5 run's eight copies of `0xc70` bytes remain
byte-for-byte qualified, including both observed R32-like policy-field
patterns. No authentic task copy was interrupted during RECOVERY6, so
interrupted-copy qualification remains open. The controlled interrupt restart
and memcpy regression remains separate from authentic-copy evidence.

## 7. Timer and interrupt effects

At the 300M-step fixed replay's terminal boundary, telemetry showed 861
timer compare events, 861 interrupt entries, and 862 interrupt returns. There
were zero pending or active interrupts at the boundary, TPR was zero, and
PSR.I was set.
The telemetry also counted interrupt blocking while PSR masked delivery.

This establishes timer programming, acceptance, handler entry/return, and no
pending interrupt at this snapshot. It does not establish every timekeeping
effect, scheduler tick, timeout callback, `need_resched` transition, or
runqueue selection. The run did not capture a full timer-to-scheduler trace;
timer counts are not used as proof of scheduler correctness.

## 8. Post-xchg8 replay: workqueue and ACPI failures

The corrected 53M replay returned the six pre-SMP calls and passed the
`driver_init`/`devtmpfs_init` completion. No ordinary `do_initcalls` had yet
returned at that bounded point.

The pre-xchg8 replay requested 300,000,000 post-checkpoint steps but stopped
after 59,142,263 successful steps and one failing instruction. It recorded 58
`do_one_initcall` entries and 57 returns: **51 additional returns** beyond the
six-call baseline. `default_bdi_init` was entered at
`0xa000000100a1f5d0` from descriptor `0xa0000001009fd330` and returned zero
(`r8=0`) at cycle `0x31d5f16e`.

The 58th active call was `acpi_init`: descriptor `0xa0000001009ebce0`,
function `0xa000000100a3d710`, entered at cycle `0x31e38d0b`; no return event
was recorded. The CPU then reached `vunmap_page_range+0x250` at
`0xa0000001001addd0`, still in `kernel_init`, with `b0=0xa0000001001b1d40`.
The host reported `Unhandled exception: CPU execution failed` (VM state ERROR,
reason 13). That emulator failure was cleared by implementing `xchg8`.

A 1,001-instruction trace captured the failing instruction itself:

```text
cycle=837339722 ip=0xa0000001001addd0 slot=0
unit=M template=MLX raw=0x82ca656380 disassembly=unknown
```

The decoder's M-type fields are major 4, x6 `0x0b`, x=1, m=0, predicate p0:
the retained Binutils IA-64 opcode table identifies this as
`xchg8 r14=[r38],r43`. The complete 16-byte bundle at physical address
`0x041addd0` matched exactly one occurrence at file offset `0x001bddd0` in
the decompressed Linux ELF. Its `PT_LOAD` header maps file offset `0x10000`
to virtual `0xa000000100000000` and physical `0x04000000`, yielding the same
guest VMA and PA. This rules out a corrupted guest code byte at the failure.
The current decoder recognized the xchg encoding family but `toInstruction`
rejected size 8 because only `XCHG4` existed; the plugin then returned
`ISAExecutionResult::EXCEPTION` for the unknown slot.

The added correction supports the 64-bit xchg form through the same translated
data read/write path as `xchg4`, returns the old value in `r1`, stores `r2` at
`[r3]`, and clears the result's NaT bit. This follows the emulator's existing
single-threaded `Memory` model and 32-bit exchange path. The regression
decodes the authentic Linux raw slot and verifies register selection,
disassembly, returned old value, and stored 64-bit value. `xchg1` and `xchg2`
remain unsupported; neither has been established as the current Linux
frontier.

The encoding is independently listed as `{R1, MR3, R2}` for major 4 / x6a
`0x0b` in the [GNU Binutils IA-64 opcode table](https://gnu.googlesource.com/binutils-gdb/+/master/opcodes/ia64-opc-m.c).
The Itanium instruction reference describes atomic memory exchange
instructions and their access widths in the [Intel Itanium Architecture
Software Developer's Manual, Volume 3](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-vol-3-manual.pdf).

The post-xchg8 fixed2 replay completed all 300,000,000 requested steps with
zero failed steps. Its timer telemetry recorded 861 compare events, 861
entries, and 862 returns. The terminal callback reported a Linux panic, with
the CPU at `ia64_itc_udelay+0x60`; the emulator had no exception. The final
RAM image contains the preceding guest console output:

```text
0.159991  kdevtmpfs[10]: NULL pointer dereference; Oops in __queue_work+0x1
0.184069  timekeeping warning: jiffies adjustment exceeded 11%
0.244314  ACPI fixed-event initialization: AE_BAD_ADDRESS
0.244314  ACPI: Unable to start the ACPI Interpreter
0.248329  kernel BUG at drivers/base/driver.c:227!
           driver_register+0x70/0x380, PID 1
0.256360  Kernel panic - not syncing: Attempted to kill init!
```

The `kdevtmpfsd` Oops is an earlier guest failure in this run. The exact
instruction at `__queue_work+0x1` is `ld8 r14=[r33]`; `r33` was zero.
A bounded probe at `queue_work_on` recorded CPU 0, `wq=NULL`, and
`work=net_cleanup_work` (`0xa000000100c79820`). Linux source shows
`__put_net()` queues this static work item on `netns_wq`, initialized in the
`net_ns_init` pure initcall. The captured arguments prove the workqueue pointer
was null at the call; they do not prove why the network namespace reference
was released at that point. The later RAM image has a non-null `netns_wq`, so
the evidence is consistent with an early call before initialization. No CPU
emulator defect has been demonstrated for this path.

The final PID 1 failure is a Linux `BUG_ON(!drv->bus->p)` at
`driver_register+0x70`, IP `0xa000000100580f10`, followed by the panic
`Attempted to kill init!`. RECOVERY28 records the same Linux BUG and
`ia64_bad_break` exit path after ACPI/FACS setup failure. RECOVERY6's console
shows `AE_BAD_ADDRESS` while initializing fixed events and failure to start
the ACPI interpreter, consistent with that earlier ACPI failure family. R6
did not capture its FACS descriptor or prove the precise cause of this
`AE_BAD_ADDRESS`; it also did not capture a post-xchg8 `acpi_init` return.
The dynamic initcall return count in the pre-xchg8 run must not be attributed
to the fixed2 run.

## 9. Checkpoint, evidence, tests, and limits

No new checkpoint was created. The unchanged R4 checkpoint is the only replay
source. End-of-run RAM snapshots are diagnostic captures, not checkpoints.
The initial and final checkpoint digest remained
`F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`.

The R6 external manifest inventories the full evidence directory, including
pre-fix and fixed replays, bounded fault windows, task-state RAM snapshots,
runner/build identity files, build logs, and selected test logs. Verification
passed for **111 files totaling 2,218,990,762 bytes**. The manifest SHA-256 is
`e03f4df9161caead58a001d97d535e1d83fda973549ce8f567987807859f88a9` and is
recorded with the totals in the adjacent receipt. R5's evidence rehash passed
688/688.

The final assertion-enabled qualification consists of 16 selected regression
invocations, all required to pass after both production changes:

1. Full `test_isa_plugin`
2. `test_isa_plugin` X-unit matrix
3. `test_new_instructions`
4. `ia64emu_tests` `BasicTests`
5. `test_efi_memory_map`
6. `test_ia64_acpi`
7. `test_ia64_sal`
8. `test_vm_checkpoint`
9. `test_ia64_checkpoint_context_continuation`
10. `test_ia64_rse_fault_restart`
11. `test_ia64_rse_automatic_pressure`
12. `test_ia64_call_frame_return`
13. `test_ia64_interrupt_restart`
14. `test_ia64_interrupt_controller`
15. `test_ia64_processor_interrupt_block`
16. `test_ia64_single_cpu_context_switch`

These are 16 selected target invocations; all 16 exited zero, with no skipped
invocations in this matrix. This is not a full CTest pass: unrelated
`test_bootstrap`, `test_debugger`, and `test_elf_validation` MinGW linker
limitations were not rerun, and the unregistered
`tests/test_scheduler_stepping.cpp` was not run. No claim is made that every
possible CPU/VM test target passed. `git diff --check` passed before the local
commit.

## 10. Required RECOVERY6 answers

1. **Which six initcalls completed, and which one is next?** `migration_init`,
   `spawn_ksoftirqd`, `init_workqueues`, `cpu_stop_init`,
   `rcu_scheduler_really_started`, and `relay_init` completed in the pre-SMP
   array. The next descriptor in that array is `ipc_ns_init`; it was not the
   original blocker because Linux executes `driver_init` before ordinary
   `do_initcalls`. After the fixed replay, the guest returned from 57 initcalls
   and entered `acpi_init` as call 58.
2. **Where is `kernel_init` actually stopped?** Initially it waited in
   `kthread_create_on_node` for the workqueue rescuer completion. After that
   was fixed, it passed devtmpfs setup and progressed through the later boot.
   The pre-xchg8 run stopped at `vunmap_page_range+0x250`; the fixed2 run
   reached a Linux BUG in `driver_register+0x70` and ended in the PID 1 panic
   path. Its terminal instruction is in the panic spin at
   `ia64_itc_udelay+0x60`.
3. **Runnable, sleeping, or another state?** It was state 2,
   `TASK_UNINTERRUPTIBLE`, at the original unsatisfied completion. At the later
   `driver_register` BUG boundary it was state 0 and executing on the CPU;
   the final captured CPU state is in the panic loop.
4. **Actual `kthreadd` state?** It ran the creation request and then was state
   1 sleeping with an empty request queue at the initial observation.
5. **Pending kernel-thread requests?** The original request was consumed; the
   creation queue head was self-linked. No pending request was established at
   the initial frontier. Later queue state was not exhaustively inventoried.
6. **Missing completion or wakeup?** Before the PSR fix, the new child faulted
   before signaling its completion. After the fix, the child signaled and
   `kernel_init` resumed. `devtmpfsd` also signaled `setup_done` and released
   the next wait.
7. **Does the runqueue agree with all task states?** The captured switch and
   wakeup transitions are consistent with the observed tasks, but a complete
   runqueue/`on_rq` inventory was not captured, so exhaustive agreement is
   unverified.
8. **Are timer interrupts delivering expected scheduling effects?** Timer
   compare, interrupt-entry, and return counts are verified at the boundary;
   timekeeping, scheduler tick, `need_resched`, and every runqueue selection
   were not traced end to end.
9. **Earliest proven no-progress transition?** The child restored from a fresh
   thread frame with leaked `RI=2`, skipped startup argument setup, and faulted
   with `r32=0` before completion. After that defect was fixed, the next
   emulator frontier was a valid unsupported `xchg8`, also fixed. The fixed2
   run then exposed a NULL `netns_wq` at an early `__put_net()` queue operation
   and a later Linux ACPI `driver_register` BUG; the cause of the early network
   cleanup is unknown.
10. **Linux wait, emulator defect, or unknown?** The initial blockage and
    `xchg8` frontier were proven emulator defects and are cleared. The latest
    terminal failure is a Linux ACPI BUG after `AE_BAD_ADDRESS`; the prior
    `kdevtmpfsd` Oops passes a NULL workqueue pointer whose early origin remains
    unresolved. No additional CPU emulator defect is established.
11. **Did a task resume or additional initcall return?** Yes. The workqueue
    child signaled its creation completion and `kernel_init` resumed; the
    devtmpfs setup task signaled its completion. 51 additional initcalls
   returned beyond the six-call baseline in the pre-xchg8 run;
   `default_bdi_init` returned and `acpi_init` was entered without a captured
   return. The fixed2 run logged ACPI errors and the later PID 1 BUG, but its
   initcall-return events were not instrumented, so its `acpi_init` result is
   unknown.
12. **Was an authentic task copy interrupted and qualified?** No. The eight
    R5 authentic copies remain byte-correct; R6 interrupted-copy qualification
    remains open.
13. **Did the recovered CPU pass all applicable regression gates?** It passed
    the 16 selected assertion-enabled gates listed above. Full CTest and the
    known unrelated linker targets were not qualified.
14. **Smallest justified next step toward default BDI, ACPI, and userspace?**
    Instrument the fixed-event/FACS lifecycle around the observed
    `AE_BAD_ADDRESS` and the `driver_register` BUG, then identify why
    `__put_net()` receives a NULL `netns_wq` before `net_ns_init`. Correlate
    the network namespace reference transitions with `net_ns_init` entry;
    retain guest state and avoid forced state changes. The fixed2 run already
    completed 300M steps, so increasing the budget is not the next useful
    action. Keep timer/runqueue and interrupted task-copy questions open until
    directly instrumented.

## 11. Commit and closeout

The PSR and `xchg8` production corrections with focused regressions are in
local commit `e80a1e58ebf3e2d0021ecd40cf3407ac6b9e813a`. This report is the
second local RECOVERY6 commit; its SHA is recorded in the adjacent artifact
receipt and final handoff. Neither commit is pushed. `.phase` is not advanced
because Phase 9's initialization acceptance is incomplete. The fixed2 replay
completed 300M steps with zero failed instructions, then Linux panicked after
the ACPI `driver_register` BUG. Final worktree status is clean.

Recommended RECOVERY7 scope: instrument the ACPI fixed-event/FACS lifecycle
and the failing `driver_register` precondition, then trace the network
namespace reference and `netns_wq` initialization ordering around
`__put_net()`. Continue task, completion, timer, and runqueue instrumentation
only where a concrete boundary requires it; retain the eight-copy integrity
result and separately pursue a naturally occurring interrupted task copy
without injecting one into production Linux.
