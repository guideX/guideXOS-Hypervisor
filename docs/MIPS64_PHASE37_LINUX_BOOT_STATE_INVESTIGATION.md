# MIPS64-37 Linux Boot-State Investigation

Date: 2026-12-12

Classification: **Outcome B — bounded investigation completed; loop owner and cause unresolved**

## Result

The authenticated OpenWrt Malta BE64 kernel reaches an unconditional two-instruction loop in executable `.init.text` at guest PC `0xffffffff80b44ec8`. The first entry is at retirement 158,718, reached through an observed branch and its delay slot. The loop was not exited during a bounded 4,096-retirement observation. That observation found no interrupt, exception, data access, MMIO access, UART output, or guest-state mutation beyond PC/delay bookkeeping and advancing counters/time.

The address belongs to initialized ELF code and its bytes match the loaded image. At the time of the original investigation, no matching `System.map` or debug-symbol artifact was available. R1 later recovered the official debug archive, but its linked layout does not match the authenticated ELF, so the instruction owner and purpose of the loop remain unknown. The data does not establish an idle path, fatal stop, missing device response, or prior emulator defect. No guest or production execution behavior was changed, and `.phase-mips64` remains at MIPS64-36 complete / MIPS64-37 next.

## Repository and phase preflight

- Checkout: `D:\dev\guideXOSHypervisor_MIPS64`
- Branch: `MIPS64`; upstream: `origin/MIPS64`; divergence: 0 behind, 1 ahead.
- Starting and ending HEAD: `4dbd35ff17880132d85732e0dbbc8afd172cfff4`.
- `.phase-mips64`: `last_completed=MIPS64-36`, `next_expected=MIPS64-37`.
- Historical Phase 29, 35 and 36 reports and the accepted Phase 36 trace were reviewed. The accepted trace SHA-256 is `b32162200a973472bc4ba394c58996ce7ed380560540be5923243400da421d5a`.
- Existing untracked `build-mips64-phase34-review/` was preserved. No branch or Git topology changes were made. The IA-64 `.phase` marker was not modified.

## Authenticated kernel and ELF provenance

The run used the unchanged OpenWrt 24.10.4 / Linux 6.6.110 Malta BE64 kernel, ELF64 big-endian MIPS64r2, with the existing production Malta ROM/PROM handoff and 256 MiB guest RAM.

| Property | Verified value |
|---|---|
| ELF | `E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-35\openwrt-24.10.4-malta-be64-vmlinux.elf` |
| File size | 11,013,776 bytes |
| SHA-256 | `1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc` |
| Entry | `0xffffffff80917670` |
| ELF type | ET_EXEC; no relocation section found |
| Load segment | PT_LOAD VA `0xffffffff80100000`, file offset `0x1000`, file size `0xa7f9b0`, memory size `0xac93d4` |
| Loop section | `.init.text`, VA `0xffffffff80b42000`, file offset `0xa43000`, size `0x2887c`, flags AX |
| Loop PC / physical fetch | VA `0xffffffff80b44ec8` / PA `0x000b44ec8` |
| ELF file offset | `0xa45ec8` |

The original bytes at the loop PC and the initially loaded guest RAM bytes are both `10 00 ff ff 00 00 00 00`. After the bounded loop run, the bytes still match the ELF. The first word is `0x1000ffff`; the delay-slot word is `0x00000000`. The authenticated ELF has no symbol table. The initial investigation found no matching `System.map` or debug-symbol file; R1's recovered debug ELF is not an address-for-address match. The PC is inside a PT_LOAD segment and executable `.init.text`, so this is not execution from an unmapped or non-executable data region. No function name is inferred from the address.

The accepted Config chain is preserved: Config0 was `0x8000c483`, Config1 was `0x9e000000` with M set, and the first Config2 read at `0xffffffff8010ba8c` fetched `0x40028002` and returned zero. Its post-read snapshot at retirement 158,272 validated as format v3 with CPU v6, memory v2, UART v4, and IRQ-routing v1.

## First loop entry and branch mechanics

The final instruction is BEQ with `rs=0`, `rt=0`, and signed immediate `-1`. Its target is `PC + 4 + (-1 * 4) = PC`. The next word is NOP. The observed repeated sequence is therefore:

```asm
0xffffffff80b44ec8: beq  $zero, $zero, -1
0xffffffff80b44ecc: nop
```

The first entry occurred after **158,718 retired instructions**. The 512-instruction pre-entry history window contained 504 distinct PCs; the JSONL artifact retains the latest 384 distinct-PC records. The immediate predecessor and transfer were:

| Retirement | PC | Raw word | Decode / effect |
|---:|---|---|---|
| 158,714 | `0xffffffff80b44dd4` | `0x2c420003` | `sltiu $2, $2, 3` |
| 158,715 | `0xffffffff80b44dd8` | `0x1440000e` | `bne $2, $zero, 14`; `$v0=0`, so it is not taken and falls through to `0xffffffff80b44de0` after its delay slot |
| 158,716 | `0xffffffff80b44ddc` | `0x24060800` | Delay slot: `addiu $6, $zero, 0x0800` |
| 158,717 | `0xffffffff80b44de0` | `0x10000039` | `beq $zero, $zero, 57`; its delayed target is `0xffffffff80b44ec8` |
| 158,718 | `0xffffffff80b44de4` | `0x00000000` | Delay slot: NOP; PC becomes `0xffffffff80b44ec8` |

At entry `$ra=0xffffffff80b44cd0` and `$sp=0xffffffff80a6bd60`. The trace records branch-delay state before and after each step. The BNE at `0xffffffff80b44cdc` was taken to the `0xffffffff80b44dd4` path; after `sltiu` clears `$v0`, the later BNE at `0xffffffff80b44dd8` is not taken. The branch at `0xffffffff80b44de0` then transfers unconditionally to the loop. This establishes the control path but not why the kernel selected it.

Immediately before the transfer branch, a valid full VM snapshot was captured at retirement 158,716. A second valid full VM snapshot was captured at the self-branch PC before its first retirement, at 158,718. The post-Config2 checkpoint was captured at PC `0xffffffff8010ba8c`, retirement 158,272. The bounded loop snapshot replay then reproduced the 4,096-step ending guest state.

The Phase 36 run retired 1,000,000 instructions after the first Config2 read. Entry into this loop is 446 retirements after that checkpoint, so **999,554** of Phase 36's additional retirements were inside this loop, or 499,777 BEQ/NOP pairs. Those repeated retirements were not further initialization progress.

## Loop observation and guest-visible state

The diagnostic observed 4,096 instructions beginning at the first self-branch. It retired 2,048 branch instructions and 2,048 delay-slot NOPs across exactly two PCs. It stopped at the requested observation bound and did not leave the loop.

| State | At loop entry | After 4,096 loop instructions |
|---|---:|---:|
| PC at checkpoint | `0xffffffff80b44ec8` | `0xffffffff80b44ec8` |
| CP0 Status | `0x0000000000400080` | same |
| CP0 Cause | `0x0000000000000000` | same |
| CP0 EPC / ErrorEPC | zero / zero | same |
| CP0 Count | 158,718 | 162,814 |
| CP0 Compare | 0 | 0 |
| VM cycles | 158,718 | 162,814 |
| Status IE / EXL / ERL | 0 / 0 / 0 | unchanged |
| Status IM mask | `0x0000` | unchanged |
| Cause pending IP bits / TI | `0x0000` / 0 | unchanged |
| Hardware interrupt lines | none asserted | none asserted |
| Interrupts / exceptions delivered in loop | 0 / 0 | 0 / 0 |
| Loop data accesses / MMIO | 0 / 0 | 0 / 0 |

The generic Malta timer was disabled with zero interval, zero elapsed cycles, and no pending timer interrupt. The generic interrupt controller was enabled but had no pending interrupt and no registered sources. RAM, ROM, reservation generations, GPRs, UART guest-visible registers/FIFOs/output, console output, FPGA state, timer state, and generic interrupt-controller state were unchanged across the loop. CP0 Count, VM cycles, and UART virtual time each advanced by 4,096. Thus the loop is control-flow stationary, while virtual time and Count continue to advance.

## RAM, devices, and console observations

At first loop entry the guest had performed 1,210 data reads and 38,533 data writes since reset; the diagnostic classified **zero MMIO reads and zero MMIO writes**. The final writes in the pre-entry history targeted RAM addresses `0x000b84098`, `0x000b840a4`, and `0x000b840a0`. A late load read ROM at physical `0x01fc00010`. The loop itself performed no data access.

The PROM supplied `modetty0=38400n8r`; the guest command line was `console=ttyS0,38400n8`. The UART mapping is `0x1f000900`. At loop entry the UART IER/LCR/MCR were all zero, transmit count and RX FIFO were zero, and console byte/sequence counts were zero. No UART or console output appeared during the loop. This is evidence only about observed accesses and output; it does not prove that no earlier diagnostic was attempted through another path.

The pinned Linux 6.6.110 Malta initialization source consumes `modetty0` and prepares early console configuration when built with the 8250 console option ([`malta-init.c`](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/mti-malta/malta-init.c)). The pinned MIPS idle implementation reaches a CPU-specific `cpu_wait()` from `arch_cpu_idle()` when available ([`idle.c`](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/kernel/idle.c)). The observed loop is plain BEQ/NOP with interrupts disabled; these comparisons do not identify the owning function or exclude a custom spin/fatal path.

## Hypothesis assessment

| Hypothesis | Evidence and conclusion |
|---|---|
| Legitimate idle/wait loop | Not established. The bytes are a branch and NOP, not a WAIT instruction; Status.IE and IM are clear. The symbol owner is unknown, so it cannot be conclusively excluded as a deliberate spin. |
| Intentional fatal stop | Not established. No symbol, panic path, exception, or output identifies a fatal routine. Zero UART output alone is not proof of no diagnostic. |
| Missing interrupt or timer | Not demonstrated at the captured state. There is no pending/unmasked CPU interrupt, no asserted line, Compare is zero, and the generic timer is disabled. IE and IM are clear, so no enabled wake source is visible. |
| Malta device/platform limitation | Not demonstrated. There are no loop MMIO accesses, no pre-entry MMIO accesses, and no UART transmission. The trace does not show a device status predicate or expected transition. |
| Earlier CPU semantic divergence | Not demonstrated. The Config0/1/2 chain matches the accepted Phase 36 state, and the branch/delay behavior matches the independently decoded words. No independent function-level oracle or earlier causal mismatch was found. |

The evidence supports neither an intentional-purpose classification nor a causal emulator defect. The investigation therefore stops at Outcome B; no production fix or guest modification is justified.

## Snapshot replay and implementation scope

The captured MIPS64 full snapshots used format `GXM64SNP` v3, CPU component v6 (1,001-byte CPU state), memory v2, UART v4, and IRQ-routing v1. The loop-entry and post-loop snapshots validated. Replaying exactly 4,096 instructions from the loop-entry snapshot produced the same full guest/device state, VM cycles, retirement, and trace-window result. The snapshot checksums differ because restoring increments the console's host-side restore-generation epoch; the console bytes and sequence and all compared guest-visible state match. That epoch is the only intentionally nonidentical field.

Changes are limited to opt-in test diagnostics, more accurate immediate-operand formatting in the Phase 37 trace, and a read-only VM timer-state getter used to inspect the timer because the generic IA-64 VM snapshot path cannot capture MIPS64 architectural state. The diagnostic is selected only with `--phase37`; the no-argument test path remains the regular Config2 test. No CPU, guest, UART, IRQ, or timer runtime behavior was changed.

## Regression and build results

- `test_mips64_config2` focused path: **768 passed, 0 failed**.
- CTest selection: **70/70 passed**: all 64 inherited MIPS64 suites plus `BasicTests`, `NewInstructionTests`, `EfiMemoryMapTests`, `IA64SalTests`, `VMCheckpointTests`, and `RiscVDecoderSmokeTest`.
- `test_mips64_config2` diagnostic target built successfully.
- Production `ia64emu.exe` target built successfully. Compiler output included existing unrelated warnings; link completed.
- Authentic kernel replay reached the same first loop entry and bounded result. No Linux boot milestone beyond the loop was observed.

## Artifacts, phase state, and next work

- Bounded JSONL: [`docs/artifacts/openwrt_malta_be64_boot_state_phase37.jsonl`](artifacts/openwrt_malta_be64_boot_state_phase37.jsonl), 543 lines / 426,644 bytes, SHA-256 `637d0014741d36203be48b7ece2e821b3e4080115be05a8589cd7fa2273172a4`.
- At the end of the original investigation, the phase marker remained `last_completed=MIPS64-36`, `next_expected=MIPS64-37`; no commit was created because the purpose/cause was unresolved. The R1 checkpoint status is recorded below.
- Ending HEAD remains `4dbd35ff17880132d85732e0dbbc8afd172cfff4` on `MIPS64`, 0 behind and 1 ahead of `origin/MIPS64`.
- Linux boot completion remains unverified; no later authenticated frontier was reached.

Recommended MIPS64-38 scope: obtain the exact matching unstripped kernel, `System.map`, or debug symbols/build metadata; map the `.init.text` address and the preceding branch path to source; then compare the observed path and its predicates against the matching Linux/OpenWrt build. If those artifacts remain unavailable, use a MIPS64r2-capable disassembler against this exact ELF and pursue a function-level independent execution comparison. Keep the guest and emulator unchanged until a specific architectural or device contract violation is demonstrated.

## MIPS64-37R1 debug-symbol recovery and source-attribution

Date: 2026-12-13

Classification: **Outcome B — official archive recovered; exact owner and cause unresolved**

### Archive recovery and identity check

The official OpenWrt 24.10.4 Malta BE64 `kernel-debug.tar.zst` was downloaded after checking the existing artifact locations. The 98,528,464-byte archive is stored outside Git at `E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-37\kernel-debug.tar.zst`. Its SHA-256, `b6215a88da5ce32e61e9be9fa9651d5675325a954bbeaf7b6fe527f3499003ab`, matches the published release hash. The archive had 1,299 members, all relative paths under `debug/`; no absolute or traversal entries were found. Extraction produced 1,294 files and 362,613,128 file bytes under the dedicated external `extracted` directory. The archive was retained.

The recovered `debug/vmlinux` is 57,594,336 bytes, SHA-256 `f5f405014be80e9877acb595805d3860ec13b20305336b8545df0f79771f5afb`, ELF64 big-endian MIPS64r2 ET_EXEC, with GNU Build ID `03cd829444f45c2507ff20aed114097d0a44900b`. The release archive also contains modules, but no standalone `System.map`, kernel config, or linker map.

The release directory separately publishes [`config.buildinfo`](https://downloads.openwrt.org/releases/24.10.4/targets/malta/be64/config.buildinfo) (1,703 bytes; SHA-256 `b3310e2e14e5899fb69d720334a231ebdf12e53724bdf92b8d8768c015293325`). It identifies Malta BE64 and has `CONFIG_COLLECT_KERNEL_DEBUG=y`, `CONFIG_REPRODUCIBLE_DEBUG_INFO=y`, and `# CONFIG_KERNEL_KALLSYMS is not set`. This is OpenWrt build configuration rather than a full Linux `.config`; it explains why embedded kallsyms are not expected but does not identify the loop owner.

The authenticated kernel remains `E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-35\openwrt-24.10.4-malta-be64-vmlinux.elf`, SHA-256 `1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc`. It is ELF64 big-endian MIPS64r2 ET_EXEC. The entry differs: authenticated `0xffffffff80917670`, debug `0xffffffff80917750`. At `0xffffffff80100000`, the authenticated PT_LOAD file/memory sizes are `0xa7f9b0` / `0xac93d4`, versus `0x964784` / `0x1d49414` for the debug ELF. The authenticated `.text` is PROGBITS of size `0x820850`; the debug `.text` is NOBITS of size `0x820930`. At the shared `.init.text` start `0xffffffff80b42000`, the authenticated section is PROGBITS of size `0x2887c`, while the debug section is NOBITS of size `0x2a450`. The authenticated image has no GNU build-id note.

The debug-only ELF does not retain file-backed executable bytes at the loop address. Its zero-filled code area is a consequence of `strip --only-keep-debug`, not a valid byte-for-byte comparison. The entry and section extents differ, and executable bytes at the relevant debug-image addresses are absent; therefore the archive does **not** establish address-for-address correspondence to the authenticated kernel. The OpenWrt v24.10.4 [`kernel-build.mk`](https://github.com/openwrt/openwrt/blob/v24.10.4/include/kernel-build.mk) documents the copy-and-`strip --only-keep-debug` packaging step. This explains the missing bytes but does not resolve the layout mismatch.

Authenticated `.text` file-backed content SHA-256 is `48268840237817fab8dab0112db6b8da629912be7b1e0a08aedfdc7ceea2aa17`; authenticated `.init.text` content SHA-256 is `0dcf30965d20d87960673ad05e9e36f15ef6c98436d46d1d395e93d8c70add65`. The debug ELF's `.text` and `.init.text` are NOBITS, so neither section has executable content bytes to hash. For clarity, SHA-256 `a7b46e6de550258d4ce1bc43add5d21004af21b680de1d3eefade73ee0ec5aee` is only the file-backed PT_LOAD slice at the `.text` address range, not a `.text` section content hash. The authenticated loop bytes are `10 00 ff ff 00 00 00 00` (`beq` word `0x1000ffff`, then NOP).

### Untrusted symbol candidate

`nm -n` and `readelf -Ws` on the recovered debug ELF list `unpack_to_rootfs` at `0xffffffff80b44d18`, size 632 (`0x278`) bytes. The next symbol, `xwrite` at `0xffffffff80b44f90`, is the best available boundary; the loop would be at offset `0x1b0`. `addr2line -f -C -i` maps that candidate PC to `target-mips64_mips64r2_64_musl/linux-malta_be64/linux-6.6.110/init/initramfs.c:538`, with no inline frames. Because the debug ELF is not demonstrated to match, this is an **approximate, untrusted candidate only**. The actual owner, function boundary, offset, source line, and inlining for the authenticated kernel remain unresolved.

The candidate path is consistent with the pinned Linux 6.6.110 [`initramfs.c`](https://github.com/gregkh/linux/blob/v6.6.110/init/initramfs.c), and the Malta target uses Linux 6.6. The authenticated release ELF has no `.symtab`, no `unpack_to_rootfs` string, and no recoverable embedded `_kallsyms_*` tables. The release's `config.buildinfo` explicitly leaves `CONFIG_KERNEL_KALLSYMS` unset. These facts cannot prove the candidate's ownership or explain why the guest entered this loop.

The OpenWrt v24.10.4 source tag was also scanned for Malta and generic kernel patches: 602 patch files were checked, none were under `target/linux/malta`, and none of the generic patches mentioned `init/initramfs.c`, `unpack_to_rootfs`, or the `unpack_to_rootfs` symbol. This does not recreate the build or establish symbol correspondence, but no candidate-specific source patch was found in that tagged patch set ([OpenWrt v24.10.4 target/linux tree](https://github.com/openwrt/openwrt/tree/v24.10.4/target/linux)).

### Authenticated branch predicate and predecessor

R1 adds 512 consecutive full-GPR predecessor records to [`openwrt_malta_be64_loop_predecessor_phase37r1.jsonl`](artifacts/openwrt_malta_be64_loop_predecessor_phase37r1.jsonl). It contains 1,055 lines / 1,439,204 bytes; SHA-256 `20768d432a0a53568496e4f96aca04696a3f8a6e9ba2a79ac7ce280c57fb1623`.

The `lw $v0,0($v0)` at `0xffffffff80b44cd4` reads physical ROM `0x01fc00010`, obtaining word `0x34c62008`. `dext $v0,$v0,24,8` at `0xffffffff80b44cd8` extracts `0x34`. At `0xffffffff80b44cdc`, `bne $v0,$zero,61` is taken; its delay slot stores `0x34` to RAM physical `0x000b840a0`, then control reaches `0xffffffff80b44dd4`. There `$a0=0x1fc00010`, `$a1=4`, `$a2=0x800`, `$a3=0`, `$ra=0xffffffff80b44cd0`, and `$sp=0xffffffff80a6bd60`.

At `0xffffffff80b44dd4`, `sltiu $v0,$v0,3` evaluates `0x34 < 3`, yielding zero. Consequently the BNE at `0xffffffff80b44dd8` is **not taken**. Its delay slot at `0xffffffff80b44ddc` executes `addiu $a2,$zero,0x800`; execution then reaches `0xffffffff80b44de0`. The unconditional `beq $zero,$zero,57` at that address transfers to `0xffffffff80b44ec8` after its NOP delay slot. This is the actual condition and transfer path. The first self-loop PC is retirement 158,718.

At loop entry CP0 Status is `0x0000000000400080` (interrupt enable and interrupt mask clear); Cause, EPC, and ErrorEPC are zero; Count is 158,718; Compare is zero. The 4,096-instruction bounded observation reported no interrupt, exception, RAM/MMIO access, asserted hardware interrupt line, or RAM/device-visible state change. Count, VM cycles, and UART virtual time advanced by 4,096. Bounded snapshot replay reproduced the same loop state. The guest did not exit the loop or advance boot.

The captured ROM value and branch predicates are exact for this replay, but without matching source we cannot tell whether `0x34` is expected input, malformed input, or the result of an earlier CPU/firmware divergence. No specific CPU, firmware, or Malta limitation is established. No production code, guest register, or kernel behavior was modified. Temporary GPR-capture test instrumentation was reverted and no instrumentation markers remain in `tests/test_mips64_config2_authentic.cpp`.

### Build, regression, and phase

- The diagnostic `test_mips64_config2` target built in the external R1 build directory.
- Focused no-argument Config2 run: **768 passed, 0 failed**.
- The earlier full selected 70/70 CTest result and production `ia64emu.exe` build remain as documented above; they were not rerun for this R1 documentation and trace update.
- No production target build was needed for R1, and no production source was changed by R1.
- The bounded 4,096-step snapshot replay reproduced the stationary loop; it did not demonstrate guest progress.
- Outcome remains **B**. `.phase-mips64` remains `last_completed=MIPS64-36`, `next_expected=MIPS64-37`; the IA-64 `.phase` marker is unchanged.
- R1 artifacts: [`openwrt_malta_be64_loop_symbols_phase37r1.txt`](artifacts/openwrt_malta_be64_loop_symbols_phase37r1.txt) and [`openwrt_malta_be64_loop_predecessor_phase37r1.jsonl`](artifacts/openwrt_malta_be64_loop_predecessor_phase37r1.jsonl).

Recommended next step: obtain exact link provenance or a matching unstripped image/System.map, including the Malta configuration, OpenWrt patch set, toolchain, and link layout. Then map the authenticated ROM read and branch path to that exact source and determine whether the value `0x34` is expected before considering any emulator change.

## MIPS64-37R2 — Malta REVISION Address and Boot-Loop Causality

**Outcome A1 — Malta REVISION contract repaired and authenticated guest path qualified.** The bounded run leaves the historical self-loop path and reaches a new data-bus exception. Linux boot completion remains unverified.

### Hardware contract and identity

The MIPS Malta User’s Manual MD00048, revision 01.06, chapter 3, table 3.3, identifies the read-only REVISION register at physical `0x1FC00010`. The [revision 01.06 manual](https://electronicsandbooks.com/edt/manual/Electronic%20Component%20Databook%20Datasheet/Brand/MIPS/MD00048-2B-MALTA-USM-01.06%20c20070710%20%5B60%5D.pdf) and [online manual](https://www.manualzz.com/doc/59002254/mips-technologies-malta-user-manual) describe the register fields. The [pinned QEMU Malta implementation](https://qemu.googlesource.com/qemu/+/5d7a40b5b280cd82f24a9b4e5f4557e200111030/hw/mips/malta.c) constructs a separate reset image and identifies CoreLV with `0x420`.

guideXOS models a MIPS64r2 subset with PRId `0x00018900`. [Linux identifies the implementation field as 5KE](https://raw.githubusercontent.com/torvalds/linux/v6.6/arch/mips/include/asm/cpu.h), within the 5K family. CoreLV supports MIPS64 5K-class CPUs and uses the GT64120 system controller, as described in the [MIPS YAMON manual](https://picture.iczhiku.com/resource/eetop/wyiDQlAZwSqLFXCC.pdf). This is a virtual CoreLV-compatible identity for the existing subset. The GT64120 is not yet modeled. [Linux’s Malta definitions](https://raw.githubusercontent.com/torvalds/linux/v6.6/arch/mips/include/asm/mips-boards/generic.h) assign CoreLV CORID 1.

The fixed value is `0x00000420`.

| Bits | Field | Value |
|---|---|---|
| 31–24 | Reserved | 0 |
| 23–16 | FPGRV | 0 |
| 15–10 | CORID | 1, CoreLV |
| 9–8 | CORRV | 0 |
| 7–4 | PROID | 2, Malta |
| 3–0 | PRORV | 0 |

The revision fields use zero for the virtual board’s unspecified revisions. They are immutable and independent of guest execution.

### Mapping and firmware

Previously both `0x1E000000` and `0x1FC00000` registered the same ROM bytes. The baseline replay returned `0x34C62008` at the reset alias, an executable `ori $a2,$a2,0x2008` in the ELF handoff. The ordinary flash location `0x1E000010` retains that word. The reset location now returns `0x00000420`.

The board registers separate immutable flash and reset images. Generated ELF and demo programs move together to reset offset `0x20`. A `beq $zero,$zero,+7` at offset zero and its NOP delay slot transfer to that offset. The first handoff instruction is `0x24040002`. Relative instruction positions within the generated program remain unchanged. Custom firmware retains its layout and must leave the reserved word unexecuted. No global bus or fetch override was introduced. Both images use the configured byte order and retain the existing region overlap and write protections.

The first intentional divergence occurs at reset, where the new branch and delay slot precede the original program. This adds two retirements. The authentic ELF entry was reached after 19 retirements at `0xFFFFFFFF80917670`, translated to `0x00917670`. Registers a0–a3 were `2`, `0xFFFFFFFF80002000`, `0xFFFFFFFF80002008`, and `0x10000000`. SP was zero, Status was `0x00400004`, ErrorEPC was zero, all TLB entries were invalid, and no reservation was valid. The PROM bytes matched the generated argument and environment tables. The command line remains `console=ttyS0,38400n8`, with `modetty0=38400n8r` and 256 MiB RAM.

### Authenticated execution

The on-disk OpenWrt 24.10.4 Malta BE64 Linux 6.6.110 ELF was 11,013,776 bytes and SHA-256 `1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc`. The diagnostic verifies the digest before configuring the production VM. No guest bytes, command line, CPU registers, or branch decisions were patched.

The historical baseline replay reproduced loop entry at retirement 158,718. At `0xFFFFFFFF80B44C70` the first register read now returns `0x420` in place of `0x34C62008`. The following extraction at `0xFFFFFFFF80B44C78` changes from 8 to 1. The BNE at `0xFFFFFFFF80B44C7C` remains taken in both runs. At the later read `0xFFFFFFFF80B44CD4`, the returned word is again `0x420`. The `dext` at `0xFFFFFFFF80B44CD8` extracts zero instead of `0x34`. The BNE at `0xFFFFFFFF80B44CDC` now falls through after its delay slot to `0xFFFFFFFF80B44CE4`. The historical BNE at `0xFFFFFFFF80B44DD8` was not taken; the corrected run never reaches it or the old loop.

The new path reaches `sw $zero,0xC00($v0)` at `0xFFFFFFFF80B44DA0`. The effective VA is `0x900000001BE00C00`, translated to physical `0x1BE00C00`. No physical region covers that address. The offset matches `GT_PCI0_CMD_OFS` in the [Linux GT64120 register definitions](https://raw.githubusercontent.com/torvalds/linux/v6.6/arch/mips/include/asm/gt64120.h). The VM enters a data-bus exception at `0xFFFFFFFFBFC00380`. Status is `0x00400082`, Cause `0x1C`, EPC `0xFFFFFFFF80B44DA0`, ErrorEPC zero, Count 158,738, Compare zero, and VM cycles 158,738. The run stopped at this genuine platform frontier. It retired 158,737 instructions in total, including 158,718 after entry and 25 after the later REVISION load. There were 23 retirements after the changed BNE. The bounded trace observed one exception, no interrupts, no mapped FPGA/UART accesses, and zero console bytes. The unmapped store is recorded separately from mapped MMIO counts.

### Qualification and compatibility

- `Mips64MaltaRevisionTests` covers both byte orders, independent field values, CKSEG1 translation, normal flash and adjacent bytes, ROM permissions, overlap rejection, reset and independent boards, generated firmware execution, a synthetic guest load, and transactional snapshot rejection.
- The authentic pre-read snapshot replayed 16 instructions with matching full guest state. Only the host console restore-generation epoch is normalized. Synthetic load and firmware-delay-slot replays also pass.
- Snapshot formats remain full VM v3, CPU v6 (1,001 bytes), memory v2, UART v4 and IRQ routing v1. The old ROM hash was `H(flash)`. The new hash is `H(reset) XOR rotl64(H(flash),17) XOR 0x4D414C5441523255`, where `H` is the existing canonical FNV-1a hash of the length-prefixed image. The board profile identity also includes `RevisionR2`. Old board snapshots are rejected before restore commits. Images are deterministic from configuration.
- The 64 inherited MIPS64 suites, the new revision suite and six selected cross-ISA suites passed, **71/71**. Focused Config2 passed **768/768**. The affected production `ia64emu.exe` linked successfully. The unrelated all-target `debug_harness.exe` link issue remains out of scope.
- The bounded [R2 trace](artifacts/openwrt_malta_be64_revision_phase37r2.jsonl) has SHA-256 `1176f9c6aa1bab4bbc1bbcca699ba50a65c70ecf37cbe0400b7f83d584a544cc`. Historical traces and R1 Outcome B evidence remain intact.

Recommended MIPS64-38 scope is to qualify the GT64120 address decode and the PCI command register access at `0x1BE00C00`, then replay the unchanged ELF from reset. Establish the required controller behavior from the hardware contract before adding any device support. Linux boot and subsequent interrupt and console behavior remain unverified.
