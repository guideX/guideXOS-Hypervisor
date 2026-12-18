set pagination off
set confirm off
set print thread-events off
python
import gdb, os
out = os.environ['REFERENCE_OUT']
base = int(os.environ['REFERENCE_BASE'], 0)
mode = os.environ['REFERENCE_MODE']
inf = gdb.selected_inferior()
mask = (1 << 64) - 1
def get(name):
    return int(gdb.parse_and_eval('$' + name)) & mask
def put(name, value):
    gdb.execute('set $%s = 0x%x' % (name, value & mask), to_string=True)
def header(f):
    f.write('\t'.join(['step','pc','instruction','next_pc'] +
        ['r%d' % i for i in range(32)] + ['store_address','store_width','store_bytes']) + '\n')
def row(f, step, pc, raw, address=None, width=0):
    registers = [get('r%d' % i) for i in range(32)]
    store = ['-', '0', '-'] if not width else [
        format(address, 'x'), str(width), bytes(inf.read_memory(address, width)).hex()]
    f.write('\t'.join([str(step), format(pc, 'x'), format(raw, 'x'), format(get('pc'), 'x')] +
        [format(r, 'x') for r in registers] + store) + '\n')
if mode == 'probe':
    with open(out + '/qemu-probe.tsv', 'w') as f:
        header(f)
        step = 0
        for i in range(40):
            for scenario in range(6):
                for r in range(1, 32):
                    put('r%d' % r, 0x80000000a5a50000 ^ ((r * 0x9e3779b97f4a7c15) & mask))
                source, count = [(0,1),(1,0),(mask,0),(1<<63,(1<<63)-1),
                                 (1<<31,1<<63),((1<<63)-1,1<<63)][scenario]
                put('r30', source); put('r29', count); put('r1', source)
                put('r5', source); put('r6', count); put('r2', source); put('r3', count)
                pc = base + 4*i
                put('pc', pc)
                raw = int.from_bytes(bytes(inf.read_memory(pc, 4)), 'little')
                gdb.execute('si', to_string=True)
                row(f, step, pc, raw)
                step += 1
    print('QEMU probe steps=%d' % step)
    put('pc', int(gdb.parse_and_eval('&compare_probe_end')))
else:
    data = bytes((0x91 + 13*i) & 255 for i in range(4096))
    stack = bytes((0x25 + 5*i) & 255 for i in range(4096))
    inf.write_memory(base + 0x2000, data + stack)
    for r in range(1, 32): put('r%d' % r, 0)
    put('r3', base + 0x4000)
    put('pc', base)
    tag = '%x' % base
    with open(out + '/qemu-' + tag + '-initial-memory.bin', 'wb') as f:
        f.write(bytes(inf.read_memory(base + 0x2000, 8192)))
    with open(out + '/qemu-' + tag + '-initial-state.txt', 'w') as f:
        f.write('pc=%x\n' % get('pc'))
        for r in range(32): f.write('r%d=%x\n' % (r, get('r%d' % r)))
    widths = {0x29000000:1, 0x29400000:2, 0x29800000:4, 0x29c00000:8}
    stop = base + int(os.environ['REFERENCE_SIZE'])
    with open(out + '/qemu-' + tag + '-trace.tsv', 'w') as f:
        header(f)
        step = 0
        while get('pc') != stop:
            if step >= 4096: raise RuntimeError('Reference instruction budget exceeded')
            pc = get('pc')
            raw = int.from_bytes(bytes(inf.read_memory(pc, 4)), 'little')
            width = widths.get(raw & 0xffc00000, 0)
            address = None
            if width:
                imm = (raw >> 10) & 0xfff
                if imm & 0x800: imm -= 4096
                address = (get('r%d' % ((raw >> 5) & 31)) + imm) & mask
            gdb.execute('si', to_string=True)
            row(f, step, pc, raw, address, width)
            step += 1
    with open(out + '/qemu-' + tag + '-final-memory.bin', 'wb') as f:
        f.write(bytes(inf.read_memory(base + 0x2000, 8192)))
    with open(out + '/qemu-' + tag + '-final-state.txt', 'w') as f:
        f.write('pc=%x\nretired=%d\n' % (get('pc'), step))
        for r in range(32): f.write('r%d=%x\n' % (r, get('r%d' % r)))
    print('QEMU program steps=%d pc=%x checksum=%x' % (step, get('pc'), get('r7')))
end
disconnect
