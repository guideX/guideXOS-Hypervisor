#!/usr/bin/env bash
set -euo pipefail
root="${TOOL_ROOT:?set TOOL_ROOT}"
out="${1:?output directory}"
src="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$out/reference"
export LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu:$root/usr/lib/loongarch64-linux-gnu"
for tool in loongarch64-linux-gnu-as loongarch64-linux-gnu-objdump qemu-loongarch64-static gdb-multiarch; do
    sha256sum "$root/usr/bin/$tool"
done
bin="$root/usr/bin/loongarch64-linux-gnu"
for name in ops registers; do
    "$bin-as" -mabi=lp64d -o "$out/reference/multiply-divide-$name.o" "$src/multiply-divide-$name.S"
    "$bin-objcopy" -O binary -j .text "$out/reference/multiply-divide-$name.o" "$src/multiply-divide-$name.bin"
    "$bin-objdump" -dr "$out/reference/multiply-divide-$name.o" > "$out/reference/multiply-divide-$name.dis"
done
"$bin-as" -mabi=lp64d -o "$out/reference/multiply-divide-probe.o" "$src/multiply-divide-probe.S"
"$bin-objcopy" -O binary -j .text "$out/reference/multiply-divide-probe.o" "$out/reference/probe-text.bin"
head -c 56 "$out/reference/probe-text.bin" > "$src/multiply-divide-probe.bin"
"$bin-ld" --no-relax --entry multiply_probe_start -T "$src/integer-probe.ld" -o "$out/reference/multiply-divide-probe.elf" "$out/reference/multiply-divide-probe.o"
"$bin-as" -mabi=lp64d -I "$src" -o "$out/reference/multiply-divide-workload.o" "$src/multiply-divide-workload-qemu.S"
for base in 0x10000 0x20000; do
    "$bin-ld" --no-relax --entry multiply_start --defsym "BASE=$base" -T "$src/integer-transform.ld" -o "$out/reference/workload-$base.elf" "$out/reference/multiply-divide-workload.o"
    "$bin-objdump" -dr "$out/reference/workload-$base.elf" > "$out/reference/workload-$base.dis"
    "$bin-nm" -n "$out/reference/workload-$base.elf" > "$out/reference/workload-$base.symbols"
    "$bin-objcopy" -O binary -j .text "$out/reference/workload-$base.elf" "$out/reference/text-$base.bin"
done
python3 - "$out" "$src" <<'PYTHON'
import pathlib, sys
out, src = map(pathlib.Path, sys.argv[1:])
symbols = {s.split()[2]: int(s.split()[0], 16) for s in (out/'reference/workload-0x10000.symbols').read_text().splitlines() if len(s.split()) == 3}
size = symbols['multiply_done'] - symbols['multiply_start']
a = (out/'reference/text-0x10000.bin').read_bytes()[:size]
b = (out/'reference/text-0x20000.bin').read_bytes()[:size]
assert a == b
(src/'multiply-divide-workload.bin').write_bytes(a)
PYTHON
cp "$src/multiply-divide-workload.bin" "$out/multiply-divide-workload.bin"
sha256sum "$src"/multiply-divide-*.bin
