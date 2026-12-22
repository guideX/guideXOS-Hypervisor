"""Replay an authenticated IA-64 checkpoint without overwriting evidence."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess

IDENTITY = (
    "R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;"
    "LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;"
    "INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B"
)
RECOVERY9_SHA256 = "75F702A8F1AD9C2FF94E4E7B1B52323C46C5476747038FE4911601483BC13167"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--runner", required=True, type=Path)
    parser.add_argument("--checkpoint", required=True, type=Path)
    parser.add_argument("--sha256", default=RECOVERY9_SHA256)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--steps", required=True, type=int)
    parser.add_argument("--probe-ip", action="append", default=[])
    parser.add_argument("--stop-at-ip")
    args = parser.parse_args()
    with args.checkpoint.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest().upper()
    if digest != args.sha256.upper():
        raise SystemExit("Checkpoint hash mismatch")
    if args.steps < 0:
        raise SystemExit("Steps must be nonnegative")
    args.output.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    env["GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT"] = "1"
    command = [
        str(args.runner), str(args.checkpoint), "--memory-mib", "512",
        "--checkpoint-read", str(args.checkpoint), "--guest-identity", IDENTITY,
        "--post-checkpoint-cycles", str(args.steps),
        "--continuation-checkpoint", str(args.output / "continuation.gxcp"),
        "--dump-memory-range", "0x1f44c000", "0x8a8184", str(args.output / "initrd.bin"),
        "--dump-memory-range", "0x04cfa870", "0x20000", str(args.output / "printk.bin"),
    ]
    for address in args.probe_ip:
        command.extend(["--probe-ip-all", address])
    if args.stop_at_ip:
        command.extend(["--stop-at-ip", args.stop_at_ip])
    if args.probe_ip:
        command.extend(["--probe-event-log", str(args.output / "events.txt")])
    with (args.output / "runner.log").open("wb") as log:
        result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, env=env)
    (args.output / "exit.txt").write_text(str(result.returncode) + "\n")
    print("Runner exit:", result.returncode, "Review terminal-state in runner.log.")
    raise SystemExit(result.returncode)


if __name__ == "__main__":
    main()
