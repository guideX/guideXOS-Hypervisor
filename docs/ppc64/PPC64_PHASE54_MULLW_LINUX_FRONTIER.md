# PPC64 Phase 54 — MULLW and Linux FDT continuation

## Scope and starting state

Phase 54 adds POWER9 `mullw`, including OE and Rc, to the PPC64 decoder,
disassembler, and production execution path. Work was performed on
`D:\dev\guideXOSHypervisor_PPC64`, branch `PPC64`, starting at
`1cd769de8f0a399dc8cc40ebded0ac44ed67565d`. Preflight found a clean tracked
worktree, `.phase-ppc64` at PPC64-53 / PPC64-54 next, and no existing MULLW
implementation. The local branch tracked `origin/PPC64` with zero divergence
at preflight; the remote lag described in earlier notes did not match local
Git. Existing Phase 51 builds and shared IA-64 `.phase` were left unchanged.

The Phase 53 artifact tree was verified before this phase and left intact:
34 entries matched its accepted SHA-256 manifest
`0cf38a35886814525ffc15f16c6161349463a1022148785da40767d1404bb5c4`.

## ISA behavior

Power ISA v3.1C Book I, Fixed-Point Facility, Multiply Low Word XO-form,
defines primary opcode 31, OE bit 21, XO9 235, and Rc bit 31. Its operation
places the complete signed 64-bit product of the two low 32-bit operands into
RT. For OE=1, OV and OV32 indicate whether the product fits a signed 32-bit
value; SO remains sticky. For Rc=1, CR0 is updated. Thus this implementation
does not use an undefined upper-result policy: all 64 product bits are
specified. The specification's neighboring high-word multiply entries are
the ones with undefined CR0 relation fields in 64-bit mode.

References:

- [OpenPOWER ISA specification catalog](https://openpower.foundation/specifications/isa/)
  lists v3.1c as the current published specification.
- [Power ISA v3.1C Book I, MULLW operation and register effects](https://wiki.raptorcs.com/w/images/5/5f/OPF_PowerISA_v3.1C.pdf#page=116).
- [Pinned QEMU decoder](https://github.com/qemu/qemu/blob/1c1f512972b25229d4b69ae7a3a7e5d7df30a6a6/target/ppc/insn32.decode)
  confirms separate OE=0 MULLW and OE=1 MULLWO patterns.
- [Linux v7.2 FDT implementation](https://github.com/torvalds/linux/blob/v7.2/drivers/of/fdt.c).

The authentic word `0x7D2A49D6` decodes as primary 31, RT=9, RA=10, RB=9,
OE=0, XO9=235, Rc=0: `mullw r9,r10,r9`. MULLI, MULHW, MULHWU, MULLD, DIVW,
DIVWU, NEG, SUBF, and existing logical opcode-31 forms remain independently
decoded.

Both operands are captured before RT is written, so RT=RA, RT=RB, RA=RB, and
RT=RA=RB aliases use the original operands. GPR0 is an ordinary register.
Inputs are low-word signed values in either SF mode. OE=0 preserves XER;
OE=1 writes OV and OV32 from signed-32 fit and accumulates SO. CA/CA32 and
other XER bits are preserved. Rc=0 preserves CR. Rc=1 updates CR0 from the
signed full result in SF=1 and signed low word in SF=0, copies XER.SO, and
preserves CR1–CR7. No guest arithmetic exception is generated.

The independent test oracle converts each low 32-bit value to signed 64-bit,
multiplies in a signed 64-bit intermediate, and checks the complete product,
low word, and overflow predicate. The largest possible signed word product
fits in `int64_t`.

## Qualification coverage

`tests/test_ppc64_phase54.cpp` covers the authentic encoding and four forms,
decoder neighbors, signed boundary and wraparound vectors, zero and exact-fit
products, one-hot and alternating-bit patterns, 256 fixed-seed random pairs,
source upper-half independence, OE/CR/SO behavior, and the complete 32,768
RT/RA/RB register-triple matrix. It runs instructions through production
`VirtualMachine::step()`. Mode coverage includes SF=0/1, supervisor/problem
state, configured HV state, LPID 1, independent VMs, RAM/interrupt/state
preservation, and the unchanged checkpoint-v11 size.

Debug and Release Phase 54 each passed **54,906 unique checks** with zero
failures. The prior accepted through-Phase-53 cumulative baseline is
1,862,922; adding Phase 54 once gives 1,917,828 distinct-phase checks. Debug
and Release reruns are not double-counted.

## Authenticated Linux MULLW

The original kernel, config, and FDT were SHA-256 checked against the Phase 20R1
identities:

| Input | SHA-256 |
|---|---|
| Kernel | `c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd` |
| Config | `592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa` |
| FDT | `780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37` |

The two fresh production VM runs reproduced the Phase 52 NOR and Phase 53 DIVW
prefix with POWER9 DD2.0 PVR `0x004E1200`, LPID 1, unchanged guest inputs,
radix setup, PACA/SPRG1, and PMU/FSCR context. At
`of_flat_dt_get_addr_size_prop+0x88`, NIP `0xC000000001F21F98`, the live state
was R8=16, R9=16, R10=1. MULLW read RA=R10=1 and RB=R9=16, wrote R9=16, and
retired through `VirtualMachine::step()`. Its full signed product and low
word are both 16. CR and XER were unchanged for OE=0/Rc=0. NIP advanced to
`0xC000000001F21F9C`; retirements advanced from 2,861,671 to 2,861,672.
Cycles, timebase, guest RAM, and interrupt state were unchanged by the single
instruction except for normal cycle/timebase/retirement advancement.

The preceding execution trace shows R8 loaded from the helper stack, R9
computed from saved root-address and root-size cell counts (2 + 2, scaled by
four bytes), and DIVW producing quotient R10=1. At MULLW, length and tuple
width are both 16 bytes; the product reconstructs 16 with zero remainder. The
following `cmpw r8,r9` sets equality, the failure branch is not taken, and
`stw r10,0(r30)` stores one entry. This demonstrates that this helper accepted
the length/entry-width check. The exact FDT property name and payload bytes
were not captured, and full downstream property consumption is not claimed.

## Linux continuation and determinism

With a one-million-retirement continuation budget after the existing
authenticated prefix, both fresh VMs stopped reproducibly after 2,863,871
retirements at `memblock_add_range+0x18`, NIP `0xC000000000721C68`, raw word
`0x7D600026`. An independent XO-form decoder identifies this as `mfcr r11`
(primary 31, RT 11, XO10 19, Rc 0). The production PPC64 implementation does
not yet support MFCR. This is an unsupported-instruction frontier, not a
budget stop. Nearby ELF words and symbol attribution are preserved in the
Phase 54 artifacts.

The two runs matched pre/post-MULLW registers, continued trace and digest
`0x369CE4F720667498`, total retirements, final CPU, RAM fingerprint
`0xD36B028D8FF86840`, interrupt state, cycles, timebase, and the next frontier.

## Regressions, artifacts, and closeout

Latest focused regression results:

- Debug and Release Phase 54: **54,906 unique checks each, zero failures**.
- Debug and Release Phase 53 / DIVW: **33,629 unique checks each, zero
  failures**. The historical Phase 53 target retains its original MULLW stop.
- Phase 28 Debug: **594 assertions, zero failures**.
- Phase 52 NOR Debug: **34,403 unique checks, zero failures**; two fresh Linux
  runs matched at the original DIVW frontier.
- Phase 16 `exactRecovery`: five consecutive passes (0.73–0.94 seconds each).
- Supplementary current Debug `test_isa_plugin`: the existing IA-64 NaT
  serialization assertion reproduced at `tests/test_isa_plugin.cpp:1551`,
  `GetGRNaTPhysical(NUM_GENERAL_REGISTERS)`, exit code 3. No IA-64 source was
  changed.
- Complete Debug CTest inventory: **63 passed, zero actual test failures, six
  Not Run, 69 registered**, total elapsed 1,784.38 seconds. All PPC64 Phase 1
  through Phase 54 tests and the separate Phase 31 Linux replay passed. The six
  Not Run entries are `SyscallTests`, `DebuggerTests`, `ProfilerTests`,
  `FuzzerTests`, `VMIsolationTests`, and `ELFValidationTests`; their executables
  could not link because MinGW WinSock imports such as `__imp_WSAStartup` and
  `__imp_socket` are unresolved. CTest exits 8 because it reports those Not Run
  entries in its failed-test list.
- The all-target Debug build stopped on seven generic WinSock link failures:
  `test_watchpoint`, `test_elf_validation`, `test_cpu_execution`,
  `test_mov_imm`, `debug_harness`, `test_bootstrap`, and
  `test_syscall_dispatcher`. Explicit builds linked all PPC64 phase targets
  and the Phase 31 Linux replay. Separate attempts to build
  `test_debugger`, `test_profiler`, `test_fuzzer`, and `test_vm_isolation`
  reproduced the same unrelated WinSock link failure. No shared build repairs
  were made.
- Phase 53's original 34-entry artifact manifest still matches its accepted
  SHA-256 `0cf38a35886814525ffc15f16c6161349463a1022148785da40767d1404bb5c4`.
  Phase 54 Debug and Release per-run manifests each verified 23 entries with
  zero mismatches; each manifest SHA-256 is
  `2d7e20dac04e93171e0311644a8aeee3b39c23d4eb589f8ee415cdb1957af508`.
- The recursive Phase 54 artifact inventory contains 321 files with zero hash
  mismatches. `artifact-manifest.sha256` SHA-256:
  `7b8e623134a0822730acb7c70c819291c8d4f78504b5a1314df93a9cab5680de`.
- QEMU runtime: `QEMU_REFERENCE_PENDING` (not launched).

Phase 54 external evidence is under
`E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase54`; the full CTest log is
`debug-full-ctest-final.log`. The historical Phase 53 artifact tree remains
intact.

## Recommended next phase

If all gates pass, PPC64-55 should implement the authenticated `mfcr r11`
frontier narrowly, qualify XFX decoding and CR-to-GPR layout, and continue
Linux from `memblock_add_range`. Do not implement neighboring unsupported
instructions without an authenticated frontier and isolated qualification.
