# AARCH64-25 — MDSCR_EL1 profile audit

**Outcome:** `MDSCR_DEBUG_PROFILE_CONFLICT`

## Decision

No MDSCR_EL1 write was accepted and no AArch64 source or test code was changed.
The authentic Linux request is only `TDCC=1`, but the selected virtual CPU
does not expose a coherent Armv8 debug profile. A truthful Armv8.0
`ID_AA64DFR0_EL1` value implies at least two breakpoint comparators, two
watchpoint comparators, one context-aware breakpoint, and the baseline debug
controls behind MDE and SS. The production CPU has none of those mechanisms.
The DFR0 DebugVer field has no defined “debug absent” value that can make a
TDCC-only register appear consistent. The requested TDCC write is therefore
blocked before implementation; inventing feature-ID values or treating
meaningful controls as harmless would violate the requested profile contract.

The next authentic Linux instruction after the MDSCR write is itself
`MRS X1, ID_AA64DFR0_EL1`, so even a TDCC-only write would stop at the next
unimplemented operation. The unchanged Linux kernel remains at the accepted
53,952-retirement frontier.

## Repository and accepted baseline

- Host: `LEON2_RDT`.
- Checkout: `D:\dev\guideXOSHypervisor_AARCH64`.
- Branch: `AARCH64`.
- Starting HEAD: `7ca5966b69f9e745934ff6830d71cc0781d2718e`.
- Remote: `origin` → `git@github.com:guideX/guideXOS-Hypervisor.git`.
- Upstream: `origin/AARCH64`; local tracking-ref relation at preflight was
  0 ahead / 0 behind. No fetch or history operation was performed.
- Starting worktree: clean.
- Architecture marker at start and end:

  ```ini
  project=guideXOS_Hypervisor_AARCH64
  last_completed=AARCH64-24
  next_expected=AARCH64-25
  ```

- The repository-root `.phase` is IA-64 and was not changed.
- AARCH64-24R1 accepted the CPU’s CPACR profile, absent-feature UNDEFINED
  delivery, CPU identification, and the 53,952-instruction Linux frontier.

The phase-25 source manifest and execution logs are under
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25`.

## Authentic Debian inputs

The production AArch64 Linux harness used the unchanged Debian arm64 Linux
6.12.115-2 Image, the accepted DTB, and the accepted live-Linux checkpoint.

| Artifact | Size | SHA-256 | Verification |
|---|---:|---|---|
| Image | 37,730,816 bytes | `5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E` | Recomputed in this phase |
| Debian package | — | `9DAD85F0DC4861FCADE208D22ABDA477A7F3DD9417F9DD3E94BC1285562611CD` | Accepted AARCH64-24R1 identity; package file was not rehashed here |
| DTB | 1,154 bytes | `B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA` | Recomputed in this phase |
| Accepted live checkpoint | 134,220,186 bytes | `7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C` | Recomputed in this phase |

Entry remained RAM 128 MiB at physical base 0, Image load/entry PC 0, DTB at
`0x06000000`, EL1h, PSTATE `0x3C5`, MMU off, DAIF masked, X0=`0x06000000`, and
X1–X3 zero. No guest input or machine geometry changed.

## Reproduced Linux frontier

Two independent cold runs used a 131,072-attempt ceiling. Both stopped on
attempt 53,953 after 53,952 retired instructions at EL1 PC `0x1D2393C`:

```asm
0x1D23938  0xD2820001  MOVZ X1, #0x1000
0x1D2393C  0xD5100241  MSR  MDSCR_EL1, X1
0x1D23940  0xD5380501  MRS  X1, ID_AA64DFR0_EL1
```

The adjacent words were read directly from the verified Image at its
physical-zero offsets and decoded from the A64 and system-register encodings.
The MDSCR system-register key is `(op0,op1,CRn,CRm,op2)=(2,0,0,2,2)`.
`0xD5100241` is a write to that key with Rt=1, so X1 is the source. Its
authentic value is `0x1000`, requesting only MDSCR_EL1.TDCC. The next word
uses the ID_AA64DFR0_EL1 key `(3,0,0,5,0)` and is a read into X1.

At the unsupported MDSCR instruction, both cold runs recorded:

- EL1, PSTATE `0x000003C5`, NZCV `0`.
- X1=`0x1000`, X30=`0x1D23158`, SP_EL1=`0x24F6000`.
- ELR_EL1=`0x1D23150`, SPSR_EL1=`0x3C5`, ESR_EL1=`0`, FAR_EL1=`0`.
- SCTLR_EL1=`0x30F00920`; TCR_EL1, TTBR0_EL1, TTBR1_EL1, and MAIR_EL1 are
  zero; SCTLR_EL1.M is clear.
- Timer counter `53,952`.
- GIC pending/active/enabled counts `0/0/0`; IRQ not asserted.
- PL011 output and pending TX/RX bytes are all zero.
- RAM FNV-1a 64-bit fingerprint `0x3BCBD55F6CFE6FE5`.
- Classification `UnsupportedFeature`; the faulting MSR did not retire and
  PC remained `0x1D2393C`.

MDSCR_EL1 has no CPU field, reset value, readback, or checkpoint slot in the
current implementation. Its initial value is therefore unmodeled; it is not
assumed to be zero.

The two cold trace files are byte-identical with SHA-256
`6C445C1170E547ACE304880D58639B2D85F3018BB85B37B975126D386306E73E`.
Both cold CPU state records are version 3 and 400 bytes, with SHA-256
`4E0FD2AB46512D72CF148A715E8D151A58C19836351348998995B3DE686AF605`.

The accepted checkpoint restored independently at PC `0x36A54`, timer 32,
then reproduced the same final PC, CPU state, RAM fingerprint, and
unsupported classification after 53,920 retired instructions and 53,921
attempts. Its trace suffix matched the cold run after the original 32
checkpoint-prefix records across all 53,921 records. The restored CPU state
record is also 400 bytes. This qualifies only the existing pre-MDSCR
checkpoint path; no MDSCR state was captured or replayed.

## Current CPU system-register and debug profile

The production decoder recognizes MRS/MSR system-register forms only for
`op0=3`. MDSCR_EL1 uses `op0=2`, so the authentic word currently reaches the
generic unsupported instruction path. The system-register execution table
has no MDSCR, DCC, ID_AA64DFR0_EL1, or ID_AA64DFR1_EL1 entry. The virtual CPU
does not model MDSCR_EL1, debug communication registers, debug comparators,
software single-step, or the debug-state/EDSCR interface.

The existing guest-visible identification values remain:

| Register | Value | Current contract |
|---|---:|---|
| ID_AA64PFR0_EL1 | `0x01FF0011` | EL0/EL1 AArch64, no FP/AdvSIMD, no EL2/EL3, GIC interface present, no SVE |
| ID_AA64PFR1_EL1 | `0` | No PFR1 extension fields claimed |
| ID_AA64DFR0_EL1 | Not implemented | An access is currently a host-side unsupported system-register operation; no guest readback is claimed |
| ID_AA64DFR1_EL1 | Not implemented | No guest readback is claimed |

The exact Linux successor is an MRS of DFR0. The current feature-ID test suite
checks PFR0/PFR1 but not DFR0/DFR1. It would be inaccurate to report
`ID_AA64DFR0_EL1=0` as “debug not implemented”: Arm defines DebugVer `0b0110`
for Armv8.0 and reserves all other DebugVer values. In the same register,
BRPs and WRPs use `0b0000` as reserved, so the lowest valid counts are two
breakpoints and two watchpoints. With base Armv8.0 DFR1 reserved as zero,
CTX_CMPs `0b0000` also reports one context-aware breakpoint.

The selected execution engine has none of these comparators. A DebugVer 6
readback would therefore promise debug machinery the CPU cannot honor, while
an invented “no debug” DFR0 value would be reserved. This is the profile
conflict that blocks MDSCR acceptance. Arm’s DFR0 definition and the
all-RES0 DFR1 baseline are linked below.

## MDSCR_EL1 field audit

The audit uses the Arm A-profile register description. “Unsupported” below
means no guest behavior is implemented in this checkout; it is not a claim
that Arm defines the field as RAZ/WI.

| Bits | Field | Architecture / dependency | Selected CPU result and classification |
|---:|---|---|---|
| 63:51 | Reserved | RES0 in the selected base profile | Would be RES0 |
| 50 | EnSTEPOP | FEAT_STEP2 software-step operation control | Extension absent; RES0 |
| 49:35 | Reserved | RES0 in the selected base profile | RES0 |
| 34 | EnSPM | FEAT_SPMU system-PMU access control | Extension absent; RES0 |
| 33 | TTA | FEAT_TRBE_EXT or FEAT_ETEv1p3 trace access/save-restore | Extension absent; RES0 |
| 32 | EMBWE | FEAT_Debugv8p9 extended breakpoint/watchpoint enable | Extension absent; RES0 |
| 31 | TFO | FEAT_TRF trace-filter state | Extension absent; RES0 |
| 30 | RXfull | Debug communication status / EDSCR save-restore | Requires DCC and debug state; unsupported |
| 29 | TXfull | Debug communication status / EDSCR save-restore | Requires DCC and debug state; unsupported |
| 28 | Reserved | RES0 | RES0 |
| 27 | RXO | EDSCR save-restore state | Requires EDSCR/OSLSR state; unsupported |
| 26 | TXU | EDSCR save-restore state | Requires EDSCR/OSLSR state; unsupported |
| 25:24 | Reserved | RES0 | RES0 |
| 23:22 | INTdis | EDSCR save-restore state | Requires EDSCR/OSLSR state; unsupported |
| 21 | TDA | EDSCR save-restore state | Requires EDSCR/OSLSR state; unsupported |
| 20 | Reserved | RES0 | RES0 |
| 19 | SC2 | FEAT_PCSRv8 with VHE and without FEAT_PCSRv8p2 | Dependencies absent; RES0 |
| 18:16 | RAZ/WI | Architecturally read-as-zero/write-ignored | Must be RAZ/WI in a conforming implementation |
| 15 | MDE | Enables breakpoint, watchpoint, and vector-catch exceptions | Meaningful baseline control; effects absent |
| 14 | HDE | EDSCR HDE save/restore; conditional on OSLSR_EL1.OSLK | Debug state/OSLSR absent; unsupported |
| 13 | KDE | Enables debug exceptions within EL_D | Meaningful baseline control; effects absent |
| 12 | TDCC | Traps eligible EL0 DCC accesses | Architected control; blocked by inconsistent debug profile |
| 11:7 | Reserved | RES0 | RES0 |
| 6 | ERR | EDSCR ERR save/restore; conditional on OSLSR_EL1.OSLK | Debug state/OSLSR absent; unsupported |
| 5:1 | Reserved | RES0 | RES0 |
| 0 | SS | Enables software single-step for AArch64 EL_D | Meaningful baseline control; step exceptions absent |

MDSCR_EL1 direct MRS/MSR access from EL0 is architecturally UNDEFINED;
EL1 accesses use the encoding above. The current CPU does not reach those
privilege semantics because it does not recognize the MDSCR encoding. TDCC,
MDE, KDE, and SS have architecturally meaningful effects. Other debug-state
fields are not safely reducible to “fixed zero” without defining the debug
state and OSLSR/EDSCR contract. TDCC, MDE, KDE, and SS have architecturally
unknown warm-reset values; the current CPU defines no MDSCR reset profile.

## TDCC behavior audited but not implemented

Arm specifies TDCC bit 12 to trap EL0 accesses to MDCCSR_EL0 and, while the PE
is not in Debug state, DBGDTR_EL0, DBGDTRTX_EL0, and DBGDTRRX_EL0. With no EL2
or EL3, the eligible trap destination is EL1 and the exception class is
`0x18`. MDCCSR_EL0 is read-only and uses `(2,3,0,1,0)`. DBGDTR_EL0 uses
`(2,3,0,4,0)`; DBGDTRRX_EL0 reads and DBGDTRTX_EL0 writes use
`(2,3,0,5,0)`. The data-transfer aliases share an encoding and direction
matters. TDCC=0 disables only this trap mechanism; it does not provide a DCC
transport or justify invented data.

The ISS for EC `0x18` must be computed from the actual trapped MRS/MSR fields,
Rt, and direction; for an A64 trap IL is one. The current helper already
contains the generic system-register ISS bit packing, but there is no DCC
register decoder or TDCC exception path. No EL0 DCC trap, syndrome, vector,
handler, ERET, side-effect, or exception-priority test was run because doing
so would first require a truthful debug profile.

## Snapshots and historical compatibility

CPU checkpoint format remains version 3 with a 400-byte CPU record. No
MDSCR/debug-state slot exists in the CPU object or CPU checkpoint. The old
accepted full Linux checkpoint remains readable and reproduces its existing
continuation, as recorded above. There is no MDSCR state for a before/after
MSR, after-trap, or post-MSR snapshot qualification. The phase adds no
snapshot schema change.

## Verification and scope

- Baseline cold Linux: two independent runs, same 53,952 retired instructions,
  53,953 attempts, frontier, RAM fingerprint, and trace digest.
- Accepted AARCH64-16 checkpoint: independently restored; 53,920 retired
  continuation instructions; same frontier and RAM fingerprint; all 53,921
  checkpoint trace records equal the cold suffix after the original 32.
- Selected CTest gate: 28/28 passed, 0 failed, 0 skipped.
- Focused existing checks rerun: absent-feature UNDEFINED 1,123/0 failures;
  CPACR profile 240/0; CPU identification 137/0.
- The accepted represented-check total remains 305,631 additive checks; this
  is not a count of unique conditions. AARCH64-25 adds no test conditions.
- The existing build at the starting source HEAD reports `ninja: no work to do`.
  No AArch64 translation unit changed, and this phase makes no new
  changed-file warning claim.
- No MDSCR implementation, new MDSCR suite, guest handler, TDCC runtime test,
  Linux continuation beyond the frontier, phase-marker advance, or source
  mutation was performed.
- `git diff --check` passed for the documentation-only change.
- No QEMU, QAC, or push was used.

## AARCH64-26 recommendation

Define and implement the minimum truthful Armv8.0 debug profile required by
the selected AArch64 CPU contract: DFR0 readback, the minimum breakpoint and
watchpoint comparators and their exception delivery, MDE/KDE behavior,
software-step behavior, debug-state fields, and CPU snapshot state. Keep
trace, PMU, EL2/EL3 debug virtualization, and host debugger integration out of
that scope. Resume MDSCR TDCC only after the feature-ID and field effects can
be reported consistently.

## References

- [Arm A-profile Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest)
- [Arm MDSCR_EL1 register](https://support.arm.com/documentation/ddi0601/latest/AArch64-Registers/MDSCR-EL1--Monitor-Debug-System-Control-Register)
- [Detailed MDSCR_EL1 fields and access pseudocode](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-mdscr_el1.html)
- [Arm ID_AA64DFR0_EL1 register](https://support.arm.com/documentation/ddi0601/2025-06/AArch64-Registers/ID-AA64DFR0-EL1--AArch64-Debug-Feature-Register-0?lang=en)
- [Arm ID_AA64DFR1_EL1 register](https://support.arm.com/documentation/ddi0601/2026-06/AArch64-Registers/ID-AA64DFR1-EL1--AArch64-Debug-Feature-Register-1?lang=en)
- [Arm MDCCSR_EL0 register](https://support.arm.com/documentation/ddi0601/2022-06/AArch64-Registers/MDCCSR-EL0--Monitor-DCC-Status-Register)
- [Arm DBGDTR_EL0 register](https://support.arm.com/documentation/111107/2026-03/AArch64-Registers/DBGDTR-EL0--Debug-Data-Transfer-Register--half-duplex)
- [Arm DBGDTRRX_EL0 register](https://support.arm.com/documentation/111107/2025-12/AArch64-Registers/DBGDTRRX-EL0--Debug-Data-Transfer-Register--Receive)
- [Arm DBGDTRTX_EL0 register](https://support.arm.com/documentation/111107/2025-12/AArch64-Registers/DBGDTRTX-EL0--Debug-Data-Transfer-Register--Transmit)
- [ESR_EL1 system-register trap syndrome](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-esr_el1.html)
- [Pinned Debian Linux source package 6.12.115-2](https://sources.debian.org/src/linux/6.12.115-2/)
