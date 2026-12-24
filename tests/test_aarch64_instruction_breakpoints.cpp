#include "aarch64/AArch64ISAPlugin.h"
#include "aarch64/AArch64ExecutionSnapshot.h"
#include "memory.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace aarch64;
namespace {
unsigned checks = 0, failures = 0;
void check(bool ok, const char* expr, int line) {
    ++checks;
    if (!ok) { ++failures; std::cerr << line << " " << expr << '\n'; }
}
#define CHECK(x) check(bool(x), #x, __LINE__)
constexpr uint64_t MDE = 1ull << 15, KDE = 1ull << 13;
constexpr uint32_t NOP = 0xd503201f, ERET = 0xd69f03e0;
constexpr uint32_t ADD = 0x910004a5; // add x5, x5, #1
constexpr uint32_t msr(unsigned crn, unsigned crm, unsigned op, unsigned rt) {
    return 0xd5100000u | crn << 12 | crm << 8 | op << 5 | rt;
}
constexpr uint32_t mrs(unsigned crn, unsigned crm, unsigned op, unsigned rt) {
    return msr(crn, crm, op, rt) | 0x00280000u;
}
struct Machine {
    ia64::Memory ram{0x10000, false};
    AArch64ISAPlugin plugin{0x1000, ExceptionLevel::EL1};
    Cpu& cpu() { return plugin.cpu(); }
    void put(uint64_t a, uint32_t w) { ram.write<uint32_t>(a, w); }
    void setup() {
        cpu().setPstate(5);
        cpu().setVbarEl1(0x2000);
        cpu().writeX(1, 0x1010);
        cpu().writeX(2, 7); // E, PMC[EL0,EL1]
        cpu().writeX(3, 0);
        cpu().writeX(4, MDE | KDE);
        put(0x1000, msr(0,0,4,1)); // DBGBVR0
        put(0x1004, msr(0,0,5,2)); // DBGBCR0
        put(0x1008, msr(1,0,4,3)); // OSLAR
        put(0x100c, msr(0,2,2,4)); // MDSCR
        put(0x1010, ADD);
        put(0x1014, NOP);
        for (uint64_t v : {0x2200ull, 0x2400ull}) {
            put(v, mrs(5,2,0,6)); // ESR_EL1
            put(v+4, mrs(4,0,1,7)); // ELR_EL1
            put(v+8, mrs(4,0,0,8)); // SPSR_EL1
            put(v+12, msr(0,0,5,31)); // disable comparator
            put(v+16, ERET);
        }
    }
    RunOutcome run(unsigned n) { return cpu().run(ram, n); }
};
void matrix() {
    for (unsigned el : {0u, 1u}) for (unsigned d : {0u, 1u})
    for (unsigned enables = 0; enables < 4; ++enables)
    for (unsigned lock = 0; lock < 3; ++lock)
    for (unsigned pmc = 0; pmc < 4; ++pmc) {
        Machine m;
        auto state = m.cpu().debugState();
        state.setLockState(lock == 1, lock == 2);
        state.setMdscr((enables & 1 ? MDE : 0) | (enables & 2 ? KDE : 0));
        CHECK(state.setBreakpoint(1, 0x1000, AArch64DebugState::kBcrBas | (pmc << 1) | 1));
        CHECK(m.cpu().setDebugState(state));
        m.cpu().setPstate((el ? 5u : 0u) | (d << 9));
        m.cpu().setVbarEl1(0x2000);
        m.put(0x1000, ADD);
        auto r = m.run(1);
        bool hit = (enables & 1) && !lock && (pmc & (1u << el)) &&
                   (!el || ((enables & 2) && !d));
        CHECK(r.fault == Fault::None);
        CHECK(r.instructionsRetired == (hit ? 0u : 1u));
        CHECK(m.cpu().readX(5) == (hit ? 0u : 1u));
        if (hit) {
            CHECK(m.cpu().pc() == (el ? 0x2200u : 0x2400u));
            CHECK(m.cpu().esrEl1() == (((el ? 0x31u : 0x30u) << 26) | (1u << 25) | 0x22u));
            CHECK(m.cpu().elrEl1() == 0x1000);
            CHECK(m.cpu().spsrEl1() == ((el ? 5u : 0u) | (d << 9)));
            CHECK(m.cpu().pstate() == 0x3c5);
        }
    }
}
void matching() {
    for (unsigned scenario = 0; scenario < 9; ++scenario) {
        Machine m;
        auto s = m.cpu().debugState();
        CHECK(!s.setBreakpoint(0, 0x1002, AArch64DebugState::kBcrBas | 3));
        s.setLockState(false, false);
        s.setMdscr(MDE | KDE);
        const uint32_t c = AArch64DebugState::kBcrBas | 7;
        CHECK(s.setBreakpoint(0, scenario == 1 ? 0x1004 : 0x1000,
                              scenario == 2 ? c & ~1u : c));
        CHECK(s.setBreakpoint(1, scenario == 3 ? 0x1000 : 0x1004,
                              scenario == 4 ? c : scenario == 5 ? c | (1u << 20) :
                              scenario == 6 ? (c & ~4u) | (2u << 20) :
                              scenario == 7 ? c | (1u << 14) :
                              scenario == 8 ? c | (2u << 14) : c));
        m.cpu().setDebugState(s);
        m.cpu().setPstate(5);
        m.cpu().setVbarEl1(0x2000);
        m.put(0x1000, ADD);
        auto r = m.run(1);
        // Scenario 5 has an ordinary match and an adjacent linked address.
        // Context comparator 1 is inactive for EL1 (PMC selects EL0).
        bool hit = scenario != 1 && scenario != 2;
        CHECK(r.fault == Fault::None && r.instructionsRetired == (hit ? 0u : 1u));
    }
    for (unsigned type : {1u,2u,3u}) {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, type == 1 ? 0x1000 : 42,
                              AArch64DebugState::kBcrBas | 5 | (type << 20)));
        m.cpu().setDebugState(s); m.cpu().setPstate(5); m.put(0x1000, ADD);
        auto r = m.run(1);
        // BT=1 with an invalid/non-context LBN is disabled by the bounded
        // profile. BT=2 compares the context value and does not match here.
        // BT=3 participates only in linked matches. None is a standalone hit.
        CHECK(r.fault == Fault::None && r.instructionsRetired == 1);
        CHECK(m.cpu().pc() == 0x1004 && m.cpu().readX(5) == 1);
    }
    // A failed fetch precedes comparison.
    Machine m;
    auto s = m.cpu().debugState();
    s.setLockState(false, false); s.setMdscr(MDE | KDE);
    CHECK(s.setBreakpoint(0, 0x10000, AArch64DebugState::kBcrBas | 3));
    m.cpu().setDebugState(s); m.cpu().setPstate(5); m.cpu().setPc(0x10000);
    CHECK(m.run(1).fault == Fault::InvalidFetch);
    // A translated instruction fetch fault also wins over a matching address.
    m.cpu().setPc(0x10000);
    m.cpu().setSctlrEl1(m.cpu().sctlrEl1() | 1);
    auto r = m.run(1);
    CHECK(r.fault == Fault::None && r.instructionsRetired == 0);
    CHECK((m.cpu().esrEl1() >> 26) == 0x21 && m.cpu().farEl1() == 0x10000);
}
void lifecycle(bool lower) {
    Machine m;
    m.setup();
    auto r = m.run(4);
    CHECK(r.instructionsRetired == 4 && m.cpu().pc() == 0x1010);
    if (lower) m.cpu().setPstate(0x200); // EL0 D does not mask EL1 debug
    auto compare = [&](unsigned steps) {
        std::vector<uint8_t> snap, a, b;
        std::string error;
        CHECK(AArch64ExecutionSnapshot::capture(m.plugin, m.ram, snap, &error));
        Machine restored;
        CHECK(AArch64ExecutionSnapshot::restore(restored.plugin, restored.ram, snap, &error));
        auto x = m.run(steps), y = restored.run(steps);
        CHECK(x.fault == y.fault && x.instructionsRetired == y.instructionsRetired);
        CHECK(AArch64ExecutionSnapshot::capture(m.plugin, m.ram, a, &error));
        CHECK(AArch64ExecutionSnapshot::capture(restored.plugin, restored.ram, b, &error));
        CHECK(a == b);
        return x;
    };
    r = compare(1);
    CHECK(r.instructionsRetired == 0 && m.cpu().readX(5) == 0);
    CHECK(m.cpu().pc() == (lower ? 0x2400u : 0x2200u));
    CHECK(m.cpu().elrEl1() == 0x1010);
    CHECK(m.cpu().spsrEl1() == (lower ? 0x200u : 5u));
    r = compare(3);
    CHECK(r.instructionsRetired == 3 && m.cpu().readX(7) == 0x1010);
    CHECK(m.cpu().readX(6) == (((lower ? 0x30u : 0x31u) << 26) | (1u<<25) | 0x22));
    CHECK(m.cpu().readX(8) == (lower ? 0x200u : 5u));
    r = compare(1); // disable comparator, snapshot immediately before ERET
    CHECK(r.instructionsRetired == 1);
    r = compare(3); // ERET, ADD, NOP
    CHECK(r.instructionsRetired == 3 && m.cpu().pc() == 0x1018 && m.cpu().readX(5) == 1);
}
void repeat() {
    Machine m; m.setup();
    m.put(0x220c, NOP); m.put(0x2210, ERET);
    CHECK(m.run(4).instructionsRetired == 4);
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
        CHECK(m.run(5).instructionsRetired == 5 && m.cpu().pc() == 0x1010);
        CHECK(m.cpu().readX(5) == 0);
    }
}
void pluginLifecycle() {
    Machine m; m.setup();
    for (unsigned i = 0; i < 4; ++i)
        CHECK(m.plugin.step(m.ram) == ia64::ISAExecutionResult::CONTINUE);
    CHECK(m.cpu().pc() == 0x1010);
    CHECK(m.plugin.step(m.ram) == ia64::ISAExecutionResult::CONTINUE);
    CHECK(m.cpu().pc() == 0x2200 && m.cpu().readX(5) == 0);
    for (unsigned i = 0; i < 5; ++i)
        CHECK(m.plugin.step(m.ram) == ia64::ISAExecutionResult::CONTINUE);
    CHECK(m.cpu().pc() == 0x1010 && m.cpu().readX(5) == 0);
    CHECK(m.plugin.step(m.ram) == ia64::ISAExecutionResult::CONTINUE);
    CHECK(m.cpu().pc() == 0x1014 && m.cpu().readX(5) == 1);
    Machine split; split.setup();
    for (unsigned i = 0; i < 5; ++i) {
        auto decoded = split.plugin.decode(split.ram);
        CHECK(decoded.valid);
        CHECK(split.plugin.execute(split.ram, decoded) == ia64::ISAExecutionResult::CONTINUE);
    }
    CHECK(split.cpu().pc() == 0x2200 && split.cpu().readX(5) == 0);
}
}
int main(int argc, char** argv) {
    matrix(); matching(); lifecycle(false); lifecycle(true); repeat(); pluginLifecycle();
    for (int i = 1; i < argc; ++i) {
        std::ifstream input(argv[i], std::ios::binary);
        CHECK(input.good());
        std::vector<uint8_t> record((std::istreambuf_iterator<char>(input)),
                                    std::istreambuf_iterator<char>());
        CHECK(record.size() == 400 || record.size() == 488);
        AArch64ISAPlugin restored;
        CHECK(restored.deserialize_state(record));
        CHECK(restored.serialize_state() == record);
    }
    std::cout << "Instruction breakpoint checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
