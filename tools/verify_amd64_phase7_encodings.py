"""Assemble and independently disassemble the AMD64-7 encoding matrix."""
import pathlib
import re
import subprocess
import sys

out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
regs = {
    16: ["ax","cx","dx","bx","sp","bp","si","di"],
    32: ["eax","ecx","edx","ebx","esp","ebp","esi","edi"],
    64: ["rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi"],
}
for w,suffix in [(16,"w"),(32,"d"),(64,"")]:
    regs[w] += [f"r{i}{suffix}" for i in range(8,16)]
sizes={16:"word",32:"dword",64:"qword"}
cases=[]
for op in ("shld","shrd"):
    for w in (16,32,64):
        for src in range(16):
            for dst in range(16):
                for form,count in [(0,0),(1,0),(1,255)]:
                    c="cl" if form==0 else str(count)
                    cases.append((f"{op} {regs[w][dst]}, {regs[w][src]}, {c}",op,w,dst,src,form,count))
            for dst,addr in [(-1,"rbx+rcx*2+0x1234"),(-2,"r13+r12*4-128"),(-3,"rel $+0x1234")]:
                for form,count in [(0,0),(1,3),(1,255)]:
                    c="cl" if form==0 else str(count)
                    cases.append((f"{op} {sizes[w]} [{addr}], {regs[w][src]}, {c}",op,w,dst,src,form,count))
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
    if m: rows.append((int(m[1],16),bytes.fromhex(m[2]),m[3],m[4]))
assert len(rows)==len(cases),(len(rows),len(cases))
manifest=[]
for case,(offset,data,mnemonic,arguments) in zip(cases,rows):
    line,op,w,dst,src,form,count=case
    assert mnemonic==op,(line,mnemonic)
    pos=0
    rex=0
    while data[pos]==0x66 or 0x40<=data[pos]<=0x4f:
        if data[pos]!=0x66: rex=data[pos]
        pos+=1
    assert data[pos:pos+2]==bytes([0x0f,(0xa4 if op=="shld" else 0xac)+(form==0)]),(line,data.hex())
    modrm=data[pos+2]
    assert ((modrm>>3)&7)+((rex&4)*2)==src,(line,data.hex())
    if dst>=0:
        assert modrm>>6==3 and (modrm&7)+((rex&1)*8)==dst
        assert arguments.split(",")[:2]==[regs[w][dst],regs[w][src]],(line,arguments)
    else:
        assert modrm>>6!=3 and f",{regs[w][src]}," in ","+arguments.replace(" ","")+",",(line,arguments)
        if dst==-3:
            target=re.search(r"#\s*(?:0x)?([0-9a-f]+)",arguments)
            assert target and int(target[1],16)==offset+0x1234,(line,arguments)
    if form: assert data[-1]==count
    manifest.append(f"{offset} {len(data)} {op} {w} {dst} {src} {form} {count}")
(out/"encodings.tsv").write_text("\n".join(manifest)+"\n")
print(f"Verified {len(rows)} instructions, {binary.stat().st_size} bytes")
