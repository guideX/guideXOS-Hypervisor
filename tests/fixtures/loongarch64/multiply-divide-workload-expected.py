"""Independent integer model of the freestanding workload."""
checksum = 0
for i in range(-4, 4):
    product = 3 * i
    quotient = abs(product) // 5 * (-1 if product < 0 else 1)
    remainder = product - quotient * 5
    unsigned_q, unsigned_r = divmod(100 + i, 7)
    checksum = (3 * checksum + quotient + remainder + unsigned_q + unsigned_r) % (1 << 64)
    if i >= 0:
        checksum = (checksum + product) % (1 << 64)
print(f"checksum={checksum:x}")
