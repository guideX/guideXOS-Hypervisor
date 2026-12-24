// Included inside the SPARC test namespace.
#include <map>

class SparseSparcMemory final : public ia64::IMemory {
public:
    void Read(uint64_t address, uint8_t* dest, size_t size) const override {
        if (address + size > (uint64_t{1} << 32)) throw std::out_of_range("sparse read range");
        for (size_t i = 0; i < size; ++i) {
            const auto it = bytes_.find(static_cast<uint32_t>(address + i));
            if (it == bytes_.end()) throw std::out_of_range("unmapped sparse read");
            dest[i] = it->second;
        }
    }

    void Write(uint64_t address, const uint8_t* src, size_t size) override {
        if (address + size > (uint64_t{1} << 32)) throw std::out_of_range("sparse write range");
        for (size_t i = 0; i < size; ++i)
            bytes_[static_cast<uint32_t>(address + i)] = src[i];
    }

    void loadBuffer(uint64_t address, const uint8_t* buffer, size_t size) override {
        Write(address, buffer, size);
    }

    void loadBuffer(uint64_t address, const std::vector<uint8_t>& buffer) override {
        Write(address, buffer.data(), buffer.size());
    }

    size_t GetTotalSize() const override { return static_cast<size_t>(uint64_t{1} << 32); }
    void Clear() override { bytes_.clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }

private:
    std::map<uint32_t, uint8_t> bytes_;
};

uint32_t branchWord(uint8_t condition, bool annul, int32_t displacementWords) {
    return (annul ? 1U << 29 : 0U) |
        (static_cast<uint32_t>(condition & 0x0fU) << 25) | (2U << 22) |
        (static_cast<uint32_t>(displacementWords) & 0x3fffffU);
}
void emitPhase4Trace(const std::string& name, unsigned step, const sparcv8::CPUState& state,
                     const sparcv8::ISAPlugin* plugin = nullptr) {
    std::cout << "TRACE {\"case\":\"" << name << "\",\"step\":" << step
              << ",\"pc\":" << state.pc() << ",\"npc\":" << state.npc()
              << ",\"psr\":" << state.psr() << ",\"tbr\":" << state.tbr()
              << ",\"fault\":" << (plugin && plugin->lastFault() ? "true" : "false")
              << ",\"regs\":[";
    for (unsigned r = 0; r < 32; ++r) {
        if (r) std::cout << ',';
        std::cout << state.readRegister(r);
    }
    std::cout << "]}\n";
}

uint32_t arithmeticResultAndICC(uint8_t op3, uint32_t lhs, uint32_t rhs) {
    uint32_t result = 0;
    bool overflow = false;
    bool carry = false;
    switch (op3) {
    case 0x10:
        result = lhs + rhs;
        overflow = ((~(lhs ^ rhs) & (lhs ^ result)) & 0x80000000U) != 0;
        carry = static_cast<uint64_t>(lhs) + rhs > UINT32_MAX;
        break;
    case 0x14:
        result = lhs - rhs;
        overflow = (((lhs ^ rhs) & (lhs ^ result)) & 0x80000000U) != 0;
        carry = lhs < rhs;
        break;
    case 0x11: result = lhs & rhs; break;
    case 0x15: result = lhs & ~rhs; break;
    case 0x12: result = lhs | rhs; break;
    case 0x16: result = lhs | ~rhs; break;
    case 0x13: result = lhs ^ rhs; break;
    case 0x17: result = ~(lhs ^ rhs); break;
    default: throw std::logic_error("unexpected ICC op3 in test helper");
    }
    return (result & 0x80000000U ? 1U << 23 : 0U) |
        (result == 0 ? 1U << 22 : 0U) |
        (overflow ? 1U << 21 : 0U) | (carry ? 1U << 20 : 0U);
}

bool expectedBranchTaken(uint8_t condition, uint8_t icc) {
    const bool n = (icc & 8U) != 0;
    const bool z = (icc & 4U) != 0;
    const bool v = (icc & 2U) != 0;
    const bool c = (icc & 1U) != 0;
    const bool nv = n != v;
    switch (condition) {
    case 0: return false;
    case 1: return z;
    case 2: return z || nv;
    case 3: return nv;
    case 4: return c || z;
    case 5: return c;
    case 6: return n;
    case 7: return v;
    case 8: return true;
    case 9: return !z;
    case 10: return !(z || nv);
    case 11: return !nv;
    case 12: return !(c || z);
    case 13: return !c;
    case 14: return !n;
    case 15: return !v;
    }
    return false;
}

void testICCSettingInstructions() {
    using Result = ia64::ISAExecutionResult;
    ia64::Memory memory(0x2000, false);
    sparcv8::ISAPlugin plugin;
    const std::array<std::pair<uint8_t, const char*>, 8> operations = {{
        {0x10, "addcc"}, {0x14, "subcc"}, {0x11, "andcc"}, {0x15, "andncc"},
        {0x12, "orcc"}, {0x16, "orncc"}, {0x13, "xorcc"}, {0x17, "xnorcc"}
    }};

    // Every physical register index is exercised as both input and destination,
    // including g0 and full source/destination aliasing.
    for (const auto& [op3, mnemonic] : operations) {
        for (uint8_t reg = 0; reg < 32; ++reg) {
            plugin.reset();
            auto& s = plugin.cpuState();
            const uint32_t operand = reg == 0 ? 0U : 0x81234567U ^ (uint32_t(reg) * 0x01010101U);
            s.setPSR(0xa5a5a003U);
            s.writeRegister(reg, operand);
            s.setPC(0x1000);
            s.setNPC(0x1004);
            writeWord(memory, 0x1000, format3(reg, op3, reg, false, reg));
            const uint32_t oldPSR = s.psr();
            const uint32_t expected = arithmeticResultAndICC(op3, operand, operand);
            const auto decoded = plugin.decode(memory);
            check(decoded.valid && decoded.disassembly.find(mnemonic) == 0,
                  std::string(mnemonic) + " decodes for aliased register r" + std::to_string(reg));
            check(plugin.step(memory) == Result::CONTINUE &&
                  s.readRegister(reg) == (reg == 0 ? 0U : (op3 == 0x10 ? operand + operand :
                      op3 == 0x14 ? 0U : op3 == 0x11 || op3 == 0x12 ? operand :
                      op3 == 0x15 ? 0U : op3 == 0x16 || op3 == 0x17 ? UINT32_MAX : 0U)) &&
                  s.psr() == ((oldPSR & ~0x00f00000U) | expected),
                  std::string(mnemonic) + " writes its aliased result and exact ICC for r" + std::to_string(reg));
            check(s.readRegister(0) == 0, "%g0 stays zero after CC-setting operations");
        }
    }

    const std::array<int32_t, 5> immediates = {-4096, -1, 0, 1, 4095};
    const std::array<uint32_t, 4> lhsValues = {0U, 0x7fffffffU, 0x80000000U, 0xffffffffU};
    for (const auto& [op3, mnemonic] : operations) {
        for (int32_t immediate : immediates) {
            for (uint32_t lhs : lhsValues) {
                plugin.reset();
                auto& s = plugin.cpuState();
                s.setPSR(0xa5a5a003U);
                s.setPC(0x1000);
                s.setNPC(0x1004);
                s.writeRegister(3, lhs);
                const uint32_t rhs = static_cast<uint32_t>(immediate);
                const uint32_t oldPSR = s.psr();
                writeWord(memory, 0x1000, format3(5, op3, 3, true, rhs));
                const auto decoded = plugin.decode(memory);
                const uint32_t expected = arithmeticResultAndICC(op3, lhs, rhs);
                check(decoded.valid && decoded.disassembly.find(std::to_string(immediate)) != std::string::npos,
                      std::string(mnemonic) + " sign-extends simm13 " + std::to_string(immediate));
                check(plugin.step(memory) == Result::CONTINUE &&
                      s.readRegister(5) == (op3 == 0x10 ? lhs + rhs : op3 == 0x14 ? lhs - rhs :
                          op3 == 0x11 ? lhs & rhs : op3 == 0x15 ? lhs & ~rhs :
                          op3 == 0x12 ? lhs | rhs : op3 == 0x16 ? lhs | ~rhs :
                          op3 == 0x13 ? lhs ^ rhs : ~(lhs ^ rhs)) &&
                      s.psr() == ((oldPSR & ~0x00f00000U) | expected),
                      std::string(mnemonic) + " result, ICC, and unrelated PSR fields match boundary case");
            }
        }
    }

    // Non-CC forms retain every ICC bit, even when their result would imply a
    // different condition code.
    for (uint8_t op3 = 0; op3 < 8; ++op3) {
        plugin.reset();
        auto& s = plugin.cpuState();
        s.setPSR(0xa5f5a003U);
        s.setPC(0x1000);
        s.setNPC(0x1004);
        s.writeRegister(1, 0xffffffffU);
        writeWord(memory, 0x1000, format3(2, op3, 1, true, 1));
        const uint32_t before = s.psr();
        check(plugin.step(memory) == Result::CONTINUE && s.psr() == before,
              "non-CC arithmetic/logical op3 " + std::to_string(op3) + " preserves ICC");
    }
}

void testBiccConditionsAndEncoding() {
    using Result = ia64::ISAExecutionResult;
    ia64::Memory memory(0x2000, false);
    sparcv8::ISAPlugin plugin;
    const std::array<const char*, 16> names = {{
        "bn", "be", "ble", "bl", "bleu", "bcs", "bneg", "bvs",
        "ba", "bne", "bg", "bge", "bgu", "bcc", "bpos", "bvc"
    }};
    for (uint8_t condition = 0; condition < 16; ++condition) {
        for (uint8_t icc = 0; icc < 16; ++icc) {
            plugin.reset();
            auto& s = plugin.cpuState();
            s.setPSR(0xa0U | (uint32_t(icc) << 20));
            s.setPC(0x1000);
            s.setNPC(0x1020); // deliberately distinct from PC + 4
            writeWord(memory, 0x1000, branchWord(condition, false, 3));
            const auto decoded = plugin.decode(memory);
            const bool taken = expectedBranchTaken(condition, icc);
            check(decoded.valid && decoded.disassembly.find(names[condition]) == 0,
                  std::string("Bicc condition decodes as ") + names[condition]);
            check(plugin.step(memory) == Result::CONTINUE && s.pc() == 0x1020 &&
                  s.npc() == (taken ? 0x100cU : 0x1024U) && !s.annulNextInstruction(),
                  std::string("Bicc ") + names[condition] + " evaluates ICC combination " +
                  std::to_string(icc) + " and uses PC-relative target");
        }
    }

    const std::array<std::pair<uint8_t, std::string>, 4> aliases = {{
        {9, "bne"}, {1, "be"}, {13, "bcc"}, {5, "bcs"}
    }};
    for (const auto& [condition, canonical] : aliases) {
        plugin.reset();
        plugin.cpuState().setPC(0x1000);
        writeWord(memory, 0x1000, branchWord(condition, true, -2));
        const auto decoded = plugin.decode(memory);
        check(decoded.valid && decoded.disassembly.find(canonical + ",a") == 0 &&
              decoded.disassembly.find("0xff8") != std::string::npos,
              "branch alias encoding disassembles to canonical " + canonical + ",a");
    }

    SparseSparcMemory sparse;
    sparcv8::ISAPlugin wrapPlugin;
    auto& wrapState = wrapPlugin.cpuState();
    wrapState.setPC(0xfffffff8U);
    wrapState.setNPC(0x12345678U);
    const uint32_t positiveLimit = (1U << 21) - 1U;
    writeWord(sparse, 0xfffffff8U, branchWord(8, false, static_cast<int32_t>(positiveLimit)));
    const auto positive = wrapPlugin.decode(sparse);
    check(positive.valid && positive.disassembly.find("0x7ffff4") != std::string::npos &&
          wrapPlugin.step(sparse) == Result::CONTINUE && wrapState.npc() == 0x007ffff4U,
          "positive disp22 maximum wraps the PC-relative target at 32 bits");
    wrapPlugin.reset();
    wrapState.setPC(8);
    wrapState.setNPC(0x12345678U);
    const int32_t negativeLimit = -(1 << 21);
    writeWord(sparse, 8, branchWord(8, false, negativeLimit));
    const auto negative = wrapPlugin.decode(sparse);
    check(negative.valid && negative.disassembly.find("0xff800008") != std::string::npos &&
          wrapPlugin.step(sparse) == Result::CONTINUE && wrapState.npc() == 0xff800008U,
          "negative disp22 minimum sign-extends and wraps at 32 bits");
}

void testAssembledICCBranchFixture() {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" /
        "sparc8_icc_branches.bin";
    std::ifstream fixture(path, std::ios::binary);
    check(bool(fixture), "GNU assembled ICC and Bicc fixture is available");
    if (!fixture) return;
    const std::vector<uint8_t> image((std::istreambuf_iterator<char>(fixture)), {});
    check(image.size() == 0x144, "GNU fixture contains 16 CC operations and 32 branches");
    if (image.size() != 0x144) return;
    ia64::Memory memory(0x4000, false);
    memory.Write(0x1000, image.data(), image.size());
    sparcv8::ISAPlugin plugin;
    plugin.cpuState().setPC(0x1000);
    const std::array<const char*, 16> operationNames = {{
        "addcc", "subcc", "andcc", "andncc", "orcc", "orncc", "xorcc", "xnorcc",
        "addcc", "subcc", "andcc", "andncc", "orcc", "orncc", "xorcc", "xnorcc"
    }};
    for (unsigned i = 0; i < operationNames.size(); ++i) {
        const auto decoded = plugin.decode(memory);
        check(decoded.valid && decoded.disassembly.find(operationNames[i]) == 0,
              "GNU assembled CC instruction " + std::to_string(i) + " decodes and disassembles");
        plugin.cpuState().setPC(0x1000 + (i + 1) * 4U);
    }
    const std::array<const char*, 16> branchNames = {{
        "bn", "be", "ble", "bl", "bleu", "bcs", "bneg", "bvs",
        "ba", "bne", "bg", "bge", "bgu", "bcc", "bpos", "bvc"
    }};
    for (bool annul : {false, true}) {
        const uint32_t base = annul ? 0x10c0U : 0x1040U;
        for (unsigned cond = 0; cond < 16; ++cond) {
            plugin.cpuState().setPC(base + cond * 8U);
            const auto decoded = plugin.decode(memory);
            const std::string expected = std::string(branchNames[cond]) + (annul ? ",a" : "");
            check(decoded.valid && decoded.disassembly.find(expected) == 0 &&
                  decoded.disassembly.find("0x1140") != std::string::npos,
                  "GNU assembled Bicc encoding " + expected + " has the expected target");
        }
    }
}

int phase4ReferenceTrace() {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" /
        "sparc8_icc_branches.bin";
    std::ifstream fixture(path, std::ios::binary);
    if (!fixture) return 1;
    const std::vector<uint8_t> image((std::istreambuf_iterator<char>(fixture)), {});
    ia64::Memory memory(0x4000, false);
    memory.Write(0x1000, image.data(), image.size());
    const std::array<uint8_t, 8> op3s = {0x10, 0x14, 0x11, 0x15, 0x12, 0x16, 0x13, 0x17};
    const std::array<std::pair<uint32_t, uint32_t>, 5> operands = {{
        {0, 0}, {0x7fffffffU, 1}, {0xffffffffU, 1},
        {0x80000000U, 0xffffffffU}, {0x12345678U, 0x87654321U}
    }};
    for (unsigned op = 0; op < op3s.size(); ++op) {
        for (unsigned sample = 0; sample < operands.size(); ++sample) {
            sparcv8::ISAPlugin plugin;
            auto& state = plugin.cpuState();
            state.setPSR(0xa0);
            state.setPC(0x1000 + op * 4U);
            state.setNPC(state.pc() + 4U);
            state.writeRegister(1, operands[sample].first);
            state.writeRegister(2, operands[sample].second);
            const std::string name = "cc_reg_" + std::to_string(op3s[op]) + "_" +
                std::to_string(sample);
            emitPhase4Trace(name, 0, state, &plugin);
            if (plugin.step(memory) != ia64::ISAExecutionResult::CONTINUE) return 1;
            emitPhase4Trace(name, 1, state, &plugin);
        }
    }
    const std::array<uint32_t, 5> immediateLHS = {
        0U, 1U, 0x7fffffffU, 0x80000000U, 0xffffffffU
    };
    for (unsigned op = 0; op < op3s.size(); ++op) {
        for (unsigned sample = 0; sample < immediateLHS.size(); ++sample) {
            sparcv8::ISAPlugin plugin;
            auto& state = plugin.cpuState();
            state.setPSR(0xa0);
            state.setPC(0x1020 + op * 4U);
            state.setNPC(state.pc() + 4U);
            state.writeRegister(1, immediateLHS[sample]);
            const std::string name = "cc_imm_" + std::to_string(op3s[op]) + "_" +
                std::to_string(sample);
            emitPhase4Trace(name, 0, state, &plugin);
            if (plugin.step(memory) != ia64::ISAExecutionResult::CONTINUE) return 1;
            emitPhase4Trace(name, 1, state, &plugin);
        }
    }

    for (uint8_t condition = 0; condition < 16; ++condition) {
        for (uint8_t icc = 0; icc < 16; ++icc) {
            for (bool annul : {false, true}) {
                sparcv8::ISAPlugin plugin;
                auto& state = plugin.cpuState();
                state.setPSR(0xa0U | (uint32_t(icc) << 20));
                const uint32_t pc = (annul ? 0x10c0U : 0x1040U) + condition * 8U;
                state.setPC(pc);
                state.setNPC(pc + 4U);
                state.writeRegister(5, 0x40U);
                const std::string name = "bicc_" + std::to_string(condition) + "_" +
                    std::to_string(icc) + "_" + (annul ? "a1" : "a0");
                emitPhase4Trace(name, 0, state, &plugin);
                if (plugin.step(memory) != ia64::ISAExecutionResult::CONTINUE) return 1;
                emitPhase4Trace(name, 1, state, &plugin);
                if (plugin.step(memory) != ia64::ISAExecutionResult::CONTINUE) return 1;
                emitPhase4Trace(name, 2, state, &plugin);
            }
        }
    }

    const auto faultPath = std::filesystem::path(__FILE__).parent_path() / "fixtures" /
        "sparc8_icc_delay_faults.bin";
    std::ifstream faultFixture(faultPath, std::ios::binary);
    if (!faultFixture) return 1;
    const std::vector<uint8_t> faultImage((std::istreambuf_iterator<char>(faultFixture)), {});
    ia64::Memory faultMemory(0x4000, false);
    faultMemory.Write(0x1000, faultImage.data(), faultImage.size());
    for (const bool annulled : {false, true}) {
        sparcv8::ISAPlugin plugin;
        auto& state = plugin.cpuState();
        state.setPSR(annulled ? 0x004000a0U : 0xa0U);
        state.setTBR(0x2000);
        state.setPC(annulled ? 0x1030U : 0x1000U);
        state.setNPC(state.pc() + 4U);
        state.writeRegister(1, 0x10001U);
        const std::string name = annulled ? "fault_annulled" : "fault_executing";
        emitPhase4Trace(name, 0, state, &plugin);
        if (plugin.step(faultMemory) != ia64::ISAExecutionResult::CONTINUE) return 1;
        emitPhase4Trace(name, 1, state, &plugin);
        const auto delayResult = plugin.step(faultMemory);
        if (annulled && delayResult != ia64::ISAExecutionResult::CONTINUE) return 1;
        if (!annulled && delayResult != ia64::ISAExecutionResult::TRAP) return 1;
        emitPhase4Trace(name, 2, state, &plugin);
    }
    return 0;
}

void testBiccDelayAndAnnul() {
    using Result = ia64::ISAExecutionResult;
    ia64::Memory memory(0x4000, false);
    struct DelayCase {
        uint8_t condition;
        bool annul;
        uint32_t psr;
        bool taken;
        bool executeDelay;
        const char* name;
    };
    const std::array<DelayCase, 8> cases = {{
        {8, false, 0xa0, true, true, "BA, annul clear"},
        {8, true, 0xa0, true, false, "BA, annul set"},
        {0, false, 0xa0, false, true, "BN, annul clear"},
        {0, true, 0xa0, false, false, "BN, annul set"},
        {9, false, 0xa0, true, true, "conditional taken, annul clear"},
        {9, true, 0xa0, true, true, "conditional taken, annul set"},
        {9, false, 0x004000a0U, false, true, "conditional not taken, annul clear"},
        {9, true, 0x004000a0U, false, false, "conditional not taken, annul set"}
    }};
    const uint32_t delayOp = format3(1, 0x00, 1, true, 1);
    for (const DelayCase& item : cases) {
        sparcv8::ISAPlugin plugin;
        auto& s = plugin.cpuState();
        s.setPSR(item.psr);
        s.setPC(0x1000);
        s.setNPC(0x1010);
        s.writeRegister(1, 40);
        writeWord(memory, 0x1000, branchWord(item.condition, item.annul, 8));
        writeWord(memory, 0x1010, delayOp);
        const auto branchResult = plugin.step(memory);
        const uint32_t target = 0x1020;
        check(branchResult == Result::CONTINUE && s.pc() == 0x1010 &&
              s.npc() == (item.taken ? target : 0x1014U) &&
              s.annulNextInstruction() == !item.executeDelay,
              std::string(item.name) + " establishes delayed PC/nPC and annul state");
        check(plugin.step(memory) == Result::CONTINUE &&
              s.readRegister(1) == (item.executeDelay ? 41U : 40U) &&
              s.pc() == (item.taken ? target : 0x1014U) &&
              s.npc() == (item.taken ? target + 4U : 0x1018U) &&
              !s.annulNextInstruction(),
              std::string(item.name) + " executes or skips the delay instruction exactly once");
    }

    // Conditional not-taken with annul set skips the slot. The slot's data
    // access would trap if fetched and executed.
    sparcv8::ISAPlugin skipFault;
    auto& skipped = skipFault.cpuState();
    skipped.setPSR(0x004000a0U);
    skipped.setTBR(0x2000);
    skipped.setPC(0x1000);
    skipped.setNPC(0x5000);
    skipped.writeRegister(1, 0x10000U);
    writeWord(memory, 0x1000, branchWord(9, true, 4)); // BNE,a with Z=1
    check(skipFault.step(memory) == Result::CONTINUE && skipped.annulNextInstruction(),
          "annulled faulting delay slot becomes pending without a trap");
    check(skipFault.step(memory) == Result::CONTINUE && !skipped.inErrorMode() &&
          skipped.pc() == 0x5004U && skipped.npc() == 0x5008U && !skipFault.lastFault(),
          "annulled inaccessible load is not fetched and cannot produce its trap");

    // A real data fault in an executing delay slot traps with the delay-slot
    // PC and resolved branch target saved in the trap window.
    sparcv8::ISAPlugin faultPlugin;
    auto& fault = faultPlugin.cpuState();
    fault.setPSR(0xa0);
    fault.setTBR(0x2000);
    fault.setPC(0x1000);
    fault.setNPC(0x1004);
    fault.writeRegister(1, 0x10000U);
    writeWord(memory, 0x1000, branchWord(8, false, 8));
    writeWord(memory, 0x1004, 0xc0000000U | (2U << 25) | (1U << 14) | (1U << 13));
    check(faultPlugin.step(memory) == Result::CONTINUE && fault.pc() == 0x1004 && fault.npc() == 0x1020,
          "taken branch leaves its target in nPC before an executing delay fault");
    check(faultPlugin.step(memory) == Result::TRAP && fault.pc() == 0x2090 && fault.npc() == 0x2094 &&
          fault.tbr() == 0x2090 && fault.readRegister(17) == 0x1004 && fault.readRegister(18) == 0x1020,
          "executing delay-slot data fault saves delay PC and branch target nPC");

    // Snapshot and replay both the pending delay instruction and its annulled
    // form. The version-2 state remains loadable with no pending annul state.
    for (bool annul : {false, true}) {
        sparcv8::ISAPlugin original;
        auto& s = original.cpuState();
        s.setPSR(annul ? 0x004000a0U : 0xa0U);
        s.setPC(0x1000);
        s.setNPC(0x100c);
        s.writeRegister(1, 17);
        writeWord(memory, 0x1000, branchWord(annul ? 9 : 8, annul, 5));
        writeWord(memory, 0x100c, delayOp);
        const auto beforeBranch = original.serialize_state();
        sparcv8::ISAPlugin beforeReplay;
        check(beforeReplay.deserialize_state(beforeBranch) && original.step(memory) == Result::CONTINUE &&
              beforeReplay.step(memory) == Result::CONTINUE &&
              beforeReplay.serialize_state() == original.serialize_state(),
              "branch snapshot before execution resumes identically");
        const auto afterBranch = original.serialize_state();
        sparcv8::ISAPlugin delayReplay;
        check(delayReplay.deserialize_state(afterBranch) && s.annulNextInstruction() == annul &&
              original.step(memory) == Result::CONTINUE && delayReplay.step(memory) == Result::CONTINUE &&
              delayReplay.serialize_state() == original.serialize_state(),
              "branch snapshot with delay state resumes identically");
    }
    sparcv8::CPUState v3State;
    auto current = v3State.serializeBytes();
    current.resize(current.size() - sizeof(uint32_t));
    current[4] = 2; current[5] = 0; current[6] = 0; current[7] = 0;
    sparcv8::CPUState legacy;
    check(legacy.deserializeBytes(current) && !legacy.annulNextInstruction(),
          "SPV8 version-2 snapshots remain compatible after the state extension");
}

void testPhase4SnapshotContinuation() {
    using Result = ia64::ISAExecutionResult;
    ia64::Memory memory(0x4000, false);
    const std::array<uint8_t, 8> ccOps = {0x10, 0x14, 0x11, 0x15, 0x12, 0x16, 0x13, 0x17};
    const uint32_t nop = 0x01000000U;
    const auto memoryImage = [&] {
        std::vector<uint8_t> bytes(memory.GetTotalSize());
        memory.Read(0, bytes.data(), bytes.size());
        return bytes;
    };
    for (uint8_t op3 : ccOps) {
        writeWord(memory, 0x1000, format3(3, op3, 1, false, 2));
        writeWord(memory, 0x1004, nop);
        sparcv8::ISAPlugin original;
        original.cpuState().setPSR(0xa5a5a003U);
        original.cpuState().setPC(0x1000);
        original.cpuState().setNPC(0x1004);
        original.cpuState().writeRegister(1, 0x7fffffffU);
        original.cpuState().writeRegister(2, 1U);
        const auto beforeMemory = memoryImage();
        const auto before = original.serialize_state();
        sparcv8::ISAPlugin beforeReplay;
        const bool loadedBefore = beforeReplay.deserialize_state(before);
        const auto originalResult = original.step(memory);
        const auto replayResult = beforeReplay.step(memory);
        const auto after = original.serialize_state();
        check(loadedBefore && originalResult == Result::CONTINUE && replayResult == originalResult &&
              beforeReplay.serialize_state() == after,
              "pre-instruction snapshot reproduces CC op3 " + std::to_string(op3));

        sparcv8::ISAPlugin afterReplay;
        const bool loadedAfter = afterReplay.deserialize_state(after);
        const auto originalContinuation = original.step(memory);
        const auto replayContinuation = afterReplay.step(memory);
        check(loadedAfter && originalContinuation == Result::CONTINUE &&
              replayContinuation == originalContinuation &&
              afterReplay.serialize_state() == original.serialize_state() &&
              memoryImage() == beforeMemory,
              "post-instruction snapshot resumes CC op3 " + std::to_string(op3));
    }

    // Exercise taken and fall-through paths with annul both clear and set.
    for (bool taken : {false, true}) {
        for (bool annul : {false, true}) {
            writeWord(memory, 0x1000, branchWord(9, annul, 5)); // BNE
            writeWord(memory, 0x1004, format3(1, 0x00, 1, true, 1));
            writeWord(memory, 0x1008, nop);
            sparcv8::ISAPlugin original;
            original.cpuState().setPSR(0xa0U | (taken ? 0U : 1U << 22));
            original.cpuState().setPC(0x1000);
            original.cpuState().setNPC(0x1004);
            original.cpuState().writeRegister(1, 20);
            const auto beforeMemory = memoryImage();
            const auto before = original.serialize_state();
            sparcv8::ISAPlugin beforeReplay;
            const bool loadedBefore = beforeReplay.deserialize_state(before);
            const auto branchResult = original.step(memory);
            const auto replayBranchResult = beforeReplay.step(memory);
            check(loadedBefore && branchResult == Result::CONTINUE &&
                  replayBranchResult == branchResult &&
                  beforeReplay.serialize_state() == original.serialize_state(),
                  std::string("pre-branch snapshot resumes ") + (taken ? "taken" : "fall-through") +
                      (annul ? " annul" : " ordinary") + " path");

            const auto afterBranch = original.serialize_state();
            sparcv8::ISAPlugin delayReplay;
            const bool loadedDelay = delayReplay.deserialize_state(afterBranch);
            const auto delayResult = original.step(memory);
            const auto replayDelayResult = delayReplay.step(memory);
            check(loadedDelay && delayResult == Result::CONTINUE && replayDelayResult == delayResult &&
                  delayReplay.serialize_state() == original.serialize_state() &&
                  memoryImage() == beforeMemory,
                  std::string("snapshot between branch and delay resumes ") +
                      (taken ? "taken" : "fall-through") + (annul ? " annul" : " ordinary") +
                      " path");
        }
    }

    // Restore a snapshot immediately before a delay-slot data fault, then
    // compare trap state and continuation from the handler against uninterrupted execution.
    writeWord(memory, 0x1000, branchWord(8, false, 8));
    writeWord(memory, 0x1004, 0xc0000000U | (2U << 25) | (1U << 14) | (1U << 13));
    writeWord(memory, 0x2090, nop);
    sparcv8::ISAPlugin original;
    original.cpuState().setPSR(0xa0);
    original.cpuState().setTBR(0x2000);
    original.cpuState().setPC(0x1000);
    original.cpuState().setNPC(0x1004);
    original.cpuState().writeRegister(1, 0x10000U);
    std::vector<uint8_t> memoryBeforeFault(memory.GetTotalSize());
    memory.Read(0, memoryBeforeFault.data(), memoryBeforeFault.size());
    check(original.step(memory) == Result::CONTINUE, "fault-snapshot fixture branch executes");
    const auto beforeFault = original.serialize_state();
    sparcv8::ISAPlugin faultReplay;
    const bool loadedFault = faultReplay.deserialize_state(beforeFault);
    const auto faultResult = original.step(memory);
    const auto replayFaultResult = faultReplay.step(memory);
    const auto memoryAfterFault = [&] {
        std::vector<uint8_t> bytes(memory.GetTotalSize());
        memory.Read(0, bytes.data(), bytes.size());
        return bytes;
    }();
    check(loadedFault && faultResult == Result::TRAP && replayFaultResult == faultResult &&
          faultReplay.serialize_state() == original.serialize_state() &&
          faultReplay.lastFault().has_value() && original.lastFault().has_value() &&
          faultReplay.lastFault()->expectedTrapType == original.lastFault()->expectedTrapType &&
          memoryAfterFault == memoryBeforeFault,
          "delay-fault snapshot reproduces trap state, fault record, and memory");
    const auto afterFault = original.serialize_state();
    sparcv8::ISAPlugin handlerReplay;
    const bool loadedHandler = handlerReplay.deserialize_state(afterFault);
    const auto handlerResult = original.step(memory);
    const auto replayHandlerResult = handlerReplay.step(memory);
    check(loadedHandler && handlerResult == Result::CONTINUE && replayHandlerResult == handlerResult &&
          handlerReplay.serialize_state() == original.serialize_state(),
          "post-trap snapshot resumes the handler identically");
}

void testBiccJMPLRETTAndVMIsolation() {
    using Result = ia64::ISAExecutionResult;
    ia64::Memory memory(0x5000, false);
    sparcv8::ISAPlugin plugin;
    auto& s = plugin.cpuState();
    s.setPSR(0xa0);
    s.setPC(0x1000);
    s.setNPC(0x1004);
    s.writeRegister(1, 0x3000);
    writeWord(memory, 0x1000, branchWord(8, false, 4));
    writeWord(memory, 0x1004, format3(0, 0, 0, true, 0));
    writeWord(memory, 0x1010, format3(2, 0x38, 1, true, 0)); // JMPL %g1, %g2
    writeWord(memory, 0x1014, format3(3, 0x00, 3, true, 1));
    check(plugin.step(memory) == Result::CONTINUE && plugin.step(memory) == Result::CONTINUE &&
          s.pc() == 0x1010 && s.npc() == 0x1014,
          "Bicc delay completion reaches a JMPL sequence at its target");
    check(plugin.step(memory) == Result::CONTINUE && s.pc() == 0x1014 && s.npc() == 0x3000 &&
          s.readRegister(2) == 0x1010 && plugin.step(memory) == Result::CONTINUE &&
          s.pc() == 0x3000 && s.npc() == 0x3004 && s.readRegister(3) == 1,
          "JMPL target and delay execute after an ordinary Bicc transfer");

    plugin.reset();
    s.setPSR(0x80); // supervisor, traps disabled for RETT
    s.setPC(0x1000);
    s.setNPC(0x1004);
    s.writeRegister(1, 0x3000);
    writeWord(memory, 0x1000, branchWord(8, false, 4));
    writeWord(memory, 0x1004, 0x01000000U);
    writeWord(memory, 0x1010, format3(0, 0x39, 1, true, 0));
    writeWord(memory, 0x3000, 0x01000000U);
    check(plugin.step(memory) == Result::CONTINUE && plugin.step(memory) == Result::CONTINUE &&
          s.pc() == 0x1010 && s.npc() == 0x1014 && plugin.step(memory) == Result::CONTINUE &&
          s.pc() == 0x1014 && s.npc() == 0x3000 && plugin.step(memory) == Result::CONTINUE &&
          s.pc() == 0x3000 && s.npc() == 0x3004,
          "Bicc target reaches RETT and preserves its delayed return sequence");

    ia64::VirtualMachine first(0x4000, 1, "SPARC-V8");
    ia64::VirtualMachine second(0x4000, 1, "SPARC-V8");
    check(first.init() && second.init(), "two production SPARC VMs initialize independently");
    auto* firstPlugin = dynamic_cast<sparcv8::ISAPlugin*>(first.getCPUContext(0)->isaPlugin.get());
    auto* secondPlugin = dynamic_cast<sparcv8::ISAPlugin*>(second.getCPUContext(0)->isaPlugin.get());
    check(firstPlugin && secondPlugin && firstPlugin != secondPlugin,
          "production VMs own distinct SPARC plugin instances");
    if (firstPlugin && secondPlugin) {
        writeWord(first.getMemory(), 0x1000, branchWord(8, true, 2));
        writeWord(second.getMemory(), 0x1000, branchWord(8, false, 2));
        writeWord(first.getMemory(), 0x1004, format3(1, 0x00, 1, true, 1));
        writeWord(second.getMemory(), 0x1004, format3(1, 0x00, 1, true, 1));
        firstPlugin->cpuState().setPC(0x1000);
        firstPlugin->cpuState().setNPC(0x1004);
        firstPlugin->cpuState().writeRegister(1, 10);
        secondPlugin->cpuState().setPC(0x1000);
        secondPlugin->cpuState().setNPC(0x1004);
        secondPlugin->cpuState().writeRegister(1, 20);
        check(first.stepCPU(0) && second.stepCPU(0) && first.stepCPU(0) && second.stepCPU(0) &&
              firstPlugin->cpuState().readRegister(1) == 10 &&
              secondPlugin->cpuState().readRegister(1) == 21 &&
              !firstPlugin->cpuState().annulNextInstruction() &&
              !secondPlugin->cpuState().annulNextInstruction(),
              "two VM branch and annul states continue without sharing mutable registers");
    }
}

void testProductionBranchRecoveryFixture() {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" / "sparc8_phase4.bin";
    std::ifstream fixture(path, std::ios::binary);
    check(bool(fixture), "SPARC8-4 assembled branch recovery fixture is available");
    if (!fixture) return;
    const std::vector<uint8_t> image((std::istreambuf_iterator<char>(fixture)), {});
    check(image.size() >= 0x9c, "branch recovery fixture contains its data-access vector");
    if (image.size() < 0x9c) return;
    ia64::VirtualMachine vm(0x4000, 1, "SPARC-V8");
    vm.getMemory().Write(0x2000, image.data(), image.size());
    check(vm.init(), "production branch recovery VM initializes");
    auto* plugin = dynamic_cast<sparcv8::ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
    check(plugin != nullptr, "production branch recovery fixture uses SPARC V8 plugin");
    if (!plugin) return;
    auto& state = plugin->cpuState();
    state.setPSR(0xa0);
    state.setTBR(0x2000);
    state.setPC(0x2000);
    state.setNPC(0x2004);
    state.writeRegister(1, 0x10000);
    check(vm.stepCPU(0) && state.pc() == 0x2090 && state.npc() == 0x2094 && state.tbr() == 0x2090,
          "production VM enters data-access recovery handler from its guest load");
    check(vm.stepCPU(0) && state.pc() == 0x2094 && state.npc() == 0x2098 &&
          state.annulNextInstruction(),
          "guest recovery handler executes BA,a and records its delay annul");
    check(vm.stepCPU(0) && state.pc() == 0x2098 && state.npc() == 0x209c &&
          state.readRegister(1) == 0x10000 && !state.annulNextInstruction(),
          "guest handler skips its branch delay instruction without changing registers");
    check(vm.stepCPU(0) && state.readRegister(2) == 0x55,
          "guest recovery continues at the independently assembled branch target");
}\n