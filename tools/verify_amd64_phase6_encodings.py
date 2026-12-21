"""Assemble and independently disassemble the AMD64-6 Group 2 matrix."""
import pathlib
import re
import subprocess
import sys

out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
regs = {
    8: ["al","cl","dl","bl","spl","bpl","sil","dil"],
    16: ["ax","cx","dx","bx","sp","bp","si","di"],
    32: ["eax","ecx","edx","ebx","esp","ebp","esi","edi"],
    64: ["rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi"],
}
for w,suffix in [(8,"b"),(16,"w"),(32,"d"),(64,"")]:
    regs[w] += [f"r{i}{suffix}" for i in range(8,16)]
sizes={8:"byte",16:"word",32:"dword",64:"qword"}
cases=[]
for op,group in [("rol",0),("ror",1),("rcl",2),("rcr",3),("shl",4),("shr",5),("sar",7)]:
    for w in [8,16,32,64]:
        for dst in list(range(16))+[-1]+(list(range(16,20)) if w==8 else []):
            name=(f"{sizes[w]} [rbx+rcx*2+0x1234]" if dst==-1 else
                  ["ah","ch","dh","bh"][dst-16] if dst>=16 else regs[w][dst])
            for form, count in [(0,"1"),(1,"cl"),(2,"3"),(2,"255")]:
                cases.append((f"{op} {name}, {count}",op,w,dst,form,int(count) if count!="cl" else 0,group))
# SAL is the documented SHL alias.
cases.append(("sal rax, 1","shl",64,0,0,1,4))
source=out/"encodings.asm"
binary=out/"encodings.bin"
source.write_text("bits 64\n"+"\n".join(c[0] for c in cases)+"\n")
subprocess.run(["nasm","-f","bin","-o",str(binary),str(source)],check=True)
listing=subprocess.check_output(["objdump","-D","-b","binary","-m","i386:x86-64","-M","intel",
                                 "--insn-width=16",str(binary)],text=True)
(out/"encodings.txt").write_text(listing)
rows=[]
for line in listing.splitlines():
    m=re.match(r"^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2}\s+)+)\s*([a-z]+)\s*(.*)$",line)
    if m: rows.append((int(m[1],16),bytes.fromhex(m[2]),m[3]))
assert len(rows)==len(cases),(len(rows),len(cases))
manifest=[]
for case,(offset,data,mnemonic) in zip(cases,rows):
    line,op,w,dst,form,count,group=case
    assert mnemonic==op,(line,mnemonic)
    pos=0
    while data[pos]==0x66 or 0x40<=data[pos]<=0x4f: pos+=1
    opcode=(0xd0 if form==0 else 0xd2 if form==1 else 0xc0)+(w!=8)
    assert data[pos]==opcode and (data[pos+1]>>3)&7==group,(line,data.hex())
    if form==2: assert data[-1]==count
    manifest.append(f"{offset} {len(data)} {op} {w} {dst} {form} {count}")
(out/"encodings.tsv").write_text("\n".join(manifest)+"\n")
print(f"Verified {len(rows)} instructions, {binary.stat().st_size} bytes")
