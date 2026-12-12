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

Run both fixtures from a configured build directory with:

```powershell
ctest --test-dir <build-dir> --output-on-failure -R 'SPARC64MinimalExecution|SPARC64TrapEntry'
```

The fixture is manually encoded because no SPARC cross-assembler is part of the
qualified toolchain. Capstone 6.0.0 SPARC V9 big-endian mode independently
decoded the words. Capstone uses the historical `unimp` mnemonic alias for the
V9 `ILLTRAP` encoding (`op=00`, `op2=000`); V9 specifies it as an
`illegal_instruction` trap (`TT=0x10`).
