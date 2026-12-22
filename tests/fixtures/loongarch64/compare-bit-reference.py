"""Compare QEMU and guideXOS traces for defined bit operations."""
import csv
import pathlib
import sys

guide, reference = map(pathlib.Path, sys.argv[1:3])


def compare_trace(name):
    def rows(path):
        with path.open() as stream:
            return list(csv.reader(stream, delimiter="\t"))
    left = rows(guide / f"guide-{name}.tsv")
    right = rows(reference / f"qemu-{name}.tsv")
    if len(left) != len(right) or left[0] != right[0]:
        raise SystemExit(f"{name}: incompatible trace")
    for index, (a, b) in enumerate(zip(left[1:], right[1:])):
        a, b = a.copy(), b.copy()
        if a != b:
            diff = [(left[0][i], x, y) for i, (x, y) in enumerate(zip(a, b)) if x != y]
            raise SystemExit(f"{name}: row {index}: {diff[:5]}")
    print(f"{name}: {len(left)-1} boundaries match")


compare_trace("probe")
for placement in ("10000", "20000"):
    compare_trace(f"{placement}-trace")
    for suffix in ("initial-state.txt", "final-state.txt", "initial-memory.bin", "final-memory.bin"):
        a = (guide / f"guide-{placement}-{suffix}").read_bytes()
        b = (reference / f"qemu-{placement}-{suffix}").read_bytes()
        if suffix.endswith(".txt"):
            a, b = a.splitlines(), b.splitlines()
        if a != b:
            raise SystemExit(f"{placement}: {suffix} differs")
        print(f"{placement}: {suffix} matches")
