"""Assemble the Phase 7 flat guest fixture with GNU SPARC binutils."""
import argparse
import hashlib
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

with tempfile.TemporaryDirectory() as temporary:
    obj = str(Path(temporary) / "integer_memory.o")
    subprocess.run([assembler, "-Av9", "-o", obj,
                    str(root / "phase7_integer_memory.s")], check=True)
    binary = root / "phase7_integer_memory.bin"
    subprocess.run([objcopy, "-O", "binary", "-j", ".text", obj,
                    str(binary)], check=True)
    listing = subprocess.check_output([objdump, "-d", obj], text=True)
    listing = listing[listing.index("Disassembly of section"):]
    (root / "phase7_integer_memory.disassembly.txt").write_text(
        "\n".join(line.rstrip() for line in listing.splitlines()) + "\n",
        encoding="utf-8")

tool_versions = []
for tool in (assembler, objcopy, objdump):
    version = subprocess.check_output([tool, "--version"], text=True).splitlines()[0]
    tool_versions.append(f"{tool}: {version}")
(root / "phase7.tools.txt").write_text("\n".join(tool_versions) + "\n",
                                      encoding="utf-8")
(root / "phase7.sha256.txt").write_text(
    f"{hashlib.sha256(binary.read_bytes()).hexdigest()}  {binary.name}\n",
    encoding="utf-8")
