#!/usr/bin/env python3
"""Reproducibility and bounded ELF contract for RISCV-31's TTY fixture."""

import importlib.util
import json
import pathlib
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
FIXTURE = pathlib.Path(__file__).resolve().parent
BUILDER_PATH = FIXTURE / "build_serial_initramfs.py"
SPEC = importlib.util.spec_from_file_location("riscv31_tty_builder", BUILDER_PATH)
BUILDER = importlib.util.module_from_spec(SPEC)
assert SPEC is not None and SPEC.loader is not None
SPEC.loader.exec_module(BUILDER)
ACCEPTED_PATH = FIXTURE.parent / "riscv_linux_initramfs" / "build_initramfs.py"
ACCEPTED_SPEC = importlib.util.spec_from_file_location(
    "riscv31_accepted_newc_builder", ACCEPTED_PATH)
ACCEPTED = importlib.util.module_from_spec(ACCEPTED_SPEC)
assert ACCEPTED_SPEC is not None and ACCEPTED_SPEC.loader is not None
ACCEPTED_SPEC.loader.exec_module(ACCEPTED)


class TtyFixtureContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if len(sys.argv) != 4:
            raise RuntimeError("expected init.elf, initramfs.cpio, manifest")
        cls.init_path, cls.archive_path, cls.manifest_path = map(pathlib.Path, sys.argv[1:])
        cls.init = cls.init_path.read_bytes()
        cls.archive = cls.archive_path.read_bytes()
        cls.manifest = json.loads(cls.manifest_path.read_text(encoding="utf-8"))

    def test_manifest_declares_bounded_canonical_scenarios(self):
        self.assertEqual(self.manifest["phase"], "RISCV-31")
        protocol = self.manifest["serialProtocol"]
        self.assertEqual(protocol["device"], "/dev/ttyS0")
        self.assertEqual(protocol["openFlags"], "O_RDWR")
        self.assertEqual(protocol["lineBufferBytes"], 64)
        self.assertEqual(protocol["adjacentSentinelBytes"], 16)
        self.assertTrue(protocol["requiresNewline"])
        self.assertIn("partial ping without LF", protocol["scenarios"])
        self.assertIn("63 data bytes plus LF", protocol["scenarios"])

    def test_archive_contains_only_minimal_console_nodes_and_init(self):
        entries = ACCEPTED.validate_archive(self.archive)
        self.assertEqual([item["name"] for item in entries],
                         [".", "dev", "dev/console", "dev/ttyS0", "init", "TRAILER!!!"])
        self.assertEqual(entries[3]["rdevmajor"], 4)
        self.assertEqual(entries[3]["rdevminor"], 64)
        self.assertEqual(entries[4]["filesize"], len(self.init))

    def test_static_rv64_elf_exports_buffer_and_sentinel(self):
        elf = ACCEPTED.parse_elf(self.init_path)
        self.assertEqual(elf["entry"], 0x10000)
        self.assertIsNone(elf["interpreter"])
        self.assertEqual(self.init[4:6], b"\x02\x01")
        etype, machine = struct.unpack_from("<HH", self.init, 16)
        self.assertEqual((etype, machine), (2, 243))
        self.assertIn(b"riscv31_input_buffer", self.init)
        self.assertIn(b"riscv31_overflow_sentinel", self.init)
        self.assertIn(b"riscv31_read_ecall", self.init)
        self.assertIn(b"riscv31_command_ping", self.init)

    def test_builder_reproduces_archive_and_manifest(self):
        with tempfile.TemporaryDirectory(prefix="riscv31-tty-fixture-") as tmp:
            root = pathlib.Path(tmp)
            archive = root / "initramfs.cpio"
            manifest = root / "manifest.json"
            BUILDER.build(self.init_path, archive, manifest)
            self.assertEqual(archive.read_bytes(), self.archive)
            self.assertEqual(json.loads(manifest.read_text(encoding="utf-8")),
                             self.manifest)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]], verbosity=2)
