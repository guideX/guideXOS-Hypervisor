# X86-5 Real-Address Mode and Reset Qualification

**Outcome:** `X86_REAL_MODE_FOUNDATION_ACCEPTED`

X86-5 adds an explicitly selected IA-32 real-address profile and a
family-06 reset entry. The qualification is limited to the existing X86-1
through X86-4 instruction subset and the bounded fixtures described below.
It does not demonstrate BIOS execution, PC device emulation, or operating
system boot capability.

## Starting checkout and references

- Repository: `D:\dev\guideXOSHypervisor_X86`
- Branch: `X86`
- Starting HEAD: `5c55ae81e56ed8ea311a46695f9208d3cf50dba3`
- Upstream: `origin/X86`; the cached upstream was two commits behind the
  checkout before this work. Earlier SSH synchronization had timed out.
- The initial worktree was clean. Existing X86-1 through X86-4 fixtures and
  reports were read and left intact. New build products and logs were kept
  under `E:\CodexArtifacts\guideXOS_Hypervisor\X86-5-work-debug` and
  `X86-5-work-release`.
- The accepted X86-1 through X86-4 focused suites were rerun from the
  existing baseline Debug and Release artifacts before source changes; both
  passed.
- `.phase-x86` identified X86-4 as the last accepted phase. The shared
  IA-64 `.phase` marker was not changed.

The local qualification toolchain was CMake 4.3.1, MinGW GCC 15.2.0,
Python 3.12.10, NASM/NDISASM 2.16.03, and Unicorn 2.1.4. QEMU was unavailable
and was not used.

The architectural reference is Intel, *Intel 64 and IA-32 Architectures
Software Developer's Manual*, combined volumes, document 325462-090:

- Volume 3A §12.1.1, Table 12-1 and notes 1–4: reset state for family 06h,
  including segment caches, CR0, EFLAGS, EIP, GPRs and EDX signature fields.
- Volume 3A §§12.1.2–12.1.4: BIST/EAX, EDX model and stepping fields, and the
  first reset instruction at `FFFFFFF0h`.
- Volume 3A §12.7 and §12.9.2: real-address mode initialization and segment
  cache requirements.
- Volume 1 §3.6: default operand/address sizes and `66h`/`67h` overrides.
- Volume 1 §3.4.5: segment limit fields and access properties.
- Volume 2A §§2.1.1 and 2.1.5, Table 2-1: legacy prefixes and 16-bit
  ModR/M address forms.

Links: [Intel SDM combined volumes 090](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf),
[Intel SDM landing page](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
and [Intel AP-485, Processor Identification and the CPUID Instruction](https://kib.kiev.ua/x86docs/Intel/AppNote485/241618-015.pdf).

## Reset model and state

The reset entry is pinned to Intel family 06h, model 01h, stepping 01h
(signature `00000611h`, Pentium Pro signature class). This makes the EDX
reset signature deterministic instead of treating the family-06 model and
stepping fields as zero. The model does not implement CPUID or model the
broader Pentium Pro microarchitecture.

`IA32ISAPlugin::resetToIntelFamily06()` sets:

| State | Initial value |
| --- | --- |
| Execution profile | `REAL_ADDRESS` |
| CR0 | `60000010h` |
| EFLAGS | `00000002h` |
| EIP | `0000FFF0h` |
| CS selector / base / limit / access rights | `F000h` / `FFFF0000h` / `FFFFh` / `009Bh` |
| ES, SS, DS, FS, GS selector / base / limit / access rights | `0000h` / `00000000h` / `FFFFh` / `0093h` |
| EDX | `00000611h` |
| EAX, EBX, ECX, ESP, EBP, ESI, EDI | zero |

Segment `attributes` are zero, giving 16-bit default code, address, operand,
and stack-address sizes with byte granularity. EFLAGS bits 31–22 are
architecturally undefined after reset; this emulator deterministically clears
them. EAX is zero under the modeled no-BIST or passed-BIST case. State outside
the IA-32 subset, including x87, debug registers, APIC, and system tables, is
not represented by the plugin.

`reset()` remains the existing flat32 fixture path. Callers must choose the
profile explicitly. `configureRealAddressFixture()` is test/profile setup; it
is not presented as a hardware reset. It uses `selector << 4` for ordinary
real-address segment bases and a `FFFFh` effective limit.

The reset linear fetch is `CS.base + EIP = FFFF0000h + FFF0h = FFFFFFF0h`.
The VM fixture maps its high guest-memory page `FFFFF000h` to physical RAM
page zero in the VM memory map and places the immutable 11-byte NASM fixture at
physical offset `0FF0h`. CR0.PG stays clear; this map is the VM memory backend's
address mapping, not guest paging. The first three fetched bytes are
`B8 34 12`, `mov ax,1234h`.

The reset fixture continues with `mov bx,0010h`, `mov si,0002h`, and
`mov [bx+si],ax`; the final word is written to DS offset `0012h`. Two
independent registered-plugin VMs retire the four instructions at explicit
boundaries. The second VM is restored from the first VM's serialized CPU
state and `MemorySnapshot` before and after the first reset instruction.

## Addressing and instruction behavior

The profile keeps operand size and address size independent. Its default is
16-bit. `66h` selects 32-bit operands and `67h` selects 32-bit effective
addresses for supported forms. The segment's stack-address attribute remains
independent of operand size: `66h` PUSH/POP/CALL/RET use 32-bit stack values
while the real-address SS cache still selects 16-bit SP arithmetic.

For data operands, address formation is `selected segment base + effective
offset`. The emulator checks the complete operand range against the selected
segment limit before accessing RAM, then checks 32-bit linear-address
overflow. 16-bit effective offsets wrap at 16 bits before the segment-range
check; the operand byte range itself does not wrap past the segment limit.
32-bit effective addresses are not truncated to 16 bits and therefore fail
the ordinary `FFFFh` real-address segment limit when out of range.

Default segment selection uses SS for BP/EBP/SP/ESP-based addressing and DS
for other forms. All six segment overrides are tested with distinct bases.
The final segment prefix wins when multiple segment prefixes occur. A segment
prefix on a supported instruction without a memory data operand is reported
as `UNSUPPORTED_PREFIX`; it is not silently discarded. Repeated `66h` and
`67h` prefixes are also reported as unsupported. LEA uses the effective
offset only and never adds a segment base. Instruction fetch always uses CS.
The 15-byte instruction limit is enforced.

The qualified families are the existing X86-1 through X86-4 MOV/LEA,
arithmetic/logical/unary operations, near JMP/Jcc/CALL/RET and PUSH/POP.
Relative targets use the active CS code size. CALL/RET return offsets follow
the operand width; stack addresses follow SS. Far transfers, interrupts,
protected mode, privilege changes and long mode remain unsupported.

The CPU does not apply 20-bit A20 wrapping. A20 gating belongs in platform
address translation or chipset memory logic. The direct memory fixture
verified that a segment-base-plus-offset access at `00100010h` remains above
1 MiB and does not alias address `00000010h`. The reset VM uses an explicit
high-page test mapping to its small RAM backing store.

## Independent fixtures and differential checks

The independent fixture tools were NASM 2.16.03, NDISASM 2.16.03, Python
3.12, and Unicorn 2.1.4. `tools/x86_phase5_reference.py` assembles and
disassembles `tests/fixtures/x86/x86_phase5_reset.asm`, then runs four
instructions in Unicorn `UC_MODE_16`. The checked fixture files are:

- `x86_phase5_reset.bin` — 11 bytes;
- `x86_phase5_reset.nasm.lst` and `x86_phase5_reset.ndisasm` — encoding
  evidence;
- `x86_phase5_reset.tsv` — per-instruction Unicorn state and full 1 MiB RAM
  CRC;
- `x86_phase5_reset_SHA256SUMS` — five SHA-256 entries covering the assembly
  source and four generated artifacts.

The binary SHA-256 is
`b423b6c2d671bb4b7aec6bf961a3172a6a9aa214c8973f0c35b4933c7e1fc339`.
The C++ comparison checks start/next IP, EFLAGS, EAX–EDI, and the complete RAM
CRC at each of the four retired instructions. It does not compare segment
registers: the Unicorn trace uses ordinary zero-based real-mode segments and
does not model the special hidden reset-CS base. Thus Unicorn independently
checks instruction behavior and memory effects, while Intel SDM values and
the production VM fixture check the hardware reset address.

Separate independent address oracles cover all 24 16-bit ModR/M combinations
across direct, disp8 and disp16 forms, including BX+SI, BX+DI, BP+SI, BP+DI,
SI, DI, BP, BX, and disp16-only. A deterministic xorshift stream checks 1,024
32-bit ModR/M/SIB forms with seed `0x86A5C0DE`. Directed checks cover 16-bit
effective-offset wrap, all six segment overrides, DS/SS selection, ESP-based
SS selection, and the combined 66/67 case.

## Failures, snapshots, and VM results

The focused tests cover an operand at the limit, an operand crossing the
limit, offset wrap, base addition overflow, invalid segment state, CS fetch
limit, SS stack limit, override-specific limits, read-only and unmapped MMU
translations, and truncated prefix/ModR/M/SIB/displacement/immediate cases.
Segment range and invalid-cache failures are reported as
`SEGMENT_LIMIT` and `INVALID_SEGMENT_STATE`; memory backend failures are
`DATA_FAULT`. These are emulator diagnostics. No architectural exception
delivery is implemented or claimed. Rejected accesses preserve serialized
CPU state and ordinary RAM.

Production VM tests run through the registered IA-32 plugin in at least two
independent VMs. They cover reset-entry fetch, segmented loads, DS and SS
defaults, each segment override, 16-bit addressing, 32-bit address and
operand overrides, taken Jcc, near CALL/RET, stack access through SS, and
segment-limit rejection. CPU serialization plus `MemorySnapshot` restores
are exercised at reset, a segment override, a 16-bit address calculation, a
32-bit address calculation, a taken branch, and a stack operation. These are
CPU-and-memory continuation checks, not a claim that the full VM snapshot
path serializes all VM state.

The state codec remains version 1 and 136 bytes, explicitly encoding the
profile and all six selector/hidden segment states in little-endian order.
Malformed real-address segment state and EIP values above `FFFFh` are rejected
transactionally; a failed restore leaves the live CPU state byte-for-byte
unchanged. Existing flat32 state setup and X86-1 through X86-4 tests continue
to pass.

## Build and regression results

| Check | Result |
| --- | --- |
| Focused Debug X86-1 through X86-5 | Pass; X86-5: 1,094 cases, 2,485 assertions |
| Focused optimized Release X86-1 through X86-5 | Pass; X86-5: 1,094 cases, 2,485 assertions |
| UBSan trap-mode focused suite | Pass; same X86-5 case/assertion counts; no UBSan diagnostic |
| `test_cpu_execution` Debug / Release | Pass / Pass |
| `test_vm_checkpoint` Debug / Release | Pass / Pass |
| `test_riscv_decoder` Debug / Release | Pass / Pass |
| `test_riscv_fetch_decode` Debug / Release | Pass / Pass |
| `test_isa_plugin` Debug / Release | Known baseline exception: exit 3 at IA-64 `GetGRNaTPhysical` |
| `test_mmu` Debug / Release | Known baseline exception: only `Hook-based Monitoring` reports `[FAIL]`; harness exits 0 |
| NASM/NDISASM/Unicorn fixture regenerate and SHA-256 verify | Pass; five manifest entries |
| Production `ia64emu.exe` Debug link | Pass; IA-32 registrar and reset symbols present |

Release compilation reports existing array-bound/string-operation warnings
from `tests/ia32_memory_qualification.h`. The UBSan helper reports the
existing `NOMINMAX` redefinition warning. The production target also reports
existing unused-parameter and MinGW pragma warnings. These did not fail the
focused or named shared tests. The two shared-suite failures match the X86-3
baseline exceptions; no new regression was reported.

The repository-wide CTest suite was not run. No BIOS image, firmware, or
operating system was loaded or booted.

## Acceptance gates

| Gate | Result | Evidence |
| --- | --- | --- |
| A — X86-1 through X86-4 preservation | PASS | Final Debug and Release focused suites |
| B — documented reset profile and state | PASS | Intel SDM reset fixture and reset assertions |
| C — segment hidden state and serialization | PASS | 136-byte deterministic codec and invalid-state transactional tests |
| D — 16-bit and 32-bit effective addresses | PASS | Directed ModR/M, 1,024 seeded SIB cases, override combinations |
| E — default and overridden segments | PASS | DS/SS defaults, ESP case and six overrides |
| F — segment limits and failure preservation | PASS | Boundary, overflow, invalid-cache, MMU and atomicity cases |
| G — production reset-entry execution | PASS | Two registered-plugin VMs and bounded four-instruction fixture |
| H — independent assembler/emulator agreement | PASS | NASM/NDISASM evidence and four-step Unicorn state/RAM trace |
| I — snapshot continuation | PASS | Independent plugin and memory restores at required boundaries |
| J — Debug, Release, UBSan and regressions | PASS | Results above; only two known baseline exceptions |
| K — documentation and repository integrity | PASS | This report, coverage matrix, X86 marker, preserved IA-64 marker |

## Reproduction commands

Run from the repository root in PowerShell with the tool versions above:

```powershell
$debug = 'E:\CodexArtifacts\guideXOS_Hypervisor\X86-5-work-debug'
$release = 'E:\CodexArtifacts\guideXOS_Hypervisor\X86-5-work-release'

foreach ($build in @($debug, $release)) {
  cmake --build $build --target test_ia32_execution -j 4
  & "$build\bin\test_ia32_execution.exe"
  python -B tools/x86_phase3_regressions.py $build
}

python -B tools/x86_phase3_ubsan.py $debug
python -B tools/x86_phase5_reference.py
python -B tools/x86_phase5_reference.py --verify
cmake --build $debug --target ia64emu -j 4
```

## Limitations and next phase

This is a bounded real-address execution foundation, not a complete real-mode
processor or PC platform. It has no port I/O, BIOS, chipset, A20 gate, PIC,
PIT, interrupt delivery, reset-vector ROM mapping, protected-mode transition,
far transfers, or full x86 exception model. Unsupported opcodes and prefixes
remain bounded by the existing X86-1 through X86-4 instruction subset.

Recommended X86-6 scope: define an explicit reset-vector platform memory map
and a minimal firmware-facing device/interrupt boundary before adding any
BIOS-facing behavior. Keep CPU reset state, address translation, and device
models independently qualified.

## Final Git status

Starting HEAD was `5c55ae81e56ed8ea311a46695f9208d3cf50dba3`. The X86-5
implementation commit is `7a7fcc0605d83e0b7ab250a1332e224be37103be`
(`X86-5: add real-address reset foundation`). At the final handoff, branch
`X86` has a clean worktree. The cached `origin/X86` ref remains
`4bde3f0f228eb8cdea06d19c0079257cd020a558`; before this documentation-only
handoff record, local `X86` was three commits ahead of that cached ref.

The ordinary `git push origin X86` produced no output for 120 seconds and was
stopped with exit status 1. A follow-up `git ls-remote origin refs/heads/X86`
also produced no output for 30 seconds and was stopped with exit status 1.
Remote synchronization is unconfirmed; the cached ref is not a live remote
observation. This final status record is a documentation-only commit on top of
the implementation commit. The full ending HEAD is reported in the completion
message.
