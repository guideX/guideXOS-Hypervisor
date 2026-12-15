# SPARC V9 qualification fixtures

`phase1_integer.s` / `phase1_integer.bin` qualify the original integer subset.
The binary is 64 bytes with SHA-256
`BF742CAAFF32802CE2021463A1AADF2B37EA6BFAB60511B25944E2DF3FFBE16B`.

`phase1r1_nested_traps.s` / `phase1r1_nested_traps.bin` qualify synchronous
`ILLTRAP` entry, ordinary nested traps, actual handler instructions, and the
UltraSPARC-IIi TL4-to-TL5 RED-state vector. The binary is 16,904 bytes with
SHA-256 `6B45FCE2D107DE0607B9DC64694CA38B98270DD44006190087F1619E74053B0F`.
Its independently checked SPARC V9 big-endian disassembly is in
`phase1r1_nested_traps.disassembly.txt`.

`phase2_jmpl_forward.s` / `phase2_jmpl_forward.bin` qualify a register-form
JMPL with a link-reading delay slot and a detectable skipped instruction. The
binary is 16 bytes with SHA-256
`D84F846E0C9465EE17EA3439DE6081350217DE85FD50C3011E31BF2233F83584`.
`phase2_jmpl_leaf_call.s` / `phase2_jmpl_leaf_call.bin` qualify the `%o7` link
and a leaf return through `%o7 + 8`, including both delay slots. The binary is
28 bytes with SHA-256
`599EE6E43D4DF194ED7AAE14D8DEA23BC4F6E072640C223E9582775C5D3F105E`.
Capstone 6.0.0 SPARC V9 big-endian disassembly of both binaries is in
`phase2_jmpl.disassembly.txt`.
Actual `VirtualMachine::step()` execution traces for the forward transfer,
leaf call/return, DCTI couple, signed/register operand paths, alignment trap
matrix, nested handler, RED entry, and serialization continuations are retained
in `phase2_jmpl.execution-traces.txt`.

Run both fixtures from a configured build directory with:

```powershell
ctest --test-dir <build-dir> --output-on-failure -R 'SPARC64MinimalExecution|SPARC64TrapEntry'
```

Run the JMPL and alignment qualification with:

```powershell
ctest --test-dir <build-dir> --output-on-failure -R 'SPARC64JMPLAndAlignment'
```

The fixture is manually encoded because no SPARC cross-assembler is part of the
qualified toolchain. Capstone 6.0.0 SPARC V9 big-endian mode independently
decoded the words. Capstone uses the historical `unimp` mnemonic alias for the
V9 `ILLTRAP` encoding (`op=00`, `op2=000`); V9 specifies it as an
`illegal_instruction` trap (`TT=0x10`).

The Phase 2 binaries were manually encoded after checking the V9 Format 3
fields. The independent disassembly is retained alongside them. No SPARC
cross-assembler, SPARC objdump, or QEMU SPARC system emulator was available in
the checked tool paths for this qualification.

Phase 3 privileged-state and trap-return fixtures are in
`phase3_trap_return.s`; `generate_phase3_fixtures.py` reproducibly emits the
nine big-endian guest images. `phase3_trap_return.sha256.txt` records their
SHA-256 hashes. Actual two-VM `VirtualMachine::step()` trace output is retained
in `phase3_trap_return.execution-traces.txt`.

`disassemble_phase3_fixtures.py` generated
`phase3_trap_return.disassembly.txt` with Capstone Python package 5.0.9 in
SPARC V9 big-endian mode. Capstone decodes the integer, JMPL and ILLTRAP words
but does not emit RDPR, WRPR, DONE or RETRY; those words are printed by the
script's Format 3 field decoder after checking the instruction definitions in
SPARC V9 sections A.11, A.43 and A.62. The output includes each raw instruction
word so the privileged encodings can be independently checked. This field
decoder is artifact tooling only; the production plugin decodes and executes
the same instruction words through the normal VM path.
