# MIPS64-36 — CP0 Config2 and authenticated OpenWrt continuation

## Result

**Outcome A — complete.** CP0 Config2 is implemented as a fixed, read-only capability value of `0x00000000`; Config1.M now advertises it. Encoded tests, production-Malta execution, deterministic snapshot replay, the full MIPS64 regression set, selected cross-ISA regressions, and production linkage all passed. The accepted MIPS64 marker is advanced to MIPS64-36 in the same local commit as this report and its trace.

## Repository and baseline

The checkout is `D:\dev\guideXOSHypervisor_MIPS64`, branch `MIPS64`. Work began at full HEAD `85e2aa4950afc3dac5364d7536034d6d25fd6143`, with upstream divergence 0 ahead / 0 behind. `.phase-mips64` recorded MIPS64-35 complete and MIPS64-36 next. The pre-existing untracked `build-mips64-phase34-review/` and its ignored build outputs were preserved. The separate `.phase` IA-64 marker and all IA-64 source remain unchanged. No Git topology change or push was made.

Before implementation, the inherited MIPS64 CTest set passed 63/63. The accepted [Phase 29 Config0/Config1 report](MIPS64_PHASE29_CP0_CONFIG0_LINUX_CONTINUATION.md) and [Phase 35 DCLZ report](MIPS64_PHASE35_DCLZ_LINUX_CONTINUATION.md) were reviewed. Phase 35 recorded DCLZ word `0x70421024` at `0xffffffff8010c384`, source `0x000000ffffffe000`, result `0x18` (24 leading zeroes), retirement 158,522, and total retirement 158,635 at the then-unsupported Config2 access. Its accepted [119-record trace](artifacts/openwrt_malta_be64_dclz_phase35.jsonl) remains unchanged (34,246 bytes; SHA-256 `730a318e8573fc3304550ac6c370a2e1146acaf48b540a6f45bb8f9d4861e23f`).

The unchanged authenticated guest is OpenWrt 24.10.4 Malta BE64, Linux 6.6.110, ELF64 big-endian MIPS64r2. The file at `E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-35\openwrt-24.10.4-malta-be64-vmlinux.elf` is 11,013,776 bytes, entry `0xffffffff80917670`, SHA-256 `1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc`. The on-disk hash was verified immediately before authentic execution. The production Malta ROM/PROM handoff and 256 MiB RAM configuration were retained; the ELF was not modified or committed.

## Configuration-chain audit

The previous Phase 35 frontier was PA `0x000113e4c`, PC `0xffffffff80113e4c`, bytes `40 02 80 02`, word `0x40028002`: `MFC0 $v0,$16,2`. Before implementation, this encoded read produced the typed `Cp0Violation`; it did not take guest exception entry. The original pre-change Config0 was `0x8000c483`; Config1 was `0x1e000000`, whose M bit was zero.

The source and encoded `MFC0 Config1` agreed with the Phase 29 report: `mips64Config1()` returned 15 in the MMU-size field for 16 TLB entries and left M clear. The source history traces that choice to Phase 29's local change in commit `6ff06b86847ea0e45b29ad07cfdc22c1d4e786f4`. Making Config2 readable while Config1.M remained zero would have advertised it as absent, so the capability chain needed correction. Config1 is now `0x9e000000`: it preserves the TLB-size field and sets M. Config0 remains unchanged at `0x8000c483` in big-endian mode (`0x80004483` little-endian); PRId remains `0x00018900`.

This causes the **earliest intentional guest divergence** at PC `0xffffffff8010b9d0`, PA `0x00010b9d0`, word `0x40028001` (`MFC0 $v0,$16,1`). Historically that read returned `0x000000001e000000` after MFC0 sign extension; it now returns `0xffffffff9e000000`. The trace marks this as `intentional_config1_capability_divergence`. The authentic reset-to-frontier replay was rerun from the beginning. Later instruction windows can shift because Linux now follows the newly advertised configuration path; no byte-for-byte identity is claimed beyond that first changed result.

Linux's pinned MIPS CPU probe code decodes Config1.M, reads Config2 when present, and continues the Config.M discovery sequence; the guest's new early Config2 read matches that path. In this reset replay, the first Config2 access is PC `0xffffffff8010ba8c`, PA `0x00010ba8c`, bytes `40 02 80 02`, word `0x40028002`. The stripped kernel image does not retain enough symbol information to name the exact guest function at that PC, so the call-path attribution is based on the encoded reads and the matching Linux probe logic. Linux later performs the separate direct Config2 read at the historical PC `0xffffffff80113e4c`, after Config0 at `0xffffffff80113e40`; both Config2 reads return zero.

The complete implemented chain is:

| Register | Value | Presence meaning |
| --- | ---: | --- |
| Config0 | `0x8000c483` | M=1, Config1 exists |
| Config1 | `0x9e000000` | M=1, Config2 exists; MMU size field=15 (16 entries) |
| Config2 | `0x00000000` | M=0, Config3 absent; cache/control fields zero |

This agrees with the MIPS64 PRA Config1/Config2 presence rules and Linux's normal probe sequence. QEMU's `5KEc` profile is only a reference point: despite sharing PRId `0x00018900`, it advertises additional cache and Config3 capabilities. Those capabilities are not copied into this smaller guideXOS CPU profile.

## Config2 value and CP0 behavior

Config2 is CP0 register 16, select 2. The authentic word decodes independently as COP0 opcode `0x10`, MFC0 subtype `rs=0`, destination `$v0` (`rt=2`), `rd=16`, `sel=2`, and reserved bits 10:3 equal zero.

The current CPU subset has no modeled secondary or tertiary cache arrays, associated geometry, or established Config3 implementation. Its truthful fixed Config2 value is therefore `0x00000000`:

| Field | Bits | Reported value and interpretation |
| --- | --- | --- |
| M | 31 | 0: no Config3 |
| TU | 30:28 | 0: optional tertiary control absent |
| TS / TL / TA | 27:24 / 23:20 / 19:16 | 0 / 0 / 0; TL=0 means no L3, so geometry is not populated-cache geometry |
| SU | 15:12 | 0: optional secondary control absent |
| SS / SL / SA | 11:8 / 7:4 / 3:0 | 0 / 0 / 0; SL=0 means no L2, so geometry is not populated-cache geometry |

The sets and associativity encodings are not independently interpreted as absence; the zero line-size fields are the cache-absence indicators. Config0.K0 cacheability is not evidence of a physical L2/L3 array.

`readCp0()` returns this constant through the existing CP0 path; it adds no mutable state. MFC0 keeps its normal 32-bit sign-extension semantics, while DMFC0 retains the emulator's established treatment of 32-bit CP0 registers. Kernel-mode reads succeed and user-mode access remains privileged. Repeated reads and reset are stable. MTC0 and DMTC0 writes to Config2 remain rejected under the existing typed `Cp0Violation` policy: TU/SU controls are not implemented, and no guest exception entry or writable cache geometry is claimed. Unknown Config selectors, including Config3, remain unsupported.

## Encoded tests and replay

The new `test_mips64_config2` CMake/CTest target exercises the exact Linux word as well as field decode, presence chain, independent expected values, Config0/Config1 preservation, Config2 M, absent-cache line sizes, control/write policy, unsupported selectors, sign extension, `$zero`, both endian modes, kernel/user privilege, reset and repeated-read stability, isolation, normal PC/Count/retirement, delay slots, GPR/HI/LO/CP0/RAM/TLB/reservation/interrupt preservation, CPU serialization, and synthetic and production-VM snapshots. It also checks transactional rejection of invalid snapshots. The target reported **768 passed, 0 failed**. The updated `test_mips64_config0` reported **530 passed, 0 failed**.

Snapshot formats are unchanged: full VM `GXM64SNP` v3, CPU v6 (1,001 bytes), memory v2, UART v4, IRQ routing v1. Synthetic Config0/Config1/Config2 chain replay, one-step Config2 replay, branch-delay replay, reset, and malformed-snapshot rejection passed. The authentic checkpoint immediately before Config2 also replayed the instruction and the complete bounded continuation deterministically. Both snapshots validate integrity and their CPU, RAM, device, interrupt, scheduler, and guest-facing VM state compare equal. `GuestConsoleSink::CommitRestore` advances a host-side console generation epoch on each restore; that field is deliberately different (one-step 0→1, full continuation 1→2), so integrity checksums differ. The trace names and records this restore-epoch delta instead of claiming identical serialized checksums.

## Authentic Linux continuation

At the first Config2 prestate, `$v0` was `0xffffffff9e000000`; Status was `0x00400080`, Cause/EPC/BadVAddr were zero, EBase was `0x80000000`, and Count, VM cycles, and retired instructions were each 158,271. Kernel mode was active and no branch delay was armed. The full VM checkpoint validated before execution. Config2 MFC0 retired normally: `$v0` became `0`, PC advanced from `0xffffffff8010ba8c` to `0xffffffff8010ba90`, and Count, VM cycles, and retirement each advanced to 158,272. No unrelated GPR changed and no guest exception occurred.

The run then continued from the post-Config2 state for exactly 1,000,000 additional attempts, all of which retired. At the bounded end, total retirement, Count, and cycles were 1,158,272. The stop reason was the deterministic instruction budget at PC/PA `0xffffffff80b44ec8` / `0x000b44ec8`, where the fetched word was `0x1000ffff`, independently decoded as `BEQ $zero,$zero,-1` targeting itself; its delay-slot word is NOP `0x00000000`. The branch had not yet executed and delay state was clear. No unsupported instruction or architectural exception occurred in this window. This is a bounded continuation result, not a claim of full Linux boot.

At the bounded stop Config0/Config1/Config2 remained `0x8000c483` / `0x9e000000` / `0x00000000`, presence chain `1→1→0`. Reservation was invalid, hardware interrupt-line mask was zero, UART TX and RX and console byte/sequence counts were zero. MMIO counters are not instrumented, so no MMIO activity claim is made. Cause, EPC, BadVAddr, and Status remained unchanged.

The final [Phase 36 JSONL trace](artifacts/openwrt_malta_be64_config2_phase36.jsonl) has 17 valid records, 6,283 bytes, SHA-256 `b32162200a973472bc4ba394c58996ce7ed380560540be5923243400da421d5a`. It contains the authenticated ELF identity, historical Phase 35 baseline, Config1 divergence, both Config2 accesses, Config2 retirement, snapshots, DCLZ overlap, and bounded continuation. The accepted Phase 35 trace and its report were not edited. A separate pre-change baseline replay remains outside the repository at `E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-36\openwrt_baseline_config_chain_phase36_replay.jsonl` (11 records, 3,611 bytes, SHA-256 `73bde2ef4c3334503e7c2b06a8dc090c2c8296989b5c599891746af93780f398`).

## Build, regressions, and references

The affected test targets and production `ia64emu.exe` were built from the current source. The production binary is 10,296,759 bytes. Symbol and disassembly inspection confirmed that production-linked `Mips64Cpu::readCp0()` handles selector 2 and calls `mips64Config2()`, which returns zero. All **64/64 MIPS64 CTest suites** passed, including Config0, Config2, DCLZ, CP0, TLB/MMU, Malta, snapshots, and interrupt regressions. The requested cross-ISA suites (BasicTests, NewInstructionTests, EfiMemoryMapTests, IA64SalTests, VMCheckpointTests, and RiscVDecoderSmokeTest) passed **6/6**. The aggregate all-target build was not used because the repository has an unrelated known MinGW Winsock link failure in `debug_harness.exe`; no unrelated networking or IA-64 source was changed.

Architecture and implementation references:

- [MIPS64 Privileged Resource Architecture, Volume III, Revision 2.50](https://0x04.net/~mwk/doc/mips/MD00091-2B-MIPS64PRA-AFP-02.50.pdf), §§8.27–8.29 (Config1–Config3).
- [Linux v6.6.110 MIPS CPU probe](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/kernel/cpu-probe.c), `decode_config1()`, `decode_config2()`, and `decode_configs()`.
- [Linux v6.6.110 MIPS secondary-cache discovery](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/mm/sc-mips.c).
- [QEMU MIPS CPU definitions](https://gitlab.com/qemu-project/qemu/-/blob/master/target/mips/cpu-defs.c.inc), consulted for comparison only; its 5KEc configuration advertises a larger capability set.

## Remaining limits and MIPS64-37

This phase implements fixed Config2 reporting only. It does not add cache arrays, L2/L3 geometry, optional TU/SU controls, Config3, or a full cache-coherence model. Full Linux boot remains unverified, MMIO observations are unavailable, and the million-instruction window ended at a guest self-branch rather than a new unsupported instruction. MIPS64-37 should begin from the accepted bounded trace and independently inspect the next Linux boot milestone or newly reachable instruction frontier, adding only the specific architectural behavior supported by the CPU and Malta models. Revisit Config3 only if Linux reaches it and the capability is deliberately implemented; do not expand cache/platform claims without corresponding models.
