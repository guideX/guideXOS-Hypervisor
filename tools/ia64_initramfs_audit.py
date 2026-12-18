"""Inspect the authenticated RECOVERY9 payloads without extracting files."""
import argparse
import gzip
import hashlib
import json
import struct
from pathlib import Path


def digest(data):
    return hashlib.sha256(data).hexdigest()


def archive_summary(data):
    offset = 0
    entries = []
    trailers = 0
    while offset < len(data):
        if data[offset] == 0:
            offset += 1
            continue
        header = data[offset:offset + 110]
        if len(header) != 110 or header[:6] not in (b"070701", b"070702"):
            raise ValueError(f"invalid newc header at {offset:#x}")
        try:
            fields = [int(header[i:i + 8], 16) for i in range(6, 110, 8)]
        except ValueError as error:
            raise ValueError(f"invalid hexadecimal field at {offset:#x}") from error
        size, namesize = fields[6], fields[11]
        start = offset + 110
        end = start + namesize
        if not namesize or end > len(data) or data[end - 1] != 0:
            raise ValueError(f"invalid name at {offset:#x}")
        name = data[start:end - 1].decode("utf-8", "backslashreplace")
        body = (end + 3) & ~3
        next_offset = (body + size + 3) & ~3
        if next_offset > len(data):
            raise ValueError(f"truncated body at {offset:#x}")
        if name == "TRAILER!!!":
            trailers += 1
        else:
            entries.append(name)
        offset = next_offset
    if not trailers:
        raise ValueError("missing newc trailer")
    return {"bytes": len(data), "sha256": digest(data), "entries": len(entries),
            "trailers": trailers, "first_names": entries[:12],
            "init_present": any(n.lstrip("./") == "init" for n in entries)}


def boot_summary(params, descriptors, segments):
    if len(params) != 80:
        raise ValueError("expected 80-byte IA-64 boot parameters")
    (cmdline, systab, map_pa, map_size, desc_size, version,
     cols, rows, cursor_x, cursor_y, fpswa, initrd_pa, initrd_size) = struct.unpack(
        "<5QI4H4x3Q", params)
    if desc_size != 40 or map_size != len(descriptors) or map_size % desc_size:
        raise ValueError("unexpected EFI descriptor layout")
    ranges = []
    for offset in range(0, map_size, desc_size):
        kind, pa, va, pages, attributes = struct.unpack_from("<I4xQQQQ", descriptors, offset)
        if pa % 4096 or not pages:
            raise ValueError("unaligned or empty EFI descriptor")
        ranges.append((pa, pa + pages * 4096, kind, va, attributes))
    ranges.sort()
    if any(left[1] > right[0] for left, right in zip(ranges, ranges[1:])):
        raise ValueError("overlapping EFI descriptors")
    def covering_type(start, size):
        return [kind for lo, hi, kind, _, _ in ranges if lo <= start and start + size <= hi]
    if covering_type(initrd_pa, initrd_size) != [2]:
        raise ValueError("initrd is not contained in EFI loader data")
    if covering_type(map_pa, map_size) != [2]:
        raise ValueError("EFI map is not contained in EFI loader data")
    for segment in segments:
        if covering_type(int(segment["pa"], 16), segment["memory_bytes"]) != [2]:
            raise ValueError("kernel segment is not contained in EFI loader data")
    return {"command_line_pa": hex(cmdline), "system_table_pa": hex(systab),
            "map_pa": hex(map_pa), "map_bytes": map_size, "descriptor_bytes": desc_size,
            "descriptor_version": version, "descriptor_count": len(ranges),
            "console": [cols, rows, cursor_x, cursor_y], "fpswa": hex(fpswa),
            "initrd_pa": hex(initrd_pa), "initrd_end": hex(initrd_pa + initrd_size),
            "initrd_bytes": initrd_size, "initrd_efi_type": 2,
            "descriptors": [{"start": hex(lo), "end": hex(hi), "type": kind,
                             "virtual": hex(va), "attributes": hex(attr)}
                            for lo, hi, kind, va, attr in ranges]}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--kernel", type=Path, required=True)
    parser.add_argument("--initrd", type=Path, required=True)
    parser.add_argument("--guest-prefix", type=Path)
    parser.add_argument("--guest-initrd", type=Path)
    parser.add_argument("--boot-parameters", type=Path)
    parser.add_argument("--efi-map", type=Path)
    parser.add_argument("--guest-flush", type=Path)
    parser.add_argument("--kernel-segment-directory", type=Path)
    args = parser.parse_args()
    if bool(args.boot_parameters) != bool(args.efi_map):
        parser.error("--boot-parameters and --efi-map must be supplied together")
    kernel_gz = args.kernel.read_bytes()
    initrd_gz = args.initrd.read_bytes()
    expected = ("f16b5547bf5944f2e8bc2a41fabc3047d921b4c3b94572792f5002a7087cdd2c",
                "d88848d0a834dae69223126710beea8fa5b1f4feaaffbf27d7a32f928d8ec52b")
    if (digest(kernel_gz), digest(initrd_gz)) != expected:
        raise ValueError("payload identity mismatch")
    kernel = gzip.decompress(kernel_gz)
    if kernel[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", kernel, 18)[0] != 50:
        raise ValueError("expected little-endian ELF64 IA-64")
    phoff = struct.unpack_from("<Q", kernel, 32)[0]
    phsize, phnum = struct.unpack_from("<HH", kernel, 54)
    # System.map for this authenticated kernel gives these virtual addresses.
    begin, end = 0xa000000100acde38, 0xa000000100ace038
    segments = []
    embedded = None
    for index in range(phnum):
        kind, flags, offset, va, pa, filesz, memsz, align = struct.unpack_from(
            "<IIQQQQQQ", kernel, phoff + index * phsize)
        if kind != 1:
            continue
        segments.append({"va": hex(va), "pa": hex(pa), "file_offset": hex(offset),
                         "file_bytes": filesz, "memory_bytes": memsz})
        if va <= begin and end <= va + filesz:
            embedded = kernel[offset + begin - va:offset + end - va]
    if embedded is None:
        raise ValueError("embedded archive outside file-backed load segments")
    expanded = gzip.decompress(initrd_gz)
    result = {
        "kernel_gzip": {"bytes": len(kernel_gz), "sha256": digest(kernel_gz)},
        "kernel_elf": {"bytes": len(kernel), "sha256": digest(kernel), "load_segments": segments},
        "embedded_newc": archive_summary(embedded),
        "embedded_prefix_hex": embedded[:16].hex(),
        "initrd_gzip": {"bytes": len(initrd_gz), "sha256": digest(initrd_gz)},
        "initrd_newc": archive_summary(expanded),
        "initrd_prefix_hex": initrd_gz[:16].hex(),
    }
    if args.kernel_segment_directory:
        checks = []
        for index, segment in enumerate(segments):
            guest = (args.kernel_segment_directory / f"kernel-pt-load-{index}.guest.bin").read_bytes()
            offset = int(segment["file_offset"], 16)
            expected_bytes = kernel[offset:offset + segment["file_bytes"]]
            if guest != expected_bytes:
                raise ValueError(f"kernel segment {index} differs from artifact")
            checks.append({"index": index, "bytes": len(guest), "sha256": digest(guest)})
        result["guest_kernel_segments"] = checks
    if args.guest_flush:
        flushed = args.guest_flush.read_bytes()
        if not flushed or flushed != expanded[:len(flushed)]:
            raise ValueError("first guest decompression flush differs from host")
        result["first_guest_flush"] = {"bytes": len(flushed), "sha256": digest(flushed),
                                       "matches_host_prefix": True}
    if args.boot_parameters:
        result["boot"] = boot_summary(args.boot_parameters.read_bytes(),
                                      args.efi_map.read_bytes(), segments)
        if result["boot"]["initrd_bytes"] != len(initrd_gz):
            raise ValueError("boot initrd length differs from artifact")
    if args.guest_prefix:
        prefix = args.guest_prefix.read_bytes()
        result["guest_prefix"] = {"bytes": len(prefix), "sha256": digest(prefix),
                                  "matches_embedded": prefix == embedded[:len(prefix)]}
        if len(prefix) > len(embedded) or prefix != embedded[:len(prefix)]:
            raise ValueError("guest prefix differs from embedded archive")
    if args.guest_initrd:
        delivered = args.guest_initrd.read_bytes()
        result["guest_initrd"] = {"bytes": len(delivered), "sha256": digest(delivered),
                                   "matches_source": delivered == initrd_gz}
        if delivered != initrd_gz:
            raise ValueError("guest initrd differs from source")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
