#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "$0")" && pwd)"
root="${TOOL_ROOT:?set TOOL_ROOT}"
export LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu:$root/usr/lib/loongarch64-linux-gnu"
python3 "$src/verify-bit-tools.py" "$root"
out="${1:?new output directory}"
mkdir -p "$out"
python3 "$src/generate-loongarch8-fixtures.py" "$root/usr/bin/loongarch64-linux-gnu-" "$out"
as="$root/usr/bin/loongarch64-linux-gnu-as"
ld="$root/usr/bin/loongarch64-linux-gnu-ld"
objdump="$root/usr/bin/loongarch64-linux-gnu-objdump"
objcopy="$root/usr/bin/loongarch64-linux-gnu-objcopy"
"$as" -mabi=lp64d -I "$src" -o "$out/loongarch8-workload-qemu.o" \
    "$src/loongarch8-workload-qemu.S"
"$as" -mabi=lp64d -I "$out" -o "$out/loongarch8-register-probe-qemu.o" \
    "$src/loongarch8-register-probe-qemu.S"
for base in 0x10000 0x20000; do
    "$ld" --no-relax -static --defsym="BASE=$base" -T "$src/loongarch8-workload.ld" \
        -o "$out/workload-$base.elf" "$out/loongarch8-workload-qemu.o"
    "$objdump" -dr "$out/workload-$base.elf" > "$out/workload-$base.dis"
    "$objcopy" -O binary --only-section=.text "$out/workload-$base.elf" "$out/workload-$base.bin"
    "$objcopy" -O binary --only-section=.data "$out/workload-$base.elf" \
        "$out/workload-$base.data.bin"
done
"$ld" --no-relax -static -Ttext=0x10000 -e loongarch8_register_probe_start \
    -o "$out/loongarch8-register-probe.elf" "$out/loongarch8-probe-qemu.o"
"$objdump" -dr "$out/loongarch8-register-probe.elf" > "$out/loongarch8-register-probe.dis"
"$objcopy" -O binary --only-section=.text "$out/loongarch8-register-probe.elf" \
    "$out/loongarch8-register-probe.bin"
sha256sum "$out"/*.bin "$out"/*.elf > "$out/sha256.txt"
