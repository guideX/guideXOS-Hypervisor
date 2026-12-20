"""Build the BPr fixtures with GNU SPARC binutils.

Usage: python generate_phase5_fixtures.py --prefix C:/tools/bin/sparc-elf-
"""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefix", default="sparc-elf-")
    args = parser.parse_args()
    hashes = []
    with tempfile.TemporaryDirectory() as temporary:
        obj = Path(temporary) / "fixture.o"
        for name, source, options in (
            ("phase5_bpr", "phase5_bpr.s", []),
            ("phase5_bpr_retry", "phase5_bpr.s", ["--defsym", "RETRY_HANDLER=1"]),
            ("phase5_bpr_encodings", "phase5_bpr_encodings.s", []),
        ):
            subprocess.run([args.prefix + "as", "-Av9", *options, "-o", str(obj),
                            str(ROOT / source)], check=True)
            binary = ROOT / (name + ".bin")
            subprocess.run([args.prefix + "objcopy", "-O", "binary", "-j", ".text",
                            str(obj), str(binary)], check=True)
            disassembly = subprocess.check_output(
                [args.prefix + "objdump", "-d", str(obj)], text=True)
            disassembly = disassembly[disassembly.index("Disassembly of section"):]
            disassembly = "\n".join(line.rstrip() for line in disassembly.splitlines()) + "\n"
            (ROOT / (name + ".disassembly.txt")).write_text(disassembly, encoding="utf-8")
            hashes.append(f"{hashlib.sha256(binary.read_bytes()).hexdigest()}  {binary.name}")
    (ROOT / "phase5.sha256.txt").write_text("\n".join(hashes) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
