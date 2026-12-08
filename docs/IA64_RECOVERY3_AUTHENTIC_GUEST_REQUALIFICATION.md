# IA64-RECOVERY3 — Authentic Guest Requalification

**Date:** 2026-12-07
**Repository:** `D:\dev\guideXOSHypervisor_IA64`
**Branch:** `IA64`
**Starting HEAD:** `17f664dbba8ec121f374df7ebeb3246ab605ec40`
**Primary outcome:** **Outcome B — artifacts reacquired; authentic qualification pending**
**Phase 9:** Open

## Result

The exact Debian 7.11.0 IA-64 DVD bytes and the historically accepted EFI loader, compressed kernel, decompressed kernel, initrd, and `elilo.conf` were reacquired and hash-verified. The R29 ACPI RAM pages were regenerated from checked-in firmware code and match the historical 8 KiB capture byte for byte.

No compatible R29 post-ExitBootServices checkpoint was found. A new cold run from the authenticated DVD loaded the exact EFI image, then stopped after 13 successful instructions at `0x1fd88d90` on an out-of-range load through `r33=0xffffffffffe1f000`. EFI file services and `ExitBootServices` were not reached. Linux did not start, so this run produced no checkpoint and did not reach the task-copy frontier.

The RECOVERY2 restart and memcpy regressions pass on the current source. Those controlled results do not qualify authentic Linux behavior.

## Repository and preservation

- The requested root, `IA64` branch, and starting full HEAD were verified. All three RECOVERY2 commits are present:
  - `8985c38537ceaa8a55a5428cdbfa2c1e8f25ade3`
  - `39e640208e9254f24da8ae9d071c2f6a887e362f`
  - `17f664dbba8ec121f374df7ebeb3246ab605ec40`
- Starting worktree was clean and `IA64` matched `origin/IA64` (0 ahead / 0 behind).
- `.phase` remains `project=guideXOS_Hypervisor`, `last_completed=IA64-POST-MADT-8`, `next_expected=IA64-POST-MADT-9`.
- Ending HEAD, final status, report commit SHA, and push status are recorded in the companion external evidence manifest at `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY3\IA64_RECOVERY3_EVIDENCE_MANIFEST.md`.
- Only this report is added to the repository. Guest media, payloads, checkpoint attempts, and traces remain outside Git. No source or test code was changed, no history was rewritten, and nothing was pushed.

## Artifact search and acquisition

The historical local paths `D:\bkup\os` and `D:\bkup\unsorted` were absent. Targeted searches covered the available `D:\dev`, `E:\dev`, `E:\CodexArtifacts\guideXOS_Hypervisor`, and recovery locations. No original ISO, accepted checkpoint, or `System.map` candidate matching the historical identity was found. No backup-drive or NAS location was configured for this recovery.

The DVD was reacquired from the [official Debian 7.11.0 IA-64 DVD archive](https://cloudfront.debian.net/cdimage/archive/7.11.0/ia64/iso-dvd/). Its signed `SHA256SUMS` file verifies with the Debian CD signing key. The primary fingerprint `DF9B 9C49 EAA9 2984 3258 9D76 DA87 E80D 6294 BE9B` matches Debian's published [CD image verification information](https://www.debian.org/CD/verify). GPG reports a good signature; its local trust database does not certify the key, so the fingerprint was checked against Debian's published value.

| Artifact | Bytes | SHA-256 | Classification and provenance |
|---|---:|---|---|
| `debian-7.11.0-ia64-DVD-1.iso` | 4,695,296,000 | `6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E` | Byte-identical reacquisition; matches historical accepted ISO hash and signed official archive checksum |
| `/BOOT/BOOT.IMG;1` | 33,554,432 | `952E2D093EB9B3443D7BD9DD69F2E238F108716B58491514C146C0EBC2E014BF` | Extracted ISO boot image; no separate historical hash was recorded |
| `bootia64_exact.efi` (`/EFI/BOOT/BOOTIA64.EFI`, also `/ELILO.EFI`) | 378,664 | `D1AE6A8433971EC191B86D40371CDD1CD27E4EB360B5B487089593FC394245DA` | Byte-identical reacquisition; both ISO paths have identical bytes and match the historical loader identity |
| `/linux` (`linux.gz`) | 4,530,130 | `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` | Byte-identical reacquisition; matches the R29/R32 accepted payload hash |
| Decompressed Linux image | 13,035,024 | `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483` | Deterministically decompressed from the recovered gzip; matches the accepted kernel image identity (Debian Linux/ia64 3.2.78-1) |
| `/initrd.gz` | 9,077,124 | `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B` | Byte-identical reacquisition; matches the R29/R32 accepted initrd hash |
| `elilo.conf` | 518 | `4FDF8E74D6857B120327A9F8AAAFFD0DBB9ADE32027519D1AA66A93DBCCB4C70` | Exact ISO extraction; matches the R29 record. Default is `install`, using `/linux` and `/initrd.gz` |
| Matching Linux `System.map` | 1,595,223 | Expected `A1ED660417EE3F5BF0B3701572280F8169131DE470EC94212FB97F192AB4E144` | **Missing**; identity is known from R29, but no matching bytes were found |

The official checksum file is [SHA256SUMS](https://cloudfront.debian.net/cdimage/archive/7.11.0/ia64/iso-dvd/SHA256SUMS); the companion signature and signing key are in the external recovery directory. The ISO and extracted payloads were kept outside the checkout.

## R29 firmware identity

The checked-in `IA64AcpiFirmware.cpp` builder and `tryComputeEfiHandoffLayout(512 MiB)` were used to regenerate the R29 ACPI RAM pages. The result is 8,192 bytes at `0x1fdb3000`, with FACS at `0x1fdb4000`, and its SHA-256 is `4B5F0705C678CD612A3238D2F4350D2650ACAB0FC2A4BC5C2F031571EC1C5251`. It matches the preserved R29 480M capture and the R30 whole-capture record. This is deterministic byte-identical regeneration of the table pages; there is no separate firmware ROM artifact.

| Table | Guest physical address | Bytes | SHA-256 |
|---|---:|---:|---|
| RSDP | `0x1fdb3000` | 36 | `2BF0F7AAC540FE1D23B987A238E1897951FDC234FF77013A67D9EF856B8A2233` |
| RSDT | `0x1fdb3040` | 44 | `53B4649FFEE95839E5AA3471D7E32D72682F0382AF6773BA9F7BE7B57DA15CBF` |
| MADT | `0x1fdb3080` | 60 | `F630C427BF2AD53791ED80106FB355561988AB1BC34CC65916CB83529BCEC38E` |
| XSDT | `0x1fdb30c0` | 52 | `A4C5793F04CF23EC7BDA0C11FFF6181DFDBB912181E4B4E58D7B248928A4168B` |
| FADT | `0x1fdb3100` | 244 | `4B7AAA1C6DCFC69300E83148AB04D07BFE9CEA3E9694600CF2B3FB2C5A5BB491` |
| DSDT | `0x1fdb3200` | 54 | `3DC0D6DF092360F0D65E62118A35D11C37FF32C2A01F91DD8708D167E1BD0B98` |
| FACS | `0x1fdb4000` | 64 | `44341977E5B1AE7E1EE5BE50D27B4881A24DAB6C04801B34945C3E241C68CB9` |
| Full two-page capture | `0x1fdb3000` | 8,192 | `4B5F0705C678CD612A3238D2F4350D2650ACAB0FC2A4BC5C2F031571EC1C5251` |

The firmware table identity and layout are available. A compatible full guest checkpoint and its serialized CPU/RSE/interrupt state are not.

## Checkpoint compatibility and authentic boot

The accepted R29 checkpoint is recorded as `r29-authentic-corrected-firmware-cold.gxcp`, 574,309,223 bytes, SHA-256 `F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592`, one vCPU, 512 MiB, after `ExitBootServices` at cycle `778197459` and raw IP `0x1fd55490`. Its bytes were not found. The older SAL scan checkpoint (`574,573,085` bytes, SHA-256 `1B862BFC0A23B4DE1D519C2ADE13CAE68EF1820FEDD9225EF5708B0FFF686063`) was also not found and was not treated as an R29 substitute.

A cold run was attempted with the recovered ISO, the current `IA64` source at `17f664d`, the R29 512 MiB/one-vCPU layout, `GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT=1`, Enter queued for cycle 300,000, a 1,000,000,000-cycle handoff bound, and the accepted R16 guest identity:

```text
R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;
LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;
INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B
```

The runner loaded the exact EFI image and entered it at `0x1fd53000`. After 13 successful instructions, the next operation at IP `0x1fd88d90`, slot 0, was `ld8 r16 = [r33], 8`; `r33` was `0xffffffffffe1f000`, outside the 512 MiB guest RAM. The run ended before the queued key, with zero EFI protocol/file calls, no `ExitBootServices`, and no Linux entry. A short trace-only replay reproduced the same 13-success/one-failed-step boundary. The checkpoint and checkpoint manifest were not produced.

The full trace, boot trace, native error log, and invocation summary are preserved externally. The fresh Debug matrix build also warns that `applyEliloAddressCompatShim` is defined but unused, and the run has no `EFI_ELILO_ADDRESS_COMPAT` application event. This is a possible difference from the historical launch setup, not a proven cause of the first failed load. No CPU change or guest-byte patch was made from this observation.

**Highest authentic milestone:** exact Debian EFI image extraction and entry into its first 13 IA-64 instructions. No Linux instruction ran. No current compatible Linux checkpoint is available.

## RECOVERY2 behavior and test results

The RECOVERY2 controlled regression remains passing. It verifies the stale-RI control reproduces the R32 displacement, while the corrected production execution path matches uninterrupted memcpy, preserves the null child `mempolicy`, leaves adjacent `pref_node_fork=0xffff0000` in its proper qword, and retains canaries. This is synthetic regression evidence only; the authentic task copy was not executed.

The assertion-enabled GNU 15.2 Debug runtime suites all exited 0:

| Suite | Result |
|---|---|
| Full `test_isa_plugin` | PASS |
| `test_isa_plugin xunit` | PASS |
| `test_new_instructions` | PASS |
| EFI memory-map tests | PASS |
| IA-64 ACPI tests | PASS |
| IA-64 SAL tests | PASS |
| VM checkpoint tests | PASS |
| Checkpoint context continuation | PASS |
| RSE fault/restart | PASS |
| Call-frame return | PASS |
| Automatic RSE pressure | PASS |
| Interrupt controller | PASS |
| Processor interrupt block | PASS |
| Single-CPU context switch | PASS |
| RECOVERY2 interrupt-restart regression | PASS |

The `ia64_iso_matrix` target rebuilt successfully from the current checkout in Debug mode (`-g`; assertions enabled). Adjacent link limitations persist: `test_bootstrap` and `test_debugger` fail to link on unresolved Winsock imports; `test_elf_validation` fails to link on unresolved core symbols. The unlinked targets are not counted as passed. The detailed logs and per-suite exit codes are in the external manifest.

Authentic Linux did not reach `copy_process`, `dup_task_struct`, the task memcpy, `kthreadd`, scheduler activity, or any initcall. Therefore authentic parent/child bytes, `mempolicy`, `pref_node_fork`, kernel-thread creation, `acpi_init`, later FACS initialization, and `init_post` remain unobserved. No new architectural defect is claimed from the loader fault.

## Remaining Phase 9 gates and next work

1. Reproduce the accepted R29 handoff using a compatible authentic checkpoint or a cold run that reaches `ExitBootServices` with the current source and the historically accepted launch configuration. Resolve the loader-entry discrepancy before attributing it to CPU semantics.
2. Restore from the compatible checkpoint with current R33/R34 code, confirm checkpoint identity and continuation equivalence, then capture the authentic task-copy arguments and relevant parent/child memory.
3. Verify the child bytes, `mempolicy`, adjacent `pref_node_fork`, source/destination increments, and return; observe `copy_process`, `kthreadd`, task switches, and subsequent initcalls.
4. Continue the later ACPI/FACS and userspace gates separately. Phase 9 remains open.

The smallest remaining prerequisite before ordinary IA-64 feature work is a valid authentic Linux state at the R29 post-ExitBootServices frontier. The accepted checkpoint bytes or a successful cold handoff are needed before the requested authentic task-copy qualification can begin.

## Required answers

1. **Was the original Debian IA-64 ISO recovered byte-for-byte?** Yes. A byte-identical copy was reacquired from Debian's official archive and matches the historical SHA-256. The historical local file itself was absent.
2. **Were the exact EFI loader, Linux payload, and initrd recovered?** Yes. Loader, compressed kernel, decompressed image, and initrd match their accepted hashes. The matching `System.map` remains missing.
3. **Is the accepted R29 firmware available or reproducible?** The R29 ACPI RAM pages are reproducibly generated and byte-match the historical capture, including the FACS at `0x1fdb4000`.
4. **Is an authentic Linux checkpoint available and compatible?** No. The accepted R29 checkpoint was not found, and the new cold attempt stopped before producing one.
5. **Does the reconstructed interrupt-restart implementation still pass all required regressions?** Yes. All 15 listed runtime suites passed, including the focused interrupt-restart/memcpy regression.
6. **Did authentic Linux execute the repaired task copy?** No. Linux entry was not reached.
7. **Did the child mempolicy and adjacent fields remain correct?** They pass in the controlled regression; authentic child bytes were not observed.
8. **Did kernel-thread creation or initcall progression advance?** No. Neither was reached.
9. **What is the highest genuinely qualified Linux milestone?** None. The run reached the authentic EFI loader entry and executed 13 instructions, but no Linux instruction.
10. **What is the smallest remaining requirement before ordinary IA-64 Hypervisor development can resume?** Obtain a compatible authentic Linux checkpoint at the R29 post-EBS frontier or make a verified cold run reach that frontier, then complete the authentic task-copy byte comparison.

The external evidence manifest records artifact and evidence hashes, the final local commit SHA, ending worktree status, and that no push occurred.
