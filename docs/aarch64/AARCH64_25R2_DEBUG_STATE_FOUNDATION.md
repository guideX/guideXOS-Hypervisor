# AARCH64-25R2 — Debug state foundation

## Baseline and scope

The recovered checkout is `D:\dev\guideXOSHypervisor_AARCH64`, branch
`AARCH64`, starting at `fefce1dd90d5627d9e235a79fab26c5516c98e49`.
The clean worktree was two commits ahead and zero behind `origin/AARCH64`,
using the local tracking reference. The architecture marker remains at
`last_completed=AARCH64-24` and `next_expected=AARCH64-25`. The root IA-64
marker is outside this phase.

The [25 report](AARCH64_25_MDSCR_LINUX.md), [25R1 report](AARCH64_25R1_MINIMUM_DEBUG_PROFILE.md)
and [24R1 closure](AARCH64_24R1_UNDEFINED_EXCEPTION_CLOSURE.md) establish the
starting contract. The target is Armv8.0 self-hosted debug with two breakpoint
resources, two watchpoint resources and one context-capable breakpoint within
the two. The proposed `ID_AA64DFR0_EL1` value `0x00101006` remains unadvertised.
The existing PFR0 and PFR1 values remain unchanged.

R2 provisions dormant state. Guest debug register access, instruction and
memory matching, debug exception delivery, software stepping, DCC transfers and
TDCC traps remain unavailable. No instruction or memory execution hook is added.

## Architectural contract

The [Arm A-profile Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest)
and [Arm self-hosted debug overview](https://documentation-service.arm.com/static/6811efe0bcc5b641dc74898a)
are the architectural references. Detailed register descriptions were checked for
[DBGBVR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgbvrn_el1.html),
[DBGBCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgbcrn_el1.html),
[DBGWVR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgwvrn_el1.html),
[DBGWCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgwcrn_el1.html),
[MDSCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-mdscr_el1.html),
[OSLSR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-oslsr_el1.html),
[OSLAR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-oslar_el1.html) and
[OSDLR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-osdlr_el1.html).
Later optional features in the current register descriptions are excluded.

Each comparator stores a 64-bit value and a 32-bit control. Address values use
aligned VA[48:2] with sign extension above bit 48. Breakpoint index 1 can
also hold a 32-bit CONTEXTIDR_EL1 comparison value when BT selects context
matching. Index 0 is address-only. Context capability is determined by the
index and BT, so no independent third comparator or duplicate metadata exists.
Linked address matching uses LBN to refer to the context-capable resource.
The internal setter rejects unsupported breakpoint types and invalid value widths.

| Register | Stored control fields |
|---|---|
| DBGBCR | E[0], PMC[2:1], BAS[8:5], HMC[13], SSC[15:14], LBN[19:16], BT[23:20] |
| DBGWCR | E[0], PAC[2:1], LSC[4:3], BAS[12:5], HMC[13], SSC[15:14], LBN[19:16], WT[20], MASK[28:24] |
| MDSCR | SS[0], ERR[6], TDCC[12], KDE[13], HDE[14], MDE[15], TDA[21], INTdis[23:22], TXU[26], RXO[27], TXfull[29], RXfull[30] |

The selected profile omits AArch32, FEAT_BWE, RME, ABLE and Debugv8.9 banking.
Breakpoint BAS is RES1 in the AArch64-only profile. Watchpoint BAS selects
bytes within the addressed doubleword and LSC selects loads, stores or both.
Watchpoint MASK zero selects no address masking and values 3 through 31 mask
that many low address bits. Reserved encodings and access qualification require
the future matcher to follow the architectural rules. Future data matching needs
the virtual address, access size, direction and privilege for every access.

MDSCR stores the selected fields as a bounded internal representation. ERR,
HDE and the EDSCR save/restore fields depend on OS lock status for architectural
access. Future guest access must implement those conditional rules and DCC
status transitions. The stored DCC words are dormant transfer data. Claim tags
are eight bits. OS lock and OS Double Lock are distinct state bits. The selected
OS lock model has OSLM=0b10 and OSLSR.OSLK at bit 1. OSLAR bit 0 controls the OS
lock. OSDLR bit 0 is the Double Lock control, whose effective behavior also
depends on debug and power state. Those access and power behaviors remain for
later qualification.

## Ownership and reset

Each `Cpu` owns its state by value. Copy and move operations copy the state.
`debugState()` returns a locked copy and `setDebugState()` installs a validated
state under the execution lock. Comparator access checks indices. Reset
reinitializes the entire state on CPU construction and reset.

OS lock resets locked and Double Lock resets unlocked. Architecturally UNKNOWN
comparator values and MDSCR controls use deterministic zero values. Breakpoint
BAS is fixed to `0xf` and all comparator enables are clear. Claim tags and
dormant transfer data start at zero as emulator policy. Reset after restoration
uses the same baseline. The state cannot change guest execution in R2.

## Checkpoint and envelope

Production writes the original 400-byte v3 record when debug state equals the
reset baseline. Any different debug state selects the 488-byte v4 record.
Production reads both formats, as well as the existing v1 and v2 CPU formats
through the CPU codec. The execution envelope accepts v3 and v4 and checks the
version/length pair and all section offsets. Device and platform envelopes use
the nested execution codec. Older readers reject v4 by its version.

All integers are little-endian. The first 400 bytes of v4 retain the v3 field
order with the version word changed to 4. The extension is exactly 88 bytes.

| Offset | Width | Field |
|---:|---:|---|
| 400 | 4 | Extension length, 88 including this field |
| 404 | 4 | Debug profile revision, 1 |
| 408 | 4 | Breakpoint count, 2 |
| 412 | 4 | Watchpoint count, 2 |
| 416 | 8 | MDSCR state |
| 424 | 12 | Breakpoint 0 value u64, control u32 |
| 436 | 12 | Breakpoint 1 value u64, control u32 |
| 448 | 12 | Watchpoint 0 value u64, control u32 |
| 460 | 12 | Watchpoint 1 value u64, control u32 |
| 472 | 4 | OS lock bit 0, Double Lock bit 1 |
| 476 | 4 | Claim tags, low eight bits |
| 480 | 4 | DCC receive data |
| 484 | 4 | DCC transmit data |

Legacy records initialize debug state to the reset baseline. Deserialization
validates the complete record into temporary state before applying it. Invalid
versions, sizes, counts, reserved bits and address representations are rejected.
The outer envelope validates its SHA-256 and stages RAM before committing CPU
and RAM. Snapshot restore reconstructs independent CPU state and clears derived
TLB and exclusive-monitor state as before.

Later subphases can extend this contract with a new version when additional
architectural state is introduced. Guest register access and feature advertising
must remain gated until execution and exception behavior are qualified.

## Qualification

Outcome `AARCH64_DEBUG_STATE_FOUNDATION_ACCEPTED` applies to R2 only.
The focused suite passed 97 checks with zero failures. It covers an independently
constructed v3 record, a byte-exact v4 extension and its FNV-1a fingerprint,
invalid version, size, count, field and lock encodings, failed-restore atomicity,
CPU copying and reset, independent execution and device snapshots, and dormant
breakpoint/watchpoint controls during ordinary execution. It also checks that
MDSCR and DFR0 remain unsupported.

The selected CTest gate passed 29 of 29 suites, with zero failures and zero skips.
The first run found one diagnostic-text mismatch in the device snapshot suite.
The existing section-length diagnostic was restored and the full gate rerun.
The changed AArch64 translation units and focused test passed the GNU 15.2.0
`-Wall -Wextra -Wpedantic -fsyntax-only` check without warnings. The hosted
build emitted existing warnings in shared non-AArch64 sources.

Debian arm64 Linux 6.12.115-2 Image SHA-256 is
`5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E`.
The DTB SHA-256 is
`B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA`.
The accepted 134,220,186-byte historical snapshot SHA-256 is
`7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C`.
The Debian package hash was also recomputed and matched the accepted identity.

Two independent harness invocations each produced two identical cold runs.
Each stopped after 53,952 retirements and 53,953 attempts at PC `0x1D2393C`,
word `0xD5100241`, X1 `0x1000`, with `UnsupportedFeature` and no retirement.
RAM FNV-1a64 was `0x3BCBD55F6CFE6FE5`, GIC pending/active/enabled was 0/0/0,
and UART output and queues were empty. The cold trace SHA-256 was
`6C445C1170E547ACE304880D58639B2D85F3018BB85B37B975126D386306E73E`.
Restoring the original v3 checkpoint independently produced 53,920 further
retirements and 53,921 attempts at the same frontier. All 53,921 replay records
matched the cold trace after its first 32 records. Replay trace SHA-256 was
`C21B90C285FDE809A16F4CA2A9B4BE93E1DA06436460605DFFB0C6E79C70DD30`.

Evidence, including input hashes, source manifest, test results, trace comparison
and final Git state, is under
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R2`.
The local commit is recorded in `final-git-state.txt` there. No push, QEMU or
QAC was used. The architecture marker remains unchanged and AARCH64-25 stays open.

## Remaining work

R3 should qualify the actual breakpoint types and linking, the architectural
CONTEXTIDR_EL1 source, instruction fetch matching, debug exception priority,
software stepping and ERET, and the existing BRK syndrome. R4 covers memory
matching and fault priority. R5 covers DCC, TDCC and guest register access.
Feature identification must remain gated until the complete profile is qualified.
