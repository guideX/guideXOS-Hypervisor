#include "AMD64ISAPlugin.h"
#include "memory.h"
#include "VirtualMachine.h"

#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

#if GUIDE_XOS_AMD64_PHASE5_NATIVE
extern "C" void amd64_phase5_native(uint64_t*);
extern "C" void amd64_phase3_run(uint64_t*, uint8_t*, uint8_t*, void (*)());
extern "C" void amd64_phase5_sum_body();
extern "C" void amd64_phase5_search_body();
extern "C" void amd64_phase5_multi_body();
extern "C" void amd64_phase5_counter_body();
extern "C" void amd64_phase5_bits_body();
extern "C" void amd64_phase5_memory_body();
#endif

namespace {
using Op = ia64::AMD64DecodedInstruction::Operation;
using Result = ia64::ISAExecutionResult;
constexpr uint64_t status = 0x8d5, af = 0x10, seed = 0xbb67ae8584caa73bULL;
constexpr uint64_t address = 4093;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
uint64_t mask(unsigned width) { return width == 64 ? ~0ULL : (1ULL << width) - 1; }
uint64_t randomWord(uint64_t& x) {
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return x;
}

// Forms 0/1 use registers, 2/3 use memory as destination/source.
std::vector<uint8_t> encode(unsigned op, unsigned width, unsigned form) {
    std::vector<uint8_t> code;
    if (width == 16) code.push_back(0x66);
    if (width == 64) code.push_back(0x48);
    const bool memory = form >= 2;
    if (op >= 8 && op <= 11) {
        code.push_back(static_cast<uint8_t>((op <= 9 ? 0xfe : 0xf6) + (width != 8)));
        const unsigned group = op == 8 ? 0 : op == 9 ? 1 : op == 11 ? 2 : 3;
        code.push_back(static_cast<uint8_t>((memory ? 0x03 : 0xc0) | (group << 3)));
    } else if (op == 12) {
        code.push_back(static_cast<uint8_t>(width == 8 ? 0x84 : 0x85));
        code.push_back(static_cast<uint8_t>(memory ? 0x13 : 0xd0));
    } else {
        const bool regDest = (form & 1U) != 0;
        code.push_back(static_cast<uint8_t>(op * 8 + (width != 8) + (regDest ? 2 : 0)));
        code.push_back(static_cast<uint8_t>(memory ? (regDest ? 0x03 : 0x13) :
                                                       (regDest ? 0xc2 : 0xd0)));
    }
    return code;
}

#if GUIDE_XOS_AMD64_PHASE5_NATIVE
void compare(ia64::AMD64ISAPlugin& cpu, ia64::Memory& mem, unsigned op, unsigned width,
             unsigned form, uint64_t lhs, uint64_t rhs, uint64_t initialFlags) {
    const auto code = encode(op, width, form);
    uint64_t native[] = {lhs, rhs, initialFlags, op, width, 0, 0};
    amd64_phase5_native(native);
    mem.loadBuffer(0, code);
    const bool memoryDest = form == 2;
    const bool memorySource = form == 3;
    const uint64_t memoryBefore = memoryDest ? lhs : rhs;
    if (form >= 2) mem.write<uint64_t>(address, memoryBefore);
    auto& state = cpu.amd64State();
    state.setRIP(0);
    state.setRegister(0, memoryDest ? 0xabcdef9876543210ULL : lhs);
    state.setRegister(2, rhs);
    state.setRegister(3, address);
    state.setRegister(15, 0x123456789abcdef0ULL);
    state.setRFLAGS(initialFlags);
    require(cpu.step(mem) == Result::CONTINUE, "execution failed");
    const uint64_t defined = (op == 1 || op == 4 || op == 6 || op == 12) ? status & ~af : status;
    const uint64_t expectedMemory = (memoryBefore & ~mask(width)) | (native[5] & mask(width));
    const bool resultOK = memoryDest ? mem.read<uint64_t>(address) == expectedMemory &&
                                     state.getRegister(0) == 0xabcdef9876543210ULL :
                                     state.getRegister(0) == native[5];
    if (!resultOK || ((state.getRFLAGS() ^ native[6]) & defined) ||
        ((state.getRFLAGS() ^ initialFlags) & ~status) ||
        ((defined & af) == 0 && ((state.getRFLAGS() ^ initialFlags) & af)) ||
        state.getRegister(2) != rhs || state.getRegister(3) != address ||
        state.getRegister(15) != 0x123456789abcdef0ULL || state.getRIP() != code.size() ||
        (memorySource && mem.read<uint64_t>(address) != memoryBefore)) {
        std::cerr << std::hex << "op=" << op << " width=" << width << " form=" << form
                  << " lhs=" << lhs << " rhs=" << rhs << " flags=" << initialFlags
                  << " actual=" << state.getRegister(0) << "/" << state.getRFLAGS()
                  << " native=" << native[5] << "/" << native[6] << std::dec << '\n';
        throw std::runtime_error("native mismatch");
    }
}

void nativeCases() {
    ia64::Memory mem(8192, false);
    ia64::AMD64ISAPlugin cpu;
    uint64_t count = 0;
    for (unsigned op=0; op<=12; ++op) {
        if (op >= 8 && op <= 11) {
            for (unsigned x=0; x<256; ++x) for (unsigned cf=0; cf<2; ++cf) {
                compare(cpu,mem,op,8,0,0xabcdef1234567800ULL|x,0,
                        0x202 | (status & (x*0x101ULL) & ~1ULL) | cf);
                ++count;
            }
        } else {
            for (unsigned cf=0; cf<((op == 2 || op == 3) ? 2U : 1U); ++cf)
                for (unsigned x=0; x<256; ++x) for (unsigned y=0; y<256; ++y) {
                    const unsigned form = op == 12 ? 0 : ((x ^ y) & 1U);
                    compare(cpu,mem,op,8,form,0xabcdef1234567800ULL|x,y,
                            0x202 | (status & ((x ^ (y << 3)) * 0x101ULL) & ~1ULL) | cf);
                    ++count;
                }
        }
    }
    std::cout << "  Native exhaustive cases=" << count << '\n';
    uint64_t rng=seed;
    count=0;
    for (unsigned width : {8U,16U,32U,64U}) {
        const uint64_t m=mask(width), sign=1ULL << (width-1);
        const std::array<uint64_t,8> edges={0,1,15,16,sign-1,sign,m-1,m};
        for (unsigned op=0; op<=12; ++op) {
            for (unsigned form=0; form<4; ++form) {
                if ((op >= 8 && op <= 12 && (form == 1 || form == 3))) continue;
                for (uint64_t x : edges) for (uint64_t y : edges) {
                    for (unsigned cf=0; cf<2; ++cf) {
                        compare(cpu,mem,op,width,form,x | (~m & 0xa5a5a5a5a5a5a5a5ULL),y,
                                0x202 | (status & ~1ULL) | cf);
                        ++count;
                    }
                }
                for (unsigned i=0; i<128; ++i) {
                    const auto x=randomWord(rng), y=randomWord(rng), f=randomWord(rng);
                    compare(cpu,mem,op,width,form,x,y,0x202 | (f & status));
                    ++count;
                }
            }
        }
    }
    std::cout << "  Native directed/random cases=" << count << " seed=0x" << std::hex << seed
              << std::dec << '\n';
}

void independentEncodings() {
    const std::string root=std::string(GUIDE_XOS_AMD64_PHASE3_DIR)+"/phase5_encoding/";
    std::ifstream binary(root+"encodings.bin",std::ios::binary), manifest(root+"encodings.tsv");
    require(bool(binary) && bool(manifest),"encoding fixtures missing");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(binary)),{});
    ia64::Memory mem(code.size(),false);
    mem.loadBuffer(0,code);
    ia64::AMD64ISAPlugin cpu;
    auto operandMatches=[](const ia64::AMD64Operand& operand, int reg, unsigned width) {
        using Kind=ia64::AMD64Operand::Kind;
        if (operand.width!=width) return false;
        if (reg == -1) {
            const auto& m=operand.memory;
            return operand.kind==Kind::Memory && m.base==3 && m.index==1 &&
                   m.scale==2 && m.displacement==0x1234 && !m.ripRelative;
        }
        return operand.kind==Kind::Register && operand.reg==(reg>=16 ? reg-16 : reg) &&
               operand.highByte==(reg>=16);
    };
    size_t offset=0,length=0,count=0,cursor=0;
    unsigned width=0;
    int dst=0,src=0;
    std::string mnemonic;
    while (manifest >> offset >> length >> mnemonic >> width >> dst >> src) {
        require(offset==cursor && length && offset+length<=code.size(),"encoding bounds");
        cpu.setPC(offset);
        const auto decoded=cpu.decode(mem);
        require(decoded.valid && decoded.instructionLength==length &&
                decoded.disassembly.substr(0,decoded.disassembly.find(' '))==mnemonic,
                "encoding mnemonic or length");
        const auto& ins=*cpu.lastDecodedInstruction();
        require(ins.width==width && operandMatches(ins.destination,dst,width) &&
                (src == -2 || operandMatches(ins.source,src,width)),"encoding operands");
        cursor+=length; ++count;
    }
    require(cursor==code.size() && count>200,"encoding count");
    std::cout << "  Independent encoding boundaries=" << count << '\n';
}

void aliasAndFailureCases() {
    struct Alias {
        std::vector<uint8_t> code;
        unsigned op, width, dst, src;
        bool dstHigh, srcHigh;
    };
    const std::vector<Alias> aliases={
        {{0x00,0xc4},0,8,0,0,true,false},       // add ah,al
        {{0x10,0xe0},2,8,0,0,false,true},       // adc al,ah
        {{0x28,0xe4},5,8,0,0,true,true},        // sub ah,ah
        {{0x40,0x00,0xec},0,8,4,5,false,false}, // add spl,bpl
        {{0x40,0x00,0xfe},0,8,6,7,false,false}, // add sil,dil
        {{0x45,0x00,0xf8},0,8,8,15,false,false},
        {{0x45,0x01,0xc0},0,32,8,8,false,false},
        {{0x4d,0x01,0xc7},0,64,15,8,false,false},
        {{0x66,0x01,0xd0},0,16,0,2,false,false}
    };
    ia64::Memory mem(1024,false);
    ia64::AMD64ISAPlugin cpu;
    auto& s=cpu.amd64State();
    for (const auto& a:aliases) {
        for (unsigned r=0;r<16;++r) s.setRegister(r,0x123456789abcde80ULL+r);
        s.setRIP(0); s.setRFLAGS(0x8d7);
        const uint64_t old=s.getRegister(a.dst), source=s.getRegister(a.src);
        const uint64_t lhs=(old >> (a.dstHigh ? 8 : 0)) & mask(a.width);
        const uint64_t rhs=(source >> (a.srcHigh ? 8 : 0)) & mask(a.width);
        uint64_t native[]={lhs,rhs,0x8d7, a.op,a.width,0,0};
        amd64_phase5_native(native);
        mem.loadBuffer(0,a.code);
        require(cpu.step(mem)==Result::CONTINUE,"alias execution");
        const unsigned shift=a.dstHigh ? 8 : 0;
        const uint64_t expected=a.width==32 ? native[5] :
            (old & ~(mask(a.width)<<shift)) | ((native[5]&mask(a.width))<<shift);
        require(s.getRegister(a.dst)==expected && ((s.getRFLAGS()^native[6])&status)==0,
                "alias result or flags");
    }
    for (bool dest : {false,true}) {
        mem.loadBuffer(0,{0x48,static_cast<uint8_t>(dest ? 0x01 : 0x03),0x1b});
        mem.write<uint64_t>(256,7);
        s.setRegister(3,256); s.setRIP(0);
        require(cpu.step(mem)==Result::CONTINUE,"address alias execution");
        require(dest ? mem.read<uint64_t>(256)==263 && s.getRegister(3)==256 :
                       s.getRegister(3)==263 && mem.read<uint64_t>(256)==7,"address alias result");
    }
    for (unsigned op=0;op<=12;++op) for (unsigned mode=0;mode<4;++mode) {
        ia64::Memory m(1024,true,256);
        auto code=encode(op,64,2);
        m.loadBuffer(0,code);
        m.write<uint64_t>(252,0x123456789abcdef0ULL);
        if (mode==0) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::READ);
        if (mode==1) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE);
        if (mode==2) m.GetMMU().UnmapPage(256);
        s.setRegister(3,mode==3 ? 0x0000800000000000ULL : 252);
        s.setRegister(2,7); s.setRIP(0); s.setRFLAGS(0x8d7);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{},after{};
        s.serialize(before.data());
        const auto ram=m.CreateSnapshot().data;
        const auto result=cpu.step(m);
        if (mode==0 && (op==7 || op==12)) {
            require(result==Result::CONTINUE && m.CreateSnapshot().data==ram,"read-only comparison");
        } else {
            s.serialize(after.data());
            require(result==Result::EXCEPTION && before==after && m.CreateSnapshot().data==ram,
                    "precise memory failure");
        }
    }
    for (unsigned op=0;op<8;++op) {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(0,encode(op,64,3));
        m.write<uint64_t>(252,7);
        m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::READ);
        s.setRIP(0); s.setRegister(3,252);
        require(cpu.step(m)==Result::CONTINUE,"read-only memory source");
    }
    std::vector<uint8_t> longest(13,0x66);
    longest.insert(longest.end(),{0x01,0xc0});
    mem.loadBuffer(0,longest); s.setRIP(0);
    require(cpu.decode(mem).valid,"15-byte instruction");
    longest.insert(longest.begin(),0x66);
    mem.loadBuffer(0,longest); s.setRIP(0);
    require(!cpu.decode(mem).valid,"16-byte instruction accepted");
    mem.loadBuffer(0,{0x66,0x48,0x01,0xd0});
    s.setRIP(0); s.setRegister(0,0xffffffffULL); s.setRegister(2,1);
    require(cpu.step(mem)==Result::CONTINUE && s.getRegister(0)==0x100000000ULL,"REX.W precedence");
    mem.loadBuffer(0,{0x48,0x66,0x01,0xd0});
    s.setRIP(0); s.setRegister(0,0xffff); s.setRegister(2,1);
    require(cpu.step(mem)==Result::CONTINUE && s.getRegister(0)==0,"legacy prefix after REX");
    mem.loadBuffer(0,{0x00,0x05,0xfa,0xff,0xff,0xff});
    s.setRIP(0); s.setRegister(0,1);
    require(cpu.step(mem)==Result::CONTINUE && mem.read<uint8_t>(0)==1 && s.getRIP()==6,
            "instruction overlap");
    for (const std::vector<uint8_t>& code:std::vector<std::vector<uint8_t>>{
            {0xf0,0x01,0x03},{0xfe,0xd0},{0xff,0xd8},{0xf6,0xc0},{0xf7,0xe0},
            {0x48,0x03,0x84},{0x48,0x85,0x04}}) {
        ia64::Memory m(code.size(),false); m.loadBuffer(0,code); s.setRIP(0);
        require(!cpu.decode(m).valid,"unsupported or truncated instruction");
    }
    ia64::VirtualMachine vm(65536,1,"AMD64");
    require(vm.init(),"failure VM init");
    const std::vector<uint8_t> code={0x48,0x11,0x13}; // adc [rbx],rdx
    require(vm.loadProgram(code.data(),code.size(),0x1000),"failure VM load");
    vm.setEntryPoint(0x1000);
    auto* context=vm.getCPUContext(0);
    auto* plugin=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(plugin!=nullptr,"failure VM CPU");
    plugin->amd64State().setRegister(3,0x3000);
    plugin->amd64State().setRFLAGS(0x8d7);
    dynamic_cast<ia64::Memory&>(vm.getMemory()).GetMMU().SetPagePermissions(0x3000,ia64::PermissionFlags::READ);
    std::array<uint8_t,ia64::AMD64State::kSerializedSize> stateBefore{},stateAfter{};
    plugin->amd64State().serialize(stateBefore.data());
    const auto before=vm.createSnapshot();
    require(!vm.stepCPU(0),"failed VM RMW retired");
    const auto after=vm.createSnapshot();
    plugin->amd64State().serialize(stateAfter.data());
    require(before.memory.data==after.memory.data,"failed VM RMW changed RAM");
    require(stateBefore==stateAfter,"failed VM RMW changed architecture");
    require(before.cpus[0].instructionsExecuted==after.cpus[0].instructionsExecuted &&
            before.cpus[0].cyclesExecuted==after.cpus[0].cyclesExecuted &&
            before.cyclesExecuted==after.cyclesExecuted,"failed VM RMW retired");
}

void workload(unsigned id, void (*body)(), bool found, uint64_t expected, uint64_t retired) {
    constexpr uint64_t codeBase=0x1000, dataBase=0x3000, stackTop=0x8000, exit=0xf000;
    std::ifstream file(std::string(GUIDE_XOS_AMD64_PHASE3_DIR)+"/phase5_"+std::to_string(id)+".bin",
                       std::ios::binary);
    require(bool(file), "workload binary missing");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(file)), {});
    std::array<uint8_t,1024> data;
    data.fill(0xa5);
    auto put = [&](size_t off, uint64_t value) { std::memcpy(data.data()+off,&value,8); };
    if (id == 0) for (unsigned i=0;i<100;++i) put(i*8,i+1);
    if (id == 1) {
        for (unsigned i=0;i<5;++i) put(i*8,(i+1)*10);
        put(48,found ? 30 : 99);
    }
    if (id == 5) { put(0,5); put(8,11); put(16,0x123); }
    auto nativeData=data;
    alignas(16) std::array<uint8_t,8224> nativeStack;
    nativeStack.fill(0xa5);
    std::array<uint64_t,17> native{};
    amd64_phase3_run(native.data(),nativeData.data(),nativeStack.data()+8192,body);
    ia64::VirtualMachine vm(65536,1,"AMD64"), restored(65536,1,"AMD64");
    require(vm.init() && restored.init() && vm.loadProgram(code.data(),code.size(),codeBase), "VM setup");
    vm.getMemory().Write(dataBase,data.data(),data.size());
    std::array<uint8_t,8192> stack;
    stack.fill(0xa5);
    vm.getMemory().Write(stackTop-stack.size(),stack.data(),stack.size());
    vm.getMemory().write<uint64_t>(stackTop-8,exit);
    vm.setEntryPoint(codeBase);
    auto* context=vm.getCPUContext(0);
    auto* cpu=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(cpu != nullptr, "VM CPU");
    auto& state=cpu->amd64State();
    for (unsigned r=0;r<16;++r) state.setRegister(r,r);
    state.setRegister(4,stackTop-8);
    state.setRegister(7,dataBase);
    std::vector<ia64::DebuggerSnapshot> checkpoints;
    bool carryAdd=false, beforeAdc=false, beforeSbb=false, unary=false, testBranch=false, memory=false;
    bool previousTest=false, memoryAfter=false;
    for (unsigned n=0;cpu->getPC()!=exit && n<2000;++n) {
        const auto decoded=cpu->decode(vm.getMemory());
        require(decoded.valid, "workload decode");
        const auto ins=*cpu->lastDecodedInstruction();
        if (id == 2 && ins.operation == Op::ADC && !beforeAdc) {
            require((state.getRFLAGS()&1)!=0,"ADC checkpoint carry");
            checkpoints.push_back(vm.createSnapshot()); beforeAdc=true;
        }
        if (id == 2 && ins.operation == Op::SBB && !beforeSbb) {
            require((state.getRFLAGS()&1)!=0,"SBB checkpoint borrow");
            checkpoints.push_back(vm.createSnapshot()); beforeSbb=true;
        }
        if (id == 4 && previousTest && ins.operation == Op::JCC) {
            checkpoints.push_back(vm.createSnapshot()); testBranch=true;
        }
        if (id == 5 && !memory && ins.destination.kind == ia64::AMD64Operand::Kind::Memory &&
            ins.operation == Op::ADD) {
            checkpoints.push_back(vm.createSnapshot()); memory=true;
        }
        require(vm.stepCPU(0), "workload execution");
        previousTest=ins.operation==Op::TEST;
        if (id == 2 && !carryAdd && ins.operation == Op::ADD && (state.getRFLAGS()&1)) {
            checkpoints.push_back(vm.createSnapshot()); carryAdd=true;
        }
        if (id == 3 && !unary && ins.operation == Op::DEC) {
            require((state.getRFLAGS()&1)!=0,"DEC lost carry");
            checkpoints.push_back(vm.createSnapshot()); unary=true;
        }
        if (id == 5 && memory && !memoryAfter && ins.operation == Op::ADD) {
            checkpoints.push_back(vm.createSnapshot()); memoryAfter=true;
        }
    }
    require(cpu->getPC()==exit && state.getRegister(0)==expected &&
            context->instructionsExecuted==retired, "workload result or retirement");
    require((id!=2 || (carryAdd && beforeAdc && beforeSbb)) && (id!=3 || unary) &&
            (id!=4 || testBranch) && (id!=5 || (memory && memoryAfter)), "checkpoint coverage");
    std::array<uint8_t,1024> actual{};
    vm.getMemory().Read(dataBase,actual.data(),actual.size());
    require(actual==nativeData,"native workload memory");
    vm.getMemory().Read(stackTop-stack.size(),stack.data(),stack.size());
    require(std::memcmp(stack.data(),nativeStack.data(),stack.size()-8)==0,"native workload stack");
    for (unsigned r=0;r<16;++r) {
        const uint64_t value=r==4 ? reinterpret_cast<uint64_t>(nativeStack.data()+8192) :
                             r==7 ? reinterpret_cast<uint64_t>(nativeData.data()) : state.getRegister(r);
        require(value==native[r],"native workload registers");
    }
    require(((state.getRFLAGS()^native[16])&status)==0,"native workload flags");
    const auto final=vm.createSnapshot();
    for (const auto& snap:checkpoints) {
        require(restored.restoreSnapshot(snap),"restore workload");
        const auto remaining=final.cpus[0].instructionsExecuted-snap.cpus[0].instructionsExecuted;
        require(restored.run(remaining)==remaining,"resume workload");
        const auto continued=restored.createSnapshot();
        require(final.memory.data==continued.memory.data &&
                final.cpus[0].runtime.pluginState==continued.cpus[0].runtime.pluginState &&
                final.cpus[0].instructionsExecuted==continued.cpus[0].instructionsExecuted &&
                final.cyclesExecuted==continued.cyclesExecuted,"continuation mismatch");
    }
    std::cout << "  Workload " << id << (id==1 ? (found ? " found" : " missing") : "")
              << " retired=" << retired << " checkpoints=" << checkpoints.size() << '\n';
}
#endif
} // namespace

void runAMD64RegisterMemoryTests() {
#if GUIDE_XOS_AMD64_PHASE5_NATIVE
    independentEncodings();
    nativeCases();
    aliasAndFailureCases();
    workload(0,amd64_phase5_sum_body,true,5050,503);
    workload(1,amd64_phase5_search_body,true,2,20);
    workload(1,amd64_phase5_search_body,false,~0ULL,36);
    workload(2,amd64_phase5_multi_body,true,~0ULL,18);
    workload(3,amd64_phase5_counter_body,true,2,23);
    workload(4,amd64_phase5_bits_body,true,~0ULL,12);
    workload(5,amd64_phase5_memory_body,true,0x12d,10);
#else
    throw std::runtime_error("Win64 native reference unavailable");
#endif
}
