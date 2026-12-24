# SPARC64-8 — Alternate address spaces and atomics

## Identity and accepted scope

Phase 8 started from local commit `fdb5258baceaecc28c38e64c017557a24c258031`
on branch `SPARC64`, with a clean worktree. The Phase 7 focused SPARC64 tests
were reproduced first: 8/8 passed in Debug and optimized Release. Existing
Phase 7 source, fixture, report, phase marker and evidence were preserved. New
builds and execution logs are under
`E:/CodexArtifacts/guideXOS_Hypervisor/SPARC64-phase8`.

**Outcome: `SPARC64_ATOMICS_ACCEPTED_ASI_PARTIAL`.** The guest-executed
alternate operations work for primary ASI `0x80` and primary-little ASI `0x88`,
and the atomic subset is qualified. These two selectors use the same backing
address space with different byte order. The VM has no secondary context or
ASI-indexed translation/storage, so this phase does not claim isolation between
two address spaces. The Phase 8 marker remains at the in-progress Phase 8
position; `.phase` was not changed.

## Profile and references

The [SPARC V9 Architecture Manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf)
was checked for alternate load/store formats, ASI source fields, CASA/CASXA,
SWAP, LDSTUB, alignment and exceptions. The
[official V9 errata](https://sparc.org/errata-for-v9/) were checked for
reserved instruction fields. The
[UltraSPARC-IIi User's Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf)
was used to bound the profile-specific ASIs and address rules. QEMU's
`target/sparc/translate.c` at commit
[`e638d685ec2a0700fb9529cbd1b2823ac4120c53`](https://github.com/qemu/qemu/blob/e638d685ec2a0700fb9529cbd1b2823ac4120c53/target/sparc/translate.c)
was inspected as supplementary evidence; QEMU was not executed for a
differential test.

The current VM's single `Memory` object, lack of SPARC MMU/context translation,
and lack of independent address-space stores set the boundary. No sun4u device,
cache-control, nucleus, secondary, MMU or TLB behavior is claimed. Unsupported
ASI selectors produce a diagnostic and never fall back to primary memory.
ASIs with bit 7 clear are restricted; a user-state access traps as
`privileged_action` (`TT=0x37`) before address alignment is checked.

## Supported instruction matrix

Alternate integer instructions use the real V9 op3 fields. With `i=0`, bits
12:5 contain the immediate ASI and `rs2` supplies an index. With `i=1`, the ASI
comes from `%asi` and the low 13 bits are signed displacement. CASA/CASXA have
no displacement: `%rs1` is the complete address. For CASA/CASXA `i=1`, bits
12:5 are reserved and this profile rejects nonzero values.

| Operation | op3 | Width | Qualified behavior |
|---|---:|---:|---|
| LDUWA, LDUBA, LDUHA | 0x10, 0x11, 0x12 | 4, 1, 2 | Zero-extend |
| LDSWA, LDSBA, LDSHA | 0x18, 0x19, 0x1a | 4, 1, 2 | Sign-extend |
| LDXA | 0x1b | 8 | Full 64-bit load |
| STWA, STBA, STHA, STXA | 0x14, 0x15, 0x16, 0x1e | 4, 1, 2, 8 | Low-width store |
| CASA, CASXA | 0x3c, 0x3e | 4, 8 | Return old value; conditionally replace |
| SWAP, SWAPA | 0x0f, 0x1f | 4 | Return old word and store captured `rd` value |
| LDSTUB, LDSTUBA | 0x0d, 0x1d | 1 | Return old byte zero-extended; store `0xff` |

The alternate instruction subset is implemented for ASIs `0x80` (primary,
big-endian) and `0x88` (primary-little, little-endian). Explicit ASI byte order
overrides PSTATE.CLE/TLE. Ordinary scalar accesses keep the existing Phase 7
PSTATE.CLE/TLE behavior. PSTATE.AM masks data addresses to 32 bits before
alignment and backing-memory checks; a guest load/store test combines AM and
CLE and verifies ASI `0x80` remains big-endian.

CAS captures compare and replacement values before writing the old value to
`rd`, including `rd==rs1` and `rd==rs2`. CASA masks to 32 bits and zero-extends
the observed word. A failed comparison leaves guest memory unchanged. CAS
preflights both read and write permission even when comparison would fail.
SWAP and LDSTUB use PSTATE.CLE at TL0 and PSTATE.TLE above TL0; their alternate
forms use the explicit ASI's endian setting.

LDD/STD alternate execution, MEMBAR, and other atomic or ASI opcodes remain
outside this subset. The selected memory model is synchronous single-VM
instruction stepping. `Memory` serializes ordinary reads/writes and each atomic
read/conditional-write transaction with the same recursive mutex. A two-host-
thread Memory CAS test observed exactly one winner. This does not establish
multi-CPU guest scheduling, DMA, device ordering, or full TSO/PSO/RMO
conformance. Direct raw-pointer access through `GetRawData()` and external
DMA/device mutation bypass the memory mutex. MEMBAR was not added.

## Faults, guest execution and continuation

Misaligned word CASA traps through the existing guest path as `TT=0x34` and
does not retire. In a JMPL delay slot, the fault saves TPC/TNPC `0x504/0x540`;
the handler aligns the address and RETRY executes the CASA once before control
continues at `0x540`. An out-of-bounds atomic access returns the current host
memory diagnostic, leaves the destination and memory unchanged, and does not
retire. Delivery of data-access permission/translation/bounds faults as guest
traps is not implemented by the current VM; the read-only CAS test verifies
the memory API rejects write access without partial change.

The assembly fixture executes through `VirtualMachine::step()` in two
independently initialized VMs. The test compares plugin state, retirement and
all guest memory after every paired step, then restores plugin serialization
and `Memory::CreateSnapshot()` state from VM A into VM B. This covers both ASI
forms, loads/stores, successful and failed CASA/CASXA, SWAP[A], LDSTUB[A], and
the faulting delay-slot continuation. Separate guest CAS-lock code qualifies
the acquire and sequential failed-compare paths; it does not claim simultaneous
guest contention because each VM has one CPU and execution is stepped
serially. Full VM checkpoint restore is explicitly unsupported for SPARC64 and
was not claimed.

ASI separation is not demonstrated: ASI `0x80` and `0x88` address the same
memory bytes. Tests use distinct values at different offsets to check
operation behavior, not to imply a second space. ASI `0x81` is rejected without
aliasing to `0x80`; a restricted ASI from user state traps.

## Encoding provenance and retained artifacts

The fixture is `test_programs/sparc64/phase8_asi_atomics.s`. The installed GNU
SPARC assembler 2.19.51.20090520 cannot parse the alternate mnemonics, and it
also rejected the ordinary SWAP/LDSTUB spellings in this fixture. The guest
source therefore uses `.word` encodings with operation comments. GNU `objdump`
independently decoded the assembled object.

| Evidence | Value |
|---|---|
| Assembler | GNU assembler 2.19.51.20090520 (`sparc-elf-as`) |
| Object copy | GNU objcopy 2.19.51.20090520 (`sparc-elf-objcopy`) |
| Disassembler | GNU objdump 2.19.51.20090520 (`sparc-elf-objdump`) |
| Binary SHA-256 | `be5a998ad1d58282b4c806c2037ba9f4db8ab9364dc96b5705ad0c07fd8ff674` |

The checked-in `.bin`, `.disassembly.txt`, `.sha256.txt`, `.tools.txt` and
`generate_phase8_fixtures.py` preserve the binary, disassembly, hash, tool
versions and reproduction path. Debug and Release guest traces and focused
CTest logs are retained in the new Phase 8 artifact directory.

## Qualification and shared regression

Release test sources were configured with assertions enabled. The Phase 7
focused suite was reproduced before implementation and passed 8/8 in both
Debug and Release. The Phase 8 focused SPARC suite now contains nine tests and
passes 9/9 in both configurations. The separate `test_isa_plugin` executable
was built and run in both configurations; each reproduces the pre-existing
IA-64 NaT assertion at `tests/test_isa_plugin.cpp:1551`.

| Run | Result |
|---|---|
| Phase 7 focused baseline, Debug | 8/8 passed |
| Phase 7 focused baseline, optimized Release | 8/8 passed |
| Phase 8 focused SPARC CTest, Debug | 9/9 passed |
| Phase 8 focused SPARC CTest, optimized Release | 9/9 passed |
| `test_isa_plugin`, Debug | Fails at the inherited IA-64 NaT assertion, line 1551 |
| `test_isa_plugin`, optimized Release | Fails at the inherited IA-64 NaT assertion, line 1551 |
| Full Debug CTest | 18/21 passed; Syscall and Debugger failed; ELFValidation was not run |
| Full optimized Release CTest | 18/21 passed; Syscall and Debugger failed; ELFValidation was not run |
| Registered-target builds | All runnable targets built after excluding the existing ELFValidation link failure |

Both full-suite runs passed all nine SPARC tests. The Syscall and Debugger
failures match the Phase 7 shared-suite baseline. `test_elf_validation` still
does not link: the target has unresolved IA-64 symbols including
`ComputeIa64EfiAliasBase`, `IA64ISAPlugin` methods, and `Profiler` methods.
The remaining registered executables were then built, and both full CTest
runs were repeated; only those same two failures and the unavailable ELF test
remained. Direct `test_isa_plugin` runs in Debug and optimized Release also
reproduced the existing IA-64 NaT assertion at line 1551.

## Acceptance gates

| Gate | Result | Evidence |
|---|---|---|
| G0 — Repository and Phase 7 baseline preserved | PASS | Clean starting tree; Phase 7 focused tests reproduced; old artifacts untouched |
| G1 — ASI architecture/profile scope established | PARTIAL | Primary and primary-little selectors modeled; secondary contexts and MMU absent |
| G2 — Supported alternate spaces remain isolated | PARTIAL | No independent second address space exists; unsupported `0x81` does not alias |
| G3 — Alternate load/store behavior qualified | PASS | Both ASI field forms; widths, extensions, stores, endianness, alignment, AM+CLE |
| G4 — CASA/CASXA semantics qualified | PASS | Success/failure, widths, aliases, zero-extension and unchanged failure memory |
| G5 — SWAP/LDSTUB semantics qualified | PASS | Old values, final memory, endian behavior and byte zero-extension |
| G6 — Atomicity and fault behavior qualified | PARTIAL | Serialized transaction and host-thread CAS; data access faults remain host errors |
| G7 — Applicable ordering contract documented and tested | PARTIAL | Synchronous single-VM order and shared Memory lock; no full memory-model claim |
| G8 — Guest fixtures execute through VM stepping | PASS | Guest alternate accesses, CAS lock paths, and delay-slot handler/RETRY |
| G9 — Serialization continuation qualified | PASS | Plugin state plus Memory snapshots at paired instruction boundaries |
| G10 — Independent VM runs match | PASS | State, retirement and memory compared after each paired step |
| G11 — Focused Debug and Release tests pass | PASS | 9/9 focused SPARC tests in each configuration; Release assertions enabled |
| G12 — Shared regressions reconciled | PASS | Full Debug and Release CTest each passed all SPARC tests; only the two Phase 7 shared failures and the existing ELFValidation linker blocker remain |
| G13 — Documentation and Git closeout complete | PASS | Local implementation commit created; SSH key rejection and unverified remote status recorded |

The required overall outcome is **`SPARC64_ATOMICS_ACCEPTED_ASI_PARTIAL`**.

## Git closeout

Starting branch `SPARC64` was at
`fdb5258baceaecc28c38e64c017557a24c258031`. The configured remote is
`git@github.com:guideX/guideXOS-Hypervisor.git`; the existing Git SSH command
uses Windows OpenSSH. GitHub rejected that key with `Permission denied
(publickey)`. No credential changes, HTTPS fallback or force push were made.
The live remote SHA is unverified and publication is local only. The Phase 8
implementation commit is `2693cf1` (`SPARC64: qualify primary ASI atomics`).
The Phase 8 report closeout is committed separately after recording this
implementation SHA.

## Reproduction

~~~powershell
python test_programs/sparc64/generate_phase8_fixtures.py --prefix E:\CodexArtifacts\guideXOS_Hypervisor\sparc-bcc-tools\sparc-elf-
cmake -S . -B <debug-build> -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build <debug-build> --target test_sparc64_minimal_execution
ctest --test-dir <debug-build> -R '^SPARC64' --output-on-failure
cmake -S . -B <release-build> -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PROJECT_INCLUDE=$PWD/tests/assert_test_sources.cmake"
cmake --build <release-build> --target test_sparc64_minimal_execution
ctest --test-dir <release-build> -R '^SPARC64' --output-on-failure
~~~
