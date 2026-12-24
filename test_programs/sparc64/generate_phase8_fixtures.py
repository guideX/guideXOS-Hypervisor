"""Assemble the Phase 8 SPARC V9 ASI and atomic guest fixture."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser()
parser.add_argument("--prefix", default="sparc-elf-")
args = parser.parse_args()
assembler = args.prefix + "as"
objcopy = args.prefix + "objcopy"
objdump = args.prefix + "objdump"

def resolve_tool(tool):
    if os.name == "nt" and os.path.isfile(tool + ".exe"):
        return tool + ".exe"
    return tool

assembler, objcopy, objdump = map(resolve_tool, (assembler, objcopy, objdump))

with tempfile.TemporaryDirectory() as temporary:
    obj = str(Path(temporary) / "asi_atomics.o")
    subprocess.run([assembler, "-Av9", "-o", obj,
                    str(root / "phase8_asi_atomics.s")], check=True)
    binary = root / "phase8_asi_atomics.bin"
    subprocess.run([objcopy, "-O", "binary", "-j", ".text", obj,
                    str(binary)], check=True)
    listing = subprocess.check_output([objdump, "-d", obj], text=True)
    listing = listing[listing.index("Disassembly of section"):]
    (root / "phase8_asi_atomics.disassembly.txt").write_text(
        "\n".join(line.rstrip() for line in listing.splitlines()) + "\n",
        encoding="utf-8")

versions = []
for tool in (assembler, objcopy, objdump):
    version = subprocess.check_output([tool, "--version"], text=True).splitlines()[0]
    versions.append(f"{tool}: {version}")
(root / "phase8.tools.txt").write_text("\n".join(versions) + "\n", encoding="utf-8")
(root / "phase8.sha256.txt").write_text(
    f"{hashlib.sha256(binary.read_bytes()).hexdigest()}  {binary.name}\n",
    encoding="utf-8")
