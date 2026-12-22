#include "VirtualMachine.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Id = loongarch64::InstructionId;
constexpr std::array<Id,12> ops{{Id::CloW,Id::ClzW,Id::CtoW,Id::CtzW,
    Id::CloD,Id::ClzD,Id::CtoD,Id::CtzD,Id::BstrinsW,Id::BstrpickW,Id::BstrinsD,Id::BstrpickD}};
constexpr std::array<uint32_t,12> codes{{0x1000,0x1400,0x1800,0x1c00,
    0x2000,0x2400,0x2800,0x2c00,0x600000,0x608000,0x800000,0xc00000}};
uint64_t checks=0, exhaustive=0, randomCases=0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok) throw std::runtime_error(message);
}
std::vector<uint8_t> bytes(const char* path) {
    std::ifstream f(path,std::ios::binary);
    if (!f) throw std::runtime_error(std::string("Cannot read ")+path);
    return {std::istreambuf_iterator<char>(f),{}};
}
uint32_t word(const std::vector<uint8_t>& b, size_t i) {
    const size_t p=4*i;
    return uint32_t(b.at(p)) | (uint32_t(b.at(p+1))<<8) |
           (uint32_t(b.at(p+2))<<16) | (uint32_t(b.at(p+3))<<24);
}
std::array<uint8_t,4> little(uint32_t w) {
    return {{uint8_t(w),uint8_t(w>>8),uint8_t(w>>16),uint8_t(w>>24)}};
}
uint64_t randomValue(uint64_t& s) {
    s^=s<<13; s^=s>>7; s^=s<<17; return s;
}
unsigned width(size_t op) { return op<4 || op==8 || op==9 ? 32 : 64; }
uint32_t encoding(size_t op,unsigned rd,unsigned rj,unsigned hi=0,unsigned lo=0) {
    return codes[op] | rd | (rj<<5) | (op<8 ? 0 : (hi<<16)|(lo<<10));
}
uint64_t signWord(uint64_t v) {
    uint64_t result=uint32_t(v);
    if (result & 0x80000000ULL) result |= 0xffffffff00000000ULL;
    return result;
}
// Deliberately bit-by-bit, independent of the production count and mask operations.
uint64_t reference(size_t op,uint64_t src,uint64_t old,unsigned hi,unsigned lo) {
    const unsigned n=width(op);
    if (op<8) {
        const bool leading=(op%4)<2, one=(op%2)==0;
        uint64_t count=0;
        for (unsigned i=0;i<n;++i) {
            const unsigned bit=leading ? n-1-i : i;
            if (((src>>bit)&1)!=uint64_t(one)) break;
            ++count;
        }
        return count;
    }
    const bool insert=op==8 || op==10;
    uint64_t result=0;
    for (unsigned bit=0;bit<n;++bit) {
        uint64_t v;
        if (insert) v=(bit>=lo && bit<=hi) ? ((src>>(bit-lo))&1) : ((old>>bit)&1);
        else v=bit<=hi-lo ? ((src>>(bit+lo))&1) : 0;
        result |= v<<bit;
    }
    return n==32 ? signWord(result) : result;
}
void decoderTests() {
    const auto fixture=bytes(LA64_BIT_OPS_PATH), regs=bytes(LA64_BIT_REGISTERS_PATH);
    const auto bounds=bytes(LA64_BIT_BOUNDS_PATH);
    check(fixture.size()==12*4 && regs.size()==12*64*4 && bounds.size()==5216*4,"fixture sizes");
    size_t ri=0, bi=0;
    for (size_t op=0;op<ops.size();++op) {
        auto d=loongarch64::decodeInstruction(word(fixture,op));
        const unsigned hi=op<8 ? 0 : width(op)-1;
        check(d.classification==loongarch64::DecodeClass::Supported && d.instruction.id==ops[op] &&
              d.instruction.rd==4 && d.instruction.rj==5 && d.instruction.msb==hi &&
              word(fixture,op)==encoding(op,4,5,hi,0),"GNU opcode");
        for (unsigned field=0;field<2;++field) for (unsigned r=0;r<32;++r) {
            const auto raw=word(regs,ri++);
            d=loongarch64::decodeInstruction(raw);
            check(d.instruction.id==ops[op] && d.instruction.rd==(field==0?r:4) &&
                  d.instruction.rj==(field==1?r:5) &&
                  raw==encoding(op,field==0?r:4,field==1?r:5,hi,0),"GNU register fields");
        }
        if (op<8) continue;
        for (unsigned ms=0;ms<width(op);++ms) for (unsigned ls=0;ls<=ms;++ls) {
            const auto raw=word(bounds,bi++);
            d=loongarch64::decodeInstruction(raw);
            check(raw==encoding(op,4,5,ms,ls) && d.instruction.id==ops[op] &&
                  d.instruction.msb==ms && d.instruction.lsb==ls,"GNU field bounds");
        }
        for (unsigned ms=0;ms<width(op);++ms) for (unsigned ls=ms+1;ls<width(op);++ls) {
            auto bad=loongarch64::decodeInstruction(encoding(op,4,5,ms,ls));
            check(bad.classification==loongarch64::DecodeClass::InvalidOrUnclassified &&
                  bad.instruction.id==Id::Invalid,"reversed field rejection");
        }
    }
    for (uint32_t raw : {0x0800u,0x0c00u,0x3000u,0x3400u,0x4000u}) {
        check(loongarch64::decodeInstruction(raw).instruction.id!=Id::CloW &&
              loongarch64::decodeInstruction(raw).instruction.id!=Id::CtzD &&
              loongarch64::decodeInstruction(raw).classification!=loongarch64::DecodeClass::Supported,
              "neighbor opcode");
    }
    check(loongarch64::decodeInstruction(0x00608000u).instruction.id==Id::BstrpickW &&
          loongarch64::decodeInstruction(0x00600000u).instruction.id==Id::BstrinsW,
          "word field selector");
    check(bi==5216,"all legal fields");
}
void runCase(ia64::Memory& mem,loongarch64::ISAPlugin& cpu,size_t op,uint64_t src,
             uint64_t old,unsigned hi,unsigned lo,unsigned rd,unsigned rj) {
    std::array<uint64_t,32> regs{};
    for (unsigned r=1;r<32;++r) regs[r]=0x89abcdef01234567ULL ^ (r*0x9e3779b97f4a7c15ULL);
    if (rd) regs[rd]=old;
    if (rj) regs[rj]=src;
    const uint64_t expected=reference(op,regs[rj],regs[rd],hi,lo);
    cpu.reset();
    auto& state=cpu.la64State();
    state.setPC(0x1000);
    for (unsigned r=1;r<32;++r) state.writeGR(r,regs[r]);
    const auto raw=little(encoding(op,rd,rj,hi,lo));
    mem.loadBuffer(0x1000,raw.data(),4);
    check(cpu.step(mem)==ia64::ISAExecutionResult::CONTINUE && cpu.getPC()==0x1004 &&
          cpu.retiredInstructions()==1 && state.status()==loongarch64::ExecutionStatus::Running,"retirement");
    bool ok=true;
    for (unsigned r=0;r<32;++r) ok &= state.readGR(r)==(r==0?0:r==rd?expected:regs[r]);
    check(ok,"bit semantics and register preservation");
}
void semanticTests() {
    ia64::Memory mem(0x10000,true);
    loongarch64::ISAPlugin cpu;
    const auto sentinel=little(0xdeadbeefu);
    mem.loadBuffer(0x2000,sentinel.data(),4);
    uint64_t seed=0x6a09e667f3bcc909ULL;
    for (size_t op=0;op<ops.size();++op) {
        if (op<8) {
            for (unsigned v=0;v<65536;++v) {
                const uint64_t x=(uint64_t(v)<<16)|v;
                runCase(mem,cpu,op,x ^ 0xa5a5a5a500000000ULL,0,0,0,3,1); ++exhaustive;
                runCase(mem,cpu,op,~x ^ 0x5a5a5a5a00000000ULL,0,0,0,3,1); ++exhaustive;
            }
            for (unsigned bit=0;bit<width(op);++bit) {
                const uint64_t single=uint64_t{1}<<bit;
                for (uint64_t x : {single,~single,single-1,~(single-1)})
                    for (unsigned rd : {0u,1u,3u}) {
                        runCase(mem,cpu,op,x,0,0,0,rd,1); ++exhaustive;
                    }
            }
        } else {
            constexpr uint64_t patterns[]{0,~uint64_t{0},0xaaaaaaaaaaaaaaaaULL,
                0x5555555555555555ULL,0x8000000080000000ULL,0x7fffffff7fffffffULL};
            for (unsigned hi=0;hi<width(op);++hi) for (unsigned lo=0;lo<=hi;++lo) {
                for (unsigned p=0;p<6;++p) for (unsigned rd : {0u,1u,3u}) {
                    runCase(mem,cpu,op,patterns[p],patterns[(p+3)%6],hi,lo,rd,1); ++exhaustive;
                }
            }
        }
        for (unsigned i=0;i<2048;++i) {
            const uint64_t src=randomValue(seed), old=randomValue(seed);
            unsigned hi=0,lo=0;
            if (op>=8) {
                hi=unsigned(randomValue(seed)%width(op));
                lo=unsigned(randomValue(seed)%(hi+1));
            }
            const unsigned rd=unsigned(randomValue(seed)&31), rj=unsigned(randomValue(seed)&31);
            runCase(mem,cpu,op,src,old,hi,lo,rd,rj); ++randomCases;
        }
    }
    std::array<uint8_t,4> after{};
    mem.Read(0x2000,after.data(),4);
    check(after==sentinel,"unrelated memory");
    // Faults must leave the architectural state unchanged apart from status.
    for (size_t op=8;op<12;++op) {
        cpu.reset(); auto& state=cpu.la64State(); state.setPC(0x1000); state.writeGR(3,42);
        const auto raw=little(encoding(op,3,1,0,1));
        mem.loadBuffer(0x1000,raw.data(),4);
        check(cpu.step(mem)==ia64::ISAExecutionResult::EXCEPTION && cpu.getPC()==0x1000 &&
              cpu.retiredInstructions()==0 && state.readGR(3)==42 && cpu.lastFault() &&
              cpu.lastFault()->kind==loongarch64::FaultKind::InvalidInstructionEncoding,"invalid field fault");
    }
}

using VM = ia64::VirtualMachine;
struct Event {
    uint64_t pc, next, address = 0;
    uint32_t raw;
    std::array<uint64_t,32> regs{};
    std::vector<uint8_t> stored;
    bool operator==(const Event&) const = default;
};
loongarch64::ISAPlugin& plugin(VM& vm) {
    auto* cpu = dynamic_cast<ia64::CPU*>(vm.getActiveCPU());
    if (!cpu) throw std::runtime_error("No production CPU");
    auto* isa = dynamic_cast<loongarch64::ISAPlugin*>(cpu->getISAPlugin());
    if (!isa) throw std::runtime_error("No production LA64 plugin");
    return *isa;
}
std::vector<uint8_t> read(ia64::IMemory& mem, uint64_t addr, size_t n) {
    std::vector<uint8_t> out(n);
    mem.Read(addr, out.data(), n);
    return out;
}
void save(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    if (!out) throw std::runtime_error("Cannot write evidence");
}
void stateFile(const std::filesystem::path& path, const VM& vm, bool final) {
    std::ofstream out(path);
    out << "pc=" << std::hex << vm.getIP() << '\n';
    if (final) out << "retired=" << std::dec << vm.getCyclesExecuted() << '\n';
    for (size_t r = 0; r < 32; ++r) out << 'r' << std::dec << r << '=' << std::hex << vm.readGR(r) << '\n';
    if (!out) throw std::runtime_error("Cannot write state evidence");
}
void prepare(VM& vm, const std::vector<uint8_t>& program, uint64_t base) {
    check(vm.init(), "VM init");
    check(vm.loadProgram(program.data(), program.size(), base), "load production program");
    vm.setEntryPoint(base);
    auto& mem = dynamic_cast<ia64::Memory&>(vm.getMemory());
    mem.GetMMU().SetPagePermissions(base, ia64::PermissionFlags::READ_EXECUTE);
    mem.GetMMU().SetPagePermissions(base + 0x2000, ia64::PermissionFlags::READ_WRITE);
    mem.GetMMU().SetPagePermissions(base + 0x3000, ia64::PermissionFlags::READ_WRITE);
    std::vector<uint8_t> data(4096), stack(4096);
    for (size_t i = 0; i < 4096; ++i) {
        data[i] = uint8_t(0x91 + 13*i);
        stack[i] = uint8_t(0x25 + 5*i);
    }
    mem.loadBuffer(base + 0x2000, data.data(), data.size());
    mem.loadBuffer(base + 0x3000, stack.data(), stack.size());
    vm.writeGR(3, base + 0x4000);
}
std::vector<Event> run(VM& vm, uint64_t stop) {
    std::vector<Event> trace;
    while (vm.getIP() != stop) {
        if (trace.size() >= 4096) throw std::runtime_error("Step budget exceeded");
        Event e{};
        e.pc = vm.getIP();
        auto b = read(vm.getMemory(), e.pc, 4);
        e.raw = word(b, 0);
        const auto d = loongarch64::decodeInstruction(e.raw).instruction;
        size_t width = 0;
        switch (d.id) {
        case Id::StB: width = 1; break;
        case Id::StH: width = 2; break;
        case Id::StW: width = 4; break;
        case Id::StD: width = 8; break;
        default: break;
        }
        if (width) e.address = vm.readGR(d.rj) + uint64_t(d.immediate);
        check(vm.step(), "production step");
        e.next = vm.getIP();
        for (size_t r = 0; r < 32; ++r) e.regs[r] = vm.readGR(r);
        if (width) e.stored = read(vm.getMemory(), e.address, width);
        trace.push_back(std::move(e));
    }
    return trace;
}
void traceFile(const std::filesystem::path& path, const std::vector<Event>& trace) {
    std::ofstream out(path);
    out << "step\tpc\tinstruction\tnext_pc";
    for (unsigned r = 0; r < 32; ++r) out << "\tr" << r;
    out << "\tstore_address\tstore_width\tstore_bytes\n";
    for (size_t i = 0; i < trace.size(); ++i) {
        const auto& e = trace[i];
        out << std::dec << i << '\t' << std::hex << e.pc << '\t' << e.raw << '\t' << e.next;
        for (uint64_t r : e.regs) out << '\t' << r;
        if (e.stored.empty()) out << "\t-\t0\t-\n";
        else {
            out << '\t' << e.address << '\t' << std::dec << e.stored.size() << '\t' << std::hex;
            for (uint8_t b : e.stored) out << std::setw(2) << std::setfill('0') << unsigned(b);
            out << '\n';
        }
    }
    if (!out) throw std::runtime_error("Cannot write trace");
}

void referenceProbe(const std::vector<uint8_t>& fixture) {
    check(fixture.size()==20*4,"probe size");
    ia64::Memory mem(0x20000,true);
    mem.loadBuffer(0x10000,fixture.data(),fixture.size());
    loongarch64::ISAPlugin cpu;
    constexpr std::array<std::array<uint64_t,2>,8> values{{
        {{0,0}},{{~uint64_t{0},~uint64_t{0}}},{{1,0xaaaaaaaaaaaaaaaaULL}},
        {{0x80000000ULL,0x5555555555555555ULL}},{{uint64_t{1}<<63,0}},
        {{0x0123456789abcdefULL,0xfedcba9876543210ULL}},
        {{0xffffffff00000000ULL,0x80000000ULL}},{{0x8000000000000001ULL,1}}
    }};
    std::vector<Event> trace;
    for (size_t i=0;i<20;++i) for (const auto& pair:values) {
        cpu.reset(); auto& state=cpu.la64State();
        const uint64_t pc=0x10000+4*i; state.setPC(pc);
        for (uint64_t r=1;r<32;++r)
            state.writeGR(r,0x80000000a5a50000ULL ^ (r*0x9e3779b97f4a7c15ULL));
        state.writeGR(4,pair[1]); state.writeGR(5,pair[0]);
        check(cpu.step(mem)==ia64::ISAExecutionResult::CONTINUE && cpu.retiredInstructions()==1,"probe retirement");
        Event e{}; e.pc=pc; e.raw=word(fixture,i); e.next=cpu.getPC();
        for (size_t r=0;r<32;++r) e.regs[r]=state.readGR(r);
        trace.push_back(e);
    }
    traceFile(std::filesystem::path(LA64_PHASE7_EVIDENCE_DIR)/"guide-probe.tsv",trace);
}

struct ModelResult { uint64_t checksum, packed; };
ModelResult workloadModel() {
    uint64_t bitmap=0x52, packed=0, checksum=0;
    for (unsigned i=0;i<4;++i) {
        for (size_t op=0;op<8;++op) checksum+=reference(op,bitmap,0,0,0);
        const uint64_t trailing=reference(7,bitmap,0,0,0);
        const uint64_t nibble=reference(9,bitmap,0,7,4);
        packed=reference(8,nibble,packed,7,4);
        const uint64_t extracted=reference(11,packed,0,7,4);
        packed=reference(10,trailing,packed,3,0);
        packed=reference(10,packed,packed,15,8);
        checksum+=extracted+packed;
        bitmap >>= 1;
    }
    return {checksum,packed};
}
void production(const std::vector<uint8_t>& program) {
    const std::filesystem::path evidence(LA64_PHASE7_EVIDENCE_DIR);
    const auto model=workloadModel();
    for (uint64_t base : {0x10000ULL,0x20000ULL}) {
        const std::string tag=base==0x10000 ? "10000" : "20000";
        VM vm(0x100000,1,"LA64"); prepare(vm,program,base);
        stateFile(evidence/("guide-"+tag+"-initial-state.txt"),vm,false);
        save(evidence/("guide-"+tag+"-initial-memory.bin"),read(vm.getMemory(),base+0x2000,8192));
        const uint64_t done=base+program.size();
        const auto trace=run(vm,done);
        check(plugin(vm).retiredInstructions()==trace.size() && vm.getCyclesExecuted()==trace.size(),"production retirement");
        check(vm.readGR(7)==model.checksum && vm.readGR(5)==model.packed &&
              vm.readGR(12)==base+0x2000,"independent workload model");
        const auto data=read(vm.getMemory(),base+0x2000,8192);
        for (size_t i=0;i<data.size();++i) {
            const uint8_t expected=i<8 ? uint8_t(model.packed>>(8*i))
                : i<4096 ? uint8_t(0x91+13*i) : uint8_t(0x25+5*(i-4096));
            check(data[i]==expected,"workload memory");
        }
        traceFile(evidence/("guide-"+tag+"-trace.tsv"),trace);
        save(evidence/("guide-"+tag+"-final-memory.bin"),data);
        stateFile(evidence/("guide-"+tag+"-final-state.txt"),vm,true);
        std::cout << "Placement " << tag << " retired " << trace.size() << " checksum " << std::hex
                  << model.checksum << std::dec << '\n';
        if (base!=0x10000) continue;
        std::array<bool,12> seen{};
        std::vector<size_t> points;
        bool alias=false,store=false,taken=false,untaken=false;
        for (size_t i=0;i<trace.size();++i) {
            const auto d=loongarch64::decodeInstruction(trace[i].raw).instruction;
            for (size_t j=0;j<ops.size();++j) if (d.id==ops[j] && !seen[j]) {
                seen[j]=true; points.push_back(i); points.push_back(i+1);
            }
            if (d.id==Id::BstrinsD && d.rd==d.rj && !alias) {
                alias=true; points.push_back(i); points.push_back(i+1);
            }
            if (d.id==Id::StD && !store) { store=true; points.push_back(i+1); }
            if (d.id==Id::BNEZ) {
                const bool jump=trace[i].next!=trace[i].pc+4;
                if (jump && !taken) { taken=true; points.push_back(i); }
                if (!jump && !untaken) { untaken=true; points.push_back(i); }
            }
        }
        for (bool s:seen) check(s,"workload instruction coverage");
        check(alias && store && taken && untaken,"checkpoint coverage");
        unsigned diskCount=0;
        for (size_t point:points) {
            VM source(0x100000,1,"LA64"); prepare(source,program,base);
            for (size_t i=0;i<point;++i) check(source.step(),"advance checkpoint");
            const auto snapshot=source.captureVMSnapshot();
            const auto tail=run(source,done);
            check(tail==std::vector<Event>(trace.begin()+point,trace.end()),"uninterrupted tail");
            VM replay(0x100000,1,"LA64"); prepare(replay,program,base);
            check(replay.restoreVMSnapshot(snapshot) && run(replay,done)==tail &&
                  plugin(replay).retiredInstructions()==trace.size() &&
                  read(replay.getMemory(),base+0x2000,8192)==data,"snapshot replay");
            if (diskCount<2 && point>0 && (diskCount==0 || point==points.back())) {
                std::string error;
                const auto disk=evidence/("bit-replay-"+std::to_string(diskCount)+".vmckpt");
                check(vm.restoreVMSnapshot(snapshot),"restore for disk");
                check(vm.writeDiagnosticCheckpoint(disk.string(),"loongarch7",&error),"write disk checkpoint");
                VM diskReplay(0x100000,1,"LA64"); prepare(diskReplay,program,base);
                check(diskReplay.readDiagnosticCheckpoint(disk.string(),"loongarch7",&error) &&
                      run(diskReplay,done)==tail &&
                      read(diskReplay.getMemory(),base+0x2000,8192)==data,"disk replay");
                ++diskCount;
            }
        }
        check(diskCount==2,"disk replays executed");
        std::cout << "Snapshot replay points " << points.size() << '\n';
    }
}

void historicalReplay() {
    const char* checkpoint=std::getenv("LA64_HISTORICAL_CHECKPOINT");
    if (!checkpoint || !*checkpoint) {
        std::cout << "Historical disk replay not requested\n";
        return;
    }
    const auto programPath=std::filesystem::path(LA64_BIT_PROGRAM_PATH).parent_path()/
                           "multiply-divide-workload.bin";
    const auto program=bytes(programPath.string().c_str());
    VM vm(0x100000,1,"LA64");
    prepare(vm,program,0x10000);
    std::string error;
    check(vm.readDiagnosticCheckpoint(checkpoint,"loongarch6",&error),"historical checkpoint read");
    run(vm,0x10000+program.size());
    check(vm.readGR(7)==0xb196 && plugin(vm).retiredInstructions()==176 &&
          vm.getCyclesExecuted()==176,"historical checkpoint replay");
    std::cout << "LOONGARCH-6 historical disk replay passed\n";
}

} // namespace

int main() {
    try {
        std::filesystem::create_directories(LA64_PHASE7_EVIDENCE_DIR);
        decoderTests(); semanticTests();
        referenceProbe(bytes(LA64_BIT_PROBE_PATH));
        production(bytes(LA64_BIT_PROGRAM_PATH));
        historicalReplay();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n'; return 1;
    }
    std::cout << "LA64 bit checks: " << checks << ", exhaustive: " << exhaustive
              << ", random: " << randomCases << ", seed 0x6a09e667f3bcc909\n";
    return 0;
}
