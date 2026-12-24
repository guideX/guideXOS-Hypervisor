# MIPS64-38 GT64120 PCI0 command

## Preflight

The checkout was on MIPS64 at `1e2614ab71c2d9303430d877be4fe4a35d593a0e`, tracking origin/MIPS64 with zero divergence. The phase marker recorded 37 complete and 38 next. Existing edits in VirtualMachine.h, VirtualMachine.cpp and the two Config2 test files, together with build-mips64-phase34-review, were preserved. The IA-64 phase marker was untouched.

The Phase 37 report, including R1 and R2, was reviewed. The committed R2 trace hashes to `1176f9c6aa1bab4bbc1bbcca699ba50a65c70ecf37cbe0400b7f83d584a544cc`. Its production replay reached the unmapped store after 158,737 retirements and entered the data-bus exception vector with Cause 0x1c and EPC 0xffffffff80b44da0.

The OpenWrt 24.10.4 Malta BE64 Linux 6.6.110 ELF at `E:\\CodexArtifacts\\guideXOS_Hypervisor\\phase-MIPS64-35\\openwrt-24.10.4-malta-be64-vmlinux.elf` was checked at 11,013,776 bytes and SHA-256 `1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc`. The production test checks the digest again before loading. RAM remains 256 MiB and the command line remains console=ttyS0,38400n8.

## Controller contract

The board owns one controller and registers a 4 KiB MMIO region at 0x1be00000. PCI0_CMD is at offset 0xc00, physical 0x1be00c00. It is an internal controller register, distinct from PCI configuration-space Command at offset 0x04. Only aligned 32-bit accesses to the implemented register are accepted. Other offsets fail through the physical bus. Mapping overlaps are rejected and the board rolls back incomplete registration.

The [Linux register definitions](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/include/asm/gt64120.h), [Malta base](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/include/asm/mach-malta/mach-gt64120.h) and [PCI initialization](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/pci/pci-malta.c) identify the register and access conventions. The [QEMU implementation](https://github.com/qemu/qemu/blob/master/hw/pci-host/gt64120.c) supplies the Malta reset convention and its writable mask 0x0401fc0f. The available [Galileo GT-64120 product sheet](https://pccomponents.com/datasheets/GALI-GT-64120.PDF) describes the controller. The [compatible Marvell register description](https://www.freecalypso.org/pub/pub/MIPS/support_ics/gt64240/datasheets/DS_64242A_rev95_19-Feb.pdf) describes the byte and word swap fields and their PCI transaction effects.

The virtual board initializes the command to zero for big endian and 0x10001 for little endian, following QEMU's CPU byte-order convention. The model retains MByteSwap, MWordSwap, SWordSwap and SByteSwap (bits 0, 10, 11 and 16). Reserved bits 1–3, 14 and 27–31 read as zero. Other requested fields fail before mutation, including fields excluded by QEMU's mask that have meanings in the compatible register description. The [RTEMS register definitions](https://docs.rtems.org/doxygen/main/beatnik_2include_2bsp_2gtpcireg_8h_source.html) provide a further field comparison. No PCI devices, configuration transactions, DMA or interrupt routing are modeled. Swap settings are retained for readback; the associated PCI data paths remain unsupported. No PCI window remapping is triggered by the zero command.

Internal register bytes on the physical bus are little endian. Linux GT_READ and GT_WRITE convert between little-endian register data and CPU values. A big-endian raw word therefore sees the reversed byte lanes, while a little-endian raw word sees the canonical value. Tests exercise nonzero patterns for each supported bit and both board byte orders.

## Execution and state

The production CPU executes 0xac400c00 at 0xffffffff80b44da0 with VA 0x900000001be00c00 and PA 0x1be00c00. The zero write leaves the command at zero. PC advances to 0xffffffff80b44da4 with no delay slot, Status 0x00400080, Cause and EPC zero, Count and cycles 158,738, and 158,738 retirements. The pre-store snapshot replay matches after normalizing the host console generation.

The next instruction at 0xffffffff80b44da4 retires. The load at 0xffffffff80b44da8 targets 0x1be00048, GT_PCI0IOLD, which remains unsupported. The mapped GT64120 aperture identifies the device but has no implementation for offset 0x048; the resulting unsupported-register bus fault is classified by the CPU as `MemoryFaultLoad`. The CPU enters the data-bus exception vector 0xffffffffbfc00380. Total retirement is 158,739, Count and cycles 158,740, Status 0x00400082, Cause 0x1c, and EPC 0xffffffff80b44da8. The trace observed no UART output or interrupt delivery. Linux boot completion remains unverified.

Full snapshots use v4 to include PCI0_CMD in the integrity check and transactional restore. CPU v6, memory v2, UART v4 and IRQ routing v1 remain unchanged. Earlier snapshots require a matching physical manifest and default controller state. Old manifests without the controller are rejected. The existing ROM identity remains unchanged.

The bounded [trace](artifacts/openwrt_malta_be64_gt64120_phase38.jsonl) records the store and replay. The next scope is to audit PCI0IOLD and the dependent PCI window decode contract before implementing further registers.

## Qualification

**Outcome B — partial.** The inherited preflight selection passed 71/71 using the baseline build. The production executable and affected targets linked after the changes. The rebuilt focused selection passed 10/10, including GT64120, Config2, the Malta revision suite and all snapshot suites. The GT tests exercise nonzero CPU loads and stores in both byte orders, individual swap bits, unsupported fields, reserved bits, overlap, reset, isolation and transactional replay.

The complete rebuilt MIPS64 and six cross-ISA regression gates remain outstanding. The phase marker stays at MIPS64-37 complete and MIPS64-38 next. No acceptance commit was created. The unrelated all-target debug_harness Winsock issue was not tested or changed.

The bounded trace SHA-256 is `d845cad81d6c7a7c743af1d4edb353da4e53939e064fb0ec956504df10f9ddf3`. It records one successful controller write and the subsequent rejected register read. The summary counts successful MMIO operations separately from the rejected read recorded at the frontier.

## MIPS64-38R1 — Rebuilt Regression Matrix and Acceptance Qualification

### Preflight and scope

R1 resumed on branch `MIPS64` at `1e2614ab71c2d9303430d877be4fe4a35d593a0e`, tracking `origin/MIPS64` with zero divergence. The phase marker initially remained at MIPS64-37 complete and MIPS64-38 next. The Phase 37 R2 trace still hashes to `1176f9c6aa1bab4bbc1bbcca699ba50a65c70ecf37cbe0400b7f83d584a544cc`, and the original Phase 38 trace still hashes to `d845cad81d6c7a7c743af1d4edb353da4e53939e064fb0ec956504df10f9ddf3`.

The initial Outcome B above is retained as the historical qualification state. R1 completed its missing rebuilt matrix. Existing Phase 37 timer and diagnostic edits in `include/VirtualMachine.h`, `src/vm/VirtualMachine.cpp`, `tests/test_mips64_config2.cpp` and `tests/test_mips64_config2_authentic.cpp`, and `build-mips64-phase34-review`, were preserved. The timer accessor and Phase 37 diagnostic changes are excluded from the acceptance staging set.

Fresh build directories were configured with CMake 4.3.1, Ninja 1.13.2 and MinGW GCC 15.2.0 for Debug and Release. The production `ia64emu.exe`, all MIPS64 test targets, and the six selected cross-ISA targets built successfully in both configurations. The complete registered CTest file contains 78 cases; the required Phase 38 selection is all 66 MIPS64 cases plus these six cross-ISA cases: BasicTests, NewInstructionTests, EfiMemoryMapTests, IA64SalTests, VMCheckpointTests and RiscVDecoderSmokeTest.

The first rebuilt Debug run exposed stale format-v3 assertions in existing MIPS64 snapshot tests. Those checks now compare against `Mips64FullVmSnapshot::kFormatVersion`, so future format extensions do not leave the tests pinned to v3. The rebuilt required selection then passed 72/72 in Debug and 72/72 in Release, with zero skipped tests in either configuration. The dedicated Mips64Gt64120Tests case passed in both.

Six other registered general-purpose tests were outside the selected cross-ISA gate: ELFValidationTests, DebuggerTests, ProfilerTests, FuzzerTests, SyscallTests and VMIsolationTests. Their target link steps failed on existing unresolved dependencies, including MinGW Winsock imports. Those unrelated targets and networking sources were not changed, and no all-target or 78/78 pass is claimed.

### Controller and snapshot audit

The Malta board owns one 4 KiB GT64120 MMIO aperture at `0x1BE00000`. PCI0_CMD is the internal controller register at offset `0xC00`, physical address `0x1BE00C00`; it is distinct from PCI configuration-space Command at offset `0x04`. Only aligned 32-bit accesses to PCI0_CMD are implemented. Its physical register byte lanes are little endian. The retained command bits are MByteSwap, MWordSwap, SWordSwap and SByteSwap (bits 0, 10, 11 and 16); reserved bits read zero and unsupported fields reject writes before mutation. Reset is zero for a big-endian guest and `0x00010001` for a little-endian guest.

The implementation follows the pinned [Linux v6.6.110 GT64120 definitions](https://raw.githubusercontent.com/gregkh/linux/v6.6.110/arch/mips/include/asm/gt64120.h) and the pinned [QEMU GT64120 model](https://qemu.googlesource.com/qemu/+/739ae3df7b564c14bb0674cdecb5077db9372da8/hw/pci-host/gt64120.c). It retains swap bits for register readback; it does not model PCI configuration transactions, PCI devices, DMA, PCI windows, interrupts, or the PCI0IOLD register.

The controller has one guest-visible mutable field, `command_`; immutable endianness is VM configuration and is checked with snapshot identity. Full VM snapshot v4 serializes and integrity-checks the command. Restore validates its supported bit set and the exact GT physical-region identity before committing staged state. v3 and v2 compatibility restores use the guest-endian reset value and still require a compatible physical manifest. Invalid command state and incompatible manifests reject transactionally. CPU snapshot v6, memory v2, UART v4 and IRQ routing v1 remain unchanged. The Malta ROM identity and PROM handoff are unchanged.

Focused GT coverage includes both endian modes and nonzero bit patterns, successful 32-bit accesses, rejected 1/2/8-byte reads and writes, misalignment, reserved-bit masking, unsupported-bit non-mutation, unsupported offsets, mapping boundaries and overlap, reset, per-VM isolation, and full-snapshot replay and rejection. No PCI transaction, DMA activity or interrupt is fabricated.

### Authenticated Linux continuation and replay

The recovered OpenWrt 24.10.4 Malta BE64 Linux 6.6.110 ELF remains 11,013,776 bytes with SHA-256 `1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc`, ELF64 big-endian MIPS64r2, entry `0xFFFFFFFF80917670`, and 256 MiB RAM. The fresh run verified the accepted PROM handoff and Malta REVISION value `0x00000420` before reaching PCI0_CMD.

At `0xFFFFFFFF80B44DA0`, raw instruction `0xAC400C00` (`SW $zero,0xC00($v0)`) translated VA `0x900000001BE00C00` to PA `0x1BE00C00` and wrote exactly zero. The store retired successfully: retirement advanced from 158,737 to 158,738, PC became `0xFFFFFFFF80B44DA4`, Count and cycles became 158,738, Status was `0x00400080`, and Cause/EPC remained zero. The following instruction at `0xFFFFFFFF80B44DA4`, raw word `0xDCA64088`, retired and advanced PC to `0xFFFFFFFF80B44DA8`.

At `0xFFFFFFFF80B44DA8`, the guest attempted raw instruction `0x8CC40048`, `LW $a0,0x48($a2)`: width 4, `rs=6`, `rt=4`, immediate `0x48`, base VA `0x900000001BE00000`, effective VA `0x900000001BE00048`, and PA `0x1BE00048`. Translation succeeded and the address is within the mapped GT64120 aperture, but offset `0x048` (GT_PCI0IOLD) is not implemented. The CPU classified this unsupported-register access as `MemoryFaultLoad`; the failed read did not retire. Final retirement remained 158,739, Count and cycles were 158,740, EPC was `0xFFFFFFFF80B44DA8`, Cause was `0x1C`, and execution stopped at vector `0xFFFFFFFFBFC00380` with Status `0x00400082`.

The rebuilt runner captured a full snapshot before the store, replayed the store, the following instruction and the unsupported read, and reported matching guest state and frontier classification after restore. The new bounded [R1 trace](artifacts/openwrt_malta_be64_gt64120_phase38r1.jsonl) contains 42 valid JSONL records and hashes to `f69a0c6b56be23040ebc91529bf1dba513461508cad528d5a07ce5613af433e`. Its `gt_store_replay` and `gt_frontier_replay` records both match. The trace records one GT write, no successful GT reads, no console output and no interrupts. Linux boot completion remains unverified.

### Acceptance and remaining scope

**Outcome A — MIPS64-38 accepted.** The controller scope, endian behavior, snapshot completeness, malformed restore rejection, rebuilt Debug and Release gates, production linkage, authentic store, and bounded unsupported-register frontier all passed. A local acceptance commit was created on `MIPS64`, and `.phase-mips64` now records MIPS64-38 complete and MIPS64-39 next. No push was performed. The pre-existing Phase 37 edits and review build remain outside the commit.

MIPS64-39 can begin with GT_PCI0IOLD at offset `0x048`, its paired PCI0IOHD register at `0x050`, and the PCI0 I/O window decode/remapping contract. PCI enumeration, other GT registers, DMA and interrupt routing remain outside MIPS64-38.
