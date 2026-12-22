#include "ARM32ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {
using State = ia64::ARM32ISAState;
using Mode = State::Mode;
int checks = 0, failures = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok) { ++failures; std::cerr << "[EXCEPTION] " << message << '\n'; }
}
ia64::ARM32ISAPlugin* plugin(ia64::VirtualMachine& vm) {
    auto* cpu = vm.getCPUContext(0);
    return cpu ? dynamic_cast<ia64::ARM32ISAPlugin*>(cpu->isaPlugin.get()) : nullptr;
}
void mode(State& s, uint32_t m) { s.setCPSR((s.getCPSR() & ~31U) | m); }
void word(ia64::Memory& mem, uint32_t address, uint32_t value) {
    uint8_t bytes[] = {uint8_t(value),uint8_t(value>>8),uint8_t(value>>16),uint8_t(value>>24)};
    mem.Write(address, bytes, 4);
}
std::vector<uint8_t> fixture(const std::string& name) {
    std::ifstream f(std::string(GUIDEXOS_ARM32_FIXTURE_DIR)+"/a32_"+name+"_exception.bin",std::ios::binary);
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void seed(State& s) { s.setPC(0x1000); s.writeRegister(6,0x10); }
void trace(const State& s, size_t index) {
    std::printf("TRACE {\"index\":%zu,\"cpsr\":%u,\"registers\":[",index,s.getCPSR());
    for(size_t r=0;r<16;++r) std::printf("%s%u",r?",":"",s.readRegister(r));
    std::printf("],\"spsr\":");
    if(s.hasSPSR()) std::printf("%u",s.getSPSR()); else std::printf("null");
    std::printf("}\n");
}
struct Boundary { uint32_t pc, mode; };
std::vector<Boundary> boundaries(const std::string& name) {
    if(name=="same_mode") return {{0x1000,0x13},{0x1004,0x10},{8,0x13},{8,0x13}};
    if(name=="svc") return {{0x1000,0x13},{0x1004,0x10},{8,0x13},{12,0x13},{16,0x13},{20,0x13},
        {0x1008,0x10},{0x100c,0x10},{0x1010,0x10}};
    if(name=="udf") return {{0x1000,0x13},{0x1004,0x10},{4,0x1b},{8,0x1b},{12,0x1b},
        {0x1008,0x10},{0x100c,0x10},{0x1010,0x10}};
    if(name=="nested") return {{0x1000,0x13},{0x1004,0x10},{8,0x13},{12,0x13},
        {16,0x13},{20,0x13},{24,0x13},{4,0x1b},{8,0x1b},{28,0x13},
        {32,0x13},{0x1008,0x10},{0x100c,0x10},{0x1010,0x10}};
    return {};
}
void lifecycle(const std::string& name) {
    auto code=fixture(name); auto expected=boundaries(name);
    check(code.size()==0x1010 && !expected.empty(),"fixture present");
    if(code.size()!=0x1010 || expected.empty()) return;
    ia64::VirtualMachine vm(65536,1,"ARM32");
    check(vm.init(),"initialize production VM");
    auto* p=plugin(vm); check(p!=nullptr,"registered ARM32 plugin"); if(!p) return;
    vm.getMemory().loadBuffer(0,code);
    auto& s=static_cast<State&>(p->getState()); seed(s);
    std::vector<std::vector<uint8_t>> states;
    for(size_t i=0;i<expected.size();++i) {
        check(s.getPC()==expected[i].pc && (s.getCPSR()&31)==expected[i].mode,"PC and mode at boundary");
        states.push_back(p->serialize_state());
        if(i==2) {
            check(s.getSPSR()==0x110,"entry saves user CPSR");
            check(s.readRegister(14)==0x1008,"entry LR points to continuation");
            check((s.getCPSR() & ~31U)==0x180,"entry sets I and preserves A/F");
        }
        if(name=="nested" && i==7) {
            check((s.getSPSR()&31)==0x13 && s.readRegister(14)==28,"nested UND saved SVC state");
        }
        if(i+1<expected.size()) check(vm.step(),"guest instruction executes");
    }
    check(s.readRegister(7)==8,"resumed user instructions execute");
    check(s.readRegister(1)==(name=="udf"?0:7),"handler arithmetic");
    if(name=="udf") check(s.readRegister(3)==0x110 && s.readRegister(4)==9,"UND MRS and arithmetic");
    else check(s.readRegister(0)==0x110,"SVC MRS observes user CPSR");
    if(name=="nested") check(s.readRegister(2)==11 && (s.readRegister(3)&31)==0x13,"nested handler and resume");
    for(size_t start=0;start<states.size();++start) {
        ia64::VirtualMachine copy(65536,1,"ARM32"); check(copy.init(),"initialize continuation VM");
        auto* q=plugin(copy); check(q!=nullptr,"continuation plugin"); if(!q) continue;
        copy.getMemory().loadBuffer(0,code);
        check(q->deserialize_state(states[start]),"restore architectural state");
        for(size_t i=start+1;i<states.size();++i) {
            check(copy.step(),"restored guest step");
            check(q->serialize_state()==states[i],"restored state matches uninterrupted state");
        }
    }
}
void focused() {
    ia64::Memory mem(8192,false);
    ia64::ARM32ISAPlugin p;
    auto& s=static_cast<State&>(p.getState());
    constexpr std::array<uint32_t,7> modes={0x10,0x11,0x12,0x13,0x17,0x1b,0x1f};
    for(uint32_t source:modes) for(uint32_t insn:{0xEF000000U,0xEFFFFFFFU,0xE7F000F0U,0xE7FFFFFFU}) {
        bool svc=(insn&0x0f000000)==0x0f000000;
        s.reset();
        for(size_t n=0;n<modes.size();++n) {
            mode(s,modes[n]); s.writeRegister(13,0xA000+n); s.writeRegister(14,0xB000+n);
            for(size_t r=8;r<13;++r) s.writeRegister(r,(modes[n]==0x11?0xF000:0x8000)+r);
            if(s.hasSPSR()) s.setSPSR(0x1D3 | (uint32_t(n+1)<<28));
        }
        mode(s,source); s.setPC(0x1000);
        const uint32_t old=s.getCPSR();
        auto before=p.serialize_state();
        State expected=s;
        mode(expected,svc?0x13:0x1b);
        expected.setCPSR(expected.getCPSR() | 0x80);
        expected.setSPSR(old); expected.writeRegister(14,0x1004); expected.setPC(svc?8:4);
        word(mem,0x1000,insn);
        check(p.step(mem)==ia64::ISAExecutionResult::CONTINUE,"architectural exception executes");
        auto actual=p.serialize_state(); std::vector<uint8_t> exp(State::kSerializedSize); expected.serialize(exp.data());
        check(actual==exp && actual!=before,"all physical banks and status match entry");
    }
    for(uint32_t insn:{0x0F000000U,0x07F000F0U,0x01B0F00EU}) {
        s.reset(); s.setCPSR(0x1D3); s.setPC(0x1000); word(mem,0x1000,insn);
        check(p.step(mem)==ia64::ISAExecutionResult::CONTINUE && s.getPC()==0x1004 &&
              s.getCPSR()==0x1D3,"failed condition suppresses exception or return");
    }
    for(uint32_t insn:{0x0F000000U,0x07F000F0U}) {
        s.reset(); s.setCPSR(0x400001D3); s.setPC(0x1000); word(mem,0x1000,insn);
        check(p.step(mem)==ia64::ISAExecutionResult::CONTINUE &&
              s.getPC()==(insn==0x0F000000U?8U:4U) && s.getSPSR()==0x400001D3,
              "passed condition enters exception");
    }
    for(auto pair : {std::pair<uint32_t,const char*>{0xEF000000U,"#0x0"},
                      {0xEFFFFFFFU,"#0xffffff"}, {0xE7F000F0U,"#0x0"},
                      {0xE7FFFFFFU,"#0xffff"}}) {
        s.setPC(0x1000); word(mem,0x1000,pair.first);
        check(p.disassemble(mem,0x1000).find(pair.second)!=std::string::npos,"immediate disassembly boundary");
    }
    for(uint32_t m:{0x10U,0x1fU}) {
        s.reset(); mode(s,m); s.setPC(0x1000); word(mem,0x1000,0xE1B0F00E);
        auto old=p.serialize_state();
        check(p.step(mem)==ia64::ISAExecutionResult::EXCEPTION && p.serialize_state()==old,"return without SPSR rejected atomically");
    }
    for(uint32_t low=0;low<4;++low) {
        s.reset(); s.setPC(0x1000); s.setSPSR(0x40000010); s.writeRegister(14,0x1200|low);
        word(mem,0x1000,0xE1B0F00E);
        check(p.step(mem)==ia64::ISAExecutionResult::CONTINUE && s.getPC()==0x1200 &&
              s.getCPSR()==0x40000010,"ARMv7 return aligns PC after restoring status");
    }
    s.reset(); s.setPC(0x1000); word(mem,0x1000,0xE7910082); auto old=p.serialize_state();
    auto decoded=p.decode(mem);
    check(!decoded.valid && decoded.disassembly.find("UNSUPPORTED")!=std::string::npos &&
          p.step(mem)==ia64::ISAExecutionResult::EXCEPTION && p.serialize_state()==old,"unsupported shifted load remains diagnostic");
    // A second SVC in SVC overwrites the same SPSR and LR, as on hardware.
    s.reset(); s.setPC(0x1000); mode(s,0x10); word(mem,0x1000,0xEF000000); word(mem,8,0xEF000001);
    check(p.step(mem)==ia64::ISAExecutionResult::CONTINUE,"first SVC");
    uint32_t prior=s.getCPSR();
    check(p.step(mem)==ia64::ISAExecutionResult::CONTINUE && s.getSPSR()==prior &&
          s.readRegister(14)==12 && s.getPC()==8,"same-mode SVC overwrites SPSR and LR");
    ia64::Memory tiny(4,false); s.reset(); s.setPC(0); word(tiny,0,0xEF000000);
    check(p.step(tiny)==ia64::ISAExecutionResult::CONTINUE && s.getPC()==8,"entry precedes vector fetch");
    old=p.serialize_state(); decoded=p.decode(tiny);
    check(!decoded.valid && decoded.disassembly.find("FETCH ERROR")!=std::string::npos &&
          p.step(tiny)==ia64::ISAExecutionResult::EXCEPTION && p.serialize_state()==old,"vector fetch fails without recursive delivery");
}
void sameModeLifecycle() {
    auto code=fixture("same_mode"); auto expected=boundaries("same_mode");
    check(code.size()==0x1008,"same-mode fixture present"); if(code.size()!=0x1008) return;
    ia64::VirtualMachine vm(65536,1,"ARM32"); check(vm.init(),"same-mode VM");
    auto* p=plugin(vm); check(p!=nullptr,"same-mode plugin"); if(!p) return;
    vm.getMemory().loadBuffer(0,code); auto& s=static_cast<State&>(p->getState()); seed(s);
    uint32_t previous=0;
    for(size_t i=0;i<expected.size();++i) {
        check(s.getPC()==expected[i].pc && (s.getCPSR()&31)==expected[i].mode,"same-mode boundary");
        if(i==3) check(s.getSPSR()==previous && s.readRegister(14)==12,"same-mode state overwritten");
        previous=s.getCPSR();
        if(i+1<expected.size()) check(vm.step(),"same-mode guest step");
    }
}
}
int runArm32ExceptionTests() {
    focused(); for(const char* name:{"svc","udf","nested"}) lifecycle(name); sameModeLifecycle();
    std::cout<<"ARM32 exception checks: "<<checks<<", failures: "<<failures<<'\n';
    return failures?1:0;
}
int traceArm32ExceptionFixture(const std::string& name) {
    auto code=fixture(name); auto expected=boundaries(name);
    if(code.size()!=(name=="same_mode"?0x1008U:0x1010U) || expected.empty()) return 1;
    ia64::VirtualMachine vm(65536,1,"ARM32"); if(!vm.init()) return 1;
    auto* p=plugin(vm); if(!p) return 1;
    vm.getMemory().loadBuffer(0,code); auto& s=static_cast<State&>(p->getState()); seed(s);
    trace(s,0);
    for(size_t i=1;i<expected.size();++i) {
        if(!vm.step()) return 1;
        trace(s,i);
    }
    return 0;
}
