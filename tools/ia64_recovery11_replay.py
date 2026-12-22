"""Replay authenticated RECOVERY10 state for RECOVERY11 qualification."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True

from ia64_recovery10_replay import IDENTITY

HASHES = {
    'post-mux2': '3E169DE2EF8770F3F6063B10004835E475A1A0CE5589C0FCDF4E348024C322DA',
    'qualified-replay': '0E2DFAC1B03F5DA64757A90F1416412132CB475756106924C2584CB4A807807D',
}


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--runner', type=Path, required=True)
    p.add_argument('--checkpoint', type=Path, required=True)
    p.add_argument('--identity', choices=HASHES, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--steps', type=int, required=True)
    p.add_argument('--stop-at-ip')
    p.add_argument('--checkpoint-out', action='store_true')
    p.add_argument('--probe-ip', action='append', default=[])
    args = p.parse_args()
    with args.checkpoint.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest().upper()
    if digest != HASHES[args.identity] or args.steps < 0:
        raise SystemExit('Invalid checkpoint identity or step bound')
    args.output.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    env['GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT'] = '1'
    cmd = [str(args.runner), str(args.checkpoint), '--memory-mib', '512',
           '--checkpoint-read', str(args.checkpoint), '--guest-identity', IDENTITY,
           '--post-checkpoint-cycles', str(args.steps),
           '--probe-ip-all', '0xa00000010000b8a0',
           '--probe-ip-all', '0xa00000010000b8b0',
           '--probe-event-log', str(args.output / 'events.txt'),
           '--dump-memory-range', '0x400b8a0', '16', str(args.output / 'rum-bundle.bin'),
           '--dump-memory-range', '0x1f44c000', '0x8a8184', str(args.output / 'initrd.bin'),
           '--dump-memory-range', '0x04cfa870', '0x20000', str(args.output / 'printk.bin')]
    for ip in args.probe_ip:
        cmd += ['--probe-ip-all', ip]
    if args.stop_at_ip:
        cmd += ['--stop-at-ip', args.stop_at_ip]
    if args.checkpoint_out:
        cmd += ['--continuation-checkpoint', str(args.output / 'continuation.gxcp')]
    with (args.output / 'runner.log').open('wb') as log:
        result = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env=env)
    (args.output / 'exit.txt').write_text(str(result.returncode) + '\n')
    print('Runner exit', result.returncode, 'Review terminal-state in runner.log')
    raise SystemExit(result.returncode)


if __name__ == '__main__':
    main()
