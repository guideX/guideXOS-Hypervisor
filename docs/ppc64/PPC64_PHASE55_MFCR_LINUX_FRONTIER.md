# PPC64 Phase 55 — MFCR and Linux memory initialization

## Starting state

The active checkout is D:\dev\guideXOSHypervisor_PPC64, on PPC64 at
7a571e65c8a4651d1f961d4ad4254bb53fd7c7b7. The upstream was
origin/PPC64, with zero commits ahead or behind. Tracked and untracked
files were clean at preflight. The ignored build directory contained the
existing Phase 51 and 54 builds. The shared IA-64 .phase was preserved.

The Phase 54 artifact manifest contained 321 entries. All entries matched
their SHA-256 values and the manifest matched
7b8e623134a0822730acb7c70c819291c8d4f78504b5a1314df93a9cab5680de.
The historical artifacts and guest inputs were left intact.

## Instruction

The production CPU stores CR as one uint32_t. CR0 occupies bits 31–28,
followed by CR1 through CR7 in descending nibbles. MFCR was absent from
the production decoder and execution dispatch. The new handler copies
the packed CR to the selected GPR as uint64_t and advances NIP by four.
It leaves CR and XER unchanged and uses the existing state representation.

The authentic word 0x7D600026 has primary 31, RT 11, bit 11 zero,
bits 12–19 zero, bit 20 zero, XO 19 and bit 31 zero. Bit 11 distinguishes
MFOCRF, which remains unimplemented. The slash-marked fields 12–19,
20 and 31 are ignored for MFCR in this profile. The pinned QEMU decoder
also leaves these fields unconstrained. FXM is not a transfer mask for
MFCR. MTOCRF retains its separate XO 144 behavior.

References
- [Power ISA v3.1C](https://wiki.raptorcs.com/w/images/5/5f/OPF_PowerISA_v3.1C.pdf#page=166)
- [OpenPOWER ISA catalog](https://openpowerfoundation.org/specifications/isa/)
- [Pinned QEMU decoder](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/insn32.decode)
- [Pinned QEMU implementation](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/translate/fixedpoint-impl.c.inc)

## Qualification

The Phase 55 suite checks all 32 destinations, all 256 nonoperand
patterns, both slash bits and both bit-11 values. The production VM
executes the specified vectors, all 32 one-hot bits, all 16 values
in each CR field with zero and nonzero surroundings, and 256 fixed-seed
patterns. Tests check zero extension, full register preservation, SF and
problem-state combinations, configured HV execution, LPID 1, independent
VMs, RAM, FDT, interrupts, MMU enablement and checkpoint-v11 size.
Debug and Release each passed 68,441 Phase 55 checks. Counting the phase
once gives 1,986,269 distinct checks from the accepted 1,917,828 baseline.

## Authenticated Linux

The original POWER9 DD2.0 guest used PVR 0x004E1200 and LPID 1.
The artifact verifier and SHA-256 checks confirmed the original inputs.

| Input | SHA-256 |
|---|---|
| Kernel | c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd |
| Configuration | 592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa |
| FDT | 780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37 |

The guest reached 0xC000000000721C68 after 2,863,871 retirements.
The live CR was 0x24000482 and R11 was zero. The independent expected
R11 and the observed result were both 0x0000000024000482. CR remained
0x24000482 and XER remained 0x20040000. MSR was 0x8000000000000002,
LR 0xC000000000722184, CTR zero, SPRG1 0xC000000001F42380 and
FSCR 0x1180. NIP advanced to 0xC000000000721C6C and the retirement
count advanced to 2,863,872.

The ELF symbol memblock_add_range begins at 0xC000000000721C50.
The observed call enters at 0xC000000000721C58. At entry R3 was
0xC000000002715110, R4 zero, R5 0x08000000, R6 0x100 and R7 zero.
The preceding cmpwi at 0xC00000000072214C set CR0 to EQ.
After MFCR, cmpld at 0xC000000000721C84 changed CR0 from EQ to GT.
Then stw r11,8(r1) at 0xC000000000721C98 stored the copied condition
value in the stack linkage area. The trace follows
validation and branches through the function. The arguments correspond
to type, base, size, nid and flags in the
[Linux signature](https://github.com/torvalds/linux/blob/v7.2/mm/memblock.c).
The observed base was zero, size 0x08000000, nid 0x100 and flags zero.
The loads at 0xC000000000721CB0–0xC000000000721CB8 read the regions
pointer 0xC00000000293B060, the type count zero and the first region
size zero. These offsets agree with the
[memblock structures](https://github.com/torvalds/linux/blob/v7.2/include/linux/memblock.h).
The trace takes the empty-region branch. It does not establish
completion of memory-region insertion or a full Linux boot.

Two fresh runs reached 2,866,754 retirements with matching CPU views,
interrupt snapshots, trace digest 0xDA47D0DDDF0B9C9B and RAM fingerprint
0xFA806251324BD987. The last retired NIP was 0xC000000000BA0DAC.
The next attempted word 0x7D708026 at __sort_r.isra.0+0x10
(0xC000000000BA0DB0) has primary 31, RT 11, bit 11 one,
FXM 0x08, XO 19 and bit 31 zero. It is MFOCRF and remains
unsupported. The next phase should qualify MFOCRF separately.

## Compatibility and limitations

No checkpoint schema or architectural state was added. QEMU runtime
remains QEMU_REFERENCE_PENDING. Only the pinned source was inspected.
The separate Phase 16 exactRecovery reliability watch and IA-64 NaT
serialization issue remain independent of MFCR.

## Regression and closeout

Full Debug CTest registered 70 tests. 64 passed, none of the executed tests
failed, and six were unavailable. CTest returned 8. The unavailable tests
were SyscallTests, DebuggerTests, ProfilerTests, FuzzerTests, VMIsolationTests
and ELFValidationTests. The known MinGW WinSock build limitations remain
outside this phase. PPC64 Phases 1–55 passed in the available suite.

Phase 16 passed in CTest and in five additional unchanged runs, each with
1,522 checks. No exactRecovery mismatch occurred in these runs. Historical
intermittency remains unresolved. The supplementary IA-64 ISA test returned
3 at the NaT serialization assertion in test_isa_plugin.cpp:1551. IA-64 SAL,
ACPI, interrupt controller, Processor Interrupt Block, EFI memory map and
VM checkpoint tests passed. No IA-64 code was changed. A separate IA-64
repair track is recommended for NaT serialization.

The v11 checkpoint layout and older readers remain unchanged. The
supplementary checkpoint tests passed. The next phase should implement and
qualify MFOCRF independently, including FXM selection and invalid-mask
behavior, before continuing from the authenticated sort frontier.

Evidence is stored under E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase55.
