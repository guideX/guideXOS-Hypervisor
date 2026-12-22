"""Compare production SPARC8-3 traces with independently executing QEMU LEON3.

Build sparc8_recovery.S with GNU as -Av8 -I tests/fixtures and link at 0x1000.
The reference machine uses its RAM at 0x40008000 for stack and word accesses.
"""
import argparse
import json
import socket
import subprocess
import tempfile
import time

from sparc8_compare_qemu import Remote


def compare(args, name, records):
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    process = subprocess.Popen(
        [args.qemu, "-M", "leon3_generic", "-cpu", "LEON3", "-m", "128M",
         "-display", "none", "-serial", "none", "-monitor", "none", "-S",
         "-gdb", f"tcp:127.0.0.1:{port}", "-kernel", args.elf],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    try:
        deadline = time.monotonic() + 20
        while True:
            try:
                sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("QEMU did not start")
                time.sleep(0.1)
        with sock:
            remote = Remote(sock)
            remote.command("qSupported:multiprocess+;xmlRegisters=sparc")
            remote.command("qXfer:features:read:target.xml:0,fff")
            for window in range(8):
                remote.write(65, 0xa0 | window)
                for reg in range(16, 32):
                    remote.write(reg, 0x10000000 + window * 0x100 + reg)
            if name in ("overflow", "underflow"):
                remote.write(65, 0xa0 | (6 if name == "overflow" else 0))
                remote.write(14, 0x40008000)
            initial = records[0]
            remote.write(65, initial["psr"])
            for reg in range(1, 32):
                remote.write(reg, initial["regs"][reg])
            for reg, key in [(66, "wim"), (67, "tbr"), (64, "y"), (68, "pc"), (69, "npc")]:
                remote.write(reg, initial[key])
            # SPARC's virtual debug reads synthesize stack frames from live
            # windows. Physical mode observes the actual RAM written by ST.
            if remote.command("Qqemu.PhyMemMode:1") != "OK":
                raise RuntimeError("Cannot enable physical memory inspection")
            data = bytes(initial["memory"]).hex()
            if remote.command(f"M40008000,40:{data}") != "OK":
                raise RuntimeError("Cannot initialize reference RAM")
            for step, wanted in enumerate(records):
                actual = remote.state()
                ram = remote.command("m40008000,40")
                actual["memory"] = list(bytes.fromhex(ram))
                actual["psr"] &= 0x00f03fff
                expected = {k: v for k, v in wanted.items() if k not in ("case", "step")}
                expected["psr"] &= 0x00f03fff
                # QEMU's do_wrtba writes the entire value, including TT.
                # V8 preserves TT on WRTBR. Check this known difference
                # explicitly and compare the remaining architectural state.
                if name == "wrtbr" and step == 1:
                    if actual["tbr"] != 0x34567000 or expected["tbr"] != 0x345673a0:
                        raise AssertionError("Unexpected WRTBR reference behavior")
                    actual["tbr"] = expected["tbr"]
                # PSR implementation/version bits are implementation-defined.
                if name == "rdpsr" and step == 1:
                    actual["regs"][2] &= 0x00f03fff
                    expected["regs"] = expected["regs"].copy()
                    expected["regs"][2] &= 0x00f03fff
                if actual != expected:
                    diff = {k: (expected[k], actual[k]) for k in actual if actual[k] != expected[k]}
                    raise AssertionError(f"{name} step {step}: production/QEMU {diff}")
                if step == len(records) - 1:
                    break
                trap_steps = {"user_rdpsr": 0, "user_wim": 0, "invalid_cwp": 0,
                              "overflow": 0, "underflow": 0, "jmpl_align": 0,
                              "delay_trap": 1, "rett_supervisor": 0, "rett_user": 0}
                if trap_steps.get(name) == step:
                    vector = records[step + 1]["pc"]
                    if remote.command(f"Z0,{vector:x},4") != "OK":
                        raise RuntimeError("Cannot set trap breakpoint")
                    stop = remote.command("c")
                    remote.command(f"z0,{vector:x},4")
                else:
                    stop = remote.command("s")
                if not stop.startswith(("S", "T")):
                    raise RuntimeError(f"Unexpected QEMU stop: {stop}")
            print(f"{name}: {len(records)} checkpoints matched")
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        process.stderr.close()


def main():
    parser = argparse.ArgumentParser()
    for option in ("qemu", "elf"):
        parser.add_argument("--" + option, required=True)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--production")
    source.add_argument("--trace-file")
    parser.add_argument("--observe-rett-errors", action="store_true")
    args = parser.parse_args()
    if args.trace_file:
        with open(args.trace_file, encoding="utf-8") as trace:
            output = trace.read()
    else:
        output = subprocess.check_output([args.production, "--phase3-trace"], text=True)
    cases = {}
    for line in output.splitlines():
        if line.startswith("TRACE "):
            record = json.loads(line[6:])
            cases.setdefault(record["case"], []).append(record)
    if not cases:
        raise RuntimeError("No production checkpoints")
    for name, records in cases.items():
        compare(args, name, records)
    print(f"PASS: {len(cases)} scenarios, {sum(map(len, cases.values()))} checkpoints")
    if args.observe_rett_errors:
        observe_rett_errors(args)


def observe_rett_errors(args):
    # QEMU's RETT implementation does not expose all V8 error-mode details.
    # Record its behavior without treating it as architectural agreement.
    for name, psr, wim, target in [
        ("user", 0x00, 0, 0x3100), ("window", 0x80, 2, 0x3100),
        ("alignment", 0x80, 0, 0x3101), ("priority", 0x00, 2, 0x3101),
    ]:
        with socket.socket() as reservation:
            reservation.bind(("127.0.0.1", 0))
            port = reservation.getsockname()[1]
        diagnostic_file = tempfile.TemporaryFile()
        process = subprocess.Popen(
            [args.qemu, "-M", "leon3_generic", "-cpu", "LEON3", "-m", "128M",
             "-display", "none", "-serial", "none", "-monitor", "none", "-S",
             "-gdb", f"tcp:127.0.0.1:{port}", "-kernel", args.elf],
            stdout=subprocess.DEVNULL, stderr=diagnostic_file,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            deadline = time.monotonic() + 20
            while True:
                try:
                    sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                    break
                except OSError:
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("QEMU did not start")
                    time.sleep(0.1)
            with sock:
                remote = Remote(sock)
                remote.command("qSupported:multiprocess+;xmlRegisters=sparc")
                remote.command("qXfer:features:read:target.xml:0,fff")
                for reg, value in [(65, psr), (66, wim), (67, 0x23a0),
                                   (17, 0x3000), (18, target), (68, 0x2620), (69, 0x2624)]:
                    remote.write(reg, value)
                try:
                    remote.command("s")  # JMPL
                    sock.settimeout(5)
                    stop = remote.command("s")
                    print(f"RETT {name}: {stop}, state={remote.state()}")
                except (RuntimeError, OSError):
                    killed = False
                    try:
                        process.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()
                        killed = True
                    diagnostic_file.seek(0)
                    diagnostic = diagnostic_file.read(4096).decode(errors="replace").splitlines()
                    status = "terminated after timeout" if killed else f"exited {process.returncode}"
                    print(f"RETT {name}: QEMU {status}: "
                          f"{diagnostic[0] if diagnostic else 'no diagnostic'}")
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
            diagnostic_file.close()


if __name__ == "__main__":
    main()
