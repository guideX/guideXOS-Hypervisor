# guideXOS Hypervisor AMD64-1R1 Regression Qualification

Date: 2026-12-15

## Outcome

**`AMD64_FOUNDATION_ACCEPTED_WITH_BASELINE_EXCEPTION`**

The IA-64 NaT serialization assertion is reproducible on the authenticated pre-AMD64 baseline and on the AMD64 candidate with the same stored register value and the same lost NaT bit. AMD64 adds no new failures in the independently selected shared ISA tests. The ordinary `test_isa_plugin` executable remains red, and this report does not claim a full CTest pass.

## Revisions and repository preflight

| Item | Result |
|---|---|
| Repository | `D:\dev\guideXOSHypervisor_AMD64` |
| Branch / upstream | `AMD64` / `origin/AMD64` |
| Starting and tested candidate revision | `3b5f35841d797be04698ce85a27459ce0a753307` |
| Expected starting HEAD | `3b5f35841d797be04698ce85a27459ce0a753307` |
| AMD64 implementation commit | `015fd06991a6c117d0b9f4f1e5c1f61bff79d8d3` |
| Authenticated implementation parent | `93eed2369b295eb8b67dd654e667f16be11573de` |
| Initial working tree | Clean; branch matched cached `origin/AMD64` (0 ahead, 0 behind) |

The previous AMD64-1 qualification report names `93eed236…` as its starting revision, and Git history confirms that commit is the parent of implementation commit `015fd06…`. The tested implementation sources are those in `3b5f358…`; later close-out changes in this revision are limited to this report and `.phase-amd64`.

The shared `.phase` marker remains byte-for-byte unchanged. No other architecture repository was accessed or modified.

## Baseline authentication and build provenance

I created a source archive from the verified commit and extracted it to an independent temporary source directory. The archive SHA-256 is `EE283749B7A00DB848FD01D2513A3E5F0565B2E3BE6419EBFB418E5788C4155B`.

| Build | Source root | Configuration | Assertions | Approx. size |
|---|---|---|---|---:|
| Pristine baseline Debug | `C:\Users\guideX\AppData\Local\Temp\guideXOS_AMD64R1_baseline_93eed236` | Ninja, `Debug`, `-g`, C++20 | Active; no `NDEBUG` | 89.5 MiB |
| Pristine baseline Release | Same archived source | `Release`, `-O3`, C++20 | Active; `CMAKE_CXX_FLAGS_RELEASE` overridden to omit `-DNDEBUG` | 10.5 MiB |
| Candidate Debug | `D:\dev\guideXOSHypervisor_AMD64` at `3b5f358…` | Ninja, `Debug`, `-g`, C++20 | Active; no `NDEBUG` | 434.2 MiB |
| Candidate Release | Same candidate source | `Release`, `-O3`, C++20 | Active; `CMAKE_CXX_FLAGS_RELEASE=-O3`, no `-DNDEBUG` | 41.3 MiB |

Toolchain: CMake 4.3.1, Ninja 1.13.2, GNU C++ 15.2.0 (MinGW-w64 x86_64), NASM 2.16.03, and GNU objdump 2.46.0.20260210. The optimized compile commands contain `-O3 -std=c++20 -Wall -Wextra -Wpedantic` and no `-DNDEBUG`. Debug commands contain `-g` and the same language and warning options.

The executables were built from each stated source root, not copied between builds. Their SHA-256 values are:

| Executable | SHA-256 |
|---|---|
| Baseline Debug `test_isa_plugin.exe` | `A9268096E5CCFE39B8C90B5CEA2272F6A726C83B6E0DF7AEAB35ABD877CB3E1D` |
| Baseline Release `test_isa_plugin.exe` | `DAF3CDBE27E1CC2F6B658C3AEDCC6BFDC07AA56D8213C4261EB397A5E4DEFF46` |
| Candidate Debug `test_isa_plugin.exe` | `A2DCAA0FA281B330BA19D17915C91B11FE0804B063CA7F1B2A94BFA1BCC08F0E` |
| Candidate Release `test_isa_plugin.exe` | `1C42AD3E048E01852E4A49BA2AC4ABA1F1A52F8EF4123A7100ADE0F5D1E4DE07` |

The old workspace directory `build-amd64-baseline` was not used as baseline evidence: its CMake cache points to the live candidate source root. Its build provenance could not establish a pristine baseline.

### Reproduction commands

Baseline Debug:

```powershell
$base = "$env:LOCALAPPDATA\Temp\guideXOS_AMD64R1_baseline_93eed236"
cmake -S $base -B "$base\build-debug" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build "$base\build-debug" --target test_isa_plugin --parallel 8
& "$base\build-debug\bin\test_isa_plugin.exe"
```

Baseline optimized Release used the same commands with `build-release`, `-DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE=-O3`, and the Release executable. Candidate builds used `-S .`, `build-amd64-debug` or `build-amd64-release`, with the corresponding flags and target. The normal candidate and baseline test sources and assertions were unmodified for these runs.

## IA-64 NaT failure attribution

The unmodified `test_isa_plugin` fails at `tests/test_isa_plugin.cpp:1551` in all four configurations: baseline Debug/Release and candidate Debug/Release. Each process exits with assertion failure code 3 at:

```cpp
assert(state2.getCPUState().GetGRNaTPhysical(NUM_GENERAL_REGISTERS));
```

The test initializes physical GR 128 (the alternate PSR.bn bank entry for GR16) to `0xB016`, sets its NaT bit to true, enables PSR.bn, serializes the `IA64ISAState`, and deserializes it. A diagnostic run on each source/build pair observed:

| State | Expected | Serialized / restored |
|---|---:|---:|
| Physical GR 128 | `0xB016` | Serialized `0xB016`; restored `0xB016` |
| Physical GR 128 NaT | true | Restored false |
| `IA64ISAState` byte count | — | 2417 |

The baseline and candidate produced these same values in Debug and Release. The failure is pre-existing. `IA64ISAState::serialize` writes physical GR values but does not write the GR NaT array. `deserialize` restores each value with `CPUState::SetGRPhysical`, which clears that register's NaT bit. It never restores a NaT value. The relevant IA-64 state, CPU-state, and test files are unchanged between the authenticated baseline and candidate. No IA-64 behavior was changed to force this test green.

## Shared regression coverage recovered after the abort

The original executable stops at the first serialization assertion, so later tests in its `main` do not run. To recover them, I built a clearly separated test-selection diagnostic from each revision's `tests/test_isa_plugin.cpp`. The harness changed only `main` to invoke each test function named by the ordinary suite in its own process. It did not edit or weaken those functions' original assertions. The serialization function was omitted from the selector because it was separately reproduced and inspected above; the ordinary unmodified executable remains red.

| Profile | Baseline | Candidate |
|---|---:|---:|
| Debug: selected functions | 92 | 92 |
| Debug: pass / fail | 83 / 9 | 83 / 9 |
| Release: selected functions | 92 | 92 |
| Release: pass / fail | 83 / 9 | 83 / 9 |

The same nine IA-64 tests failed on baseline and candidate in both profiles, at the same assertions:

| Test | Assertion condition |
|---|---|
| `testIA64GentooVariableShiftRegression` | Variable shift by 64 expected GR16 to be zero. |
| `testIA64PluginAllocatePoolReturnsScratchBuffer` | Expected the returned buffer to be at least `0x100000`. |
| `testIA64PluginEfiServiceThunkLinksReturn` | Expected IP `0x1fe00f80`. |
| `testIA64PluginHandleProtocolReturnsLoadedImage` | Expected GR8 to be zero after HandleProtocol. |
| `testIA64PluginHandleProtocolZeroGuidFallbacks` | Expected GR8 to be zero after HandleProtocol. |
| `testIA64PluginNonLocalReturnRestoresCompletedFrame` | Expected IP `0x1010`. |
| `testIA64PluginOpenVolumeUsesVmManagerBootImageHandoff` | Expected GR8 to be zero after FileProtocol.Open. |
| `testIA64PluginOutOfBoundsLoadRecovery` | Expected `plugin.step(memory)` to return `CONTINUE`; memory access instead throws out-of-bounds. |
| `testIA64PluginOutOfBoundsProbeClearsBase` | Expected `plugin.step(memory)` to return `CONTINUE`; memory access instead throws out-of-bounds. |

These additional failures are unchanged IA-64 paths and reproduce identically on the archived baseline. They remain baseline exceptions; this corrective phase did not alter their architectural behavior.

Candidate direct runs also passed `test_cpu_execution` and `test_riscv_fetch_decode` in Debug and Release. Selected candidate CTest results were 5/5 in Debug (`IA64SalTests`, `VMCheckpointTests`, `VMIsolationTests`, `RiscVDecoderSmokeTest`, `AMD64FoundationTests`) and 6/6 in Release (those five plus `NewInstructionTests`). The original `test_isa_plugin` is not a CTest entry. No full CTest success is claimed.

## AMD64-1 foundation requalification

The unmodified `test_amd64` executable passed in Debug and optimized Release. It reported eight qualification groups and 311 active `require` checks per configuration. A temporary counter-only copy confirmed the dynamic check count; the original executable was also run directly and through `AMD64FoundationTests` CTest in both configurations. Release uses `-O3` with assertions/checks active.

| AMD64-1 group | Debug | Release |
|---|---:|---:|
| Architectural state and aliases | PASS | PASS |
| Bounded fetch and decoding | PASS | PASS |
| MOV forms and REX byte aliases | PASS | PASS |
| Arithmetic flags and CMP | PASS | PASS |
| 32-bit arithmetic and opcode directions | PASS | PASS |
| Production VM and snapshot continuation | PASS | PASS |
| Independent native reference | PASS | PASS |
| Unsupported-instruction diagnostic | PASS | PASS |

The checked-in NASM fixture was not modified. Its verified binary is 163 bytes, SHA-256 `53A88C9B6C53DB0443D42FAD4835CC133127D8ADE9EA096A8ACEFE1E155689D4`. The test reassembled it with NASM and confirmed byte-for-byte identity. The qualified guest subset contains 27 instructions; the native reference agreed on compared GPRs (RSP and RIP excluded) and the defined final RFLAGS status `0x814`.

The groups cover the supported 16 GPR state, 64/32/16/8-bit aliases, 32-bit zero-extension, REX-dependent byte selection, bounded fetch and truncation, maximum instruction length, instruction-length accounting, supported MOV/NOP/ADD/SUB/XOR/CMP forms, defined flag behavior, production VM stepping, explicit unsupported-op handling, native agreement, and runtime snapshot restoration and continuation.

## Architecture isolation

- The registry adds an `AMD64` factory without renumbering or changing existing architecture names. The shared registry test passed on the candidate.
- Production `VirtualMachine("AMD64")` selection creates an `AMD64ISAPlugin`; the test confirmed CPU stepping reaches that plugin and emits the AMD64 state dump.
- The runtime snapshot identifies and restores AMD64 plugin state, then continues deterministically with matching state, diagnostics, instruction count, and cycle count.
- Existing IA-64 state serialization and `.phase` were unchanged. No cross-branch dependency or other repository change was introduced.

## Acceptance matrix

| Gate | Result | Evidence |
|---|---|---|
| A — Authenticated pristine baseline | PASS | Git parent/history plus archived source at `93eed236…`; archive and executable hashes recorded above. |
| B — IA-64 regression attribution | PASS with baseline exception | Same GR/NaT values and same cause on baseline and candidate, Debug and Release. |
| C — Shared coverage | PASS with baseline exceptions | 92 post-serialization functions run independently per profile; same 83 pass / 9 fail on both revisions; focused shared CTests pass. |
| D — AMD64 foundation requalification | PASS | 8/8 groups and 311 active checks in Debug and Release; NASM native fixture matches. |
| E — Architecture isolation | PASS | AMD64 registry, production VM dispatch, runtime snapshot continuation, and unchanged shared marker verified. |
| F — Git synchronization | ENVIRONMENTAL EXCEPTION | OpenSSH and fetch/push attempts are detailed below; local work preserved. |
| G — Generated artifact management | PASS | Build outputs are excluded and their provenance and sizes are recorded; none were deleted. |
| H — Documentation and AMD64-2 readiness | PASS | This report records qualification and a bounded read-only next-phase scope. |

## Git authentication and synchronization

Remote: `git@github.com:guideX/guideXOS-Hypervisor.git`; upstream: `origin/AMD64`. Repository `core.sshCommand` is configured in the user Git config to `C:/Windows/System32/OpenSSH/ssh.exe`; `GIT_SSH` and `GIT_SSH_COMMAND` were unset before probing. OpenSSH and TortoiseGitPlink 0.85 are installed. An OpenSSH agent had one identity loaded, but `ssh -T git@github.com` returned `Permission denied (publickey)`. Pageant is installed but no Pageant process or PuTTY agent-backed identity was available.

`git fetch origin AMD64` was retried with process-local OpenSSH batch mode and a connection timeout. It returned `Permission denied (publickey)` and `fatal: Could not read from remote repository` (exit 128). The cached `origin/AMD64` reference remained unchanged. After the local close-out commit, a normal non-forced push was attempted with the same configured SSH mechanism and failed with the same public-key rejection. The remote branch tip therefore could not be verified. Relative to the cached tracking ref, the final local branch is ahead by the close-out commit and behind by zero; remote divergence beyond that cached ref is unknown.

No HTTPS conversion, credential generation, global authentication change, force push, or history rewrite was performed.

## Build artifacts

The existing `.git/info/exclude` entries cover `build-amd64-baseline/`, `build-amd64-debug/`, and `build-amd64-release/`. These directories are retained and excluded from Git.

| Directory | Provenance | Approx. size |
|---|---|---:|
| Workspace `build-amd64-baseline` | Stale candidate-root Debug cache; not used as pristine baseline | 359.8 MiB |
| Workspace `build-amd64-debug` | Candidate source at `3b5f358…`, Debug | 434.2 MiB |
| Workspace `build-amd64-release` | Candidate source at `3b5f358…`, Release `-O3`, assertions active | 41.3 MiB |
| Temporary baseline `build-debug` | Archived `93eed236…`, Debug | 89.5 MiB |
| Temporary baseline `build-release` | Archived `93eed236…`, Release `-O3`, assertions active | 10.5 MiB |

The baseline source/build and temporary diagnostics are under `C:\Users\guideX\AppData\Local\Temp\guideXOS_AMD64R1_*`. They are outside the repository. No recursive deletion was performed.

## AMD64-2 readiness assessment

The current decoder already bounds reads to 15 bytes and decodes prefix, opcode, and register-direct ModR/M forms. `AMD64DecodedInstruction` stores register indices, width, immediate, and byte-alias information, but no operand kind or effective-address fields. `decodeAt` rejects every ModR/M `mod` other than 3. `execute` currently ignores its `IMemory&` argument and commits register/flag results before advancing RIP.

Reusable infrastructure includes the shared `IMemory::Read`/`Write` buffer interface, checked `Memory` bounds, its existing optional MMU and permission checks, production CPU plugin dispatch, and the runtime snapshot path. Typed memory helpers do not include 16-bit accesses, but raw buffer reads and writes support arbitrary byte counts.

Recommended bounded AMD64-2 scope:

1. Extend decoded operands to distinguish register and memory operands and retain ModR/M, SIB, REX.B/REX.X, scale, signed displacement, and RIP-relative metadata.
2. Add checked effective-address calculation for 64-bit base/index registers, disp8/disp32 sign extension, SIB no-index/no-base encodings, and RIP-relative `mod=00, r/m=5`. Keep this calculation separate from segmentation, paging, and linear-to-physical translation; do not add those mechanisms in AMD64-2.
3. First add memory forms of existing MOV loads and stores. Then add one-memory-operand forms of the existing ADD/SUB/XOR/CMP subset, preserving the register-only forms.
4. Read memory before committing destination state. For stores, perform the checked write before advancing RIP or retiring the instruction. On access failure, retain the current explicit internal-stop behavior and verify that registers, flags, RIP, and retirement counters do not partially commit.
5. Test base/index aliasing, REX extensions, signed displacement boundaries, RIP-relative next-instruction addressing, little-endian 8/16/32/64-bit access, read/write bounds and permission failures, and snapshot continuation around memory instructions.

This remains a read-only readiness recommendation; AMD64-2 code was not implemented.

## Limitations and closure

The shared IA-64 `test_isa_plugin` remains red on a verified baseline exception: the NaT serializer omission plus the nine additional baseline-identical IA-64 assertions listed above. No IA-64 semantics or assertions were changed. Selected shared suites and the complete AMD64-1 qualification passed, but the full repository CTest suite was not run and is not claimed as passing.

Qualification started and ran against `3b5f35841d797be04698ce85a27459ce0a753307`. The only intentional close-out changes are this report and `.phase-amd64`; the final close-out commit is recorded by Git HEAD after those changes.
