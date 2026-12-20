"""Verify the curated PPC64 Phase 56 evidence manifest and reference outputs."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path


def digest(stream):
    h = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        h.update(block)
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", type=Path, default=Path(__file__).resolve().parents[1] /
                        "docs/ppc64/phase56-evidence")
    root = parser.parse_args().directory.resolve()
    lines = (root / "artifact-manifest.sha256").read_text(encoding="ascii").splitlines()
    for line in lines:
        expected, name = line.split("  ", 1)
        path = (root / name).resolve()
        if not path.is_relative_to(root):
            raise SystemExit(f"Invalid path {name}")
        with path.open("rb") as stream:
            if digest(stream) != expected:
                raise SystemExit(f"Hash mismatch {name}")
    comparison = json.loads((root / "debug-release-comparison.json").read_text())
    with gzip.open(root / "continued-trace.txt.gz", "rb") as trace:
        if digest(trace) != comparison["continued-trace.txt"]["debug_sha256"]:
            raise SystemExit("Uncompressed trace mismatch")
    if (root / "qemu-actual.bin").read_bytes() != (root / "qemu-expected.bin").read_bytes():
        raise SystemExit("QEMU output mismatch")
    print(f"Verified {len(lines)} files, trace and QEMU output")


if __name__ == "__main__":
    main()
