#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "$0")" && pwd)"
out="$(cd "$1" && pwd)"
root="${TOOL_ROOT:?set TOOL_ROOT}"
export LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu:$root/usr/lib/loongarch64-linux-gnu"
qemu="$root/usr/bin/qemu-loongarch64-static"
gdb="$root/usr/bin/gdb-multiarch"
for tool in loongarch64-linux-gnu-as loongarch64-linux-gnu-objdump qemu-loongarch64-static gdb-multiarch; do
    "$root/usr/bin/$tool" --version | head -1
    sha256sum "$root/usr/bin/$tool"
done
"$qemu" -cpu help || true
size="$(wc -c < "$out/multiply-divide-workload.bin")"
if [[ $# -gt 1 ]]; then modes=("${@:2}"); else modes=(probe 0x10000 0x20000); fi
for mode in "${modes[@]}"; do
    if [[ "$mode" == probe ]]; then
        base=0x10000; kind=probe; elf="$out/reference/multiply-divide-probe.elf"
    else
        base="$mode"; kind=program; elf="$out/reference/workload-$base.elf"
    fi
    port="$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1]); s.close()')"
    "$qemu" -cpu la464 -g "$port" -L "$root/usr/loongarch64-linux-gnu" "$elf" > "$out/qemu-$mode.log" 2>&1 &
    pid=$!
    trap 'kill "$pid" 2>/dev/null || true' EXIT
    sleep 1
    REFERENCE_OUT="$out" REFERENCE_BASE="$base" REFERENCE_MODE="$kind" REFERENCE_SIZE="$size" \
        timeout 300 "$gdb" -q -nx --batch "$elf" -ex "target remote :$port" -x "$src/multiply-divide-reference.gdb" \
        > "$out/gdb-$mode.log" 2>&1
    sleep 1
    if kill -0 "$pid" 2>/dev/null; then kill "$pid"; fi
    wait "$pid" || true
    trap - EXIT
    tail -3 "$out/gdb-$mode.log"
done
