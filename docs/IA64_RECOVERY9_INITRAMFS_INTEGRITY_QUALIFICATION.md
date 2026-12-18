# IA64 RECOVERY9 â€” Authentic initramfs integrity qualification

## Outcome

**`IA64_RECOVERY9_INITRAMFS_UNPACKING_ACCEPTED`**. Authentic Linux unpacked the initramfs and continued initialization. Phase 9 remains open.

## Repository and preservation

The starting branch was `IA64` at `82ab0985d52a37e65cc98f454c839fc00795dcb4`, with a clean worktree matching the local `origin/IA64` tracking ref. The RECOVERY8 report and evidence were reviewed first. Its checkpoint and evidence remain in place. No push, merge, history rewrite or change to `.phase` was made. The implementation commit is `8685ed96b27299a2bc9cfcb691989d717e9b84c6`. The ending branch remains `IA64`, with a clean worktree and two local commits ahead of `origin/IA64`. The report commit is the ending HEAD and can be identified with `git log -1 -- docs/IA64_RECOVERY9_INITRAMFS_INTEGRITY_QUALIFICATION.md`.

The accepted input is `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY8\fixed10-continuation.gxcp`, 574309252 bytes, SHA-256 `1E3675C42C153B14F5AB8E3D191CF1E5837D7B0D388FA6A9AD63DDBDBDDD4A8C`. All new evidence is under `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY9`. The runner uses the accepted R16-q6 guest identity and 512 MiB RAM.

## Baseline and cause

The authenticated checkpoint restored and reproduced `Kernel panic - not syncing: no cpio magic`. The panic caller was `0xa000000100a043c0` in `populate_rootfs`, following `unpack_to_rootfs` and the CPIO header state machine. The built-in archive was being processed at this point. `baseline.runner.log`, `baseline.events.txt` and `baseline.printk.bin` retain the evidence. The runner's host exit code alone is insufficient to detect a guest panic.

The embedded bytes and external gzip were valid. The baseline guest archive dump begins with `070701` and its complete 512 bytes match the host archive. The first incorrect operations were in guest execution. Kernel `fnorm.s1` at `0xa0000001003e7f10` uses FPSR status field 1, which begins after the six trap bits and the 13-bit field 0. The emulator previously extracted fields at seven-bit intervals starting at bit zero. This selected the wrong precision and rounding controls for the integer conversion path. The following Linux `stf8 [r34]=f6` at `0xa0000001003f1830` was decoded as `ld2 r0=[r34]`, so the accumulator was not stored. Correcting both allowed the embedded archive to be parsed.

A separate replay of the starting commit stopped at panic entry and captured raw RAM. The guest `collected` pointer was `0xa000000100acdea8`, 112 bytes into the embedded archive. Its first six bytes were `76 00 00 00 30 37` instead of `070701`. The guest had `name_len=0` and `next_header=0x70`. The first source header specifies a four-byte name and requires the next header at `0x74`. The parser consequently began its 110-byte header at the wrong offset. `baseline-collected-header.bin` contains the 110-byte sample, SHA-256 `F87313109B1D7C535EC955B48318C276867E8D901DB087A6F918A02486D06D17`. The raw capture is `baseline-panic.ram.bin`. The baseline build used the starting commit with read-only runner diagnostics copied in.

The next fault was a stale advanced load in the rootfs dentry lookup path. At `0xa0000001002257a0` an `ld4.a` read a hash-bucket pointer. After the bucket was unlinked, `chk.a.clr` at `0xa0000001002257f0` incorrectly always succeeded. The subsequent `st4.rel.nta` overwrote the low half of the new pointer with stale data. The resulting `__d_lookup` fault occurred at `0xa00000010022be71` with address `0xc16120`. The traces `bucket-writes.txt`, `unlock-trace.restore.log`, `unlock-full.objdump.txt` and `dlookup-trace.restore.log` establish the sequence.

The emulator now models a zero-entry ALAT. Both predicated `chk.a.nc` and `chk.a.clr` branch to their decoded recovery target when the predicate is true. This is a permitted conservative implementation. Advanced loads still perform the load, and recovery code reloads the value. No guest validation or panic path was bypassed.

Reference material includes the [Intel IA-64 application guide](https://www.ece.lsu.edu/ee4720/ia-64.pdf) sections 5.3.4, 7.2 and the advanced-load check instruction descriptions, the [Linux v3.2 initramfs implementation](https://raw.githubusercontent.com/torvalds/linux/v3.2/init/initramfs.c), and the [IA-64 boot parameter definition](https://raw.githubusercontent.com/torvalds/linux/v3.2/arch/ia64/include/asm/system.h). GNU IA-64 objdump disassembly of the authenticated kernel is retained with the traces.

## Payloads and provenance

The recovered Debian 7.11.0 IA-64 installer artifacts are `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY3\payloads\linux.gz` and `initrd.gz`. RECOVERY3 recorded the official Debian archive and signature verification. The accepted R16-q6 checkpoint identity names ISO SHA-256 `6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E`. The standalone R16-q6 ISO was unavailable. The recovered kernel and initrd match its recorded hashes. No replacement payload was used.

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `linux.gz` | 4530130 | `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` |
| Decompressed IA-64 ELF | 13035024 | `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483` |
| Embedded newc | 512 | `6F89D0BD9ECCDB62A2B1DA8516254B3DB0B9AB8E577A66D8C6FCCE9846346BCB` |
| `initrd.gz` | 9077124 | `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B` |
| Decompressed initrd newc | 27942400 | `8535FD57EE74386B451ABA1F518F50CD1EF29F2EC5FB99EAF80671FD77BB5A18` |

The uncompressed embedded archive contains `dev`, `dev/console` and `root`, followed by a trailer. The external gzip contains 907 entries and one trailer, including `init`, device nodes and `sbin/init`. Python gzip decompression and an independent newc parser validate both. The matching kernel is Debian 3.2.0-4-itanium, build 3.2.78-1. Its ELF lacks an embedded IKCONFIG marker. The executed paths demonstrate built-in newc and gzip support, including `CONFIG_BLK_DEV_INITRD` behavior. A complete authenticated kernel configuration was unavailable.

## Handoff and memory

The IA-64 structure is 80 bytes in little-endian order. Its five initial 64-bit fields are command line, EFI system table, EFI map, map length and descriptor size. A 32-bit descriptor version and four 16-bit console fields follow. The 64-bit FPSWA, initrd address and initrd size follow alignment padding.

The restored bytes at physical `0x1fd35000` give command line `0x1fd38fe0`, system table `0x1fdb0000`, map `0x1fd33000`, map length 1000, descriptor size 40 and version 1. The initrd starts at `0x1f44c000` and ends exclusively at `0x1fcf4184`. Linux receives the corresponding region-7 address `0xe00000001f44c000` and length `0x8a8184` at the external `unpack_to_rootfs` entry.

The 25 EFI descriptors are page aligned and nonoverlapping. The initrd and three file-backed kernel load segments are contained in EFI loader data, type 2. Conventional memory is type 7, reserved memory type 0, boot services code/data types 3/4, loader code type 1, ACPI reclaim/NVS types 9/10 and PAL code type 13. The parameter block and map lie in loader-data ranges. The initrd does not overlap the kernel segments or firmware structures. Linux's IA-64 `find_initrd` and reserved-region setup use the supplied physical start and length. The live kernel stack and translation state are separate from the initrd during the observed entry. This audit does not prove every later allocation is safe.

The three RECOVERY4 post-EBS, pre-kernel-entry file-backed kernel segments match the decompressed host ELF byte for byte. The accepted RECOVERY8 checkpoint restored the complete embedded and external archive bytes with matching hashes. At the external unpack entry the guest registers identify the same physical buffer and length. The first 32768-byte guest inflate output at physical `0xd10000` matches the host decompressed prefix, SHA-256 `CF4BB6B6D8FF957AC2A192A8C38CE48734DACF85F639BC2B385BE9D9437CA39D`. The CPIO prefix is `070701`. The full decompressed output was independently parsed on the host. The guest reuses a streaming buffer, so the full guest output was not captured as one contiguous image.

`tools/ia64_initramfs_audit.py` checks the artifact identities, archive layout, boot parameters, descriptor containment, guest dumps and first flush. Results are in `handoff-audit-final.json`. The original cold EFI file-read path was not rerun because the standalone R16-q6 ISO was unavailable. The accepted checkpoint and earlier pre-entry evidence provide the delivery observations.

## Implementation and regression

- Read the selected 13-bit FPSR status field at bit `6 + 13 * sf` for dynamic precision and rounding. Explicit single and double precision remain supported.
- Decode M9 no-update `stf8` before the floating-load fallback.
- Take advanced-load recovery branches with a zero-entry ALAT.
- Decode Linux `fc.i` and use the existing coherent-memory cache-flush path. Its address translation and permission checks remain active.
- Add focused tests for the Linux instruction encodings, FPSR bank selection and rounding, store width and address preservation, and both predicated check variants.
- Extend read-only probes and add the payload audit and replay scripts. The replay can stop at a bundle boundary before a specified address or on a successful userspace step.

The assertion-enabled build used CMake, Ninja and MinGW with `RelWithDebInfo` and `-O2 -g` without `NDEBUG`. All 12 selected CTest cases and four standalone invocations passed. The standalone runs cover the full ISA plugin, interrupt controller, processor interrupt block and single-CPU context switch. The focused instruction tests are included. The historical unrelated bootstrap, debugger and ELF-validation link failures were not included in the selected suite.

The build and test commands below use the evidence directory as `$r`. Logs are `build-qualified.log`, `ctest-qualified.log` and `qualified-<test>.log`.

```powershell
cmake --build "$r\build-asserts" --target ia64_iso_matrix test_ia64_acpi test_isa_plugin test_vm_checkpoint test_new_instructions test_efi_memory_map test_ia64_sal ia64emu_tests test_ia64_checkpoint_context_continuation test_ia64_rse_fault_restart test_ia64_call_frame_return test_ia64_interrupt_restart test_ia64_rse_automatic_pressure test_ia64_interrupt_controller test_ia64_processor_interrupt_block test_ia64_single_cpu_context_switch --parallel 6
ctest --test-dir "$r\build-asserts" -C RelWithDebInfo --output-on-failure -R '^(BasicTests|NewInstructionTests|IA64XUnitDecodeTests|EfiMemoryMapTests|IA64AcpiFirmwareTests|IA64SalTests|VMCheckpointTests|IA64CheckpointContextContinuationTests|IA64RSEFaultRestartTests|IA64CallFrameReturnTests|IA64InterruptRestartTests|IA64AutomaticRSEPressureTests)$'
foreach ($name in @('test_isa_plugin','test_ia64_interrupt_controller','test_ia64_processor_interrupt_block','test_ia64_single_cpu_context_switch')) { & "$r\build-asserts\bin\$name.exe" }
```

## Linux continuation and checkpoint

The authenticated replay stopped at the return from `populate_rootfs`, `0xa000000100a04440`, cycle 1679851443, after 821653982 steps. The external `unpack_to_rootfs` returned zero in `r8`. The guest logged `Unpacking initramfs...` and later `Freeing initrd memory: 8864kB freed`. The built-in archive and external gzip were recognized and parsed, and the kernel continued through rootfs population and subsequent initialization. Evidence is in `unpack-qualified\events.txt`, `runner.log` and `printk.bin`.

The next continuation passed `flush_icache_range` after the `fc.i` fix and progressed through perfmon, audit and quota initialization. It stopped before any `run_init_process`, `init_post` or `do_execve` probe and before any successful userspace step. The new host CPU failure was at kernel VMA `0xa0000001003d9830`, slot 2, cycle 1721130117. The slot bits `0xeeae150780` disassemble with GNU IA-64 objdump as `mux2 r30=r40,0xe1`; the emulator decoded them as unknown. `qualified-frontier.restore.log` and `frontier-disasm.txt` preserve the instruction context. This packed-integer instruction remains unimplemented and is the next recovery frontier. The runner exits zero even when the guest CPU enters its error state, so the terminal-state and trace must be inspected.

The new checkpoint is `unpack-qualified\continuation.gxcp`, 574309252 bytes, SHA-256 `75F702A8F1AD9C2FF94E4E7B1B52323C46C5476747038FE4911601483BC13167`. Separate-process restoration and zero-step serialization produced the identical hash. Independent 1000-step continuations from the original and restored copies produced identical serialized hashes `D953F720C320135A549623F8D58FE51A133476EB320EE6A1C4E847BD3FBE9416` and matching device-state logs. All three initrd dumps matched the original SHA-256. The accepted v2 checkpoint format restored successfully, and the existing checkpoint tests covered applicable v1 compatibility. Results and dumps are in `roundtrip-unpack`.

The final build also passed the round-trip script in `roundtrip-final`. To reproduce the long unpack replay, set `$r` to the RECOVERY9 evidence directory and `$payload` to the RECOVERY3 payload directory. Use a fresh output directory for each run.

```powershell
& .\tools\ia64_recovery9_replay.ps1 -Runner "$r\build-asserts\bin\ia64_iso_matrix.exe" -OutputDirectory "$r\unpack-replay-new" -Steps 822000000 -StopAtIp '0xa000000100a04440' -SaveCheckpoint
& .\tools\ia64_recovery9_roundtrip.ps1 -Runner "$r\build-asserts\bin\ia64_iso_matrix.exe" -Checkpoint "$r\unpack-qualified\continuation.gxcp" -OutputDirectory "$r\roundtrip-new" -Initrd "$payload\initrd.gz"
```

## Acceptance gates

| Gate | Status |
| --- | --- |
| A Repository and baseline | Verified |
| B Payload authentication | Verified for recovered artifacts |
| C IA-64 handoff | Verified for observed ranges |
| D Memory integrity | Verified for complete compressed inputs and first output buffer |
| E Failure analysis | Verified |
| F Correction | Verified by focused tests and replay |
| G Linux continuation | Unpacking and subsequent initialization verified. Init execution and userspace remain unreached. |
| H Checkpoint | Verified by separate-process restoration and deterministic continuation |
| I Regression | 16 of 16 selected invocations passed |
| J Documentation and local Git closure | Committed locally on `IA64` |

Phase 9 remains open.
