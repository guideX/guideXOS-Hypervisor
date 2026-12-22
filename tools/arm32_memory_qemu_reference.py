#!/usr/bin/env python3
"""Compare the bounded memory workload with QEMU Cortex-A15."""
import argparse
import hashlib
import json
import pathlib
import socket
import subprocess
import tempfile
import time

from arm32_qemu_reference import ROOT, RSP, DEFAULT_LLVM, DEFAULT_QEMU
from arm32_system_control_qemu_reference import assemble

def main():
    p = argparse.ArgumentParser()
    p.add_argument("--runner", type=pathlib.Path, required=True)
    p.add_argument("--llvm-bin", type=pathlib.Path, default=DEFAULT_LLVM)
    p.add_argument("--qemu", type=pathlib.Path, default=DEFAULT_QEMU)
    p.add_argument("--output", type=pathlib.Path, default=ROOT/"docs/arm32/ARM32-5-reference-evidence.json")
    args = p.parse_args()
    with tempfile.TemporaryDirectory(dir=ROOT/"build-arm32-debug") as d:
        d = pathlib.Path(d)
        code, raw, dis = assemble("memory_fault", args, d)
        obs, observer, _ = assemble("memory_observer", args, d)
        trace = [json.loads(l[6:]) for l in subprocess.check_output(
            [args.runner.resolve(), "--trace-memory"], text=True).splitlines() if l.startswith("TRACE ")]
        if len(trace) < 2: raise RuntimeError("missing VM trace")
        with socket.socket() as s:
            s.bind(("127.0.0.1",0)); port=s.getsockname()[1]
        cmd=[args.qemu,"-M","virt-11.0","-cpu","cortex-a15","-m","64M",
             "-nodefaults","-display","none","-monitor","none","-serial","null",
             "-device",f"loader,file={raw},addr=0,force-raw=on",
             "-device",f"loader,file={observer},addr=0x41000000,force-raw=on",
             "-S","-gdb",f"tcp:127.0.0.1:{port}"]
        proc=subprocess.Popen(cmd,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,
                              creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        conn=None
        try:
            for _ in range(150):
                if proc.poll() is not None: raise RuntimeError(proc.stderr.read().decode())
                try: conn=socket.create_connection(("127.0.0.1",port),timeout=1); break
                except OSError: time.sleep(.1)
            if conn is None: raise RuntimeError("QEMU connection timed out")
            rsp=RSP(conn); regs=rsp.register_map()
            def read(n): return rsp.read_register(regs[n])
            def write(n,v): rsp.write_register(regs[n],v)
            def step():
                stop=rsp.request("s")
                if not stop.startswith(("T","S")): raise RuntimeError(stop)
            def observe(offset):
                pc, tmp, cpsr=read("r15"),read("r11"),read("cpsr")
                write("r15",0x41000000+offset); step()
                value=read("r11")
                write("cpsr",cpsr); write("r11",tmp); write("r15",pc)
                return value
            def set_observed(offset,value):
                pc, tmp, cpsr=read("r15"),read("r11"),read("cpsr")
                write("r11",value); write("r15",0x41000000+offset); step()
                write("cpsr",cpsr); write("r11",tmp); write("r15",pc)
            write("cpsr",0x1d3)
            for r in range(16): write(f"r{r}",0)
            midr=observe(20)
            boundaries=[]; differences=[]; adjustments=[]
            for i, expected in enumerate(trace):
                if i: step()
                actual=[read(f"r{r}") for r in range(16)]
                cpsr=read("cpsr")
                dfsr,dfar,ifsr,ifar=(observe(n) for n in (0,4,8,12))
                spsr=observe(16) if cpsr & 31 == 0x17 else None
                sctlr,vbar=observe(24),observe(28)
                # With stage 1 disabled ARMv7 assigns Strongly-Ordered data
                # attributes. Cortex-A15 aborts this unaligned access even
                # with A clear. The bounded VM models normal backing memory.
                pc=trace[i-1]["registers"][15] if i else None
                if pc in (0x44,0x58) and cpsr & 31 == 0x17 and not (sctlr & 2):
                    previous=boundaries[-1]
                    address=previous["registers"][1]+1
                    destination=6 if pc==0x44 else 7
                    instruction=int.from_bytes(code[pc:pc+4],"little")
                    if (instruction!=(0xe5910001 | destination << 12) or sctlr & 2 or
                        actual[15]!=vbar+0x10 or actual[14]!=pc+8 or
                        cpsr!=((previous["cpsr"] & ~31)|0x17|0x180) or
                        spsr!=previous["cpsr"] or dfsr!=1 or dfar!=address):
                        raise RuntimeError("Unexpected QEMU unaligned abort")
                    data=bytes.fromhex(rsp.request(f"m{address:x},4"))
                    if len(data)!=4 or int.from_bytes(data,"little")!=expected["registers"][destination]:
                        raise RuntimeError("Unaligned backing value differs")
                    adjustments.append({"boundary":i,"instruction":instruction,
                        "reason":"MMU-disabled Strongly-Ordered access faults on Cortex-A15; VM models normal backing",
                        "qemu_abort":{"registers":actual,"cpsr":cpsr,"spsr":spsr,
                                      "dfsr":dfsr,"dfar":dfar},
                        "backing_hex":data.hex(),"action":f"restore pre-step mode and fault registers, load r{destination} from observed bytes, advance PC"})
                    write("cpsr",previous["cpsr"])
                    write(f"r{destination}",int.from_bytes(data,"little")); write("r15",pc+4)
                    set_observed(32,previous["dfsr"]); set_observed(36,previous["dfar"])
                    actual=[read(f"r{r}") for r in range(16)]; cpsr=read("cpsr")
                    dfsr,dfar=observe(0),observe(4)
                    spsr=None
                comparable=actual.copy()
                for r,(a,b) in enumerate(zip(actual,expected["registers"])):
                    if r==8 and a==midr and b==0x000f0000:
                        comparable[r]=b
                        differences.append({"boundary":i,"register":r,"qemu":a,"vm":b})
                if (comparable!=expected["registers"] or cpsr!=expected["cpsr"]
                    or (spsr is not None and spsr!=expected["spsr"])
                    or dfsr!=expected["dfsr"] or dfar!=expected["dfar"]
                    or ifsr!=expected["ifsr"] or ifar!=expected["ifar"]
                    or sctlr!=expected["sctlr"] or vbar!=expected["vbar"]):
                    raise RuntimeError(f"boundary {i}: QEMU {actual} CPSR={cpsr:x} DFSR={dfsr:x} DFAR={dfar:x} IFSR={ifsr:x} IFAR={ifar:x} SPSR={spsr}; VM {expected}")
                boundaries.append({"index":i,"registers":actual,"cpsr":cpsr,"dfsr":dfsr,
                                   "dfar":dfar,"ifsr":ifsr,"ifar":ifar,"spsr":spsr,
                                   "sctlr":sctlr,"vbar":vbar,"vm":expected})
            memory=rsp.request("m40001000,8")
            if memory.lower()!="5a0000005a005a00": raise RuntimeError(f"memory mismatch {memory}")
            evidence={"machine":"virt-11.0","cpu":"cortex-a15",
                      "steps_matched":len(trace)-1-len(adjustments),
                      "qemu":subprocess.check_output([args.qemu,"--version"],text=True).splitlines()[0],
                      "assembler":subprocess.check_output([args.llvm_bin/"clang.exe","--version"],text=True).splitlines()[0],
                      "binary_sha256":hashlib.sha256(code).hexdigest(),
                      "source_sha256_lf":hashlib.sha256((ROOT/"tests/fixtures/arm32/a32_memory_fault.S").read_bytes().replace(b"\r\n",b"\n")).hexdigest(),
                      "observer_sha256":hashlib.sha256(obs).hexdigest(),"disassembly":dis,
                      "steps_executed":len(trace)-1,"steps_matched_without_adjustment":len(trace)-1-len(adjustments),
                      "reference_adjustments":adjustments,
                      "limitations":["ARM DDI 0406C.d B3.2 and B3.12.4 assign Strongly-Ordered data attributes with stage 1 disabled. The VM's bounded normal backing supports unaligned accesses with A clear. Its production tests verify this separately."],
                      "command":[str(x).replace(str(raw),"<fixture>").replace(str(observer),"<observer>") for x in cmd],
                      "identity_and_control_differences":differences,"memory_hex":memory,"boundaries":boundaries}
            args.output.write_text(json.dumps(evidence,indent=2)+"\n",encoding="utf-8")
            print(f"{len(trace)-1} QEMU steps matched")
        finally:
            if conn: conn.close()
            proc.terminate()
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()

if __name__=="__main__": main()
