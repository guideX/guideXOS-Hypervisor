# SPARC8-1 — SPARC V8 architectural foundation

## Outcome

**SPARC8_FOUNDATION_ACCEPTED**. The SPARC V8 foundation passes the architecture, production-execution, independent-reference, serialization, and focused Debug/Release qualification gates. The complete repository CTest suite is not green; the known baseline failures and unavailable test are listed below and are not attributed to this phase.

Linux boot, complete SPARC V8 conformance, guest trap delivery, and durable generic ISA checkpoint files are outside this phase.

## Repository identity and preservation

- Repository: `D:\dev\guideXOSHypervisor_SPARC8`
- Branch: `SPARC8`
- Starting commit: `93eed2369b295eb8b67dd654e667f16be11573de`
- Upstream: `origin/SPARC8` (`git@github.com:guideX/guideXOS-Hypervisor.git`)
- Preflight working tree: clean; independent checkout, not a linked worktree
- Final phase marker: `.phase-sparc8` records SPARC8-1 complete and SPARC8-2 next. The final commit is the `HEAD` containing this document.
- The shared `.phase` remains at `IA64-POST-MADT-6` / `IA64-POST-MADT-7`. Existing architecture markers and SPARC64 implementation are unchanged.
- The relocated artifact directory `E:\CodexArtifacts\guideXOS_Hypervisor` was inspected. No SPARC V8 implementation or fixture was reused; the reference evidence below was generated separately without replacing historical artifacts.

## Architectural references

Primary reference: [The SPARC Architecture Manual, Version 8, revision SAV080SI9308](https://www.cs.utexas.edu/~novak/sparcv8.pdf), published by SPARC International. The implementation was checked against:

- Chapter 4, especially §4.1 (integer register file and window overlap) and §4.2 (IU control/status registers, including PSR and PC/nPC).
- Chapter 5, instruction formats, immediate operands, and address representation.
- Appendix B, instruction definitions: B.9 SETHI, B.10 NOP, B.11 logical operations, B.12 shifts, B.13 add, B.15 subtract, B.17 multiply-step, and Chapter 7 trap types.

GNU assembler targeting is documented in the [GNU Binutils SPARC options manual](https://sourceware.org/binutils/docs/as/Sparc_002dOpts.html). The source version used was GNU Binutils 2.42. QEMU was used only as a secondary execution reference, not as the architectural authority.

## Selected CPU model and state

The implementation is a separate `sparcv8::CPUState` and `sparcv8::ISAPlugin`, registered as `SPARC-V8`. It does not reuse the SPARC64 implementation or expose 64-bit SPARC registers. The CPU core marks this plugin as independent of its legacy IA-64-shaped shadow state, so SPARC execution does not route interrupts or the instruction counter through that shadow; existing plugins keep the previous default behavior.

The selected provisional profile has eight register windows. The constructor accepts 2–32 windows; the production plugin uses eight. Each window stores eight 32-bit inputs and eight 32-bit locals. For current CWP `c` and window count `n`:

- `%g1`–`%g7` use the independent global bank; the `%g0` backing slot stays zero and writes are discarded.
- `%i0`–`%i7` use `windows[c].inputs`.
- `%l0`–`%l7` use `windows[c].locals`.
- `%o0`–`%o7` use `windows[(c+n-1) mod n].inputs`, so a caller's outs are the callee's ins after SAVE decrements CWP.

All integer data, PC, nPC, PSR, WIM, TBR, and Y values are stored as `uint32_t`. PSR writes and restore validate CWP against the selected window count. Other PSR fields are preserved as raw V8 state; this phase does not implement their instruction semantics.

The model chooses deterministic values where software cannot assume reset contents: all PSR fields other than S and ET are zero (including CWP 0 and ICC 0), WIM 0, TBR 0, Y 0, and zeroed globals/window backing. It starts with PC 0 and nPC 4, the V8 reset-trap transition. Supervisor bit S is set and trap-enable ET is clear (`PSR=0x80`); the V8 manual identifies S and ET as the reset-defined PSR bits. The remaining values are implementation choices for this emulator profile.

## Implemented instruction and execution scope

Implemented and executed through the normal CPU/VM plugin path:

- SETHI and its actual `%g0`/zero-immediate NOP encoding.
- ADD, SUB, AND, OR, XOR, ANDN, ORN, XNOR, with register or sign-extended simm13 operand forms.
- 32-bit modular arithmetic and logical operations, including register aliasing and `%g0` behavior.

Decode/disassembly recognizes legal but unimplemented V8 arithmetic, shift, memory, branch, and call instructions. Attempting execution reports `UnsupportedInstruction` and does not retire the instruction. Reserved arithmetic/format encodings report illegal instruction. Fetch faults distinguish instruction access (expected trap type 1), illegal instruction (type 2), and misalignment (type 7). These are structured host-side faults; guest trap delivery is not implemented and is not claimed.

Sequential retirement follows the V8 PC/nPC rule: `PC' = nPC`, `nPC' = nPC + 4` with 32-bit wraparound. Faulting instructions do not update PC or nPC. Delayed control transfers and annul behavior remain deferred.

## Production execution fixture

`tests/fixtures/sparc8_integer.S` contains 11 real V8 instructions and no synthetic stop opcode. The C++ test runs the same 44 bytes from guest memory through `VirtualMachine::stepCPU`, with the harness ending after instruction 11. `test_sparc8_phase1` also verifies plugin selection, CPU creation, decode/disassembly, register writes, and PC/nPC progression.

Independent assembly was regenerated from the repository fixture using:

```sh
sparc64-linux-gnu-as -32 -Av8 -o integer.o sparc8_integer.S
sparc64-linux-gnu-ld -m elf32_sparc -e _start -Ttext=0x00001000 -o integer.elf integer.o
sparc64-linux-gnu-objcopy -O binary -j .text integer.elf integer.bin
sparc64-linux-gnu-objdump -dr -M v8 integer.elf
```

The output is 44 bytes, SHA-256 `2BB812CD09CA2DE22AFB17B28050CD072FDD2ACBE49A55DB480B457A635C8BDE`; the assembled `.text` bytes match the C++ test fixture byte for byte. The disassembly contains SETHI, OR, ADD, SUB, AND, OR, XOR, ANDN, ORN, XNOR, and NOP at addresses `0x1000` through `0x1028`.

### QEMU comparison

Reference versions: QEMU `11.0.0 (v11.0.0-12122-ga4bb4b10c9)`, machine `leon3_generic`, CPU `LEON3` with eight windows; GDB multiarch 15.1. QEMU was started with the ELF fixture paused and a GDB server:

```powershell
qemu-system-sparc.exe -M leon3_generic -cpu LEON3 -m 128M -display none -serial none -monitor none -S -gdb tcp:0.0.0.0:12345 -kernel integer.elf
```

The GDB command file sets PC to `0x1000`, nPC to `0x1004`, executes `stepi 11`, and runs `info registers`. To give GDB the SPARC ELF target description, the actual client invocation was:

```sh
wsl.exe -e /usr/bin/gdb-multiarch -q -batch /mnt/e/CodexArtifacts/guideXOS_Hypervisor/SPARC8-phase1-reference-93eed236/integer.elf -x /mnt/e/CodexArtifacts/guideXOS_Hypervisor/SPARC8-phase1-reference-93eed236/qemu-compare.gdb
```

QEMU finished at PC `0x102c`, nPC `0x1030`; results were `%g0=0`, `%g1=0x048d1678`, `%g2=0x048d1677`, `%g3=0xffffffff`, `%g4=0x048d1670`, `%g5=0x048d1677`, `%g6=0xfb72e988`, `%g7=0xfb72e980`, `%o0=0xfffffff8`, `%o1=0xfffffff0`. The production fixture test compares those result registers and PC/nPC. QEMU's implementation-specific reset values for PSR/WIM are not used as expectations for this emulator's selected reset profile.

## Serialization and deterministic continuation

`CPUState::serializeBytes` emits `SPV8`, version 1, and the window count, followed by globals, each window's inputs and locals, then PC, nPC, PSR, WIM, TBR, and Y. Every field is a little-endian 32-bit word; the image length is `68 + 64 * NWINDOWS` bytes (580 bytes for the default eight windows). Deserialize rejects bad magic, version, window count, size, CWP, and nonzero serialized `%g0` without partial mutation.

The plugin bytes are included in CPU runtime snapshots and VM full/delta snapshots. The test checkpoints after the first four fixture instructions, runs the remaining seven, restores from both a CPU runtime snapshot and a full VM snapshot, then compares final serialized state byte for byte with uninterrupted execution. A delta test verifies plugin-owned bytes are emitted and reapplied when they are the only changed CPU state. The legacy disk `VMCheckpointCodec` remains IA-64-specific and is not claimed as a durable SPARC checkpoint format.

## Build and test results

Builds used CMake/Ninja, MinGW GCC 15.2.0, C++20, and `-lws2_32` supplied only in the external build-directory configuration because MinGW ignores the repository's MSVC `#pragma comment` directives. Both production `ia64emu` and `test_sparc8_phase1` targets built successfully in Debug and Release.

The custom SPARC suite uses explicit `check()` calls, so checks remain active in Release. It passed **1,464 checks with zero failures in Debug and 1,464 with zero failures in Release**.

Final full CTest results were Debug 10 passed, 2 failed, 1 not run; Release 11 passed, 1 failed, 1 not run. Filtered runs of the passing regressions completed 10/10 in Debug and 11/11 in Release. The same failures were present in the pre-change baseline:

- Debug SyscallTests fails at `tests/test_syscall_dispatcher.cpp:81` (`IsSyscallInstruction`).
- Debug DebuggerTests fails at `tests/test_debugger.cpp:40` (`currentSlot == 1`). Release DebuggerTests fails with `No active CPU`.
- ELFValidationTests could not run because `test_elf_validation.exe` was not produced; its existing target fails to link the missing CPU/plugin dependencies. The full all-target build also has an existing `test_watchpoint` link failure due missing IA-64 plugin/LibCBridge symbols.

These failures are recorded as pre-existing project limitations, not silently counted as passes. All runnable SPARC8-1 checks passed in both configurations.

## Gate matrix

| Gate | Result | Evidence |
|---|---|---|
| A — architectural state | PASS | Distinct 32-bit state, eight-window backing and aliasing, CWP validation, deterministic profile reset, hardwired g0. |
| B — fetch/decode | PASS | Big-endian memory fetch, alignment/bounds faults, supported instruction disassembly, reserved versus unsupported encoding checks. |
| C — integer instructions | PASS | Nine requested instructions; systematic 32-register alias matrix, simm13 boundaries, SETHI destinations, g0 and wraparound. |
| D — PC/nPC | PASS | Sequential, distinct initial PC/nPC, 32-bit wrap, no retirement on fetch/unsupported faults. |
| E — production integration | PASS | Registry selection and execution through production VM/CPU interfaces using a memory-backed genuine V8 fixture. |
| F — independent reference | PASS | GNU Binutils 2.42 `-Av8` assembly and byte identity; QEMU 11.0.0 LEON3 execution agrees on results and PC/nPC. |
| G — serialization/replay | PASS | Versioned complete plugin state, strict malformed-input rejection, runtime/full/delta snapshot replay byte equality. |
| H — builds/regressions | PASS WITH BASELINE LIMITATIONS | Production and focused test targets build in Debug/Release; SPARC suite passes in both; selected existing regressions pass. Full-suite baseline failures are enumerated above. |

## Known limitations and SPARC8-2 plan

This phase does not implement SAVE/RESTORE, WIM-driven overflow/underflow, trap entry/return or delivery, delayed branches/calls/JMPL, condition-code-setting arithmetic, loads/stores, privileged register instructions, floating point, an MMU, or a guest OS boot path. Unsupported instructions fault precisely but cannot yet be emulated or delivered to a guest trap handler.

Proposed SPARC8-2 work:

1. Implement ADDcc/SUBcc and their logical CC forms with exact ICC semantics and boundary tests.
2. Implement SAVE/RESTORE window rotation and WIM overflow/underflow trap conditions, retaining the current overlapped backing model.
3. Add V8 trap entry and RETT semantics, PSR state transitions, TBR vectoring, and fault-to-trap integration.
4. Add delayed control transfers with annul semantics and verify PC/nPC behavior against QEMU.
5. Add a bounded initial load/store set with byte order, alignment, access-fault, and address-wrap tests.
6. Extend the architecture-specific fixture and reference comparison before attempting firmware or OS boot.
