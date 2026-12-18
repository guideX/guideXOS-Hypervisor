#!/usr/bin/env bash
set -euo pipefail
# Usage: TOOL_ROOT=/path/to/extracted/tools bash build-integer-fixtures.sh OUT
src="$(cd "$(dirname "$0")" && pwd)"
out="$(mkdir -p "$1" && cd "$1" && pwd)"
root="${TOOL_ROOT:?set TOOL_ROOT to the extracted reference tool root}"
export LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu:$root/usr/lib/loongarch64-linux-gnu"
bin="$root/usr/bin/loongarch64-linux-gnu"
"$bin-as" -mabi=lp64d -o "$out/integer-ops.o" "$src/integer-ops.S"
"$bin-objcopy" -O binary -j .text "$out/integer-ops.o" "$out/integer-ops.bin"
"$bin-objdump" -dr "$out/integer-ops.o" > "$out/integer-ops.dis"
"$bin-as" -mabi=lp64d -I "$src" -o "$out/integer-probe.o" "$src/integer-probe-qemu.S"
"$bin-ld" --no-relax -T "$src/integer-probe.ld" -o "$out/integer-probe.elf" "$out/integer-probe.o"
"$bin-nm" -n "$out/integer-probe.elf" > "$out/integer-probe.symbols"
"$bin-as" -mabi=lp64d -I "$src" -o "$out/integer-transform.o" "$src/integer-transform-qemu.S"
for base in 0x10000 0x20000; do
    "$bin-ld" --no-relax --defsym "BASE=$base" -T "$src/integer-transform.ld" \
        -o "$out/integer-transform-$base.elf" "$out/integer-transform.o"
    "$bin-objdump" -dr "$out/integer-transform-$base.elf" > "$out/integer-transform-$base.dis"
    "$bin-nm" -n "$out/integer-transform-$base.elf" > "$out/integer-transform-$base.symbols"
    "$bin-objcopy" -O binary -j .text "$out/integer-transform-$base.elf" "$out/text-$base.bin"
done
python3 - "$out" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
symbols = (p / 'integer-transform-0x10000.symbols').read_text().splitlines()
addresses = {line.split()[2]: int(line.split()[0], 16) for line in symbols if len(line.split()) == 3}
size = addresses['transform_done'] - addresses['transform_start']
a = (p / 'text-0x10000.bin').read_bytes()[:size]
b = (p / 'text-0x20000.bin').read_bytes()[:size]
assert a == b, 'relocated program bytes differ'
(p / 'integer-transform.bin').write_bytes(a)
PY
sha256sum "$out"/integer-ops.bin "$out"/integer-transform.bin "$out"/integer-transform-*.elf > "$out/sha256.txt"
