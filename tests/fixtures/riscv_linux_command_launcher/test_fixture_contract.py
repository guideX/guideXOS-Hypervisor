#!/usr/bin/env python3
"""Lightweight deterministic archive and command-fixture contract checks."""

import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

sys.dont_write_bytecode = True

FIXTURE = pathlib.Path(__file__).resolve().parent
BUILDER_PATH = FIXTURE / "build_command_launcher.py"
SPEC = importlib.util.spec_from_file_location("riscv32_fixture_builder", BUILDER_PATH)
BUILDER = importlib.util.module_from_spec(SPEC)
assert SPEC is not None and SPEC.loader is not None
SPEC.loader.exec_module(BUILDER)


def load_r28_builder():
    path = FIXTURE.parent / "riscv_linux_execve" / "build_execve_initramfs.py"
    spec = importlib.util.spec_from_file_location("riscv28_contract_builder", path)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load accepted ELF/newc validator")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


R28 = load_r28_builder()
EXPECTED_CHILD_SHA256 = "035b5c35bf26ff9d7aa2702f12dc8bf18b7e15516ca19a6352a5568f4886b25f"


def newc_name_offset(archive: bytes, expected_name: str) -> int:
    offset = 0
    while archive[offset:offset + 6] == b"070701":
        header = archive[offset:offset + 110]
        file_size = int(header[54:62], 16)
        name_size = int(header[94:102], 16)
        name_offset = offset + 110
        name_end = name_offset + name_size
        name = archive[name_offset:name_end - 1].decode("utf-8")
        if name == expected_name:
            return name_offset
        data_start = (name_end + 3) & ~3
        offset = data_start + ((file_size + 3) & ~3)
    return -1


class CommandLauncherFixtureContract:
    def __init__(self):
        if len(sys.argv) != 6:
            raise RuntimeError("expected INIT.ELF CHILD.ELF CPIO MANIFEST TEMP_DIR")
        self.init_path = pathlib.Path(sys.argv[1])
        self.child_path = pathlib.Path(sys.argv[2])
        self.archive_path = pathlib.Path(sys.argv[3])
        self.manifest_path = pathlib.Path(sys.argv[4])
        self.temp_dir = pathlib.Path(sys.argv[5])
        self.init = self.init_path.read_bytes()
        self.child = self.child_path.read_bytes()
        self.archive = self.archive_path.read_bytes()
        self.manifest = json.loads(self.manifest_path.read_text(encoding="utf-8"))

    def test_archive_and_executables_are_static_and_distinct(self):
        parent = R28.parse_elf(self.init_path, 0x10000)
        child = R28.parse_elf(self.child_path, 0x20000)
        entries = R28.parse_archive(self.archive)
        self.assert_contract(parent["sha256"] != child["sha256"],
                             "parent and child are distinct ELF files")
        self.assert_contract(entries[5]["data"] == self.init and
                             entries[6]["data"] == self.child,
                             "newc embeds the exact separately built ELF bytes")
        self.assert_contract(self.manifest["phase"] == "RISCV-32" and
                             self.manifest["archiveSha256"] == hashlib.sha256(self.archive).hexdigest(),
                             "fixture manifest matches the deterministic archive")

    def test_reuses_the_qualified_repeatable_child_elf(self):
        child = R28.parse_elf(self.child_path, 0x20000)
        self.assert_contract(child["sha256"] == EXPECTED_CHILD_SHA256 and
                             self.manifest["childElfSha256"] == EXPECTED_CHILD_SHA256,
                             "unchanged RISCV-29 child ELF hash is preserved")
        proof = self.manifest["processProof"]
        self.assert_contract(proof["childExitCode"] == 42 and
                             proof["waitStatus"] == 10752 and
                             proof["repeatedRunCount"] == 2,
                             "fixture declares two authentic exit-42 launches")

    def test_archive_rebuild_is_byte_identical(self):
        self.temp_dir.mkdir(parents=True, exist_ok=True)
        init_copy = self.temp_dir / "init.elf"
        child_copy = self.temp_dir / "child.elf"
        archive_copy = self.temp_dir / "initramfs.cpio"
        manifest_copy = self.temp_dir / "initramfs-manifest.json"
        init_copy.write_bytes(self.init)
        child_copy.write_bytes(self.child)
        # Rebuild through the RISCV-32 wrapper so its command/process contract
        # metadata is included alongside the accepted deterministic newc data.
        BUILDER.build(init_copy, child_copy, archive_copy, manifest_copy)
        self.assert_contract(archive_copy.read_bytes() == self.archive,
                             "CPIO rebuild is byte-identical")
        self.assert_contract(manifest_copy.read_bytes() == self.manifest_path.read_bytes(),
                             "manifest rebuild is byte-identical")

    def test_malformed_or_missing_child_is_rejected(self):
        child_record = bytearray(self.archive)
        marker = b"bin/child\0"
        name_offset = newc_name_offset(self.archive, "bin/child")
        self.assert_contract(name_offset >= 0, "child path exists in archive")
        if name_offset >= 0:
            child_record[name_offset:name_offset + len(marker)] = b"bin/chilD\0"
            rejected = False
            try:
                R28.parse_archive(bytes(child_record))
            except ValueError:
                rejected = True
            self.assert_contract(rejected,
                                 "RISCV-32 fixture contract rejects a missing child pathname")
        malformed_child = bytearray(self.child)
        struct.pack_into("<H", malformed_child, 18, 0x3E)
        self.temp_dir.mkdir(parents=True, exist_ok=True)
        candidate = self.temp_dir / "malformed-child.elf"
        candidate.write_bytes(malformed_child)
        rejected = False
        try:
            R28.parse_elf(candidate, 0x20000)
        except ValueError:
            rejected = True
        self.assert_contract(rejected, "malformed child ELF machine type is rejected")

    @staticmethod
    def assert_contract(condition, message):
        if not condition:
            raise AssertionError(message)


def main():
    suite = CommandLauncherFixtureContract()
    tests = [suite.test_archive_and_executables_are_static_and_distinct,
             suite.test_reuses_the_qualified_repeatable_child_elf,
             suite.test_archive_rebuild_is_byte_identical,
             suite.test_malformed_or_missing_child_is_rejected]
    failures = 0
    for test in tests:
        try:
            test()
            print(f"[PASS] {test.__name__}")
        except Exception as error:
            failures += 1
            print(f"[FAIL] {test.__name__}: {error}", file=sys.stderr)
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
