"""Generate independent GNU assembler inputs for LOONGARCH-7.

Usage: python generate-bit-fixtures.py TOOL_PREFIX OUTPUT_DIRECTORY
TOOL_PREFIX names the GNU tools through the trailing hyphen.
Only new bit-* fixture binaries in this directory are written.
"""
import pathlib
import subprocess
import sys

prefix, output = sys.argv[1:]
out = pathlib.Path(output).resolve()
out.mkdir(parents=True, exist_ok=True)
src = pathlib.Path(__file__).resolve().parent
counts = ["clo.w", "clz.w", "cto.w", "ctz.w", "clo.d", "clz.d", "cto.d", "ctz.d"]
fields = [("bstrins.w", 32), ("bstrpick.w", 32),
          ("bstrins.d", 64), ("bstrpick.d", 64)]
names = counts + [name for name, _ in fields]


def assemble(name, lines, track=True):
    assembly = out / (name + ".S")
    obj = out / (name + ".o")
    assembly.write_text(".text\n" + "\n".join(lines) + "\n", encoding="ascii")
    subprocess.run([prefix + "as", "-mabi=lp64d", "-o", str(obj), str(assembly)], check=True)
    binary = (src if track else out) / (name + ".bin")
    subprocess.run([prefix + "objcopy", "-O", "binary", "-j", ".text", str(obj), str(binary)], check=True)
    with (out / (name + ".dis")).open("w") as f:
        subprocess.run([prefix + "objdump", "-dr", str(obj)], stdout=f, check=True)


assemble("bit-ops", [f"{n} $r4, $r5" for n in counts] +
         [f"{n} $r4, $r5, {w-1}, 0" for n, w in fields])
assemble("bit-registers", [
    (f"{n} $r{r}, $r5" if field == 0 else f"{n} $r4, $r{r}") +
    (f", {dict(fields)[n]-1}, 0" if n in dict(fields) else "")
    for n in names for field in range(2) for r in range(32)])
assemble("bit-bounds", [f"{n} $r4, $r5, {hi}, {lo}"
         for n, w in fields for hi in range(w) for lo in range(hi + 1)])
subprocess.run([prefix + "as", "-mabi=lp64d", "-I", str(src), "-o",
                str(out / "bit-workload.o"), str(src / "bit-workload-qemu.S")], check=True)
images = []
for base in ("0x10000", "0x20000"):
    elf = out / ("workload-" + base + ".elf")
    subprocess.run([prefix + "ld", "--no-relax", "--entry", base, "--defsym", "BASE=" + base,
                    "-T", str(src / "integer-transform.ld"), "-o", str(elf),
                    str(out / "bit-workload.o")], check=True)
    with (out / ("workload-" + base + ".dis")).open("w") as f:
        subprocess.run([prefix + "objdump", "-dr", str(elf)], stdout=f, check=True)
    with (out / ("workload-" + base + ".symbols")).open("w") as f:
        subprocess.run([prefix + "nm", "-n", str(elf)], stdout=f, check=True)
    binary = out / ("workload-" + base + ".bin")
    subprocess.run([prefix + "objcopy", "-O", "binary", "-j", ".text", str(elf), str(binary)], check=True)
    symbols = {s.split()[2]: int(s.split()[0], 16)
               for s in (out / ("workload-" + base + ".symbols")).read_text().splitlines()
               if len(s.split()) == 3}
    images.append(binary.read_bytes()[:symbols["bit_done"] - int(base, 0)])
assert images[0] == images[1]
(src / "bit-workload.bin").write_bytes(images[0])
(out / "bit-workload.bin").write_bytes(images[0])
subprocess.run([prefix + "as", "-mabi=lp64d", "-o", str(out / "bit-probe.o"),
                str(src / "bit-probe.S")], check=True)
subprocess.run([prefix + "objcopy", "-O", "binary", "-j", ".text",
                str(out / "bit-probe.o"), str(out / "bit-probe-text.bin")], check=True)
(src / "bit-probe.bin").write_bytes((out / "bit-probe-text.bin").read_bytes()[:20 * 4])
with (out / "bit-probe.dis").open("w") as f:
    subprocess.run([prefix + "objdump", "-dr", str(out / "bit-probe.o")], stdout=f, check=True)
subprocess.run([prefix + "ld", "--no-relax", "--entry", "bit_probe_start", "-T",
                str(src / "integer-probe.ld"), "-o", str(out / "bit-probe.elf"),
                str(out / "bit-probe.o")], check=True)
