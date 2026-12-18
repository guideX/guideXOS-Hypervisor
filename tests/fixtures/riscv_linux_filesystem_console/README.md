# RISCV-33 filesystem console

PID 1 reads canonical UART lines and handles a fixed vocabulary. Linux supplies
directory records and file data from the deterministic RAM-backed initramfs.
The guest validates record bounds, reads the MOTD in eight-byte chunks through
EOF, closes descriptors, and preserves the two-child launch proof. Startup
negative controls check missing paths, directory reads, invalid descriptors,
and empty files. Overlong lines are discarded through LF.

Build with build.sh <fresh-output-dir> <qualified-child.elf> in a Linux
cross-toolchain environment. No persistent storage or shell is provided.
