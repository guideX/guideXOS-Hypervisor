"""Independent bit-by-bit model of bit-workload.S."""


def count(value, width, leading, wanted):
    positions = range(width - 1, -1, -1) if leading else range(width)
    result = 0
    for position in positions:
        if ((value >> position) & 1) != wanted:
            break
        result += 1
    return result


def pick(value, high, low):
    return sum(((value >> bit) & 1) << (bit - low) for bit in range(low, high + 1))


def insert(destination, source, high, low):
    for bit in range(low, high + 1):
        destination = (destination & ~(1 << bit)) | (((source >> (bit - low)) & 1) << bit)
    return destination


bitmap, packed, checksum = 0x52, 0, 0
for _ in range(4):
    for width in (32, 64):
        for leading in (True, False):
            for wanted in (1, 0):
                checksum += count(bitmap, width, leading, wanted)
    trailing = count(bitmap, 64, False, 0)
    packed = insert(packed, pick(bitmap, 7, 4), 7, 4)
    checksum += pick(packed, 7, 4)
    packed = insert(packed, trailing, 3, 0)
    packed = insert(packed, packed, 15, 8)
    checksum += packed
    bitmap >>= 1

print(f"checksum={checksum:x} packed={packed:x}")
