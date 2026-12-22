"""Assemble the Phase 6 flat image with GNU SPARC binutils."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser()
parser.add_argument("--prefix", default="sparc-elf-")
args = parser.parse_args()
with tempfile.TemporaryDirectory() as temporary:
    obj = str(Path(temporary) / "windows.o")
    subprocess.run([args.prefix + "as", "-Av9", "-o", obj, str(root / "phase6_windows.s")], check=True)
    binary = root / "phase6_windows.bin"
    subprocess.run([args.prefix + "objcopy", "-O", "binary", "-j", ".text", obj, str(binary)], check=True)
    listing = subprocess.check_output([args.prefix + "objdump", "-d", obj], text=True)
    listing = listing[listing.index("Disassembly of section"):]
    (root / "phase6_windows.disassembly.txt").write_text(
        "\n".join(line.rstrip() for line in listing.splitlines()) + "\n", encoding="utf-8")
    (root / "phase6.sha256.txt").write_text(
        f"{hashlib.sha256(binary.read_bytes()).hexdigest()}  {binary.name}\n", encoding="utf-8")
