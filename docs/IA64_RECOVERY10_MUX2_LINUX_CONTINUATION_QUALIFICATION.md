# IA64 RECOVERY10 — MUX2 and Linux continuation qualification

## Outcome

**`IA64_RECOVERY10_MUX2_LINUX_CONTINUATION_ACCEPTED`**. Authentic Linux crossed the RECOVERY9 `mux2` frontier. Init execution and userspace remain unverified. Phase 9 remains open.

## Repository and preservation

The repository is `D:\dev\guideXOSHypervisor_IA64`, with origin `git@github.com:guideX/guideXOS-Hypervisor.git`. The starting branch was `IA64` at `7470aa26a37bec7f3da134aaf0a2117c40b74791`, with a clean worktree. The RECOVERY9 report and its evidence were reviewed. The implementation commit is `795c224b7158d73bfc0d2aeaa8e629ed48aca83c`. The ending branch is `IA64` and the report commit is identified by `git log -1 -- docs/IA64_RECOVERY10_MUX2_LINUX_CONTINUATION_QUALIFICATION.md`. The final worktree is clean after committing this report. No push, merge, history rewrite or `.phase` change was made. Historical artifacts were preserved.

All new evidence is under `E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY10` (called `$r` below). The authenticated input is RECOVERY9 `unpack-qualified\continuation.gxcp`, 574309252 bytes, SHA-256 `75F702A8F1AD9C2FF94E4E7B1B52323C46C5476747038FE4911601483BC13167`. The kernel and initrd are the RECOVERY3 authenticated Debian payloads, with SHA-256 values `F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C` and `D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B`. The decompressed ELF hash is `F2C573C29DBBC030E9F93A18A97CAE3E62023A8A6F80C7CA0035E5A13DB2A483`. The standalone ISO was unavailable as in RECOVERY9.

## Architectural definition and implementation

The [Intel Itanium Architecture Software Developer's Manual, Volume 3](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/itanium-architecture-vol-3-manual.pdf), `mux2` instruction description, pp. 3:190–192, defines the I4 form. The [Intel specification update](https://www.intel.com/content/dam/www/public/us/en/documents/specification-updates/itanium-architecture-software-developers-manual-spec-update.pdf) was also consulted.

The 41-bit I slot has `Op=7`, `za=0`, `zb=1`, `ve=0`, `x2a=3`, `x2b=2`, `x2c=2`. Bits 0–5 select `qp`, 6–12 select `r1`, 13–19 select `r2`, and 20–27 hold all eight immediate bits. All 256 immediate values select four 16-bit halfwords from the source. Destination halfword `i` receives source halfword `(imm8 >> (2*i)) & 3`, with halfword zero at the least significant end. An enabled predicate writes the result and propagates the source NaT. A false predicate leaves the destination unchanged. `r0` retains its architectural zero behavior. The instruction uses an I unit, including an I slot in a compatible bundle.

The decoder distinguishes I4 from the adjacent I3 `mux1` form using the fixed fields and rejects an unrecognized form that would otherwise alias the internal `mux2` opcode. The execution path captures source value and NaT before writing the destination, including when the registers alias. Existing bundle and predicate handling remains in use. No unrelated instruction behavior was intentionally changed.

## Independent qualification

GNU IA-64 binutils 2.40 assembled 256 separate `mux2` bundles. `mux2-all.s`, `.o` and `.bin` retain the inputs and output. The assembler issued directive warnings, but the emitted 4096 bytes and each instruction slot were checked. Focused tests exercise every immediate with 22 data patterns, including deterministic varied values, and cover aliasing, source preservation, predicates, `r0`, NaT and adjacent forms. The reference calculation selects individual bytes from the architectural selector pairs. Debug and Release focused tests passed with assertions enabled. The independent assembler verifies encoding, and the reference calculation verifies results. No hardware execution reference was available.

The authentic probe and assembler checks can be repeated with the following command.

```powershell
$r = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY10'
python tools/ia64_recovery10_verify.py --log "$r\qualified-replay\runner.log" --bundle 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY9\frontier-bundle.bin' --assembled-bundles "$r\mux2-all.bin"
```

## Authentic Linux continuation

The original build reproduced the unknown instruction from the accepted checkpoint. The bundle is `0a40714a00200000000200c0830a5777` at `0xa0000001003d9830`, slot 2. The raw instruction is `0xeeae150780`, `mux2 r30=r40,0xe1`, with qualifying predicate `p0` true. The source was `0x000000024d38b834`, NaT 0. The expected and observed destination was `0x00000002b8344d38`, NaT 0. The source remained unchanged. The next bundle was reached at `0xa0000001003d9840`, slot 0. The runner's step/cycle count advanced from 1721130117 to 1721130118. It does not expose a separate architectural retirement counter, so these are step counts accompanied by before/after architectural state, not independently measured retirement totals.

`qualified-replay\runner.log`, `events.txt` and `printk.bin` retain the longer replay. Linux continued after successful rootfs population and initrd release, reached further initialization, and logged an `md5-generic` self-test failure. A `do_exit` probe was observed with caller `0xa0000001000f2250`. The replay stopped at `0xa00000010000b8a0`, slot 0, cycle 1728451573. A subsequent step failed in the host CPU execution path. The kernel did not report a panic in the captured log.

GNU disassembly identifies the next instruction as `rum 0x8`, raw slot `0x28000200`. The M-unit decoder lacks this user-mask reset form. `exit-frontier-disasm.txt`, `doexit-caller-disasm.txt` and `next-frontier\runner.log` preserve the evidence. The runner can return zero despite a CPU error, so inspect terminal state as well as exit status. The next investigation should qualify `rum` and examine the observed hash self-test failure and `do_exit` path. No change to those behaviors is included here.

Rootfs population and subsequent kernel initialization are verified. Init process selection, executable loading, user address-space setup, transition to user execution, first authentic userspace instruction retirement and console or shell interaction were not established. No userspace success is claimed.

For a fresh replay, use `tools/ia64_recovery10_replay.py` with the assertion-enabled `ia64_iso_matrix.exe`, the RECOVERY9 checkpoint, a new output directory and a step limit. The script verifies the input hash and refuses an existing output directory. Use `--probe-ip` for read-only probes and `--stop-at-ip` to stop before a bundle. Inspect the resulting terminal state before treating a checkpoint as qualified.

```powershell
$old = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY9'
python tools/ia64_recovery10_replay.py --runner "$r\build-optimized-reused\bin\ia64_iso_matrix.exe" --checkpoint "$old\unpack-qualified\continuation.gxcp" --output "$r\replay-new" --steps 49000000 --stop-at-ip 0xa00000010000b8a0 --probe-ip 0xa0000001003d9830 --probe-ip 0xa0000001003d9840 --probe-ip 0xa00000010000b8a0
```

## Checkpoints and memory

`post-mux2\continuation.gxcp` stops at the verified next bundle. Its SHA-256 is `3E169DE2EF8770F3F6063B10004835E475A1A0CE5589C0FCDF4E348024C322DA`. Separate-process restoration and zero-step serialization produced the same hash. Independent 1000-step continuations of the original and restored checkpoint produced identical hashes `09BCCF65D2F992DC690C0CDCDB735132AA936BC104DDAEC971506F617676F051` and matching state logs. The initrd dumps matched the authenticated SHA-256. See `roundtrip-post-mux2\hashes.txt`, state files and `exit.txt`.

The later `qualified-replay\continuation.gxcp` has SHA-256 `0E2DFAC1B03F5DA64757A90F1416412132CB475756106924C2584CB4A807807D`. Zero-step restoration succeeded, but deterministic execution beyond that checkpoint encounters the `rum` failure. It is retained as a diagnostic frontier. No checkpoint format change was made. The existing checkpoint regression covers applicable v1 compatibility and the accepted v2 input restored successfully.

## Regression results

All 12 selected CTest cases and four standalone invocations passed with assertions enabled in the optimized build. `ctest-relinked.log`, `standalone-relinked.txt` and `relinked-*.log` contain the results. The optimized build reused unchanged RECOVERY9 objects and rebuilt changed sources before relinking. Its flags were `-O2 -g` without `NDEBUG`. Focused tests also passed in separate Debug and Release builds, with assertions enabled, as recorded in `focused-debug.log` and `focused-release-final.log`. The full selected suite was run in the optimized configuration only. The historical unrelated bootstrap, debugger and ELF-validation link failures were outside the selected suite. No new regression was observed.

The selected CTest command and standalone invocations were as follows.

```powershell
$build = "$r\build-optimized-reused"
ctest --test-dir $build -C RelWithDebInfo --output-on-failure -R '^(BasicTests|NewInstructionTests|IA64XUnitDecodeTests|EfiMemoryMapTests|IA64AcpiFirmwareTests|IA64SalTests|VMCheckpointTests|IA64CheckpointContextContinuationTests|IA64RSEFaultRestartTests|IA64CallFrameReturnTests|IA64InterruptRestartTests|IA64AutomaticRSEPressureTests)$'
foreach ($name in @('test_isa_plugin','test_ia64_interrupt_controller','test_ia64_processor_interrupt_block','test_ia64_single_cpu_context_switch')) { & "$build\bin\$name.exe" }
```

## Acceptance gates

| Gate | Result |
| --- | --- |
| A Baseline and provenance | Verified, including authenticated frontier reproduction |
| B Architectural definition | Verified against Intel documentation |
| C Decoder | Passed, including 256 assembler encodings |
| D Execution | Passed focused production-path tests |
| E Independent qualification | Passed Debug and Release focused tests and assembler comparison |
| F Linux continuation | Previous frontier crossed; next failure identified. Userspace unverified |
| G Checkpoint integrity | Passed at post-mux2 frontier. Later diagnostic checkpoint cannot continue through `rum` |
| H Regression | 16 of 16 selected optimized invocations passed |
| I Documentation and Git | Local implementation and report commits; Phase 9 remains open |
