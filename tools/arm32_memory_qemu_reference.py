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
        proc=subprocess.Popen(cmd,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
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
            write("cpsr",0x1d3)
            for r in range(16): write(f"r{r}",0)
            midr=observe(20)
            boundaries=[]; differences=[]
            for i, expected in enumerate(trace):
                if i: step()
                actual=[read(f"r{r}") for r in range(16)]
                cpsr=read("cpsr")
                dfsr,dfar,ifsr,ifar=(observe(n) for n in (0,4,8,12))
                spsr=observe(16) if cpsr & 31 == 0x17 else None
                comparable=actual.copy()
                for r,(a,b) in enumerate(zip(actual,expected["registers"])):
                    if r==8 and a==midr and b==0x000f0000:
                        comparable[r]=b
                        differences.append({"boundary":i,"register":r,"qemu":a,"vm":b})
                    elif (b & ~0x2002)==0x00c50078 and r in (0,12):
                        comparable[r]=b
                        if a!=b: differences.append({"boundary":i,"register":r,"qemu":a,"vm":b})
                if (comparable!=expected["registers"] or cpsr!=expected["cpsr"]
                    or (spsr is not None and spsr!=expected["spsr"])
                    or dfsr!=expected["dfsr"] or dfar!=expected["dfar"]):
                    raise RuntimeError(f"boundary {i}: QEMU {actual} CPSR={cpsr:x} DFSR={dfsr:x} DFAR={dfar:x} SPSR={spsr}; VM {expected}")
                boundaries.append({"index":i,"registers":actual,"cpsr":cpsr,"dfsr":dfsr,
                                   "dfar":dfar,"ifsr":ifsr,"ifar":ifar,"spsr":spsr,"vm":expected})
            memory=rsp.request("m40001000,8")
            if memory.lower()!="5a0000005a005a00": raise RuntimeError(f"memory mismatch {memory}")
            evidence={"machine":"virt-11.0","cpu":"cortex-a15","steps_matched":len(trace)-1,
                      "qemu":subprocess.check_output([args.qemu,"--version"],text=True).splitlines()[0],
                      "assembler":subprocess.check_output([args.llvm_bin/"clang.exe","--version"],text=True).splitlines()[0],
                      "binary_sha256":hashlib.sha256(code).hexdigest(),
                      "source_sha256_lf":hashlib.sha256((ROOT/"tests/fixtures/arm32/a32_memory_fault.S").read_bytes().replace(b"\r\n",b"\n")).hexdigest(),
                      "observer_sha256":hashlib.sha256(obs).hexdigest(),"disassembly":dis,
                      "identity_and_control_differences":differences,"memory_hex":memory,"boundaries":boundaries}
            args.output.write_text(json.dumps(evidence,indent=2)+"\n",encoding="utf-8")
            print(f"{len(trace)-1} QEMU steps matched")
        finally:
            if conn: conn.close()
            proc.terminate()
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()

if __name__=="__main__": main()
