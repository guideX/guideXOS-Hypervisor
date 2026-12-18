"""Independent arithmetic model for the comparison workload."""

MASK = (1 << 64) - 1
values = []
checksum = 0
for index in range(-1, 9):
    if index < 0 or index >= 8:
        continue
    scaled_word = ((index - 4) * 2) & 0xffffffff
    signed_word = scaled_word - (1 << 32) if scaled_word & (1 << 31) else scaled_word
    magnitude = abs(signed_word)
    values.append(magnitude)
    checksum = (3 * checksum + magnitude) & MASK

print("array =", values)
print("sum =", sum(values))
print("checksum =", hex(checksum))
