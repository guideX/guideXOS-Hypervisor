#include "aarch64/AArch64ISAPlugin.h"
#include "aarch64/AArch64ExecutionSnapshot.h"
#include "memory.h"
#include "aarch64/AArch64PhysicalBus.h"
#include <cstring>
#include <fstream>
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
constexpr uint64_t MDE = 1ull << 15, KDE = 1ull << 13;
constexpr uint32_t NOP = 0xd503201f, ERET = 0xd69f03e0;
constexpr uint32_t msr(unsigned crn, unsigned crm, unsigned op, unsigned rt) {
    return 0xd5100000u | crn << 12 | crm << 8 | op << 5 | rt;
}
constexpr uint32_t mrs(unsigned crn, unsigned crm, unsigned op, unsigned rt) {
    return msr(crn, crm, op, rt) | 0x00280000u;
}
constexpr uint32_t control(unsigned bas = 255, unsigned lsc = 3, unsigned pac = 3) {
    return 1 | (pac << 1) | (lsc << 3) | (bas << 5);
}
constexpr uint32_t ldr = 0xf9400020, str = 0xf9000020;
struct Machine {
    ia64::Memory ram{0x20000, false};
    AArch64ISAPlugin plugin{0x1000, ExceptionLevel::EL1};
    Cpu& cpu() { return plugin.cpu(); }
    void put(uint64_t addr, uint32_t word) { ram.write<uint32_t>(addr, word); }
    RunOutcome run(unsigned n) { return cpu().run(ram, n); }
    void arm(uint64_t addr, uint32_t ctrl, unsigned index = 0) {
        auto s = cpu().debugState();
        s.setLockState(false, false); s.setMdscr(MDE | KDE);
        CHECK(s.setWatchpoint(index, addr & ~3ull, ctrl));
        CHECK(cpu().setDebugState(s));
        cpu().setPstate(5); cpu().setVbarEl1(0x2000);
    }
    void setup(bool store, bool lower) {
        cpu().setPstate(5); cpu().setVbarEl1(0x2000);
        cpu().writeX(1, 0x8000); cpu().writeX(2, control());
        cpu().writeX(3, 0); cpu().writeX(4, MDE | KDE);
        cpu().writeX(0, 0x1122334455667788ull);
        put(0x1000, msr(0,0,6,1)); // DBGWVR0
        put(0x1004, msr(0,0,7,2)); // DBGWCR0
        put(0x1008, msr(1,0,4,3)); // OSLAR
        put(0x100c, msr(0,2,2,4)); // MDSCR
        put(0x1010, store ? str : ldr);
        put(0x1014, NOP);
        for (uint64_t v : {0x2200ull, 0x2400ull}) {
            put(v, mrs(5,2,0,6)); put(v+4, mrs(6,0,0,7));
            put(v+8, mrs(4,0,1,8)); put(v+12, mrs(4,0,0,9));
            put(v+16, msr(0,0,7,31)); put(v+20, ERET);
        }
        CHECK(run(4).instructionsRetired == 4);
        if (lower) cpu().setPstate(0x200);
    }
};
void matrix() {
    for (unsigned el : {0u,1u}) for (unsigned d : {0u,1u})
    for (unsigned enables = 0; enables < 4; ++enables)
    for (unsigned lock = 0; lock < 3; ++lock)
    for (unsigned pac = 0; pac < 4; ++pac) for (unsigned lsc = 0; lsc < 4; ++lsc)
    for (bool store : {false,true}) {
        Machine m;
        auto s = m.cpu().debugState();
        s.setLockState(lock == 1, lock == 2);
        s.setMdscr((enables & 1 ? MDE : 0) | (enables & 2 ? KDE : 0));
        CHECK(s.setWatchpoint(1, 0x8000, control(255,lsc,pac)));
        CHECK(m.cpu().setDebugState(s));
        m.cpu().setPstate((el ? 5 : 0) | (d << 9)); m.cpu().setVbarEl1(0x2000);
        m.cpu().writeX(1, 0x8000); m.cpu().writeX(0, 0x55);
        m.put(0x1000, store ? str : ldr);
        auto r = m.run(1);
        bool hit = (enables & 1) && !lock && (pac & (el ? 1 : 2))
                   && (lsc & (store ? 2 : 1)) && (!el || ((enables & 2) && !d));
        CHECK(r.fault == Fault::None);
        CHECK(r.instructionsRetired == (hit ? 0u : 1u));
        if (hit) {
            CHECK(m.cpu().pc() == (el ? 0x2200u : 0x2400u));
            CHECK(m.cpu().esrEl1() == (((el ? 0x35u : 0x34u) << 26) | (1u << 25) | 0x22u | (store ? 64u : 0u)));
            CHECK(m.cpu().farEl1() == 0x8000);
            CHECK(m.cpu().elrEl1() == 0x1000);
            CHECK(m.cpu().spsrEl1() == ((el ? 5u : 0u) | (d << 9)));
            CHECK(m.cpu().pstate() == 0x3c5);
            CHECK(m.cpu().readX(0) == 0x55 && m.ram.read<uint64_t>(0x8000) == 0);
        }
    }
}
void matching() {
    // Each access covers eight bytes beginning at 0x8004.
    for (unsigned n = 0; n < 12; ++n) {
        Machine m; m.arm(0x8000, control(0x80));
        auto s = m.cpu().debugState();
        if (n == 1) CHECK(s.setWatchpoint(0, 0x8000, control(0x08))); // adjacent
        if (n == 2) CHECK(s.setWatchpoint(0, 0x8008, control(0x01)));
        if (n == 3) CHECK(s.setWatchpoint(0, 0x8000, control(0x01)));
        if (n == 4) CHECK(s.setWatchpoint(0, 0x8000, control(0x80) & ~1u));
        if (n == 5) CHECK(s.setWatchpoint(1, 0x8008, control(0x01)));
        if (n == 6) CHECK(s.setWatchpoint(0, 0x8000, control(0x80) | (1u<<20)));
        if (n == 7) CHECK(s.setWatchpoint(0, 0x8000, control(0x55)));
        if (n == 8) CHECK(s.setWatchpoint(0, 0x8000, control(255) | (4u<<24)));
        if (n == 9) CHECK(s.setWatchpoint(0, 0x8000, control(255) | (2u<<24)));
        if (n == 10) CHECK(s.setWatchpoint(0, 0x8000, control(0x80) | (2u<<14)));
        if (n == 11) CHECK(s.setWatchpoint(0, 0x8004, control(0x8))); // word form
        m.cpu().setDebugState(s); m.cpu().writeX(1, 0x8004); m.put(0x1000, ldr);
        auto r = m.run(1);
        bool hit = n == 0 || n == 2 || n == 5 || n == 8 || n == 11;
        // An invalid WT/LBN link is architecturally constrained unpredictable;
        // this implementation chooses disabled behavior and performs the access.
        bool unsupported = n == 7 || n == 9;
        CHECK(r.fault == (unsupported ? Fault::UnsupportedFeature : Fault::None));
        CHECK(r.instructionsRetired == (hit || unsupported ? 0u : 1u));
    }
    // Both comparators match once.
    Machine m; m.arm(0x8000, control()); auto s=m.cpu().debugState();
    CHECK(s.setWatchpoint(1, 0x8000, control())); m.cpu().setDebugState(s);
    m.cpu().writeX(1, 0x8000); m.put(0x1000, ldr);
    CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc() == 0x2200);
}
void lifecycle(bool store, bool lower) {
    Machine m; m.ram.write<uint64_t>(0x8000, 0xaabbccddeeff0011ull);
    m.setup(store, lower);
    auto compare = [&](unsigned steps) {
        std::vector<uint8_t> before, again, a, b; std::string error;
        CHECK(AArch64ExecutionSnapshot::capture(m.plugin,m.ram,before,&error));
        CHECK(AArch64ExecutionSnapshot::capture(m.plugin,m.ram,again,&error) && before == again);
        Machine restored;
        CHECK(AArch64ExecutionSnapshot::restore(restored.plugin,restored.ram,before,&error));
        auto x=m.run(steps), y=restored.run(steps);
        CHECK(x.fault == y.fault && x.instructionsRetired == y.instructionsRetired);
        CHECK(AArch64ExecutionSnapshot::capture(m.plugin,m.ram,a,&error));
        CHECK(AArch64ExecutionSnapshot::capture(restored.plugin,restored.ram,b,&error) && a == b);
        return x;
    };
    auto r=compare(1); // before access and after entry
    CHECK(r.instructionsRetired == 0 && m.cpu().pc() == (lower ? 0x2400u : 0x2200u));
    CHECK(m.cpu().readX(0) == 0x1122334455667788ull);
    CHECK(m.ram.read<uint64_t>(0x8000) == 0xaabbccddeeff0011ull);
    r=compare(2); // inside handler
    CHECK(r.instructionsRetired == 2 && m.cpu().readX(7) == 0x8000);
    CHECK(m.cpu().readX(6) == (((lower ? 0x34ull : 0x35ull)<<26) | (1u<<25) | 0x22 | (store ? 64 : 0)));
    r=compare(3);
    CHECK(r.instructionsRetired == 3 && m.cpu().readX(8) == 0x1010);
    CHECK(m.cpu().readX(9) == (lower ? 0x200u : 5u));
    r=compare(3); // ERET, access, NOP
    CHECK(r.instructionsRetired == 3 && m.cpu().pc() == 0x1018);
    CHECK(m.cpu().readX(0) == (store ? 0x1122334455667788ull : 0xaabbccddeeff0011ull));
    CHECK(m.ram.read<uint64_t>(0x8000) == (store ? 0x1122334455667788ull : 0xaabbccddeeff0011ull));
}
void repeatAndIndex() {
    Machine m; m.setup(false,false);
    m.put(0x2210,NOP); m.put(0x2214,ERET);
    for (unsigned i=0;i<3;++i) {
        CHECK(m.run(1).instructionsRetired == 0 && m.cpu().pc()==0x2200);
        CHECK(m.run(6).instructionsRetired == 6 && m.cpu().pc()==0x1010);
    }
    for (uint32_t word : {0xf8408c20u, 0xf8408420u, 0xf8008c20u, 0xf8008420u, 0xa9bf0820u, 0xa8c10820u}) {
        Machine t; t.arm(0x8000,control()); t.cpu().writeX(1,0x8000);
        t.put(0x1000,word);
        // Use the decoded address to select the watched range for indexed forms.
        auto d=Cpu::decodeWord(word,0x1000);
        CHECK(d.valid);
        uint64_t addr = d.addrMode == 2 ? 0x8000 :
            0x8000 + static_cast<uint64_t>(d.signedOffset);
        auto s=t.cpu().debugState(); CHECK(s.setWatchpoint(0,addr & ~7ull,control()));
        t.cpu().setDebugState(s);
        auto r=t.run(1);
        CHECK(r.fault == Fault::None && r.instructionsRetired == 0);
        CHECK(t.cpu().pc()==0x2200 && t.cpu().readX(1)==0x8000);
    }
}
void translation() {
    for (unsigned scenario=0;scenario<7;++scenario) {
        Machine m;
        auto map=[&](uint64_t va,uint64_t pa,uint64_t flags) {
            m.ram.write<uint64_t>(0x10000,0x11003);
            m.ram.write<uint64_t>(0x11000,0x12003);
            m.ram.write<uint64_t>(0x12000+((va>>12)&511)*8,pa|0x703|flags);
        };
        map(0x1000,0x4000,4); map(0x8000,scenario>=5 ? 0x30000 : 0x6000,scenario==1 ? 0x80 : 0);
        if (scenario==2) m.ram.write<uint64_t>(0x12000+8*8,0);
        m.put(0x4000,str); m.arm(0x8000,control());
        if (scenario==6) { auto state=m.cpu().debugState(); state.setWatchpoint(0,0x8000,0); m.cpu().setDebugState(state); }
        m.cpu().setTcrEl1(25ull | (25ull<<16) | (2ull<<30) | (5ull<<32));
        m.cpu().setTtbr0El1(0x10000); m.cpu().setMairEl1(scenario==4 ? 0xff00 : 0xffff);
        m.cpu().setSctlrEl1(1); m.cpu().writeX(1,scenario==3 ? 0x8ffc : scenario==4 ? 0x8001 : 0x8000);
        m.cpu().writeX(0,0x55);
        auto r=m.run(1);
        CHECK(r.fault == Fault::None && r.instructionsRetired == 0);
        unsigned ec=m.cpu().esrEl1()>>26;
        if (scenario==0 || scenario==5) { CHECK(ec==0x35); CHECK(m.cpu().farEl1()==0x8000); }
        else { CHECK(ec==0x25); CHECK(m.cpu().farEl1()==(scenario==3 ? 0x9000u : scenario==4 ? 0x8001u : 0x8000u)); }
        if (scenario==4) CHECK((m.cpu().esrEl1() & 63)==0x21);
        if (scenario==6) CHECK((m.cpu().esrEl1() & 63)==0x10);
        CHECK(m.ram.read<uint64_t>(0x6000)==0);
    }
}
void scalarForms() {
    struct Form { uint32_t word; uint64_t expected; unsigned bytes; };
    // Signed byte/halfword/word loads, including W-register zero extension.
    for (auto f : {Form{0x39800020,~0ull-127,1}, Form{0x39c00020,0xffffff80,1},
                   Form{0x79800020,~0ull-32767,2}, Form{0xb9800020,~0ull-2147483647,4},
                   Form{0x38800020 | 0xc00,~0ull-127,1},
                   Form{0x38800020 | 0x400,~0ull-127,1}}) {
        Machine m; m.cpu().setPstate(5); m.cpu().writeX(1,0x8000);
        auto d=Cpu::decodeWord(f.word,0x1000); CHECK(d.valid && d.signedLoad);
        uint64_t address=0x8000;
        m.ram.write<uint64_t>(address, 0x8000808080808080ull);
        // Use a sign bit at the actual width.
        if (f.bytes==2) { const uint8_t b[]={0,0x80}; m.ram.Write(address,b,2); }
        if (f.bytes==4) m.ram.write<uint32_t>(address,0x80000000);
        CHECK(m.run(0).instructionsRetired==0);
        m.put(0x1000,f.word);
        CHECK(m.run(1).instructionsRetired==1);
        CHECK(m.cpu().readX(0)==f.expected);
        m.cpu().setPc(0x1000); m.cpu().writeX(1,0x8000); m.cpu().writeX(0,99);
        m.arm(0x8000,control());
        CHECK(m.run(1).instructionsRetired==0 && m.cpu().pc()==0x2200);
        CHECK(m.cpu().readX(0)==99 && m.cpu().readX(1)==0x8000);
    }
    // LDR/STR X0,[X1,X2,LSL #3] and SXTW offset.
    for (uint32_t word : {0xf8627820u,0xf8227820u,0xf862d820u}) {
        Machine m; m.cpu().setPstate(5); m.cpu().writeX(1,0x8010);
        m.cpu().writeX(2,0xffffffffu); m.cpu().writeX(0,0x1234);
        m.ram.write<uint64_t>(0x8008,0x5678);
        if (word != 0xf862d820u) { m.cpu().writeX(1,0x8000); m.cpu().writeX(2,1); }
        m.put(0x1000,word);
        CHECK(m.run(1).instructionsRetired==1);
        CHECK(word==0xf8227820u ? m.ram.read<uint64_t>(0x8008)==0x1234 : m.cpu().readX(0)==0x5678);
        m.cpu().setPc(0x1000); m.arm(0x8008,control());
        CHECK(m.run(1).instructionsRetired==0 && m.cpu().pc()==0x2200);
    }
}
void precedence() {
    Machine m; m.arm(0x8000,control()); auto s=m.cpu().debugState();
    CHECK(s.setBreakpoint(0,0x1000,AArch64DebugState::kBcrBas|5));
    m.cpu().setDebugState(s); m.cpu().writeX(1,0x8000); m.put(0x1000,ldr);
    CHECK(m.run(1).instructionsRetired==0 && (m.cpu().esrEl1()>>26)==0x31);
    // A matching exclusive access is explicitly outside the bounded profile.
    Machine ex; ex.arm(0x8000,control()); ex.cpu().writeX(1,0x8000);
    ex.put(0x1000,0xc85f7c20u); // LDXR X0,[X1]
    CHECK(ex.run(1).fault==Fault::UnsupportedFeature);
    CHECK(ex.cpu().pc()==0x1000 && ex.cpu().readX(0)==0);
}

void widthsAndPairs() {
    for (unsigned width=0; width<4; ++width) for (bool store : {false,true}) {
        Machine m; m.arm(0x8000,control(1u << ((1u<<width)-1)));
        m.cpu().writeX(1,0x8000); m.cpu().writeX(0,0x12345678);
        m.put(0x1000,(width<<30) | (store ? 0x39000020u : 0x39400020u));
        auto r=m.run(1);
        CHECK(r.fault==Fault::None && r.instructionsRetired==0);
        CHECK(m.cpu().readX(0)==0x12345678 && m.ram.read<uint64_t>(0x8000)==0);
    }
    for (bool store : {false,true}) {
        Machine m; m.arm(0x8008,control()); m.cpu().writeX(1,0x8000);
        m.cpu().writeX(0,0x1111); m.cpu().writeX(2,0x2222);
        m.ram.write<uint64_t>(0x8000,0x3333); m.ram.write<uint64_t>(0x8008,0x4444);
        m.put(0x1000,store ? 0xa9000820u : 0xa9400820u); // STP/LDP X0,X2,[X1]
        auto r=m.run(1);
        CHECK(r.fault==Fault::None && r.instructionsRetired==0 && m.cpu().pc()==0x2200);
        CHECK(m.cpu().readX(0)==0x1111 && m.cpu().readX(2)==0x2222);
        CHECK(m.ram.read<uint64_t>(0x8000)==0x3333 && m.ram.read<uint64_t>(0x8008)==0x4444);
        CHECK(m.cpu().farEl1()==0x8000); // same 64-byte block as the second element
    }
}

class CountingDeviceMemory final : public ia64::IMemory, public AArch64PhysicalMemory {
public:
    mutable unsigned reads = 0;
    unsigned writes = 0;
    ia64::Memory ram{0x20000,false};
    bool containsMmioRange(uint64_t a,size_t n) const override {
        return n && a < 0x8008 && a + n > 0x8000;
    }
    void Read(uint64_t a,uint8_t* p,size_t n) const override {
        if (containsMmioRange(a,n)) { ++reads; std::memset(p,0x5a,n); }
        else ram.Read(a,p,n);
    }
    void Write(uint64_t a,const uint8_t* p,size_t n) override {
        if (containsMmioRange(a,n)) ++writes;
        else ram.Write(a,p,n);
    }
    void loadBuffer(uint64_t a,const uint8_t* p,size_t n) override { Write(a,p,n); }
    void loadBuffer(uint64_t a,const std::vector<uint8_t>& p) override { Write(a,p.data(),p.size()); }
    size_t GetTotalSize() const override { return ram.GetTotalSize(); }
    void Clear() override { ram.Clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }
};
void deviceBoundary() {
    for (bool store : {false,true}) {
        Machine m; CountingDeviceMemory bus;
        m.arm(0x8000,control()); m.cpu().writeX(1,0x8000);
        bus.ram.write<uint32_t>(0x1000,store ? str : ldr);
        auto r=m.cpu().run(bus,1);
        CHECK(r.fault==Fault::None && r.instructionsRetired==0);
        CHECK(bus.reads==0 && bus.writes==0);
        auto state=m.cpu().debugState(); CHECK(state.setWatchpoint(0,0x8000,0));
        m.cpu().setDebugState(state); m.cpu().setPc(0x1000);
        CHECK(m.cpu().run(bus,1).instructionsRetired==1);
        CHECK(bus.reads==(store?0u:1u) && bus.writes==(store?1u:0u));
    }
    Machine m; m.arm(0x8000,control()); m.cpu().writeX(1,0x8001);
    m.put(0x1000,0xc85f7c20u); // exclusive alignment fault precedes watchpoint
    CHECK(m.run(1).fault==Fault::None);
    CHECK((m.cpu().esrEl1()>>26)==0x25 && (m.cpu().esrEl1()&63)==0x21);
}

}
int main(int argc,char** argv) {
    matrix(); matching(); lifecycle(false,false); lifecycle(true,false);
    lifecycle(false,true); lifecycle(true,true); repeatAndIndex(); translation(); scalarForms(); precedence(); widthsAndPairs(); deviceBoundary();
    for(int i=1;i<argc;++i) {
        std::ifstream input(argv[i],std::ios::binary); CHECK(input.good());
        std::vector<uint8_t> record((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
        CHECK(record.size()==400 || record.size()==488);
        AArch64ISAPlugin p; CHECK(p.deserialize_state(record)); CHECK(p.serialize_state()==record);
    }
    std::cout << "Data watchpoint checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
