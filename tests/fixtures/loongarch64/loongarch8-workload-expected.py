"""Independent byte-array model for loongarch8-workload.S."""


def sign_extend(value, width):
    sign = 1 << (width - 1)
    mask = (1 << width) - 1
    value &= mask
    return value - (1 << width) if value & sign else value


def bytepick(rj, rk, width, selector):
    count = width // 8
    mask = (1 << width) - 1
    rj &= mask
    rk &= mask
    joined = list(rk.to_bytes(count, "big")) + list(rj.to_bytes(count, "big"))
    picked = joined[selector:selector + count]
    result = int.from_bytes(bytes(picked), "big")
    return sign_extend(result, 32) if width == 32 else result


data = bytes((0x80, 0x80, 0x00, 0x80, 0x7f, 0xff, 0x01, 0x55))
loaded = int.from_bytes(data, "little")
extended_byte = sign_extend(loaded, 8)
extended_half = sign_extend(loaded, 16)
picked_word = bytepick(loaded, extended_half, 32, 3)
picked_double = bytepick(loaded, extended_half, 64, 7)
checksum = ((extended_byte + extended_half) & ((1 << 64) - 1)) ^ picked_word
checksum = (checksum + picked_double) & ((1 << 64) - 1)
mask64 = (1 << 64) - 1
print(f"ext.w.b=0x{extended_byte & mask64:016x}")
print(f"ext.w.h=0x{extended_half & mask64:016x}")
print(f"bytepick.w=0x{picked_word & mask64:016x}")
print(f"bytepick.d=0x{picked_double & mask64:016x}")
print(f"checksum=0x{checksum:016x}")
