// BPr qualification through VirtualMachine::step().
uint32_t encodeRegisterBranch(unsigned condition, unsigned reg, bool annul,
                              bool predict, int displacementWords) {
    const uint16_t d = static_cast<uint16_t>(displacementWords);
    return (uint32_t{annul} << 29) | (condition << 25) | (3U << 22) |
           ((uint32_t{d} >> 14) << 20) | (uint32_t{predict} << 19) |
           (reg << 14) | (d & 0x3fffU);
}

// Interpret the bit pattern as a signed 64-bit integer independently of the
// production sign-bit tests.
bool oracleRegisterBranch(unsigned condition, uint64_t bits) {
    int64_t value;
    std::memcpy(&value, &bits, sizeof(value));
    switch (condition) {
        case 1: return value == 0;
        case 2: return value <= 0;
        case 3: return value < 0;
        case 5: return value != 0;
        case 6: return value > 0;
        case 7: return value >= 0;
        default: throw std::logic_error("reserved condition has no predicate");
    }
}

void testRegisterBranches(const std::string& directory) {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    auto& plugin = *dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
    std::mt19937_64 random(0x5350415243354250ULL);
    size_t cases = 0, takenCount = 0, skippedCount = 0;
    const uint64_t boundaries[] = {0, 1, UINT64_MAX, 0x7fffffffffffffffULL,
        0x8000000000000000ULL, 0x0000000080000000ULL, 0xffffffff7fffffffULL,
        0x00000000ffffffffULL, 0x8000000000000001ULL};
    const int displacements[] = {-32768, -16385, -16384, -1, 0, 1, 16383, 16384, 32767};
    auto run = [&](unsigned cond, unsigned reg, unsigned cwp, uint64_t value,
                   bool annul, bool hint, bool am, int displacement) {
        state.setCWP(static_cast<uint8_t>(cwp));
        const uint16_t banks[] = {0, SPARC64ISAState::PStateAG,
            SPARC64ISAState::PStateIG, SPARC64ISAState::PStateMG};
        state.setPState(static_cast<uint16_t>(banks[cases % 4] |
            (am ? SPARC64ISAState::PStateAM : 0)));
        state.writeRegister(reg, value);
        state.setCCR(static_cast<uint8_t>(cases * 73));
        const uint64_t pc = am ? 0x100000100ULL : 0x100ULL;
        const uint64_t npc = pc + 0x204;
        state.setPCAndNPC(pc, npc);
        const uint32_t word = encodeRegisterBranch(cond, reg, annul, hint, displacement);
        writeInstruction(memory, 0x100, word);
        const bool taken = oracleRegisterBranch(cond, state.readRegister(reg));
        const uint64_t target = pc + static_cast<uint64_t>(int64_t{displacement} * 4);
        const uint64_t nextPC = annul && !taken ? npc + 4 : npc;
        const uint64_t nextNPC = annul && !taken ? npc + 8 : taken ? target : npc + 4;
        std::unique_ptr<SPARC64ISAState> expected;
        if (cases % 257 == 0) {
            expected = std::make_unique<SPARC64ISAState>(state);
            expected->setPCAndNPC(nextPC, nextNPC);
        }
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.getPC() == nextPC && state.getNPC() == nextNPC);
        assert(state.getCCR() == static_cast<uint8_t>(cases * 73));
        assert(state.getTL() == 0 && state.getCWP() == cwp);
        if (expected) {
            std::vector<uint8_t> bytes(expected->getStateSize());
            expected->serialize(bytes.data());
            assert(plugin.serialize_state() == bytes);
        }
        ++cases;
        takenCount += taken;
        skippedCount += annul && !taken;
    };
    for (unsigned cond : {1U, 2U, 3U, 5U, 6U, 7U}) {
        for (unsigned reg = 0; reg < 32; ++reg)
            for (unsigned cwp = 0; cwp < 8; ++cwp)
                for (uint64_t value : {uint64_t{0}, uint64_t{1}, UINT64_MAX})
                    for (bool annul : {false, true}) for (bool hint : {false, true})
                        for (bool am : {false, true})
                            run(cond, reg, cwp, value, annul, hint, am,
                                displacements[cases % 9]);
        for (unsigned i = 0; i < 73; ++i) {
            const uint64_t value = i < 9 ? boundaries[i] : random();
            for (unsigned reg : {0U, 1U, 7U, 8U, 16U, 24U, 31U})
                for (unsigned cwp : {0U, 3U, 7U})
                    for (bool annul : {false, true}) for (bool hint : {false, true})
                        for (bool am : {false, true})
                            run(cond, reg, cwp, value, annul, hint, am,
                                displacements[(i + cwp) % 9]);
        }
        for (int d : displacements) for (bool annul : {false, true})
            for (bool hint : {false, true}) for (bool am : {false, true})
                for (uint64_t value : {uint64_t{0}, uint64_t{1}, UINT64_MAX})
                    run(cond, 1, 0, value, annul, hint, am, d);
    }
    assert(takenCount && skippedCount);
    for (unsigned cond : {0U, 4U}) for (bool bit28 : {false, true})
        for (bool annul : {false, true}) for (bool hint : {false, true}) {
            state.reset();
            state.setCCR(0xa5);
            state.setPCAndNPC(0x100, 0x304);
            writeInstruction(memory, 0x100, encodeRegisterBranch(cond, 1, annul, hint, 1) |
                (uint32_t{bit28} << 28));
            assert(vm.step() && !vm.getCPU().didLastStepRetire());
            const auto frame = state.getTrapStackEntry(1);
            assert(state.getTL() == 1 && frame.tt == 0x10 && frame.tpc == 0x100 && frame.tnpc == 0x304);
            assert(state.getCCR() == 0xa5);
        }
    for (unsigned cond : {1U, 2U, 3U, 5U, 6U, 7U}) {
        state.reset();
        writeInstruction(memory, 0, encodeRegisterBranch(cond, 1, true, true, 1) | (1U << 28));
        assert(vm.step() && !vm.getCPU().didLastStepRetire());
        assert(state.getTrapStackEntry(1).tt == 0x10);
    }

    // A skipped slot cannot write a register. A taken annulled BPr still
    // executes its slot, including the register write.
    for (unsigned cond : {1U, 5U}) {
        state.reset();
        state.writeRegister(1, 1);
        state.writeRegister(2, 7);
        state.setCCR(0xa5);
        writeInstruction(memory, 0, encodeRegisterBranch(cond, 1, true, true, 4));
        writeInstruction(memory, 4, encodeFormat3(0x02, 2, 0, true, 42));
        writeInstruction(memory, 8, 0x01000000);
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.getPC() == (cond == 1 ? 8U : 4U));
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.readRegister(2) == (cond == 1 ? 7U : 42U));
        assert(state.getCCR() == 0xa5 && state.getTL() == 0);
    }

    const auto bytes = loadFixture(directory + "/phase5_bpr_encodings.bin");
    const unsigned conds[] = {1, 2, 3, 5, 6, 7};
    const unsigned regs[] = {0, 8, 16, 24, 7, 31};
    const int deltas[] = {1, 16384, -32768, 32767, -16384, -1};
    const bool annuls[] = {false, true, false, true, false, true};
    const bool hints[] = {false, true, false, false, true, true};
    assert(bytes.size() == 24);
    for (unsigned i = 0; i < 6; ++i) {
        const uint32_t word = (uint32_t{bytes[4*i]} << 24) | (uint32_t{bytes[4*i+1]} << 16) |
            (uint32_t{bytes[4*i+2]} << 8) | bytes[4*i+3];
        assert(word == encodeRegisterBranch(conds[i], regs[i], annuls[i], hints[i], deltas[i]));
        state.reset();
        state.writeRegister(regs[i], i == 0 || i == 1 || i == 3 ? 0 : UINT64_MAX);
        state.setPCAndNPC(0x100, 0x304);
        writeInstruction(memory, 0x100, word);
        const bool taken = oracleRegisterBranch(conds[i], state.readRegister(regs[i]));
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.getPC() == (annuls[i] && !taken ? 0x308 : 0x304));
        assert(state.getNPC() == (annuls[i] && !taken ? 0x30c : taken
            ? 0x100 + static_cast<uint64_t>(int64_t{deltas[i]} * 4) : 0x308));
        const char* expectedText[] = {
            "brz,pn %g0, 0x104", "brlez,a,pt %o0, 0x10100",
            "brlz,pn %l0, 0xfffffffffffe0100", "brnz,a,pn %i0, 0x200fc",
            "brgz,pt %g7, 0xffffffffffff0100", "brgez,a,pt %i7, 0xfc"
        };
        assert(plugin.disassemble(memory, 0x100) == expectedText[i]);
    }
    std::cout << "SPARC64-5 BPr matrix cases=" << cases << " taken=" << takenCount
              << " annulled=" << skippedCount << " independent words=6\n";
}

struct BranchGuestStep {
    uint64_t pc, npc;
    unsigned tl;
    bool retired;
};

void runBranchGuest(const std::string& name, const std::vector<uint8_t>& bytes,
                    uint64_t entry, uint64_t g1, const std::vector<BranchGuestStep>& steps,
                    bool repair = false) {
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64"),
                   restored(64 * 1024, 1, "SPARC64");
    for (VirtualMachine* vm : {&a, &b, &restored}) {
        prepareFlatVM(*vm, bytes);
        auto& plugin = *dynamic_cast<SPARC64ISAPlugin*>(vm->getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
        state.setPCAndNPC(entry, entry + 4);
        state.setCCR(0xa5);
        state.writeRegister(1, g1);
    }
    auto& pa = *dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    auto& pb = *dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
    auto& pr = *dynamic_cast<SPARC64ISAPlugin*>(restored.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(pa.getState());
    for (size_t i = 0; i < steps.size(); ++i) {
        // Repair the retried delay instruction after observing RETRY restore it.
        if (repair && i == 3) {
            for (VirtualMachine* vm : {&a, &b, &restored})
                writeInstruction(dynamic_cast<Memory&>(vm->getMemory()), 0x144, 0x01000000);
        }
        assert(pr.deserialize_state(pa.serialize_state()));
        const uint64_t oldPC = state.getPC();
        assert(a.step() && b.step() && restored.step());
        assert(a.getCPU().didLastStepRetire() == steps[i].retired);
        assert(b.getCPU().didLastStepRetire() == steps[i].retired);
        assert(restored.getCPU().didLastStepRetire() == steps[i].retired);
        assert(pa.serialize_state() == pb.serialize_state());
        assert(pa.serialize_state() == pr.serialize_state());
        assert(state.getPC() == steps[i].pc && state.getNPC() == steps[i].npc);
        assert(state.getTL() == steps[i].tl);
        if (!steps[i].retired) {
            const auto frame = state.getTrapStackEntry(1);
            assert(frame.tt == 0x10 && frame.tpc == entry + 4);
            assert(frame.tnpc == entry + 16);
        }
        if (name == "loop") assert(state.getCCR() == 0xa5);
        if (name == "signed" && i >= 2) assert(state.getCCR() == 0x04);
        if (name == "signed" && i == 2) {
            assert(state.readRegister(1) != 0);
            assert(!oracleBranch(9, state.getCCR() & 15)); // ICC BNE differs from BRNZ.
        }
        std::cout << "fixture=" << name << " step=" << i + 1 << std::hex
                  << " pc=" << oldPC << " next=" << state.getPC() << " npc=" << state.getNPC()
                  << " ccr=" << unsigned(state.getCCR()) << " tl=" << unsigned(state.getTL())
                  << " g1=" << state.readRegister(1) << " g2=" << state.readRegister(2)
                  << " g3=" << state.readRegister(3);
        if (!steps[i].retired) {
            const auto frame = state.getTrapStackEntry(1);
            std::cout << " tpc=" << frame.tpc << " tnpc=" << frame.tnpc;
        }
        std::cout << std::dec << '\n';
    }
    if (name == "loop") assert(state.readRegister(1) == 0 && state.readRegister(2) == 6);
    if (name == "signed") {
        assert(state.readRegister(1) == 0x100000000ULL);
        assert(state.readRegister(3) == 0x8000000000000000ULL);
    }
}

void testSPARC64Phase5(const std::string& directory) {
    testRegisterBranches(directory);
    const auto bytes = loadFixture(directory + "/phase5_bpr.bin");
    const auto retry = loadFixture(directory + "/phase5_bpr_retry.bin");
    runBranchGuest("loop", bytes, 0, 0, {
        {4,8,0,true},{8,12,0,true},
        {12,16,0,true},{16,20,0,true},{20,8,0,true},{8,12,0,true},
        {12,16,0,true},{16,20,0,true},{20,8,0,true},{8,12,0,true},
        {12,16,0,true},{16,20,0,true},{20,24,0,true},{24,28,0,true}});
    runBranchGuest("signed", bytes, 0x80, 0, {
        {0x84,0x88,0,true},{0x88,0x8c,0,true},{0x8c,0x90,0,true},
        {0x90,0x98,0,true},{0x98,0x9c,0,true},{0x9c,0xa0,0,true},
        {0xa0,0xa4,0,true},{0xa4,0xac,0,true},{0xac,0xb0,0,true},
        {0xb0,0xb8,0,true},{0xb8,0xbc,0,true},{0xbc,0xc0,0,true}});
    runBranchGuest("done", bytes, 0x100, 1, {
        {0x104,0x110,0,true},{0x200,0x204,1,false},{0x110,0x114,0,true},
        {0x114,0x118,0,true}});
    runBranchGuest("retry", retry, 0x140, 1, {
        {0x144,0x150,0,true},{0x200,0x204,1,false},{0x144,0x150,0,true},
        {0x150,0x154,0,true},{0x154,0x158,0,true}}, true);
    runBranchGuest("annul", bytes, 0x180, 1, {
        {0x188,0x18c,0,true},{0x18c,0x190,0,true},{0x190,0x194,0,true},
        {0x194,0x198,0,true}});
    runBranchGuest("couple", bytes, 0x1a0, 1, {
        {0x1a4,0x1b0,0,true},{0x1b0,0x1b8,0,true},{0x1b8,0x1bc,0,true},
        {0x1bc,0x1c0,0,true}});
    runBranchGuest("couple-annul", bytes, 0x1c0, 1, {
        {0x1c4,0x1d0,0,true},{0x1d4,0x1d8,0,true},{0x1d8,0x1dc,0,true}});
    std::cout << "SPARC64-5 guest paths=7, steps per VM=46, independent VMs=2 plus restored VM\n";
}
