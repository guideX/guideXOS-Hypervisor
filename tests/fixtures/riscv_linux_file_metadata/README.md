# RISCV-35 metadata and rename fixture

The first launcher run creates two files under /etc on the live RAM-backed
initramfs. The freestanding RV64 workload checks fstat and newfstatat,
overwrites two bytes, extends the file, and checks the contents. It uses
renameat2 with flags zero for both a move and a replacement. The open replaced
file retains its data and has zero links. A NOREPLACE attempt and missing
paths exercise error handling.

Two pipes coordinate the independently opened child descriptor with the
parent's renames. The child then follows the established exec and exit path.
The parent checks wait4 status, removes the file, writes the success marker
to UART, and continues the launcher. The pipes transfer one byte each. The
integration's retirement and step limits bound the run.

rv64_stat.h follows Linux's RV64 asm-generic stat layout. Compile
abi_contract.c against the pinned Linux include/uapi directory with the
RV64 cross compiler to check field offsets, size, and syscall numbers.
The kernel's scripts/syscall.tbl identifies renameat2 as a common syscall.
The legacy renameat number is architecture-specific and is unused here.

Build with build.sh using a qualified child ELF as the second argument.
The accepted FDT compatible string remains unchanged. The fixture does not
establish persistent storage or power-loss durability.
