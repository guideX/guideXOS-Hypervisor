# LA64 arithmetic fixture provenance

`arithmetic.S` contains 15 instructions, all from the LOONGARCH-1 supported set. `arithmetic.bin` is the raw 60-byte little-endian `.text` section produced independently with GNU Binutils for LoongArch; it is the program loaded by the production VM qualification test.

Assembly command, run in the isolated Ubuntu 24.04 WSL reference-tool environment:

```sh
loongarch64-linux-gnu-as -mabi=lp64d -o arithmetic.o arithmetic.S
loongarch64-linux-gnu-objcopy -O binary arithmetic.o arithmetic.bin
```

The assembler was GNU Binutils 2.42, Ubuntu package `binutils-loongarch64-linux-gnu` version `2.42-4ubuntu2.11`, downloaded from the Ubuntu Noble Updates archive and extracted without package installation. The downloaded `.deb` SHA-256 is `938e1caae40f202dbc6bd984a9a0e600e0d95d0a6f379b87f5618291e134ae65`.

| File | Bytes | SHA-256 |
|---|---:|---|
| `arithmetic.S` | 538 | `0032742a42d467385779857a614c2a3477122fe21e6dd4d2904f762d56619f69` |
| `arithmetic.bin` | 60 | `d88249bffe0d9cd913c80d39a0633378de39a807778f5d712321b12165b46ce8` |

The assembly was also disassembled with `loongarch64-linux-gnu-objdump` from the same pinned package. The separate `qemu-reference.S` includes this exact sequence, then has a host-debug stop symbol and Linux exit syscall after the sequence. The post-sequence exit code is not part of the supported guest program. QEMU/GDB package hashes, the ELF hash, captured registers, and logs are in the external LOONGARCH-1 evidence directory named in `docs/loongarch/phase-loongarch-1-report.md`.
