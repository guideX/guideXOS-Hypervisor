#include "aarch64/AArch64ISAPlugin.h"
#include "aarch64/AArch64ExecutionSnapshot.h"
#include "memory.h"
#include <cstdint>
#include <iostream>
#include <vector>

using namespace aarch64;
namespace {
unsigned checks = 0, failures = 0;
void check(bool ok, const char* expr, int line) {
    ++checks;
    if (!ok) { ++failures; std::cerr << line << " " << expr << '\n'; }
}
#define CHECK(x) check(bool(x), #x, __LINE__)

// A64 system-register instruction fields, independently checked against Arm encodings.
constexpr uint32_t insn(bool read, unsigned crn, unsigned crm, unsigned op2, unsigned rt) {
    return (read ? 0xd5300000u : 0xd5100000u) |
           (crn << 12) | (crm << 8) | (op2 << 5) | rt;
}
struct Machine {
    ia64::Memory ram{0x10000, false};
    AArch64ISAPlugin plugin{0x1000, ExceptionLevel::EL1};
    Cpu& cpu() { return plugin.cpu(); }
    RunOutcome run(uint32_t word, uint64_t source = 0) {
        uint8_t b[4] = {uint8_t(word), uint8_t(word >> 8), uint8_t(word >> 16), uint8_t(word >> 24)};
        ram.Write(0x1000, b, 4);
        cpu().setPc(0x1000);
        cpu().writeX(1, source);
        return cpu().run(ram, 1);
    }
    void write(unsigned n, unsigned m, unsigned op, uint64_t value) {
        auto r = run(insn(false, n, m, op, 1), value);
        CHECK(r.fault == Fault::None && r.instructionsRetired == 1 && cpu().pc() == 0x1004);
    }
    uint64_t read(unsigned n, unsigned m, unsigned op) {
        auto r = run(insn(true, n, m, op, 2));
        CHECK(r.fault == Fault::None && r.instructionsRetired == 1 && cpu().pc() == 0x1004);
        return cpu().readX(2);
    }
};
void decoding() {
    CHECK(insn(false, 0, 2, 2, 1) == 0xd5100241u);
    CHECK(insn(true, 0, 2, 2, 1) == 0xd5300241u);
    for (unsigned op = 4; op <= 7; ++op) for (unsigned i = 0; i < 16; ++i)
        for (bool read : {false, true}) {
            auto d = Cpu::decodeWord(insn(read, 0, i, op, 31), 0x1000);
            CHECK(d.valid && d.op == (read ? Op::Mrs : Op::Msr));
            CHECK(d.sysOp0 == 2 && d.sysOp1 == 0 && d.sysCrn == 0 &&
                  d.sysCrm == i && d.sysOp2 == op && d.rd == 31);
        }
    // Literal words from LLVM's Armv8-A assembler.
    struct Sample { uint32_t word; unsigned crn, crm, op2, rt; Op op; };
    for (const auto& sample : {
        Sample{0xd5300241,0,2,2,1,Op::Mrs}, Sample{0xd5100241,0,2,2,1,Op::Msr},
        Sample{0xd5300082,0,0,4,2,Op::Mrs}, Sample{0xd5100182,0,1,4,2,Op::Msr},
        Sample{0xd53001a3,0,1,5,3,Op::Mrs}, Sample{0xd51000a3,0,0,5,3,Op::Msr},
        Sample{0xd53001c4,0,1,6,4,Op::Mrs}, Sample{0xd51000c4,0,0,6,4,Op::Msr},
        Sample{0xd53000e5,0,0,7,5,Op::Mrs}, Sample{0xd51001e5,0,1,7,5,Op::Msr},
        Sample{0xd510109f,1,0,4,31,Op::Msr}, Sample{0xd5301186,1,1,4,6,Op::Mrs},
        Sample{0xd5301387,1,3,4,7,Op::Mrs}, Sample{0xd5101387,1,3,4,7,Op::Msr}}) {
        const auto d = Cpu::decodeWord(sample.word, 0);
        CHECK(d.valid && d.op == sample.op && d.sysOp0 == 2 && d.sysOp1 == 0 &&
              d.sysCrn == sample.crn && d.sysCrm == sample.crm &&
              d.sysOp2 == sample.op2 && d.rd == sample.rt);
    }
    CHECK(Cpu::decodeWord(0xd5380501u, 0).op == Op::Mrs);
    CHECK(Cpu::decodeWord(0xd518105fu, 0).op == Op::Msr);
}
void semantics() {
    Machine m;
    CHECK(m.read(1, 1, 4) == 10);
    m.write(1, 0, 4, 0);
    CHECK(m.read(1, 1, 4) == 8);
    m.write(1, 3, 4, 1);
    CHECK(m.read(1, 3, 4) == 1);
    m.write(1, 3, 4, 0);
    CHECK(m.read(1, 3, 4) == 0);
    m.write(0, 2, 2, 0x205040);
    CHECK(m.read(0, 2, 2) == 0x1000); // TDA is read-only when unlocked.
    m.write(1, 0, 4, 1);
    m.write(0, 2, 2, 0x205040);
    CHECK(m.read(0, 2, 2) == 0x205040);
    m.write(0, 2, 2, 0);
    for (unsigned i = 0; i < 2; ++i) {
        m.write(0, i, 4, 0x12345000 + 0x1000 * i);
        m.write(0, i, 6, 0x23456000 + 0x1000 * i);
        m.write(0, i, 5, 0x1e7);
        m.write(0, i, 7, 0x1fff);
    }
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(m.read(0, i, 4) == 0x12345000 + 0x1000 * i);
        CHECK(m.read(0, i, 6) == 0x23456000 + 0x1000 * i);
        CHECK(m.read(0, i, 5) == 0x1e7);
        CHECK(m.read(0, i, 7) == 0x1fff);
    }
    m.write(0, 1, 5, 0x200000);
    m.write(0, 1, 4, 0x123456789abcdef0ull);
    CHECK(m.read(0, 1, 4) == 0x9abcdef0u);
    m.write(0, 0, 6, UINT64_MAX);
    CHECK(m.read(0, 0, 6) == UINT64_MAX - 3);
    m.write(0, 0, 7, UINT64_MAX);
    CHECK(m.read(0, 0, 7) == AArch64DebugState::kWcrMask);
    auto r = m.run(insn(false, 0, 2, 2, 31));
    CHECK(r.instructionsRetired == 1);
    CHECK(m.read(0, 2, 2) == 0);
    r = m.run(insn(true, 0, 2, 2, 31));
    CHECK(r.instructionsRetired == 1 && m.cpu().pc() == 0x1004);
    const auto before = m.plugin.serialize_state();
    r = m.run(insn(false, 0, 2, 2, 1), 0x8000);
    CHECK(r.fault == Fault::None && r.instructionsRetired == 1 && m.cpu().pc() == 0x1004);
    CHECK(m.read(0, 2, 2) == 0x8000);
    m.write(0, 2, 2, 0);
    m.cpu().writeX(2, 0);
    m.cpu().setPc(0x1004);
    m.cpu().writeX(1, 0);
    CHECK(m.plugin.serialize_state() == before);
    r = m.run(insn(false, 0, 0, 5, 1), 0x200000);
    CHECK(r.fault == Fault::UnsupportedFeature && r.instructionsRetired == 0);
    m.cpu().setPc(0x1004);
    m.cpu().writeX(1, 0);
    CHECK(m.plugin.serialize_state() == before);
    for (uint32_t word : {insn(true, 0, 2, 4, 2), insn(true, 1, 0, 4, 2),
                          insn(false, 1, 1, 4, 1)}) {
        r = m.run(word);
        CHECK(r.fault == Fault::None && r.instructionsRetired == 0);
        CHECK(m.cpu().elrEl1() == 0x1000 && (m.cpu().esrEl1() >> 26) == 0);
        CHECK(m.cpu().debugState().breakpoint(0).value == 0x12345000);
    }
    m.cpu().setPstate(0);
    r = m.run(insn(true, 0, 2, 2, 2));
    CHECK(r.instructionsRetired == 0 && m.cpu().elrEl1() == 0x1000);
    CHECK((m.cpu().esrEl1() >> 26) == 0);
}
void snapshots() {
    Machine a, b;
    auto legacy = a.plugin.serialize_state();
    CHECK(legacy.size() == 400);
    CHECK(b.plugin.deserialize_state(legacy) && b.cpu().debugState().isReset());
    a.write(0, 1, 4, 0x4000);
    a.write(0, 1, 7, 0x1fff);
    a.write(0, 2, 2, 0x1000);
    a.write(1, 0, 4, 0);
    auto saved = a.plugin.serialize_state();
    CHECK(saved.size() == 488);
    CHECK(b.plugin.deserialize_state(saved));
    CHECK(b.plugin.serialize_state() == saved);
    CHECK(a.read(0, 1, 4) == b.read(0, 1, 4));
    CHECK(a.read(0, 1, 7) == b.read(0, 1, 7));
    CHECK(a.read(0, 2, 2) == b.read(0, 2, 2));
    CHECK(a.read(1, 1, 4) == b.read(1, 1, 4));
    CHECK(a.plugin.serialize_state() == b.plugin.serialize_state());
    std::vector<uint8_t> envelope;
    std::string error;
    CHECK(AArch64ExecutionSnapshot::capture(a.plugin, a.ram, envelope, &error));
    CHECK(AArch64ExecutionSnapshot::restore(b.plugin, b.ram, envelope, &error));
    CHECK(a.plugin.serialize_state() == b.plugin.serialize_state());
    // Resume the same guest instruction stream from a CPU + RAM envelope.
    const uint32_t stream[] = {insn(true, 0, 1, 4, 3), insn(false, 0, 0, 6, 3),
                               insn(true, 0, 0, 6, 4)};
    a.cpu().setPc(0x2000);
    for (unsigned i = 0; i < 3; ++i) a.ram.write<uint32_t>(0x2000 + 4*i, stream[i]);
    CHECK(AArch64ExecutionSnapshot::capture(a.plugin, a.ram, envelope, &error));
    CHECK(AArch64ExecutionSnapshot::restore(b.plugin, b.ram, envelope, &error));
    const auto ar = a.cpu().run(a.ram, 3);
    const auto br = b.cpu().run(b.ram, 3);
    CHECK(ar.instructionsRetired == 3 && br.instructionsRetired == 3);
    CHECK(a.cpu().readX(4) == 0x4000 && b.cpu().readX(4) == 0x4000);
    CHECK(a.plugin.serialize_state() == b.plugin.serialize_state());
    std::vector<uint8_t> again;
    CHECK(AArch64ExecutionSnapshot::capture(b.plugin, b.ram, again, &error));
    CHECK(AArch64ExecutionSnapshot::capture(a.plugin, a.ram, envelope, &error));
    CHECK(again == envelope);
}
}
int main() {
    decoding(); semantics(); snapshots();
    std::cout << "AArch64 debug register checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
