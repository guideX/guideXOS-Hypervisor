#!/usr/bin/env python3
"""Reproducibly emit the manually field-encoded SPARC V9 Phase 3 images."""

from pathlib import Path
import struct


ROOT = Path(__file__).resolve().parent


def fmt3(op3: int, rd: int, rs1: int, immediate: bool = False, operand: int = 0) -> int:
    return (
        (2 << 30)
        | ((rd & 31) << 25)
        | ((op3 & 63) << 19)
        | ((rs1 & 31) << 14)
        | ((1 << 13) if immediate else 0)
        | ((operand & 0x1FFF) if immediate else (operand & 31))
    )


def add(rd: int, rs1: int, operand: int, immediate: bool = True) -> int:
    return fmt3(0x00, rd, rs1, immediate, operand)


def jmpl(rd: int, rs1: int, rs2: int) -> int:
    return fmt3(0x38, rd, rs1, False, rs2)


def rdpr(rd: int, selector: int, reserved: int = 0) -> int:
    return ((2 << 30) | ((rd & 31) << 25) | (0x2A << 19)
            | ((selector & 31) << 14) | (reserved & 0x3FFF))


def wrpr(selector: int, rs1: int, operand: int, immediate: bool = False) -> int:
    return fmt3(0x32, selector, rs1, immediate, operand)


def trap_return(function: int) -> int:
    return (2 << 30) | ((function & 31) << 25) | (0x3E << 19)


def illtrap(tag: int) -> int:
    return tag & 0x3FFFFF


IMAGES: dict[str, dict[int, int]] = {
    "phase3_done": {
        0x000: illtrap(1),
        0x004: add(1, 0, 0x11),
        0x008: add(2, 1, 1),
        0x200: rdpr(10, 0),
        0x204: rdpr(11, 1),
        0x208: rdpr(12, 2),
        0x20C: rdpr(13, 3),
        0x210: rdpr(14, 7),
        0x214: trap_return(0),
        0x218: add(15, 0, 0x77),
    },
    "phase3_delay_done": {
        0x000: jmpl(8, 1, 0),
        0x004: illtrap(2),
        0x020: add(5, 5, 1),
        0x200: trap_return(0),
        0x204: add(6, 6, 1),
    },
    "phase3_delay_retry": {
        0x000: jmpl(8, 1, 0),
        0x004: illtrap(7),
        0x020: add(5, 5, 1),
        0x200: trap_return(1),
        0x204: add(6, 6, 1),
    },
    "phase3_retry_repair": {
        0x000: jmpl(8, 16, 0),
        0x004: add(17, 17, 1),
        0x304: add(18, 18, 1),
        0x680: add(16, 16, 3),
        0x684: trap_return(1),
        0x688: add(6, 6, 1),
    },
    "phase3_retry_repeat": {
        0x000: jmpl(8, 16, 0),
        0x004: add(17, 17, 1),
        0x304: add(18, 18, 1),
        0x680: trap_return(1),
        0x684: add(19, 19, 1),
    },
    "phase3_modify_context": {
        0x000: illtrap(3),
        0x004: add(30, 30, 1),
        0x020: add(17, 16, 1),
        0x024: add(5, 0, 1),
        0x200: rdpr(1, 0),
        0x204: wrpr(0, 0, 0x303, True),
        0x208: rdpr(4, 0),
        0x20C: wrpr(1, 2, 3),
        0x210: rdpr(7, 1),
        0x214: wrpr(2, 5, 6),
        0x218: rdpr(8, 2),
        0x21C: trap_return(0),
        0x220: add(20, 0, 0x66),
    },
    "phase3_nested_done": {
        0x000: illtrap(4),
        0x004: add(1, 1, 1),
        0x200: add(16, 16, 1),
        0x204: illtrap(5),
        0x208: add(17, 17, 1),
        0x20C: trap_return(0),
        0x210: add(15, 15, 1),
        0x4200: add(18, 18, 1),
        0x4204: trap_return(0),
        0x4208: add(19, 19, 1),
    },
    "phase3_nested_retry": {
        0x000: illtrap(8),
        0x004: add(1, 1, 1),
        0x200: jmpl(8, 16, 0),
        0x204: add(17, 17, 1),
        0x304: add(18, 18, 1),
        0x308: trap_return(0),
        0x30C: add(15, 15, 1),
        0x4680: add(16, 16, 3),
        0x4684: trap_return(1),
        0x4688: add(19, 19, 1),
    },
    "phase3_state_restore": {
        0x000: illtrap(6),
        0x004: add(5, 0, 0x55),
        0x008: add(17, 16, 1),
        0x200: trap_return(0),
    },
}


def main() -> None:
    for name, words in IMAGES.items():
        image = bytearray((max(words) + 4))
        for address, word in words.items():
            struct.pack_into(">I", image, address, word)
        path = ROOT / f"{name}.bin"
        path.write_bytes(image)
        print(f"{path.name}: {len(image)} bytes")


if __name__ == "__main__":
    main()
