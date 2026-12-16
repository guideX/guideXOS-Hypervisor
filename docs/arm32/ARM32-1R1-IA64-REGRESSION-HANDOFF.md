# ARM32-1R1 IA-64 Regression Handoff

## Finding

`ISAPluginTests` fails in both the authentic pre-ARM32 baseline and the ARM32 candidate, in Debug and Release. The failure is an inherited IA-64 NaT serialization defect, independently reproduced at both revisions. ARM32 acceptance is therefore baseline-relative; the shared suite is not fully green.

## Reproduction

| Revision | Configuration | Build | Test process | Result |
| --- | --- | ---: | ---: | --- |
| Baseline `93eed2369b295eb8b67dd654e667f16be11573de` | Debug | 0 | 3 | Fails at `tests/test_isa_plugin.cpp:1551` |
| Baseline `93eed2369b295eb8b67dd654e667f16be11573de` | Release, assertions enabled | 0 | 3 | Same assertion |
| Candidate `dea5719b674f6bf57e66be2939fc5b9ea6b0486a` | Debug | 0 | 3 | Same assertion |
| Candidate `dea5719b674f6bf57e66be2939fc5b9ea6b0486a` | Release, assertions enabled | 0 | 3 | Same assertion |

Compiler and build tools: MinGW-w64 GCC 15.2.0 (`C:/mingw64/bin/g++.exe`), CMake 4.3.1, Ninja 1.13.2, C++20. Debug used `-g -std=c++20 -Wall -Wextra -Wpedantic`; assertions were active by default at baseline and explicitly retained by the candidate's `-UNDEBUG`. Release used `-O3 -DNDEBUG` with `-UNDEBUG` added after `-DNDEBUG` in both builds. For the baseline, `-UNDEBUG` was supplied through `CMAKE_CXX_FLAGS_RELEASE`; the candidate's CMake target options supply it. Thus the failing assertion was active in all four runs.

Baseline commands (run from the primary repository):

```powershell
git worktree add --detach C:\Users\guideX\.codex\worktrees\arm32-1r1\guideXOSHypervisor_ARM32 93eed2369b295eb8b67dd654e667f16be11573de
cmake -S C:\Users\guideX\.codex\worktrees\arm32-1r1\guideXOSHypervisor_ARM32 -B C:\Users\guideX\.codex\worktrees\arm32-1r1\baseline-debug -G Ninja -DCMAKE_CXX_COMPILER=C:/mingw64/bin/g++.exe -DCMAKE_BUILD_TYPE=Debug
cmake --build C:\Users\guideX\.codex\worktrees\arm32-1r1\baseline-debug --target test_isa_plugin --parallel 2
& C:\Users\guideX\.codex\worktrees\arm32-1r1\baseline-debug\bin\test_isa_plugin.exe

cmake -S C:\Users\guideX\.codex\worktrees\arm32-1r1\guideXOSHypervisor_ARM32 -B C:\Users\guideX\.codex\worktrees\arm32-1r1\baseline-release -G Ninja -DCMAKE_CXX_COMPILER=C:/mingw64/bin/g++.exe -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -UNDEBUG"
cmake --build C:\Users\guideX\.codex\worktrees\arm32-1r1\baseline-release --target test_isa_plugin --parallel 2
& C:\Users\guideX\.codex\worktrees\arm32-1r1\baseline-release\bin\test_isa_plugin.exe
```

Candidate commands:

```powershell
cmake --build build-arm32-debug --target test_isa_plugin --parallel 2
& build-arm32-debug\bin\test_isa_plugin.exe
cmake --build build-arm32-release --target test_isa_plugin --parallel 2
& build-arm32-release\bin\test_isa_plugin.exe
```

All four test processes printed the same assertion and exited with status 3:

```text
Assertion failed: state2.getCPUState().GetGRNaTPhysical(NUM_GENERAL_REGISTERS), file tests/test_isa_plugin.cpp, line 1551
```

The test first sets the physical register value at `NUM_GENERAL_REGISTERS` to `0xB016` and its NaT bit to true (`tests/test_isa_plugin.cpp:1533-1534`). After serialize/deserialize, the register value assertion passes, then the assertion that the NaT bit is true fails. The observed restored NaT bit is false.

## Attribution and supported cause

The baseline-to-candidate diff does not modify `src/isa/IA64ISAPlugin.cpp`, `include/IA64ISAPlugin.h`, `src/core/cpu.cpp`, `include/IISA.h`, or `tests/test_isa_plugin.cpp`. The ARM32 changes add a separate `ARM32ISAPlugin`, register the `ARM32` factory, add the foundation test and CTest entries, and explicitly retain assertions in selected test targets in Release. No IA-64 state initialization, NaT representation, shared serialization helper, or plugin interface changed.

The direct serialization path supports this preliminary cause:

- `IA64ISAState::serialize` at `src/isa/IA64ISAPlugin.cpp:1980-1991` serializes physical GR values but no physical GR NaT bits.
- `IA64ISAState::deserialize` at `src/isa/IA64ISAPlugin.cpp:2053-2066` restores each value through `CPUState::SetGRPhysical`.
- `CPUState::SetGRPhysical` at `src/core/cpu.cpp:210-217` clears that register's NaT bit when setting its value.

This explains the observed transition from NaT=true before serialization to NaT=false after restoration. The scope of this handoff is that state round trip; it does not claim that every IA-64 checkpoint or RSE serialization path has the same defect.

## Recommended central remediation

Update the shared IA-64 architectural-state serialization format to persist physical GR NaT metadata alongside the physical register values, with explicit format/version and size handling. On restore, set each value and then restore its NaT bit. Preserve or deliberately reject legacy serialized versions rather than silently interpreting a changed layout.

Required regression coverage for that shared fix:

- Round-trip the value and NaT bit independently for representative physical registers, including the alternate bank at `NUM_GENERAL_REGISTERS`.
- Cover both true and false NaT bits, confirm GR0 remains architecturally non-NaT, and verify register-bank selection does not alias or lose metadata.
- Check exact serialized size/version behavior and malformed or legacy input handling.
- Re-run `ISAPluginTests` in Debug and Release with assertions enabled, plus VM checkpoint and ARM32 continuation coverage to verify the shared format change does not affect other plugin state serialization.

