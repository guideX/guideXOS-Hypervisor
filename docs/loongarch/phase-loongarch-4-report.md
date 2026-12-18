# LOONGARCH-4 qualification report

## Outcome

**Outcome A — LOONGARCH-4_ACCEPTED.** All eleven gates pass for the
documented LA64 application-level subset.

| Gate | Result |
|---|---|
| A | PASS — 2,537 preserved checks in each configuration |
| B | PASS — 32 GNU-assembled opcodes and unsupported controls |
| C | PASS — nine logical operations, including canonical ANDI NOP |
| D | PASS — sixteen shift and rotation operations |
| E | PASS — three constant operations and intermediate values |
| F | PASS — four PC-relative operations, including wraparound tests |
| G | PASS — production VM at two placements, 456 instructions each |
| H | PASS — 384 probe steps and both 456-step QEMU traces match |
| I | PASS — twelve in-memory replay boundaries and disk replay after a store |
| J | PASS — nine selected CTests in both configurations and protection checks |
| K | PASS — source, fixtures, evidence and limitations documented |

The SSH live-remote query returned `Permission denied (publickey)` in
noninteractive mode. The interactive OpenSSH configuration requested a key
passphrase. The cached upstream at the start was
`a6ec00735c607c75496f3a6e77a7b67feddce285`; the live remote SHA could not
be verified. Publication is tracked separately from technical acceptance.

## Scope and starting state

The starting checkout was `D:/dev/guideXOSHypervisor_LOONGARCH` on LEON2_RDT, branch `LOONGARCH64`, HEAD `fd7c28a9888fc0fa6f3b1f29d9954de3fc1514b3`. The worktree was clean and the branch was one commit ahead of its cached upstream. The accepted LOONGARCH-3, -2 and -1 commits are ancestors. The shared `.phase` remains unchanged.

The baseline was independently rerun with 680, 561 and 1,296 checks per configuration, totaling 2,537. The accepted core objects from the clean LOONGARCH-3 builds were reused, with newly compiled test harnesses and separate evidence paths. The updated production LA64 object and qualification harnesses were compiled separately for Debug and optimized Release with assertions enabled. Four unchanged shared regression targets were linked from their existing objects. The VM checkpoint target was linked with the updated LA64 object. No historical evidence was overwritten.

The normative reference is [LoongArch Volume 1 V1.11](https://www.loongson.cn/uploads/images/2025032109191292796.%E9%BE%99%E6%9E%B6%E6%9E%84%E5%8F%82%E8%80%83%E6%89%8B%E5%86%8C%E5%8D%B7%E4%B8%80_r1p11.pdf), with the [English Volume 1](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html) and [ABI specifications](https://github.com/loongson/la-abi-specs) as supplementary references. The English page identifies itself as V1.10.

## Instruction inventory and encodings

The previously qualified 28 instructions are ADD.W, ADD.D, ADDI.W, ADDI.D, SUB.W, SUB.D, B, BL, JIRL, BEQ, BNE, BLT, BGE, BLTU, BGEU, BEQZ, BNEZ, LD.B, LD.BU, LD.H, LD.HU, LD.W, LD.WU, LD.D, ST.B, ST.H, ST.W and ST.D. The 32 additions are listed below. All instructions are four bytes, fetched little-endian. The match condition is `(word & mask) == match`.

| Instruction | Match | Mask | Operands |
|---|---:|---:|---|
| and | `0x00148000` | `0xffff8000` | rd, rj, rk |
| or | `0x00150000` | `0xffff8000` | rd, rj, rk |
| xor | `0x00158000` | `0xffff8000` | rd, rj, rk |
| nor | `0x00140000` | `0xffff8000` | rd, rj, rk |
| andn | `0x00168000` | `0xffff8000` | rd, rj, rk |
| orn | `0x00160000` | `0xffff8000` | rd, rj, rk |
| andi | `0x03400000` | `0xffc00000` | rd, rj, ui12 |
| ori | `0x03800000` | `0xffc00000` | rd, rj, ui12 |
| xori | `0x03c00000` | `0xffc00000` | rd, rj, ui12 |
| sll.w | `0x00170000` | `0xffff8000` | rd, rj, rk |
| srl.w | `0x00178000` | `0xffff8000` | rd, rj, rk |
| sra.w | `0x00180000` | `0xffff8000` | rd, rj, rk |
| sll.d | `0x00188000` | `0xffff8000` | rd, rj, rk |
| srl.d | `0x00190000` | `0xffff8000` | rd, rj, rk |
| sra.d | `0x00198000` | `0xffff8000` | rd, rj, rk |
| rotr.w | `0x001b0000` | `0xffff8000` | rd, rj, rk |
| rotr.d | `0x001b8000` | `0xffff8000` | rd, rj, rk |
| slli.w | `0x00408000` | `0xffff8000` | rd, rj, ui5 |
| srli.w | `0x00448000` | `0xffff8000` | rd, rj, ui5 |
| srai.w | `0x00488000` | `0xffff8000` | rd, rj, ui5 |
| rotri.w | `0x004c8000` | `0xffff8000` | rd, rj, ui5 |
| slli.d | `0x00410000` | `0xffff0000` | rd, rj, ui6 |
| srli.d | `0x00450000` | `0xffff0000` | rd, rj, ui6 |
| srai.d | `0x00490000` | `0xffff0000` | rd, rj, ui6 |
| rotri.d | `0x004d0000` | `0xffff0000` | rd, rj, ui6 |
| lu12i.w | `0x14000000` | `0xfe000000` | rd, si20 |
| lu32i.d | `0x16000000` | `0xfe000000` | rd, si20 |
| pcaddi | `0x18000000` | `0xfe000000` | rd, si20 |
| pcaddu12i | `0x1c000000` | `0xfe000000` | rd, si20 |
| pcaddu18i | `0x1e000000` | `0xfe000000` | rd, si20 |
| pcalau12i | `0x1a000000` | `0xfe000000` | rd, si20 |
| lu52i.d | `0x03000000` | `0xffc00000` | rd, rj, si12 |

For register formats, rd is bits 4:0, rj is 9:5, and rk is 14:10. Immediate fields start at bit 10 for 5-, 6- and 12-bit forms, and at bit 5 for 20-bit forms. LU32I.D also reads the original rd. The assembler fixture contains three register or immediate cases per opcode and six unsupported controls.

## Semantics and arithmetic safety

Logical operations use all 64 bits. ANDN and ORN complement rk. ANDI, ORI and XORI zero-extend their 12-bit immediates. The canonical NOP is ANDI r0,r0,0 and retires normally. All operands are read before destination writes, and writes to r0 are discarded.

Word shifts and rotations use the low 32 bits, mask register counts to five bits and sign-extend the result. Doubleword forms use 64 bits and six count bits. Immediate counts are unsigned. Unsigned shifts, explicit sign filling and C++20 rotation operations avoid signed overflow and full-width shifts.

LU12I.W sign-extends the constructed word. LU32I.D preserves the old low word and sign-extends the immediate into the upper part. LU52I.D combines the immediate with the low 52 bits of rj. PCADDI, PCADDU12I and PCADDU18I add a signed immediate scaled by 4, 4096 and 262144 respectively to the current PC. PCALAU12I adds the 4096-scaled displacement and clears the low 12 address bits. Address arithmetic wraps modulo 2^64. The address instructions perform no memory access.

## Production fixture

The position-independent program constructs 0x0123456789abcdef, initializes eight doublewords, mixes them with logical operations, shifts and rotations, stores the results and computes a rolling checksum. A BL/JIRL helper saves the link on an aligned stack frame and restores SP. The host stops at the symbol `transform_done`. The same 312 code bytes run at 0x10000 and 0x20000, with data and stack moved by 0x10000. The saved link in the stack differs by that relocation amount.

The independent Python model in `integer-transform-expected.py` produces the following array and checksum.

```text
array[0]=0xfedcbe9af7557214
array[1]=0xfedcba9af6d5ba7f
array[2]=0xfedcba9af655b27e
array[3]=0xfedcbe9af7d5ba6d
array[4]=0xfedcbe9af755b26c
array[5]=0xfedcba9afed5ba5f
array[6]=0xfedcba9afe55b25e
array[7]=0xfedcbe9affd5ba4d
checksum=0x6e47802c2c7c234b
```

Each placement retires 456 instructions. The test checks all 32 new identities, data and stack sentinels, relocated link values and equal relative instruction paths. The production VM steps through the registered LA64 plugin. The separate ELF files serve QEMU Linux-user only.

## Qualification and evidence

The focused suite exhausts all 32^3 register fields for each new three-register opcode, exercises every immediate shift/rotation count, checks immediate boundaries and all logical immediate bits, and uses fixed-seed randomized register values. It checks PC, retirement, aliases, r0 and unrelated registers. Additional full-width PC arithmetic tests cover addresses outside the VM's representable fetch range.

The VM test captures checkpoints around constant construction, shifts, rotation, address construction, transformed stores, the helper after its link is saved, and completion. Fresh VMs replay the exact trace tail after the original live state is modified. A generic GXVMCKPT v2 disk checkpoint is captured immediately after a transformed store and replayed in a fresh VM. Existing serialization formats remain unchanged.

The protection tests construct an NX readable address and load it, construct a read-only address and reject a store, and construct an unmapped address and reject a load. Existing LOONGARCH-3 tests recheck fetch permissions, alignment, bounds and fault non-retirement.

GNU Binutils 2.42 assembled the fixtures independently. Linker relaxation was disabled. The fixture build script verifies identical program bytes at both placements. QEMU 8.2.2 linux-user runs with `-cpu la464` and GDB multiarch 15.1 records each boundary. The probe uses 96 assembled encodings with four initial register patterns, and the program runs at both placements. The reference wrapper stops outside the qualified interval.

| Tool or artifact | SHA-256 |
|---|---|
| GNU assembler | `e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d` |
| GNU objdump | `ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5` |
| QEMU | `4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596` |
| GDB | `0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07` |
| Normative V1.11 PDF | `5a1a2b3117a1beb82155ed4f93f7be0b6ba6eb596ca6f3ba3bbd5245021707f8` |
| integer-ops.bin | `286a4cc5a6b8323335775798d5030be1a585e9fb30a08e8b42b001acffc98fb7` |
| integer-transform.bin | `83b0f7f8751fdc37031c79b27f152d45538a1ccea603daea536ec478636b2e2d` |

External evidence is under `E:/CodexArtifacts/guideXOS_Hypervisor/phase-loongarch4-fd7c28a-20261217`. It contains reference ELFs, disassembly, symbols, traces, state and memory images, checkpoint files, build logs and CTest logs. The comparison script checks each trace row and both initial and final state and memory images.

The focused suite executes 1,869,088 checks per configuration, including
461,789 exhaustive cases and 2,048 randomized cases. With the 2,537 baseline
checks, the total is 1,871,625 per configuration. All nine selected CTests
pass in Debug and Release. The QEMU comparison matches 384 probe boundaries
and 456 boundaries at each program placement, including all GPRs, PCs,
instruction words, store addresses, widths and bytes. Both 8 KiB memory images
and initial and final register states match at each placement.

## Limits and next phase

The fixed ordinary-RAM alignment profile remains in effect. Privilege, CSRs, CPUCFG, MMU/TLB, architectural exception delivery, atomics, barriers, floating point, vectors, devices, SMP, ELF loading, firmware and Linux boot remain deferred. Existing IA-64 NaT serialization and Winsock linkage defects, the earlier Release ISA-plugin timeout and incomplete RISC-V execution target are recorded in prior reports. Unrelated targets were not rebuilt or repaired in this phase.

Recommend LOONGARCH-5 qualify signed and unsigned comparisons, ADDU16I.D and the ALSL family with independent encoding, execution and replay evidence. Keep platform and privileged work separate.
