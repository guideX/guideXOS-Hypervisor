"""Generate and verify GNU IA-64 assembler vectors for RECOVERY11."""
import argparse
import json
import re
from pathlib import Path


def vectors():
    masks = list(range(64)) + [0x40, 0x100, 0x200000, 0x800000, 0xffffff]
    for mnemonic, opcode in [('rum', 5), ('sum', 4), ('rsm', 7), ('ssm', 6)]:
        for imm in masks:
            for qp in (0, 7, 63):
                yield f'(p{qp}) {mnemonic} {imm:#x}' if qp else f'{mnemonic} {imm:#x}', opcode, imm, qp
    yield '(p7) mov r8=psr.um', None, 0x2108000207, 7
    yield '(p7) mov psr.um=r8', None, 0x2148010007, 7


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--generate', type=Path)
    p.add_argument('--verify', type=Path)
    p.add_argument('--guest-log', type=Path)
    p.add_argument('--bundle', type=Path)
    args = p.parse_args()
    cases = list(vectors())
    if args.generate:
        text = '.text\n.explicit\n' + ''.join(
            '{ .mii\n ' + asm + '\n nop.i 0\n nop.i 0\n};;\n' for asm, *_ in cases)
        args.generate.write_text(text, encoding='ascii', newline='\n')
    if bool(args.guest_log) != bool(args.bundle):
        p.error('--guest-log and --bundle must be supplied together')
    if args.guest_log:
        data = args.bundle.read_bytes()
        assert data.hex() == '004000000500f0480010480000000008'
        packet = int.from_bytes(data, 'little')
        slots = [(packet >> (5 + 41*i)) & ((1 << 41)-1) for i in range(3)]
        assert slots[0] == 0x28000200 and (packet & 0x1e) == 0
        probes = {}
        for line in args.guest_log.read_text(errors='replace').splitlines():
            if '[IA64-PROBE-ALL]' not in line:
                continue
            d = dict(re.findall(r'(\w+)=(0x[0-9a-f]+|\d+)(?=\s|$)', line))
            key = (int(d['ip'], 0), int(d['slot']))
            probes.setdefault(key, d)
        ip = 0xa00000010000b8a0
        before, after = probes[ip, 0], probes[ip, 1]
        next_bundle = probes[ip+16, 0]
        assert int(before['psr'], 0) ^ int(after['psr'], 0) == 8
        assert int(after['psr'], 0) == int(before['psr'], 0) & ~8
        assert int(before['predicate_mask'], 0) & 1
        assert int(after['cycle']) == int(before['cycle']) + 1
        assert int(next_bundle['cycle']) == int(before['cycle']) + 3
        assert int(probes[ip, 2]['r15'], 0) == 1033
        assert int(next_bundle['psr'], 0) == int(after['psr'], 0)
        print(json.dumps({'bundle': data.hex(), 'slots': [hex(x) for x in slots],
              'predicate': 'p0', 'psr_before': before['psr'], 'psr_after': after['psr'],
              'cycle_before': before['cycle'], 'cycle_after': after['cycle'],
              'next': {'ip': hex(ip), 'slot': 1}, 'next_bundle': hex(ip+16)}, indent=2))
    if args.verify:
        data = args.verify.read_bytes()
        assert len(data) == 16 * len(cases), (len(data), len(cases))
        for i, (asm, opcode, imm, qp) in enumerate(cases):
            bundle = int.from_bytes(data[i*16:(i+1)*16], 'little')
            assert (bundle & 0x1e) == 0, (i, 'template', hex(bundle & 31))
            slot = (bundle >> 5) & ((1 << 41) - 1)
            expected = imm if opcode is None else (
                (opcode << 27) | ((imm & 0x1fffff) << 6) |
                (((imm >> 21) & 3) << 31) | (((imm >> 23) & 1) << 36) | qp)
            assert slot == expected, (i, asm, hex(slot), hex(expected))
        print(json.dumps({'bundles': len(cases), 'verified': len(cases)}, indent=2))


if __name__ == '__main__':
    main()
