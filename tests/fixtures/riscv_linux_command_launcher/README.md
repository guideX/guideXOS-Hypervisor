# RISCV-32 authentic Linux command launcher

This bounded two-ELF fixture uses the pinned Linux v6.12 canonical TTY path.
PID 1 waits in a real `/dev/ttyS0` read, parses only newline-terminated `ping`,
`run`, `unknown`, and `quit` inputs, and launches the already qualified
RISCV-29 `/bin/child` image for each valid `run`. The reused child ELF accepts
distinct child PIDs, writes its own proof marker through Linux, and exits 42.

The deterministic archive and generated outputs belong under the RISCV-32
artifact root. Build with `build.sh <output-dir> <qualified-child.elf>` from
the repository root or pass the absolute paths.

The fixture does not provide a shell. A read chunk without LF is discarded;
the parser requires the exact command length and bytes before selecting a
command branch.
