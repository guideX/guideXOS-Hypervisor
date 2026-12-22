#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "$0")" && pwd)"
root="${TOOL_ROOT:?set TOOL_ROOT}"
export LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu:$root/usr/lib/loongarch64-linux-gnu"
python3 "$src/verify-bit-tools.py" "$root"
python3 "$src/generate-bit-fixtures.py" "$root/usr/bin/loongarch64-linux-gnu-" "${1:?new output directory}"
