# LA64 arithmetic fixture provenance

This directory now contains independent Binutils fixtures for all three accepted LA64 phases. Generated disassembly, linked ELFs, reference traces, and large memory snapshots remain in the external phase evidence directory so the repository only carries the source and small raw binaries needed by the qualification tests.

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

## LOONGARCH-3 memory-operation decoder fixture

`memory-ops.S` independently assembles 22 encodings for the eleven scalar memory operations. The fixture varies register indices, signed immediate boundaries, and zero offsets. Its final five words are negative decoder controls for indexed loads/stores, load-linked, atomic, and CSR encodings. `memory-ops.bin` is the 108-byte little-endian `.text` emitted by GNU Binutils 2.42; the disassembly is retained in the external phase-3 evidence directory.

| File | Bytes | SHA-256 |
|---|---:|---|
| `memory-ops.S` | 907 | `d41b8d6b5cad7422ade678a4700580675f8c5490d73991db47ff3dd143b7c49a` |
| `memory-ops.bin` | 108 | `d35df75883784c79d758c4bf9659124a9562cb655aac886260e0c30cd770ddab` |

## LOONGARCH-3 production memory-backed fixture

`memory-backed.S` is a 43-instruction, 172-byte LA64 program body assembled with GNU Binutils 2.42 and linked at `0x10000` in the reference harness so its local branch and call relocations are resolved. `memory-backed.bin` is the exact linked body, ending at the host-controlled boundary `0x100ac`. The production VM loads these raw bytes into ordinary guest RAM and steps them through the LA64 plugin. The separately assembled `memory-backed-qemu.S` adds initialized RAM sections and three Linux-user exit instructions after the body; QEMU/GDB stops at `0x100ac`, before those harness-only instructions.

The body stores integers 1 through 100 into an aligned guest array, loads and sums them, exercises all seven load and four store operations, and performs nested stack-based calls using `r3` as SP and `r1` as RA. The C++ and QEMU harnesses initialize the array, test-data page, and stack page independently with identical sentinel patterns.

| File | Bytes | SHA-256 |
|---|---:|---|
| `memory-backed.S` | 2,196 | `d35556fb38a51a051c9c0b9f3584133af4c558493a7df11d0793311721cd1515` |
| `memory-backed.bin` | 172 | `fe8ecbd00cc3381cdf40191ebf9f0a76be125d77fd65992f461420f4f375a2bf` |
| `memory-backed-qemu.S` | 676 | `94d472153f2bd3a874f53c266cc97c9d95d65c130b68b43862c1262d3d0ac299` |

The complete linked disassembly, ELF, QEMU single-step trace, initial/final architectural state, 12 KiB initial/final memory images, and exact comparison results are preserved under `E:\CodexArtifacts\guideXOS_Hypervisor\phase-loongarch3-a6ec007-20261213`.
