#!/usr/bin/env python3
"""Build the deterministic RISCV-32 two-ELF newc fixture."""

import importlib.util
import json
import pathlib
import sys

sys.dont_write_bytecode = True


def build(init: pathlib.Path, child: pathlib.Path, archive: pathlib.Path,
          manifest: pathlib.Path) -> None:
    accepted = pathlib.Path(__file__).resolve().parents[1] / \
        "riscv_linux_execve" / "build_execve_initramfs.py"
    spec = importlib.util.spec_from_file_location("riscv28_newc_builder", accepted)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load the accepted deterministic newc builder")
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    builder.build(init, child, archive, manifest)
    document = json.loads(manifest.read_text(encoding="utf-8"))
    document["phase"] = "RISCV-32"
    document["processProof"] = {
        "syscalls": {"openat": 56, "read": 63, "write": 64, "exit": 93,
                     "sched_yield": 124, "getpid": 172, "getppid": 173,
                     "clone": 220, "execve": 221, "wait4": 260},
        "commandVocabulary": ["ping", "run", "unknown", "quit"],
        "lineTermination": "LF",
        "readBufferBytes": 64,
        "cloneFlags": 17,
        "execvePath": "/bin/child",
        "argv": ["/bin/child", "execve-riscv29"],
        "envp": ["GUIDEXOS_RISCV29=present"],
        "childExitCode": 42,
        "waitStatus": 10752,
        "repeatedRunCount": 2,
        "childElfSource": "unchanged RISCV-29 qualified executable",
    }
    document["serialProtocol"] = {
        "device": "/dev/ttyS0",
        "openFlags": "O_RDWR",
        "canonicalLineDiscipline": "Linux N_TTY",
        "partialLinePolicy": "do not parse until LF is returned by read",
        "readBufferBytes": 64,
        "overlongPolicy": "discard returned chunks without LF; reject completed suffix",
        "quitLeavesPid1Alive": True,
    }
    manifest.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8",
                        newline="\n")


def main() -> None:
    if len(sys.argv) != 6 or sys.argv[1] != "build":
        raise SystemExit("usage: build_command_launcher.py build INIT CHILD CPIO MANIFEST")
    build(*map(pathlib.Path, sys.argv[2:]))


if __name__ == "__main__":
    main()
