#!/usr/bin/env python3
"""Build and validate the deterministic RISCV-35 initramfs."""
import hashlib
import importlib.util
import json
import pathlib
import sys
sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location(
    "newc_helpers", HERE.parent / "riscv_linux_execve" / "build_execve_initramfs.py")
HELPERS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(HELPERS)
CHILD_HASH = "035b5c35bf26ff9d7aa2702f12dc8bf18b7e15516ca19a6352a5568f4886b25f"
def digest(data):
    return hashlib.sha256(data).hexdigest()
def build(init, child, archive, manifest):
    parent_info = HELPERS.parse_elf(init, 0x10000)
    child_info = HELPERS.parse_elf(child, 0x20000)
    if child_info["sha256"] != CHILD_HASH:
        raise ValueError("qualified child ELF differs")
    specs = [
        (".", 0o040755, 2, b"", 0, 0),
        ("bin", 0o040755, 2, b"", 0, 0),
        ("dev", 0o040755, 2, b"", 0, 0),
        ("dev/console", 0o020600, 1, b"", 5, 1),
        ("dev/ttyS0", 0o020600, 1, b"", 4, 64),
        ("etc", 0o040755, 2, b"", 0, 0),
        ("init", 0o100755, 1, init.read_bytes(), 0, 0),
        ("bin/child", 0o100755, 1, child.read_bytes(), 0, 0),
        ("etc/motd", 0o100644, 1, (HERE/"motd").read_bytes(), 0, 0),
        ("etc/empty", 0o100644, 1, (HERE/"empty").read_bytes(), 0, 0),
        ("TRAILER!!!", 0, 1, b"", 0, 0),
    ]
    data = b"".join(HELPERS.encode_entry(name, i, mode, links, content, maj, minor)
                    for i, (name, mode, links, content, maj, minor) in enumerate(specs, 1))
    entries = validate(data)
    archive.write_bytes(data)
    document = {
        "schemaVersion": 1, "phase": "RISCV-35", "format": "uncompressed newc (070701)",
        "archiveSha256": digest(data), "archiveBytes": len(data), "fixedMtime": 0,
        "entries": entries, "parentElf": parent_info, "childElf": child_info,
        "parentElfSha256": parent_info["sha256"], "childElfSha256": child_info["sha256"],
        "sources": {name: digest((HERE/name).read_bytes())
                    for name in ("init.S", "init.ld", "workload.c", "rv64_stat.h", "motd", "empty")},
        "processProof": {"execvePath": "/bin/child", "waitStatus": 10752,
                         "childExitCode": 42, "cloneFlags": 17},
        "commands": ["help", "ls /bin", "cat /etc/motd", "run", "quit"],
        "readChunkBytes": 8, "directoryBufferBytes": 256,
    }
    manifest.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8", newline="\n")
    for name, info in (("parent-elf.json", parent_info), ("child-elf.json", child_info)):
        manifest.with_name(name).write_text(json.dumps(info, indent=2) + "\n",
                                            encoding="utf-8", newline="\n")
def validate(data):
    entries, offset = [], 0
    expected = [".", "bin", "dev", "dev/console", "dev/ttyS0", "etc",
                "init", "bin/child", "etc/motd", "etc/empty", "TRAILER!!!"]
    modes = [0o040755]*3 + [0o020600]*2 + [0o040755, 0o100755, 0o100755,
                                           0o100644, 0o100644, 0]
    while offset < len(data):
        if len(data)-offset < 110 or data[offset:offset+6] != b"070701":
            raise ValueError("invalid newc header")
        fields = [int(data[offset+6+8*i:offset+14+8*i],16) for i in range(13)]
        ino, mode, uid, gid, links, mtime, size, maj, minor, rmaj, rmin, namesize, check = fields
        start = offset+110
        end = start+namesize
        if namesize < 2 or end > len(data) or data[end-1] != 0:
            raise ValueError("invalid pathname")
        name = data[start:end-1].decode("ascii")
        payload = (end+3)&~3
        offset = (payload+size+3)&~3
        if offset > len(data) or ino != len(entries)+1 or uid or gid or mtime or maj or minor or check:
            raise ValueError("invalid metadata or extent")
        if len(entries) >= len(expected) or name != expected[len(entries)] or mode != modes[len(entries)]:
            raise ValueError("unexpected entry or mode")
        device = {"dev/console": (5,1), "dev/ttyS0": (4,64)}.get(name, (0,0))
        if (rmaj,rmin) != device or links != (2 if mode == 0o040755 else 1):
            raise ValueError("invalid device or links")
        content = data[payload:payload+size]
        if mode in (0,0o040755,0o020600) and content:
            raise ValueError("unexpected content")
        entries.append(dict(name=name,inode=ino,mode=mode,uid=uid,gid=gid,nlink=links,
                            mtime=mtime,filesize=size,devmajor=maj,devminor=minor,
                            rdevmajor=rmaj,rdevminor=rmin,sha256=digest(content)))
    if [e["name"] for e in entries] != expected:
        raise ValueError("missing entry")
    return entries
if __name__ == "__main__":
    if len(sys.argv) != 5:
        raise SystemExit("usage: build_filesystem_console.py INIT CHILD CPIO MANIFEST")
    build(*map(pathlib.Path,sys.argv[1:]))
