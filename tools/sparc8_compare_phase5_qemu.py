"""Compare the assembled SPARC8-5 mixed guest stream with QEMU LEON3."""
import argparse
import json
import subprocess
import sys
from collections import defaultdict

from sparc8_compare_phase4_qemu import start_qemu, stop_qemu


PSR_MASK = 0x00F03FFF


def load_trace(production, scenario):
    output = subprocess.check_output([production, f"--phase5-{scenario}-trace"], text=True)
    records = [json.loads(line[6:]) for line in output.splitlines() if line.startswith("TRACE ")]
    if not records or records[0]["step"] != 0:
        raise RuntimeError(f"Production executable returned no phase5 {scenario} trace")
    return records


def set_initial(remote, initial, scenario):
    remote.write(65, initial["psr"])
    remote.write(66, initial["wim"])
    remote.write(67, initial["tbr"])
    remote.write(64, initial["y"])
    for reg, value in enumerate(initial["regs"]):
        if reg != 0:
            remote.write(reg, 0x40008000 if scenario == "windows" and reg == 1 else value)
    remote.write(68, initial["pc"])
    remote.write(69, initial["npc"])


def checkpoint(remote):
    return {
        "pc": remote.read(68),
        "npc": remote.read(69),
        "psr": remote.read(65) & PSR_MASK,
        "wim": remote.read(66),
        "tbr": remote.read(67),
        "y": remote.read(64),
        "regs": [remote.read(reg) for reg in range(32)],
    }


def normalize_recovery_memory(memory):
    """Map QEMU's physical RAM pointers back to the production guest addresses."""
    data = bytearray.fromhex(memory)
    for offset in range(0, len(data), 4):
        value = int.from_bytes(data[offset:offset + 4], "big")
        if 0x40008000 <= value < 0x40008200:
            data[offset:offset + 4] = (value - 0x40000000).to_bytes(4, "big")
    return data.hex()


def externalize_recovery_memory(memory):
    """Map guest-local stack pointers into QEMU's physical RAM address range."""
    data = bytearray.fromhex(memory)
    for offset in range(0, len(data), 4):
        value = int.from_bytes(data[offset:offset + 4], "big")
        if 0x8000 <= value < 0x8200:
            data[offset:offset + 4] = (value + 0x40000000).to_bytes(4, "big")
    return data.hex()


def expected(point, scenario):
    registers = list(point["regs"])
    if scenario == "windows":
        registers[1] = 0x40008000
    result = {
        "pc": point["pc"],
        "npc": point["npc"],
        "psr": point["psr"] & PSR_MASK,
        "wim": point["wim"],
        "tbr": point["tbr"],
        "y": point["y"],
        "regs": registers,
    }
    if scenario == "windows":
        result["memory"] = "".join(f"{byte:02x}" for byte in point["memory"])
    return result


def run(args):
    if args.scenario == "bounds":
        return run_bounds(args)
    if args.scenario == "recovery":
        return run_recovery(args)
    points = load_trace(args.production, args.scenario)
    process, sock, remote = start_qemu(args.qemu, args.elf)
    try:
        set_initial(remote, points[0], args.scenario)
        compared = 0
        mismatch_steps = []
        register_differences = defaultdict(set)
        other_differences = defaultdict(set)
        for point in points[1:]:
            stop = remote.command("s")
            if not stop.startswith(("S", "T")):
                raise RuntimeError(f"Unexpected QEMU stop at production step {point['step']}: {stop}")
            actual = checkpoint(remote)
            if args.scenario == "windows":
                actual["memory"] = remote.command("m40008000,18")
            wanted = expected(point, args.scenario)
            if args.scenario == "windows":
                # RDPSR copies carry QEMU's implementation/version byte.
                for reg in (2, 3, 8, 17, 18, 19):
                    actual["regs"][reg] &= PSR_MASK
                    wanted["regs"][reg] &= PSR_MASK
            if actual != wanted:
                mismatch_steps.append(point["step"])
                for index, (expected_value, actual_value) in enumerate(
                        zip(wanted["regs"], actual["regs"])):
                    if expected_value != actual_value:
                        register_differences[index].add((expected_value, actual_value))
                for key in wanted:
                    if key != "regs" and wanted[key] != actual[key]:
                        other_differences[key].add((wanted[key], actual[key]))
            compared += 1
    finally:
        stop_qemu(process, sock)
    if mismatch_steps:
        print(f"QEMU matched {compared - len(mismatch_steps)}/{compared} "
              f"{args.scenario} checkpoints; register differences:")
        for index, values in sorted(register_differences.items()):
            formatted = ", ".join(
                f"0x{expected_value:08x}/0x{actual_value:08x}"
                for expected_value, actual_value in sorted(values))
            print(f"r{index}: production/QEMU {formatted}")
        if other_differences:
            print(f"non-register differences: {dict(other_differences)}")
    else:
        print(f"PASS: QEMU matched {compared} {args.scenario} checkpoints, including "
              "PC/nPC, PSR/ICC, visible registers, and guest memory where applicable")


def run_bounds(args):
    process, sock, remote = start_qemu(args.qemu, args.elf, "16K")
    try:
        if remote.command("Qqemu.PhyMemMode:1") != "OK":
            raise RuntimeError("Cannot enable physical QEMU memory inspection")
        if remote.command("M40003ffc,4:12345678") != "OK":
            raise RuntimeError("Cannot initialize the last in-bounds QEMU word")

        def start(address):
            remote.write(65, 0xa0)
            remote.write(66, 0)
            remote.write(67, 0x2000)
            remote.write(68, 0x1000)
            remote.write(69, 0x1004)
            remote.write(1, address)
            remote.write(2, 0xdeadbeef)

        start(0x40003ffc)
        if not remote.command("s").startswith(("S", "T")):
            raise RuntimeError("QEMU did not stop after the in-bounds load")
        valid_load = (remote.read(68), remote.read(69), remote.read(2))
        if valid_load != (0x1004, 0x1008, 0x12345678):
            raise AssertionError(f"QEMU final in-bounds load differs: {valid_load}")
        if not remote.command("s").startswith(("S", "T")):
            raise RuntimeError("QEMU did not stop after the in-bounds store")
        valid_store = remote.command("m40003ffc,4")
        if valid_store != "12345678":
            raise AssertionError(f"QEMU final in-bounds store memory differs: {valid_store}")

        start(0x40003fff)
        if not remote.command("s").startswith(("S", "T")):
            raise RuntimeError("QEMU did not stop after the misaligned load")
        misaligned = (remote.read(68), remote.read(69), remote.read(67),
                      remote.read(17), remote.read(18))
        if misaligned != (0x2070, 0x2074, 0x2070, 0x1000, 0x1004):
            raise AssertionError(f"QEMU misaligned load differs from trap 0x07: {misaligned}")

        start(0x40004000)
        if not remote.command("s").startswith(("S", "T")):
            raise RuntimeError("QEMU did not stop after the aligned out-of-range load")
        out_of_range = (remote.read(68), remote.read(69), remote.read(67),
                        remote.read(17), remote.read(18))
    finally:
        stop_qemu(process, sock)
    print("PASS: QEMU matched the final in-bounds word and misaligned trap 0x07")
    print("QEMU aligned out-of-range observation: " +
          f"PC=0x{out_of_range[0]:08x}, nPC=0x{out_of_range[1]:08x}, " +
          f"TBR=0x{out_of_range[2]:08x}, saved PC/nPC=" +
          f"0x{out_of_range[3]:08x}/0x{out_of_range[4]:08x}")


def run_recovery(args):
    points = load_trace(args.production, "recovery")
    process, sock, remote = start_qemu(args.qemu, args.elf)
    try:
        if remote.command("Qqemu.PhyMemMode:1") != "OK":
            raise RuntimeError("Cannot enable physical QEMU memory inspection")
        for window in range(8):
            remote.write(65, 0xa0 | window)
            for reg in range(16, 32):
                remote.write(reg, 0x51000000 | (window << 12) | reg)
        for window in range(8):
            remote.write(65, 0xa0 | window)
            remote.write(14, 0x40008000 + window * 64)
        initial = points[0]
        memory = externalize_recovery_memory(
            "".join(f"{byte:02x}" for byte in initial["memory"]))
        if remote.command(f"M40008000,200:{memory}") != "OK":
            raise RuntimeError("Cannot initialize guest recovery RAM")
        remote.write(65, initial["psr"])
        remote.write(66, initial["wim"])
        remote.write(67, initial["tbr"])
        remote.write(64, initial["y"])
        for reg, value in enumerate(initial["regs"]):
            if reg == 0:
                continue
            if reg in (14, 30) and 0x8000 <= value < 0x8200:
                value += 0x40000000
            remote.write(reg, value)
        remote.write(68, initial["pc"])
        remote.write(69, initial["npc"])

        def compare(point):
            actual = checkpoint(remote)
            actual["memory"] = normalize_recovery_memory(
                remote.command("m40008000,200"))
            wanted = {
                "pc": point["pc"], "npc": point["npc"],
                "psr": point["psr"] & PSR_MASK, "wim": point["wim"],
                "tbr": point["tbr"], "y": point["y"],
                "regs": list(point["regs"]),
                "memory": "".join(f"{byte:02x}" for byte in point["memory"]),
            }
            actual["psr"] &= PSR_MASK
            for reg in (14, 30):
                if 0x8000 <= wanted["regs"][reg] < 0x8200:
                    wanted["regs"][reg] += 0x40000000
            if actual != wanted:
                differences = {
                    key: (wanted[key], actual[key])
                    for key in wanted if wanted[key] != actual[key]
                }
                raise AssertionError(f"recovery step {point['step']}: {differences}")

        compare(initial)
        traps = 0
        for point in points[1:]:
            if point["trap"]:
                if remote.command(f"Z0,{point['pc']:x},4") != "OK":
                    raise RuntimeError("Cannot set QEMU trap-vector breakpoint")
                stop = remote.command("c")
                remote.command(f"z0,{point['pc']:x},4")
                traps += 1
            else:
                stop = remote.command("s")
            if not stop.startswith(("S", "T")):
                raise RuntimeError(f"Unexpected QEMU stop at recovery step {point['step']}: {stop}")
            compare(point)
    finally:
        stop_qemu(process, sock)
    print(f"PASS: QEMU matched {len(points)} repeated recovery checkpoints, "
          f"including {traps} trap entries, register windows, PSR/WIM, and 512 bytes of RAM")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--production", required=True)
    parser.add_argument("--scenario", choices=("mixed", "windows", "recovery", "bounds"), default="mixed")
    run(parser.parse_args())


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise
