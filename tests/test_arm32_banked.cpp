#include "ARM32ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using State = ia64::ARM32ISAState;
using Result = ia64::ISAExecutionResult;
int checks = 0, failures = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) { ++failures; std::cerr << "[BANKED] FAIL " << message << '\n'; }
}
template<class F> bool throws(F f) {
    try { f(); } catch (const std::exception&) { return true; }
    return false;
}
constexpr std::array<uint32_t,7> modes = {0x10,0x11,0x12,0x13,0x17,0x1B,0x1F};
void mode(State& s, uint32_t m) { s.setCPSR((s.getCPSR() & ~31U) | m); }
std::vector<uint8_t> fixture(const char* name = "a32_banked_fixture.bin") {
    std::ifstream in(std::string(GUIDEXOS_ARM32_FIXTURE_DIR) + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
ia64::ARM32ISAPlugin* plugin(ia64::VirtualMachine& vm) {
    auto* c = vm.getCPUContext(0);
    return c ? dynamic_cast<ia64::ARM32ISAPlugin*>(c->isaPlugin.get()) : nullptr;
}
void instruction(ia64::Memory& memory, uint32_t word) {
    uint8_t b[4] = {uint8_t(word),uint8_t(word>>8),uint8_t(word>>16),uint8_t(word>>24)};
    memory.Write(0, b, 4);
}
std::vector<uint8_t> encode(const State& s) {
    std::vector<uint8_t> bytes(s.getStateSize()); s.serialize(bytes.data()); return bytes;
}
void testBanks() {
    State s;
    for (auto m : modes) {
        State::Mode decoded;
        check(State::decodeMode(m, decoded) && uint32_t(decoded)==m, "mode decode");
        mode(s,m);
        check(s.isPrivileged()==(m!=0x10), "privilege");
        check(s.hasSPSR()==(m!=0x10 && m!=0x1F), "SPSR availability");
        if (!s.hasSPSR()) check(throws([&]{s.getSPSR();}) && throws([&]{s.setSPSR(0x1D3);}), "no SPSR");
    }
    for (uint32_t m=0; m<32; ++m) {
        State::Mode decoded;
        bool expected=false;
        for (auto x:modes) if(x==m) expected=true;
        check(State::decodeMode(m,decoded)==expected, "all mode encodings");
    }
    // Each distinct physical bank receives unique values.
    for (size_t i=0;i<8;++i) s.writeRegister(i,0x100+i);
    for (size_t n=0;n<modes.size();++n) {
        mode(s,modes[n]);
        if (modes[n]!=0x1F) {
            for(size_t i=8;i<13;++i) s.writeRegister(i,(modes[n]==0x11?0xF100:0x8100)+i);
            s.writeRegister(13,0xD000+n); s.writeRegister(14,0xE000+n);
        }
        if(s.hasSPSR()) s.setSPSR(0x1D3U | (uint32_t(n+1)<<28));
    }
    // User and System share SP/LR. Non-FIQ high registers are shared.
    for(auto from:modes) for(auto to:modes) {
        mode(s,from);
        std::array<uint32_t,16> before{};
        for(size_t i=0;i<16;++i) before[i]=s.readRegister(i);
        const uint32_t cpsr=s.getCPSR();
        mode(s,to); mode(s,from);
        for(size_t i=0;i<16;++i) check(s.readRegister(i)==before[i],"pair round-trip register");
        check(s.getCPSR()==cpsr,"mode pair preserves other CPSR bits");
        mode(s,to);
        for(size_t i=0;i<8;++i) check(s.readRegister(i)==0x100+i,"shared low");
        for(size_t i=8;i<13;++i) check(s.readRegister(i)==(to==0x11?0xF100:0x8100)+i,"high bank");
    }
    for(size_t n=0;n<modes.size();++n) {
        mode(s,modes[n]);
        const size_t bankIndex=modes[n]==0x1F?0:n;
        check(s.readRegister(13)==0xD000+bankIndex && s.readRegister(14)==0xE000+bankIndex,"SP/LR bank");
        if(s.hasSPSR()) check(s.getSPSR()==(0x1D3U|(uint32_t(n+1)<<28)),"independent SPSR");
    }
    const auto before=encode(s);
    check(throws([&]{s.setCPSR(0x14);}) && throws([&]{s.setCPSR(0x1F3);}) &&
          throws([&]{s.setCPSR(0x010001D3);}),"reject invalid mode and execution states");
    check(encode(s)==before,"invalid CPSR atomic");
}
void testInstructions() {
    ia64::Memory memory(64,false);
    ia64::ARM32ISAPlugin p;
    auto& s=static_cast<State&>(p.getState());
    for(auto m:modes) for(unsigned saved=0;saved<2;++saved) for(unsigned fields=1;fields<16;++fields) {
        s.reset(); mode(s,m);
        s.writeRegister(0,0xA80F01D2);
        const uint32_t old=saved && s.hasSPSR()?s.getSPSR():s.getCPSR();
        instruction(memory,0xE120F000U|(saved<<22)|(fields<<16));
        const auto initial=encode(s);
        const auto result=p.step(memory);
        if(saved && !s.hasSPSR()) {
            check(result==Result::EXCEPTION && encode(s)==initial,"missing SPSR rejects atomically");
            continue;
        }
        uint32_t bytes=0;
        for(unsigned i=0;i<4;++i) if(fields&(1U<<i)) bytes|=0xFFU<<(8*i);
        const uint32_t allowed=0xF80F0000U|((saved || m!=0x10)?0x1DFU:0);
        const uint32_t mask=bytes&allowed;
        const uint32_t expected=(old&~mask)|(0xA80F01D2U&mask);
        check(result==Result::CONTINUE,"MSR register field mask executes");
        check((saved?s.getSPSR():s.getCPSR())==expected,"MSR field and privilege mask");
        check(s.getPC()==4,"MSR advances");
    }
    for(auto from:modes) for(auto to:modes) {
        s.reset(); mode(s,from);
        s.writeRegister(0,0xC0U|to);
        instruction(memory,0xE121F000);
        const uint32_t before=s.getCPSR();
        check(p.step(memory)==Result::CONTINUE,"mode pair MSR executes");
        check((s.getCPSR()&31U)==(from==0x10?from:to),"mode pair privilege");
        check((s.getCPSR()&~31U)==(before&~31U),"mode pair preserves unrelated CPSR");
        check(s.getPC()==4,"mode pair advances PC");
    }
    s.reset(); s.writeRegister(0,0x14);
    instruction(memory,0xE121F000);
    auto initial=encode(s);
    check(p.step(memory)==Result::EXCEPTION && encode(s)==initial,"invalid CPSR mode rejected atomically");
    s.reset(); s.writeRegister(0,0x20|0x13);
    instruction(memory,0xE16FF000);
    initial=encode(s);
    check(p.step(memory)==Result::EXCEPTION && encode(s)==initial,"unsupported saved Thumb rejected");
    s.reset(); s.writeRegister(0,0x200|0x13);
    instruction(memory,0xE12FF000);
    initial=encode(s);
    check(p.step(memory)==Result::EXCEPTION && encode(s)==initial,"unsupported endian rejected");
    s.reset(); s.setCPSR(0x400001D3);
    instruction(memory,0x1121F000); // NE, condition false, invalid source mode
    s.writeRegister(0,0x14);
    check(p.step(memory)==Result::CONTINUE && s.getCPSR()==0x400001D3 && s.getPC()==4,"failed condition skips MSR");
    s.reset(); instruction(memory,0xE10F1000);
    check(p.step(memory)==Result::CONTINUE && s.readRegister(1)==0x1D3,"MRS CPSR");
    s.reset(); mode(s,0x10); instruction(memory,0xE14F1000);
    initial=encode(s);
    check(p.step(memory)==Result::EXCEPTION && encode(s)==initial,"MRS without SPSR rejected");
    for(uint32_t word : {0xE10FF000U,0xE12FF00FU,0xE120F000U,0xE320F000U,0xF10F0000U}) {
        s.reset(); instruction(memory,word); initial=encode(s);
        check(p.step(memory)==Result::EXCEPTION && encode(s)==initial,"unsupported status encoding");
    }
}
void testSerialization() {
    State s;
    for(size_t n=0;n<modes.size();++n) {
        mode(s,modes[n]);
        for(size_t i=0;i<15;++i) s.writeRegister(i,0x1000*n+i);
        if(s.hasSPSR()) s.setSPSR(0x1D3U|uint32_t(n+1)<<28);
    }
    s.setPC(0x1000);
    ia64::ARM32ISAPlugin p;
    for(auto m:modes) {
        mode(s,m);
        auto bytes=encode(s);
        check(p.deserialize_state(bytes) && p.serialize_state()==bytes,"all banks round trip in each mode");
        for(size_t n=0;n<bytes.size();++n) {
            std::vector<uint8_t> truncated(bytes.begin(),bytes.begin()+n);
            check(!p.deserialize_state(truncated) && p.serialize_state()==bytes,"truncated atomic");
        }
        for(size_t offset : {size_t(0),size_t(4),size_t(5),size_t(6),size_t(7),size_t(128),size_t(132),size_t(136)}) {
            auto bad=bytes;
            if(offset==128) bad[offset]|=1;
            else if(offset==132 || offset==136) bad[offset]=0x14;
            else bad[offset]^=0x80;
            check(!p.deserialize_state(bad) && p.serialize_state()==bytes,"malformed atomic");
        }
    }
    std::vector<uint8_t> legacy(76,0);
    legacy[0]='G';legacy[1]='X';legacy[2]='A';legacy[3]='R';legacy[4]=1;legacy[6]=68;
    legacy[8+13*4]=0x44; legacy[72]=0xD3;legacy[73]=1;
    check(p.deserialize_state(legacy),"version 1 migration");
    auto& migrated=static_cast<State&>(p.getState());
    check(migrated.readRegister(13)==0x44 && migrated.getSPSR()==0x1D3,"legacy SVC and SPSR initialization");
    mode(migrated,0x12);
    check(migrated.readRegister(13)==0 && migrated.getSPSR()==0x1D3,"legacy inactive bank initialization");
    auto bad=legacy; bad[4]=2; auto snapshot=p.serialize_state();
    check(!p.deserialize_state(bad) && p.serialize_state()==snapshot,"short version 2 rejected");
}
void testReplay() {
    const auto code=fixture();
    check(!code.empty() && code.size()%4==0,"fixture present");
    if(code.empty()) return;
    ia64::VirtualMachine original(65536,1,"ARM32"), restored(65536,1,"ARM32");
    check(original.init() && restored.init(),"VM initialization");
    auto* a=plugin(original); auto* b=plugin(restored);
    check(a && b,"registered ARM32 plugins");
    if(!a || !b) return;
    original.getMemory().loadBuffer(0x1000,code); restored.getMemory().loadBuffer(0x1000,code);
    auto& s=static_cast<State&>(a->getState()); s.setPC(0x1000);
    std::array<bool,7> seen{};
    for(size_t i=0;i<code.size()/4;++i) {
        for(size_t n=0;n<modes.size();++n) if(uint32_t(s.getMode())==modes[n] && !seen[n]) {
            seen[n]=true;
            check(b->deserialize_state(a->serialize_state()),"checkpoint each mode");
            // Replay the remaining suffix in the restored production VM.
            for(size_t j=i;j<code.size()/4;++j) check(restored.step(),"restored suffix step");
        }
        check(original.step(),"original fixture step");
    }
    for(bool value:seen) check(value,"each mode checkpointed");
    check(a->serialize_state()==b->serialize_state(),"last restored suffix agrees");
}
void printTrace(const State& s, size_t index) {
    std::printf("TRACE {\"index\":%zu,\"cpsr\":%u,\"registers\":[",index,s.getCPSR());
    for(size_t r=0;r<16;++r) std::printf("%s%u",r?",":"",s.readRegister(r));
    std::printf("],\"spsr\":");
    if(s.hasSPSR()) std::printf("%u",s.getSPSR()); else std::printf("null");
    std::printf("}\n");
}
}
int runArm32BankedTests() {
    testBanks(); testInstructions(); testSerialization(); testReplay();
    std::cout<<"ARM32 banked checks: "<<checks<<", failures: "<<failures<<'\n';
    return failures?1:0;
}
int traceArm32BankedFixture() {
    auto code=fixture();
    if(code.empty() || code.size()%4) return 1;
    ia64::VirtualMachine vm(65536,1,"ARM32");
    if(!vm.init()) return 1;
    auto* p=plugin(vm); if(!p) return 1;
    auto& s=static_cast<State&>(p->getState());
    s.setPC(0x1000); vm.getMemory().loadBuffer(0x1000,code);
    printTrace(s,0);
    for(size_t i=0;i<code.size()/4;++i) {
        if(!vm.step()) { std::cerr<<"Trace step failed "<<i<<'\n'; return 1; }
        printTrace(s,i+1);
    }
    return 0;
}


int traceArm32FoundationFixture() {
    auto code=fixture("a32_dp_fixture.bin");
    if(code.size()!=84) return 1;
    ia64::VirtualMachine vm(65536,1,"ARM32");
    if(!vm.init()) return 1;
    auto* p=plugin(vm); if(!p) return 1;
    auto& s=static_cast<State&>(p->getState());
    s.setPC(0x1000);
    s.writeRegister(1,0xFFFFFFFF); s.writeRegister(3,0x7FFFFFFF);
    s.writeRegister(6,0x80000000); s.writeRegister(8,0x456789AB);
    s.writeRegister(11,0xF0F0F0F0); s.writeRegister(12,0x0F0F0F0F);
    s.writeRegister(13,0x55005500);
    vm.getMemory().loadBuffer(0x1000,code);
    printTrace(s,0);
    for(size_t i=0;i<21;++i) {
        if(!vm.step()) return 1;
        printTrace(s,i+1);
    }
    return 0;
}
