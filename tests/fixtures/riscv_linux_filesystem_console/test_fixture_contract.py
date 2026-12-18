#!/usr/bin/env python3
"""Validate and rebuild the fixture without booting Linux."""
import hashlib
import json
import pathlib
import sys

sys.dont_write_bytecode = True
from build_filesystem_console import build, validate


def main():
    source, temporary = map(pathlib.Path, sys.argv[1:3])
    archive = (source / "initramfs.cpio").read_bytes()
    manifest = json.loads((source / "initramfs-manifest.json").read_text(encoding="utf-8"))
    entries = validate(archive)
    assert manifest["phase"] == "RISCV-33"
    assert manifest["entries"] == entries
    assert manifest["archiveSha256"] == hashlib.sha256(archive).hexdigest()
    motd = next(entry for entry in entries if entry["name"] == "etc/motd")
    assert motd["filesize"] > 0
    assert motd["sha256"] == manifest["sources"]["motd"]
    assert next(entry for entry in entries if entry["name"] == "etc/empty")["filesize"] == 0
    temporary.mkdir(parents=True, exist_ok=True)
    rebuilt = temporary / "initramfs.cpio"
    rebuilt_manifest = temporary / "initramfs-manifest.json"
    build(source / "init.elf", source / "child.elf", rebuilt, rebuilt_manifest)
    assert rebuilt.read_bytes() == archive
    assert rebuilt_manifest.read_bytes() == (source / "initramfs-manifest.json").read_bytes()
    for malformed in (archive[:-1], b"bad" + archive[3:], archive + b"x"):
        try:
            validate(malformed)
        except ValueError:
            continue
        raise AssertionError("malformed archive accepted")
    print("RISCV-33 deterministic fixture contract passed")


if __name__ == "__main__":
    main()
