#include "AMD64ISAPlugin.h"
#include "memory.h"
#include "VirtualMachine.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#if GUIDE_XOS_AMD64_PHASE7_NATIVE
extern "C" void amd64_phase7_native(uint64_t*);
#endif

#ifdef _WIN32
extern "C" char amd64_phase7_probe_left[],amd64_phase7_probe_right[],amd64_phase7_probe_resume[];
#endif

namespace {
using Op=ia64::AMD64DecodedInstruction::Operation;
using Result=ia64::ISAExecutionResult;
constexpr uint64_t status=0x8d5, seed=0x7a12d4e9b63c508fULL;
void require(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }
uint64_t mask(unsigned w) { return w==64 ? ~0ULL : (1ULL<<w)-1; }
uint64_t randomWord(uint64_t& x) { x^=x<<13; x^=x>>7; x^=x<<17; return x; }
unsigned normalized(unsigned w,unsigned n) { return n & (w==64 ? 63U : 31U); }
uint64_t defined(unsigned w,unsigned n) {
    n=normalized(w,n);
    return !n ? status : n>w ? 0 : 0xc5ULL | (n==1 ? 0x800ULL : 0);
}
std::vector<uint8_t> encode(unsigned op,unsigned w,unsigned n,bool cl,bool mem) {
    std::vector<uint8_t> code;
    if (w==16) code.push_back(0x66);
    if (w==64) code.push_back(0x48);
    code.push_back(0x0f);
    code.push_back(static_cast<uint8_t>((op ? 0xac : 0xa4)+(cl?1:0)));
    code.push_back(mem ? 0x13 : 0xd0); // source RDX, destination [RBX] or RAX
    if (!cl) code.push_back(static_cast<uint8_t>(n));
    return code;
}
struct Counts { uint64_t cases=0, flags=0, undefined=0; };
#if GUIDE_XOS_AMD64_PHASE7_NATIVE
void compare(ia64::AMD64ISAPlugin& cpu,ia64::Memory& mem,unsigned op,unsigned w,unsigned n,
             uint64_t dst,uint64_t src,uint64_t flags,bool cl,bool memory,Counts& stats) {
    uint64_t native[]={dst,n,flags,op,w,(memory?2ULL:0ULL)+(cl?0ULL:1ULL),0,0,0,src};
    amd64_phase7_native(native);
    auto code=encode(op,w,n,cl,memory);
    mem.loadBuffer(0,code);
    constexpr uint64_t address=4093;
    auto& s=cpu.amd64State();
    s.setRIP(0); s.setRFLAGS(flags);
    s.setRegister(0,dst); s.setRegister(1,n); s.setRegister(2,src); s.setRegister(3,address);
    if (memory) mem.write<uint64_t>(address,dst);
    require(cpu.step(mem)==Result::CONTINUE,"double shift step");
    const unsigned count=normalized(w,n);
    const uint64_t bits=defined(w,n);
    const uint64_t actual=memory ? mem.read<uint64_t>(address) : s.getRegister(0);
    const uint64_t expected=memory ? (dst & ~mask(w)) | (native[6]&mask(w)) : native[6];
    if ((count<=w && actual!=expected) || ((s.getRFLAGS()^native[7])&bits) ||
        ((s.getRFLAGS()^flags)&~status) || s.getRIP()!=code.size() ||
        s.getRegister(1)!=n || s.getRegister(2)!=src || s.getRegister(3)!=address ||
        (memory && s.getRegister(0)!=dst)) {
        std::cerr << std::hex << "double op=" << op << " width=" << w << " count=" << n
                  << " dst=" << dst << " src=" << src << " flags=" << flags << " cl=" << cl
                  << " mem=" << memory << " actual=" << actual << "/" << s.getRFLAGS()
                  << " native=" << expected << "/" << native[7] << " mask=" << bits << std::dec << '\n';
        throw std::runtime_error("native double shift mismatch");
    }
    if (count> w) {
        const uint64_t policy=memory || w!=32 ? dst : dst & mask(w);
        require(actual==policy && s.getRFLAGS()==flags,"undefined count policy");
        ++stats.undefined;
    } else if (count) {
        require(((s.getRFLAGS()^flags)&(status & ~bits))==0,"undefined flag policy");
    }
    ++stats.cases;
    for (uint64_t b=bits;b;b&=b-1) ++stats.flags;
}
void nativeCases() {
    ia64::Memory mem(8192,false);
    ia64::AMD64ISAPlugin cpu;
    uint64_t rng=seed;
    for (unsigned op=0;op<2;++op) for (unsigned w:{16U,32U,64U}) {
        Counts stats;
        const uint64_t sign=1ULL<<(w-1);
        const std::array<uint64_t,10> values={0,~0ULL,1,2,sign,sign-1,
            0xaaaaaaaaaaaaaaaaULL,0x5555555555555555ULL,0x0123456789abcdefULL,0xfedcba9876543210ULL};
        for (unsigned n=0;n<256;++n) for (bool cl:{false,true}) for (bool memory:{false,true}) {
            for (unsigned i=0;i<values.size();++i) for (unsigned p=0;p<2;++p) {
                const uint64_t dst=values[i], src=values[(i*3+1)%values.size()];
                compare(cpu,mem,op,w,n,dst,src,0x202 | (p?status:0),cl,memory,stats);
            }
            for (unsigned i=0;i<4;++i) {
                const uint64_t dst=randomWord(rng), src=randomWord(rng), flags=randomWord(rng);
                compare(cpu,mem,op,w,n,dst,src,0x202|(flags&status),cl,memory,stats);
            }
        }
        // Include equal operands and every single bit in both operands.
        for (unsigned bit=0;bit<w;++bit) for (unsigned n:{0U,1U,2U,w-1,w,w+1,31U,32U,63U,64U,255U})
            for (bool cl:{false,true}) for (bool memory:{false,true})
                compare(cpu,mem,op,w,n,1ULL<<bit,1ULL<<bit,0x202|status,cl,memory,stats);
        std::cout << "  Native " << (op?"SHRD":"SHLD") << "/" << w << " cases=" << stats.cases
                  << " flag-bits=" << stats.flags << " undefined=" << stats.undefined << '\n';
    }
    std::cout << "  Seed=0x" << std::hex << seed << std::dec << '\n';
}
void encodings() {
    const std::string root=std::string(GUIDE_XOS_AMD64_PHASE3_DIR)+"/phase7_encoding/";
    std::ifstream bin(root+"encodings.bin",std::ios::binary), manifest(root+"encodings.tsv");
    require(bool(bin)&&bool(manifest),"double shift encoding fixtures");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(bin)),{});
    ia64::Memory memory(code.size(),false); memory.loadBuffer(0,code);
    ia64::AMD64ISAPlugin cpu;
    size_t offset=0,length=0,cursor=0,total=0;
    unsigned width=0,src=0,form=0,count=0; int dst=0; std::string op;
    while (manifest >> offset >> length >> op >> width >> dst >> src >> form >> count) {
        require(offset==cursor && offset+length<=code.size(),"encoding bounds");
        cpu.setPC(offset); const auto decoded=cpu.decode(memory);
        require(decoded.valid && decoded.instructionLength==length,"double shift decode length");
        const auto& ins=*cpu.lastDecodedInstruction();
        require(ins.operation==(op=="shld"?Op::SHLD:Op::SHRD) && ins.width==width &&
                ins.source.kind==ia64::AMD64Operand::Kind::Register && ins.source.reg==src &&
                ins.source.width==width && ins.destination.width==width,"double shift source");
        const auto& d=ins.destination;
        if (dst>=0) require(d.kind==ia64::AMD64Operand::Kind::Register && d.reg==dst,"destination register");
        else {
            require(d.kind==ia64::AMD64Operand::Kind::Memory,"destination memory");
            const auto& m=d.memory;
            if (dst==-1) require(m.base==3 && m.index==1 && m.scale==2 && m.displacement==0x1234,"SIB");
            if (dst==-2) require(m.base==13 && m.index==12 && m.scale==4 && m.displacement==-128,"extended SIB");
            if (dst==-3) require(m.ripRelative && offset+length+m.displacement==offset+0x1234,"RIP relative");
        }
        if (!form) require(ins.count.kind==ia64::AMD64Operand::Kind::Register && ins.count.reg==1 &&
                           ins.count.width==8,"CL count");
        else require(ins.count.kind==ia64::AMD64Operand::Kind::Immediate && ins.count.immediate==count,"immediate count");
        cursor+=length; ++total;
    }
    require(cursor==code.size() && total==5472,"encoding total");
    std::cout << "  Encodings=" << total << " bytes=" << cursor << '\n';
}
#endif
#if GUIDE_XOS_AMD64_PHASE7_NATIVE
#ifdef _WIN32
extern "C" void amd64_phase7_probe(void*,unsigned,uint64_t,unsigned);

static volatile LONG probeFault=0,probeAccess=0;
static LONG CALLBACK probeHandler(EXCEPTION_POINTERS* p) {
    const auto rip=p->ContextRecord->Rip;
    if (p->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
        (rip!=reinterpret_cast<uint64_t>(amd64_phase7_probe_left) &&
         rip!=reinterpret_cast<uint64_t>(amd64_phase7_probe_right))) return EXCEPTION_CONTINUE_SEARCH;
    probeFault=1; probeAccess=static_cast<LONG>(p->ExceptionRecord->ExceptionInformation[0]);
    p->ContextRecord->Rip=reinterpret_cast<uint64_t>(amd64_phase7_probe_resume);
    return EXCEPTION_CONTINUE_EXECUTION;
}
void nativeMemoryProbe() {
    void* page=VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    require(page!=nullptr,"native probe allocation");
    void* handler=AddVectoredExceptionHandler(1,probeHandler);
    if (!handler) { VirtualFree(page,0,MEM_RELEASE); throw std::runtime_error("native probe handler"); }
    bool ok=true;
    for (DWORD prot:{PAGE_READONLY,PAGE_NOACCESS,PAGE_READWRITE}) {
        DWORD old=0;
        if (!VirtualProtect(page,4096,prot,&old)) { ok=false; break; }
        for (unsigned op=0;op<2;++op) for (unsigned count:{0U,1U,64U}) {
            probeFault=0; probeAccess=0;
            amd64_phase7_probe(page,count,0x1234,op);
            std::cout << "  Native memory protection=" << prot << " op=" << op << " count=" << count
                      << " fault=" << probeFault << " access=" << probeAccess << '\n';
            if ((prot==PAGE_READWRITE && probeFault) || (prot!=PAGE_READWRITE && !probeFault) ||
                (prot==PAGE_READONLY && probeAccess!=1)) ok=false;
        }
    }
    RemoveVectoredExceptionHandler(handler); VirtualFree(page,0,MEM_RELEASE);
    require(ok,"native double shift memory probe");
}
#endif

void aliasesAndFailures() {
    ia64::Memory mem(1024,false);
    ia64::AMD64ISAPlugin cpu;
    auto& s=cpu.amd64State();
    for (unsigned op=0;op<2;++op) for (unsigned w:{16U,32U,64U})
        for (unsigned src:{0U,1U,8U,15U}) for (unsigned dst:{0U,1U,8U,15U})
            for (bool cl:{false,true}) {
                std::vector<uint8_t> code;
                if (w==16) code.push_back(0x66);
                const uint8_t rex=static_cast<uint8_t>(0x40 | (w==64?8:0) | (src>=8?4:0) | (dst>=8?1:0));
                if (rex!=0x40) code.push_back(rex);
                code.insert(code.end(),{0x0f,static_cast<uint8_t>((op?0xac:0xa4)+(cl?1:0)),
                                        static_cast<uint8_t>(0xc0|((src&7)<<3)|(dst&7))});
                if (!cl) code.push_back(3);
                for (unsigned r=0;r<16;++r) s.setRegister(r,0xfedcba9876543200ULL+r*17);
                s.setRIP(0); s.setRFLAGS(0x202|status);
                std::array<uint64_t,16> original{};
                for (unsigned r=0;r<16;++r) original[r]=s.getRegister(r);
                const unsigned n=cl ? original[1]&255 : 3;
                uint64_t native[]={original[dst],n,0x202|status,op,w,cl?0ULL:1ULL,0,0,0,original[src]};
                amd64_phase7_native(native);
                mem.loadBuffer(0,code);
                require(cpu.step(mem)==Result::CONTINUE,"alias execution");
                const unsigned count=normalized(w,n);
                for (unsigned r=0;r<16;++r) {
                    const uint64_t expected=r==dst && count<=w ? native[6] : original[r];
                    require(s.getRegister(r)==expected,"register alias result");
                }
                require(((s.getRFLAGS()^native[7])&defined(w,n))==0,"register alias flags");
            }
    // The source and count registers also participate in effective addresses.
    for (unsigned base:{1U,3U}) for (bool cl:{false,true}) {
        std::vector<uint8_t> code={0x48,0x0f,static_cast<uint8_t>(cl?0xa5:0xa4),
                                  static_cast<uint8_t>(0x40|(base<<3)|base),0};
        if (!cl) code.push_back(1);
        if (base==3) s.setRegister(1,1);
        s.setRegister(base,257); s.setRIP(0); s.setRFLAGS(0x202|status);
        const uint64_t value=0x8765432101234567ULL;
        mem.write<uint64_t>(257,value); mem.loadBuffer(0,code);
        uint64_t native[]={value,1,0x202|status,0,64,0,0,0,0,257};
        amd64_phase7_native(native);
        require(cpu.step(mem)==Result::CONTINUE && mem.read<uint64_t>(257)==native[6] &&
                s.getRegister(base)==257 && ((s.getRFLAGS()^native[7])&defined(64,1))==0,
                "address and source alias");
    }
    // Aligned, unaligned and cross-page ordinary-RAM destinations.
    for (unsigned op=0;op<2;++op) for (unsigned w:{16U,32U,64U})
        for (uint64_t address:{256ULL,257ULL,4093ULL}) for (bool cl:{false,true}) {
            ia64::Memory ram(8192,false);
            const auto code=encode(op,w,3,cl,true);
            const uint64_t dst=0x8765432101234567ULL, src=0xabcdef0123456789ULL;
            ram.loadBuffer(0,code); ram.write<uint64_t>(address,dst);
            s.setRIP(0); s.setRegister(1,3); s.setRegister(2,src); s.setRegister(3,address);
            s.setRFLAGS(0x202|status);
            uint64_t native[]={dst,3,0x202|status,op,w,cl?2ULL:3ULL,0,0,0,src};
            amd64_phase7_native(native);
            require(cpu.step(ram)==Result::CONTINUE &&
                    ram.read<uint64_t>(address)==((dst & ~mask(w))|(native[6]&mask(w))) &&
                    ((s.getRFLAGS()^native[7])&defined(w,3))==0,"RAM alignment comparison");
        }
    // REX.W takes precedence over the operand-size override.
    {
        mem.loadBuffer(0,{0x66,0x48,0x0f,0xa4,0xd0,1}); s.setRIP(0);
        require(cpu.decode(mem).valid && cpu.lastDecodedInstruction()->width==64,"REX.W precedence");
    }
    // RIP-relative immediate and destination overlapping the instruction bytes.
    {
        const std::vector<uint8_t> code={0x0f,0xa4,0x15,0xf8,0xff,0xff,0xff,1};
        mem.loadBuffer(0,code); const uint32_t dst=mem.read<uint32_t>(0);
        s.setRIP(0); s.setRegister(2,0x80000000); s.setRFLAGS(0x202|status);
        uint64_t native[]={dst,1,0x202|status,0,32,0,0,0,0,0x80000000};
        amd64_phase7_native(native);
        require(cpu.step(mem)==Result::CONTINUE && mem.read<uint32_t>(0)==static_cast<uint32_t>(native[6]) &&
                s.getRIP()==8 && ((s.getRFLAGS()^native[7])&defined(32,1))==0,"RIP instruction overlap");
    }
    for (unsigned op=0;op<2;++op) for (unsigned count:{0U,1U,17U}) for (unsigned mode=0;mode<4;++mode) {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(0,{0x66,0x0f,static_cast<uint8_t>(op?0xac:0xa4),0x13,static_cast<uint8_t>(count)});
        m.write<uint32_t>(255,0x56781234);
        if (mode==0) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::READ);
        if (mode==1) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE);
        if (mode==2) m.GetMMU().UnmapPage(256);
        s.setRegister(3,mode==3?0x0000800000000000ULL:255); s.setRIP(0); s.setRFLAGS(0x202|status);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{},after{};
        s.serialize(before.data()); const auto ram=m.CreateSnapshot().data;
        require(cpu.step(m)==Result::EXCEPTION,"double shift memory failure");
        s.serialize(after.data()); require(before==after && ram==m.CreateSnapshot().data,"partial memory failure");
    }
    for (const std::vector<uint8_t>& code:std::vector<std::vector<uint8_t>>{
        {0xf0,0x0f,0xa4,0x13,1},{0xf3,0x0f,0xad,0xd0},{0x67,0x0f,0xa5,0xd0},
        {0x0f,0xa3,0xd0},{0x0f,0xa6,0xd0},{0x0f,0xab,0xd0},{0x0f,0xae,0xd0}}) {
        ia64::Memory m(code.size(),false); m.loadBuffer(0,code); s.setRIP(0);
        require(!cpu.decode(m).valid,"unsupported double shift encoding");
    }
    const std::vector<uint8_t> full={0x48,0x0f,0xa4,0x84,0x8b,0x78,0x56,0x34,0x12,1};
    for (size_t n=1;n<full.size();++n) {
        ia64::Memory m(n,false); m.loadBuffer(0,std::vector<uint8_t>(full.begin(),full.begin()+n)); s.setRIP(0);
        require(!cpu.decode(m).valid,"truncated double shift");
    }
    std::vector<uint8_t> longest(11,0x66);
    longest.insert(longest.end(),{0x0f,0xa4,0xd0,1});
    mem.loadBuffer(0,longest); s.setRIP(0); require(cpu.decode(mem).valid,"15 byte double shift");
    longest.insert(longest.begin(),0x66);
    mem.loadBuffer(0,longest); s.setRIP(0); require(!cpu.decode(mem).valid,"16 byte double shift");
    {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(254,{0x0f,0xac,0xd0,1}); s.setRIP(254); s.setRegister(0,2); s.setRegister(2,1);
        require(cpu.step(m)==Result::CONTINUE && s.getRIP()==258 && s.getRegister(0)==0x80000001,
                "cross-page fetch");
        m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE); s.setRIP(254);
        require(!cpu.decode(m).valid,"inaccessible fetch");
    }
    {
        ia64::VirtualMachine vm(65536,1,"AMD64"); require(vm.init(),"failure VM init");
        const uint8_t code[]={0x48,0x0f,0xa4,0x13,0};
        require(vm.loadProgram(code,sizeof(code),0x1000),"failure VM load"); vm.setEntryPoint(0x1000);
        auto* context=vm.getCPUContext(0);
        auto* plugin=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
        require(plugin!=nullptr,"failure VM CPU");
        plugin->amd64State().setRegister(3,0x3000);
        dynamic_cast<ia64::Memory&>(vm.getMemory()).GetMMU().SetPagePermissions(0x3000,ia64::PermissionFlags::READ);
        const auto before=vm.createSnapshot(); require(!vm.stepCPU(0),"failed double shift retired");
        const auto after=vm.createSnapshot();
        require(before.memory.data==after.memory.data &&
                before.cpus[0].instructionsExecuted==after.cpus[0].instructionsExecuted &&
                before.cyclesExecuted==after.cyclesExecuted &&
                std::equal(before.cpus[0].runtime.pluginState.begin(),
                           before.cpus[0].runtime.pluginState.begin()+ia64::AMD64State::kSerializedSize,
                           after.cpus[0].runtime.pluginState.begin()),"imprecise failed VM");
    }
}
#endif

#if GUIDE_XOS_AMD64_PHASE7_NATIVE
extern "C" void amd64_phase3_run(uint64_t*,uint8_t*,uint8_t*,void (*)());
extern "C" void amd64_phase7_left();
extern "C" void amd64_phase7_right();
extern "C" void amd64_phase7_packed();
extern "C" void amd64_phase7_loop();
extern "C" void amd64_phase7_memory();
extern "C" void amd64_phase7_alias();
extern "C" void amd64_phase7_flags();
void workload(unsigned id,void (*body)()) {
    constexpr uint64_t base=0x1000,dataBase=0x3000,stackTop=0x8000,exit=0xf000;
    std::ifstream file(std::string(GUIDE_XOS_AMD64_PHASE3_DIR)+"/phase7_"+std::to_string(id)+".bin",std::ios::binary);
    require(bool(file),"double shift workload fixture");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(file)),{});
    std::array<uint8_t,1024> data; data.fill(0xa5);
    const uint64_t a=0xfedcba9876543210ULL,b=0x8000000000000001ULL;
    std::memcpy(data.data(),&a,8); std::memcpy(data.data()+8,&b,8);
    auto nativeData=data;
    alignas(16) std::array<uint8_t,8224> nativeStack; nativeStack.fill(0xa5);
    std::array<uint64_t,17> native{};
    amd64_phase3_run(native.data(),nativeData.data(),nativeStack.data()+8192,body);
    ia64::VirtualMachine vm(65536,1,"AMD64"), restored(65536,1,"AMD64");
    require(vm.init() && restored.init() && vm.loadProgram(code.data(),code.size(),base),"double shift VM setup");
    vm.getMemory().Write(dataBase,data.data(),data.size());
    std::array<uint8_t,8192> stack; stack.fill(0xa5);
    vm.getMemory().Write(stackTop-stack.size(),stack.data(),stack.size());
    vm.getMemory().write<uint64_t>(stackTop-8,exit);
    vm.setEntryPoint(base);
    auto* context=vm.getCPUContext(0);
    auto* cpu=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(cpu!=nullptr,"double shift VM CPU");
    auto& state=cpu->amd64State();
    for (unsigned r=0;r<16;++r) state.setRegister(r,r);
    state.setRegister(4,stackTop-8); state.setRegister(7,dataBase);
    std::vector<ia64::DebuggerSnapshot> snapshots;
    bool before=false,after=false,branch=false,loop=false,memory=false;
    Op previous=Op::NOP;
    for (unsigned i=0;cpu->getPC()!=exit && i<1000;++i) {
        const auto decoded=cpu->decode(vm.getMemory()); require(decoded.valid,"double shift workload decode");
        const auto ins=*cpu->lastDecodedInstruction();
        const bool dbl=ins.operation==Op::SHLD || ins.operation==Op::SHRD;
        if (dbl && !before) { snapshots.push_back(vm.createSnapshot()); before=true; }
        if ((previous==Op::SHLD || previous==Op::SHRD) && !after) {
            snapshots.push_back(vm.createSnapshot()); after=true;
        }
        if (id==6 && ins.operation==Op::JCC && !branch) {
            snapshots.push_back(vm.createSnapshot()); branch=true;
        }
        if (id==3 && dbl && before && after && !loop) {
            snapshots.push_back(vm.createSnapshot()); loop=true;
        }
        if (id==4 && after && dbl && ins.destination.kind==ia64::AMD64Operand::Kind::Memory && !memory) {
            snapshots.push_back(vm.createSnapshot()); memory=true;
        }
        require(vm.stepCPU(0),"double shift workload execution");
        previous=ins.operation;
    }
    constexpr uint64_t retired[]={8,8,10,27,7,14,9};
    require(context->instructionsExecuted==retired[id],"double shift retirement");
    require(cpu->getPC()==exit && before && after && (id!=6 || branch) &&
            (id!=3 || loop) && (id!=4 || memory),"double shift checkpoint coverage");
    std::array<uint8_t,1024> actual{};
    vm.getMemory().Read(dataBase,actual.data(),actual.size());
    require(actual==nativeData,"double shift workload memory");
    vm.getMemory().Read(stackTop-stack.size(),stack.data(),stack.size());
    require(std::memcmp(stack.data(),nativeStack.data(),stack.size()-8)==0,"double shift workload stack");
    for (unsigned r=0;r<16;++r) {
        const uint64_t expected=r==4 ? reinterpret_cast<uint64_t>(nativeStack.data()+8192) :
            r==7 ? reinterpret_cast<uint64_t>(nativeData.data()) : state.getRegister(r);
        require(expected==native[r],"double shift workload registers");
    }
    require(((state.getRFLAGS()^native[16])&status)==0,"double shift workload flags");
    const auto final=vm.createSnapshot();
    for (const auto& snap:snapshots) {
        require(restored.restoreSnapshot(snap),"double shift restore");
        const auto remaining=final.cpus[0].instructionsExecuted-snap.cpus[0].instructionsExecuted;
        require(restored.run(remaining)==remaining,"double shift resume");
        const auto continued=restored.createSnapshot();
        require(final.memory.data==continued.memory.data &&
                final.cpus[0].runtime.pluginState==continued.cpus[0].runtime.pluginState &&
                final.cpus[0].instructionsExecuted==continued.cpus[0].instructionsExecuted &&
                final.cyclesExecuted==continued.cyclesExecuted,"double shift snapshot continuation");
    }
    std::cout << "  Workload " << id << " retired=" << context->instructionsExecuted
              << " checkpoints=" << snapshots.size() << '\n';
}
#endif

}
void runAMD64DoubleShiftTests() {
#if GUIDE_XOS_AMD64_PHASE7_NATIVE
    encodings();
    nativeCases();
#ifdef _WIN32
    nativeMemoryProbe();
#endif
    aliasesAndFailures();
    workload(0,amd64_phase7_left);
    workload(1,amd64_phase7_right);
    workload(2,amd64_phase7_packed);
    workload(3,amd64_phase7_loop);
    workload(4,amd64_phase7_memory);
    workload(5,amd64_phase7_alias);
    workload(6,amd64_phase7_flags);
#else
    throw std::runtime_error("Win64 native double shift reference unavailable");
#endif
}
