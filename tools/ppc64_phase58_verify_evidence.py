"""Verify the curated PPC64 Phase 58 evidence manifest and replay match."""
from __future__ import annotations

import argparse
import gzip
import hashlib
import json
from pathlib import Path


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def sha256_stream(stream) -> str:
    digest = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        digest.update(block)
    return digest.hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--directory",
        type=Path,
        default=Path(__file__).resolve().parents[1] /
        "docs/ppc64/phase58-evidence",
    )
    root = parser.parse_args().directory.resolve()
    lines = (root / "artifact-manifest.sha256").read_text(
        encoding="ascii").splitlines()
    for line in lines:
        expected, name = line.split("  ", 1)
        path = (root / name).resolve()
        if not path.is_relative_to(root):
            raise SystemExit(f"Invalid manifest path: {name}")
        if sha256_file(path) != expected:
            raise SystemExit(f"Hash mismatch: {name}")

    comparison = json.loads(
        (root / "debug-release-comparison.json").read_text(encoding="utf-8"))
    mismatches = [name for name, item in comparison.items()
                  if not item["match"] or
                  item["debug_sha256"] != item["release_sha256"]]
    if mismatches:
        raise SystemExit("Debug/Release evidence mismatch: " +
                         ", ".join(mismatches))

    trace = root / "continued-trace.txt.gz"
    with gzip.open(trace, "rb") as stream:
        trace_hash = sha256_stream(stream)
    if trace_hash != comparison["continued-trace.txt"]["debug_sha256"]:
        raise SystemExit("Compressed trace does not match replay comparison")

    state = (root / "mulli-authentic-state.txt").read_text(encoding="utf-8")
    required = ("word=0x1e7e0003", "disassembly=mulli r19,r30,3",
                "retired_before=2866794", "retired_after=2866795",
                "run2.final.gpr19=0x0000000000000030",
                "run1.interrupt.before.version=1",
                "run1.interrupt.after.delivery_count=0",
                "run2.interrupt.final.delivery_count=0")
    if any(text not in state for text in required):
        raise SystemExit("Authentic MULLI state record is incomplete")
    print(f"Verified {len(lines)} files, Debug/Release evidence and trace")


if __name__ == "__main__":
    main()
