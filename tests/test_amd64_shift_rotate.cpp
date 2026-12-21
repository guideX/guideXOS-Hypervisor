#include "AMD64ISAPlugin.h"
#include "memory.h"
#include "VirtualMachine.h"
#include <cstring>
#include <fstream>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

#if GUIDE_XOS_AMD64_PHASE6_NATIVE
extern "C" void amd64_phase6_native(uint64_t*);
#endif

#ifdef _WIN32
extern "C" void amd64_phase6_probe(void*,unsigned);
extern "C" char amd64_phase6_probe_instruction[],amd64_phase6_probe_resume[];
#endif

namespace {
using Result=ia64::ISAExecutionResult;
using Op=ia64::AMD64DecodedInstruction::Operation;
constexpr uint64_t status=0x8d5, cf=1, of=0x800, seed=0x3c6ef372fe94f82bULL;
constexpr unsigned groups[]={0,1,2,3,4,5,7};
constexpr Op ops[]={Op::ROL,Op::ROR,Op::RCL,Op::RCR,Op::SHL,Op::SHR,Op::SAR};
void require(bool value,const char* message) { if (!value) throw std::runtime_error(message); }
uint64_t mask(unsigned w) { return w==64 ? ~0ULL : (1ULL<<w)-1; }
uint64_t randomWord(uint64_t& x) { x^=x<<13; x^=x>>7; x^=x<<17; return x; }

// Mask only architecturally defined bits. Unaffected status bits are also checked.
uint64_t defined(unsigned op,unsigned width,unsigned raw) {
    const unsigned n=raw & (width==64 ? 63U : 31U);
    if (!n) return status;
    if (op<4) return (status & ~of) | (n==1 ? of : 0);
    uint64_t result=0x0c4; // SF, ZF, PF
    if (op==6 || n<width) result|=cf;
    if (n==1) result|=of;
    return result;
}

std::vector<uint8_t> encode(unsigned op,unsigned width,unsigned form,bool mem) {
    std::vector<uint8_t> code;
    if (width==16) code.push_back(0x66);
    if (width==64) code.push_back(0x48);
    const unsigned base=form==0 ? 0xd0 : form==1 ? 0xd2 : 0xc0;
    code.push_back(static_cast<uint8_t>(base+(width!=8)));
    code.push_back(static_cast<uint8_t>(0xc0 | (groups[op]<<3) | (mem ? 0 : 0)));
    if (mem) code.back() &= 0x3f; // [rax]
    if (form==2) code.push_back(0);
    return code;
}

#if GUIDE_XOS_AMD64_PHASE6_NATIVE
void compare(ia64::AMD64ISAPlugin& cpu,ia64::Memory& memory,unsigned op,unsigned width,
             unsigned count,uint64_t value,uint64_t flags,unsigned form,bool mem) {
    uint64_t native[]={value,count,flags,op,width,mem ? 1ULL : form==2 && width==8 ? 2ULL : 0ULL,0,0,0};
    amd64_phase6_native(native);
    auto code=encode(op,width,form,mem);
    if (form==2) code.back()=static_cast<uint8_t>(count);
    memory.loadBuffer(0,code);
    auto& s=cpu.amd64State();
    constexpr uint64_t address=4093;
    s.setRIP(0); s.setRegister(0,mem ? address : value);
    s.setRegister(1,count); s.setRFLAGS(flags);
    if (mem) memory.write<uint64_t>(address,value);
    const auto result=cpu.step(memory);
    const uint64_t actual=mem ? memory.read<uint64_t>(address) : s.getRegister(0);
    const uint64_t expected=mem ? (value & ~mask(width)) | (native[6] & mask(width)) : native[6];
    const uint64_t bits=defined(op,width,count);
    if (result!=Result::CONTINUE || actual!=expected || ((s.getRFLAGS()^native[7])&bits) ||
        ((s.getRFLAGS()^flags)&~status) || s.getRIP()!=code.size() || s.getRegister(1)!=count) {
        std::cerr << std::hex << "shift op=" << op << " width=" << width << " count=" << count
                  << " value=" << value << " flags=" << flags << " form=" << form << " mem=" << mem
                  << " actual=" << actual << "/" << s.getRFLAGS() << " expected=" << expected
                  << "/" << native[7] << " mask=" << bits << std::dec << '\n';
        throw std::runtime_error("native shift mismatch");
    }
    // Undefined flags are preserved by the emulator policy.
    if (count & (width==64 ? 63U : 31U))
        require(((s.getRFLAGS()^flags)&(status & ~bits))==0,"undefined flag policy");
}

void nativeCases() {
    ia64::Memory memory(8192,false);
    ia64::AMD64ISAPlugin cpu;
    uint64_t exhaustive=0, wider=0, rng=seed;
    for (unsigned op=0;op<7;++op)
        for (unsigned value=0;value<256;++value) for (unsigned n=0;n<256;++n)
            for (unsigned polarity=0;polarity<2;++polarity)
                for (unsigned c=0;c<(op==2 || op==3 ? 2U : 1U);++c) {
                    const uint64_t flags=0x202 | (polarity ? status & ~cf : 0) |
                        (op==2 || op==3 ? c : polarity);
                    for (unsigned form : {1U,2U}) {
                        compare(cpu,memory,op,8,n,0xa5a5a5a5a5a5a500ULL|value,flags,form,false);
                        ++exhaustive;
                    }
                }
    for (unsigned width : {8U,16U,32U,64U}) {
        const uint64_t m=mask(width), sign=1ULL<<(width-1);
        const std::array<uint64_t,8> values={0,1,2,sign-1,sign,sign+1,m-1,m};
        const std::array<unsigned,16> counts={0,1,2,7,8,9,15,16,17,31,32,33,63,64,65,255};
        for (unsigned op=0;op<7;++op) for (unsigned form=0;form<3;++form)
            for (bool mem : {false,true}) {
                for (uint64_t value:values) for (unsigned n:counts) for (unsigned p=0;p<2;++p) {
                    if (form==0 && n!=1) continue;
                    compare(cpu,memory,op,width,n,value | (~m & 0xa5a5a5a5a5a5a5a5ULL),
                            0x202 | (p ? status : 0),form,mem); ++wider;
                }
                for (unsigned i=0;i<64;++i) {
                    uint64_t value=randomWord(rng), n=randomWord(rng)&255, flags=randomWord(rng);
                    if (form==0) n=1;
                    compare(cpu,memory,op,width,static_cast<unsigned>(n),value,0x202|(flags&status),form,mem);
                    ++wider;
                }
            }
    }
    std::cout << "  Native exhaustive=" << exhaustive << " directed/random=" << wider
              << " seed=0x" << std::hex << seed << std::dec << '\n';
}
#endif

#if GUIDE_XOS_AMD64_PHASE6_NATIVE
extern "C" void amd64_phase3_run(uint64_t*,uint8_t*,uint8_t*,void (*)());
extern "C" void amd64_phase6_extract();
extern "C" void amd64_phase6_construct();
extern "C" void amd64_phase6_signed();
extern "C" void amd64_phase6_rotate();
extern "C" void amd64_phase6_carry();
extern "C" void amd64_phase6_memory();
extern "C" void amd64_phase6_loop();

#ifdef _WIN32
static volatile LONG probeFault=0;
static volatile LONG probeAccess=0;
static LONG CALLBACK probeHandler(EXCEPTION_POINTERS* p) {
    if (p->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
        p->ContextRecord->Rip!=reinterpret_cast<uint64_t>(amd64_phase6_probe_instruction))
        return EXCEPTION_CONTINUE_SEARCH;
    probeFault=1;
    probeAccess=static_cast<LONG>(p->ExceptionRecord->ExceptionInformation[0]);
    p->ContextRecord->Rip=reinterpret_cast<uint64_t>(amd64_phase6_probe_resume);
    return EXCEPTION_CONTINUE_EXECUTION;
}
void nativeMemoryProbe() {
    void* page=VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    require(page!=nullptr,"native allocation");
    void* handler=AddVectoredExceptionHandler(1,probeHandler);
    if (!handler) { VirtualFree(page,0,MEM_RELEASE); throw std::runtime_error("native handler"); }
    bool valid=true;
    for (DWORD protection : {PAGE_READONLY,PAGE_NOACCESS,PAGE_READWRITE}) {
        DWORD old=0;
        if (!VirtualProtect(page,4096,protection,&old)) { valid=false; break; }
        for (unsigned n : {0U,1U,32U}) {
            probeFault=0; probeAccess=0;
            amd64_phase6_probe(page,n);
            std::cout << "  Native memory protection=" << protection << " count=" << n
                      << " fault=" << probeFault << " access=" << probeAccess << '\n';
            if ((protection==PAGE_READWRITE && probeFault) ||
                (protection!=PAGE_READWRITE && !probeFault)) valid=false;
        }
    }
    RemoveVectoredExceptionHandler(handler); VirtualFree(page,0,MEM_RELEASE);
    require(valid,"native memory access probe");
}
#endif

void encodings() {
    const std::string root=std::string(GUIDE_XOS_AMD64_PHASE3_DIR)+"/phase6_encoding/";
    std::ifstream bin(root+"encodings.bin",std::ios::binary), manifest(root+"encodings.tsv");
    require(bool(bin)&&bool(manifest),"encoding fixtures missing");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(bin)),{});
    ia64::Memory memory(code.size(),false); memory.loadBuffer(0,code);
    ia64::AMD64ISAPlugin cpu;
    size_t offset=0,length=0,cursor=0,total=0;
    unsigned width=0,form=0,count=0; int dst=0; std::string name;
    while (manifest >> offset >> length >> name >> width >> dst >> form >> count) {
        require(offset==cursor && offset+length<=code.size(),"encoding bounds");
        cpu.setPC(offset);
        const auto decoded=cpu.decode(memory);
        require(decoded.valid && decoded.instructionLength==length &&
                decoded.disassembly.substr(0,decoded.disassembly.find(' '))==name,"encoding decode");
        const auto& ins=*cpu.lastDecodedInstruction();
        const auto& d=ins.destination;
        require(ins.width==width && d.width==width,"encoding width");
        if (dst==-1) {
            require(d.kind==ia64::AMD64Operand::Kind::Memory && d.memory.base==3 &&
                    d.memory.index==1 && d.memory.scale==2 && d.memory.displacement==0x1234,
                    "encoding SIB");
        } else {
            require(d.kind==ia64::AMD64Operand::Kind::Register &&
                    d.reg==(dst>=16 ? dst-16 : dst) && d.highByte==(dst>=16),"encoding register");
        }
        if (form==1) require(ins.source.kind==ia64::AMD64Operand::Kind::Register &&
                            ins.source.reg==1 && ins.source.width==8,"CL source");
        else require(ins.source.kind==ia64::AMD64Operand::Kind::Immediate &&
                     ins.source.immediate==count,"count source");
        cursor+=length; ++total;
    }
    require(cursor==code.size() && total==2017,"encoding count");
    std::cout << "  Independently verified encodings=" << total << " bytes=" << cursor << '\n';
}

void workload(unsigned id,void (*body)()) {
    constexpr uint64_t base=0x1000,dataBase=0x3000,stackTop=0x8000,exit=0xf000;
    std::ifstream file(std::string(GUIDE_XOS_AMD64_PHASE3_DIR)+"/phase6_"+std::to_string(id)+".bin",
                       std::ios::binary);
    require(bool(file),"workload fixture missing");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(file)),{});
    std::array<uint8_t,1024> data; data.fill(0xa5);
    const auto put=[&](size_t off,uint64_t value) { std::memcpy(data.data()+off,&value,8); };
    put(0,id==2 ? 0x8000000000000011ULL : id==6 ? 0x2d : 0xfedcba9876543210ULL);
    put(8,id==2 ? 0x123456789abcdef0ULL : 0x8000000000000001ULL);
    auto nativeData=data;
    alignas(16) std::array<uint8_t,8224> nativeStack; nativeStack.fill(0xa5);
    std::array<uint64_t,17> native{};
    amd64_phase3_run(native.data(),nativeData.data(),nativeStack.data()+8192,body);
    ia64::VirtualMachine vm(65536,1,"AMD64"), restored(65536,1,"AMD64");
    require(vm.init() && restored.init() && vm.loadProgram(code.data(),code.size(),base),"VM setup");
    vm.getMemory().Write(dataBase,data.data(),data.size());
    std::array<uint8_t,8192> stack; stack.fill(0xa5);
    vm.getMemory().Write(stackTop-stack.size(),stack.data(),stack.size());
    vm.getMemory().write<uint64_t>(stackTop-8,exit);
    vm.setEntryPoint(base);
    auto* context=vm.getCPUContext(0);
    auto* cpu=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(cpu!=nullptr,"VM CPU");
    auto& state=cpu->amd64State();
    for (unsigned r=0;r<16;++r) state.setRegister(r,r);
    state.setRegister(4,stackTop-8); state.setRegister(7,dataBase);
    std::vector<ia64::DebuggerSnapshot> snapshots;
    bool beforeCarry=false,afterCarry=false,rotated=false,branch=false,mem=false,loop=false,afterMem=false;
    Op previous=Op::NOP;
    for (unsigned i=0;cpu->getPC()!=exit && i<1000;++i) {
        const auto decoded=cpu->decode(vm.getMemory()); require(decoded.valid,"workload decode");
        const auto ins=*cpu->lastDecodedInstruction();
        if (id==4 && ins.operation==Op::RCL && !beforeCarry) {
            require((state.getRFLAGS()&1)!=0,"incoming carry checkpoint");
            snapshots.push_back(vm.createSnapshot()); beforeCarry=true;
        }
        if (id==4 && previous==Op::RCL && !rotated) {
            require((state.getRFLAGS()&1)!=0,"outgoing carry checkpoint");
            snapshots.push_back(vm.createSnapshot()); rotated=true;
        }
        if (id==4 && ins.operation==Op::ADC && !afterCarry) {
            snapshots.push_back(vm.createSnapshot()); afterCarry=true;
        }
        if (id==6 && previous==Op::SHR && ins.operation==Op::JCC && !branch) {
            snapshots.push_back(vm.createSnapshot()); branch=true;
        }
        if (id==5 && ins.destination.kind==ia64::AMD64Operand::Kind::Memory &&
            ins.operation==Op::ROL && !mem) {
            snapshots.push_back(vm.createSnapshot()); mem=true;
        }
        if (id==6 && ins.operation==Op::ROL && !loop) {
            snapshots.push_back(vm.createSnapshot()); loop=true;
        }
        require(vm.stepCPU(0),"workload execution");
        if (id==5 && mem && !afterMem && ins.operation==Op::ROL) {
            snapshots.push_back(vm.createSnapshot()); afterMem=true;
        }
        previous=ins.operation;
    }
    constexpr uint64_t retired[]={10,9,8,7,11,7,38};
    require(cpu->getPC()==exit && context->instructionsExecuted==retired[id],"workload retirement");
    require((id!=4 || (beforeCarry && afterCarry && rotated)) && (id!=5 || (mem && afterMem)) &&
            (id!=6 || (branch && loop)),"checkpoint coverage");
    std::array<uint8_t,1024> actual{};
    vm.getMemory().Read(dataBase,actual.data(),actual.size());
    require(actual==nativeData,"workload memory");
    vm.getMemory().Read(stackTop-stack.size(),stack.data(),stack.size());
    require(std::memcmp(stack.data(),nativeStack.data(),stack.size()-8)==0,"workload stack");
    for (unsigned r=0;r<16;++r) {
        const uint64_t expected=r==4 ? reinterpret_cast<uint64_t>(nativeStack.data()+8192) :
            r==7 ? reinterpret_cast<uint64_t>(nativeData.data()) : state.getRegister(r);
        require(expected==native[r],"workload register");
    }
    require(((state.getRFLAGS()^native[16])&status)==0,"workload flags");
    const auto final=vm.createSnapshot();
    for (const auto& snap:snapshots) {
        require(restored.restoreSnapshot(snap),"restore snapshot");
        const auto remaining=final.cpus[0].instructionsExecuted-snap.cpus[0].instructionsExecuted;
        require(restored.run(remaining)==remaining,"resume workload");
        const auto continued=restored.createSnapshot();
        require(final.memory.data==continued.memory.data &&
                final.cpus[0].runtime.pluginState==continued.cpus[0].runtime.pluginState &&
                final.cpus[0].instructionsExecuted==continued.cpus[0].instructionsExecuted &&
                final.cyclesExecuted==continued.cyclesExecuted,"snapshot continuation");
    }
    std::cout << "  Workload " << id << " retired=" << context->instructionsExecuted
              << " checkpoints=" << snapshots.size() << '\n';
}
#endif

void aliasesAndFailures() {
    ia64::Memory memory(1024,false);
    ia64::AMD64ISAPlugin cpu;
    auto& s=cpu.amd64State();
    // High byte, REX low byte, extended register, and CL destination.
    struct Case { std::vector<uint8_t> code; unsigned reg; bool high; unsigned width; };
    const std::vector<Case> cases={{{0xd0,0xe4},0,true,8},{{0x40,0xd0,0xe4},4,false,8},
        {{0x40,0xd0,0xe6},6,false,8},{{0x40,0xd0,0xe7},7,false,8},
        {{0x41,0xd0,0xe0},8,false,8},{{0x49,0xd1,0xe7},15,false,64},
        {{0xd2,0xe1},1,false,8},{{0xd3,0xe1},1,false,32}};
    for (const auto& c:cases) {
        for (unsigned r=0;r<16;++r) s.setRegister(r,0x123456789abcde81ULL+r);
        s.setRIP(0); s.setRFLAGS(0x8d7);
        const uint64_t old=s.getRegister(c.reg);
        const uint64_t v=(old>>(c.high?8:0))&mask(c.width);
        const unsigned n=(c.code[0]==0xd2 || c.code[0]==0xd3) ? (s.getRegister(1)&255) : 1;
        uint64_t native[]={v,n,0x8d7,4,c.width,0,0,0,0};
#if GUIDE_XOS_AMD64_PHASE6_NATIVE
        amd64_phase6_native(native);
#endif
        memory.loadBuffer(0,c.code);
        require(cpu.step(memory)==Result::CONTINUE,"alias step");
        const unsigned shift=c.high?8:0;
        const uint64_t expected=c.width==32 ? native[6] :
            (old & ~(mask(c.width)<<shift)) | ((native[6]&mask(c.width))<<shift);
        require(s.getRegister(c.reg)==expected && ((s.getRFLAGS()^native[7])&defined(4,c.width,n))==0,
                "register alias mismatch");
    }
    // RCX is both the address and the count.
    memory.loadBuffer(0,{0xd2,0x21}); s.setRegister(1,257); s.setRIP(0);
    memory.write<uint8_t>(257,3);
    require(cpu.step(memory)==Result::CONTINUE && memory.read<uint8_t>(257)==6 &&
            s.getRegister(1)==257,"RCX address/count alias");
    // RIP relative immediate follows the displacement.
    memory.loadBuffer(0,{0xc1,0x25,0xf9,0xff,0xff,0xff,1});
    s.setRIP(0);
    require(cpu.step(memory)==Result::CONTINUE && memory.read<uint32_t>(0)!=0x25c1,"RIP immediate overlap");
    for (unsigned mode=0;mode<4;++mode) for (unsigned n : {0U,1U}) {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(0,{0x48,0xc1,0x23,static_cast<uint8_t>(n)});
        m.write<uint64_t>(252,0x123456789abcdef0ULL);
        if (mode==0) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::READ);
        if (mode==1) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE);
        if (mode==2) m.GetMMU().UnmapPage(256);
        s.setRegister(3,mode==3 ? 0x0000800000000000ULL : 252);
        s.setRIP(0); s.setRFLAGS(0x8d7);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{},after{};
        s.serialize(before.data()); const auto ram=m.CreateSnapshot().data;
        require(cpu.step(m)==Result::EXCEPTION,"memory failure missing");
        s.serialize(after.data());
        require(before==after && ram==m.CreateSnapshot().data,"imprecise memory failure");
    }
    for (const std::vector<uint8_t>& code:std::vector<std::vector<uint8_t>>{
        {0xf0,0xd1,0x23},{0xd1,0xf0},{0xc1,0xe0},{0xd3},{0xc1,0x25,0,0},
        {0xf3,0xd1,0xe0},{0x67,0xd1,0xe0}}) {
        ia64::Memory m(code.size(),false); m.loadBuffer(0,code); s.setRIP(0);
        require(!cpu.decode(m).valid,"invalid shift accepted");
    }
    // The immediate and opcode may straddle an instruction-fetch page.
    {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(254,{0xc1,0xe0,0x03});
        s.setRIP(254); s.setRegister(0,7); s.setRFLAGS(0x8d7);
        require(cpu.step(m)==Result::CONTINUE && s.getRegister(0)==56 && s.getRIP()==257,
                "cross-page immediate fetch");
        m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE);
        s.setRIP(254); s.setRFLAGS(0x8d7);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{},after{};
        s.serialize(before.data());
        require(!cpu.decode(m).valid,"inaccessible immediate accepted");
        s.serialize(after.data());
        require(before==after,"failed fetch changed state");
    }
    // A zero-count read/modify/write still requires writable ordinary RAM.
    {
        ia64::VirtualMachine vm(65536,1,"AMD64");
        require(vm.init(),"failure VM init");
        const uint8_t code[]={0x48,0xc1,0x23,0};
        require(vm.loadProgram(code,sizeof(code),0x1000),"failure VM load");
        vm.setEntryPoint(0x1000);
        auto* context=vm.getCPUContext(0);
        auto* plugin=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
        require(plugin!=nullptr,"failure VM CPU");
        auto& state=plugin->amd64State();
        state.setRegister(3,0x3000); state.setRFLAGS(0x8d7);
        dynamic_cast<ia64::Memory&>(vm.getMemory()).GetMMU().SetPagePermissions(0x3000,ia64::PermissionFlags::READ);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{},after{};
        state.serialize(before.data()); const auto snapshot=vm.createSnapshot();
        require(!vm.stepCPU(0),"failed shift retired");
        state.serialize(after.data()); const auto final=vm.createSnapshot();
        require(before==after && snapshot.memory.data==final.memory.data &&
                snapshot.cpus[0].instructionsExecuted==final.cpus[0].instructionsExecuted &&
                snapshot.cpus[0].cyclesExecuted==final.cpus[0].cyclesExecuted &&
                snapshot.cyclesExecuted==final.cyclesExecuted,"imprecise VM failure");
    }
    std::vector<uint8_t> longest(12,0x66);
    longest.insert(longest.end(),{0xc1,0xe0,1});
    memory.loadBuffer(0,longest); s.setRIP(0); require(cpu.decode(memory).valid,"15 byte shift");
    longest.insert(longest.begin(),0x66);
    memory.loadBuffer(0,longest); s.setRIP(0); require(!cpu.decode(memory).valid,"16 byte shift");
}
}
void runAMD64ShiftRotateTests() {
#if GUIDE_XOS_AMD64_PHASE6_NATIVE
    encodings();
#ifdef _WIN32
    nativeMemoryProbe();
#endif
    nativeCases();
    aliasesAndFailures();
    workload(0,amd64_phase6_extract);
    workload(1,amd64_phase6_construct);
    workload(2,amd64_phase6_signed);
    workload(3,amd64_phase6_rotate);
    workload(4,amd64_phase6_carry);
    workload(5,amd64_phase6_memory);
    workload(6,amd64_phase6_loop);
#else
    throw std::runtime_error("Win64 native shift reference unavailable");
#endif
}


