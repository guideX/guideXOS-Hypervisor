"""Build exhaustive GNU Binutils LOONGARCH-8 assembly and byte fixtures."""
import pathlib
import subprocess
import sys


prefix = sys.argv[1]
out = pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
source_dir = pathlib.Path(__file__).parent

lines = ["    .text", "    .align 2", "    .globl loongarch8_register_probe_start",
         "loongarch8_register_probe_start:"]
for mnemonic in ("ext.w.b", "ext.w.h"):
    lines.extend(f"    {mnemonic} $r{rd}, $r{rj}" for rd, rj in ((4, 5), (0, 0), (31, 31)))
    lines.extend(f"    {mnemonic} $r{r}, $r11" for r in range(32))
    lines.extend(f"    {mnemonic} $r10, $r{r}" for r in range(32))
    lines.extend(f"    {mnemonic} $r{r}, $r{r}" for r in range(32))
for mnemonic, selector_count in (("bytepick.w", 4), ("bytepick.d", 8)):
    for selector in range(selector_count):
        lines.append(f"    {mnemonic} $r4, $r5, $r6, {selector}")
        lines.extend(f"    {mnemonic} $r{r}, $r5, $r6, {selector}" for r in range(32))
        lines.extend(f"    {mnemonic} $r4, $r{r}, $r6, {selector}" for r in range(32))
        lines.extend(f"    {mnemonic} $r4, $r5, $r{r}, {selector}" for r in range(32))
        lines.extend(f"    {mnemonic} $r{r}, $r{r}, $r6, {selector}" for r in range(32))
        lines.extend(f"    {mnemonic} $r{r}, $r5, $r{r}, {selector}" for r in range(32))
        lines.extend(f"    {mnemonic} $r4, $r{r}, $r{r}, {selector}" for r in range(32))
        lines.extend(f"    {mnemonic} $r{r}, $r{r}, $r{r}, {selector}" for r in range(32))
lines.extend(["    .globl loongarch8_register_probe_end", "loongarch8_register_probe_end:"])
probe_source = out / "loongarch8-register-probes.S"
probe_source.write_text("\n".join(lines) + "\n", encoding="ascii")


def run(*args, stdout=None):
    subprocess.run(args, check=True, stdout=stdout)


for stem, assembly in (("loongarch8-register-probes", probe_source),
                       ("loongarch8-workload", source_dir / "loongarch8-workload.S")):
    obj = out / f"{stem}.o"
    raw = out / f"{stem}.bin"
    disassembly = out / f"{stem}.dis"
    run(prefix + "as", "-o", str(obj), str(assembly))
    run(prefix + "objcopy", "-O", "binary", "--only-section=.text", str(obj), str(raw))
    with disassembly.open("w", encoding="utf-8") as output:
        run(prefix + "objdump", "-d", str(obj), stdout=output)
    print(f"{stem}: {raw.stat().st_size} bytes")
