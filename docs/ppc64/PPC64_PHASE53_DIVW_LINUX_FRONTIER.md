# PPC64 Phase 53: DIVW and Linux Frontier

## Result

Phase 53 adds signed word division (`divw[o][.]`) to the production PPC64 decoder, disassembler, and execution path. Debug and Release each passed 33,629 Phase 53 checks with zero failures. The unchanged Linux guest retired the captured DIVW, then stopped at the next reproducible unsupported instruction.

The work started from Phase 52 commit `26c69ba24a2d675d49364a1e482fff7fee3bd9c7`. The IA-64 `.phase` marker was not changed. QEMU remains a source reference only; no QEMU runtime was launched.

## Decode and execution

The authentic instruction at NIP `0xC000000001F21F94` is `0x7D484BD6`:

| Field | Value |
|---|---:|
| Primary opcode | 31 |
| RT | 10 |
| RA | 8 |
| RB | 9 |
| OE | 0 |
| XO | 491 |
| Rc | 0 |

The production decoder prints `divw r10,r8,r9`. OE remains separate from the nine-bit XO, and Rc remains separate from both.

DIVW reads the low 32 bits of RA and RB as signed operands and truncates the quotient toward zero. Source registers are captured before RT is written, so all register alias arrangements work. The ISA leaves DIVW's high result word undefined; the interpreter deterministically zero-extends the quotient's low 32 bits, matching the pinned QEMU PPC64 translator. For divide-by-zero and `INT32_MIN / -1`, the ISA leaves the result and Rc relation bits undefined; this implementation chooses zero deterministically.

With OE=1, divide-by-zero or signed overflow sets XER.OV, XER.OV32, and sticky XER.SO. A normal quotient clears OV and OV32 while preserving sticky SO. OE=0 preserves XER. Rc=1 updates only CR0 using the post-OE XER.SO value. SF=0 compares the signed 32-bit quotient; SF=1 compares the selected zero-extended 64-bit GPR value. Rc=0 preserves CR. The instruction does not access memory.

The behavior follows the [Power ISA v3.0C DIVW definition](https://ftp.libre-soc.org/PowerISA_public.v3.0C.pdf#page=94) and the [pinned QEMU DIVW translator](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/translate.c#L1670-L1706) with its [narrow-mode Rc comparison](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/translate.c#L1541-L1567). The target-scoped `PPC64_LEGACY_DIVW_UNSUPPORTED` definition keeps the Phase 28 and Phase 52 historical frontiers intact.

## Qualification

Each Debug and Release run reported 33,629 unique Phase 53 checks and zero failures (33,631 total harness checks). Qualification covered:

- The authentic XO-form word, all four OE/Rc disassemblies, and neighboring unsupported divide forms.
- Twelve independent signed input pairs, each run across SF, PR, OE, and Rc combinations; this includes negative truncation, zero quotient, divide-by-zero, and `INT32_MIN / -1`.
- All 32,768 RT/RA/RB register triples, including GPR0/GPR31 and every alias pattern.
- CR0, XER OV/OV32/SO, CA/CA32 preservation, NIP, cycles, timebase, RAM, and interrupt state.
- Two fresh authentic guest replays from the unchanged kernel, configuration, and FDT.

Debug CTest regressions for PPC64 Phase 28 and Phase 52 both passed after preserving their legacy unsupported-DIVW behavior.

## Authentic Linux continuation

The kernel, configuration, and FDT hashes matched the Phase 52 inputs:

- Kernel: `c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd`
- Configuration: `592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa`
- FDT: `780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37`

Both runs used the POWER9 DD2.0 PVR `0x004E1200` and LPID 1. At the captured DIVW, R8 and R9 both contained `0x10`, and pre-instruction R10 was zero. The independently computed and actual R10 after retirement was `1`. NIP advanced to `0xC000000001F21F98`; cycles and timebase each advanced once. CR, XER, RAM, and interrupt state were preserved.

Both replays retired 2,861,671 instructions including DIVW and stopped at the next attempted NIP, `0xC000000001F21F98`, on word `0x7D2A49D6`. That word has primary opcode 31 and XO 235, remains unsupported, and is attributed to `of_flat_dt_get_addr_size_prop+0x88`. Fetch translation and execute permission succeeded. The runs agreed on the final CPU state, RAM fingerprint `0xf43db90885308029`, and trace digest `0xbbd11bb22322ea71`.

This establishes retirement of DIVW and the next unsupported frontier. It does not establish successful Linux boot or completion of the containing device-tree routine.

## Artifacts

Accepted Debug and Release evidence is under `E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase53\debug-qualified-final` and `...\release-qualified-final`. The recursive manifest contains 34 files, with zero verification mismatches; its SHA-256 is `0cf38a35886814525ffc15f16c6161349463a1022148785da40767d1404bb5c4`.

PPC64-53 is complete. PPC64-54 is next.
