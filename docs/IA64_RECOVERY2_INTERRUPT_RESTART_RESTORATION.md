# IA64-RECOVERY2 — Interrupt Restart Restoration

## Outcome

**Outcome B: R33/R34 behavior was reconstructed and qualified.** The original R33/R34 commit objects and source patches were not found in local refs, the saved Git bundle, targeted historical artifact locations, or the inspected session records. This work is a new reconstruction based on the R32 findings and current production executor; it does not claim the historical commit identities.

R35 remains unverified. Neither its implementation nor the named pre-fix/fixed task-copy traces were recovered. No authentic Linux guest qualification was run because the exact guest payloads and checkpoint bytes are absent from the searched local locations.

## Baseline and preservation

- Started on IA64 at R32 HEAD `cd0fa90bed8915a86d545bc8277ee60078c51497`; the tracked tree was clean and the branch matched `origin/IA64`.
- Read-only HTTPS `ls-remote` independently returned the same R32 SHA. No push or history rewrite was performed.
- `git fsck --full --no-reflogs` passed. The phase marker remains at IA64-POST-MADT-8 / IA64-POST-MADT-9.
- Preserved the full refs bundle, tracked R32 source archive, checkout state, R32 report, and RECOVERY1 audit outside the repository at `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY2_R32_20261205T180249Z_1e8b874b`. The bundle and source archive were verified and hashed; see the external evidence manifest.

## Restored semantics

`IA64ISAPlugin::servicePendingInterrupt()` now saves the executor's live next instruction slot into IPSR.RI rather than copying stale PSR.RI. At the exhausted-bundle cursor (3), it saves RI=0 at the already-advanced IIP, without advancing IIP a second time. Handler PSR clears live RI.

`IA64ISAPlugin::decode()` preserves a valid restored slot when RFI invalidates and refetches the bundle. This prevents both replay of a completed post-incrementing instruction and skipping the restored slot. No guest IP or memcpy-specific behavior was added.

The architectural reference is Intel, Itanium Architecture Software Developer's Manual, Volume 2, §5.5 and §5.5.3: [Volume 2 PDF](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-software-developer-rev-2-3-vol-2-manual.pdf#page=120).

## Current-source qualification

An assertion-enabled GNU 15.2 Debug build passed for the selected restoration targets. The new `IA64InterruptRestartTests` CTest passed. Its production-path fixture uses the authenticated Linux load/store bundles and checks slot 0/1/2 restart, RFI restoration, refetch, predicate/CFM/rotating-GR preservation, the post-incremented load, and the slot-3 bundle boundary.

The controlled memcpy case compares interrupted and uninterrupted execution. It verifies the parent null mempolicy, adjacent `pref_node_fork=0xffff0000`, pointer increments, copied qword and canaries, and a single counted-branch rotation. A stale-RI control reproduces the R32 overwrite by placing `0xffff0000` in the child mempolicy; the repaired execution matches the uninterrupted copy.

All 14 direct runtime suites passed: full `test_isa_plugin`, `test_isa_plugin xunit`, new instructions, EFI memory map, ACPI firmware, SAL, VM checkpoint, checkpoint context continuation, RSE fault/restart, call-frame return, automatic RSE pressure, interrupt controller, processor interrupt block, and single-CPU context switch. Checkpoint and context-continuation tests passed; the serialization format was not changed. `git diff --check` and Git object verification passed.

Three adjacent targets still fail to link in this MinGW build: `test_bootstrap` and `test_debugger` report unresolved Winsock imports; `test_elf_validation` reports unresolved core symbols. These are recorded in the external test logs and were not modified as part of this recovery.

## Guest qualification and next gate

The accepted R32 record contains hashes for the Debian ISO, compressed kernel, initrd, and R29 post-EBS checkpoint, but the corresponding ISO/kernel/checkpoint files were not present at their recorded paths or in the targeted artifact search. Only matching Linux source material was found. Substituting another image or rebuilding a checkpoint would not preserve the accepted identity, so authentic qualification is pending.

Before ordinary IA64 development resumes, restore the exact accepted guest artifacts (or independently reacquire byte-identical files and verify every recorded hash), then run the repaired emulator against the preserved one-vCPU R29 checkpoint/guest identity. Capture the authentic task-copy arguments and parent/child bytes, verify mempolicy and pref_node_fork, and observe copy_process, kernel-thread creation, and later Linux initialization. Do not call this R35 acceptance until those observations are evidenced.

## New local commits

- R33/R34 architectural restoration: `8985c38537ceaa8a55a5428cdbfa2c1e8f25ade3`.
- Production-path regression and CTest registration: `39e640208e9254f24da8ae9d071c2f6a887e362f`.

The complete evidence log and SHA-256 manifest are stored outside the repository at `E:\CodexArtifacts\guideXOS_Hypervisor\recovery`. The closeout commit and ending HEAD are recorded in the external report.
