# RISCV-31 authentic Linux TTY robustness fixture

This independent static RV64 `/init` keeps Linux v6.12's default canonical
N_TTY mode and a 64-byte userspace read buffer. Its 16-byte zero sentinel is
placed directly after the input buffer in the same writable segment. The
bounded integration exercises a partial `ping`, an empty line, a 64-byte
exact-fit line, an overlong `ping`-prefixed line, recovery with a valid `ping`,
and the final `quit` acknowledgement. An unterminated 64-byte prefix is
discarded by the fixture's newline check; the remaining canonical suffix is
then rejected as an unknown command. PID 1 remains alive after `quit`.

Build into the RISCV-31 artifact inputs directory with the pinned RISC-V
cross tools and `dtc` available:

```sh
tests/fixtures/riscv_linux_tty_robustness/build.sh \
  /path/to/phase-riscv31-artifacts/inputs \
  tests/fixtures/riscv_linux_image/platform.dts
```

The builder reuses the accepted deterministic newc implementation and the
same `/dev/ttyS0`, UART, PLIC, ACLINT, RAM, FDT, and boot-argument contract.
