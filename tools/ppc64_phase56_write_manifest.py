"""Write a SHA-256 manifest for a Phase 56 evidence directory."""
import argparse
import hashlib
from pathlib import Path


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", type=Path, default=Path(__file__).resolve().parents[1] /
                        "docs/ppc64/phase56-evidence")
    parser.add_argument("--exclude", action="append", default=[])
    args = parser.parse_args()
    root = args.directory.resolve()
    manifest = root / "artifact-manifest.sha256"
    excluded = set(args.exclude)
    entries = []
    for path in sorted(root.rglob("*"), key=lambda p: p.relative_to(root).as_posix()):
        rel = path.relative_to(root)
        if not path.is_file() or path == manifest or rel.parts[0] in excluded:
            continue
        h = hashlib.sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                h.update(block)
        entries.append(f"{h.hexdigest()}  {rel.as_posix()}\n")
    manifest.write_bytes("".join(entries).encode("ascii"))
    print(f"{len(entries)} entries; SHA-256 {hashlib.sha256(manifest.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    main()
