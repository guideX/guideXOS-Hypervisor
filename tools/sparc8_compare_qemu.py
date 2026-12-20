"""Compare production VM checkpoints with QEMU's SPARC32 GDB stub.

Build the fixture with GNU as -32 -Av8 and ld -m elf32_sparc -Ttext=0x1000.
Run with --qemu, --elf and --production pointing to the resulting executables.
"""
import argparse
import json
import socket
import subprocess
import time


class Remote:
    def __init__(self, sock):
        self.sock = sock
        self.sock.settimeout(20)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def byte(self):
        value = self.sock.recv(1)
        if not value:
            raise RuntimeError("QEMU closed the debugger connection")
        return value

    def command(self, text):
        data = text.encode("ascii")
        self.sock.sendall(b"$" + data + b"#" + f"{sum(data) & 255:02x}".encode())
        while self.byte() != b"$":
            pass
        payload = bytearray()
        while (c := self.byte()) != b"#":
            payload.extend(c)
        checksum = self.byte() + self.byte()
        if int(checksum, 16) != sum(payload) & 255:
            raise RuntimeError("Invalid debugger packet checksum")
        self.sock.sendall(b"+")
        return payload.decode("ascii")

    def read(self, reg):
        result = self.command(f"p{reg:x}")
        if len(result) != 8:
            raise RuntimeError(f"Cannot read register {reg}: {result}")
        return int(result, 16)

    def write(self, reg, value):
        result = self.command(f"P{reg:x}={value & 0xffffffff:08x}")
        if result != "OK":
            raise RuntimeError(f"Cannot write register {reg}: {result}")

    def state(self):
        return dict(pc=self.read(68), npc=self.read(69), psr=self.read(65),
                    wim=self.read(66), tbr=self.read(67), y=self.read(64),
                    regs=[self.read(i) for i in range(32)])


CASES = [
    ("nested", 0, 0x1000, 0x1004, 0, True, 4, None),
    ("restore_wrap", 7, 0x100c, 0x1010, 0, True, 1, None),
    ("overflow_supervisor", 0, 0x1100, 0x1120, 0x80, True, 3, 0x2050),
    ("overflow_user", 0, 0x1100, 0x1120, 0x80, False, 3, 0x2050),
    ("underflow_supervisor", 7, 0x1104, 0x1120, 1, True, 3, 0x2060),
    ("underflow_user", 7, 0x1104, 0x1120, 1, False, 3, 0x2060),
]


def compare_case(args, case, expected):
    name, cwp, pc, npc, wim, supervisor, steps, vector = case
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    flags = subprocess.CREATE_NO_WINDOW if hasattr(subprocess, "CREATE_NO_WINDOW") else 0
    process = subprocess.Popen(
        [args.qemu, "-M", "leon3_generic", "-cpu", "LEON3", "-m", "128M",
         "-display", "none", "-serial", "none", "-monitor", "none", "-S",
         "-gdb", f"tcp:127.0.0.1:{port}", "-kernel", args.elf],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, creationflags=flags)
    try:
        deadline = time.monotonic() + 20
        while True:
            try:
                sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("QEMU failed to start: " +
                                       (process.stderr.read().decode(errors="replace")
                                        if process.poll() is not None else "timeout"))
                time.sleep(0.1)
        with sock:
            remote = Remote(sock)
            remote.command("qSupported:multiprocess+;xmlRegisters=sparc")
            remote.command("qXfer:features:read:target.xml:0,fff")
            for window in range(8):
                remote.write(65, 0xa0 | window)
                for reg in range(16, 32):
                    remote.write(reg, 0x10000000 + window * 0x100 + reg)
            for reg in range(1, 8):
                remote.write(reg, 0x20000000 + reg)
            for reg, value in [(65, 0x00a00020 | (0x80 if supervisor else 0) | cwp),
                               (66, wim), (67, 0x23a0), (64, 0x12345678),
                               (68, pc), (69, npc)]:
                remote.write(reg, value)
            for step in range(steps + 1):
                actual = remote.state()
                wanted = expected[(name, step)]
                # PSR implementation/version bits are specific to the CPU model.
                actual["psr"] &= 0x00f03fff
                wanted["psr"] &= 0x00f03fff
                if actual != wanted:
                    differences = {key: (wanted[key], actual[key]) for key in actual
                                   if wanted[key] != actual[key]}
                    raise AssertionError(f"{name} step {step}: production/QEMU {differences}")
                print(f"{name} step {step}: PC={actual['pc']:08x} "
                      f"nPC={actual['npc']:08x} CWP={actual['psr'] & 31} "
                      f"PSR={actual['psr']:08x} WIM={actual['wim']:08x} TBR={actual['tbr']:08x}")
                if step == steps:
                    break
                if vector is not None and step == 0:
                    if remote.command(f"Z0,{vector:x},4") != "OK":
                        raise RuntimeError("Cannot set trap vector breakpoint")
                    stop = remote.command("c")
                    remote.command(f"z0,{vector:x},4")
                else:
                    stop = remote.command("s")
                if not stop.startswith(("S", "T")):
                    raise RuntimeError(f"Unexpected QEMU stop: {stop}")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        process.stderr.close()


def observe_error_mode(args, pc, wim, trap_type):
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    flags = subprocess.CREATE_NO_WINDOW if hasattr(subprocess, "CREATE_NO_WINDOW") else 0
    process = subprocess.Popen(
        [args.qemu, "-M", "leon3_generic", "-cpu", "LEON3", "-m", "128M",
         "-display", "none", "-serial", "none", "-monitor", "none", "-S",
         "-gdb", f"tcp:127.0.0.1:{port}", "-kernel", args.elf],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, creationflags=flags)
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
            for reg, value in [(65, 0x80 | (7 if trap_type == 6 else 0)), (66, wim), (67, 0x23a0),
                               (68, pc), (69, 0x1120)]:
                remote.write(reg, value)
            try:
                stop = remote.command("c")
                raise AssertionError(f"QEMU unexpectedly returned {stop}")
            except (RuntimeError, ConnectionResetError):
                pass
        _, stderr = process.communicate(timeout=10)
        message = stderr.decode(errors="replace")
        if f"Trap 0x{trap_type:02x}" not in message or "interrupts disabled" not in message:
            raise AssertionError(f"Unexpected QEMU error-mode result: {message[:500]}")
        print(f"ET-clear TT={trap_type:02x}: QEMU terminates with {message.splitlines()[0]}")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        process.stderr.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--production", required=True)
    parser.add_argument("--observe-error-mode", action="store_true")
    args = parser.parse_args()
    output = subprocess.check_output([args.production, "--reference-trace"], text=True)
    records = [json.loads(line[6:]) for line in output.splitlines() if line.startswith("TRACE ")]
    expected = {(record.pop("case"), record.pop("step")): record for record in records}
    for case in CASES:
        compare_case(args, case, expected)
    print(f"PASS: {len(CASES)} scenarios, {len(records)} checkpoints")
    if args.observe_error_mode:
        observe_error_mode(args, 0x1100, 0x80, 5)
        observe_error_mode(args, 0x1104, 1, 6)


if __name__ == "__main__":
    main()
