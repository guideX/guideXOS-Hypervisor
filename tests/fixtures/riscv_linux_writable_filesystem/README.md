# RISCV-34 writable filesystem fixture

PID 1 retains the bounded RISCV-33 UART command launcher. On the first
`run`, it creates a local file with exclusive creation, checks exact writes,
seeks and reads, overwrites four bytes, reopens, checks EOF and error returns,
verifies the unchanged contents, and removes the file. It creates a second
file before cloning. The child independently opens and verifies that file,
overwrites four bytes, closes it, and follows the existing exec and exit path.
After wait4, PID 1 reopens and verifies the child's bytes, unlinks the file,
checks ENOENT, and writes the RISCV-34 success marker to UART0. PID 1 continues
the launcher and remains alive after quit.

Paths, payloads, offsets and syscall counts are fixed. The filesystem is the
live RAM-backed initramfs. This fixture provides no power-loss durability
claim.

Build with `bash build.sh <fresh-output-dir> <qualified-child.elf>` using the
RISC-V Linux GNU cross toolchain, Python 3 and dtc. The unchanged qualified child
is supplied by the RISCV-33 inputs. The archive contract can be checked with
`python3 -B test_fixture_contract.py <output-dir> <fresh-temporary-dir>`.
The authentic integration and syscall evidence checks run through
`RiscVLinuxWritableFilesystemTests` in the current CMake build directory.
