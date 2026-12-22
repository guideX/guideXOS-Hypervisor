// Included inside the SPARC test namespace.
uint32_t memoryFormat(uint8_t reg, uint8_t op3, uint8_t base, bool immediate, uint32_t operand) {
    return (format3(reg, op3, base, immediate, operand) & 0x3fffffffU) | 0xc0000000U;
}

void testPrivilegedFixture() {
    using Result = ia64::ISAExecutionResult;
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" / "sparc8_privileged.bin";
    std::ifstream fixture(path, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(fixture)), {});
    check(bytes.size() == 64, "GNU privileged fixture contains sixteen instructions");
    if (bytes.size() != 64) return;
    ia64::Memory memory(0x10000, false);
    memory.Write(0x1000, bytes.data(), bytes.size());
    sparcv8::ISAPlugin plugin;
    auto& s = plugin.cpuState();
    const char* names[] = {"rdy", "rdpsr", "rdwim", "rdtbr", "wry", "wrpsr", "wrwim", "wrtbr",
                           "jmpl", "rett", "jmpl", "rett", "ld", "ld", "st", "st"};
    for (unsigned i = 0; i < 16; ++i) {
        s.setPC(0x1000 + 4 * i);
        const auto d = plugin.decode(memory);
        check(d.valid && d.disassembly.find(names[i]) == 0, "GNU privileged encoding decodes");
    }
    for (bool advance : {false, true}) {
        plugin.reset();
        s.setPSR(0x87);
        s.setPC(advance ? 0x1028 : 0x1020);
        s.setNPC(s.pc() + 4);
        s.writeRegister(17, 0x3000);
        s.writeRegister(18, 0x3100);
        check(plugin.step(memory) == Result::CONTINUE &&
              s.pc() == (advance ? 0x102cU : 0x1024U) &&
              s.npc() == (advance ? 0x3100U : 0x3000U), "assembled JMPL establishes return delay");
        check(plugin.step(memory) == Result::CONTINUE &&
              s.pc() == (advance ? 0x3100U : 0x3000U) &&
              s.npc() == (advance ? 0x3104U : 0x3100U) &&
              s.currentWindow() == 0 && (s.psr() & 0xa0U) == 0x20U,
              "assembled RETT resumes at the correct PC/nPC in user mode");
    }
}

void testPrivilegedSnapshots() {
    using Result = ia64::ISAExecutionResult;
    for (uint8_t op : {uint8_t(0x30), uint8_t(0x31), uint8_t(0x32), uint8_t(0x33),
                       uint8_t(0x38), uint8_t(0x39)}) {
        ia64::Memory memory(0x4000, false);
        writeWord(memory, 0x1000, format3(0, op, 1, true, 0));
        writeWord(memory, 0x1004, 0x01000000);
        sparcv8::ISAPlugin original;
        auto& s = original.cpuState();
        s.setPSR(op == 0x39 ? 0xc7 : 0xa0);
        s.setPC(0x1000);
        s.setNPC(0x1004);
        s.writeRegister(1, op == 0x31 ? 0xa0 : op == 0x32 ? 0x80 :
                           op == 0x33 ? 0x2000 : 0x3000);
        for (int step = 0; step < 2; ++step) {
            const auto image = original.serialize_state();
            sparcv8::ISAPlugin restored;
            check(restored.deserialize_state(image), "privileged snapshot restores");
            const Result a = original.step(memory);
            const Result b = restored.step(memory);
            check(a == b && original.serialize_state() == restored.serialize_state(),
                  "privileged snapshot continues identically");
        }
    }
}

void testPrivilegedReturnAndMemory() {
    using Result = ia64::ISAExecutionResult;
    ia64::Memory memory(0x10000, false);
    sparcv8::ISAPlugin plugin;
    auto& state = plugin.cpuState();
    auto prepare = [&](uint32_t word, uint32_t psr = 0xa0U) {
        plugin.reset();
        state.setPSR(psr);
        state.setTBR(0x2000);
        state.setPC(0x1000);
        state.setNPC(0x1020);
        writeWord(memory, 0x1000, word);
    };
    for (uint8_t op = 0x28; op <= 0x2b; ++op) {
        prepare(format3(1, op, 0, false, 0));
        state.setY(0x12345678);
        state.setWIM(0x81);
        state.setTBR(0x23a0);
        const uint32_t expected[] = {state.y(), state.psr(), state.wim(), state.tbr()};
        check(plugin.step(memory) == Result::CONTINUE && state.readRegister(1) == expected[op - 0x28],
              "state read returns the architectural value");
        check(state.pc() == 0x1020 && state.npc() == 0x1024, "state read follows nPC");
        prepare(format3(0, op, 0, false, 0), 0x20);
        const auto result = plugin.step(memory);
        if (op == 0x28) check(result == Result::CONTINUE, "RDY is user accessible");
        else check(result == Result::TRAP && state.tbr() == 0x2030 &&
                   state.readRegister(17) == 0x1000 && state.readRegister(18) == 0x1020,
                   "user privileged read traps precisely");
        check(state.readRegister(0) == 0, "state read to g0 is discarded");
    }
    for (uint8_t op = 0x30; op <= 0x33; ++op) {
        prepare(format3(0, op, 1, true, 0xffffffffU));
        state.writeRegister(1, op == 0x31 ? ~0x00a000a0U : 0xedcba987U);
        state.setTBR(0x23a0);
        check(plugin.step(memory) == Result::CONTINUE, "state write executes");
        if (op == 0x30) check(state.y() == 0x12345678, "WRY XOR sign extends simm13");
        if (op == 0x31) check(state.psr() == 0x00a000a0, "WRPSR masks fixed and reserved bits");
        if (op == 0x32) check(state.wim() == 0x78, "WRWIM masks unimplemented bits");
        if (op == 0x33) check(state.tbr() == 0x123453a0, "WRTBR preserves TT");
        prepare(format3(0, op, 1, false, 2), 0x20);
        state.writeRegister(1, 0x11111111);
        state.writeRegister(2, 0x22222222);
        const auto result = plugin.step(memory);
        check(op == 0x30 ? result == Result::CONTINUE && state.y() == 0x33333333 :
              result == Result::TRAP && state.tbr() == 0x2030, "user state-write privilege");
    }
    prepare(format3(0, 0x31, 1, false, 2), 0x80);
    state.writeRegister(1, 8);
    const uint32_t oldPSR = state.psr();
    check(plugin.step(memory) == Result::PROCESSOR_ERROR && state.psr() == oldPSR &&
          state.currentWindow() == 0, "invalid CWP does not write PSR");

    prepare(format3(1, 0x38, 1, true, 0xfffff000U));
    state.writeRegister(1, 0x1000);
    writeWord(memory, 0x1020, 0x01000000);
    check(plugin.step(memory) == Result::CONTINUE && state.readRegister(1) == 0x1000 &&
          state.pc() == 0x1020 && state.npc() == 0, "aliased JMPL uses original source and wraps");
    check(plugin.step(memory) == Result::CONTINUE && state.pc() == 0 && state.npc() == 4,
          "JMPL executes the nonconsecutive delay instruction");
    prepare(format3(1, 0x38, 1, true, 1));
    state.writeRegister(1, 0x1000);
    check(plugin.step(memory) == Result::TRAP && state.tbr() == 0x2070 &&
          state.readRegister(1) == 0x1000 && state.readRegister(17) == 0x1000 &&
          state.readRegister(18) == 0x1020, "misaligned JMPL suppresses link and saves PC/nPC");
    prepare(format3(0, 0x38, 1, true, 0));
    state.writeRegister(1, 0x1100);
    check(plugin.step(memory) == Result::CONTINUE && state.pc() == 0x1020 &&
          state.npc() == 0x1100, "JMPL to g0");
    writeWord(memory, 0x1020, format3(0, 0x31, 0, true, 8));
    check(plugin.step(memory) == Result::TRAP && state.readRegister(17) == 0x1020 &&
          state.readRegister(18) == 0x1100, "delay-slot trap saves nonconsecutive PC/nPC");

    // RETT priority, including simultaneous user, WIM and alignment faults.
    for (bool et : {false, true}) for (bool s : {false, true})
        for (bool invalid : {false, true}) for (bool misaligned : {false, true}) {
            prepare(format3(0, 0x39, 1, true, 0), (et ? 0x20U : 0U) | (s ? 0x80U : 0U) | 7U);
            state.setTBR(0x23a0);
            state.setWIM(invalid ? 1 : 0);
            state.writeRegister(1, misaligned ? 0x1235 : 0x1234);
            const uint32_t before = state.psr();
            const auto result = plugin.step(memory);
            const uint8_t tt = et ? (s ? 2 : 3) : !s ? 3 : invalid ? 6 : misaligned ? 7 : 0;
            if (et) {
                check(result == Result::TRAP && state.tbr() == (0x2000U | (uint32_t(tt) << 4)) &&
                      state.readRegister(17) == 0x1000 && state.readRegister(18) == 0x1020,
                      "RETT with ET set takes priority trap");
            } else if (tt) {
                check(result == Result::PROCESSOR_ERROR && state.inErrorMode() && state.psr() == before &&
                      state.pc() == 0x1000 && state.npc() == 0x1020 &&
                      state.tbr() == (0x2000U | (uint32_t(tt) << 4)),
                      "RETT error mode changes only TBR.tt");
                const auto image = plugin.serialize_state();
                sparcv8::ISAPlugin restored;
                check(restored.deserialize_state(image) && restored.step(memory) == Result::PROCESSOR_ERROR &&
                      restored.serialize_state() == image, "RETT error snapshot is stable");
            } else {
                check(result == Result::CONTINUE && state.currentWindow() == 0 &&
                      (state.psr() & 0xa0U) == 0x20U && state.pc() == 0x1020 &&
                      state.npc() == 0x1234, "RETT restores user mode and rotates with wraparound");
            }
        }

    for (bool imm : {false, true}) {
        prepare(memoryFormat(1, 4, 1, imm, imm ? 0xfffff000U : 2U));
        state.writeRegister(1, imm ? 0x9000 : 0xfffffffcU);
        state.writeRegister(2, 0x9004);
        const uint32_t address = imm ? 0x8000 : 0x9000;
        const uint32_t data = state.readRegister(1);
        check(plugin.step(memory) == Result::CONTINUE, "word store with aliased base and data");
        uint8_t bytes[4]{};
        memory.Read(address, bytes, 4);
        check(bytes[0] == uint8_t(data >> 24) && bytes[3] == uint8_t(data), "word store is big endian");
        prepare(memoryFormat(1, 0, 1, imm, imm ? 0xfffff000U : 2U));
        state.writeRegister(1, imm ? 0x9000 : 0xfffffffcU);
        state.writeRegister(2, 0x9004);
        check(plugin.step(memory) == Result::CONTINUE && state.readRegister(1) == data,
              "word load uses original aliased base and wraps");
    }
    prepare(memoryFormat(0, 4, 1, true, 0));
    state.writeRegister(1, 0x8000);
    check(plugin.step(memory) == Result::CONTINUE, "store from g0");
    uint8_t zeros[4]{}, actual[4]{};
    memory.Read(0x8000, actual, 4);
    check(std::equal(actual, actual + 4, zeros), "g0 store writes zero");
    for (uint32_t address : {0x8001U, 0x10000U}) for (uint8_t op : {uint8_t(0), uint8_t(4)}) {
        prepare(memoryFormat(0, op, 1, true, 0));
        state.writeRegister(1, address);
        check(plugin.step(memory) == Result::TRAP && state.tbr() ==
              (address & 3U ? 0x2070U : 0x2090U), "word access faults even with g0");
        memory.Read(0x8000, actual, 4);
        check(std::equal(actual, actual + 4, zeros), "failed store preserves memory");
    }
    ia64::Memory protectedMemory(0x10000, true);
    writeWord(protectedMemory, 0x8000, 0x12345678);
    writeWord(protectedMemory, 0x1000, memoryFormat(2, 4, 1, true, 0));
    writeWord(protectedMemory, 0x1004, memoryFormat(0, 0, 1, true, 0));
    protectedMemory.GetMMU().SetPagePermissions(0x8000, ia64::PermissionFlags::READ);
    plugin.reset();
    state.setPSR(0xa0);
    state.setTBR(0x2000);
    state.setPC(0x1000);
    state.setNPC(0x1004);
    state.writeRegister(1, 0x8000);
    state.writeRegister(2, 0xffffffff);
    check(plugin.step(protectedMemory) == Result::TRAP && state.tbr() == 0x2090,
          "write permission failure enters data access trap");
    uint8_t protectedBytes[4]{};
    protectedMemory.Read(0x8000, protectedBytes, 4);
    check(protectedBytes[0] == 0x12 && protectedBytes[3] == 0x78, "denied store leaves memory intact");
    protectedMemory.GetMMU().SetPagePermissions(0x8000, ia64::PermissionFlags::NONE);
    state.setPSR(0xa0);
    state.setPC(0x1004);
    state.setNPC(0x1008);
    check(plugin.step(protectedMemory) == Result::TRAP && state.tbr() == 0x2090,
          "load to g0 checks read permission");
}

void testGuestRecovery() {
    using Result = ia64::ISAExecutionResult;
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" / "sparc8_recovery.bin";
    std::ifstream fixture(path, std::ios::binary);
    check(bool(fixture), "assembled recovery fixture is available");
    if (!fixture) return;
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(fixture)), {});
    for (bool overflow : {true, false}) {
        ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
        check(vm.init(), "recovery VM initializes");
        if (!vm.getCPUContext(0)) return;
        auto* plugin = dynamic_cast<sparcv8::ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
        check(plugin != nullptr, "recovery uses the production SPARC plugin");
        if (!plugin) return;
        auto& memory = vm.getMemory();
        memory.Write(0x1000, code.data(), code.size());
        auto& state = plugin->cpuState();
        for (uint32_t c = 0; c < 8; ++c) {
            state.setPSR(0xa0U | c);
            for (uint32_t r = 16; r < 32; ++r)
                state.writeRegister(r, 0x10000000U + c * 0x100U + r);
        }
        const uint32_t victim = overflow ? 6 : 0;
        state.setPSR(0xa0U | victim);
        state.writeRegister(14, 0x8000);
        for (uint32_t r = 16; r < 32; ++r)
            if (!overflow) writeWord(memory, 0x8000 + (r - 16) * 4, 0x10000000U + victim * 0x100U + r);
        state.setPSR(0xa0U | (overflow ? 0U : 7U));
        state.writeRegister(6, 0x2400);
        state.writeRegister(7, 0x2200);
        state.setWIM(overflow ? 0x80 : 1);
        state.setTBR(0x2000);
        state.setPC(overflow ? 0x1000 : 0x1100);
        state.setNPC(state.pc() + 4);
        const uint32_t finish = overflow ? 0x1004 : 0x1104;
        unsigned steps = 0, traps = 0, returns = 0;
        while (state.pc() != finish && steps++ < 80) {
            const uint32_t pc = state.pc();
            // Replay every boundary from a serialized CPU and independent memory.
            const auto snapshot = plugin->serialize_state();
            sparcv8::ISAPlugin replay;
            ia64::Memory copy(0x10000, false);
            std::vector<uint8_t> image(0x10000);
            memory.Read(0, image.data(), image.size());
            copy.Write(0, image.data(), image.size());
            check(replay.deserialize_state(snapshot), "recovery snapshot restores");
            const bool stepped = vm.stepCPU(0);
            const auto replayResult = replay.step(copy);
            check(stepped && plugin->serialize_state() == replay.serialize_state(),
                  "recovery continuation matches at each boundary");
            std::vector<uint8_t> a(0x10000), b(0x10000);
            memory.Read(0, a.data(), a.size());
            copy.Read(0, b.data(), b.size());
            check(a == b, "recovery snapshot memory is isolated and matches");
            if (replayResult == Result::TRAP) ++traps;
            else if (replayResult != Result::CONTINUE) { check(false, "recovery executes without error"); break; }
            if (pc == (overflow ? 0x226cU : 0x2474U)) ++returns;
        }
        check(state.pc() == finish && state.npc() == finish + 4 && traps == 1 && returns == 1,
              "guest handler returns and retries original window instruction");
        check(state.currentWindow() == (overflow ? 7U : 0U) && state.wim() == (overflow ? 0x40U : 2U) &&
              state.readRegister(6) == 0x2400U && state.readRegister(7) == 0x2200U,
              "recovery rotates window and WIM");
        for (uint32_t r = 16; r < 32; ++r) {
            uint8_t bytes[4]{};
            memory.Read(0x8000 + (r - 16) * 4, bytes, 4);
            const uint32_t word = (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
                                  (uint32_t(bytes[2]) << 8) | bytes[3];
            check(word == 0x10000000U + victim * 0x100U + r, "guest transfers each local and input");
            state.setPSR((state.psr() & ~31U) | victim);
            check(state.readRegister(r) == word, "victim window retains recovered register");
        }
    }
    // One guest executes an overflow, then an underflow and both retries.
    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    check(vm.init(), "multiple-recovery VM initializes");
    auto* plugin = dynamic_cast<sparcv8::ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
    check(plugin != nullptr, "multiple recovery uses production plugin");
    if (!plugin) return;
    auto& state = plugin->cpuState();
    auto& memory = vm.getMemory();
    memory.Write(0x1000, code.data(), code.size());
    for (uint32_t c = 0; c < 8; ++c) {
        state.setPSR(0xa0 | c);
        for (uint32_t r = 16; r < 32; ++r) state.writeRegister(r, 0x10000000 + c * 0x100 + r);
    }
    state.setPSR(0xa6);
    state.writeRegister(14, 0x8000);
    state.setPSR(0xa0);
    state.writeRegister(14, 0x8040);
    for (uint32_t r = 16; r < 32; ++r) writeWord(memory, 0x8040 + (r - 16) * 4, 0x10000000 + r);
    state.writeRegister(6, 0x2400);
    state.writeRegister(7, 0x2200);
    state.setWIM(0x80);
    state.setTBR(0x2000);
    state.setPC(0x1500);
    state.setNPC(0x1504);
    unsigned overflowCount = 0, underflowCount = 0, steps = 0;
    while (state.pc() != 0x1518 && steps++ < 100) {
        if (!vm.stepCPU(0)) { check(false, "multiple recovery executes"); break; }
        if (state.pc() == 0x2050) ++overflowCount;
        if (state.pc() == 0x2060) ++underflowCount;
    }
    check(state.pc() == 0x1518 && state.currentWindow() == 0 && state.wim() == 2 &&
          overflowCount == 1 && underflowCount == 1, "one guest completes both recovery events");
    for (uint32_t r = 16; r < 32; ++r) {
        check(state.readRegister(r) == 0x10000000 + r, "nested recovery restores victim registers");
        uint8_t bytes[4]{};
        memory.Read(0x8000 + (r - 16) * 4, bytes, 4);
        const uint32_t word = (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
                              (uint32_t(bytes[2]) << 8) | bytes[3];
        check(word == 0x10000600 + r, "nested recovery retains spilled window");
    }
}

// The LEON3 reference machine places RAM at 0x40000000. Keep the reference
// harness sparse while using the production instruction implementation.
class ReferenceMemory final : public ia64::IMemory {
    ia64::Memory memory_{0x20000, false};
    static uint64_t map(uint64_t address) {
        return address >= 0x40000000ULL ? address - 0x40000000ULL + 0x10000 : address;
    }
public:
    void Read(uint64_t a, uint8_t* d, size_t n) const override { memory_.Read(map(a), d, n); }
    void Write(uint64_t a, const uint8_t* d, size_t n) override { memory_.Write(map(a), d, n); }
    void loadBuffer(uint64_t a, const uint8_t* d, size_t n) override { Write(a, d, n); }
    void loadBuffer(uint64_t a, const std::vector<uint8_t>& d) override { Write(a, d.data(), d.size()); }
    size_t GetTotalSize() const override { return 0x40010000ULL; }
    void Clear() override { memory_.Clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }
};

int phase3ReferenceTrace() {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" / "sparc8_recovery.bin";
    std::ifstream fixture(path, std::ios::binary);
    if (!fixture) return 1;
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(fixture)), {});
    struct Case { const char* name; uint32_t pc, cwp, psr, wim; int steps; bool trap; };
    const Case cases[] = {
        {"rdy",0x2600,0,0xa000a0,0,1,false}, {"rdpsr",0x2604,0,0xa000a0,0,1,false},
        {"rdwim",0x2608,0,0xa000a0,0x81,1,false}, {"rdtbr",0x260c,0,0xa000a0,0,1,false},
        {"wry",0x2610,0,0xa000a0,0,1,false}, {"wrpsr",0x2614,0,0xa000a0,0,1,false},
        {"wrwim",0x2618,0,0xa000a0,0,1,false}, {"wrtbr",0x261c,0,0xa000a0,0,1,false},
        {"user_rdpsr",0x2604,0,0x20,0,1,true}, {"user_wim",0x2618,0,0x20,0,1,true},
        {"user_rdy",0x2600,0,0x20,0,1,false}, {"user_wry",0x2610,0,0x20,0,1,false},
        {"invalid_cwp",0x2614,0,0xa000a0,0,1,true},
        {"retry",0x2620,7,0x87,0,2,false}, {"advance",0x2628,7,0x87,0,2,false},
        {"jmpl",0x2620,0,0xa000a0,0,1,false},
        {"jmpl_align",0x2620,0,0xa000a0,0,1,true},
        {"delay_trap",0x2620,0,0xa000a0,0,2,true},
        {"rett_supervisor",0x2624,0,0xa000a0,0,1,true},
        {"rett_user",0x2624,0,0x20,0,1,true},
        {"ld",0x2630,0,0xa000a0,0,1,false}, {"ld_imm",0x2634,0,0xa000a0,0,1,false},
        {"st",0x2638,0,0xa000a0,0,1,false}, {"st_imm",0x263c,0,0xa000a0,0,1,false},
        {"overflow",0x1000,0,0xa000a0,0x80,40,true},
        {"underflow",0x1100,7,0xa000a7,1,40,true}
    };
    for (const auto& item : cases) {
        ReferenceMemory memory;
        memory.Write(0x1000, code.data(), code.size());
        writeWord(memory, 0x3000, 0x01000000);
        writeWord(memory, 0x3100, 0x01000000);
        sparcv8::ISAPlugin plugin;
        auto& s = plugin.cpuState();
        for (uint32_t c = 0; c < 8; ++c) {
            s.setPSR(0xa0 | c);
            for (uint32_t r = 16; r < 32; ++r) s.writeRegister(r, 0x10000000 + c * 0x100 + r);
        }
        for (uint32_t r = 1; r < 8; ++r) s.writeRegister(r, 0x20000000 + r);
        const std::string name = item.name;
        if (name == "overflow" || name == "underflow") {
            const uint32_t victim = name == "overflow" ? 6 : 0;
            s.setPSR(0xa0 | victim);
            s.writeRegister(14, 0x40008000);
            if (name == "underflow")
                for (uint32_t r = 16; r < 32; ++r) writeWord(memory, 0x40008000 + (r-16)*4, 0x10000000 + r);
            s.writeRegister(6, 0x2400);
            s.writeRegister(7, 0x2200);
        }
        s.setPSR(item.psr);
        if (name == "wrpsr") s.writeRegister(1, 0xff5ff0a0);
        if (name == "invalid_cwp") s.writeRegister(1, 0xff5ff0a8);
        if (name == "wrwim") s.writeRegister(2, 0xfff);
        if (name == "wrtbr") { s.writeRegister(3, 0x34567000); s.writeRegister(4, 0); }
        if (name == "retry" || name == "advance" || name == "jmpl" ||
            name == "jmpl_align" || name == "delay_trap" || name == "rett_supervisor" ||
            name == "rett_user") {
            s.writeRegister(17, 0x3000); s.writeRegister(18, 0x3100);
        }
        if (name == "jmpl_align") s.writeRegister(17, 0x3001);
        if (name == "ld" || name == "ld_imm" || name == "st" || name == "st_imm") {
            s.writeRegister(1, name == "ld_imm" ? 0x40009000 :
                name == "st_imm" ? 0x40007001 : 0x40008000);
            s.writeRegister(2, 4);
            writeWord(memory, 0x40008004, 0x12345678);
            writeWord(memory, 0x40008000, 0x89abcdef);
        }
        s.setWIM(item.wim); s.setTBR(0x23a0); s.setY(0x12345678);
        s.setPC(item.pc); s.setNPC(item.pc + 4);
        for (int step = 0; step <= item.steps; ++step) {
            uint8_t data[64]{};
            memory.Read(0x40008000, data, sizeof(data));
            std::cout << "TRACE {\"case\":\"" << name << "\",\"step\":" << step
                      << ",\"pc\":" << s.pc() << ",\"npc\":" << s.npc()
                      << ",\"psr\":" << s.psr() << ",\"wim\":" << s.wim()
                      << ",\"tbr\":" << s.tbr() << ",\"y\":" << s.y() << ",\"regs\":[";
            for (unsigned r = 0; r < 32; ++r) { if (r) std::cout << ','; std::cout << s.readRegister(r); }
            std::cout << "],\"memory\":[";
            for (unsigned i = 0; i < 64; ++i) { if (i) std::cout << ','; std::cout << unsigned(data[i]); }
            std::cout << "]}\n";
            if (step == item.steps) break;
            if ((name == "overflow" && s.pc() == 0x1004) ||
                (name == "underflow" && s.pc() == 0x1104)) break;
            const auto result = plugin.step(memory);
            if (result != ia64::ISAExecutionResult::CONTINUE && result != ia64::ISAExecutionResult::TRAP) return 1;
        }
    }
    return 0;
}
