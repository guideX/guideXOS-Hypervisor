uint32_t windowWord(bool save, unsigned rd, unsigned rs1, bool immediate, unsigned operand) {
    return 0x80000000U | (rd << 25) | ((save ? 0x3cU : 0x3dU) << 19) |
           (rs1 << 14) | (unsigned(immediate) << 13) | (operand & (immediate ? 0x1fffU : 31U));
}

void testWindowOperands() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& plugin = sparcPlugin(vm);
    auto& state = sparcState(plugin);
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    SPARC64ISAState base;
    for (unsigned w = 0; w < 8; ++w) {
        base.setCWP(w);
        for (unsigned r = 8; r < 24; ++r)
            base.writeRegister(r, 0x8000000000000000ULL + 0x101ULL * (w * 16 + r));
    }
    for (unsigned r = 1; r < 8; ++r) base.writeRegister(r, UINT64_MAX - r);
    base.setCCR(0xa5);
    // Independent physical mapping: ins of window w are outs of window w-1.
    for (bool save : {false, true}) for (unsigned w = 0; w < 8; ++w) {
        base.setCWP(w);
        base.setCANSAVE(save ? 6 : 0);
        base.setCANRESTORE(save ? 0 : 6);
        auto physicalRead = [&](unsigned win, unsigned reg) -> uint64_t {
            SPARC64ISAState view = base;
            if (reg >= 24) {
                view.setCWP((win + 7) % 8);
                return view.readRegister(reg - 16);
            }
            view.setCWP(win);
            return view.readRegister(reg);
        };
        for (unsigned rd = 0; rd < 32; ++rd) for (unsigned rs1 = 0; rs1 < 32; ++rs1) {
            for (unsigned operand = 0; operand < 36; ++operand) {
                const bool imm = operand >= 32;
                const unsigned limits[] = {0, 4095, 4096, 8191};
                const unsigned field = imm ? limits[operand - 32] : operand;
                const uint32_t word = windowWord(save, rd, rs1, imm, field);
                state = base;
                state.setPCAndNPC(0, 0x100);
                const uint64_t rhs = imm ? (field >= 4096 ? uint64_t(field) - 8192 : field)
                                         : physicalRead(w, field);
                const uint64_t result = physicalRead(w, rs1) + rhs;
                const unsigned destWindow = (w + (save ? 1 : 7)) % 8;
                SPARC64ISAState expected = state;
                expected.setCWP(destWindow);
                expected.setCANSAVE(save ? 5 : 1);
                expected.setCANRESTORE(save ? 1 : 5);
                expected.writeRegister(rd, result);
                expected.setPCAndNPC(0x100, 0x104);
                writeInstruction(memory, 0, word);
                assert(vm.step() && vm.getCPU().didLastStepRetire());
                assert(plugin.serialize_state() == [&] {
                    std::vector<uint8_t> bytes(expected.getStateSize());
                    expected.serialize(bytes.data());
                    return bytes;
                }());
            }
        }
    }
    std::cout << "Window operand matrix: 589824 cases, complete physical state compared.\n";
}

void testWindowPrivileged() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& plugin = sparcPlugin(vm);
    auto& state = sparcState(plugin);
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    for (unsigned selector = 9; selector <= 14; ++selector) {
        state.setPState(SPARC64ISAState::PStatePriv);
        state.setPCAndNPC(0, 4);
        state.writeRegister(1, 0x1234);
        writeInstruction(memory, 0, encodeWRPR(selector, 1, true, 0x1fff));
        writeInstruction(memory, 4, encodeRDPR(2, selector));
        assert(vm.step() && vm.step());
        const uint64_t mask = selector == 14 ? 63 : 7;
        assert(state.readRegister(2) == ((0x1234ULL ^ UINT64_MAX) & mask));
    }
    for (unsigned other : {0U, 2U}) for (unsigned operation : {0U, 1U}) {
        state.setPCAndNPC(0, 4);
        state.setCANSAVE(2); state.setCANRESTORE(4 - other);
        state.setOTHERWIN(other); state.setCLEANWIN(5);
        writeInstruction(memory, 0, 0x81880000U | (operation << 25));
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.getCANSAVE() == (operation ? (other ? 2 : 1) : 3));
        assert(state.getCANRESTORE() == (operation ? 5 - other : (other ? 4 - other : 3)));
        assert(state.getOTHERWIN() == (other ? 1 : 0));
        assert(state.getCLEANWIN() == (operation ? 6 : 5));
    }
    state.setPCAndNPC(0, 4);
    state.setCANSAVE(7);
    state.setCANRESTORE(0);
    state.setOTHERWIN(0);
    writeInstruction(memory, 0, 0x81880000U);
    assert(vm.step() && vm.getCPU().didLastStepRetire());
    assert(state.getCANSAVE() == 0 && state.getCANRESTORE() == 7);
    for (bool privileged : {false, true}) {
        state = SPARC64ISAState{};
        state.setPState(privileged ? SPARC64ISAState::PStatePriv : 0);
        writeInstruction(memory, 0, 0x81880000U | (2U << 25)); // reserved function
        assert(vm.step() && !vm.getCPU().didLastStepRetire());
        assert(state.getTrapStackEntry(1).tt == (privileged ? 0x10 : 0x11));
    }
    for (unsigned selector = 9; selector <= 14; ++selector) {
        for (uint32_t word : {encodeRDPR(1, selector), encodeWRPR(selector, 0, true, 0)}) {
            state = SPARC64ISAState{};
            writeInstruction(memory, 0, word);
            assert(vm.step() && !vm.getCPU().didLastStepRetire());
            assert(state.getTrapStackEntry(1).tt == 0x11);
        }
    }
}

void testWindowImage(const std::string& directory) {
    const auto image = loadBytes(directory + "/phase6_windows.bin");
    for (unsigned scenario = 0; scenario < 8; ++scenario) {
        VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
        prepareFlatVM(a, image); prepareFlatVM(b, image);
        auto& pa = sparcPlugin(a); auto& pb = sparcPlugin(b);
        auto& sa = sparcState(pa); auto& sb = sparcState(pb);
        const uint64_t starts[] = {0x100, 0x200, 0x300, 0x400, 0x500, 0x400, 0x318, 0x600};
        for (auto* s : {&sa, &sb}) {
            s->setPCAndNPC(starts[scenario], starts[scenario] + 4);
            s->setCCR(0xa5);
            if (scenario == 3) {
                s->setCLEANWIN(0);
                s->setCWP(1); s->writeRegister(16, 0xdead); s->writeRegister(8, 0xbeef);
                s->setCWP(0);
            }
            if (scenario == 4 || scenario == 5) {
                s->setCANSAVE(0); s->setCANRESTORE(scenario == 5 ? 4 : 6);
                s->setOTHERWIN(scenario == 5 ? 2 : 0);
                s->setWSTATE(0);
            }
            if (scenario == 6) {
                s->setCANSAVE(4); s->setCANRESTORE(0); s->setOTHERWIN(2);
            }
            if (scenario == 7) {
                s->setCWP(7);
                s->writeRegister(16, 0x77);
            }
        }
        const unsigned counts[] = {17, 11, 17, 23, 6, 5, 4, 18};
        unsigned traps = 0;
        for (unsigned step = 0; step < counts[scenario]; ++step) {
            // Restore at every boundary, including inside handlers and before RETRY.
            assert(pb.deserialize_state(pa.serialize_state()));
            const uint64_t pc = sa.getPC(), npc = sa.getNPC();
            const unsigned cwp = sa.getCWP();
            assert(a.step() && b.step());
            assert(pa.serialize_state() == pb.serialize_state());
            std::cout << "scenario=" << std::dec << scenario << " step=" << step
                      << " pc=" << std::hex << pc << " npc=" << npc
                      << " -> " << sa.getPC() << "/" << sa.getNPC()
                      << " cwp=" << unsigned(sa.getCWP())
                      << " cs/cr/cw/ow=" << unsigned(sa.getCANSAVE()) << "/"
                      << unsigned(sa.getCANRESTORE()) << "/" << unsigned(sa.getCLEANWIN())
                      << "/" << unsigned(sa.getOTHERWIN())
                      << " retired=" << a.getCPU().didLastStepRetire() << "\n";
            if (!a.getCPU().didLastStepRetire()) {
                ++traps;
                const auto& frame = sa.getTrapStackEntry(1);
                assert(frame.tpc == pc && frame.tnpc == npc && (frame.tstate & 7) == cwp);
                const unsigned tt = scenario == 6 ? 0xe0 : scenario == 2 ? 0xc0 : scenario == 3 ? 0x24 :
                                    scenario == 5 ? 0xa0 : 0x80;
                assert(frame.tt == tt && sa.getTL() == 1);
                assert(sa.getCWP() == ((cwp + (tt >= 0xc0 ? 7 : tt == 0x24 ? 1 : 2)) % 8));
                std::cout << "Window trap scenario=" << scenario << " tpc=" << std::hex << pc
                          << " tnpc=" << npc << " tt=" << tt << " handler-cwp=" << unsigned(sa.getCWP()) << "\n";
            }
        }
        assert(traps == (scenario == 0 || scenario == 7 ? 0U : 1U));
        if (scenario == 0) assert(sa.readRegister(1) == 20 && sa.getCWP() == 0);
        if (scenario == 1) assert(sa.readRegister(1) == 1);
        if (scenario == 5) assert(sa.readRegister(1) == 3);
        if (scenario == 2) assert(sa.readRegister(1) == 2);
        if (scenario == 3) {
            assert(sa.readRegister(16) == 9 && sa.readRegister(8) == 0);
            assert(sa.getCLEANWIN() == 1);
        }
        if (scenario == 4) assert(sa.readRegister(1) == 4 && sa.getCWP() == 1);
        if (scenario == 7) {
            assert(sa.getCWP() == 7 && sa.readRegister(16) == 0x77);
            assert(sa.readRegister(1) == 21 && sa.readRegister(2) == 6);
        }
        assert(sa.getCCR() == 0xa5);
    }
}

void testWindowTrapsAndBoundaries() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& plugin = sparcPlugin(vm);
    auto& state = sparcState(plugin);
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    const SPARC64ISAState initial;
    for (bool save : {false, true}) for (unsigned cwp = 0; cwp < 8; ++cwp)
        for (unsigned wstate = 0; wstate < 64; ++wstate) for (bool other : {false, true}) {
            state = initial;
            state.setCWP(cwp);
            state.setWSTATE(wstate);
            state.setCANSAVE(save ? 0 : (other ? 4 : 6));
            state.setCANRESTORE(save ? (other ? 4 : 6) : 0);
            state.setOTHERWIN(other ? 2 : 0);
            // Spill has priority even when the clean window count is exhausted.
            state.setCLEANWIN(state.getCANRESTORE());
            state.setPCAndNPC(0, 0x100);
            state.setTL(2);
            state.saveTrapEntry(1, 0x40, 0x44, 0x1234, 0x10);
            state.writeRegister(1, 0x12345678);
            writeInstruction(memory, 0, windowWord(save, 1, 0, true, 9));
            assert(vm.step() && !vm.getCPU().didLastStepRetire());
            const unsigned selector = other ? wstate >> 3 : wstate & 7;
            const unsigned tt = (save ? 0x80 : 0xc0) + (other ? 0x20 : 0) + selector * 4;
            const auto& frame = state.getTrapStackEntry(3);
            assert(frame.tt == tt && frame.tpc == 0 && frame.tnpc == 0x100);
            assert((frame.tstate & 7) == cwp && state.getCWP() == (cwp + (save ? 2 : 7)) % 8);
            assert(state.getPC() == (0x4000 | (tt << 5)));
            assert(state.getTrapStackEntry(1).tstate == 0x1234);
            assert(state.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 1) == 0x12345678);
        }
    state = initial;
    state.setTL(4); state.setCANSAVE(0); state.setCANRESTORE(6);
    state.setPCAndNPC(0, 0x100);
    writeInstruction(memory, 0, windowWord(true, 1, 0, true, 9));
    assert(vm.step() && !vm.getCPU().didLastStepRetire());
    assert(state.getTL() == 5 && state.getCWP() == 2);
    assert(state.getPState() & SPARC64ISAState::PStateRED);
    assert(state.getPC() == 0xfffffffff0000040ULL);
    assert((state.getTrapStackEntry(5).tstate & 7) == 0);

    // A guest RETRY without SAVED repeats the same precise fault.
    state = initial;
    state.setCANSAVE(0); state.setCANRESTORE(6);
    writeInstruction(memory, 0x1000, 0x83f00000U); // retry
    for (unsigned i = 0; i < 3; ++i) {
        assert(vm.step() && !vm.getCPU().didLastStepRetire());
        assert(state.getTrapStackEntry(1).tt == 0x80);
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.getPC() == 0 && state.getNPC() == 4 && state.getCWP() == 0);
    }
    for (bool save : {false, true}) {
        state = initial;
        state.setCANSAVE(0); state.setCANRESTORE(6);
        // BN,a skips its delay instruction.
        writeInstruction(memory, 0, 0x20800008U);
        writeInstruction(memory, 4, windowWord(save, 1, 0, true, 1));
        assert(vm.step() && vm.getCPU().didLastStepRetire());
        assert(state.getPC() == 8 && state.getCWP() == 0 && state.getTL() == 0);
    }
    // A spill handler itself executes SAVE, producing a nested spill.
    state = initial;
    state.setCANSAVE(0); state.setCANRESTORE(6);
    writeInstruction(memory, 0, windowWord(true, 0, 0, true, 0));
    writeInstruction(memory, 0x1000, windowWord(true, 0, 0, true, 0));
    writeInstruction(memory, 0x1004, 0x81880000U); // saved
    writeInstruction(memory, 0x1008, 0x83f00000U); // retry
    writeInstruction(memory, 0x5000, 0x81880000U);
    writeInstruction(memory, 0x5004, 0x83f00000U);
    assert(vm.step() && !vm.getCPU().didLastStepRetire());
    const auto outer = state.getTrapStackEntry(1);
    assert(state.getCWP() == 2 && state.getPC() == 0x1000);
    assert(vm.step() && !vm.getCPU().didLastStepRetire());
    assert(state.getTL() == 2 && state.getCWP() == 4 && state.getPC() == 0x5000);
    assert(state.getTrapStackEntry(2).tpc == 0x1000 &&
           (state.getTrapStackEntry(2).tstate & 7) == 2);
    assert(state.getTrapStackEntry(1).tstate == outer.tstate);
    for (unsigned i = 0; i < 6; ++i) assert(vm.step() && vm.getCPU().didLastStepRetire());
    assert(state.getTL() == 0 && state.getCWP() == 1 && state.getPC() == 4);
    assert(state.getCANSAVE() == 0 && state.getCANRESTORE() == 6);
    std::cout << "Window trap matrix: 2048 cases; RED, retry and annul qualified.\n";
}

void testWindowStateMigration() {
    SPARC64ISAPlugin plugin;
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
    state.setCANSAVE(2); state.setCANRESTORE(3); state.setOTHERWIN(1);
    state.setCLEANWIN(5); state.setWSTATE(0x2d); state.setCWP(7);
    auto bytes = plugin.serialize_state();
    SPARC64ISAPlugin restored;
    assert(restored.deserialize_state(bytes) && restored.serialize_state() == bytes);
    auto malformed = bytes;
    malformed.back() |= 0x80;
    malformed[bytes.size() - 4] = 0x80;
    assert(!restored.deserialize_state(malformed));
    bytes.resize(1476); bytes[7] = 2;
    assert(restored.deserialize_state(bytes));
    const auto& old = dynamic_cast<const SPARC64ISAState&>(restored.getState());
    assert(old.getCWP() == 7 && old.getCANSAVE() == 6 && old.getCANRESTORE() == 0 &&
           old.getCLEANWIN() == 7 && old.getOTHERWIN() == 0 && old.getWSTATE() == 0);
    bytes[7] = 3;
    assert(!restored.deserialize_state(bytes));
}

void testWindowRandom() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& state = sparcState(sparcPlugin(vm));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    const SPARC64ISAState initial;
    std::mt19937_64 rng(0x5350415243365736ULL);
    for (unsigned i = 0; i < 8192; ++i) {
        state = initial;
        const unsigned cs = rng() % 7, cr = rng() % (7 - cs), ow = 6 - cs - cr;
        const unsigned clean = cr + rng() % (8 - cr);
        const unsigned wstate = rng() % 64, cwp = rng() % 8;
        const bool save = rng() & 1, imm = rng() & 1;
        const uint64_t a = rng(), b = rng();
        const unsigned field = rng() & 8191;
        state.setCWP(cwp); state.setCANSAVE(cs); state.setCANRESTORE(cr);
        state.setOTHERWIN(ow); state.setCLEANWIN(clean); state.setWSTATE(wstate);
        state.setCCR(0x96); state.writeRegister(1, a); state.writeRegister(2, b);
        writeInstruction(memory, 0, windowWord(save, 3, 1, imm, imm ? field : 2));
        assert(vm.step());
        const bool spill = save && cs == 0, fill = !save && cr == 0;
        const bool dirty = save && !spill && clean == cr;
        if (spill || fill || dirty) {
            assert(!vm.getCPU().didLastStepRetire());
            const unsigned tt = dirty ? 0x24 : (spill ? 0x80 : 0xc0) +
                (ow ? 0x20 : 0) + 4 * (ow ? wstate >> 3 : wstate & 7);
            assert(state.getTrapStackEntry(1).tt == tt);
            assert(state.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 3) == 0);
        } else {
            const uint64_t rhs = imm ? (field >= 4096 ? uint64_t(field) - 8192 : field) : b;
            assert(vm.getCPU().didLastStepRetire());
            assert(state.readRegister(3) == a + rhs);
            assert(state.getCWP() == (cwp + (save ? 1 : 7)) % 8);
            assert(state.getCANSAVE() == (save ? cs - 1 : cs + 1));
            assert(state.getCANRESTORE() == (save ? cr + 1 : cr - 1));
        }
        assert(state.getCCR() == 0x96);
    }
    std::cout << "Fixed-seed window cases: 8192.\n";
}

void testSPARC64Phase6(const std::string& directory) {
    testWindowOperands();
    testWindowPrivileged();
    testWindowImage(directory);
    testWindowTrapsAndBoundaries();
    testWindowStateMigration();
    testWindowRandom();
    std::cout << "SPARC64 window qualification passed.\n";
}
