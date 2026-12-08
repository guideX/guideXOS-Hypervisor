# MIPS64-35 — DCLZ and authenticated OpenWrt continuation

## 1. Repository path and preflight

The active checkout is D:\dev\guideXOSHypervisor_MIPS64 on branch MIPS64. The prior accepted phase was MIPS64-34. I reviewed its report and JSONL trace, the Phase 29 and 33 evidence, SPECIAL2 decode conventions, CPU serialization, and production VM replay path. The inherited suite passed 62/62 before the implementation change.

The pre-existing untracked build directory build-mips64-phase34-review was preserved. Work used the separate external build directory E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-35\build. No branch, worktree, Git topology, IA-64 source, or IA-64 phase marker changes were made.

## 2. Starting and ending HEAD

Starting HEAD was 80462a34846a27aa0203016101b942f993a657a7. The MIPS64-35 changes are committed locally on the same branch; the ending HEAD is the MIPS64-35 acceptance commit, whose object ID is reported in the completion summary. No push was performed.

## 3. Branch and upstream divergence

Before work, MIPS64 matched its upstream at 0 ahead / 0 behind. After the local acceptance commit, the branch is 1 ahead / 0 behind. The working tree was clean apart from the preserved untracked review build directory at preflight. The separate .phase file remains unchanged.

## 4. ELF recovery source and path

The exact image was not present in the active checkout or the searched MIPS64-specific local artifact locations, so it was downloaded from the official OpenWrt 24.10.4 Malta BE64 release directory:

- Release index: https://downloads.openwrt.org/releases/24.10.4/targets/malta/be64/
- ELF: https://downloads.openwrt.org/releases/24.10.4/targets/malta/be64/openwrt-24.10.4-malta-be64-vmlinux.elf
- Recovery path: E:\CodexArtifacts\guideXOS_Hypervisor\phase-MIPS64-35\openwrt-24.10.4-malta-be64-vmlinux.elf

The image remains outside Git. An incomplete transfer temporary was removed after the complete file was verified.

## 5. ELF identity and verification

The file is 11,013,776 bytes with SHA-256 1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc. Get-FileHash and the matching entry in the official sha256sums file agreed. readelf -h reported ELF64, big-endian, MIPS R3000 machine identification with mips64r2 flags, and entry 0xffffffff80917670. The production ELF loader loaded the image in the authentic Malta VM. This is OpenWrt 24.10.4, Malta BE64, Linux 6.6.110; it is not the different initramfs ELF.

## 6. ROM/PROM provenance

No separate ROM/PROM binary was present in the recovered phase-35 artifact folder. The existing in-tree production Malta ROM/PROM handoff path was reused without changing its configuration. The accepted Phase 34 report records the 4 MiB ROM at 0x1fc00000 and content identity 0xfa887be906ff0340. No ROM/PROM patch or guest register injection was used.

## 7. Independent Phase 34 replay

The production VM replayed the accepted Phase 29 startup prefix, PRId and Config0 behavior, the Phase 34 SRSCtl read, and all 47 accepted continuation records to the DCLZ frontier. The SRSCtl instruction at 0xffffffff8010c1e4 was word 0x40026002; its previous $v0 was 0x000000000001228b and the observed result was zero. The replay matched all 51 historical Phase 34 trace lines.

## 8. Historical Phase 34 trace integrity

The accepted trace is docs/artifacts/openwrt_malta_be64_srsctl_phase34.jsonl. Its raw Windows file SHA-256 is 3a4b77d634490b409ed4d6175f5d8a229b1cb2574520bfcb05b8417bf9c5066b (CRLF). The canonical Git LF content hash recorded by the replay is 832429de72b9f33dd3ad30be34a9a9ea843c8894e6c6ad83c9fb7404d5c69ee. The trace was not rewritten.

## 9. Authentic DCLZ location and fetched bytes

The authentic instruction was fetched at virtual PC 0xffffffff8010c384, physical address 0x00010c384. Its big-endian bytes were 70 42 10 24, giving word 0x70421024. The pre-instruction delay state was clear.

## 10. DCLZ encoding and operation

The word decodes as SPECIAL2 opcode 0x1c, rs=2 ($v0), rt=2, rd=2, sa=0, function=0x24. The operation is DCLZ $v0,$v0. SPECIAL2 recognizes DCLZ without enabling unrelated operations. DCLZ was appended to the operation enum to preserve existing numeric values. Disassembly and operation naming both report dclz.

## 11. Architectural reference and Revision 2.50 discrepancy

MIPS64 Architecture for Programmers, Volume II, Revision 2.50, page 127, contains DCLZ pseudocode with an apparent test that conflicts with the instruction purpose and prose. Revision 3.02, page 123, makes the operation explicit: initialize the result to 64, scan bit 63 down through bit 0, and return the number of leading zeros before the first one. It states that zero input returns 64, rt and rd must match for compliant software, a mismatch is UNPREDICTABLE, and DCLZ has no exception. The implementation follows the clear later operation and the stated semantics in the earlier document.

References: [MIPS64 Volume II, Revision 2.50](https://0x04.net/~mwk/doc/mips/MD00087-2B-MIPS64BIS-AFP-02.50.pdf) and [MIPS64 Volume II-A, Revision 3.02, DCLZ](https://faculty.kfupm.edu.sa/COE/mudawar/coe501/tools_manuals/MIPS64_Vol2.pdf#page=123).

## 12. Captured authentic prestate

Immediately before execution, $v0 and the destination both contained 0x000000ffffffe000. The trace stores all 32 pre-instruction GPR values, the full reservation token, Status 0x00400080, Cause 0, EPC 0, Count 158521, VM cycles 158521, retired count 158521, and delay state. The full-VM snapshot checksum was 0x1afb10d092c3d76d.

## 13. Independent expected count and observed result

An independent scan of the captured 64-bit source finds its first set bit at position 39, giving 24 leading zeros. The production VM observed $v0=0x18, PC=0xffffffff8010c388, Count=158522, VM cycles=158522, and retired instructions=158522. The count was derived from the captured source, not the instruction PC or a hard-coded expected register value.

All GPRs other than rd matched the prestate. Status, Cause, EPC, other CP0 state, HI/LO, TLB, RAM, and reservation state remained unchanged; no architectural exception occurred. The full-width and source/destination alias form was exercised.

## 14. rt/rd and reserved-field policy

DCLZ with rt different from rd is diagnosed as typed UnsupportedInstruction with the exact fields in the message; it is not reported as a Reserved Instruction exception or successful retirement. Its destination and memory are preserved. A nonzero sa is a ReservedInstruction malformed encoding. Other recognized SPECIAL2 functions remain valid-but-unsupported, distinct from malformed encodings. CLZ, CLO, and DCLO remain separate operations and were not implemented.

## 15. Focused DCLZ qualification

The test_mips64_dclz target reported 8,202 checks passed and zero failed. It covers the authentic word, decoder fields, names/disassembly, direct expected-value boundary cases, all 64 one-hot positions, alternating and high-/low-word values, aliasing, distinct source/destination registers, $zero, rt/rd UNPREDICTABLE handling, malformed sa, and big- and little-endian fetch and execution. It also covers normal Count/retirement, GPR/CP0/HI/LO/TLB/reservation/memory preservation, branch delay slots, CPU serialization replay, synthetic full-VM replay, and transactional invalid-snapshot rejection.

## 16. MIPS64 regressions

All 62 inherited MIPS64 suites passed before editing. After implementation, all 63 MIPS64 CTest cases passed, including the new Mips64DclzTests. After adding the final GPR and reservation fields to the trace serializer, the DCLZ CTest was rebuilt and rerun separately; it passed 1/1, and the authentic replay regenerated the final artifact successfully.

## 17. Cross-ISA regressions

The requested BasicTests, NewInstructionTests, EfiMemoryMapTests, IA64SalTests, VMCheckpointTests, and RiscVDecoderSmokeTest passed 6/6.

## 18. Production build and linkage

The explicit affected-target build succeeded for ia64emu.exe, ia64emu_tests, the MIPS64 test executables, and test_riscv_decoder. The production ia64emu.exe is 10,295,415 bytes. nm showed linked mips64::decodeInstruction, Mips64Cpu::step, Mips64Cpu::opName, and Mips64Cpu::disassemble symbols; the executable also contains the dclz operation text. The focused executable verifies decode, execution, disassembly, and operation naming.

The full aggregate build was not used as a gate because the repository has a documented unrelated MinGW Winsock link failure in debug_harness.exe. No networking or unrelated IA-64 source was changed.

## 19. Snapshot versions and deterministic replay

The authentic prestate retained full-VM GXM64SNP v3, CPU v6 with 1,001 serialized bytes, memory v2, UART v4, and IRQ routing v1. DCLZ adds no persistent state or version changes. Authentic DCLZ full-VM replay reproduced the same poststate; an invalid-checksum restore was rejected transactionally. Restoring the authentic post-DCLZ snapshot and continuing Linux reproduced the same bounded continuation and terminal snapshot.

## 20. Linux progress and next frontier

The VM retired 158,521 instructions before the authentic DCLZ and 158,635 total after continuing Linux, including 113 retirements after DCLZ. Within the one-million-attempt budget, execution reached virtual PC 0xffffffff80113e4c, physical address 0x000113e4c, bytes 40 02 80 02, word 0x40028002. This is MFC0 $v0,$16,2 (CP0 Config2), which the current emulator reports as unsupported_cp0_access. It is a genuine next unsupported CP0 selector, not a DCLZ stop or injected state.

## 21. UART, exception, and MMIO observations

At the DCLZ retirement, there was no architectural exception, no interrupt-routing change, no UART transmit data, no UART receive FIFO data, and no console output. The UART virtual clock advanced by the normal one VM cycle; guest-visible UART contents and control state remained unchanged. At the next frontier the unsupported MFC0 caused no guest architectural exception. MMIO access counters were not instrumented and are not claimed.

## 22. Trace integrity

The final bounded trace is docs/artifacts/openwrt_malta_be64_dclz_phase35.jsonl. It contains 119 valid JSONL records: the authenticated ELF identity, Phase 34 replay summary, complete DCLZ prestate and retirement, 113 Linux continuation instructions, and the next frontier and continuation summary. Size is 34,246 bytes; SHA-256 is 730a318e8573fc3304550ac6c370a2e1146acaf48b540a6f45bb8f9d4861e23f. Every record parsed as JSON. The large ELF and build logs remain outside Git.

## 23. Remaining limitations

Linux boot completion is not verified. The next required behavior is the unsupported CP0 Config2 selector at 0xffffffff80113e4c. The aggregate build limitation described above was not addressed. The trace records the actual bounded stop and does not claim MMIO counters or platform behavior that was not observed.

## 24. Recommended MIPS64-36 scope

Determine and implement the architecturally correct Config2 read behavior for this Malta CPU profile, with encoded CP0 tests and profile consistency checks. Then replay the unchanged authenticated kernel from this frontier, preserve snapshot and regression coverage, and stop at the next genuine unsupported frontier or bounded failure.
