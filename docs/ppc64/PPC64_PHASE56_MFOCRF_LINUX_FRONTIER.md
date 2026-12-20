# PPC64 Phase 56 - MFOCRF

## Scope and baseline

The checkout began on PPC64 at 0809d07cbb8e7450ed92300c973e4e4ab720c4db.
The working tree was clean and matched origin/PPC64. The shared IA-64
.phase marker remains unchanged. No push was performed.

The Phase 54 and 55 manifests were verified against all 321 and 602 entries
respectively. Their SHA-256 values were
7b8e623134a0822730acb7c70c819291c8d4f78504b5a1314df93a9cab5680de
and 3821340916e874a611ef6f9f6a2846f5c499f183b98d5829b814f9cc8764f9b1.
The original kernel, configuration and FDT hashes were verified on both builds.

## Architecture and implementation

[Power ISA v3.1, Book I, page 128](https://wiki.raptorcs.com/w/images/f/f5/PowerISA_public.v3.1.pdf#page=152)
describes MFOCRF as XFX form with primary opcode 31, bit 11 set and XO 19.
MFCR has bit 11 clear. RT occupies bits 6-10 and FXM bits 12-19 in
Power ISA numbering. FXM 0x80 selects CR0 and 0x01 selects CR7.

For a one-hot mask the selected CR nibble stays in its corresponding
low-word position. The implementation clears all other RT bits, including
the upper 32 bits. This is a deterministic choice for the remaining bits,
which the ISA describes as undefined. With zero or multiple FXM bits the
entire RT value is undefined. This implementation preserves the old RT,
matching the existing MTOCRF no-op policy for undefined masks. Such
instructions retire once and advance NIP by four. Slash fields 20 and 31
are ignored, consistent with the existing MFCR decoder policy. CR, XER
and unrelated state are preserved. No checkpoint layout changed.

## Focused qualification

Debug and Release each passed 122,853 Phase 56 checks. Counting the phase
once gives 2,109,122 cumulative checks from the Phase 55 total of 1,986,269.
The suite covers all eight fields, all nibble values, all destinations,
zero/all-one/mixed backgrounds, all masks, slash fields, MFCR controls,
fixed-seed patterns, full register views, memory fingerprints, interrupts,
timebase and checkpoint size. It also compares 256 QEMU-generated
reference cases directly with production VM execution.

Keystone 0.9.2 and Capstone reported 5.0.7 verified 288 canonical MFOCRF
and MFCR encodings. They also independently identified the next word as
mulld r25,r25,r5. QEMU 8.2.2 linux-user with -cpu power9 executed an
ELFv2 probe for 256 one-hot cases covering all RT/field pairs. The fixture
records actual QEMU RT, CR and XER output. Undefined-mask behavior was
qualified against the documented emulator policy. This probe does not
independently execute the authentic Linux kernel.

## Authenticated Linux

The original POWER9 DD2.0 guest reached the Phase 55 frontier after
2,866,754 retirements. At NIP 0xC000000000BA0DB0 the word was 0x7D708026,
FXM 0x08, CR 0x24000482, R11 0 and XER 0. Expected and observed R11
were 0. CR and XER remained unchanged. NIP advanced to 0xC000000000BA0DB4
and the count to 2,866,755. The full register view, interrupt snapshot
and RAM fingerprint were checked around the instruction.

Two fresh runs per build agreed on CPU views, interrupts, complete-RAM
fingerprints, trace and retirement counts. Debug and Release evidence
matched byte-for-byte for the files listed in debug-release-comparison.json.
The trace digest was 0xF8E2C036FF604F2F and RAM fingerprint
0xFA806251324BD987.

FXM 0x08 selects CR4, whose live nibble was zero.

The next attempted word is 0x7F3929D2 at 0xC000000000BA0DB4,
__sort_r.isra.0+0x14. It is mulld r25,r25,r5 and remains unsupported.
The guest has crossed the MFOCRF frontier. A complete Linux boot is
outside this phase.

## Regression and closure

Outcome A. Full Debug CTest ran 70 tests with Phase 56 qualified separately.
It returned 8 with 59 passes, six unavailable executables, four legacy
variant failures and a Phase 19 timeout. The four variants were rebuilt
with their original target-specific flags. All five targeted retries
passed with exit 0. The combined selection is 64 passed, six unavailable
and zero new failures. Including Phase 56 gives 65 passed of 71 registered.

The six unavailable tests are SyscallTests, DebuggerTests, ProfilerTests,
FuzzerTests, VMIsolationTests and ELFValidationTests. The known MinGW
WinSock build limitations remain. Five additional Phase 16 runs passed
1,522 checks each. The supplementary IA-64 ISA test returned 3 at the
known NaT serialization assertion. PPC64 checkpoint round-trip and
replay passed in Phase 33, and VMCheckpointTests passed.

An initial interrupted run used an incorrect Phase 28 input directory.
The corrected run and targeted retry are recorded in the evidence.

## Evidence

The qualification evidence is under E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase56.
The repository evidence directory is docs/ppc64/phase56-evidence.
Its artifact-manifest.sha256 covers the curated files, including the
compressed trace and the external artifact manifest. Verify with
python tools/ppc64_phase56_verify_evidence.py.

The external manifest covers all Phase56 files except the dependency
installation and the manifest itself. Its SHA-256 is 354409254a0a5c66161a2ea2089c1643d4624ce1497ac6a417c36e16779cc9ab.
The curated manifest SHA-256 is 113174db849ad6eb7cbbb093c97a90eba3583485f104ecf8e5b6f3cc35d0d658.
