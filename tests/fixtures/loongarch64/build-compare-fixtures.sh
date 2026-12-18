#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "$0")" && pwd)"
out="$(mkdir -p "$1" && cd "$1" && pwd)"
root="${TOOL_ROOT:?set TOOL_ROOT}"
export LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu:$root/usr/lib/loongarch64-linux-gnu"
bin="$root/usr/bin/loongarch64-linux-gnu"
"$bin-as" -mabi=lp64d -o "$out/compare-ops.o" "$src/compare-ops.S"
"$bin-objcopy" -O binary -j .text "$out/compare-ops.o" "$out/compare-ops.bin"
"$bin-objdump" -dr "$out/compare-ops.o" > "$out/compare-ops.dis"
"$bin-as" -mabi=lp64d -o "$out/compare-registers.o" "$src/compare-registers.S"
"$bin-objcopy" -O binary -j .text "$out/compare-registers.o" "$out/compare-registers.bin"
"$bin-objdump" -dr "$out/compare-registers.o" > "$out/compare-registers.dis"
"$bin-as" -mabi=lp64d -I "$src" -o "$out/compare-probe.o" "$src/compare-probe-qemu.S"
"$bin-ld" --no-relax --entry compare_probe_start \
    -T "$src/integer-probe.ld" -o "$out/compare-probe.elf" "$out/compare-probe.o"
"$bin-as" -mabi=lp64d -I "$src" -o "$out/compare-workload.o" "$src/compare-workload-qemu.S"
for base in 0x10000 0x20000; do
    "$bin-ld" --no-relax --entry compare_start --defsym "BASE=$base" -T "$src/integer-transform.ld" \
        -o "$out/compare-workload-$base.elf" "$out/compare-workload.o"
    "$bin-objdump" -dr "$out/compare-workload-$base.elf" > "$out/compare-workload-$base.dis"
    "$bin-nm" -n "$out/compare-workload-$base.elf" > "$out/compare-workload-$base.symbols"
    "$bin-objcopy" -O binary -j .text "$out/compare-workload-$base.elf" "$out/text-$base.bin"
done
python3 - "$out" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
symbols = (p / 'compare-workload-0x10000.symbols').read_text().splitlines()
addresses = {s.split()[2]: int(s.split()[0], 16) for s in symbols if len(s.split()) == 3}
size = addresses['compare_done'] - addresses['compare_start']
a = (p / 'text-0x10000.bin').read_bytes()[:size]
b = (p / 'text-0x20000.bin').read_bytes()[:size]
assert a == b, 'relocated code differs'
(p / 'compare-workload.bin').write_bytes(a)
PY
sha256sum "$out/compare-ops.bin" "$out/compare-workload.bin" "$out"/compare-workload-*.elf > "$out/sha256.txt"
