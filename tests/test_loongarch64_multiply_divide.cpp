#include "VirtualMachine.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Id = loongarch64::InstructionId;
constexpr std::array<Id,14> ops{{Id::MulW,Id::MulhW,Id::MulhWU,Id::MulD,Id::MulhD,Id::MulhDU,Id::DivW,Id::ModW,Id::DivWU,Id::ModWU,Id::DivD,Id::ModD,Id::DivDU,Id::ModDU}};
constexpr std::array<uint32_t,14> codes{{0x1c0000u,0x1c8000u,0x1d0000u,0x1d8000u,0x1e0000u,0x1e8000u,0x200000u,0x208000u,0x210000u,0x218000u,0x220000u,0x228000u,0x230000u,0x238000u}};
uint64_t checks = 0, exhaustive = 0, randomized = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok) throw std::runtime_error(message);
}
std::vector<uint8_t> bytes(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error(std::string("Cannot read ") + path);
    return {std::istreambuf_iterator<char>(f), {}};
}
uint32_t word(const std::vector<uint8_t>& data, size_t index) {
    const size_t p = index * 4;
    return uint32_t(data.at(p)) | (uint32_t(data.at(p+1)) << 8) |
        (uint32_t(data.at(p+2)) << 16) | (uint32_t(data.at(p+3)) << 24);
}
std::array<uint8_t,4> little(uint32_t w) {
    return {{uint8_t(w), uint8_t(w >> 8), uint8_t(w >> 16), uint8_t(w >> 24)}};
}
uint64_t randomValue(uint64_t& s) {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s;
}

// Independent bit-serial 128-bit product. Signed operands are converted to
// magnitudes and the complete product is negated when required.
struct Wide { uint64_t hi, lo; };
Wide product(uint64_t a, uint64_t b, bool signedOp) {
    const bool negA = signedOp && (a >> 63), negB = signedOp && (b >> 63);
    if (negA) a = 0 - a;
    if (negB) b = 0 - b;
    Wide out{}, term{0,a};
    for (unsigned i = 0; i < 64; ++i) {
        if (b & 1) {
            const uint64_t old = out.lo;
            out.lo += term.lo;
            out.hi += term.hi + (out.lo < old);
        }
        term.hi = (term.hi << 1) | (term.lo >> 63);
        term.lo <<= 1;
        b >>= 1;
    }
    if (negA != negB) {
        out.lo = ~out.lo + 1;
        out.hi = ~out.hi + (out.lo == 0);
    }
    return out;
}
uint64_t wordResult(uint32_t x) {
    return (x & 0x80000000u) ? (0xffffffff00000000ULL | x) : x;
}
uint64_t reference(size_t op, uint64_t a, uint64_t b) {
    if (op == 0) return wordResult(uint32_t(uint64_t(uint32_t(a)) * uint32_t(b)));
    if (op == 1) {
        const int64_t x = std::bit_cast<int32_t>(uint32_t(a));
        const int64_t y = std::bit_cast<int32_t>(uint32_t(b));
        return wordResult(uint32_t(uint64_t(x*y) >> 32));
    }
    if (op == 2) return wordResult(uint32_t((uint64_t(uint32_t(a))*uint32_t(b)) >> 32));
    if (op == 3) return a*b;
    if (op == 4 || op == 5) return product(a,b,op == 4).hi;
    const bool wordOp = op < 10, signedOp = op == 6 || op == 7 || op == 10 || op == 11;
    const bool rem = (op & 1) != 0;
    if (wordOp) { a = uint32_t(a); b = uint32_t(b); }
    if (!b) return 0; // emulator policy
    uint64_t result;
    if (signedOp && wordOp) {
        const int64_t x = std::bit_cast<int32_t>(uint32_t(a));
        const int64_t y = std::bit_cast<int32_t>(uint32_t(b));
        result = uint64_t(rem ? x % y : x / y);
    } else if (signedOp) {
        const int64_t x = std::bit_cast<int64_t>(a), y = std::bit_cast<int64_t>(b);
        if (x == std::numeric_limits<int64_t>::min() && y == -1)
            result = rem ? 0 : a;
        else result = uint64_t(rem ? x % y : x / y);
    } else result = rem ? a % b : a / b;
    return wordOp ? wordResult(uint32_t(result)) : result;
}
void decoderTests() {
    const auto fixture = bytes(LA64_MULDIV_OPS_PATH);
    const auto regs = bytes(LA64_MULDIV_REGISTERS_PATH);
    check(fixture.size() == 59*4 && regs.size() == 1344*4, "GNU fixture sizes");
    size_t index = 0;
    for (size_t i = 0; i < ops.size(); ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            auto raw = word(fixture,4*i+j);
            auto d = loongarch64::decodeInstruction(raw);
            constexpr unsigned rd[]{0,31,1,4}, rj[]{0,30,1,5}, rk[]{0,29,1,6};
            check((raw & 0xffff8000u) == codes[i] && d.classification == loongarch64::DecodeClass::Supported &&
                  d.instruction.id == ops[i] && d.instruction.rd == rd[j] &&
                  d.instruction.rj == rj[j] && d.instruction.rk == rk[j], "GNU encoding");
        }
        for (unsigned r = 0; r < 32; ++r) for (unsigned field = 0; field < 3; ++field) {
            auto d = loongarch64::decodeInstruction(word(regs,index++));
            check(d.instruction.id == ops[i] && d.instruction.rd == (field == 0 ? r : 31) &&
                  d.instruction.rj == (field == 1 ? r : 30) &&
                  d.instruction.rk == (field == 2 ? r : 29), "GNU register extraction");
        }
    }
    for (size_t i = 56; i < 59; ++i)
        check(loongarch64::decodeInstruction(word(fixture,i)).classification ==
              loongarch64::DecodeClass::RecognizedUnsupported, "unsupported neighbor");
    for (uint32_t raw : {0x001b8000u,0x001f0000u,0x001f8000u,0x00240000u,0xffffffffu})
        check(loongarch64::decodeInstruction(raw).instruction.id != Id::MulhDU &&
              loongarch64::decodeInstruction(raw).instruction.id != Id::DivW, "opcode discrimination");
}
void runCase(ia64::Memory& mem, loongarch64::ISAPlugin& cpu, size_t op,
             uint64_t a, uint64_t b, unsigned rd, unsigned rj, unsigned rk) {
    std::array<uint64_t,32> regs{};
    for (unsigned r=1; r<32; ++r) regs[r] = 0x89abcdef01234567ULL ^ (r * 0x9e3779b97f4a7c15ULL);
    if (rj) regs[rj] = a;
    if (rk && rk != rj) regs[rk] = b;
    const uint64_t expected = reference(op,regs[rj],regs[rk]);
    cpu.reset();
    auto& state = cpu.la64State();
    state.setPC(0x1000);
    for (unsigned r=1; r<32; ++r) state.writeGR(r,regs[r]);
    const auto raw = little(codes[op] | rd | (rj<<5) | (rk<<10));
    mem.loadBuffer(0x1000,raw.data(),raw.size());
    check(cpu.step(mem) == ia64::ISAExecutionResult::CONTINUE && cpu.getPC() == 0x1004 &&
          cpu.retiredInstructions() == 1, "retirement");
    bool ok = true;
    for (unsigned r=0; r<32; ++r)
        ok &= state.readGR(r) == (r == 0 ? 0 : r == rd ? expected : regs[r]);
    check(ok,"arithmetic and register preservation");
}
void semanticTests() {
    ia64::Memory mem(0x10000,true);
    loongarch64::ISAPlugin cpu;
    const auto sentinel = little(0xdeadbeefu);
    mem.loadBuffer(0x2000,sentinel.data(),4);
    uint64_t seed = 0x79bde1352468ac01ULL;
    for (size_t op=0; op<ops.size(); ++op) {
        for (unsigned a=0; a<256; ++a) for (unsigned b=0; b<256; ++b) {
            // Exhaust all signed 8-bit inputs, with nonzero upper word bits.
            const uint64_t x = uint64_t(int64_t(a)-128);
            const uint64_t y = uint64_t(int64_t(b)-128);
            runCase(mem,cpu,op,x ^ 0xa5a5a5a500000000ULL,y ^ 0x5a5a5a5a00000000ULL,3,1,2);
            ++exhaustive;
        }
        std::vector<uint64_t> edges{0,1,~uint64_t{0},0x80000000ULL,0x7fffffffULL,
            0xffffffffULL,0x8000000000000000ULL,0x7fffffffffffffffULL};
        for (unsigned bit=0; bit<64; ++bit) {
            uint64_t n = uint64_t{1} << bit;
            edges.push_back(n-1); edges.push_back(n); edges.push_back(n+1);
        }
        for (auto a : edges) for (auto b : edges) {
            runCase(mem,cpu,op,a,b,3,1,2); ++exhaustive;
        }
        for (unsigned i=0; i<4096; ++i) {
            const auto a=randomValue(seed), b=randomValue(seed);
            const unsigned rd = unsigned(randomValue(seed) & 31);
            const unsigned rj = unsigned(randomValue(seed) & 31);
            const unsigned rk = unsigned(randomValue(seed) & 31);
            runCase(mem,cpu,op,a,b,rd,rj,rk); ++randomized;
        }
        for (unsigned rd : {0u,1u,2u,3u})
            runCase(mem,cpu,op,0x8000000000000000ULL,~uint64_t{0},rd,1,2);
    }
    std::array<uint8_t,4> after{};
    mem.Read(0x2000,after.data(),4);
    check(after == sentinel,"unrelated memory");
}
void divisionIdentities() {
    ia64::Memory mem(0x10000,true);
    loongarch64::ISAPlugin cpu;
    uint64_t seed=0x13e594af9c7702b1ULL;
    for (unsigned i=0;i<8192;++i) {
        uint64_t a=randomValue(seed), b=randomValue(seed);
        for (unsigned mode=0;mode<4;++mode) {
            const bool wordOp=mode<2, signedOp=(mode%2)==0;
            const size_t op=mode==0 ? 6 : mode==1 ? 8 : mode==2 ? 10 : 12;
            const uint64_t mask=wordOp ? 0xffffffffULL : ~uint64_t{0};
            const uint64_t sign=wordOp ? 0x80000000ULL : 0x8000000000000000ULL;
            const uint64_t x=a&mask, y=b&mask;
            if (!y || (signedOp && x==sign && y==mask)) continue;
            cpu.reset();
            auto& state=cpu.la64State();
            state.setPC(0x1000); state.writeGR(1,a); state.writeGR(2,b);
            auto qcode=little(codes[op] | 3u | (1u<<5) | (2u<<10));
            auto rcode=little(codes[op+1] | 4u | (1u<<5) | (2u<<10));
            mem.loadBuffer(0x1000,qcode.data(),4); mem.loadBuffer(0x1004,rcode.data(),4);
            check(cpu.step(mem)==ia64::ISAExecutionResult::CONTINUE &&
                  cpu.step(mem)==ia64::ISAExecutionResult::CONTINUE,"division pair retires");
            const uint64_t q=state.readGR(3)&mask, r=state.readGR(4)&mask;
            auto magnitude=[&](uint64_t v) { return signedOp && (v&sign) ? (0-v)&mask : v; };
            check(((q*y+r)&mask)==x && magnitude(r)<magnitude(y) &&
                  (!signedOp || !r || ((r&sign)==(x&sign))),"quotient/remainder identity and polarity");
        }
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
    ia64::Memory memory(0x20000,true);
    memory.loadBuffer(0x10000,fixture.data(),fixture.size());
    loongarch64::ISAPlugin cpu;
    std::vector<Event> trace;
    const std::array<std::array<uint64_t,2>,6> values{{
        {{0,1}},{{1,0}},{{~uint64_t{0},0}},{{0x8000000000000000ULL,~uint64_t{0}}},
        {{0x80000000ULL,0xffffffffULL}},{{0xffffffffffffffffULL,0x8000000000000000ULL}}
    }};
    for (size_t i=0; i<ops.size(); ++i) for (const auto& pair : values) {
        cpu.reset();
        auto& state=cpu.la64State();
        const uint64_t pc=0x10000+4*i;
        state.setPC(pc);
        for (uint64_t r=1; r<32; ++r) state.writeGR(r,0x80000000a5a50000ULL ^ (r*0x9e3779b97f4a7c15ULL));
        state.writeGR(5,pair[0]); state.writeGR(6,pair[1]);
        check(cpu.step(memory)==ia64::ISAExecutionResult::CONTINUE && cpu.retiredInstructions()==1,"probe retirement");
        Event e{}; e.pc=pc; e.raw=word(fixture,i); e.next=cpu.getPC();
        for (size_t r=0;r<32;++r) e.regs[r]=state.readGR(r);
        trace.push_back(e);
    }
    traceFile(std::filesystem::path(LA64_PHASE6_EVIDENCE_DIR)/"guide-probe.tsv",trace);
}
void production(const std::vector<uint8_t>& program) {
    const std::filesystem::path evidence(LA64_PHASE6_EVIDENCE_DIR);
    for (uint64_t base : {0x10000ULL,0x20000ULL}) {
        const std::string tag=base==0x10000 ? "10000" : "20000";
        VM vm(0x100000,1,"LA64");
        prepare(vm,program,base);
        stateFile(evidence/("guide-"+tag+"-initial-state.txt"),vm,false);
        save(evidence/("guide-"+tag+"-initial-memory.bin"),read(vm.getMemory(),base+0x2000,8192));
        const uint64_t done=base+program.size();
        const auto trace=run(vm,done);
        check(plugin(vm).retiredInstructions()==trace.size() && vm.getCyclesExecuted()==trace.size(),"production retirement");
        uint64_t checksum=0;
        for (int i=-4;i<4;++i) {
            const int productValue=i*3;
            const unsigned n=unsigned(100+i);
            checksum=checksum*3+uint64_t(productValue/5)+uint64_t(productValue%5)+n/7+n%7;
            if (i>=0) checksum+=uint64_t(productValue);
        }
        check(vm.readGR(7)==checksum,"independent workload checksum");
        check(vm.readGR(12)==base+0x2000 && vm.readGR(8)==base+0x2040,"relocated array");
        auto data=read(vm.getMemory(),base+0x2000,8192);
        for (size_t i=0;i<data.size();++i) {
            const uint8_t expected=i<64 ? uint8_t(uint64_t(int64_t((int(i/8)-4)*3)) >> (8*(i%8)))
                : i<4096 ? uint8_t(0x91+13*i) : uint8_t(0x25+5*(i-4096));
            check(data[i]==expected,"workload memory and sentinels");
        }
        traceFile(evidence/("guide-"+tag+"-trace.tsv"),trace);
        save(evidence/("guide-"+tag+"-final-memory.bin"),data);
        stateFile(evidence/("guide-"+tag+"-final-state.txt"),vm,true);
        std::cout << "Placement " << tag << " retired " << trace.size() << " checksum " << std::hex << checksum << std::dec << '\n';
        if (base!=0x10000) continue;
        std::array<bool,14> seen{};
        std::vector<size_t> points;
        size_t store=trace.size();
        bool taken=false,untaken=false;
        for (size_t i=0;i<trace.size();++i) {
            auto id=loongarch64::decodeInstruction(trace[i].raw).instruction.id;
            for (size_t j=0;j<ops.size();++j) if (id==ops[j] && !seen[j]) {
                seen[j]=true; points.push_back(i); points.push_back(i+1);
            }
            if (!trace[i].stored.empty() && store==trace.size()) store=i;
            if (id==Id::BLT) {
                bool jump=trace[i].next!=trace[i].pc+4;
                if (jump && !taken) { taken=true; points.push_back(i); }
                if (!jump && !untaken) { untaken=true; points.push_back(i); }
            }
        }
        check(store<trace.size() && taken && untaken,"workload coverage");
        for (Id id : {Id::MulW,Id::DivW,Id::ModW,Id::DivDU,Id::ModDU,Id::MulhD,Id::MulhDU})
            check(seen[std::find(ops.begin(),ops.end(),id)-ops.begin()],"arithmetic coverage");
        points.push_back(store+1);
        for (size_t point:points) {
            VM source(0x100000,1,"LA64"); prepare(source,program,base);
            for (size_t i=0;i<point;++i) check(source.step(),"advance checkpoint");
            const auto snapshot=source.captureVMSnapshot();
            const auto tail=run(source,done);
            check(tail==std::vector<Event>(trace.begin()+point,trace.end()),"uninterrupted tail");
            VM replay(0x100000,1,"LA64"); prepare(replay,program,base);
            check(replay.restoreVMSnapshot(snapshot),"restore snapshot");
            check(run(replay,done)==tail && plugin(replay).retiredInstructions()==trace.size(),"replay tail");
            check(read(replay.getMemory(),base+0x2000,8192)==data,"replay memory");
            if (point==store+1) {
                std::string error;
                const auto disk=evidence/"after-store.vmckpt";
                check(vm.restoreVMSnapshot(snapshot),"restore for disk");
                check(vm.writeDiagnosticCheckpoint(disk.string(),"loongarch6",&error),"write checkpoint");
                VM diskReplay(0x100000,1,"LA64"); prepare(diskReplay,program,base);
                check(diskReplay.readDiagnosticCheckpoint(disk.string(),"loongarch6",&error),"read checkpoint");
                check(run(diskReplay,done)==tail && read(diskReplay.getMemory(),base+0x2000,8192)==data,"disk replay");
            }
        }
        std::cout << "Snapshot replay points " << points.size() << '\n';
    }
}
void exceptionalReplay() {
    std::vector<uint8_t> program;
    for (size_t op : {10u,11u,10u,11u,6u,7u,6u,7u}) {
        const bool zero=program.size()/4 % 4 >= 2;
        const bool wordOp=op==6 || op==7;
        const auto raw=little(codes[op] | (uint32_t(10+program.size()/4)) |
                              ((wordOp ? 8u : 1u)<<5) | ((zero ? 0u : wordOp ? 9u : 2u)<<10));
        program.insert(program.end(),raw.begin(),raw.end());
    }
    const std::filesystem::path disk=std::filesystem::path(LA64_PHASE6_EVIDENCE_DIR)/"exceptional.vmckpt";
    auto setup=[&](VM& vm) {
        prepare(vm,program,0x10000);
        vm.writeGR(1,0x8000000000000000ULL); vm.writeGR(2,~uint64_t{0});
        vm.writeGR(8,0x1234567880000000ULL); vm.writeGR(9,0xabcdef01ffffffffULL);
    };
    VM source(0x100000,1,"LA64"); setup(source);
    check(source.step(),"advance exceptional overflow");
    auto snap=source.captureVMSnapshot();
    std::string error;
    check(source.writeDiagnosticCheckpoint(disk.string(),"loongarch6",&error),"write exceptional checkpoint");
    const auto tail=run(source,0x10000+program.size());
    const std::array<uint64_t,7> expected{{0x8000000000000000ULL,0,0,0,0xffffffff80000000ULL,0,0}};
    for (unsigned r=0;r<expected.size();++r) check(source.readGR(10+r)==expected[r],"exceptional policy");
    VM replay(0x100000,1,"LA64"); setup(replay);
    check(replay.restoreVMSnapshot(snap) && run(replay,0x10000+program.size())==tail,"exceptional snapshot replay");
    VM diskReplay(0x100000,1,"LA64"); setup(diskReplay);
    check(diskReplay.readDiagnosticCheckpoint(disk.string(),"loongarch6",&error) &&
          run(diskReplay,0x10000+program.size())==tail,"exceptional disk replay");
}

} // namespace

int main() {
    try {
        std::filesystem::create_directories(LA64_PHASE6_EVIDENCE_DIR);
        decoderTests(); semanticTests(); divisionIdentities();
        referenceProbe(bytes(LA64_MULDIV_PROBE_PATH));
        production(bytes(LA64_MULDIV_PROGRAM_PATH)); exceptionalReplay();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n'; return 1;
    }
    std::cout << "LA64 multiply/divide checks: " << checks << ", exhaustive: " << exhaustive
              << ", randomized: " << randomized << ", failures: 0\n";
}
