"""Verify the curated PPC64 Phase 57 evidence and reference outputs."""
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
                        "docs/ppc64/phase57-evidence")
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
    if not all(row["match"] and row["debug_sha256"] == row["release_sha256"]
               for row in comparison.values()):
        raise SystemExit("Debug and Release differ")
    with gzip.open(root / "continued-trace.txt.gz", "rb") as stream:
        if digest(stream) != comparison["continued-trace.txt"]["debug_sha256"]:
            raise SystemExit("Trace mismatch")
    if (root / "reference-actual.bin").read_bytes() != (root / "reference-expected.bin").read_bytes():
        raise SystemExit("QEMU output mismatch")
    print(f"Verified {len(lines)} files, trace and QEMU output")


if __name__ == "__main__":
    main()
