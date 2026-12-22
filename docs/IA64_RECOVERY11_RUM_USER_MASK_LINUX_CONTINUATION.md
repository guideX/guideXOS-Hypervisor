# IA64 RECOVERY11 — RUM user-mask qualification

## Outcome

**D — New architectural blocker.** The original Debian kernel executed `rum 0x8` correctly and continued to the init-launch path. The subsequent `break.i 0x100000` at the same bundle is decoded as a no-op. Linux eventually reports that it cannot execute `/init` and panics with “No init found.” No authentic userspace instruction was established. Phase 9 remains open.

## Repository and provenance

The repository was `D:\dev\guideXOSHypervisor_IA64`, on `IA64`, initially at `22112af0519d55cf360e0f4d8a6d089ec00b7b55`. The RECOVERY10 implementation `795c224b7158d73bfc0d2aeaa8e629ed48aca83c` was an ancestor. Its report and accepted checkpoint identities were checked. The initial worktree had no tracked, untracked or ignored changes, and the branch was ahead of `origin/IA64` by 2 and behind by 0. No existing RECOVERY11 work was found.

The implementation commit is `ae7c910aa69a537594bba632bc8bc2a41c32caed`. The ending HEAD is the commit containing this report, available with `git log -1 -- docs/IA64_RECOVERY11_RUM_USER_MASK_LINUX_CONTINUATION.md`. After the report commit, the worktree is clean and the branch is ahead by 4 and behind by 0. The external closeout record gives the full ending SHA. No push or history rewrite was performed. `.phase` remains unchanged with `last_completed=IA64-POST-MADT-8` and `next_expected=IA64-POST-MADT-9`.

The accepted inputs below were rehashed. The standalone ISO was unavailable, so the checkpoint's accepted guest identity and the separately authenticated payloads establish provenance.

| Input | SHA-256 |
| --- | --- |
| RECOVERY10 post-mux2 checkpoint | `3E169DE2EF8770F3F6063B10004835E475A1A0CE5589C0FCDF4E348024C322DA` |
| RECOVERY10 qualified replay checkpoint | `0E2DFAC1B03F5DA64757A90F1416412132CB475756106924C2584CB4A807807D` |
| RECOVERY9 checkpoint | `75F702A8F1AD9C2FF94E4E7B1B52323C46C5476747038FE4911601483BC13167` |
| RECOVERY3 linux.gz | `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` |
| RECOVERY3 initrd.gz | `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B` |
| RECOVERY3 bootia64_exact.efi | `D1AE6A8433971EC191B86D40371CDD1CD27E4EB360B5B487089593FC394245DA` |
| Decompressed kernel ELF | `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483` |
| Original RECOVERY10 runner | `DAA1172121958CBD0997D2F324EA1C9F955E11F3A77709F2BD9EE098306A66DB` |
| Final RECOVERY11 runner | `C8940DC7473C864377663D226B2BB8DE8D0075F3BD2DB1D3A8C0E4A02FE85E56` |

## Architecture and correction

The [Intel Volume 3 instruction reference](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-vol-3-manual.pdf) defines `rum` as Reset User Mask. The [Intel Volume 2 system architecture](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-software-developer-rev-2-3-vol-2-manual.pdf) defines PSR fields, instruction-group serialization and alignment behavior.

The original runner stopped at `0xa00000010000b8a0`, slot 0, with a host CPU execution error. The authentic MII bundle is `004000000500f0480010480000000008`. GNU disassembly identifies `rum 0x8`, `mov r15=1033`, and `break.i 0x100000`. The raw first slot is `0x28000200`. Predicate `p0` is true, CPL is 0, PSR is `0x1210085a6008`, PSR.um is `0x8` and PSR.sp is 1.

The M-unit decoder lacked the M44 user-mask forms. The immediate and predicate were never executed. The new decoder distinguishes `sum` and `rum` from `ssm` and `rsm`, extracts imm24 from bits 26:6, 32:31 and 36, and takes qp from bits 5:0. Execution uses the shared PSR, permits all CPLs, checks the predicate before instruction-specific faults, and faults on reserved mask bits. Defined fields are be, up, ac, mfl and mfh in bits 1–5. PSR.sp protects up in bit 2 from modification. The selected permitted fields alone are changed. The user-mask moves use the same PSR and preserve system fields.

Mask changes are synchronous and visible to the next instruction group. Dependencies within one group remain subject to architectural ordering requirements. Reserved-field, NaT and alignment faults enter the guest exception path with the faulting slot saved for `rfi`. The alignment profile permits ordinary unaligned accesses within a 4 KiB page when ac is clear, faults on page-crossing unaligned accesses, and always requires natural alignment for semaphore operations. Address translation remains in the existing data path.

Production changes cover the M-unit decoder, instruction execution and disassembly, shared fault representation and ISA exception delivery. Focused tests cover mask and PSR interactions and restart. An existing spill test now uses an aligned out-of-bounds address to keep its original fault condition independent of alignment.

## Independent and regression qualification

GNU IA-64 Binutils 2.40 assembled 830 MII bundles covering all low six-bit masks, selected high reserved bits, predicates p0/p7/p63, four mask instructions and two PSR moves. All 830 raw slots matched independent encoding expectations. The assembler issued dependency warnings for the generated sequence. `mask-vectors.s`, `.o`, `.bin`, `assembler.log` and `assembler-verify-final.json` retain the evidence.

Focused Debug and optimized Release instruction tests passed with assertions enabled. The Release build used `-O2 -g` without `NDEBUG`, reusing unchanged RECOVERY10 objects and rebuilding changed sources. The selected 12 CTest cases and four standalone invocations passed. The full `test_isa_plugin` passed. Coverage includes PSR reads, `sum/rsm/ssm`, `mux2`, `.unc`, `xchg8`, MLX sequencing, interrupt restart and `rfi`, RSE/CFM/PFS, NaT/RNAT, context switching, checkpoints, EFI/PAL/SAL and ACPI. The historical bootstrap, debugger and ELF-validation targets were not tested. Full CTest was not run.

Seven deliberate defects were rejected by the focused tests, covering wrong ac, protected up, an unselected bit, predication, reserved fields, rsm aliasing and the restart slot. The mutation logs retain the failures.

## Authentic continuation

The original runner reproduced the failure from the qualified replay checkpoint. The corrected runner restored the accepted post-mux2 checkpoint with 512 MiB RAM, strict recovery and `GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT=1`. Read-only probes and memory dumps captured the original guest. No guest state was advanced artificially.

At cycle 1728451573, slot 0, PSR was `0x1210085a6008`. At cycle 1728451574, slot 1 at the same IP, PSR was `0x1210085a6000`. Only bit 3 changed. Slot 1 wrote r15=1033, and the next bundle was reached at `0xa00000010000b8b0`, slot 0, cycle 1728451576. The 49,000,000-step replay reached further kernel initialization. The runner reported 76,938 unique instruction locations and 25,826 unique bundles. These are counts of observed locations and steps, with no independent retirement counter. The runner exited zero and reported `RUNNING panic=no` for the VM, while the guest's printk buffer and panic probe recorded a Linux panic.

Linux unpacked the initramfs, freed initrd memory, freed unused kernel memory and attempted `/init`. Its printk buffer reports “Failed to execute /init” and “No init found.” No user-mode instruction, executable identity or user-mode completion was verified.

The first identified incorrect transition is at `0xa00000010000b8a0`, slot 2, raw `0x1000000000`. GNU identifies `break.i 0x100000`; a production-decoder probe returns `NOP`. The next observed position is `0xa00000010000b8b0`, slot 0, with r8 and r10 unchanged. The bundle returns to `0xa00000010081a1d0` without entering a break handler. The no-op performs no data access or write. `next-blocker.json` records the sampled CPU states. The probe does not establish a task ID or a complete memory-access trace. The observed defect is sufficient to invalidate this call's execution. Its contribution to the eventual panic and any other init failures still require investigation.

## Checkpoints and evidence

The new `post-rum/continuation.gxcp` was saved after three steps at `0xa00000010000b8b0`, slot 0. Its SHA-256 is `24FE2F750B9CE5283D9589DB0D853B477C66CAA42FB222D6A011AA515CE67E2E`. Independent zero-step restoration produced the same hash. Independent 1,000-step continuations from the source and restored checkpoint both produced `71AA9222524467B44D40C5696C1179C8908244CE69F50B98E40A3F04BB458A58`. The dumped initrd matched the accepted SHA-256. No checkpoint format change was made.

Evidence is under `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY11`. `SHA256SUMS.txt` covers selected evidence files and the final runner. `inputs-sha256.json` records the accepted inputs. `manifest-verification.txt` records successful verification. Large snapshots, logs and binaries remain outside Git. The tracked SHA-256 summary lists the principal artifacts.

## Reproduction

Use the assertion-enabled runner in the evidence directory and fresh output paths. The scripts refuse existing output directories.

```powershell
$r = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY11'
$old = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY10'
python tools/ia64_recovery11_verify.py --verify "$r\mask-vectors.bin"
python tools/ia64_recovery11_verify.py --guest-log "$r\authentic-continuation\runner.log" --bundle "$r\authentic-continuation\rum-bundle.bin"
python tools/ia64_recovery11_replay.py --runner "$r\build-release\bin\ia64_iso_matrix_final.exe" --checkpoint "$old\post-mux2\continuation.gxcp" --identity post-mux2 --output "$r\replay-new" --steps 49000000 --probe-ip 0xa00000010081a1d0
```

The assembler commands and version are in `assemble-vectors.sh` and `assembler.log`. The selected regression matrix uses the following command on the prepared build, followed by the standalone `test_isa_plugin`, `test_ia64_interrupt_controller`, `test_ia64_processor_interrupt_block` and `test_ia64_single_cpu_context_switch` executables.

```powershell
ctest --test-dir "$r\build-release" --output-on-failure -R '^(BasicTests|NewInstructionTests|IA64XUnitDecodeTests|EfiMemoryMapTests|IA64AcpiFirmwareTests|IA64SalTests|VMCheckpointTests|IA64CheckpointContextContinuationTests|IA64RSEFaultRestartTests|IA64CallFrameReturnTests|IA64InterruptRestartTests|IA64AutomaticRSEPressureTests)$'
```

Inspect the runner's terminal state and guest printk even if the process exits zero.

## RECOVERY12

Qualify I-unit `break.i` decoding and architectural exception delivery at kernel privilege, including immediate extraction, predication, saved slot and restart. Distinguish the guest break vector from any host syscall dispatch shortcut. Replay the authenticated checkpoint and inspect the init-launch return path and executable loading. Phase 9 still requires verified user-mode execution and the remaining acceptance gates.
