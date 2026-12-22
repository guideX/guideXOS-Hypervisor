"""Generate and check PowerPC64 MULLD references using Keystone, Capstone and QEMU."""
import argparse
import csv
import random
import struct
from pathlib import Path
import capstone
import keystone

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--directory", required=True, type=Path)
    parser.add_argument("--actual", type=Path)
    parser.add_argument("--gnu-binary", type=Path)
    parser.add_argument("--fixture", type=Path)
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    assembler = keystone.Ks(keystone.KS_ARCH_PPC, keystone.KS_MODE_PPC64 | keystone.KS_MODE_BIG_ENDIAN)
    dis = capstone.Cs(capstone.CS_ARCH_PPC, capstone.CS_MODE_64 | capstone.CS_MODE_BIG_ENDIAN)
    def word(s):
        if s.startswith("mulldo"):
            base = s.replace("mulldo", "mulld", 1)
            raw, _ = assembler.asm(base)
            return (int.from_bytes(bytes(raw), "big") | (1 << 10)).to_bytes(4, "big")
        raw, _ = assembler.asm(s)
        assert len(raw) == 4, s
        return bytes(raw)
    enc = []
    for oe in range(2):
        for rc in range(2):
            name = ("mulldo" if oe else "mulld") + ("." if rc else "")
            for rt in range(32):
                asm = f"{name} {rt},{31-rt},5"
                raw = word(asm)
                expected = (31 << 26) | (rt << 21) | ((31-rt) << 16) | (5 << 11) | (oe << 10) | (233 << 1) | rc
                assert int.from_bytes(raw, "big") == expected, asm
                decoded = list(dis.disasm(raw, 0))
                if not oe:
                    assert len(decoded) == 1 and decoded[0].mnemonic == name, asm
                enc.append((asm, raw.hex(), decoded[0].mnemonic + " " + decoded[0].op_str if decoded else "GNU required"))
    with (args.directory / "encodings.csv").open("w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(("assembly", "word", "disassembly"))
        w.writerows(enc)
    (args.directory / "encodings.s").write_text(".text\n" + "".join(
        f"{asm}\n" for asm, _, _ in enc), encoding="ascii")
    if args.gnu_binary:
        assert args.gnu_binary.read_bytes() == b"".join(bytes.fromhex(row[1]) for row in enc)
    rng = random.Random(0x50504357)
    boundary = [0, 1, 2, 3, -1, -2, -(1<<63), (1<<63)-1, 1<<32, -(1<<32), (1<<31)-1]
    mask = (1<<64)-1
    vectors = []
    for oe in range(2):
        for rc in range(2):
            for a in boundary:
                for b in boundary:
                    for so in range(2):
                        for ov in range(2):
                            vectors.append((a & mask, b & mask, rng.getrandbits(32),
                                            (so<<31)|(ov<<30)|(1<<19)|0x25, oe, rc))
            for _ in range(32):
                vectors.append((rng.getrandbits(64), rng.getrandbits(64), rng.getrandbits(32),
                                rng.getrandbits(3)<<29, oe, rc))
    # Use a running address to keep immediate offsets within signed 16 bits.
    inputs, code, expected = bytearray(), bytearray(), bytearray()
    count = len(vectors)
    for a,b,cr,xer,oe,rc in vectors:
        inputs.extend(struct.pack(">QQQQ", a,b,cr,xer))
        sa = a if a < (1<<63) else a-(1<<64)
        sb = b if b < (1<<63) else b-(1<<64)
        product = sa*sb
        result = product & mask
        if oe:
            xer &= ~((1<<30)|(1<<19))
            if not -(1<<63) <= product < (1<<63):
                xer |= (1<<30)|(1<<31)|(1<<19)
        if rc:
            field = (8 if result>>63 else 2 if result == 0 else 4) | (xer>>31 & 1)
            cr = (cr & 0x0fffffff) | (field<<28)
        expected.extend(struct.pack(">QQQ", result,cr,xer))
        name = ("mulldo" if oe else "mulld") + ("." if rc else "")
        for ins in ["ld 4,0(30)", "ld 5,8(30)", "ld 0,16(30)", "mtcrf 255,0",
                    "ld 0,24(30)", "mtspr 1,0", f"{name} 3,4,5",
                    "std 3,0(29)", "mfcr 0", "std 0,8(29)", "mfspr 0,1",
                    "std 0,16(29)", "addi 30,30,32", "addi 29,29,24"]:
            code.extend(word(ins))
    # Data input at 0x2000000, output at 0x3000000.
    prologue = b"".join(word(s) for s in ["lis 30,0x200", "lis 29,0x300"])
    epilogue = b"".join(word(s) for s in ["lis 4,0x300", f"lis 5,{(count*24)>>16}",
        f"ori 5,5,{(count*24)&65535}", "li 3,1", "li 0,4", "sc", "li 3,0", "li 0,1", "sc"])
    code = prologue + code + epilogue
    off = 0x1000
    dataoff = (off+len(code)+4095)&~4095
    outoff = (dataoff+len(inputs)+4095)&~4095
    ident = b"\x7fELF"+bytes([2,2,1,0])+bytes(8)
    header = struct.pack(">16sHHIQQQIHHHHHH", ident,2,21,1,0x100000,64,0,2,64,56,3,0,0,0)
    def ph(flags, off, addr, size):
        return struct.pack(">IIQQQQQQ",1,flags,off,addr,addr,size,size,4096)
    hdr = header+ph(5,off,0x100000,len(code))+ph(6,dataoff,0x2000000,len(inputs))+ph(6,outoff,0x3000000,count*24)
    image = bytearray(outoff+count*24)
    image[:len(hdr)] = hdr
    image[off:off+len(code)] = code
    image[dataoff:dataoff+len(inputs)] = inputs
    (args.directory/"probe.elf").write_bytes(image)
    (args.directory/"expected.bin").write_bytes(expected)
    if args.actual:
        actual = args.actual.read_bytes()
        if actual != expected:
            n = next((i for i,(a,b) in enumerate(zip(actual,expected)) if a != b), min(len(actual),len(expected)))
            raise SystemExit(f"QEMU mismatch at byte {n}, case {n//24}, lengths {len(actual)}/{len(expected)}")
        if args.fixture:
            with args.fixture.open("w", newline="", encoding="ascii") as f:
                w = csv.writer(f, lineterminator="\n")
                w.writerow(("a","b","cr","xer","oe","rc","result","cr_after","xer_after"))
                for vector, observed in zip(vectors, struct.iter_unpack(">QQQ", actual)):
                    w.writerow((*vector, *observed))
        print(f"Verified {len(enc)} encodings and {count} QEMU cases")
    else:
        print(f"Generated {len(enc)} encodings and {count} QEMU cases")

if __name__ == "__main__":
    main()
