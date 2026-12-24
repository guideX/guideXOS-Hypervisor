#include "ARM32ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"
#include <algorithm>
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
void check(bool value, const char* message) {
    ++checks;
    if (!value) { ++failures; std::cerr << "[SYSTEM CONTROL] " << message << '\n'; }
}
void word(ia64::IMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t bytes[] = {uint8_t(value), uint8_t(value >> 8), uint8_t(value >> 16), uint8_t(value >> 24)};
    memory.Write(address, bytes, 4);
}
uint32_t transfer(bool read, unsigned crn, unsigned crm, unsigned op1, unsigned op2,
                  unsigned rt = 0, unsigned cp = 15, unsigned cond = 14) {
    return (cond << 28) | 0x0E000010U | (op1 << 21) | (unsigned(read) << 20) |
           (crn << 16) | (rt << 12) | (cp << 8) | (op2 << 5) | crm;
}
void mode(State& s, uint32_t m) { s.setCPSR((s.getCPSR() & ~31U) | m); }
ia64::ARM32ISAPlugin* plugin(ia64::VirtualMachine& vm) {
    auto* cpu = vm.getCPUContext(0);
    return cpu ? dynamic_cast<ia64::ARM32ISAPlugin*>(cpu->isaPlugin.get()) : nullptr;
}
std::vector<uint8_t> fixture(const std::string& name) {
    std::ifstream f(std::string(GUIDEXOS_ARM32_FIXTURE_DIR) + "/a32_" + name + ".bin", std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
void trace(const State& s, size_t index) {
    std::printf("TRACE {\"index\":%zu,\"cpsr\":%u,\"sctlr\":%u,\"vbar\":%u,\"registers\":[",
                index, s.getCPSR(), s.getSCTLR(), s.getVBAR());
    for (size_t r = 0; r < 16; ++r) std::printf("%s%u", r ? "," : "", s.readRegister(r));
    std::printf("],\"spsr\":");
    if (s.hasSPSR()) std::printf("%u", s.getSPSR()); else std::printf("null");
    std::printf("}\n");
}
const std::vector<uint32_t> normalPC = {
    0,4,8,12,16,20,0x2008,0x200c,0x2010,0x2014,24,28,0x2004,32,36,
    0x2008,0x200c,0x2010,0x2014,40,0x3008,44,48,52
};
const std::vector<uint32_t> highPC = {0,4,8,12,16,20,24,28,0xffff0008U,32,36};
const std::vector<uint32_t> nestedPC = {0,4,8,12,0x2008,0x2004,0x200c,16,0x2004,20,24};
// The VM supports mapped devices outside its contiguous RAM. Use a small
// read-only vector ROM to exercise high vectors through the ordinary VM path.
class HighVectorROM final : public ia64::IMemoryMappedDevice {
    std::array<uint8_t, 32> bytes_{};
public:
    bool AllowsARM32Fetch() const override { return true; }
    HighVectorROM() {
        auto handler = fixture("high_handler");
        check(handler.size() == 4, "independently assembled high handler");
        if (handler.size() == 4) std::copy(handler.begin(), handler.end(), bytes_.begin() + 8);
    }
    uint64_t GetBaseAddress() const override { return 0xffff0000ULL; }
    size_t GetSize() const override { return bytes_.size(); }
    bool Read(uint64_t address, uint8_t* dest, size_t size) const override {
        if (!HandlesRange(address, size)) return false;
        std::copy_n(bytes_.data() + (address - GetBaseAddress()), size, dest);
        return true;
    }
    bool Write(uint64_t, const uint8_t*, size_t) override { return false; }
};
void mapHigh(ia64::VirtualMachine& vm, HighVectorROM& rom) {
    dynamic_cast<ia64::Memory&>(vm.getMemory()).RegisterDevice(&rom);
}
void workload(const std::string& name, bool print, bool replay) {
    const bool high = name == "high_vectors";
    const bool nested = name == "relocated_nested";
    const auto& pcs = high ? highPC : nested ? nestedPC : normalPC;
    auto code = fixture(name);
    check(code.size() == (high ? 36U : nested ? 0x2010U : 0x300cU), "fixture length");
    if (code.empty()) return;
    HighVectorROM rom;
    ia64::VirtualMachine vm(65536, 1, "ARM32");
    check(vm.init(), "initialize VM");
    if (high) mapHigh(vm, rom);
    auto* p = plugin(vm); check(p != nullptr, "registered plugin"); if (!p) return;
    vm.getMemory().loadBuffer(0, code);
    auto& s = static_cast<State&>(p->getState());
    std::vector<std::vector<uint8_t>> states;
    for (size_t i = 0; i < pcs.size(); ++i) {
        check(s.getPC() == pcs[i], "guest PC boundary");
        states.push_back(p->serialize_state());
        if (print) trace(s, i);
        if (i + 1 < pcs.size()) check(vm.step(), "production VM step");
    }
    if (high) {
        check(s.getVBAR() == 0x2000 && s.getSCTLR() == (State::kSctlrFixed | State::kSctlrV),
              "high vector overrides VBAR");
        check(s.readRegister(14) == 32 && s.getSPSR() == 0x1d3 &&
              s.readRegister(7) == 0x5a && s.getCPSR() == 0x1d3, "high return and signature");
    } else if (nested) {
        check(s.readRegister(7) == 0x5a && s.getVBAR() == 0x2000 && s.getCPSR() == 0x1d3,
              "nested relocated return and signature");
    } else {
        check(s.readRegister(7) == 0x5a && s.readRegister(5) == 0 &&
              s.getVBAR() == 0x3000 && (s.getCPSR() & 31) == 0x10, "completion signature and user return");
    }
    if (!replay) return;
    for (size_t start = 0; start < states.size(); ++start) {
        ia64::VirtualMachine copy(65536, 1, "ARM32");
        check(copy.init(), "initialize replay VM");
        if (high) mapHigh(copy, rom);
        auto* q = plugin(copy); check(q != nullptr, "replay plugin"); if (!q) continue;
        copy.getMemory().loadBuffer(0, code);
        check(q->deserialize_state(states[start]), "restore boundary");
        for (size_t i = start + 1; i < states.size(); ++i) {
            check(copy.step(), "replay step");
            check(q->serialize_state() == states[i], "replay matches uninterrupted state");
        }
    }
}
void focused() {
    ia64::Memory mem(8192, false);
    ia64::ARM32ISAPlugin p;
    auto& s = static_cast<State&>(p.getState());
    auto run = [&](uint32_t insn) {
        s.setPC(0x1000); word(mem, 0x1000, insn); return p.step(mem);
    };
    constexpr std::array<uint32_t, 7> modes = {0x10,0x11,0x12,0x13,0x17,0x1b,0x1f};
    for (auto m : modes) {
        for (auto barrier : {std::array<unsigned,2>{5,4}, {10,4}, {10,5}}) {
            s.reset(); mode(s,m); auto old=s.getCPSR();
            check(run(transfer(false,7,barrier[0],0,barrier[1])) == Result::CONTINUE &&
                  s.getPC() == 0x1004 && s.getCPSR() == old, "CP15 barrier in all modes");
        }
        for (auto selector : {std::array<unsigned,3>{0,0,0}, {0,0,5}, {1,0,0}, {12,0,0}}) {
            s.reset(); mode(s, m); s.writeRegister(0, 0x12345678);
            auto old = s.getCPSR();
            auto result = run(transfer(true,selector[0],selector[1],0,selector[2]));
            check(result == Result::CONTINUE, "read executes or enters undefined");
            if (m == 0x10) {
                check(s.getPC() == 4 && (s.getCPSR() & 31) == 0x1b &&
                      s.getSPSR() == old && s.readRegister(14) == 0x1004, "User CP15 exception");
                word(mem, 4, 0xe1b0f00eU);
                check(p.step(mem) == Result::CONTINUE && s.getPC() == 0x1004 &&
                      s.getCPSR() == old && s.readRegister(0) == 0x12345678, "prohibited access returns");
            } else {
                uint32_t expected = selector[0] == 1 ? State::kSctlrFixed :
                    selector[0] == 12 ? 0 : selector[2] == 5 ? State::kMpidr : State::kMidr;
                check(s.getPC() == 0x1004 && s.readRegister(0) == expected &&
                      s.getCPSR() == old, "privileged read");
            }
            s.reset(); mode(s,m); s.writeRegister(0, 0x8000);
            check(run(transfer(false,12,0,0,0)) == Result::CONTINUE, "VBAR write");
            check(m == 0x10 ? s.getPC() == 4 && s.getVBAR() == 0 :
                  s.getPC() == 0x1004 && s.getVBAR() == 0x8000, "write privilege");
        }
        s.reset(); mode(s,m); auto old = s.getCPSR();
        check(run(transfer(true,0,0,0,0,0,15,0)) == Result::CONTINUE &&
              s.getPC() == 0x1004 && s.getCPSR() == old, "failed condition suppresses access");
        s.reset(); mode(s,m);
        check(run(transfer(true,7,9,3,6)) == (m == 0x10 ? Result::CONTINUE : Result::EXCEPTION),
              "unallocated User selector undefined, privileged unsupported");
    }
    s.reset(); s.setPC(0x1000); word(mem,0x1000,0xef000000); word(mem,8,0xe1b0f00e);
    check(p.step(mem) == Result::CONTINUE && s.getPC() == 8, "default low vector");
    check(p.step(mem) == Result::CONTINUE && s.getPC() == 0x1004, "low vector return");
    check(State::kMidr == 0x000f0000 && State::kMpidr == 0, "synthetic identity contract");
    for (unsigned rt = 0; rt < 2; ++rt) {
        s.reset(); s.setPC(0x1000); s.writeRegister(0, 0xdeadbeef);
        auto before=p.serialize_state();
        check(run(transfer(false,0,0,0,rt ? 5 : 0)) == Result::EXCEPTION &&
              p.serialize_state() == before && !p.lastSystemControlError().empty(), "read-only write unpredictable");
    }
    for (unsigned field = 0; field < 4; ++field) {
        for (unsigned bit = 0; bit < (field == 0 || field == 1 ? 16U : 8U); ++bit) {
            if ((field == 0 && (bit == 0 || bit == 1 || bit == 2 || bit == 3 || bit == 12)) ||
                (field != 0 && bit == 0)) continue;
            unsigned crn=1, crm=0, op1=0, op2=0, cp=15;
            if (field == 0) crn=bit;
            if (field == 1) crm=bit;
            if (field == 2) op1=bit;
            if (field == 3) op2=bit;
            s.reset(); s.setPC(0x1000);
            auto before=p.serialize_state();
            auto result=run(transfer(true,crn,crm,op1,op2,0,cp));
            if ((crn == 5 || crn == 6) && crm == 0 && op1 == 0 && op2 == 0) {
                check(result == Result::CONTINUE && s.getPC() == 0x1004, "fault register selector");
            } else if (crn == 4 || crn == 14 || crn == 15) {
                check(result == Result::CONTINUE && s.getPC() == 4 && (s.getCPSR() & 31) == 0x1b,
                      "unallocated primary register undefined");
            } else {
                check(result == Result::EXCEPTION && p.serialize_state() == before &&
                      !p.lastSystemControlError().empty(), "selector does not alias");
            }
        }
    }
    for (unsigned op2 : {4U,6U,7U}) {
        s.reset();
        check(run(transfer(true,0,0,0,op2)) == Result::CONTINUE && s.readRegister(0) == 0x000f0000,
              "unallocated principal ID aliases MIDR");
    }
    for (bool read : {false,true}) {
        s.reset(); s.setPC(0x1000); auto before=p.serialize_state();
        check(run(transfer(read,1,0,0,0,15)) == Result::EXCEPTION &&
              p.serialize_state() == before && !p.lastSystemControlError().empty(), "R15 unpredictable rejected");
    }
    s.reset(); s.setPC(0x1000); auto before=p.serialize_state();
    check(run(transfer(true,1,0,0,0,0,14)) == Result::EXCEPTION &&
          p.serialize_state() == before, "other coprocessor cannot alias");
    for (unsigned bit : {2U,7U,10U,11U,12U,17U,19U,24U,25U,28U,29U,30U,31U}) {
        s.reset(); s.setPC(0x1000); s.writeRegister(0, State::kSctlrFixed | (1U << bit));
        before=p.serialize_state();
        check(run(transfer(false,1,0,0,0)) == Result::EXCEPTION &&
              p.serialize_state() == before && !p.lastSystemControlError().empty(), "unsupported SCTLR setting atomic");
    }
    s.reset(); s.writeRegister(0, 0x1234567f);
    check(run(transfer(false,12,0,0,0)) == Result::CONTINUE && s.getVBAR() == 0x12345660, "VBAR alignment");
    s.writeRegister(0, State::kSctlrV);
    check(run(transfer(false,1,0,0,0)) == Result::CONTINUE && s.vectorBase() == 0xffff0000U, "high precedence");
    s.writeRegister(0, 0);
    check(run(transfer(false,1,0,0,0)) == Result::CONTINUE && s.vectorBase() == 0x12345660 &&
          s.getSCTLR() == State::kSctlrFixed, "clear V restores VBAR and fixed bits");
}
void snapshots() {
    ia64::ARM32ISAPlugin p;
    auto& s = static_cast<State&>(p.getState());
    check(s.writeSCTLR(State::kSctlrV), "set V"); s.writeVBAR(0x1234567f);
    check(s.writeTTBR0(0x4000) && s.writeTTBR1(0x8000) && s.writeDACR(1),
          "seed translation state for v6 snapshot");
    auto v6=p.serialize_state();
    check(v6.size()==224 && v6[4]==6 && v6[6]==216, "v6 layout");
    for (size_t length=0; length<v6.size(); ++length) {
        std::vector<uint8_t> truncated(v6.begin(),v6.begin()+length);
        check(!p.deserialize_state(truncated) && p.serialize_state()==v6, "truncation atomic");
    }
    for (size_t offset : {size_t(156),size_t(157),size_t(160)}) {
        auto bad=v6;
        if (offset == 156) bad[offset] |= 4; // Unimplemented SCTLR.C.
        else bad[offset] ^= 1;
        check(!p.deserialize_state(bad) && p.serialize_state()==v6, "invalid control state atomic");
    }
    for (size_t offset : {size_t(208),size_t(209),size_t(212),size_t(216),size_t(220)}) {
        auto bad=v6;
        if (offset == 208) bad[offset] = 1; // Misaligned TTBR0.
        else if (offset == 212) bad[offset] = 1; // Misaligned TTBR1.
        else if (offset == 216) bad[offset] = 1; // Unsupported TTBCR.N.
        else if (offset == 220) bad[offset] = 2; // Reserved DACR mode.
        else continue;
        check(!p.deserialize_state(bad) && p.serialize_state()==v6, "invalid translation state atomic");
    }
    auto v5=v6; v5.resize(208); v5[4]=5; v5[6]=200;
    check(p.deserialize_state(v5) && s.getTTBR0()==0 && s.getTTBR1()==0 &&
          s.getTTBCR()==0 && s.getDACR()==0, "v5 migration defaults translation state");
    auto v4=v6; v4.resize(180); v4[4]=4; v4[6]=172;
    check(p.deserialize_state(v4) && s.getSCTLR()==(State::kSctlrFixed|State::kSctlrV) &&
          s.getVBAR()==0x12345660 && s.getTTBR0()==0 && s.getTTBR1()==0 &&
          s.getTTBCR()==0 && s.getDACR()==0,
          "v4 migration preserves existing fields and defaults translation state");
    auto v3=v4; v3.resize(164); v3[4]=3; v3[6]=156;
    check(p.deserialize_state(v3) && s.getSCTLR()==(State::kSctlrFixed|State::kSctlrV) &&
          s.getVBAR()==0x12345660 && !s.irqAsserted() && !s.fiqAsserted() &&
          s.irqDeliveries()==0 && s.fiqDeliveries()==0 && s.getTTBR0()==0 &&
          s.getTTBR1()==0 && s.getTTBCR()==0 && s.getDACR()==0,
          "v3 migration preserves system control and defaults interrupt and translation state");
    auto v2=v4; v2.resize(156); v2[4]=2; v2[6]=148;
    check(p.deserialize_state(v2) && s.getSCTLR()==State::kSctlrFixed && s.getVBAR()==0 &&
          s.getTTBR0()==0 && s.getTTBR1()==0 && s.getTTBCR()==0 && s.getDACR()==0,
          "v2 migration defaults control and translation state");
    std::vector<uint8_t> v1(76); v1[0]='G';v1[1]='X';v1[2]='A';v1[3]='R';v1[4]=1;v1[6]=68;
    v1[72]=0xd3;v1[73]=1;
    check(p.deserialize_state(v1) && s.getSCTLR()==State::kSctlrFixed && s.getVBAR()==0 &&
          s.getTTBR0()==0 && s.getTTBR1()==0 && s.getTTBCR()==0 && s.getDACR()==0,
          "v1 migration defaults control and translation state");
}
}
int runArm32SystemControlTests() {
    focused(); snapshots(); workload("system_control",false,true); workload("high_vectors",false,true);
    workload("relocated_nested",false,true);
    std::cout << "ARM32 system control checks: " << checks << ", failures: " << failures << '\n';
    return failures ? 1 : 0;
}
int traceArm32SystemControl(const std::string& name) {
    if (name != "system_control" && name != "high_vectors" && name != "relocated_nested") return 1;
    workload(name,true,false);
    return failures ? 1 : 0;
}

namespace {
class WorkloadRAM final : public ia64::IMemoryMappedDevice {
public:
    std::array<uint8_t, 4096> bytes{};
    uint64_t GetBaseAddress() const override { return 0x40001000; }
    size_t GetSize() const override { return bytes.size(); }
    bool AllowsARM32AtomicWrite() const override { return true; }
    bool Read(uint64_t a, uint8_t* p, size_t n) const override {
        if (!HandlesRange(a,n)) return false;
        std::copy_n(bytes.data() + (a - GetBaseAddress()), n, p); return true;
    }
    bool Write(uint64_t a, const uint8_t* p, size_t n) override {
        if (!HandlesRange(a,n)) return false;
        std::copy_n(p,n,bytes.data() + (a - GetBaseAddress())); return true;
    }
};
class FaultMemory final : public ia64::Memory {
public:
    bool external = false;
    FaultMemory() : Memory(8192,false) {}
    void Read(uint64_t a, uint8_t* p, size_t n) const override {
        if (external && a == 0x1000) throw ia64::ARM32ExternalAbort();
        Memory::Read(a,p,n);
    }
    void Write(uint64_t a, const uint8_t* p, size_t n) override {
        if (external && a == 0x1000) throw ia64::ARM32ExternalAbort();
        Memory::Write(a,p,n);
    }
};
int memoryWorkload(bool print, bool replay) {
    auto code = fixture("memory_fault");
    if (code.size() < 0x2020) return 1;
    WorkloadRAM ram, restoredRam;
    ia64::VirtualMachine vm(65536,1,"ARM32"), restored(65536,1,"ARM32");
    if (!vm.init() || !restored.init()) return 1;
    auto& mem = dynamic_cast<ia64::Memory&>(vm.getMemory());
    auto& other = dynamic_cast<ia64::Memory&>(restored.getMemory());
    mem.RegisterDevice(&ram); other.RegisterDevice(&restoredRam);
    mem.loadBuffer(0,code); other.loadBuffer(0,code);
    auto* p=plugin(vm); auto* q=plugin(restored);
    if (!p || !q) return 1;
    auto& s=static_cast<State&>(p->getState());
    for (unsigned i=0; i<64; ++i) {
        if (print) {
            std::printf("TRACE {\"index\":%u,\"cpsr\":%u,\"sctlr\":%u,\"vbar\":%u,\"dfsr\":%u,\"dfar\":%u,\"ifsr\":%u,\"ifar\":%u,\"registers\":[",
                        i,s.getCPSR(),s.getSCTLR(),s.getVBAR(),s.getDFSR(),s.getDFAR(),s.getIFSR(),s.getIFAR());
            for (unsigned r=0;r<16;++r) std::printf("%s%u",r?",":"",s.readRegister(r));
            std::printf("],\"spsr\":%u}\n",s.hasSPSR()?s.getSPSR():0);
        }
        if (s.getPC()==0x80 && s.readRegister(7)==0x5a) {
            if (replay) check(ram.bytes[0]==0x5a && ram.bytes[4]==0x5a &&
                              ram.bytes[6]==0x5a && s.getDFSR()==1 &&
                              s.getDFAR()==0x40001001, "workload signature and memory");
            return 0;
        }
        if (replay) {
            auto snapshot=mem.CreateSnapshot();
            auto bytes=p->serialize_state();
            other.RestoreSnapshot(snapshot); restoredRam.bytes=ram.bytes;
            check(q->deserialize_state(bytes), "restore workload boundary");
            check(vm.step() && restored.step(), "execute original and restored boundary");
            check(p->serialize_state()==q->serialize_state() && ram.bytes==restoredRam.bytes,
                  "restored architectural and device memory state");
        } else if (!vm.step()) return 1;
    }
    return 1;
}
}

#include "arm32_memory_qualification.inc"

int traceArm32Memory() { return memoryWorkload(true,false); }
int runArm32MemoryTests() {
    FaultMemory mem;
    ia64::ARM32ISAPlugin p;
    auto& s=static_cast<State&>(p.getState());
    auto run=[&](uint32_t insn) {
        word(mem,0x100,insn); s.setPC(0x100); return p.step(mem);
    };
    // STR r0,[r1,#1]! with alignment checking enabled.
    s.writeSCTLR(State::kSctlrA); s.writeRegister(0,0x12345678); s.writeRegister(1,0x200);
    auto saved=s.getCPSR();
    check(run(0xe5a10001)==Result::CONTINUE && s.getPC()==0x10 &&
          s.getSPSR()==saved && s.readRegister(14)==0x108 &&
          s.getDFSR()==0x801 && s.getDFAR()==0x201 &&
          (s.getCPSR() & 0x180)==0x180, "alignment store abort entry");
    check(s.readRegister(1)==0x200, "fault suppresses writeback");
    word(mem,0x10,0xe25ef008);
    check(p.step(mem)==Result::CONTINUE && s.getPC()==0x100 && s.getCPSR()==saved,
          "data abort retry");
    s.writeSCTLR(0);
    check(p.step(mem)==Result::CONTINUE && s.readRegister(1)==0x201, "retry succeeds unaligned");
    s.reset(); s.setPC(0x1000); mem.external=true;
    check(p.step(mem)==Result::CONTINUE && s.getPC()==0x0c && s.getIFSR()==8 &&
          s.getIFAR()==0x1000 && s.readRegister(14)==0x1004, "explicit prefetch external abort");
    word(mem,0x0c,0xe25ef004);
    check(p.step(mem)==Result::CONTINUE && s.getPC()==0x1000, "prefetch retry");
    mem.external=false;
    s.reset(); s.writeRegister(1,0x1000); mem.external=true;
    check(run(0xe5910000)==Result::CONTINUE && s.getDFSR()==8 &&
          s.getDFAR()==0x1000 && s.getPC()==0x10, "explicit data external abort");
    mem.external=false;
    s.reset(); s.setPC(0x100); s.writeRegister(1,0xfffffff0);
    auto before=p.serialize_state();
    check(run(0xe5910000)==Result::EXCEPTION && s.getPC()==0x100 &&
          p.serialize_state()==before, "backing failure is not a guest abort");
    qualifyBic();
    qualifyMemorySnapshots();
    qualifyTransfers();
    check(memoryWorkload(false,true)==0, "production workload");
    std::cout << "ARM32 memory checks: " << checks << ", failures: " << failures << '\n';
    return failures ? 1 : 0;
}
