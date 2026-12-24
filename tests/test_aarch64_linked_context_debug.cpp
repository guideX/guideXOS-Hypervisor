#include "aarch64/AArch64ExecutionSnapshot.h"
#include "aarch64/AArch64ISAPlugin.h"
#include "memory.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

using namespace aarch64;
namespace {
unsigned checks = 0, failures = 0;
void check(bool ok, const char* expr, int line) {
    ++checks;
    if (!ok) { ++failures; std::cerr << line << " " << expr << '\n'; }
}
#define CHECK(x) check(bool(x), #x, __LINE__)

constexpr uint64_t MDE = UINT64_C(1) << 15;
constexpr uint64_t KDE = UINT64_C(1) << 13;
constexpr uint32_t NOP = 0xd503201f;
constexpr uint32_t ERET = 0xd69f03e0;
constexpr uint32_t ADD_X5_X5_1 = 0x910004a5;
constexpr uint32_t LDR_X0_X1_8_PRE = 0xf8408c20;
constexpr uint32_t STR_X0_X1_8_PRE = 0xf8008c20;
constexpr uint32_t LDRB_W0_X1 = 0x39400020;

constexpr uint32_t sysreg(bool read, unsigned op0, unsigned op1,
                          unsigned crn, unsigned crm, unsigned op2,
                          unsigned rt) {
    return 0xd5000000u | (read ? 1u << 21 : 0u) | (op0 << 19) |
           (op1 << 16) | (crn << 12) | (crm << 8) | (op2 << 5) | rt;
}
constexpr uint32_t msr(unsigned op0, unsigned op1, unsigned crn,
                       unsigned crm, unsigned op2, unsigned rt) {
    return sysreg(false, op0, op1, crn, crm, op2, rt);
}
constexpr uint32_t mrs(unsigned op0, unsigned op1, unsigned crn,
                       unsigned crm, unsigned op2, unsigned rt) {
    return sysreg(true, op0, op1, crn, crm, op2, rt);
}
constexpr uint32_t dbgMdscr(unsigned rt) { return msr(2, 0, 0, 2, 2, rt); }
constexpr uint32_t dbgBvr(unsigned i, unsigned rt) { return msr(2, 0, 0, i, 4, rt); }
constexpr uint32_t dbgBcr(unsigned i, unsigned rt) { return msr(2, 0, 0, i, 5, rt); }
constexpr uint32_t dbgWvr(unsigned i, unsigned rt) { return msr(2, 0, 0, i, 6, rt); }
constexpr uint32_t dbgWcr(unsigned i, unsigned rt) { return msr(2, 0, 0, i, 7, rt); }
constexpr uint32_t contextWrite(unsigned rt) { return msr(3, 0, 13, 0, 1, rt); }
constexpr uint32_t contextRead(unsigned rt) { return mrs(3, 0, 13, 0, 1, rt); }
constexpr uint32_t BCR_BAS = 0x1e0;
constexpr uint32_t WCR_BASE(unsigned lsc = 3, unsigned pac = 3,
                            unsigned bas = 0xff) {
    return 1u | (pac << 1) | (lsc << 3) | (bas << 5);
}
constexpr uint32_t linkedContextControl(bool enable = true) {
    return (enable ? 1u : 0u) | (3u << 20);
}
constexpr uint32_t linkedAddressControl(bool enable = true, unsigned link = 1,
                                        unsigned pmc = 3) {
    return (enable ? 1u : 0u) | (pmc << 1) | BCR_BAS |
           (link << 16) | (1u << 20);
}
constexpr uint32_t linkedWatchControl(unsigned lsc = 3, unsigned bas = 0xff,
                                      unsigned link = 1, bool enable = true) {
    return WCR_BASE(lsc, 3, bas) | (link << 16) | (1u << 20) |
           (enable ? 1u : 0u);
}

struct Machine {
    ia64::Memory ram{0x10000, false};
    AArch64ISAPlugin plugin{0x1000, ExceptionLevel::EL1};
    Cpu& cpu() { return plugin.cpu(); }
    void put(uint64_t address, uint32_t word) { ram.write<uint32_t>(address, word); }
    RunOutcome run(uint64_t n) { return cpu().run(ram, n); }
    Fault step() { return cpu().step(ram); }
};

void configureLinkedBreakpoint(Machine& m, uint64_t address,
                               uint32_t activeContext, uint32_t expectedContext,
                               bool addressEnable = true,
                               bool contextEnable = true,
                               unsigned link = 1,
                               unsigned addressPmc = 3,
                               unsigned contextType = 3,
                               unsigned contextExtra = 0) {
    auto state = m.cpu().debugState();
    state.setLockState(false, false);
    state.setMdscr(MDE | KDE);
    state.setBreakpoint(0, address,
        linkedAddressControl(addressEnable, link, addressPmc));
    const uint32_t contextControl = BCR_BAS | (contextType << 20) |
        (contextEnable ? 1u : 0u) | contextExtra;
    state.setBreakpoint(1, expectedContext, contextControl);
    m.cpu().setDebugState(state);
    m.cpu().setContextIdrEl1(activeContext);
    m.cpu().setPstate(5);
    m.cpu().setVbarEl1(0x2000);
    m.put(0x1000, ADD_X5_X5_1);
}

void registerAccess() {
    CHECK(msr(3, 0, 13, 0, 1, 20) == 0xd518d034u);
    CHECK(mrs(3, 0, 13, 0, 1, 6) == 0xd538d026u);
    Machine m;
    CHECK(m.cpu().contextIdrEl1() == 0);
    CHECK(m.plugin.serialize_state().size() == kSerializedStateSize);
    m.put(0x1000, contextRead(1));
    CHECK(m.run(1).instructionsRetired == 1);
    CHECK(m.cpu().readX(1) == 0 && m.cpu().pc() == 0x1004);

    m.cpu().writeX(2, UINT64_C(0xffffeeee12345678));
    m.put(0x1004, contextWrite(2));
    m.cpu().setPc(0x1004);
    CHECK(m.run(1).instructionsRetired == 1);
    CHECK(m.cpu().contextIdrEl1() == 0x12345678u);
    m.put(0x1008, contextRead(3));
    m.cpu().setPc(0x1008);
    CHECK(m.run(1).instructionsRetired == 1);
    CHECK(m.cpu().readX(3) == 0x12345678u);

    m.cpu().writeX(2, UINT64_C(0xffffffff));
    m.put(0x100c, contextWrite(2));
    m.cpu().setPc(0x100c);
    CHECK(m.run(1).instructionsRetired == 1);
    CHECK(m.cpu().contextIdrEl1() == UINT32_MAX);
    m.cpu().writeX(2, UINT64_C(0x100000000));
    m.put(0x1010, contextWrite(2));
    m.cpu().setPc(0x1010);
    CHECK(m.run(1).instructionsRetired == 1);
    CHECK(m.cpu().contextIdrEl1() == 0);

    m.cpu().writeX(2, UINT64_C(0xabcdef0187654321));
    m.put(0x1014, contextWrite(2));
    m.cpu().setPc(0x1014);
    CHECK(m.run(1).instructionsRetired == 1);
    auto record = m.plugin.serialize_state();
    CHECK(record.size() == kSerializedStateV5Size);
    CHECK(record[4] == 5 && record[5] == 0 && record[6] == 0 && record[7] == 0);
    CHECK(record[488] == 0x21 && record[489] == 0x43 &&
          record[490] == 0x65 && record[491] == 0x87);
    CHECK(record[492] == 0 && record[493] == 0 && record[494] == 0 && record[495] == 0);
    CHECK(record == m.plugin.serialize_state());
    AArch64ISAPlugin restored;
    CHECK(restored.deserialize_state(record));
    CHECK(restored.cpu().contextIdrEl1() == 0x87654321u);
    CHECK(restored.serialize_state() == record);
    Cpu copied(m.cpu());
    CHECK(copied.contextIdrEl1() == 0x87654321u);

    m.cpu().reset(0x1000, ExceptionLevel::EL1);
    CHECK(m.cpu().contextIdrEl1() == 0);
    CHECK(m.plugin.serialize_state().size() == kSerializedStateSize);

    for (bool read : {false, true}) {
        Machine lower;
        lower.cpu().setContextIdrEl1(0x55aa);
        lower.cpu().setPstate(0);
        lower.cpu().setVbarEl1(0x2000);
        lower.cpu().writeX(2, 0x9999);
        lower.put(0x1000, read ? contextRead(1) : contextWrite(2));
        const auto result = lower.run(1);
        CHECK(result.fault == Fault::None && result.instructionsRetired == 0);
        CHECK(lower.cpu().contextIdrEl1() == 0x55aa);
        CHECK(lower.cpu().pc() == 0x2400 && lower.cpu().elrEl1() == 0x1000);
        CHECK(lower.cpu().esrEl1() == (1u << 25));
    }
}

void linkedBreakpointMatching() {
    struct Case {
        bool addressMatch;
        bool contextMatch;
        bool addressEnable;
        bool contextEnable;
        unsigned link;
        unsigned contextType;
        bool expected;
    };
    const Case cases[] = {
        {true, true, true, true, 1, 3, true},
        {true, true, true, true, 1, 3, true}, // zero-valued context ID is valid
        {true, false, true, true, 1, 3, false},
        {false, true, true, true, 1, 3, false},
        {false, false, true, true, 1, 3, false},
        {true, true, false, true, 1, 3, false},
        {true, true, true, false, 1, 3, false},
        {true, true, true, true, 0, 3, false},
        {true, true, true, true, 15, 3, false},
        {true, true, true, true, 1, 2, false},
        {true, true, true, true, 1, 1, false},
    };
    unsigned id = 0;
    for (const auto& test : cases) {
        Machine m;
        const uint64_t address = test.addressMatch ? 0x1000 : 0x1004;
        const uint32_t context = id == 1 ? 0u :
            test.contextMatch ? 0x11223344u : 0x55667788u;
        const uint32_t expectedContext = id == 1 ? 0u : 0x11223344u;
        configureLinkedBreakpoint(m, address,
            context, expectedContext, test.addressEnable, test.contextEnable,
            test.link, 3, test.contextType);
        const auto result = m.run(1);
        CHECK(result.fault == Fault::None);
        CHECK(result.instructionsRetired == (test.expected ? 0u : 1u));
        CHECK(m.cpu().readX(5) == (test.expected ? 0u : 1u));
        if (test.expected) {
            CHECK(m.cpu().pc() == 0x2200 && m.cpu().elrEl1() == 0x1000);
            CHECK(m.cpu().esrEl1() == ((0x31u << 26) | (1u << 25) | 0x22u));
            CHECK(m.cpu().spsrEl1() == 5);
        }
        ++id;
    }

    // Linked context control fields do not qualify the pair. The address
    // comparator provides all execution-state qualification.
    {
        Machine m;
        configureLinkedBreakpoint(m, 0x1000, 0x33, 0x33, true, true, 1, 3, 3,
                                  (2u << 14));
        CHECK(m.run(1).instructionsRetired == 0);
        CHECK(m.cpu().pc() == 0x2200);
    }
    // A BT=3 comparator with no linked address or watchpoint is not an event.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, 0x33, BCR_BAS | (3u << 20) | 1u));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x33); m.cpu().setPstate(5);
        m.put(0x1000, ADD_X5_X5_1);
        CHECK(m.run(1).instructionsRetired == 1 && m.cpu().readX(5) == 1);
    }
    // This profile does not implement BCR address/context masks, so the
    // register's RES0 mask bits are ignored on guest writes.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(0, 0x1004, linkedAddressControl()));
        CHECK(s.setBreakpoint(1, 0x33, linkedContextControl(true) | BCR_BAS));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x33); m.cpu().setPstate(5);
        m.cpu().setVbarEl1(0x2000);
        m.cpu().writeX(1, linkedContextControl(true) | BCR_BAS | (8u << 24));
        m.put(0x1000, dbgBcr(1, 1)); m.put(0x1004, ADD_X5_X5_1);
        CHECK(m.run(1).instructionsRetired == 1);
        CHECK(m.cpu().debugState().breakpoint(1).control ==
              (linkedContextControl(true) | BCR_BAS));
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
    }
    // A standalone unlinked context comparator is an independent event source.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, 0, BCR_BAS | (3u << 1) | (2u << 20) | 1u));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0); m.cpu().setPstate(5);
        m.cpu().setVbarEl1(0x2000);
        m.put(0x1000, ADD_X5_X5_1);
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
        CHECK(m.cpu().esrEl1() == ((0x31u << 26) | (1u << 25) | 0x22u));
    }
    // Wrong context value and index zero are never promoted into context units.
    {
        auto s = AArch64DebugState{};
        CHECK(!s.setBreakpoint(0, 0, BCR_BAS | (2u << 20) | 1u));
        CHECK(!s.setBreakpoint(0, 0, BCR_BAS | (3u << 20) | 1u));
        CHECK(!s.setBreakpoint(1, 0x100000000ull,
                               BCR_BAS | (3u << 20) | 1u));
    }
    // Reserved/unsupported BT values are rejected without changing the unit.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false);
        CHECK(s.setBreakpoint(0, 0x1000, linkedAddressControl()));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().writeX(1, BCR_BAS | (4u << 20) | 1u);
        m.put(0x1000, dbgBcr(0, 1));
        const uint32_t before = m.cpu().debugState().breakpoint(0).control;
        const auto result = m.run(1);
        CHECK(result.fault == Fault::UnsupportedFeature && result.instructionsRetired == 0);
        CHECK(m.cpu().debugState().breakpoint(0).control == before);
    }
    // A circular pair of Linked Address comparators is inert, as each target
    // fails the required Linked Context type check.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(0, 0x1000, linkedAddressControl(true, 1)));
        CHECK(s.setBreakpoint(1, 0x1000, linkedAddressControl(true, 0)));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setPstate(5); m.put(0x1000, ADD_X5_X5_1);
        CHECK(m.run(1).instructionsRetired == 1 && m.cpu().readX(5) == 1);
    }
    // Two independently matching address comparators still deliver one event.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(0, 0x1000, BCR_BAS | (3u << 1) | 1u));
        CHECK(s.setBreakpoint(1, 0x1000, BCR_BAS | (3u << 1) | 1u));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
        m.put(0x1000, ADD_X5_X5_1);
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
    }
}

void breakpointControls() {
    for (unsigned el : {0u, 1u}) for (unsigned d : {0u, 1u})
    for (unsigned enables = 0; enables < 4; ++enables)
    for (unsigned lock = 0; lock < 3; ++lock)
    for (unsigned pmc = 0; pmc < 4; ++pmc) {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(lock == 1, lock == 2);
        s.setMdscr((enables & 1u ? MDE : 0) | (enables & 2u ? KDE : 0));
        CHECK(s.setBreakpoint(0, 0x1000, linkedAddressControl(true, 1, pmc)));
        CHECK(s.setBreakpoint(1, 0x77, linkedContextControl(true) | BCR_BAS));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x77);
        m.cpu().setPstate((el ? 5u : 0u) | (d << 9));
        m.cpu().setVbarEl1(0x2000); m.put(0x1000, ADD_X5_X5_1);
        const bool hit = (enables & 1u) && lock == 0 &&
            (pmc & (1u << el)) && (!el || ((enables & 2u) && !d));
        const auto result = m.run(1);
        CHECK(result.fault == Fault::None);
        CHECK(result.instructionsRetired == (hit ? 0u : 1u));
        if (hit) {
            CHECK(m.cpu().pc() == (el ? 0x2200u : 0x2400u));
            CHECK(m.cpu().esrEl1() == (((el ? 0x31u : 0x30u) << 26) |
                                       (1u << 25) | 0x22u));
            CHECK(m.cpu().elrEl1() == 0x1000);
        }
    }
}

void guestBreakpointLifecycle() {
    // Words are from linked-context.s assembled with LLVM for Armv8-A.
    constexpr uint32_t setup[] = {
        0xd510109f, 0xd5033fdf, 0xd2822234, 0xd2844455,
        0x100001f6, 0xd518d034, 0xd5033fdf, 0xd2800037,
        0xf2a00617, 0xd51001b7, 0xd5100194, 0xd5100096,
        0xd2803cf8, 0xf2a00238, 0xd51000b8, 0xd2940019,
        0xd5100259, 0xd5033fdf, 0xd280001c
    };
    constexpr uint32_t target[] = {
        0x910004a5, 0xd538d026, 0x910004e7, 0xd518d034,
        0xd5033fdf, 0x17fffffb
    };
    constexpr uint32_t handler[] = {
        0xd5385210, 0xd5384031, 0xd5384012, 0xd538d033,
        0x9100079c, 0xf100079f, 0x54000081, 0xd518d035,
        0xd5033fdf, 0xd69f03e0, 0xd51000bf, 0xd69f03e0
    };
    Machine m;
    m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
    for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i)
        m.put(0x1000 + i * 4, setup[i]);
    for (unsigned i = 0; i < sizeof(target) / sizeof(target[0]); ++i)
        m.put(0x104c + i * 4, target[i]);
    for (unsigned i = 0; i < sizeof(handler) / sizeof(handler[0]); ++i)
        m.put(0x2200 + i * 4, handler[i]);
    const auto programmed = m.run(sizeof(setup) / sizeof(setup[0]));
    CHECK(programmed.instructionsRetired == sizeof(setup) / sizeof(setup[0]));
    CHECK(m.cpu().contextIdrEl1() == 0x1111);
    CHECK(m.cpu().debugState().breakpoint(0).control == 0x001101e7u);
    CHECK(m.cpu().debugState().breakpoint(1).control == 0x003001e1u);
    CHECK(m.cpu().pc() == 0x104c);

    CHECK(m.step() == Fault::None); // linked match enters the real vector
    CHECK(m.cpu().pc() == 0x2200 && m.cpu().readX(5) == 0);
    CHECK(m.cpu().esrEl1() == ((0x31u << 26) | (1u << 25) | 0x22u));
    CHECK(m.cpu().elrEl1() == 0x104c && m.cpu().spsrEl1() == 5);
    CHECK(m.run(10).instructionsRetired == 10); // MRS state, switch to B, ISB, ERET
    CHECK(m.cpu().pc() == 0x104c && m.cpu().contextIdrEl1() == 0x2222);
    CHECK(m.cpu().readX(16) == ((0x31u << 26) | (1u << 25) | 0x22u));
    CHECK(m.cpu().readX(17) == 0x104c && m.cpu().readX(18) == 5);
    CHECK(m.cpu().readX(19) == 0x1111 && m.cpu().readX(28) == 1);

    CHECK(m.run(6).instructionsRetired == 6); // target executes in B, returns to A after ISB
    CHECK(m.cpu().readX(5) == 1 && m.cpu().readX(6) == 0x2222);
    CHECK(m.cpu().readX(7) == 1 && m.cpu().contextIdrEl1() == 0x1111);
    CHECK(m.step() == Fault::None); // same address and restored context trap again
    CHECK(m.cpu().pc() == 0x2200 && m.cpu().readX(7) == 1);
    CHECK(m.cpu().readX(19) == 0x1111 && m.cpu().readX(28) == 1);
    CHECK(m.run(9).instructionsRetired == 9); // second MRS/branch, disable, ERET
    CHECK(m.cpu().pc() == 0x104c && m.cpu().readX(28) == 2);
    CHECK((m.cpu().debugState().breakpoint(0).control & 1u) == 0);
    CHECK(m.run(6).instructionsRetired == 6); // now the same address is unlinked-disabled
    CHECK(m.cpu().readX(5) == 2 && m.cpu().readX(6) == 0x1111 && m.cpu().readX(7) == 2);

    // With unchanged context and unchanged linked configuration, ERET retries
    // the same instruction and the event is delivered again.
    Machine repeated;
    configureLinkedBreakpoint(repeated, 0x1000, 7, 7);
    repeated.put(0x2200, ERET);
    repeated.cpu().setElrEl1(0x1000);
    repeated.cpu().setSpsrEl1(5);
    CHECK(repeated.step() == Fault::None && repeated.cpu().pc() == 0x2200);
    CHECK(repeated.step() == Fault::None && repeated.cpu().pc() == 0x1000);
    CHECK(repeated.step() == Fault::None && repeated.cpu().pc() == 0x2200);
}

void armWatchpointThroughGuest(Machine& m, bool store, uint32_t activeContext,
                               uint32_t expectedContext, uint32_t wcr,
                               uint64_t watchAddress = 0x8008) {
    m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
    m.cpu().writeX(1, 0x8000);
    m.cpu().writeX(2, activeContext);
    m.cpu().writeX(3, expectedContext);
    m.cpu().writeX(4, linkedContextControl(true));
    m.cpu().writeX(5, watchAddress);
    m.cpu().writeX(6, wcr);
    m.cpu().writeX(7, MDE | KDE);
    m.put(0x1000, msr(2, 0, 1, 0, 4, 31)); // OSLAR_EL1, XZR
    m.put(0x1004, contextWrite(2));
    m.put(0x1008, 0xd5033fdf); // ISB makes the context change visible to debug
    m.put(0x100c, dbgBcr(1, 4));
    m.put(0x1010, dbgBvr(1, 3));
    m.put(0x1014, dbgWvr(0, 5));
    m.put(0x1018, dbgWcr(0, 6));
    m.put(0x101c, dbgMdscr(7));
    m.put(0x1020, 0xd5033fdf); // synchronize programmed debug controls
    m.put(0x1024, store ? STR_X0_X1_8_PRE : LDR_X0_X1_8_PRE);
    m.put(0x2200, mrs(3, 0, 5, 2, 0, 10)); // ESR_EL1
    m.put(0x2204, mrs(3, 0, 6, 0, 0, 11)); // FAR_EL1
    m.put(0x2208, mrs(3, 0, 4, 0, 1, 12)); // ELR_EL1
    m.put(0x220c, mrs(3, 0, 4, 0, 0, 13)); // SPSR_EL1
    m.put(0x2210, dbgWcr(0, 31)); // disable the watchpoint in the handler
    m.put(0x2214, ERET);
    m.ram.write<uint64_t>(0x8008, 0x0123456789abcdefull);
    CHECK(m.run(9).instructionsRetired == 9);
    CHECK(m.cpu().pc() == 0x1024);
}

void linkedWatchpointExecution() {
    for (bool store : {false, true}) for (bool contextMatches : {false, true}) {
        Machine m;
        const uint64_t before = 0x0123456789abcdefull;
        m.cpu().writeX(0, store ? 0xfedcba9876543210ull : 0xaaaaaaaaaaaaaaaaull);
        armWatchpointThroughGuest(m, store,
            contextMatches ? 0xabcdef01u : 0x10203040u,
            0xabcdef01u, linkedWatchControl());
        const auto access = m.run(1);
        const bool hit = contextMatches;
        CHECK(access.fault == Fault::None);
        CHECK(access.instructionsRetired == (hit ? 0u : 1u));
        if (hit) {
            CHECK(m.cpu().pc() == 0x2200 && m.cpu().readX(1) == 0x8000);
            CHECK(m.ram.read<uint64_t>(0x8008) == before);
            CHECK(m.cpu().readX(0) == (store ? 0xfedcba9876543210ull : 0xaaaaaaaaaaaaaaaaull));
            CHECK(m.cpu().esrEl1() == ((0x35u << 26) | (1u << 25) | 0x22u |
                                       (store ? 1u << 6 : 0u)));
            CHECK(m.cpu().farEl1() == 0x8008 && m.cpu().elrEl1() == 0x1024);
            CHECK(m.cpu().spsrEl1() == 5);
            CHECK(m.run(6).instructionsRetired == 6);
            CHECK(m.cpu().pc() == 0x1024 &&
                  (m.cpu().debugState().watchpoint(0).control & 1u) == 0);
            const auto retry = m.run(1);
            CHECK(retry.instructionsRetired == 1 && m.cpu().pc() == 0x1028);
            CHECK(m.cpu().readX(1) == 0x8008);
            CHECK(store ? m.ram.read<uint64_t>(0x8008) == 0xfedcba9876543210ull
                        : m.cpu().readX(0) == before);
        } else {
            CHECK(m.cpu().pc() == 0x1028 && m.cpu().readX(1) == 0x8008);
            CHECK(store ? m.ram.read<uint64_t>(0x8008) == 0xfedcba9876543210ull
                        : m.cpu().readX(0) == before);
            CHECK(m.cpu().esrEl1() == 0 && m.cpu().farEl1() == 0);
        }
    }

    // Read and write selection is evaluated by the linked watchpoint itself.
    for (unsigned lsc : {1u, 2u}) for (bool store : {false, true}) {
        Machine m;
        armWatchpointThroughGuest(m, store, 9, 9,
                                  linkedWatchControl(lsc));
        const auto result = m.run(1);
        const bool expectedHit = store ? (lsc & 2u) != 0 : (lsc & 1u) != 0;
        CHECK(result.fault == Fault::None);
        CHECK(result.instructionsRetired == (expectedHit ? 0u : 1u));
        CHECK(m.cpu().pc() == (expectedHit ? 0x2200u : 0x1028u));
    }

    // Exercise each EL1 event gate independently. PSTATE.D, KDE, MDE,
    // OS Lock, Double Lock, and the watchpoint PAC must all agree.
    struct GateCase {
        bool mde, kde, pstateD, osLock, doubleLock;
        unsigned pac;
        bool expected;
    };
    const GateCase gates[] = {
        {true, true, false, false, false, 1, true},
        {false, true, false, false, false, 1, false},
        {true, false, false, false, false, 1, false},
        {true, true, true, false, false, 1, false},
        {true, true, false, true, false, 1, false},
        {true, true, false, false, true, 1, false},
        {true, true, false, false, false, 2, false}, // EL0 only
        {true, true, false, false, false, 3, true},
    };
    for (const auto& gate : gates) {
        Machine m;
        m.cpu().setPstate(5u | (gate.pstateD ? 1u << 9 : 0u));
        m.cpu().setVbarEl1(0x2000);
        auto s = m.cpu().debugState();
        s.setLockState(gate.osLock, gate.doubleLock);
        s.setMdscr((gate.mde ? MDE : 0) | (gate.kde ? KDE : 0));
        CHECK(s.setBreakpoint(1, 0x55, linkedContextControl(true) | BCR_BAS));
        const uint32_t watchControl = (linkedWatchControl() & ~(3u << 1)) |
                                      (gate.pac << 1);
        CHECK(s.setWatchpoint(0, 0x8008, watchControl));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x55); m.cpu().writeX(1, 0x8000);
        m.put(0x1000, LDR_X0_X1_8_PRE);
        m.ram.write<uint64_t>(0x8008, 0x1122334455667788ull);
        const auto result = m.run(1);
        CHECK(result.fault == Fault::None);
        CHECK(result.instructionsRetired == (gate.expected ? 0u : 1u));
        CHECK(m.cpu().pc() == (gate.expected ? 0x2200u : 0x1004u));
        CHECK(m.cpu().readX(1) == (gate.expected ? 0x8000u : 0x8008u));
        if (!gate.expected) CHECK(m.cpu().readX(0) == 0x1122334455667788ull);
    }

    // Context is sampled at each access, so a guest context change between
    // two memory instructions changes the linked watchpoint's result.
    {
        Machine m;
        m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, 0x1234, linkedContextControl(true) | BCR_BAS));
        CHECK(s.setWatchpoint(0, 0x8008, linkedWatchControl()));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x5678);
        m.cpu().writeX(1, 0x8000); m.cpu().writeX(2, 0x1234);
        m.put(0x1000, contextWrite(2));
        m.put(0x1004, 0xd5033fdf);
        m.put(0x1008, LDR_X0_X1_8_PRE);
        m.ram.write<uint64_t>(0x8008, 0xaabbccddeeff0011ull);
        CHECK(m.run(2).instructionsRetired == 2);
        CHECK(m.cpu().contextIdrEl1() == 0x1234);
        const auto result = m.run(1);
        CHECK(result.fault == Fault::None && result.instructionsRetired == 0);
        CHECK(m.cpu().pc() == 0x2200 && m.cpu().readX(1) == 0x8000);
        CHECK(m.ram.read<uint64_t>(0x8008) == 0xaabbccddeeff0011ull);
    }

    // An unchanged context with a disabled linked context comparator is inert.
    for (unsigned kind : {0u, 1u, 2u, 15u}) {
        Machine m;
        const uint32_t control = linkedWatchControl(3, 0xff, kind);
        armWatchpointThroughGuest(m, false, 7, 7, control);
        if (kind == 1) {
            auto s = m.cpu().debugState();
            auto c = s.breakpoint(1);
            CHECK(s.setBreakpoint(1, c.value, c.control & ~1u));
            CHECK(m.cpu().setDebugState(s));
        }
        const auto result = m.run(1);
        CHECK(result.fault == Fault::None && result.instructionsRetired == 1);
        CHECK(m.cpu().pc() == 0x1028 && m.cpu().readX(0) == 0x0123456789abcdefull);
    }

    // Partial byte selection is combined with the linked context condition.
    {
        Machine m;
        m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, 0x44, linkedContextControl(true) | BCR_BAS));
        const uint32_t c = linkedWatchControl(1, 0x02);
        CHECK(s.setWatchpoint(0, 0x8000, c));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x44); m.cpu().writeX(1, 0x8001);
        m.put(0x1000, LDRB_W0_X1);
        m.put(0x8001, 0x5a);
        const auto byteResult = m.run(1);
        CHECK(byteResult.instructionsRetired == 0 && m.cpu().pc() == 0x2200);
        CHECK(m.cpu().farEl1() == 0x8001);
    }
    // Multiple linked watchpoints can share one context comparator and still
    // produce a single synchronous event for one guest instruction.
    {
        Machine m;
        m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, 0x44, linkedContextControl(true) | BCR_BAS));
        CHECK(s.setWatchpoint(0, 0x8008, linkedWatchControl()));
        CHECK(s.setWatchpoint(1, 0x8008, linkedWatchControl()));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x44); m.cpu().writeX(1, 0x8000);
        m.put(0x1000, LDR_X0_X1_8_PRE);
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
        CHECK(m.cpu().esrEl1() == ((0x35u << 26) | (1u << 25) | 0x22u));
    }
    // The linked watchpoint's execution controls qualify the event; the
    // linked context comparator's own execution fields are ignored.
    {
        Machine m;
        m.cpu().setPstate(5); m.cpu().setVbarEl1(0x2000);
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setBreakpoint(1, 0x44, BCR_BAS | (2u << 14) | (3u << 20) | 1u));
        CHECK(s.setWatchpoint(0, 0x8008, linkedWatchControl()));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x44); m.cpu().writeX(1, 0x8000);
        m.put(0x1000, LDR_X0_X1_8_PRE);
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
    }
    // Linked watchpoints also route EL0 accesses to the EL1 vector; PSTATE.D
    // and MDSCR.KDE at the originating EL0 do not mask the event.
    {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE);
        CHECK(s.setBreakpoint(1, 0x55, linkedContextControl(true) | BCR_BAS));
        CHECK(s.setWatchpoint(0, 0x8008, linkedWatchControl()));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setContextIdrEl1(0x55); m.cpu().setPstate(1u << 9);
        m.cpu().writeX(1, 0x8000); m.put(0x1000, LDR_X0_X1_8_PRE);
        m.cpu().setVbarEl1(0x2000);
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2400);
        CHECK(m.cpu().esrEl1() == ((0x34u << 26) | (1u << 25) | 0x22u));
    }
}

void snapshotQualification() {
    // Capture the reset context before a real MSR, and the programmed context
    // immediately after it. Both are replayed through the execution snapshot.
    {
        Machine context;
        context.cpu().writeX(2, 0x778899aa);
        context.put(0x1000, contextWrite(2));
        context.put(0x1004, 0xd5033fdf); // ISB completes the context update
        std::vector<uint8_t> before;
        std::string error;
        CHECK(AArch64ExecutionSnapshot::capture(context.plugin, context.ram,
                                                 before, &error));
        CHECK(context.run(2).instructionsRetired == 2);
        CHECK(context.cpu().contextIdrEl1() == 0x778899aa);
        std::vector<uint8_t> after;
        CHECK(AArch64ExecutionSnapshot::capture(context.plugin, context.ram,
                                                 after, &error));
        AArch64ISAPlugin replay;
        ia64::Memory memory{0x10000, false};
        CHECK(AArch64ExecutionSnapshot::restore(replay, memory, after, &error));
        CHECK(replay.cpu().contextIdrEl1() == 0x778899aa);
        CHECK(replay.serialize_state() == context.plugin.serialize_state());
        CHECK(before != after);
    }
    Machine source;
    armWatchpointThroughGuest(source, false, 0x99887766u, 0x99887766u,
                              linkedWatchControl());
    CHECK(source.cpu().contextIdrEl1() == 0x99887766u);
    const auto cpuRecord = source.plugin.serialize_state();
    CHECK(cpuRecord.size() == kSerializedStateV5Size);
    CHECK(cpuRecord == source.plugin.serialize_state());
    AArch64ISAPlugin cpuRestore;
    CHECK(cpuRestore.deserialize_state(cpuRecord));
    CHECK(cpuRestore.cpu().contextIdrEl1() == 0x99887766u);
    CHECK(cpuRestore.serialize_state() == cpuRecord);

    auto verifyReplay = [&](const char* stage, unsigned handlerSteps,
                            bool performRetry) {
        std::vector<uint8_t> snapshot;
        std::string error;
        CHECK(AArch64ExecutionSnapshot::capture(source.plugin, source.ram,
                                                snapshot, &error));
        AArch64SnapshotInfo info;
        CHECK(AArch64ExecutionSnapshot::validate(snapshot, &info, &error));
        CHECK(info.cpuCheckpointVersion == 5 && info.cpuCheckpointBytes == 496);
        AArch64ISAPlugin replayCpu;
        ia64::Memory replayRam{0x10000, false};
        CHECK(AArch64ExecutionSnapshot::restore(replayCpu, replayRam,
                                                 snapshot, &error));
        CHECK(replayCpu.cpu().contextIdrEl1() == source.cpu().contextIdrEl1());
        if (handlerSteps) {
            const auto original = source.cpu().run(source.ram, handlerSteps);
            const auto replay = replayCpu.cpu().run(replayRam, handlerSteps);
            CHECK(original.instructionsRetired == replay.instructionsRetired);
            CHECK(source.plugin.serialize_state() == replayCpu.serialize_state());
        }
        if (performRetry) {
            const auto original = source.cpu().run(source.ram, 1);
            const auto replay = replayCpu.cpu().run(replayRam, 1);
            CHECK(original.instructionsRetired == replay.instructionsRetired);
            CHECK(source.plugin.serialize_state() == replayCpu.serialize_state());
            CHECK(source.ram.read<uint64_t>(0x8008) == replayRam.read<uint64_t>(0x8008));
        }
        (void)stage;
    };

    // Snapshot immediately before the linked watchpoint event.
    verifyReplay("before event", 1, false);
    CHECK(source.cpu().pc() == 0x2200);
    verifyReplay("after entry", 0, false);
    verifyReplay("inside handler", 2, false);
    CHECK(source.run(3).instructionsRetired == 3); // ELR, SPSR, disable
    CHECK(source.cpu().pc() == 0x2214);
    verifyReplay("before ERET", 1, true);
    CHECK(source.cpu().contextIdrEl1() == 0x99887766u);
}

void historicalSnapshots(const char* v3Path, const char* v4Path) {
    for (const auto& item : {std::pair<const char*, uint32_t>{v3Path, 3},
                             std::pair<const char*, uint32_t>{v4Path, 4}}) {
        std::ifstream input(item.first, std::ios::binary);
        CHECK(bool(input));
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),
                                   std::istreambuf_iterator<char>());
        CHECK(bytes.size() == (item.second == 3 ? 400u : 488u));
        AArch64ISAPlugin restored;
        CHECK(restored.deserialize_state(bytes));
        CHECK(restored.cpu().contextIdrEl1() == 0);
        const auto roundTrip = restored.serialize_state();
        CHECK(roundTrip.size() == (item.second == 3 ? 400u : 488u));
    }
}

} // namespace

int main(int argc, char** argv) {
    registerAccess();
    linkedBreakpointMatching();
    breakpointControls();
    guestBreakpointLifecycle();
    linkedWatchpointExecution();
    snapshotQualification();
    if (argc == 3) historicalSnapshots(argv[1], argv[2]);
    else if (argc != 1) {
        std::cerr << "usage: test_aarch64_linked_context_debug [v3-state v4-state]\n";
        return 2;
    }
    std::cout << "Linked/context debug checks=" << checks
              << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
