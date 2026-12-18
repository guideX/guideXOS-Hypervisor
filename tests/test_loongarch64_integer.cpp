#include "VirtualMachine.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"
#include <algorithm>
#include <array>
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
enum class Format { RRR, U12, S5, S6, I20, I12 };
struct Op { Id id; Format format; uint32_t value, mask; };
constexpr std::array<Op, 32> ops{{
    {Id::And, Format::RRR, 0x00148000u, 0xffff8000u},
    {Id::Or, Format::RRR, 0x00150000u, 0xffff8000u},
    {Id::Xor, Format::RRR, 0x00158000u, 0xffff8000u},
    {Id::Nor, Format::RRR, 0x00140000u, 0xffff8000u},
    {Id::AndN, Format::RRR, 0x00168000u, 0xffff8000u},
    {Id::OrN, Format::RRR, 0x00160000u, 0xffff8000u},
    {Id::Andi, Format::U12, 0x03400000u, 0xffc00000u},
    {Id::Ori, Format::U12, 0x03800000u, 0xffc00000u},
    {Id::Xori, Format::U12, 0x03c00000u, 0xffc00000u},
    {Id::SllW, Format::RRR, 0x00170000u, 0xffff8000u},
    {Id::SrlW, Format::RRR, 0x00178000u, 0xffff8000u},
    {Id::SraW, Format::RRR, 0x00180000u, 0xffff8000u},
    {Id::SllD, Format::RRR, 0x00188000u, 0xffff8000u},
    {Id::SrlD, Format::RRR, 0x00190000u, 0xffff8000u},
    {Id::SraD, Format::RRR, 0x00198000u, 0xffff8000u},
    {Id::RotrW, Format::RRR, 0x001b0000u, 0xffff8000u},
    {Id::RotrD, Format::RRR, 0x001b8000u, 0xffff8000u},
    {Id::SlliW, Format::S5, 0x00408000u, 0xffff8000u},
    {Id::SrliW, Format::S5, 0x00448000u, 0xffff8000u},
    {Id::SraiW, Format::S5, 0x00488000u, 0xffff8000u},
    {Id::RotriW, Format::S5, 0x004c8000u, 0xffff8000u},
    {Id::SlliD, Format::S6, 0x00410000u, 0xffff0000u},
    {Id::SrliD, Format::S6, 0x00450000u, 0xffff0000u},
    {Id::SraiD, Format::S6, 0x00490000u, 0xffff0000u},
    {Id::RotriD, Format::S6, 0x004d0000u, 0xffff0000u},
    {Id::Lu12iW, Format::I20, 0x14000000u, 0xfe000000u},
    {Id::Lu32iD, Format::I20, 0x16000000u, 0xfe000000u},
    {Id::Pcaddi, Format::I20, 0x18000000u, 0xfe000000u},
    {Id::Pcaddu12i, Format::I20, 0x1c000000u, 0xfe000000u},
    {Id::Pcaddu18i, Format::I20, 0x1e000000u, 0xfe000000u},
    {Id::Pcalau12i, Format::I20, 0x1a000000u, 0xfe000000u},
    {Id::Lu52iD, Format::I12, 0x03000000u, 0xffc00000u},
}};
uint64_t checks = 0, exhaustive = 0, randomized = 0, cases = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok) { std::cerr << "FAIL: " << message << '\n'; throw std::runtime_error(message); }
}
std::vector<uint8_t> bytes(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error(std::string("Cannot read ") + path);
    return {std::istreambuf_iterator<char>(f), {}};
}
uint32_t word(const std::vector<uint8_t>& data, size_t index) {
    size_t p = index * 4;
    return uint32_t(data.at(p)) | (uint32_t(data.at(p+1)) << 8) |
        (uint32_t(data.at(p+2)) << 16) | (uint32_t(data.at(p+3)) << 24);
}
std::array<uint8_t, 4> little(uint32_t w) {
    return {{uint8_t(w), uint8_t(w >> 8), uint8_t(w >> 16), uint8_t(w >> 24)}};
}
uint64_t randomValue(uint64_t& s) {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s;
}
uint64_t sx32(uint64_t x) {
    x &= 0xffffffffULL;
    return (x & 0x80000000ULL) ? x | 0xffffffff00000000ULL : x;
}
// Reference model maps each output bit to its input bit.
uint64_t bitShift(uint64_t x, unsigned n, unsigned width, unsigned kind) {
    uint64_t out = 0;
    for (unsigned bit = 0; bit < width; ++bit) {
        int source = kind == 0 ? int(bit) - int(n) : int(bit + n);
        if (kind == 3) source %= int(width);
        if (kind == 2 && source >= int(width)) source = int(width - 1);
        if (source >= 0 && source < int(width) && ((x >> source) & 1))
            out |= uint64_t{1} << bit;
    }
    return width == 32 ? sx32(out) : out;
}
uint64_t expected(Id id, uint64_t a, uint64_t b, int64_t imm, uint64_t old, uint64_t pc) {
    switch (id) {
    case Id::And: return a & b;
    case Id::Or: return a | b;
    case Id::Xor: return a ^ b;
    case Id::Nor: return ~(a | b);
    case Id::AndN: return a & ~b;
    case Id::OrN: return a | ~b;
    case Id::Andi: return a & uint64_t(imm);
    case Id::Ori: return a | uint64_t(imm);
    case Id::Xori: return a ^ uint64_t(imm);
    case Id::Lu12iW: return sx32(uint64_t(imm) * 4096);
    case Id::Lu32iD: return (uint64_t(imm) << 32) | (old & 0xffffffffULL);
    case Id::Lu52iD: return (uint64_t(imm) << 52) | (a & 0x000fffffffffffffULL);
    case Id::Pcaddi: return pc + uint64_t(imm * 4);
    case Id::Pcaddu12i: return pc + uint64_t(imm * 4096);
    case Id::Pcaddu18i: return pc + uint64_t(imm * 262144);
    case Id::Pcalau12i: return (pc + uint64_t(imm * 4096)) & ~uint64_t{4095};
    default: break;
    }
    unsigned width = 64, kind = 0;
    bool immediate = false;
    switch (id) {
    case Id::SllW: width = 32; break;
    case Id::SrlW: width = 32; kind = 1; break;
    case Id::SraW: width = 32; kind = 2; break;
    case Id::SllD: break;
    case Id::SrlD: kind = 1; break;
    case Id::SraD: kind = 2; break;
    case Id::RotrW: width = 32; kind = 3; break;
    case Id::RotrD: kind = 3; break;
    case Id::SlliW: width = 32; immediate = true; break;
    case Id::SrliW: width = 32; immediate = true; kind = 1; break;
    case Id::SraiW: width = 32; immediate = true; kind = 2; break;
    case Id::RotriW: width = 32; immediate = true; kind = 3; break;
    case Id::SlliD: immediate = true; break;
    case Id::SrliD: immediate = true; kind = 1; break;
    case Id::SraiD: immediate = true; kind = 2; break;
    case Id::RotriD: immediate = true; kind = 3; break;
    default: throw std::runtime_error("Unknown reference operation");
    }
    return bitShift(a, unsigned(immediate ? uint64_t(imm) : b) & (width-1), width, kind);
}
void decoderTests(const std::vector<uint8_t>& data) {
    check(data.size() == (32 * 3 + 6) * 4, "assembler fixture length");
    for (size_t i = 0; i < ops.size(); ++i) {
        for (size_t j = 0; j < 3; ++j) {
            const uint32_t raw = word(data, i * 3 + j);
            const auto result = loongarch64::decodeInstruction(raw);
            const auto& d = result.instruction;
            const auto& op = ops[i];
            check((raw & op.mask) == op.value, "GNU opcode and mask");
            check(result.classification == loongarch64::DecodeClass::Supported &&
                  d.id == op.id && d.rawWord == raw && d.length == 4, "decoder identity");
            const unsigned rd[] = {0,31,1}, rj[] = {0,30,1}, rk[] = {0,29,1};
            check(d.rd == rd[j], "destination field");
            if (op.format != Format::I20) check(d.rj == rj[j], "source field");
            if (op.format == Format::RRR) check(d.rk == rk[j], "second source field");
            const int64_t u[] = {0,2048,4095}, w[] = {0,31,1}, dw[] = {0,63,1};
            const int64_t s20[] = {0,-524288,524287}, s12[] = {0,-2048,2047};
            if (op.format == Format::U12) check(d.immediate == u[j], "unsigned immediate");
            if (op.format == Format::S5) check(d.immediate == w[j], "five-bit immediate");
            if (op.format == Format::S6) check(d.immediate == dw[j], "six-bit immediate");
            if (op.format == Format::I20) check(d.immediate == s20[j], "signed 20-bit immediate");
            if (op.format == Format::I12) check(d.immediate == s12[j], "signed 12-bit immediate");
        }
    }
    for (size_t i = 96; i < 102; ++i)
        check((loongarch64::decodeInstruction(word(data, i)).classification ==
               loongarch64::DecodeClass::Supported) == (i != 100),
              "historical GNU control classification after LOONGARCH-5");
    for (uint32_t raw : {0x00400000u, 0x00420000u, 0x00460000u, 0x004a0000u, 0x004e0000u})
        check(loongarch64::decodeInstruction(raw).classification !=
              loongarch64::DecodeClass::Supported, "unsupported shift neighbor");
}

void runCase(ia64::Memory& memory, loongarch64::ISAPlugin& cpu, const Op& op,
             uint32_t raw, const std::array<uint64_t,32>& regs, uint64_t pc = 0x1000) {
    const auto decoded = loongarch64::decodeInstruction(raw).instruction;
    check(decoded.id == op.id, "case instruction identity");
    const uint64_t old = regs[decoded.rd];
    const uint64_t result = expected(op.id, regs[decoded.rj], regs[decoded.rk],
                                     decoded.immediate, old, pc);
    cpu.reset();
    auto& state = cpu.la64State();
    state.setPC(pc);
    for (size_t r = 1; r < 32; ++r) state.writeGR(r, regs[r]);
    const auto b = little(raw);
    memory.loadBuffer(pc, b.data(), b.size());
    check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE, "instruction retires");
    check(cpu.getPC() == pc + 4 && cpu.retiredInstructions() == 1, "PC and retirement");
    bool preserved = true;
    for (size_t r = 0; r < 32; ++r) {
        const uint64_t want = r == 0 ? 0 : r == decoded.rd ? result : regs[r];
        preserved &= state.readGR(r) == want;
    }
    check(preserved, "result, aliases, r0 and unrelated GPRs");
    ++cases;
}

std::array<uint64_t,32> patternRegisters(uint64_t seed) {
    std::array<uint64_t,32> regs{};
    for (size_t r = 1; r < 32; ++r) regs[r] = randomValue(seed);
    regs[1] = 0; regs[2] = ~uint64_t{0}; regs[3] = 0x8000000000000001ULL;
    regs[4] = 0xaaaaaaaa55555555ULL; regs[5] = 0x55555555aaaaaaaaULL;
    regs[6] = 0x1234567880000000ULL; regs[7] = 0xfeedface00000000ULL;
    return regs;
}
void semanticTests(const std::vector<uint8_t>& data) {
    ia64::Memory memory(0x10000, true);
    const std::array<uint8_t,16> sentinel{{0x19,0x28,0x37,0x46,0x55,0x64,0x73,0x82,
                                           0x91,0xa0,0xbf,0xce,0xdd,0xec,0xfb,0x0a}};
    memory.loadBuffer(0x2000, sentinel.data(), sentinel.size());
    loongarch64::ISAPlugin cpu;
    const auto fixed = patternRegisters(0x9e3779b97f4a7c15ULL);
    uint64_t seed = 0x123456789abcdef1ULL;
    for (size_t i = 0; i < ops.size(); ++i) {
        const auto& op = ops[i];
        const uint32_t base = word(data, i * 3) & op.mask;
        if (op.format == Format::RRR) {
            for (uint32_t rd = 0; rd < 32; ++rd)
                for (uint32_t rj = 0; rj < 32; ++rj)
                    for (uint32_t rk = 0; rk < 32; ++rk) {
                        runCase(memory, cpu, op, base | rd | (rj << 5) | (rk << 10), fixed);
                        ++exhaustive;
                    }
        }
        if (op.format == Format::S5 || op.format == Format::S6) {
            const unsigned limit = op.format == Format::S5 ? 32 : 64;
            for (unsigned n = 0; n < limit; ++n)
                for (unsigned rj : {0u,3u,4u,6u,31u}) {
                    runCase(memory, cpu, op, base | 31u | (rj << 5) | (n << 10), fixed);
                    ++exhaustive;
                }
        }
        if (op.format == Format::U12) {
            for (unsigned imm : {0u,1u,0x7ffu,0x800u,0xfffu,
                                  1u,2u,4u,8u,16u,32u,64u,128u,256u,512u,1024u,2048u})
                for (unsigned rd : {0u,3u,31u})
                    for (unsigned rj : {0u,3u,31u}) {
                        runCase(memory, cpu, op, base | rd | (rj << 5) | (imm << 10), fixed);
                        ++exhaustive;
                    }
        }
        if (op.format == Format::I20) {
            for (uint32_t imm : {0x80000u,0xfffffu,0u,1u,0x7ffffu})
                for (uint32_t rd : {0u,3u,31u}) {
                    runCase(memory, cpu, op, base | rd | (imm << 5), fixed);
                    ++exhaustive;
                }
        }
        for (unsigned iteration = 0; iteration < 64; ++iteration) {
            std::array<uint64_t,32> regs{};
            for (size_t r = 1; r < 32; ++r) regs[r] = randomValue(seed);
            const uint32_t rd = uint32_t(randomValue(seed) & 31);
            const uint32_t rj = uint32_t(randomValue(seed) & 31);
            const uint32_t rk = uint32_t(randomValue(seed) & 31);
            const uint32_t imm = uint32_t(randomValue(seed));
            uint32_t raw = base | rd;
            if (op.format != Format::I20) raw |= rj << 5;
            if (op.format == Format::RRR) raw |= rk << 10;
            else if (op.format == Format::S5) raw |= (imm & 31) << 10;
            else if (op.format == Format::S6) raw |= (imm & 63) << 10;
            else if (op.format == Format::I20) raw |= (imm & 0xfffff) << 5;
            else raw |= (imm & 0xfff) << 10;
            runCase(memory, cpu, op, raw, regs);
            ++randomized;
        }
    }
    // Register shift counts with high bits and width boundaries.
    for (size_t i = 0; i < ops.size(); ++i) {
        const auto id = ops[i].id;
        if (id != Id::SllW && id != Id::SrlW && id != Id::SraW &&
            id != Id::SllD && id != Id::SrlD && id != Id::SraD &&
            id != Id::RotrW && id != Id::RotrD) continue;
        for (unsigned n = 0; n < 64; ++n) {
            auto regs = fixed;
            regs[30] = 0xffff000000000000ULL | n;
            runCase(memory, cpu, ops[i], ops[i].value | 31u | (6u << 5) | (30u << 10), regs);
            ++exhaustive;
        }
        for (uint64_t n : {32ULL,33ULL,63ULL,64ULL,65ULL,0x8000000000000000ULL,~0ULL}) {
            auto regs = fixed;
            regs[30] = n;
            runCase(memory, cpu, ops[i], ops[i].value | 31u | (6u << 5) | (30u << 10), regs);
            ++exhaustive;
        }
    }
    // The canonical NOP executes through ANDI.
    cpu.reset();
    cpu.la64State().setPC(0x1000);
    cpu.la64State().writeGR(7, 0xfedcba9876543210ULL);
    const auto nop = little(0x03400000u);
    memory.loadBuffer(0x1000, nop.data(), 4);
    check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
          cpu.getPC() == 0x1004 && cpu.retiredInstructions() == 1 &&
          cpu.la64State().readGR(7) == 0xfedcba9876543210ULL, "canonical ANDI NOP");
    check(loongarch64::decodeInstruction(0x03400000u).instruction.id == Id::Andi, "NOP is ANDI");
    std::array<uint8_t,16> after{};
    memory.Read(0x2000, after.data(), after.size());
    check(after == sentinel, "integer operations preserve memory");
}

void constantTests(const std::vector<uint8_t>& data) {
    ia64::Memory memory(0x10000, true);
    loongarch64::ISAPlugin cpu;
    std::vector<uint64_t> values = {0,~uint64_t{0},0x80000000ULL,0x8000000000000000ULL,
        0x0123456789abcdefULL,0xfedcba9876543210ULL,0xaaaaaaaaaaaaaaaaULL,0x5555555555555555ULL};
    uint64_t seed = 0xdeadbeef12345678ULL;
    for (unsigned i = 0; i < 128; ++i) values.push_back(randomValue(seed));
    for (uint64_t target : values) {
        cpu.reset(); cpu.la64State().setPC(0x1000);
        cpu.la64State().writeGR(13, ~target);
        const uint32_t ins[] = {
            0x14000000u | (uint32_t((target >> 12) & 0xfffff) << 5) | 13u,
            0x03800000u | (uint32_t(target & 0xfff) << 10) | (13u << 5) | 13u,
            0x16000000u | (uint32_t((target >> 32) & 0xfffff) << 5) | 13u,
            0x03000000u | (uint32_t(target >> 52) << 10) | (13u << 5) | 13u
        };
        const uint64_t low = target & 0xffffffffULL;
        const uint64_t mid = (target & 0xfffff00000000ULL) | low;
        const uint64_t intermediate[] = {sx32(low & ~uint64_t{0xfff}),sx32(low),
            (target & (uint64_t{1} << 51)) ? mid | 0xfff0000000000000ULL : mid,target};
        for (size_t j = 0; j < 4; ++j) {
            auto b = little(ins[j]); memory.loadBuffer(0x1000 + j*4, b.data(), 4);
            check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE, "constant step");
            check(cpu.la64State().readGR(13) == intermediate[j], "constant intermediate");
        }
    }
    // Source and destination differ for LU52I.D, including r0.
    const auto& op = ops.back();
    auto regs = patternRegisters(0x1234);
    runCase(memory, cpu, op, (word(data, 31*3) & op.mask) | (0x800u << 10) | (6u << 5) | 31u, regs);
}

void pcTests() {
    for (Id id : {Id::Pcaddi, Id::Pcaddu12i, Id::Pcaddu18i, Id::Pcalau12i}) {
        for (uint64_t pc : {0ULL, 0xffcULL, 0x1004ULL, 0x8000000000000000ULL,
                            0xfffffffffffffffcULL}) {
            for (int64_t imm : {-524288LL,-1LL,0LL,1LL,524287LL}) {
                check(loongarch64::pcRelativeAddress(id, pc, imm) ==
                      expected(id, 0, 0, imm, 0, pc), "full-width PC-relative arithmetic");
            }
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
    ia64::Memory memory(0x20000, true);
    memory.loadBuffer(0x10000, fixture.data(), fixture.size());
    loongarch64::ISAPlugin cpu;
    std::vector<Event> trace;
    for (size_t i = 0; i < 96; ++i) {
        for (unsigned scenario = 0; scenario < 4; ++scenario) {
            cpu.reset();
            auto& state = cpu.la64State();
            const uint64_t pc = 0x10000 + i * 4;
            state.setPC(pc);
            for (uint64_t r = 1; r < 32; ++r)
                state.writeGR(r, 0x80000000a5a50000ULL ^ (r * 0x9e3779b97f4a7c15ULL));
            const uint64_t sources[] = {0x8000000000000001ULL,0x1234567880000000ULL,
                                        0xaaaaaaaa55555555ULL,~uint64_t{0}};
            const uint64_t counts[] = {0,0xffff00000000003fULL,0x1000000000000020ULL,~uint64_t{0}};
            state.writeGR(30, sources[scenario]);
            state.writeGR(29, counts[scenario]);
            state.writeGR(1, sources[scenario]);
            check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE, "reference probe step");
            Event event{};
            event.pc = pc;
            event.raw = word(fixture, i);
            event.next = cpu.getPC();
            for (size_t r = 0; r < 32; ++r) event.regs[r] = state.readGR(r);
            trace.push_back(event);
        }
    }
    traceFile(std::filesystem::path(LA64_PHASE4_EVIDENCE_DIR) / "guide-probe.tsv", trace);
}
constexpr std::array<uint64_t,8> transformed{{
    0xfedcbe9af7557214ULL,0xfedcba9af6d5ba7fULL,0xfedcba9af655b27eULL,0xfedcbe9af7d5ba6dULL,
    0xfedcbe9af755b26cULL,0xfedcba9afed5ba5fULL,0xfedcba9afe55b25eULL,0xfedcbe9affd5ba4dULL
}};
void verifyOutput(VM& vm, uint64_t base) {
    check(vm.readGR(7) == 0x6e47802c2c7c234bULL, "independent checksum");
    check(vm.readGR(3) == base + 0x4000 && vm.readGR(4) == base + 0x2000 &&
          vm.readGR(13) == 0x0123456789abcdefULL, "relocated pointers and constant");
    auto array = read(vm.getMemory(), base + 0x2008, 64);
    for (size_t i = 0; i < 8; ++i) {
        uint64_t v = 0;
        for (unsigned b = 0; b < 8; ++b) v |= uint64_t(array[8*i+b]) << (8*b);
        check(v == transformed[i], "independent transformed array");
    }
    auto page = read(vm.getMemory(), base + 0x2000, 4096);
    bool sentinel = true;
    for (size_t i = 0; i < page.size(); ++i)
        if (i < 8 || i >= 72) sentinel &= page[i] == uint8_t(0x91 + 13*i);
    check(sentinel, "data sentinels");
    auto stack = read(vm.getMemory(), base + 0x3000, 4096);
    sentinel = true;
    for (size_t i = 0; i < stack.size(); ++i)
        if (i < 4088) sentinel &= stack[i] == uint8_t(0x25 + 5*i);
    check(sentinel, "stack sentinels");
}
void production(const std::vector<uint8_t>& program) {
    const std::filesystem::path evidence(LA64_PHASE4_EVIDENCE_DIR);
    std::filesystem::create_directories(evidence);
    std::vector<uint8_t> firstMemory;
    std::vector<Event> firstTrace;
    uint64_t firstLink = 0;
    for (uint64_t base : {0x10000ULL,0x20000ULL}) {
        const std::string tag = base == 0x10000 ? "10000" : "20000";
        VM vm(0x100000, 1, "LA64");
        prepare(vm, program, base);
        stateFile(evidence / ("guide-" + tag + "-initial-state.txt"), vm, false);
        save(evidence / ("guide-" + tag + "-initial-memory.bin"), read(vm.getMemory(), base+0x2000, 8192));
        const uint64_t done = base + program.size();
        auto trace = run(vm, done);
        check(plugin(vm).retiredInstructions() == trace.size() &&
              vm.getCyclesExecuted() == trace.size(), "production retirement count");
        verifyOutput(vm, base);
        std::array<bool,32> seen{};
        for (const auto& e : trace) {
            const auto id = loongarch64::decodeInstruction(e.raw).instruction.id;
            for (size_t i = 0; i < ops.size(); ++i) if (id == ops[i].id) seen[i] = true;
        }
        check(std::all_of(seen.begin(), seen.end(), [](bool x){ return x; }), "all 32 instructions executed");
        traceFile(evidence / ("guide-" + tag + "-trace.tsv"), trace);
        auto finalMemory = read(vm.getMemory(), base+0x2000, 8192);
        save(evidence / ("guide-" + tag + "-final-memory.bin"), finalMemory);
        stateFile(evidence / ("guide-" + tag + "-final-state.txt"), vm, true);
        std::cout << "Placement " << tag << " retired " << trace.size() << " checksum " << std::hex
                  << vm.readGR(7) << std::dec << '\n';
        if (base == 0x20000) {
            check(trace.size() == firstTrace.size() &&
                  std::equal(finalMemory.begin(), finalMemory.end() - 8, firstMemory.begin()),
                  "relocated memory and count");
            uint64_t savedLink = 0, originalSavedLink = 0;
            for (unsigned b = 0; b < 8; ++b) {
                savedLink |= uint64_t(finalMemory[8192 - 8 + b]) << (8*b);
                originalSavedLink |= uint64_t(firstMemory[8192 - 8 + b]) << (8*b);
            }
            check(savedLink == vm.readGR(1) && originalSavedLink == firstLink,
                  "stack retains the relocated link address");
            check(vm.readGR(1) == firstLink + 0x10000, "relocated link");
            for (size_t i = 0; i < trace.size(); ++i)
                check(trace[i].pc == firstTrace[i].pc + 0x10000 &&
                      trace[i].next == firstTrace[i].next + 0x10000 &&
                      trace[i].raw == firstTrace[i].raw, "relocated instruction path");
            continue;
        }
        firstMemory = finalMemory; firstTrace = trace; firstLink = vm.readGR(1);
        // Select instruction boundaries from the observed production trace.
        std::vector<size_t> points;
        auto select = [&](Id id, bool after) {
            for (size_t i = 0; i < trace.size(); ++i)
                if (loongarch64::decodeInstruction(trace[i].raw).instruction.id == id) {
                    points.push_back(i + (after ? 1 : 0)); return;
                }
            throw std::runtime_error("Missing checkpoint instruction");
        };
        select(Id::Lu12iW, false); select(Id::Lu12iW, true); select(Id::Ori, true);
        select(Id::Lu32iD, true); select(Id::Lu52iD, true);
        select(Id::SllW, false); select(Id::RotrW, false); select(Id::Pcalau12i, true);
        size_t stores = 0, transformedStore = 0;
        for (size_t i = 0; i < trace.size(); ++i)
            if (!trace[i].stored.empty() && ++stores == 9) { transformedStore = i; break; }
        check(stores == 9, "first transformed store found");
        points.push_back(transformedStore); points.push_back(transformedStore + 1);
        select(Id::BL, true);
        points.back() += 2; // Inside the helper, after the link is saved on the stack.
        points.push_back(trace.size() - 1);
        for (size_t point : points) {
            VM source(0x100000, 1, "LA64");
            prepare(source, program, base);
            for (size_t i = 0; i < point; ++i) check(source.step(), "advance to checkpoint");
            auto snapshot = source.captureVMSnapshot();
            std::string error;
            const auto disk = evidence / "after-transformed-store.vmckpt";
            const bool diskPoint = point == transformedStore + 1;
            if (diskPoint) check(source.writeDiagnosticCheckpoint(disk.string(), "loongarch4", &error),
                                 "write disk checkpoint");
            const auto tail = run(source, done);
            check(tail == std::vector<Event>(trace.begin() + point, trace.end()), "original continuation");
            source.writeGR(7, 0xbadbadbadbadbadULL);
            const std::array<uint8_t,8> scribble{{1,2,3,4,5,6,7,8}};
            source.getMemory().Write(base+0x2008, scribble.data(), scribble.size());
            VM replay(0x100000, 1, "LA64");
            prepare(replay, program, base);
            check(replay.restoreVMSnapshot(snapshot), "restore into fresh VM");
            check(run(replay, done) == tail, "deterministic trace replay");
            check(plugin(replay).retiredInstructions() == trace.size() &&
                  replay.getCyclesExecuted() == trace.size(), "replay retirement");
            check(read(replay.getMemory(), base+0x2000, 8192) == finalMemory, "replay memory");
            verifyOutput(replay, base);
            if (diskPoint) {
                VM diskReplay(0x100000, 1, "LA64");
                prepare(diskReplay, program, base);
                check(diskReplay.readDiagnosticCheckpoint(disk.string(), "loongarch4", &error),
                      "restore disk checkpoint");
                check(run(diskReplay, done) == tail, "disk continuation");
                verifyOutput(diskReplay, base);
            }
        }
    }
}
void protectionTests() {
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        ia64::Memory memory(0x10000, true);
        const auto pc = little(0x1a000000u | ((scenario == 2 ? 0x7ffffu : 1u) << 5) | 5u);
        const auto access = little((scenario == 1 ? 0x29c00000u : 0x28c00000u) | (5u << 5) | 6u);
        memory.loadBuffer(0x1000, pc.data(), 4);
        memory.loadBuffer(0x1004, access.data(), 4);
        memory.GetMMU().SetPagePermissions(0x1000, ia64::PermissionFlags::READ_EXECUTE);
        memory.GetMMU().SetPagePermissions(0x2000, scenario == 1 ? ia64::PermissionFlags::READ :
                                                          ia64::PermissionFlags::READ_WRITE);
        loongarch64::ISAPlugin cpu;
        cpu.la64State().setPC(0x1000);
        cpu.la64State().writeGR(6, 0x12345678);
        check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE, "address construction succeeds");
        check(cpu.la64State().readGR(5) == (scenario == 2 ? 0x80000000ULL : 0x2000ULL),
              "constructed address");
        const auto before = read(memory, 0x2000, 8);
        auto result = cpu.stepDetailed(memory);
        if (scenario == 0) check(result.disposition == loongarch64::StepDisposition::Retired,
                                 "readable NX data load");
        else {
            check(result.disposition == loongarch64::StepDisposition::Fault && result.fault &&
                  cpu.getPC() == 0x1004 && cpu.retiredInstructions() == 1 &&
                  cpu.la64State().readGR(6) == 0x12345678 &&
                  read(memory, 0x2000, 8) == before, "protected access rejects without retirement");
        }
    }
}
} // namespace
int main() {
    try {
        std::filesystem::create_directories(LA64_PHASE4_EVIDENCE_DIR);
        const auto fixture = bytes(LA64_INTEGER_OPS_PATH);
        decoderTests(fixture);
        referenceProbe(fixture);
        semanticTests(fixture);
        constantTests(fixture);
        pcTests();
        protectionTests();
        production(bytes(LA64_INTEGER_PROGRAM_PATH));
    } catch (const std::exception& error) {
        std::cerr << "FATAL: " << error.what() << '\n';
        return 1;
    }
    std::cout << "LA64 integer qualification checks: " << checks
              << ", exhaustive cases: " << exhaustive << ", randomized cases: " << randomized
              << ", semantic cases: " << cases << ", failures: 0\n";
}
