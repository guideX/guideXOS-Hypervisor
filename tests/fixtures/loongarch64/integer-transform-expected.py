"""Independent integer model for integer-transform.S. No emulator dependencies."""

MASK = (1 << 64) - 1
WORD = (1 << 32) - 1
CONSTANT = 0x0123456789ABCDEF


def signed_word(value):
    value &= WORD
    return value | (MASK ^ WORD) if value & (1 << 31) else value


def rotate(value, count, width):
    mask = (1 << width) - 1
    value &= mask
    return ((value >> count) | (value << (width - count))) & mask


def arithmetic(value, count, width):
    mask = (1 << width) - 1
    value &= mask
    signed = value - (1 << width) if value & (1 << (width - 1)) else value
    return (signed >> count) & mask


checksum = 0
for index in range(8):
    x = (CONSTANT + index) & MASK
    w = x & WORD
    terms = [
        signed_word(w << 7), signed_word(w >> 7), signed_word(arithmetic(w, 7, 32)),
        signed_word(w << 3), signed_word(w >> 5), signed_word(arithmetic(w, 7, 32)),
        (x << 7) & MASK, x >> 7, arithmetic(x, 7, 64), (x << 11) & MASK,
        x >> 13, arithmetic(x, 17, 64), signed_word(rotate(w, 7, 32)),
        rotate(x, 7, 64), signed_word(rotate(w, 9, 32)), rotate(x, 23, 64),
    ]
    mixed = 0
    for term in terms:
        mixed ^= term
    immediate = ((x & 0x800) | 0x135) ^ 0xABC
    mixed &= x
    mixed |= immediate
    mixed &= x | immediate
    mixed ^= (x | ~immediate) & MASK
    mixed &= MASK
    checksum = rotate(checksum, 7, 64) ^ mixed
    print(f"array[{index}]=0x{mixed:016x}")
checksum = rotate(checksum ^ CONSTANT, 1, 64)
print(f"checksum=0x{checksum:016x}")
