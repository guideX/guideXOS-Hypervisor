#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: build.sh <artifact-output-dir> <qualified-child.elf>" >&2
    exit 2
fi

fixture_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$fixture_dir/../../.." && pwd)"
output_dir="$(mkdir -p "$1" && cd "$1" && pwd)"
child_source="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
cross="${CROSS_COMPILE:-riscv64-linux-gnu-}"
cc="${cross}gcc"
readelf="${cross}readelf"
objdump="${cross}objdump"
python="${PYTHON:-python3}"
dtc="${DTC:-dtc}"

common_flags=(-march=rv64ima_zicsr_zifencei -mabi=lp64 -mno-relax -mno-riscv-attribute)
"$cc" "${common_flags[@]}" -c -o "$output_dir/init.o" "$fixture_dir/init.S"
"$cc" "${common_flags[@]}" -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -msmall-data-limit=0 -c -o "$output_dir/workload.o" "$fixture_dir/workload.c"
"$cc" "${common_flags[@]}" -nostdlib -nostartfiles -static \
    -Wl,-T,"$fixture_dir/init.ld" -Wl,--build-id=none \
    -Wl,-z,max-page-size=4096 -Wl,--no-relax \
    -o "$output_dir/init.elf" "$output_dir/init.o" "$output_dir/workload.o"
cp "$child_source" "$output_dir/child.elf"

"$readelf" -h -l -A -s "$output_dir/init.elf" > "$output_dir/init-elf-report.txt"
"$readelf" -h -l -A -s "$output_dir/child.elf" > "$output_dir/child-elf-report.txt"
(cd "$output_dir" && "$objdump" -d init.elf > init-disassembly.txt)
(cd "$output_dir" && "$objdump" -d child.elf > child-disassembly.txt)
"$python" -B "$fixture_dir/build_filesystem_console.py" \
    "$output_dir/init.elf" "$output_dir/child.elf" \
    "$output_dir/initramfs.cpio" "$output_dir/initramfs-manifest.json"
"$python" -B "$fixture_dir/make_platform_dts.py" \
    "$repo_root/tests/fixtures/riscv_linux_image/platform.dts" \
    "$output_dir/initramfs-manifest.json" "$output_dir/platform-initramfs.dts"
"$dtc" -I dts -O dtb -o "$output_dir/platform-initramfs.dtb" \
    "$output_dir/platform-initramfs.dts"

cat > "$output_dir/build-provenance.txt" <<EOF
phase=RISCV-35
parent_source=tests/fixtures/riscv_linux_file_metadata/init.S
parent_linker=tests/fixtures/riscv_linux_file_metadata/init.ld
child_source=qualified child ELF supplied as second argument
archive_builder=tests/fixtures/riscv_linux_file_metadata/build_filesystem_console.py
compiler=$($cc --version | head -n 1)
readelf=$($readelf --version | head -n 1)
objdump=$($objdump --version | head -n 1)
python=$($python --version 2>&1)
dtc=$($dtc --version)
compile_options=${common_flags[*]}
link_options=-nostdlib -nostartfiles -static -z max-page-size=4096 --no-relax --build-id=none
parent_entry=0x10000
child_entry=0x20000
EOF
(cd "$output_dir" && sha256sum init.elf child.elf initramfs.cpio \
    platform-initramfs.dtb > sha256.txt)
echo "Artifacts: $output_dir"
