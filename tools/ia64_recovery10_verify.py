"""Verify the authentic mux2 probe and optional GNU assembler vectors."""
import argparse
import json
from pathlib import Path
import re


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", required=True, type=Path)
    parser.add_argument("--bundle", required=True, type=Path)
    parser.add_argument("--assembled-bundles", type=Path)
    args = parser.parse_args()
    lines = args.log.read_text(errors="replace").splitlines()

    def probe(ip, slot):
        for line in lines:
            if f"[IA64-PROBE-ALL] ip={ip} slot={slot} " in line:
                return dict(re.findall(r"(\w+)=(0x[0-9a-f]+|\d+)(?=\s|$)", line))
        raise ValueError(f"Missing probe {ip} slot {slot}")

    before = probe("0xa0000001003d9830", 2)
    after = probe("0xa0000001003d9840", 0)
    bundle = args.bundle.read_bytes()
    assert len(bundle) == 16
    bits = int.from_bytes(bundle, "little")
    raw = (bits >> (5 + 2 * 41)) & ((1 << 41) - 1)
    assert raw == 0xeeae150780
    assert (raw >> 6) & 127 == 30 and (raw >> 13) & 127 == 40
    assert raw & 63 == 0
    imm = (raw >> 20) & 255
    source = int(before["r40"], 16)
    # Select bytes independently using the Intel manual's selector pairs.
    data = source.to_bytes(8, "little")
    expected = bytes(data[2 * ((imm >> (2 * (i // 2))) & 3) + i % 2]
                     for i in range(8))
    result = int(after["r30"], 16)
    assert result == int.from_bytes(expected, "little")
    assert int(before["r40"], 16) == int(after["r40"], 16)
    assert ((int(before["gr_nat_mask"], 16) >> 40) & 1) == (
        (int(after["gr_nat_mask"], 16) >> 30) & 1)
    assert int(after["cycle"]) == int(before["cycle"]) + 1
    if args.assembled_bundles:
        assembled = args.assembled_bundles.read_bytes()
        assert len(assembled) == 256 * 16
        for imm8 in range(256):
            packet = int.from_bytes(assembled[16*imm8:16*imm8+16], "little")
            slot = (packet >> 87) & ((1 << 41) - 1)
            assert slot == ((raw & ~((255 << 20) | 63)) | (imm8 << 20) | 7)
    print(json.dumps({
        "bundle": bundle.hex(), "slot": 2, "raw": hex(raw), "predicate": "p0",
        "immediate": hex(imm), "source": hex(source), "expected": hex(int.from_bytes(expected, "little")),
        "actual": hex(result), "source_nat": (int(before["gr_nat_mask"], 16) >> 40) & 1,
        "destination_nat": (int(after["gr_nat_mask"], 16) >> 30) & 1,
        "cycle_before": int(before["cycle"]), "cycle_after": int(after["cycle"]),
        "assembler_vectors": 256 if args.assembled_bundles else None,
    }, indent=2))


if __name__ == "__main__":
    main()
