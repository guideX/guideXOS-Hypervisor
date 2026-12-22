# PPC64 Phase 57 - MULLD

## Baseline

Started on PPC64 at d2da686049189044fdbf154523eec83e84a7ab88.
The working tree was clean. HEAD and origin/PPC64 matched, with divergence
0/0. The shared .phase SHA-256 was
3acac5add0240f2910a5c91ec8ffcd4afe772353e5f1ec1786a9e92521dff461.
The existing Phase 56 release executable reproduced the authenticated
2,866,755-retirement frontier at 0xC000000000BA0DB4, word 0x7F3929D2.
That executable also contained four assertions expecting continuation past
the frontier. The rebuilt archival Phase 56 target retains its original
unsupported MULLD endpoint.

## Implementation and decode

Primary 31, XO9 233, independent OE and Rc. MULLD, MULLD., MULLDO and
MULLDO. use the low 64 bits of the product. Unsigned multiplication provides
the wrapped result. Unsigned magnitudes and a division bound determine
signed representability without host signed overflow. Sources are captured
before the destination is written. GPR0 is an ordinary register.

OE=0 preserves XER. OE=1 updates OV and OV32 to the signed doubleword
overflow result and sets sticky SO on overflow. QEMU POWER9 independently
confirmed the OV32 behavior. Rc records the signed truncated result and
the resulting SO in CR0. Other CR fields and unrelated XER bits are preserved.
No checkpoint layout changed. Historical Phase 41, 54 and 56 targets
retain their recorded MULLD boundary through a target-specific definition.

## Independent references

Keystone 0.9.2 and Capstone 5.0.7 (Python package 5.0.9) verified the
non-overflow encodings. Keystone and Capstone lacked the overflow mnemonics.
GNU binutils 2.42 for PowerPC64 assembled all 128 cases across the four
forms and independently disassembled them. The GNU output matched the
encoded words byte for byte.

QEMU 8.2.2 linux-user, -cpu power9, executed 2,064 cases covering all
forms, signed boundaries, initial SO/OV combinations and deterministic
random inputs. Result, CR and XER matched the independent Python
arbitrary-precision calculation. The native test consumes the captured
QEMU fixture. The C++ tests also use an independent 128-bit shift-and-add
magnitude oracle.

## Native qualification

Debug and Release each passed 133,460 Phase 57 checks, 133,462 including
the two harness checks. Cumulative focused checks are 2,242,582, counting
this phase once. The Phase 57 target enables assertions in both builds.
Coverage includes all 32,768 register triples, boundary values, 4,096
deterministic random cases, all OE/Rc and initial SO/OV combinations,
full register preservation, sequential execution and checkpoint restore.
Historical checkpoint readers remain unchanged.

## Authentic Linux

Two fresh replays per configuration agreed. Full register views, interrupt
snapshots, complete RAM fingerprints, trace and retirement counts matched.
At NIP 0xC000000000BA0DB4, 0x7F3929D2 is `mulld r25,r25,r5`.

| State | Before | After |
| --- | --- | --- |
| NIP | 0xC000000000BA0DB4 | 0xC000000000BA0DB8 |
| R25 | 0x1E18 | 0x1E180 |
| R5 | 0x10 | 0x10 |
| CR | 0x24000482 | 0x24000482 |
| XER | 0 | 0 |
| Retired | 2,866,755 | 2,866,756 |
| RAM fingerprint | 0xFA806251324BD987 | 0xFA806251324BD987 |

MSR, LR, CTR and interrupt state were unchanged. Cycles and timebase
advanced by one. The next unsupported instruction is at 0xC000000000BA0E4C,
word 0x1E7E0003. GNU objdump identifies `mulli r19,r30,3`.
The guest retired 2,866,794 instructions. Trace digest 0xD05CEAC3A365C4CB
and final RAM fingerprint 0x053CE765FD990569 matched across runs.
Linux boot completion was not observed.

## Regression and closure

Outcome A â€” PPC64-57 accepted.

The established PPC64 Phase 1â€“56 selection ran in Debug and Release.
After correcting the regression harness working directory and linking the
Phase 16 translation unit for Phases 15 and 16, 55 of 56 phases passed
in each configuration. Phase 57 passed separately in both configurations.
The initial Release Phase 14â€“16 harness errors are preserved in the
regression summary and corrected retry results.

Phase 16 ran 1,522 checks per invocation. Five serial Debug runs passed.
Four of five serial Release runs failed at exactRecovery, with the
first differing byte at 4102 or 4103. A Release build using the original
PPC64 implementation produced the same one pass and four exactRecovery
failures in five runs. Three baseline Debug runs also failed at
exactRecovery. The Phase 56 report recorded five passing runs and the
Phase 55 report documented the intermittent recovery watch. The failure
remains an inherited console recovery issue. No new instruction-phase
failures were observed.

The six unavailable non-PPC64 CTest executables reported in Phase 56
remain outside this PPC64 selection. The Phase 56 IA-64 NaT serialization
failure was not requalified. Full CTest was not rerun.

The trace comparison covers the continuation NIP/word digest, the recorded
text trace and the captured instruction windows. The textual trace samples
the longer continuation. Full register views and interrupt snapshots were
compared in memory, with complete RAM fingerprints at the instruction and
endpoint.

The next recommended phase is PPC64-58, MULLI and authentic Linux
continuation. The Phase 16 recovery issue warrants separate investigation.

## Evidence

The curated files are in docs/ppc64/phase57-evidence. Verify them with
`python tools/ppc64_phase57_verify_evidence.py`. The manifest records
SHA-256 values for each file. The compressed trace is verified against
the uncompressed Debug and Release hashes. The QEMU output and expected
output are included. Full runs and regression logs are under
E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase57.

The curated manifest SHA-256 is
be4d6458997b976c968756ef176f3ea9ed6402c656587c4d39807a01ccb186f9.
The regression summary records phase exit codes, log hashes and serial
Phase 16 results. Kernel, configuration and FDT hashes matched the
accepted Phase 56 values. The next instruction was independently
disassembled with GNU objdump.

Historical external manifests for Phases 54, 55 and 56 verified all
321, 602 and 914 entries respectively. The shared .phase was preserved.
No push or merge was performed.

## Gate results

| Gate | Result |
| --- | --- |
| A | Baseline reproduced, historical manifests verified, .phase unchanged |
| B | All four XO forms decoded and neighboring unsupported encodings checked |
| C | Wrapped product, aliases and NIP qualified |
| D | OE, Rc, sticky SO, OV and OV32 qualified |
| E | 128 GNU encodings and 2,064 QEMU cases matched |
| F | 133,460 focused checks passed per configuration |
| G | Two fresh Linux runs per configuration crossed MULLD |
| H | PPC64 regression passed with inherited Phase 16 recovery exception |
| I | Replay comparisons and checkpoint continuation passed |
| J | Report and SHA-256 evidence manifest recorded |
