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
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Id = loongarch64::InstructionId;
enum class Format { RRR, I12, I16, Shift2 };
struct Op { Id id; Format format; uint32_t value, mask; };
constexpr std::array<Op,10> ops{{
    {Id::Slt, Format::RRR, 0x00120000u, 0xffff8000u},
    {Id::Sltu, Format::RRR, 0x00128000u, 0xffff8000u},
    {Id::Slti, Format::I12, 0x02000000u, 0xffc00000u},
    {Id::Sltui, Format::I12, 0x02400000u, 0xffc00000u},
    {Id::Addu16iD, Format::I16, 0x10000000u, 0xfc000000u},
    {Id::AlslW, Format::Shift2, 0x00040000u, 0xfffe0000u},
    {Id::AlslWU, Format::Shift2, 0x00060000u, 0xfffe0000u},
    {Id::AlslD, Format::Shift2, 0x002c0000u, 0xfffe0000u},
    {Id::MaskEqz, Format::RRR, 0x00130000u, 0xffff8000u},
    {Id::MaskNez, Format::RRR, 0x00138000u, 0xffff8000u},
}};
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
int64_t signedField(uint32_t x, unsigned bits) {
    return int64_t(x) - ((x & (uint32_t{1} << (bits-1))) ? int64_t{1} << bits : 0);
}
uint64_t reference(Id id, uint64_t a, uint64_t b, uint32_t raw) {
    const uint64_t imm12 = uint64_t(signedField((raw >> 10) & 4095, 12));
    const unsigned scale = ((raw >> 15) & 3) + 1;
    switch (id) {
    case Id::Slt: return std::bit_cast<int64_t>(a) < std::bit_cast<int64_t>(b);
    case Id::Sltu: return a < b;
    case Id::Slti: return std::bit_cast<int64_t>(a) < std::bit_cast<int64_t>(imm12);
    case Id::Sltui: return a < imm12;
    case Id::Addu16iD:
        return a + uint64_t(signedField((raw >> 10) & 65535, 16) * 65536);
    case Id::AlslW:
    case Id::AlslWU: {
        const uint64_t sum = (a & 0xffffffffULL) * (uint64_t{1} << scale) + (b & 0xffffffffULL);
        const uint64_t low = sum & 0xffffffffULL;
        return id == Id::AlslW && (low & 0x80000000ULL) ? low | 0xffffffff00000000ULL : low;
    }
    case Id::AlslD: return a * (uint64_t{1} << scale) + b;
    case Id::MaskEqz: return b == 0 ? 0 : a;
    case Id::MaskNez: return b == 0 ? a : 0;
    default: throw std::runtime_error("Unknown reference instruction");
    }
}
void decoderTests(const std::vector<uint8_t>& data) {
    check(data.size() == 44*4, "GNU fixture length");
    for (size_t i = 0; i < ops.size(); ++i) {
        for (size_t j = 0; j < 4; ++j) {
            const uint32_t raw = word(data, i*4+j);
            const auto d = loongarch64::decodeInstruction(raw);
            check((raw & ops[i].mask) == ops[i].value, "GNU opcode");
            check(d.classification == loongarch64::DecodeClass::Supported && d.instruction.id == ops[i].id,
                  "instruction identity");
            constexpr unsigned rd[] = {0,31,1,4}, rj[] = {0,30,1,5}, rk[] = {0,29,1,6};
            check(d.instruction.rd == rd[j] && d.instruction.rj == rj[j], "register fields");
            if (ops[i].format == Format::RRR || ops[i].format == Format::Shift2)
                check(d.instruction.rk == rk[j], "third register field");
            if (ops[i].format == Format::Shift2) check(d.instruction.immediate == int64_t(j+1), "shift field");
            if (ops[i].format == Format::I12) {
                constexpr int64_t imm[] = {0,-2048,2047,-1};
                check(d.instruction.immediate == imm[j], "signed 12-bit immediate");
            }
            if (ops[i].format == Format::I16) {
                constexpr int64_t imm[] = {0,-32768,32767,-1};
                check(d.instruction.immediate == imm[j], "signed 16-bit immediate");
            }
        }
    }
    constexpr std::array<Id,3> newlySupported{{Id::MulD, Id::DivD, Id::MulhD}};
    for (size_t i = 0; i < newlySupported.size(); ++i)
        check(loongarch64::decodeInstruction(word(data,40+i)).instruction.id == newlySupported[i],
              "previously unsupported GNU neighbor");
    check(loongarch64::decodeInstruction(word(data,43)).classification != loongarch64::DecodeClass::Supported,
          "unsupported CSR neighbor");
    for (uint32_t raw : {0x00020000u,0x00080000u,0x002a0000u,0x0fffffffu,0x08000000u})
        check(loongarch64::decodeInstruction(raw).classification != loongarch64::DecodeClass::Supported,
              "unsupported adjacent encoding");
    check(loongarch64::decodeInstruction(0x13ffffffu).instruction.id == Id::Addu16iD,
          "ADDU16I.D upper encoding boundary");
}
void registerDecoderTests(const std::vector<uint8_t>& data) {
    check(data.size() == 864*4, "GNU register fixture length");
    size_t index = 0;
    for (const auto& op : ops) {
        const bool immediate = op.format == Format::I12 || op.format == Format::I16;
        for (unsigned n = 0; n < 32; ++n) {
            for (unsigned field = 0; field < (immediate ? 2u : 3u); ++field) {
                const auto d = loongarch64::decodeInstruction(word(data,index++));
                const unsigned rd = field == 0 ? n : 31;
                const unsigned rj = field == 1 ? n : 30;
                const unsigned rk = field == 2 ? n : 29;
                check(d.classification == loongarch64::DecodeClass::Supported &&
                      d.instruction.id == op.id && d.instruction.rd == rd && d.instruction.rj == rj,
                      "GNU register index");
                if (immediate) check(d.instruction.immediate == -1, "GNU signed immediate");
                else {
                    check(d.instruction.rk == rk, "GNU third register index");
                    if (op.format == Format::Shift2)
                        check(d.instruction.immediate == 4, "GNU scaled shift");
                }
            }
        }
    }
    check(index*4 == data.size(), "GNU register fixture consumed");
}
void runCase(ia64::Memory& mem, loongarch64::ISAPlugin& cpu, const Op& op, uint32_t raw,
             const std::array<uint64_t,32>& regs) {
    const unsigned rd = raw & 31, rj = (raw >> 5) & 31, rk = (raw >> 10) & 31;
    const uint64_t result = reference(op.id, regs[rj], regs[rk], raw);
    cpu.reset();
    auto& state = cpu.la64State();
    state.setPC(0x1000);
    for (unsigned r = 1; r < 32; ++r) state.writeGR(r, regs[r]);
    const auto b = little(raw);
    mem.loadBuffer(0x1000, b.data(), b.size());
    check(cpu.step(mem) == ia64::ISAExecutionResult::CONTINUE, "instruction retires");
    check(cpu.getPC() == 0x1004 && cpu.retiredInstructions() == 1 &&
          state.status() == loongarch64::ExecutionStatus::Running, "PC and retirement");
    bool preserved = true;
    for (unsigned r = 0; r < 32; ++r)
        preserved &= state.readGR(r) == (r == 0 ? 0 : r == rd ? result : regs[r]);
    check(preserved, "result, aliases, zero and unrelated registers");
}
void semanticTests() {
    ia64::Memory mem(0x10000, true);
    loongarch64::ISAPlugin cpu;
    std::array<uint64_t,32> fixed{};
    uint64_t seed = 0x123456789abcdef1ULL;
    for (unsigned r = 1; r < 32; ++r) fixed[r] = randomValue(seed);
    fixed[1] = 0; fixed[2] = 1; fixed[3] = ~uint64_t{0};
    fixed[4] = 0x8000000000000000ULL; fixed[5] = 0x7fffffffffffffffULL;
    fixed[6] = 0x80000000ULL; fixed[7] = 0x100000000ULL;
    const auto sentinel = little(0xdeadbeefu);
    mem.loadBuffer(0x2000, sentinel.data(), 4);
    for (const auto& op : ops) {
        if (op.format == Format::RRR || op.format == Format::Shift2) {
            const unsigned shifts = op.format == Format::Shift2 ? 4 : 1;
            for (unsigned sh = 0; sh < shifts; ++sh)
                for (uint32_t rd = 0; rd < 32; ++rd)
                    for (uint32_t rj = 0; rj < 32; ++rj)
                        for (uint32_t rk = 0; rk < 32; ++rk) {
                            runCase(mem,cpu,op,op.value | rd | (rj << 5) | (rk << 10) | (sh << 15),fixed);
                            ++exhaustive;
                        }
        } else {
            const uint32_t limit = op.format == Format::I12 ? 4096 : 65536;
            for (uint32_t imm = 0; imm < limit; ++imm)
                for (uint32_t rd : {0u,1u,31u}) {
                    runCase(mem,cpu,op,op.value | rd | (1u << 5) | (imm << 10),fixed);
                    ++exhaustive;
                }
        }
        for (unsigned i = 0; i < 1024; ++i) {
            std::array<uint64_t,32> regs{};
            for (unsigned r = 1; r < 32; ++r) regs[r] = randomValue(seed);
            uint32_t raw = op.value | (uint32_t(randomValue(seed)) & ~op.mask);
            runCase(mem,cpu,op,raw,regs);
            ++randomized;
        }
        // Full-width values and equality, including sign-bit-only differences.
        for (uint64_t a : {0ULL,1ULL,~0ULL,0x8000000000000000ULL,0x7fffffffffffffffULL,
                           0x80000000ULL,0x100000000ULL})
            for (uint64_t b : {0ULL,1ULL,~0ULL,0x8000000000000000ULL,0x7fffffffffffffffULL,
                               0x80000000ULL,0x100000000ULL,a}) {
                auto regs = fixed; regs[8] = a; regs[9] = b;
                const uint32_t raw = op.value | 10u | (8u << 5) | (9u << 10);
                runCase(mem,cpu,op,raw,regs);
            }
    }
    std::array<uint8_t,4> after{};
    mem.Read(0x2000, after.data(), 4);
    check(after == sentinel, "unrelated memory unchanged");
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
    ia64::Memory memory(0x20000, true);
    memory.loadBuffer(0x10000, fixture.data(), fixture.size());
    loongarch64::ISAPlugin cpu;
    std::vector<Event> trace;
    const std::array<std::array<uint64_t,2>,6> values{{
        {{0,1}},{{1,0}},{{~uint64_t{0},0}},{{0x8000000000000000ULL,0x7fffffffffffffffULL}},
        {{0x80000000ULL,0x8000000000000000ULL}},{{0x7fffffffffffffffULL,0x8000000000000000ULL}}
    }};
    for (size_t i = 0; i < 40; ++i) {
        for (const auto& pair : values) {
            cpu.reset();
            auto& state = cpu.la64State();
            const uint64_t pc = 0x10000 + 4*i;
            state.setPC(pc);
            for (uint64_t r = 1; r < 32; ++r)
                state.writeGR(r, 0x80000000a5a50000ULL ^ (r * 0x9e3779b97f4a7c15ULL));
            state.writeGR(30,pair[0]); state.writeGR(29,pair[1]); state.writeGR(1,pair[0]);
            state.writeGR(5,pair[0]); state.writeGR(6,pair[1]);
            state.writeGR(2,pair[0]); state.writeGR(3,pair[1]);
            check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
                  cpu.retiredInstructions() == 1, "probe retirement");
            Event e{}; e.pc = pc; e.raw = word(fixture,i); e.next = cpu.getPC();
            for (size_t r = 0; r < 32; ++r) e.regs[r] = state.readGR(r);
            trace.push_back(e);
        }
    }
    traceFile(std::filesystem::path(LA64_PHASE5_EVIDENCE_DIR) / "guide-probe.tsv", trace);
}

void verifyOutput(VM& vm, uint64_t base) {
    constexpr std::array<uint64_t,8> magnitudes{{8,6,4,2,0,2,4,6}};
    check(vm.readGR(7) == 0x5a00 && vm.readGR(15) == 32, "independent checksum and sum");
    check(vm.readGR(12) == base + 0x2000 && vm.readGR(3) == base + 0x4000, "relocated addresses");
    const auto page = read(vm.getMemory(),base+0x2000,4096);
    for (size_t i = 0; i < page.size(); ++i) {
        const uint8_t want = i < 64 ? uint8_t(magnitudes[i/8] >> (8*(i%8))) : uint8_t(0x91 + 13*i);
        check(page[i] == want, "independent array and data sentinels");
    }
    const auto stack = read(vm.getMemory(),base+0x3000,4096);
    for (size_t i = 0; i < stack.size(); ++i)
        check(stack[i] == uint8_t(0x25 + 5*i), "stack unchanged");
}

void production(const std::vector<uint8_t>& program) {
    const std::filesystem::path evidence(LA64_PHASE5_EVIDENCE_DIR);
    std::filesystem::create_directories(evidence);
    for (uint64_t base : {0x10000ULL,0x20000ULL}) {
        const std::string tag = base == 0x10000 ? "10000" : "20000";
        VM vm(0x100000,1,"LA64");
        prepare(vm,program,base);
        stateFile(evidence / ("guide-"+tag+"-initial-state.txt"),vm,false);
        save(evidence / ("guide-"+tag+"-initial-memory.bin"),read(vm.getMemory(),base+0x2000,8192));
        const uint64_t done = base + program.size();
        const auto trace = run(vm,done);
        check(trace.size() == 217 && plugin(vm).retiredInstructions() == trace.size() &&
              vm.getCyclesExecuted() == trace.size(), "production retirement count");
        verifyOutput(vm,base);
        std::array<bool,10> seen{};
        bool taken = false, untaken = false;
        size_t store = trace.size();
        std::vector<size_t> points;
        for (size_t i = 0; i < trace.size(); ++i) {
            const auto id = loongarch64::decodeInstruction(trace[i].raw).instruction.id;
            for (size_t j = 0; j < ops.size(); ++j) if (id == ops[j].id && !seen[j]) {
                seen[j] = true; points.push_back(i); points.push_back(i+1);
            }
            if (!trace[i].stored.empty() && store == trace.size()) store = i;
            if (id == Id::BEQZ || id == Id::BNEZ || id == Id::BLT) {
                const bool jump = trace[i].next != trace[i].pc + 4;
                if (jump && !taken) { taken = true; points.push_back(i); }
                if (!jump && !untaken) { untaken = true; points.push_back(i); }
            }
        }
        check(std::all_of(seen.begin(),seen.end(),[](bool x){return x;}) && taken && untaken &&
              store < trace.size(), "workload covers operations, stores and branch outcomes");
        points.push_back(store); points.push_back(store+1);
        traceFile(evidence / ("guide-"+tag+"-trace.tsv"),trace);
        save(evidence / ("guide-"+tag+"-final-memory.bin"),read(vm.getMemory(),base+0x2000,8192));
        stateFile(evidence / ("guide-"+tag+"-final-state.txt"),vm,true);
        std::cout << "Placement " << tag << " retired " << trace.size()
                  << " checksum " << std::hex << vm.readGR(7) << std::dec << '\n';
        if (base != 0x10000) continue;
        const auto finalMemory = read(vm.getMemory(),base+0x2000,8192);
        for (size_t point : points) {
            VM source(0x100000,1,"LA64");
            prepare(source,program,base);
            for (size_t i = 0; i < point; ++i) check(source.step(), "advance to checkpoint");
            auto snapshot = source.captureVMSnapshot();
            const auto disk = evidence / "after-comparison-store.vmckpt";
            std::string error;
            if (point == store+1)
                check(source.writeDiagnosticCheckpoint(disk.string(),"loongarch5",&error), "write disk checkpoint");
            const auto tail = run(source,done);
            check(tail == std::vector<Event>(trace.begin()+point,trace.end()), "uninterrupted continuation");
            source.writeGR(7,~uint64_t{0});
            const auto scribble = little(0xdeadbeef);
            source.getMemory().Write(base+0x2000,scribble.data(),scribble.size());
            VM replay(0x100000,1,"LA64");
            prepare(replay,program,base);
            check(replay.restoreVMSnapshot(snapshot), "restore snapshot");
            check(run(replay,done) == tail && plugin(replay).retiredInstructions() == trace.size() &&
                  replay.getCyclesExecuted() == trace.size(), "deterministic continuation");
            check(read(replay.getMemory(),base+0x2000,8192) == finalMemory, "replay memory");
            verifyOutput(replay,base);
            if (point == store+1) {
                VM diskReplay(0x100000,1,"LA64");
                prepare(diskReplay,program,base);
                check(diskReplay.readDiagnosticCheckpoint(disk.string(),"loongarch5",&error), "restore disk checkpoint");
                check(run(diskReplay,done) == tail, "disk continuation");
                verifyOutput(diskReplay,base);
            }
        }
    }
}
} // namespace

int main() {
    try {
        std::filesystem::create_directories(LA64_PHASE5_EVIDENCE_DIR);
        const auto fixture = bytes(LA64_COMPARE_OPS_PATH);
        decoderTests(fixture);
        registerDecoderTests(bytes(LA64_COMPARE_REGISTERS_PATH));
        semanticTests();
        referenceProbe(fixture);
        production(bytes(LA64_COMPARE_PROGRAM_PATH));
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    std::cout << "LA64 comparison qualification checks: " << checks << ", exhaustive: " << exhaustive
              << ", randomized: " << randomized << ", failures: 0\n";
}
