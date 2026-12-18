"""Compare production traces and memory with QEMU's independently recorded state."""
import csv
import hashlib
import pathlib
import sys

guide, reference = map(pathlib.Path, sys.argv[1:3])


def compare_trace(name):
    a = list(csv.reader((guide / f"guide-{name}.tsv").open(), delimiter="\t"))
    b = list(csv.reader((reference / f"qemu-{name}.tsv").open(), delimiter="\t"))
    if len(a) != len(b):
        raise SystemExit(f"{name}: row count {len(a)} versus {len(b)}")
    for index, (left, right) in enumerate(zip(a, b)):
        if left != right:
            differences = [(a[0][i], x, y) for i, (x, y) in enumerate(zip(left, right)) if x != y]
            raise SystemExit(f"{name}: row {index}: {differences[:5]}")
    print(f"{name}: {len(a)-1} matching instruction boundaries")


def compare_file(placement, suffix):
    a = (guide / f"guide-{placement}-{suffix}").read_bytes()
    b = (reference / f"qemu-{placement}-{suffix}").read_bytes()
    # Normalize line endings for state text generated on different hosts.
    if suffix.endswith(".txt"):
        a, b = a.splitlines(), b.splitlines()
    if a != b:
        raise SystemExit(f"{placement}: {suffix} differs")
    digest = hashlib.sha256(b"\n".join(a) if isinstance(a, list) else a).hexdigest()
    print(f"{placement} {suffix}: SHA-256 {digest}")


compare_trace("probe")
for placement in ("10000", "20000"):
    compare_trace(f"{placement}-trace")
    for suffix in ("initial-state.txt", "final-state.txt", "initial-memory.bin", "final-memory.bin"):
        compare_file(placement, suffix)
