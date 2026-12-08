# IA64-RECOVERY4 EFI Cold Boot, Checkpoint, and Linux Handoff

## Outcome

**RECOVERY4 establishes Outcome D (emulator CPU sequencing defect) and reaches Outcomes A and E (authentic EFI handoff and authentic Linux entry). Outcome F (task-copy qualification) was not reached.**

**The first 13-instruction stop is explained by stale IA-64 bundle-slot state.** The normal executor advanced the bundle IP after retiring the combined L+X instruction in a two-instruction MLX bundle but retained `currentSlot_ == 2`. The following three-instruction bundle accepted that stale index, so execution skipped slot zero, including the GP-relative `add r37=r37,r1` that rebases `_DYNAMIC`. The first relocation helper load then used the unrebased value `r33=0xffffffffffe1f000` and failed outside the 512 MiB guest RAM.

This is an emulator instruction-sequencing defect. The accepted EFI image, PE placement, EFI entry arguments, firmware tables, and initial CPU state match the RECOVERY3 baseline. The failing load did not produce a guest IA-64 interruption; the emulator reported an out-of-range memory exception.

The normal bundle-retirement path now resets its private slot cursor to zero when advancing to the next bundle. RFI restoration continues to set and preserve its architecturally restored slot. A focused regression executes the two adjacent raw bundles from the accepted EFI image and verifies both GP-relative rebases. That regression and the full `test_isa_plugin` suite pass. All 13 targeted firmware, checkpoint, RSE, call-frame, interrupt, and context-switch suites were rebuilt and passed from this checkout; details and logs are in the external evidence directory.

**Authentic cold-run continuation reached `ExitBootServices` and Linux entry.** The R4 event boundary is cycle `778197459`; the fresh checkpoint restored independently and reached the accepted kernel `_start` and `start_kernel`. The historical checkpoint file itself was not located, although the new checkpoint's recorded size and digest match the expected historical identity. The exact matching Debian `System.map` was recovered and verified.

## Repository and phase state

- Repository: `D:\dev\guideXOSHypervisor_IA64`
- Branch: `IA64`
- Starting HEAD: `d9f8904a2e9a297e5309b314b045b216fe5fc402`
- RECOVERY2 and RECOVERY3 commits are ancestors of the starting HEAD.
- At start, local `origin/IA64` and `HEAD` both pointed to `d9f8904a2e9a297e5309b314b045b216fe5fc402` (`0 behind, 0 ahead`). Nothing has been pushed.
- `.phase` remains `project=guideXOS_Hypervisor`, `last_completed=IA64-POST-MADT-8`, `next_expected=IA64-POST-MADT-9`.
- RECOVERY3's 54-entry external SHA-256 manifest and the accepted ISO, EFI loader, Linux payloads, and initrd were verified before this work.
- No existing RECOVERY4 work was present at start. Large artifacts and build products are preserved under `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4`.

## Authenticated EFI entry configuration

The cold-run baseline uses the recovered Debian 7.11.0 IA-64 DVD and accepted `/EFI/BOOT/BOOTIA64.EFI` image.

| Item | Verified identity or value |
|---|---|
| ISO | 4,695,296,000 bytes; SHA-256 `6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E` |
| EFI loader | 378,664 bytes; SHA-256 `D1AE6A8433971EC191B86D40371CDD1CD27E4EB360B5B487089593FC394245DA` |
| Compressed kernel `/linux` | 4,530,130 bytes; SHA-256 `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` |
| Decompressed kernel | 13,035,024 bytes; SHA-256 `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483` |
| Initrd `/initrd.gz` | 9,077,124 bytes; SHA-256 `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B` |
| Guest RAM / vCPU | 512 MiB / 1 |
| Loaded EFI image | base `0x1fd52000`, image size `0x5e000` |
| Runtime entry | `0x1fd53000` (`RVA 0x1000`, reached through the PE entry PLABEL at `RVA 0x43ad0`) |
| EFI image GP | `r1=0x1ff8a000` (`GP RVA 0x238000`) |
| EFI image handle / system table | `r32=0x1`, `r33=0x1fdb0000` |
| Boot Services table | `0x1fdb0800` |
| Initial SP and frame | `r12=0x1fff0000`, `CFM=0x2` (`SOF=2`), `PFS=0`, `BSP=BSPSTORE=0`, `RSC=0` |
| Initial execution mode | `PSR=0x100000000000`; translation disabled, region registers zero |
| PAL/SAL and ACPI | SAL table at `0x1fdb2000`; R29 ACPI pages at `0x1fdb3000`; FACS at `0x1fdb4000` |

The RECOVERY3 report records the R29 ACPI page identity: 8,192 bytes at `0x1fdb3000`, SHA-256 `4B5F0705C678CD612A3238D2F4350D2650ACAB0FC2A4BC5C2F031571EC1C5251`. The FACS record at `0x1fdb4000` is 64 bytes, SHA-256 `44341977E5B1AE7E1EE5BE50D27B4881A24DAB6C04801B34945C3E241C68CB9`.

PE inspection found IA-64 machine type `0x200`, PE32+ optional header, EFI subsystem 10, preferred image base zero, entry RVA `0x43ad0`, section alignment `0x1000`, file alignment `0x200`, headers size `0x2c0`, and image size `0x5e000`. The seven section headers are:

| Section | RVA | Virtual size | Raw size | Permissions |
|---|---:|---:|---:|---|
| `.text` | `0x1000` | `0x36110` | `0x36200` | Read / execute |
| `.sdata` | `0x38000` | `0x540` | `0x600` | Read / write |
| `.data` | `0x39000` | `0x1d390` | `0x1d400` | Read / write |
| `.dynamic` | `0x57000` | `0x120` | `0x200` | Read / write |
| `.rela` | `0x58000` | `0x1c98` | `0x1e00` | Read |
| `.reloc` | `0x5a000` | `0xc` | `0x200` | Read |
| `.dynsym` | `0x5b000` | `0x2340` | `0x2400` | Read |

The base-relocation directory contains two DIR64 entries at RVAs `0x43ad0` and `0x43ad8`. The image is mapped at `0x1fd52000`; the loaded entry PLABEL resolves to code pointer `0x1fd53000` (RVA `0x1000`) and GP `0x1ff8a000` (RVA `0x238000`). The raw accepted loader and resulting initial code/register state were checked before execution. The 13-instruction failure occurred after valid entry and did not implicate these PLABEL relocations.

## First-stop trace and initiating transition

The full first-13 trace, raw bundles, register state, and fault record are preserved in the RECOVERY3 external cold-run evidence. The original stop was at IP `0x1fd88d90`, slot 0, on `ld8 r16=[r33],8`. The effective and physical address was `0xffffffffffe1f000`, outside the 512 MiB memory range. PSR.DT was clear and all region registers were zero, so the access used identity addressing. The guest interruption registers were not entered for this failure; the host-side diagnostic was an out-of-range memory exception.

Independent IA-64 disassembly of the accepted EFI image shows the relevant adjacent bundles at RVAs `0x1020` and `0x1030`:

1. The MLX bundle at RVA `0x1020` has `add r36=r36,r1` in slot zero, followed by the combined L+X `movl r37=0xffffffffffe1f000`.
2. The next MIB bundle at RVA `0x1030` begins with `add r37=r37,r1`, followed by `nop.i` and a call to `_relocate`.
3. With `r1=0x1ff8a000`, slot zero rebases `r37` to `0x1fda9000`, the `_DYNAMIC` address at image base plus `RVA 0x57000`.
4. The old cursor value `2` was in range for the next three-instruction bundle, so the executor ran its slot-two call and skipped that add. `_relocate` then dereferenced the unrebased `r33` value and stopped.

This explains the earliest bad transition: after a two-instruction bundle retired, `currentSlot_` remained `2` even though the instruction pointer had advanced. The next bundle's decoded instruction count was three, so the decoder's range check did not recognize the cursor as exhausted. The Intel IA-64 Software Developer's Manual defines bundles as three ordered instruction slots and states that the combined L+X form occupies two slots; the next sequential bundle therefore begins at slot zero. See [Intel IA-64 Architecture Software Developer's Manual, bundle format and instruction groups](https://portal.cs.umbc.edu/help/architecture/24531701.pdf#page=43). This was an emulator instruction-sequencing/bookkeeping defect, not an incorrect EFI table value, PE relocation, firmware call, guest binary, or memory translation.

The complete execution records include the first 13 instructions, raw bytes, register snapshots, decoded types and predicates, RSE/frame state, the call to `_relocate`, the attempted load, and the host diagnostic. RECOVERY3's matching trace is a direct baseline; historical R13 documentation confirms successful execution through `ExitBootServices` and the authentic kernel entry, but the old instruction-level R13 trace is not available for a direct first-13 comparison.

## Production fix and focused regression

`IA64ISAPlugin::execute` now sets `currentSlot_ = 0` in the normal sequential path when retirement advances IP by one 16-byte bundle and invalidates the cached bundle. RFI entry and restart-slot restoration remain in their existing path. The test uses the exact two accepted EFI bundle byte sequences and verifies:

- MLX slot zero rebases `r36` to `0x1fd52000`.
- MLX's combined MOVL loads `r37=0xffffffffffe1f000` and retires to the next bundle with cursor zero.
- The next MIB slot-zero ADD executes and rebases `r37` to `0x1fda9000`.

The test bundles are located in the synthetic EFI handoff range so the function-descriptor probe does not treat ordinary instruction bytes as a descriptor. No guest bytes or EFI image bytes were patched.

## Checkpoint and symbol-map recovery

The accepted historical R29 post-`ExitBootServices` checkpoint is recorded as 574,309,223 bytes, SHA-256 `F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`, one vCPU, 512 MiB, with the checkpoint boundary at cycle `778197459` and raw IP `0x1fd55490`. RECOVERY3's bounded searches covered `E:\CodexArtifacts\guideXOS_Hypervisor`, its recovery directory, `D:\dev`, and `E:\dev`; historical `D:\bkup\os` and `D:\bkup\unsorted` paths were absent, and no backup-drive or NAS location was configured. The original bytes were not located. The distinct older SAL-scan checkpoint, 574,573,085 bytes and SHA-256 `1B862BFC0A23B4DE1D519C2ADE13CAE68EF1820FEDD9225EF5708B0FFF686063`, is also unavailable and is not a substitute. No historical checkpoint has been loaded or modified; the newly generated R4 checkpoint and its provenance are described below.

The exact matching Debian `System.map-3.2.0-4-itanium` was recovered from the Itanium package set. Its 1,595,223 bytes hash to the expected `A1ED660417EE3F5BF0B3701572280F8169131DE470EC94212FB97F192AB4E144`. It is preserved in the RECOVERY4 external evidence folder. The map corresponds to the byte-identical accepted kernel package member. Validated map addresses include `_start=0xa0000001007f7b80`, `start_kernel=0xa000000100a00920`, `rest_init=0xa0000001007f8310`, `kernel_init=0xa000000100a01220`, `kthreadd=0xa0000001000c7cb0`, `copy_process=0xa000000100084fb0`, `bdi_init=0xa000000100186b70`, and `memcpy=0xa00000010040d540`. The decompressed kernel is stripped and has no ELF `.symtab`, so these are package-paired `System.map` symbols rather than a claim of embedded symbol-table validation. `dup_task_struct` is not present as a named entry in this map; if the boot reaches task creation, its execution will need binary-range or call-site validation.

## Regression results

| Check | Result |
|---|---|
| Fresh GNU 15.2 Debug build of `test_isa_plugin` | PASS |
| `test_isa_plugin xunit`, including authentic adjacent-bundle regression | PASS |
| Full `test_isa_plugin` | PASS |
| `test_new_instructions` | PASS |
| EFI memory-map, SAL, and ACPI firmware tests | PASS |
| VM checkpoint and checkpoint context continuation | PASS |
| RSE fault/restart and automatic RSE pressure | PASS |
| IA-64 call-frame return | PASS |
| Interrupt restart, interrupt controller, and processor interrupt block | PASS |
| Single-CPU context switch | PASS |
| `git diff --check` | PASS at implementation stage; rerun before commit |

The first test-fixture attempt exposed a setup issue: its code address was outside the synthetic EFI region, so the emulator's descriptor heuristic interpreted the next bundle bytes as a descriptor. The test now uses an address inside the reserved EFI handoff range. The execution regression then passed without weakening descriptor checks.

The first `test_ia64_interrupt_restart` run also exposed an assertion that expected the old `currentSlot_ == 3` exhausted-bundle sentinel. The regression now asserts cursor zero after sequential retirement and still verifies interrupt entry, IPSR.RI restoration, bundle refetch, RSE/rotation preservation, and the interrupted Linux `memcpy` byte checks. The focused test and all listed suites passed on rerun.

The previously reported MinGW target-link failures persist in this checkout and were rechecked individually. `test_bootstrap` and `test_debugger` fail to link on unresolved Winsock imports from the REST/WebUI server sources (`__imp_WSAStartup`, `__imp_socket`, `__imp_closesocket`, and related symbols). `test_elf_validation` fails to link with missing CPU/plugin implementation symbols. These targets are not counted as passing tests; their complete logs are preserved externally. The registered CTest inventory has 19 cases, but this RECOVERY4 run used the explicitly rebuilt target binaries listed above rather than claiming the full CTest inventory passed.

## Authentic cold continuation and closeout

The completed RECOVERY4 cold run used the recovered ISO, 512 MiB / one vCPU, the same EFI loader and guest identity as RECOVERY3, Enter at cycle 300,000, `GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT=1`, and a 1,000,000,000-cycle handoff bound. The runner was a GNU 15.2 `RelWithDebInfo` build compiled with `-O2 -g` and assertions enabled; its SHA-256 is `7117EAABA342B42184F8173E7A2073E2F9EF41727853864A65DC61FB48580DBF`. The runner source/build identity is recorded in `runner-build-identity.txt`. A slower Debug cold attempt was stopped before the scripted input boundary and produced no checkpoint; it is not counted as guest execution evidence.

The event-driven runner observed the EBS-to-kernel handoff at guest cycle `778197459`: caller raw IP `0x1fd55480`, slot 2, target/checkpoint raw IP `0x1fd55490`, slot 0. The restored EFI telemetry reports `OpenVolume=1`, `File.Open=6`, `File.Read=699`, `File.GetInfo=1`, `File.Close=6`, `GetMemoryMap=1`, `LoadImage=1`, `ExitBootServices=1`, `AllocatePages=2`, and `totalFileBytesRead=0xcfabfb` (13,609,979). `StartImage=0`. The aggregate bytes exceed the accepted compressed `/linux` plus `/initrd.gz` sizes by 2,725 bytes. Per-read EFI records are not serialized in this checkpoint format, so the aggregate is not represented as per-file attribution.

The newly written RECOVERY4 checkpoint is 574,309,223 bytes with SHA-256 `F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`, the exact size and digest recorded for the historical R29 checkpoint. The original historical file was not found during artifact search. This is a newly generated RECOVERY4 artifact whose digest matches the recorded historical identity; it is not claimed to be the retrieved historical file. The runner's in-process control/restore check passed after 2,000,000 cycles on each branch, with equal instruction trace, CPU, RAM, framebuffer, and console. A separate fresh runner process also loaded it successfully and continued 2,000,000 steps with zero failed steps, 10,974 unique instruction addresses, and 3,690 unique bundles; the VM remained `RUNNING` without panic.

The fresh continuation entered the accepted Debian kernel's ELF entry `_start` at raw IP `0x47f7b80` (canonical VMA `0xa0000001007f7b80`) at cycle `778197474`, 15 steps after the checkpoint boundary. At `_start`, the recorded state included `PSR=0x100000000000`, `CFM=PFS=0xfa4`, `RSC=0`, `BSP=BSPSTORE=0x20`, `SP=0x1ffed170`, `r1=0x1ff8a000`, and `r24=0x47f7b80`; the full snapshot is in `linux-symbol-probe-events.txt`. The first observed `start_kernel` entry was at cycle `778394380`, matching the recovered `System.map` address. During the 2,000,000-step continuation, 1,999,985 steps were at or after `_start`; the last recorded IP was raw `0x4a21d60`, canonical `0xa000000100a21d60`.

Before kernel entry, all three file-backed ELF `PT_LOAD` ranges in guest RAM matched the corresponding bytes in the accepted decompressed kernel. The source offsets, guest physical ranges, sizes, and equal SHA-256 values are:

| Segment | Kernel file offset | Guest physical range start | Bytes | Source and guest SHA-256 |
|---|---:|---:|---:|---|
| `PT_LOAD[0]` | `0x10000` | `0x4000000` | 11,833,008 | `16FC15491AE12FF5AD81483F866DB4E8D75A5083FBEA3D26545D7A444C5856FD` |
| `PT_LOAD[1]` | `0xb60000` | `0x4b80000` | 13,376 | `CF0A2CB327F3EF819701DF4F8135C9709060BBACEDA3D292D04AB4FA19E9F6F8` |
| `PT_LOAD[2]` | `0xb70000` | `0x4bc0000` | 1,039,296 | `A8E6E390F9B2A9977AAD08B9066338E388AD30414EC1D920F4DCB9BB7F3CFFB1` |

The requested probe saw `_start` once, `start_kernel` once, and the kernel `memcpy` entry 242 times. It did not see `rest_init`, `kernel_init`, `kthreadd`, `copy_process`, or `bdi_init`. The `memcpy` visits are early-boot activity and do not qualify the historical task-copy path. No parent/child task pair, `mempolicy` bytes, or `pref_node_fork` bytes were captured. No kernel-thread creation, scheduler context switch, or initcall progression is claimed. The highest requested named Linux milestone verified is entry into and execution from `start_kernel`.

The fresh checkpoint, restore records, progress log, symbol probes, ELF memory dumps, source oracles, and test logs are listed and hashed in `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4\IA64_RECOVERY4_EVIDENCE_MANIFEST.md` and `IA64_RECOVERY4_SHA256SUMS.txt`. The checkpoint and captures remain outside Git.

## Required closeout answers

1. **What exactly caused the loader to stop after 13 instructions?** Stale `currentSlot_ == 2` state survived retirement of a two-slot MLX instruction. The next bundle had three slots, so slot zero was skipped; `_DYNAMIC` stayed unrebased and `_relocate` loaded from `0xffffffffffe1f000`.
2. **Was the cause architectural, firmware-related, loading-related, or still unresolved?** It was an emulator CPU instruction-sequencing defect: the next sequential bundle must begin at slot zero. EFI tables, accepted guest artifacts, and PE loading were not the initiating mismatch.
3. **Did the authentic loader reach EFI file services or `ExitBootServices`?** Yes. The restored state reports 699 file reads, one `GetMemoryMap`, and one `ExitBootServices` call.
4. **Was a compatible R29 checkpoint recovered?** No historical file was located. RECOVERY4 generated a new checkpoint whose size and SHA-256 exactly match the recorded R29 identity; the new artifact passed both in-process equivalence and a separate-process restore.
5. **Was the matching Linux `System.map` recovered?** Yes. Its 1,595,223 bytes match SHA-256 `A1ED660417EE3F5BF0B3701572280F8169131DE470EC94212FB97F192AB4E144`.
6. **Did the recovered Debian kernel execute authentic Linux instructions?** Yes. `_start` ran at raw `0x47f7b80`; the restored continuation executed 2,000,000 steps with 1,999,985 at or after `_start`, including a verified `start_kernel` entry.
7. **Was the task-copy path reached and qualified?** No. `copy_process` was not reached, and child `mempolicy`/`pref_node_fork` memory was not examined. The observed `memcpy` calls are not task-copy evidence.
8. **Did a genuine kernel initialization milestone advance?** Yes. `start_kernel` was entered and executed. `rest_init`, `kernel_init`, `kthreadd`, and initcall progression were not observed.
9. **Are reconstructed R33/R34 regression gates still passing?** The focused interrupt/memcpy regression, full `test_isa_plugin`, and all 13 targeted recovery suites passed. Three legacy targets still fail to link under MinGW (`test_bootstrap`, `test_debugger`, and `test_elf_validation`); no full CTest pass is claimed.
10. **What is the smallest remaining task to resume ordinary IA-64 Linux development?** Resume the new post-EBS checkpoint under a bounded symbol/event trace and continue through `rest_init`, `kernel_init`, `kthreadd`, and `copy_process`; then capture the real child task copy and compare `mempolicy` and `pref_node_fork` before making any broader Linux qualification claim.

## Repository closeout

- Starting HEAD: `d9f8904a2e9a297e5309b314b045b216fe5fc402`; at start, local `origin/IA64` and `HEAD` were equal.
- RECOVERY4 implementation, regression, and main report commit: `ef4419f833e8252416df5429c56350aa6e3dbc29`.
- The closeout metadata added to this report is a second local commit. After that closeout commit, the expected final state is a clean `IA64` worktree, `0 behind / 2 ahead` of local `origin/IA64`.
- Nothing is pushed. `.phase` remains `last_completed=IA64-POST-MADT-8`, `next_expected=IA64-POST-MADT-9`.
- The final closeout commit SHA and checksum verification are recorded in the external RECOVERY4 evidence manifest.
