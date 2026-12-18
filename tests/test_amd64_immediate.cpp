#include "AMD64ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"

#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#if GUIDE_XOS_AMD64_PHASE4_NATIVE
extern "C" void amd64_phase4_native(uint64_t*);
extern "C" void amd64_phase3_run(uint64_t*, uint8_t*, uint8_t*, void (*)());
extern "C" void amd64_phase4_loop_body();
extern "C" void amd64_phase4_stack_body();
extern "C" void amd64_phase4_multi_body();
extern "C" void amd64_phase4_memory_body();
extern "C" void amd64_phase4_flags_body();
#endif

namespace {
using Result = ia64::ISAExecutionResult;
constexpr uint64_t status = 0x8d5, af = 0x10, seed = 0x6a09e667f3bcc909ULL;
void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
uint64_t mask(unsigned width) {
    return width == 64 ? ~0ULL : (1ULL << width) - 1;
}
uint64_t randomWord(uint64_t& x) {
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return x;
}
void append(std::vector<uint8_t>& code, uint64_t value, unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) code.push_back(static_cast<uint8_t>(value >> (8*i)));
}
std::vector<uint8_t> encoding(unsigned op, unsigned width, unsigned form, uint64_t raw) {
    std::vector<uint8_t> code;
    if (width == 16) code.push_back(0x66);
    if (width == 64) code.push_back(0x48);
    if (form == 0) {
        code.push_back(static_cast<uint8_t>(op*8 + (width == 8 ? 4 : 5)));
    } else {
        code.push_back(width == 8 ? 0x80 : form == 2 ? 0x83 : 0x81);
        code.push_back(static_cast<uint8_t>(0xc0 | (op << 3)));
    }
    append(code, raw, width == 8 || form == 2 ? 1 : width == 64 ? 4 : width/8);
    return code;
}
uint64_t extended(uint64_t raw, unsigned bits, bool sign) {
    raw &= mask(bits);
    if (sign && (raw & (1ULL << (bits-1)))) raw |= ~mask(bits);
    return raw;
}
#if GUIDE_XOS_AMD64_PHASE4_NATIVE
void compare(ia64::AMD64ISAPlugin& cpu, ia64::Memory& mem, unsigned op, unsigned width,
             unsigned form, uint64_t lhs, uint64_t raw, unsigned carry) {
    auto code = encoding(op, width, form, raw);
    const unsigned bits = width == 8 || form == 2 ? 8 : width == 64 ? 32 : width;
    const uint64_t rhs = extended(raw, bits, form == 2 || width == 64);
    uint64_t native[] = {lhs, rhs, carry, op, width, 0, 0};
    amd64_phase4_native(native);
    mem.loadBuffer(0, code);
    auto& state = cpu.amd64State();
    state.setRIP(0);
    state.setRegister(0, lhs);
    state.setRegister(15, 0x123456789abcdef0ULL);
    const uint64_t initialFlags = 0x212 | carry;
    state.setRFLAGS(initialFlags);
    check(cpu.step(mem) == Result::CONTINUE, cpu.lastDiagnostic());
    const bool logical = op == 1 || op == 4 || op == 6;
    const uint64_t defined = logical ? status & ~af : status;
    if (state.getRegister(0) != native[5] ||
        ((state.getRFLAGS() ^ native[6]) & defined) ||
        (state.getRFLAGS() & ~status) != (initialFlags & ~status) ||
        (logical && ((state.getRFLAGS() ^ initialFlags) & af)) ||
        state.getRegister(15) != 0x123456789abcdef0ULL || state.getRIP() != code.size()) {
        std::cerr << std::hex << "op=" << op << " width=" << width << " form=" << form
                  << " lhs=" << lhs << " rhs=" << rhs << " carry=" << carry
                  << " actual=" << state.getRegister(0) << "/" << state.getRFLAGS()
                  << " native=" << native[5] << "/" << native[6] << std::dec << '\n';
        throw std::runtime_error("native arithmetic mismatch");
    }
}
void nativeArithmetic() {
    ia64::Memory mem(256, false);
    ia64::AMD64ISAPlugin cpu;
    uint64_t cases = 0;
    for (unsigned op=0;op<8;++op)
        for (unsigned carry=0;carry<((op == 2 || op == 3) ? 2U : 1U);++carry)
            for (unsigned lhs=0;lhs<256;++lhs)
                for (unsigned rhs=0;rhs<256;++rhs) {
                    compare(cpu, mem, op, 8, 1, 0xabcdef1234567800ULL | lhs, rhs, carry);
                    ++cases;
                }
    std::cout << "  Native exhaustive byte cases=" << cases << '\n';
    uint64_t rng = seed;
    cases = 0;
    for (unsigned width : {8U,16U,32U,64U}) {
        const uint64_t m = mask(width), sign = 1ULL << (width-1);
        const std::array<uint64_t, 8> boundaries = {0,1,15,16,sign-1,sign,m-1,m};
        for (unsigned op=0;op<8;++op)
            for (unsigned form=0;form<(width == 8 ? 2U : 3U);++form)
                for (unsigned carry=0;carry<2;++carry) {
                    for (uint64_t lhs : boundaries)
                        for (uint64_t rhs : boundaries) {
                            compare(cpu, mem, op, width, form, lhs | (~m & 0xa5a5a5a5a5a5a5a5ULL), rhs, carry);
                            ++cases;
                        }
                    for (unsigned i=0;i<128;++i) {
                        const auto lhs = randomWord(rng), rhs = randomWord(rng);
                        compare(cpu, mem, op, width, form, lhs, rhs, carry);
                        ++cases;
                    }
                }
    }
    std::cout << "  Native directed/random cases=" << cases << " seed=0x" << std::hex << seed << std::dec << '\n';
}
#endif

void independentEncodings() {
#if GUIDE_XOS_AMD64_PHASE4_NATIVE
    const std::string root=GUIDE_XOS_AMD64_PHASE3_CHECKED;
    std::ifstream bin(root+"/amd64_phase4_encodings.bin",std::ios::binary);
    std::ifstream manifest(root+"/amd64_phase4_encodings.tsv");
    check(bin && manifest,"encoding fixture missing");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(bin)),{});
    ia64::Memory mem(code.size(),false); mem.loadBuffer(0,code);
    ia64::AMD64ISAPlugin cpu;
    size_t offset=0,length=0,count=0,cursor=0;
    unsigned width=0;
    uint64_t immediate=0;
    std::string mnemonic;
    while (manifest >> offset >> length >> mnemonic >> width >> immediate) {
        check(offset==cursor && length && offset+length<=code.size(),"encoding manifest bounds");
        cpu.setPC(offset);
        const auto decoded=cpu.decode(mem);
        check(decoded.valid && decoded.instructionLength==length &&
              decoded.disassembly.substr(0,decoded.disassembly.find(' '))==mnemonic &&
              cpu.lastDecodedInstruction()->width==width &&
              cpu.lastDecodedInstruction()->source.immediate==immediate,
              "independent encoding at "+std::to_string(offset));
        cursor+=length; ++count;
    }
    check(cursor==code.size() && count==264,"encoding manifest count");
    std::cout << "  Independent encoding boundaries=" << count << '\n';
#endif
}

void aliasesAndMemory() {
    ia64::Memory mem(1024, true, 256);
    ia64::AMD64ISAPlugin cpu;
    auto& s = cpu.amd64State();
    for (unsigned reg=0;reg<16;++reg) {
        for (unsigned width : {8U,16U,32U,64U}) {
            std::vector<uint8_t> code;
            if (width == 16) code.push_back(0x66);
            if (width == 64 || reg >= 8 || (width == 8 && reg >= 4))
                code.push_back(static_cast<uint8_t>(0x40 | (width == 64 ? 8 : 0) | (reg >= 8 ? 1 : 0)));
            code.push_back(width == 8 ? 0x80 : 0x83);
            code.push_back(static_cast<uint8_t>(0xc0 | (reg & 7)));
            code.push_back(1);
            mem.loadBuffer(0,code);
            s.setRIP(0);
            for (unsigned r=0;r<16;++r) s.setRegister(r, 0x1122334455667780ULL + r);
            const auto old = s.getRegister(reg);
            check(cpu.step(mem) == Result::CONTINUE, cpu.lastDiagnostic());
            const uint64_t expected = width == 32 ? ((old+1)&mask(32)) :
                (old & ~mask(width)) | ((old+1)&mask(width));
            check(s.getRegister(reg) == expected, "register width/REX alias");
        }
    }
    for (unsigned high=0;high<4;++high) {
        mem.loadBuffer(0,{0x80,static_cast<uint8_t>(0xc4+high),1});
        s.setRIP(0);
        s.setRegister(high,0x123456789abcff42ULL);
        check(cpu.step(mem) == Result::CONTINUE && s.getRegister(high) == 0x123456789abc0042ULL,
              "legacy high-byte alias");
    }
    // RIP-relative immediate follows the displacement and is part of next RIP.
    mem.loadBuffer(32,{0x48,0x83,0x05,0x19,0,0,0,1});
    mem.write<uint64_t>(65, 9);
    s.setRIP(32);
    check(cpu.step(mem) == Result::CONTINUE && mem.read<uint64_t>(65) == 10, "RIP immediate length");
    // SIB with base/index alias and unaligned cross-page data.
    mem.loadBuffer(0,{0x48,0x83,0x04,0x5b,1}); // [rbx+rbx*2]
    s.setRegister(3,85); s.setRIP(0);
    mem.write<uint64_t>(255, 0xffff);
    check(cpu.step(mem) == Result::CONTINUE && mem.read<uint64_t>(255) == 0x10000, "SIB cross-page");
    for (unsigned mode=0;mode<5;++mode) {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(0,{0x48,0x83,static_cast<uint8_t>(mode == 3 ? 0x3b : 0x03),1});
        m.write<uint64_t>(252,7);
        if (mode == 0 || mode == 3) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::READ);
        if (mode == 1) m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE);
        if (mode == 4) m.GetMMU().UnmapPage(256);
        s.setRIP(0); s.setRegister(3,mode == 2 ? 0x0000800000000000ULL : 252); s.setRFLAGS(0x8d7);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{};
        s.serialize(before.data());
        const auto ram = m.CreateSnapshot().data;
        const auto result = cpu.step(m);
        if (mode == 3) check(result == Result::CONTINUE && s.getRIP() == 4, "read-only CMP");
        else {
            std::array<uint8_t,ia64::AMD64State::kSerializedSize> after{};
            s.serialize(after.data());
            check(result == Result::EXCEPTION && before == after && ram == m.CreateSnapshot().data,
                  "precise failed RMW");
        }
    }
    for (const std::vector<uint8_t>& code : std::vector<std::vector<uint8_t>>{
             {0x82,0xc0,1},{0xf0,0x83,0x03,1},{0xf3,0x83,0xc0,1},
             {0x67,0x83,0xc0,1},{0x48,0x81,0xc0,1,2}}) {
        ia64::Memory m(code.size(),false); m.loadBuffer(0,code); s.setRIP(0);
        check(!cpu.decode(m).valid, "unsupported or truncated encoding accepted");
    }
    {
        ia64::Memory m(1024,true,256);
        m.loadBuffer(254,{0x48,0x83,0xc0,1});
        s.setRIP(254);
        check(cpu.step(m) == Result::CONTINUE && s.getRIP() == 258, "cross-page fetch");
        m.GetMMU().SetPagePermissions(256,ia64::PermissionFlags::NONE);
        s.setRIP(254);
        check(!cpu.decode(m).valid, "cross-page immediate fetch denial");
    }
    {
        ia64::Memory m(256,false);
        m.loadBuffer(0,{0x80,0x05,0xf9,0xff,0xff,0xff,1}); // add byte [rip-7],1
        s.setRIP(0);
        check(cpu.step(m) == Result::CONTINUE && m.read<uint8_t>(0) == 0x81 && s.getRIP() == 7,
              "instruction overlap");
    }
    {
        ia64::VirtualMachine vm(65536,1,"AMD64");
        check(vm.init(),"failure VM init");
        const std::vector<uint8_t> code={0x48,0x83,0x03,1};
        check(vm.loadProgram(code.data(),code.size(),0x1000),"failure VM load");
        vm.setEntryPoint(0x1000);
        auto* context=vm.getCPUContext(0);
        auto* cpu=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
        check(cpu != nullptr,"failure VM CPU");
        cpu->amd64State().setRegister(3,0x3000);
        cpu->amd64State().setRFLAGS(0x8d7);
        dynamic_cast<ia64::Memory&>(vm.getMemory()).GetMMU().SetPagePermissions(0x3000,ia64::PermissionFlags::READ);
        std::array<uint8_t,ia64::AMD64State::kSerializedSize> before{},after{};
        cpu->amd64State().serialize(before.data());
        const auto snap=vm.createSnapshot();
        check(!vm.stepCPU(0),"read-only VM RMW accepted");
        cpu->amd64State().serialize(after.data());
        const auto failed=vm.createSnapshot();
        check(before==after && snap.memory.data==failed.memory.data &&
              snap.cpus[0].instructionsExecuted==failed.cpus[0].instructionsExecuted &&
              snap.cpus[0].cyclesExecuted==failed.cpus[0].cyclesExecuted &&
              snap.cyclesExecuted==failed.cyclesExecuted,"failed VM RMW retired");
    }

}
#if GUIDE_XOS_AMD64_PHASE4_NATIVE
void workload(const std::string& name, void (*body)(), const std::vector<uint64_t>& expected,
              uint64_t expectedRax, uint64_t retired) {
    constexpr uint64_t codeBase=0x1000, dataBase=0x3000, stackTop=0x8000, exit=0xf000;
    std::ifstream bin(std::string(GUIDE_XOS_AMD64_PHASE4_DIR)+"/phase4_"+name+".bin",std::ios::binary);
    std::ifstream checked(std::string(GUIDE_XOS_AMD64_PHASE3_CHECKED)+"/amd64_phase4_"+name+".bin",std::ios::binary);
    check(bool(bin) && bool(checked), name+" binary missing");
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(bin)),{});
    const std::vector<uint8_t> expectedCode((std::istreambuf_iterator<char>(checked)),{});
    check(code==expectedCode,name+" assembled bytes differ");
    auto nativeData = std::array<uint8_t,256>{};
    nativeData.fill(0xa5);
    alignas(16) std::array<uint8_t,8224> nativeStack;
    nativeStack.fill(0xa5);
    std::array<uint64_t,17> native{};
    amd64_phase3_run(native.data(), nativeData.data(), nativeStack.data()+8192, body);
    ia64::VirtualMachine vm(65536,1,"AMD64"), restored(65536,1,"AMD64");
    check(vm.init() && restored.init() && vm.loadProgram(code.data(),code.size(),codeBase),name+" init");
    std::array<uint8_t,256> initial; initial.fill(0xa5);
    vm.getMemory().Write(dataBase,initial.data(),initial.size());
    std::array<uint8_t,8192> stackInitial; stackInitial.fill(0xa5);
    vm.getMemory().Write(stackTop-8192,stackInitial.data(),stackInitial.size());
    vm.getMemory().write<uint64_t>(stackTop-8,exit);
    vm.setEntryPoint(codeBase);
    auto* context=vm.getCPUContext(0);
    auto* cpu=dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    check(cpu != nullptr,name+" CPU");
    auto& state=cpu->amd64State();
    for (unsigned r=0;r<16;++r) state.setRegister(r,r);
    state.setRegister(4,stackTop-8); state.setRegister(7,dataBase);
    std::vector<ia64::DebuggerSnapshot> snapshots;
    bool afterCarry=false, beforeCarry=false, beforeCompareBranch=false, stack=false, memory=false;
    bool previousCompare=false;
    using Op=ia64::AMD64DecodedInstruction::Operation;
    for (unsigned n=0;cpu->getPC()!=exit && n<2000;++n) {
        auto decoded=cpu->decode(vm.getMemory());
        check(decoded.valid,name+" decode "+decoded.disassembly);
        const auto ins=*cpu->lastDecodedInstruction();
        if (name=="multi" && !beforeCarry && (ins.operation==Op::ADC || ins.operation==Op::SBB)) {
            check((state.getRFLAGS()&1)!=0,"carry checkpoint missing CF");
            snapshots.push_back(vm.createSnapshot()); beforeCarry=true;
        }
        if (name=="flags" && !beforeCompareBranch && ins.operation==Op::JCC &&
            previousCompare) {
            snapshots.push_back(vm.createSnapshot()); beforeCompareBranch=true;
        }
        if (name=="stack" && !stack && ins.operation==Op::CALL) {
            snapshots.push_back(vm.createSnapshot()); stack=true;
        }
        if (name=="memory" && !memory && ins.destination.kind==ia64::AMD64Operand::Kind::Memory &&
            ins.operation==Op::OR) {
            snapshots.push_back(vm.createSnapshot()); memory=true;
        }
        check(vm.stepCPU(0),name+" execution "+cpu->lastDiagnostic());
        previousCompare=ins.operation==Op::CMP;
        if (name=="multi" && !afterCarry && ins.operation==Op::ADD && (state.getRFLAGS()&1)) {
            snapshots.push_back(vm.createSnapshot()); afterCarry=true;
        }
    }
    check(cpu->getPC()==exit && state.getRegister(4)==stackTop && state.getRegister(0)==expectedRax,
          name+" result or stack");
    check(context->instructionsExecuted==retired,name+" retirement count");
    check((name!="multi" || (afterCarry && beforeCarry)) &&
          (name!="flags" || beforeCompareBranch) && (name!="stack" || stack) &&
          (name!="memory" || memory),name+" checkpoint coverage");
    std::array<uint8_t,256> actual{};
    vm.getMemory().Read(dataBase,actual.data(),actual.size());
    check(actual==nativeData,name+" native memory");
    for (size_t i=0;i<expected.size();++i) {
        uint64_t value=0;
        std::memcpy(&value,actual.data()+8*i,8);
        check(value==expected[i],name+" output "+std::to_string(i));
    }
    for (unsigned r=0;r<16;++r) {
        uint64_t value=state.getRegister(r);
        if (r==4) value=reinterpret_cast<uint64_t>(nativeStack.data()+8192);
        if (r==7) value=reinterpret_cast<uint64_t>(nativeData.data());
        check(value==native[r],name+" native register "+std::to_string(r));
    }
    check(((state.getRFLAGS()^native[16])&status)==0,name+" native flags");
    std::array<uint8_t,8192> guestStack{};
    vm.getMemory().Read(stackTop-8192,guestStack.data(),guestStack.size());
    const uint64_t nativeCode=reinterpret_cast<uint64_t>(body);
    for (size_t off=0;off<8192-8;off+=8) {
        uint64_t guestWord=0,nativeWord=0;
        std::memcpy(&guestWord,guestStack.data()+off,8);
        std::memcpy(&nativeWord,nativeStack.data()+off,8);
        if (nativeWord>=nativeCode && nativeWord<nativeCode+code.size())
            nativeWord=codeBase+nativeWord-nativeCode;
        check(guestWord==nativeWord,name+" native stack offset "+std::to_string(off));
    }
    const auto final=vm.createSnapshot();
    for (const auto& snap:snapshots) {
        check(restored.restoreSnapshot(snap),name+" restore");
        const auto remaining=final.cpus[0].instructionsExecuted-snap.cpus[0].instructionsExecuted;
        check(restored.run(remaining)==remaining,name+" resume");
        const auto continued=restored.createSnapshot();
        check(final.memory.data==continued.memory.data &&
              final.cpus[0].runtime.pluginState==continued.cpus[0].runtime.pluginState &&
              final.cpus[0].instructionsExecuted==continued.cpus[0].instructionsExecuted &&
              final.cyclesExecuted==continued.cyclesExecuted,name+" continuation");
    }
    std::cout << "  " << name << " retired=" << final.cpus[0].instructionsExecuted
              << " checkpoints=" << snapshots.size() << " native state and memory agree\n";
}
#endif
} // namespace

void runAMD64ImmediateTests() {
#if GUIDE_XOS_AMD64_PHASE4_NATIVE
    independentEncodings();
    nativeArithmetic();
    aliasesAndMemory();
    workload("loop",amd64_phase4_loop_body,{5050},5050,404);
    workload("stack",amd64_phase4_stack_body,{42},42,19);
    workload("multi",amd64_phase4_multi_body,{0,0,1,~0ULL,6},~0ULL,17);
    workload("memory",amd64_phase4_memory_body,{86},1,10);
    workload("flags",amd64_phase4_flags_body,{1},1,15);
#else
    throw std::runtime_error("Win64 native reference unavailable");
#endif
}
