# IA64 RECOVERY12 — break.i qualification and Linux continuation

## Result

**Outcome B.** The implementation and all scoped controlled qualification gates passed. The fixed runner delivered the authentic `break.i 0x100000` fault and advanced through the guest handler to an RFI that restored CPL 3. The handler later returned to an address that the runner could not fetch from its 512 MiB guest memory. No instruction at that address was decoded or retired, so userspace execution is not verified and Phase 9 remains open.

The bounded Linux replay therefore establishes handler progress and a CPL 3 return attempt, but not execution of an authentic userspace instruction.

## Repository and accepted inputs

Work was performed on `IA64` in `D:\dev\guideXOSHypervisor_IA64`. The starting checkout was verified at `b4453f56c3c7dc1eec0929f11508c6a51ab53441`, clean, ahead 4 and behind 0 against the available `origin/IA64` ref. `.phase` was not changed. The RECOVERY10 and RECOVERY11 reports and evidence verifiers were rechecked.

The replay used the accepted RECOVERY10 post-mux2 checkpoint and strict recorded guest identity. The checkpoint rehashed to `3E169DE2EF8770F3F6063B10004835E475A1A0CE5589C0FCDF4E348024C322DA` (574,309,252 bytes). The initrd extracted from it rehashed to `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B` (9,077,124 bytes), matching the accepted RECOVERY3 initrd. Accepted `linux.gz` and `bootia64_exact.efi` identities are `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` and `D1AE6A8433971EC191B86D40371CDD1CD27E4EB360B5B487089593FC394245DA`.

## Architecture and earliest incorrect transition

Intel Volume 3 identifies `break.i imm21` as I19. Its operation is predicated: only a true `PR[qp]` takes the Break Instruction fault, and the zero-extended `imm21` is placed in IIM. The form fixes major opcode 0, x3=0 and x6=0. The immediate is split between slot bits 6–25 and bit 36. The X-unit form is separate: `break.x` takes the low 21 bits from `imm62`, whose upper 41 bits come from the L slot. Intel Volume 2 defines the Break Instruction vector offset `0x2c00` and the interruption-resource behavior when PSR.ic is clear. GNU Binutils independently describes `break.i` as I0 with x3=0, x6=0 and IMMU21, and defines the split IMMU21 bit positions.

- [Intel IA-64 Volume 3, Break instruction and I19 form](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-vol-3-manual.pdf#page=38)
- [Intel IA-64 Volume 2, interruption state and Break vector](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-software-developer-rev-2-3-vol-2-manual.pdf)
- [GNU Binutils IA-64 I-unit opcode table](https://sources.debian.org/src/binutils/2.43.1-5/opcodes/ia64-opc-i.c)
- [GNU Binutils IMMU21 field definition](https://gnu.googlesource.com/binutils-gdb/%2B/refs/tags/binutils-2_43/include/opcode/ia64.h)

The accepted guest bundle at `0xa00000010000b8a0` is `004000000500f0480010480000000008`: template `0` (MII), slot 2 is an I-unit instruction, predicate p0 is true, raw slot is `0x1000000000`, and the decoded immediate is `0x100000`. RECOVERY11's production decode probe recorded this slot as `NOP`. The earliest wrong transition was the I-unit decoder classifying both x6=0 and x6=1 under the generic NOP path. The fetched form never reached the existing BREAK execution path.

The decoder now recognizes I19 before the I18 NOP/HINT family. It extracts immediate bits 6–25 and 36, preserves the predicate and raw bits, and leaves x3/x6 neighbors to their own decoders. Tests cover immediate boundaries, p1 decoding, nop.i, hint.i, chk.s.i and a neighboring I19-family x6 value.

## Fault delivery and restart

On a true predicate, BREAK execution uses the instruction-group predicate snapshot and enters the guest Break vector. PSR.ic controls collection of interruption resources; it does not suppress the fault. With PSR.ic set, the path records IIP, IPSR.RI, IIM and clears IFS.v, records ISR.ei and enters IVA+`0x2c00` using the vector PSR defaults. With PSR.ic clear, it still vectors, sets ISR.ni/ei and preserves uncollected resources. A false predicate retires without a break fault.

Successful instruction completion now maintains CR.IIPA, which is already part of the serialized CPU control-register state. The fault path does not advance IIPA or commit unrelated instruction state. The production-path regression verifies precise slot-two state, memory/register failure atomicity, serialization from the handler state, deterministic restore, RFI to the exact bundle/slot and re-delivery after restart. It also covers the PSR.ic-clear case and adjacent break forms.

The authentic trace records:

| Field | Observed value |
| --- | --- |
| Bundle / slot | `0xa00000010000b8a0`, slot 2, I unit |
| Template / raw bundle | MII / `004000000500f0480010480000000008` |
| Raw slot / predicate / immediate | `0x1000000000` / p0 true / `0x100000` |
| Vector / handler | `0x2c00` / `0x4002c00` |
| Collected state | IIP=`0xa00000010000b8a0`; IIPA=`0xa00000010000b8a0`; IPSR=`0x1410085a6000`; ISR=`0x40000000000`; IIM=`0x100000` |
| Vector PSR | `0x1008020000` |

The raw event lines are in the RECOVERY12 boot trace listed in the evidence manifest.

The IIPA value follows the last successfully retired instruction. The two preceding slots in the same MII bundle retired before the slot-two break, so the retained IIPA correctly names the same bundle as the faulting IIP.

## Authentic Linux frontier

The pre-fix reproduction restored the same accepted checkpoint and observed the same bundle. The prior production probe logged `raw=0x1000000000 type=NOP disassembly=nop`; its raw bundle dump matches the fixed replay byte for byte.

The fixed Release runner (`ia64_iso_matrix.exe`, SHA-256 `5EFFE02D960863A402DF612EB58CF53C1B7623F099F61D7F1030A129FB54AF58`) replayed the accepted checkpoint with strict guest identity and a 49,000,000-step upper bound. It exited with status 0, but the runner's terminal state is authoritative: `ERROR`, `panic=yes` in the VM wrapper, reason `Unhandled exception: CPU execution failed`, after 7,505,906 continuation cycles. The cycle/step field is not an independent retirement counter.

The fixed trace shows the authentic break decode and vector delivery above. Linux then ran through the break handler and subsequent kernel exception-return activity. The next observed terminal transition is an RFI at bundle `0x400bfb0`, slot 2, raw RFI encoding `0x40000000`. Its restored IIP is `0x2000000000001510`, restored slot is 0, and restored PSR is `0x1013085a6000` (CPL 3, IC=1). The next instruction bundle could not be fetched: the first bundle-fetch fault reports address `0x2000000000001510` outside the mapped guest memory size `0x20000000`. No raw target instruction is available because fetch failed before decode.

The terminal snapshot records IIP/IP=`0x2000000000001510`, PSR/IPSR=`0x1013085a6000`, ISR=`0x20000000000`, IFA=`0x7fffff01fffff630`, ITIR=`0xb38`, IHA=`0x7fffff01fffff630`, IFS=`0`, r1/GP=`0xa000000100ea2530`, r8=`0`, r12/SP=`0x60000fffffb1be10`, and BR0=`0xa00000010081a1d0`. The `FIRST_FAULT_TRAP` records a `bundle_fetch` bounds error at that address. This is the earliest demonstrated cause of the terminal stop; no CPU mismatch is inferred from the missing fetch.

The captured printk buffer contains kernel initialization through the md5 self-test message and no `/init` launch message. A CPL 3 return target was restored, but no instruction at that target was fetched or retired. Init launch and userspace execution are therefore not claimed.

## Qualification and evidence

Debug and Release focused tests passed: `test_isa_plugin.exe breakfault` and the full `test_new_instructions.exe`. The Release configuration is `-O2 -g` without `NDEBUG`. All 12 selected RECOVERY11 CTest cases passed, followed by passing `test_isa_plugin.exe`, `test_ia64_interrupt_controller.exe`, `test_ia64_processor_interrupt_block.exe` and `test_ia64_single_cpu_context_switch.exe`. The selected CTest cases ran in two filters (tests 1–11 and test 17) because the command shell did not preserve alternation in the original regex. The final logs are listed in the evidence manifest. Full CTest was not run; the historical bootstrap, debugger, syscall-dispatcher, and ELF-validation targets remain outside this scoped matrix.

RECOVERY10's MUX2 verifier and both RECOVERY11 mask/guest verifiers pass. The RECOVERY12 evidence root is `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY12`; its selected artifacts and accepted checkpoint inputs are hashed in [IA64_RECOVERY12_EVIDENCE_SHA256.txt](IA64_RECOVERY12_EVIDENCE_SHA256.txt). Large checkpoint and runner artifacts remain outside Git.

Phase 9 remains open. No push was performed.
