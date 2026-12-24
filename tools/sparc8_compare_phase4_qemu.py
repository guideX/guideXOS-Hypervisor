"""Compare SPARC8-4 production checkpoints with QEMU LEON3.

The input ELF must be assembled from tests/fixtures/sparc8_icc_branches.S
with GNU Binutils for SPARC V8 and linked at 0x1000.  This compares the
selected CC-setting arithmetic/logical instructions and every Bicc condition,
ICC combination, and annul mode through QEMU's GDB remote stub.
"""
import argparse
import json
import socket
import subprocess
import sys
import time

from sparc8_compare_qemu import Remote


OPS = [
    (0x10, 3), (0x14, 4), (0x11, 5), (0x15, 6),
    (0x12, 7), (0x16, 8), (0x13, 9), (0x17, 10),
]


def reserve_port():
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        return reservation.getsockname()[1]


def start_qemu(qemu, elf, memory="128M"):
    port = reserve_port()
    flags = subprocess.CREATE_NO_WINDOW if hasattr(subprocess, "CREATE_NO_WINDOW") else 0
    process = subprocess.Popen(
        [qemu, "-M", "leon3_generic", "-cpu", "LEON3", "-m", memory,
         "-display", "none", "-serial", "none", "-monitor", "none", "-S",
         "-gdb", f"tcp:127.0.0.1:{port}", "-kernel", elf],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, creationflags=flags)
    deadline = time.monotonic() + 20
    while True:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=1)
            break
        except OSError:
            if process.poll() is not None or time.monotonic() >= deadline:
                error = process.stderr.read().decode(errors="replace") if process.poll() is not None else "timeout"
                process.kill()
                process.wait()
                raise RuntimeError(f"QEMU failed to start: {error}")
            time.sleep(0.1)
    remote = Remote(sock)
    remote.command("qSupported:multiprocess+;xmlRegisters=sparc")
    remote.command("qXfer:features:read:target.xml:0,fff")
    return process, sock, remote


def stop_qemu(process, sock):
    sock.close()
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
    process.stderr.close()


def read_checkpoint(remote):
    pc = remote.read(68)
    tbr = remote.read(67)
    return {
        "pc": pc,
        "npc": remote.read(69),
        "psr": remote.read(65) & 0x00F03FFF,
        "tbr": tbr,
        "fault": pc == tbr and (tbr & 0xFFF) != 0,
        "g5": remote.read(5),
    }


def compare_checkpoint(remote, name, step, expected, reg, extra_regs=()):
    actual = read_checkpoint(remote)
    wanted = {
        "pc": expected["pc"],
        "npc": expected["npc"],
        "psr": expected["psr"] & 0x00F03FFF,
        "tbr": expected["tbr"],
        "fault": expected["fault"],
        "g5": expected["regs"][5],
    }
    if reg is not None:
        actual["result"] = remote.read(reg)
        wanted["result"] = expected["regs"][reg]
    for index in extra_regs:
        actual[f"r{index}"] = remote.read(index)
        wanted[f"r{index}"] = expected["regs"][index]
    if actual != wanted:
        raise AssertionError(f"{name} step {step}: production={wanted}, QEMU={actual}")


def set_base(remote, initial):
    remote.write(65, initial["psr"])
    remote.write(67, initial["tbr"])
    remote.write(68, initial["pc"])
    remote.write(69, initial["npc"])
    remote.write(5, initial["regs"][5])


def branch_taken(condition, icc):
    n, z, v, c = bool(icc & 8), bool(icc & 4), bool(icc & 2), bool(icc & 1)
    signed_less = n != v
    return [
        False, z, z or signed_less, signed_less,
        c or z, c, n, v,
        True, not z, not (z or signed_less), not signed_less,
        not (c or z), not c, not n, not v,
    ][condition]


def load_trace(production):
    output = subprocess.check_output([production, "--phase4-trace"], text=True)
    records = {}
    for line in output.splitlines():
        if line.startswith("TRACE "):
            record = json.loads(line[6:])
            records.setdefault(record["case"], {})[record["step"]] = record
    if not records:
        raise RuntimeError("Production executable returned no phase4 trace records")
    return records


def run(args):
    records = load_trace(args.production)
    process, sock, remote = start_qemu(args.qemu, args.elf)
    arithmetic_checkpoints = 0
    branch_checkpoints = 0
    try:
        for name, points in records.items():
            initial = points[0]
            set_base(remote, initial)
            if name.startswith("cc_reg_") or name.startswith("cc_imm_"):
                parts = name.split("_")
                op3 = int(parts[2])
                op_index = [op for op, _ in OPS].index(op3)
                reg = OPS[op_index][1]
                remote.write(1, initial["regs"][1])
                remote.write(2, initial["regs"][2])
                stop = remote.command("s")
                if not stop.startswith(("S", "T")):
                    raise RuntimeError(f"Unexpected QEMU stop for {name}: {stop}")
                compare_checkpoint(remote, name, 1, points[1], reg, (1, 2))
                arithmetic_checkpoints += 1
            elif name.startswith("bicc_"):
                _, condition_text, icc_text, annul_text = name.split("_")
                condition = int(condition_text)
                icc = int(icc_text)
                annul = annul_text == "a1"
                skipped = annul and (condition == 8 or not branch_taken(condition, icc))
                checkpoint_steps = (2,) if skipped else (1, 2)
                for step in checkpoint_steps:
                    stop = remote.command("s")
                    if not stop.startswith(("S", "T")):
                        raise RuntimeError(f"Unexpected QEMU stop for {name} step {step}: {stop}")
                    compare_checkpoint(remote, name, step, points[step], None)
                    branch_checkpoints += 1
            elif name.startswith("fault_"):
                continue
            else:
                raise RuntimeError(f"Unknown trace case: {name}")
    finally:
        stop_qemu(process, sock)

    fault_process, fault_sock, fault_remote = start_qemu(args.qemu, args.fault_elf, "16K")
    fault_checkpoints = 0
    try:
        for name in ("fault_executing", "fault_annulled"):
            points = records[name]
            set_base(fault_remote, points[0])
            fault_remote.write(1, points[0]["regs"][1])
            for reg in (2, 17, 18):
                fault_remote.write(reg, points[0]["regs"][reg])
            checkpoint_steps = (1, 2) if name == "fault_executing" else (2,)
            for step in checkpoint_steps:
                stop = fault_remote.command("s")
                if not stop.startswith(("S", "T")):
                    raise RuntimeError(f"Unexpected QEMU stop for {name} step {step}: {stop}")
                compare_checkpoint(fault_remote, name, step, points[step], None, (1, 2, 17, 18))
                fault_checkpoints += 1
    finally:
        stop_qemu(fault_process, fault_sock)
    print(f"PASS: QEMU matched {arithmetic_checkpoints} CC operation checkpoints and "
          f"{branch_checkpoints} Bicc branch/delay checkpoints and {fault_checkpoints} "
          f"fault-path checkpoints across {len(records)} cases")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--fault-elf", required=True)
    parser.add_argument("--production", required=True)
    args = parser.parse_args()
    run(args)


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise
