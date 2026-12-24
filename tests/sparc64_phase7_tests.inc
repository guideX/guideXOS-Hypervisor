uint32_t encodeMemory(uint8_t op3, uint8_t rd, uint8_t rs1,
                      bool immediate, uint16_t operand) {
    return (3U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14) |
           (immediate ? (1U << 13) : 0U) |
           (immediate ? (operand & 0x1fffU) : (operand & 0x1fU));
}

uint64_t readMemoryDoubleword(const IMemory& memory, uint64_t address) {
    uint8_t bytes[8]{};
    memory.Read(address, bytes, sizeof(bytes));
    uint64_t value = 0;
    for (uint8_t byte : bytes) value = (value << 8) | byte;
    return value;
}

std::vector<uint8_t> rawMemory(const Memory& memory) {
    return std::vector<uint8_t>(memory.GetRawData(),
                                memory.GetRawData() + memory.GetTotalSize());
}

void compareAndRestoreSPARC64Pair(VirtualMachine& a, VirtualMachine& b) {
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
    assert(pluginA != nullptr && pluginB != nullptr);
    auto& memoryA = dynamic_cast<Memory&>(a.getMemory());
    auto& memoryB = dynamic_cast<Memory&>(b.getMemory());
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(rawMemory(memoryA) == rawMemory(memoryB));
    assert(a.getCPU().didLastStepRetire() == b.getCPU().didLastStepRetire());

    // This qualifies plugin state plus Memory's real data/page-table snapshot.
    // It is not the complete VM checkpoint path.
    const auto stateBytes = pluginA->serialize_state();
    const auto memorySnapshot = memoryA.CreateSnapshot();
    assert(pluginB->deserialize_state(stateBytes));
    memoryB.RestoreSnapshot(memorySnapshot);
}

void stepSPARC64Pair(VirtualMachine& a, VirtualMachine& b) {
    const bool steppedA = a.step();
    const bool steppedB = b.step();
    assert(steppedA && steppedB);
    compareAndRestoreSPARC64Pair(a, b);
}

void runSPARC64PairUntil(VirtualMachine& a, VirtualMachine& b,
                         uint64_t stopPC, unsigned limit = 128) {
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    assert(pluginA != nullptr);
    auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    for (unsigned step = 0; stateA.getPC() != stopPC && step < limit; ++step) {
        stepSPARC64Pair(a, b);
    }
    assert(stateA.getPC() == stopPC);
}

void testSPARC64MemoryDisassemblyAndEncoding() {
    Memory memory(4096, false);
    SPARC64ISAPlugin plugin;
    const std::array<std::pair<uint32_t, const char*>, 11> encodings = {{
        {encodeMemory(0x00, 2, 1, true, 0x1ffc), "lduw [%g1 - 4], %g2"},
        {encodeMemory(0x01, 2, 1, true, 1), "ldub [%g1 + 1], %g2"},
        {encodeMemory(0x02, 2, 1, false, 3), "lduh [%g1 + %g3], %g2"},
        {encodeMemory(0x08, 2, 1, true, 0), "ldsw [%g1], %g2"},
        {encodeMemory(0x09, 2, 1, true, 0), "ldsb [%g1], %g2"},
        {encodeMemory(0x0a, 2, 1, true, 0), "ldsh [%g1], %g2"},
        {encodeMemory(0x0b, 5, 1, false, 2), "ldx [%g1 + %g2], %g5"},
        {encodeMemory(0x04, 9, 16, true, 8), "stw %o1, [%l0 + 8]"},
        {encodeMemory(0x05, 9, 16, true, 0), "stb %o1, [%l0]"},
        {encodeMemory(0x06, 9, 16, true, 0), "sth %o1, [%l0]"},
        {encodeMemory(0x0e, 9, 16, true, 0), "stx %o1, [%l0]"}
    }};
    for (const auto& [word, expected] : encodings) {
        writeInstruction(memory, 0, word);
        const auto decoded = plugin.decode(memory);
        assert(decoded.valid);
        const std::string actual = plugin.disassemble(memory, 0);
        if (actual != expected) {
            std::cerr << "Disassembly mismatch: expected '" << expected << "', got '"
                      << actual << "'\n";
        }
        assert(actual == expected);
    }

    writeInstruction(memory, 0, encodeMemory(0x11, 1, 0, false, 0));
    assert(plugin.decode(memory).valid); // valid alternate-space access, unsupported here
    writeInstruction(memory, 0, encodeMemory(0x31, 1, 0, false, 0));
    assert(!plugin.decode(memory).valid); // reserved op3 remains illegal
    writeInstruction(memory, 0, encodeMemory(0x00, 2, 1, false, 2) | (1U << 5));
    assert(!plugin.decode(memory).valid); // reserved register-form bits are illegal
    writeInstruction(memory, 0, encodeMemory(0x03, 3, 1, true, 0));
    assert(!plugin.decode(memory).valid); // LDD requires an even register pair
    checkUnsupportedOrReserved(encodeMemory(0x03, 2, 1, true, 0), true,
                               "Valid SPARC V9 instruction is unsupported");
    checkUnsupportedOrReserved(encodeMemory(0x07, 2, 1, true, 0), true,
                               "Valid SPARC V9 instruction is unsupported");
    std::cout << "Memory decode: 11 supported scalar encodings disassemble; valid ASI and "
                 "LDD/STD and reserved/odd-pair encodings remain distinct.\n";
}

void testSPARC64ScalarMemoryFixture(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase7_integer_memory.bin");
    for (bool littleEndian : {false, true}) {
        VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
        prepareFlatVM(a, image);
        prepareFlatVM(b, image);
        const std::array<uint8_t, 1> sentinel = {0xa5};
        dynamic_cast<Memory&>(a.getMemory()).Write(0x30c, sentinel.data(), sentinel.size());
        dynamic_cast<Memory&>(b.getMemory()).Write(0x30c, sentinel.data(), sentinel.size());
        auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
        auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
        assert(pluginA != nullptr && pluginB != nullptr);
        auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
        auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
        const uint16_t pstate = littleEndian ? SPARC64ISAState::PStateCLE : 0;
        stateA.setPCAndNPC(0x100, 0x104);
        stateB.setPCAndNPC(0x100, 0x104);
        stateA.setPState(pstate);
        stateB.setPState(pstate);
        runSPARC64PairUntil(a, b, 0x1f0);
        assert(stateA.readRegister(3) == 0x11223344ULL);
        assert(stateA.readRegister(5) == 0x80ULL);
        assert(stateA.readRegister(6) == 0xffffffffffffff80ULL);
        assert(stateA.readRegister(7) == 0x8000ULL);
        assert(stateA.readRegister(8) == 0xffffffffffff8000ULL);
        assert(stateA.readRegister(9) == 0x80000000ULL);
        assert(stateA.readRegister(10) == 0xffffffff80000000ULL);
        assert(stateA.readRegister(11) == 0x1122334455667788ULL);
        auto& memoryA = dynamic_cast<Memory&>(a.getMemory());
        const uint8_t* raw = memoryA.GetRawData();
        const std::array<uint8_t, 13> big = {
            0x11,0x22,0x33,0x44, 0x80, 0x00, 0x80,
            0x00,0x80,0x00,0x00, 0x00,0xa5
        };
        const std::array<uint8_t, 13> little = {
            0x44,0x33,0x22,0x11, 0x80, 0x00,0x00,
            0x80,0x00,0x00,0x00, 0x80,0xa5
        };
        const auto& expected = littleEndian ? little : big;
        assert(std::equal(expected.begin(), expected.end(), raw + 0x300));
        const std::array<uint8_t, 8> expectedDouble = littleEndian
            ? std::array<uint8_t, 8>{0x88,0x77,0x66,0x55,0x44,0x33,0x22,0x11}
            : std::array<uint8_t, 8>{0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88};
        assert(std::equal(expectedDouble.begin(), expectedDouble.end(), raw + 0x310));
        std::cout << "Scalar fixture: " << (littleEndian ? "CLE little-endian" : "big-endian")
                  << " byte/half/word/doubleword, extension, truncation and sentinels passed.\n";
    }
}

void testSPARC64AddressAliasesWindowsAndBanks() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    assert(vm.init());
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    memory.SetMMUEnabled(false);
    auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    assert(plugin != nullptr);
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
    const auto data = wordBytes(0xa1b2c3d4U);
    memory.Write(0x304, data.data(), data.size());

    const std::array<uint16_t, 4> banks = {
        0, SPARC64ISAState::PStateAG, SPARC64ISAState::PStateIG, SPARC64ISAState::PStateMG
    };
    const std::array<uint8_t, 6> destinations = {0, 1, 8, 16, 24, 31};
    for (uint8_t cwp = 0; cwp < SPARC64ISAState::WindowCount; ++cwp) {
        for (uint16_t bank : banks) {
            for (uint8_t rd : destinations) {
                writeInstruction(memory, 0, encodeMemory(0x00, rd, 1, true, 0));
                state.setCWP(cwp);
                state.setPState(bank);
                state.setPCAndNPC(0, 4);
                state.writeRegister(1, 0x304);
                if (rd != 0 && rd != 1) state.writeRegister(rd, 0xdeadbeefULL);
                assert(vm.step() && vm.getCPU().didLastStepRetire());
                assert(state.readRegister(rd) == (rd == 0 ? 0 : 0xa1b2c3d4ULL));
                assert(state.getCWP() == cwp);
            }
        }
    }

    // Register index and destination alias: the original %g2 contributes +4.
    writeInstruction(memory, 0, encodeMemory(0x00, 2, 1, false, 2));
    state.setPState(0); state.setCWP(3); state.setPCAndNPC(0, 4);
    state.writeRegister(1, 0x300); state.writeRegister(2, 4);
    assert(vm.step() && state.readRegister(2) == 0xa1b2c3d4ULL);

    // Destination/base alias and signed negative simm13 are both captured first.
    writeInstruction(memory, 0, encodeMemory(0x00, 1, 1, true, 0));
    state.setPCAndNPC(0, 4); state.writeRegister(1, 0x304);
    assert(vm.step() && state.readRegister(1) == 0xa1b2c3d4ULL);
    writeInstruction(memory, 0, encodeMemory(0x00, 4, 1, true, 0x1ffc));
    state.setPCAndNPC(0, 4); state.writeRegister(1, 0x308);
    assert(vm.step() && state.readRegister(4) == 0xa1b2c3d4ULL);

    // %g0 still executes an aligned memory access and retires the instruction.
    writeInstruction(memory, 0, encodeMemory(0x0b, 0, 1, true, 0));
    state.setPCAndNPC(0, 4); state.writeRegister(1, 0x300);
    assert(vm.step() && vm.getCPU().didLastStepRetire());
    assert(state.readRegister(0) == 0 && state.getPC() == 4);

    VirtualMachine g0VM(64 * 1024, 1, "SPARC64");
    assert(g0VM.init());
    auto& g0Memory = dynamic_cast<Memory&>(g0VM.getMemory());
    g0Memory.GetMMU().MapIdentityRange(0, 0x1000,
        PermissionFlags::READ_WRITE_EXECUTE);
    writeInstruction(g0Memory, 0, encodeMemory(0x0b, 0, 1, true, 0));
    uint32_t g0Reads = 0;
    g0Memory.GetMMU().RegisterReadHook([&](HookContext& context, uint8_t*) {
        if (context.address == 0x300 && context.size == 8) ++g0Reads;
    });
    auto& g0State = dynamic_cast<SPARC64ISAState&>(
        dynamic_cast<SPARC64ISAPlugin*>(g0VM.getISAPluginForCPU(0))->getState());
    g0State.writeRegister(1, 0x300);
    assert(g0VM.step() && g0VM.getCPU().didLastStepRetire());
    assert(g0Reads == 1 && g0State.readRegister(0) == 0);

    // Store source and base may be the same physical register.
    writeInstruction(memory, 0, encodeMemory(0x0e, 1, 1, true, 0));
    state.setPCAndNPC(0, 4); state.writeRegister(1, 0x300);
    assert(vm.step() && readMemoryDoubleword(memory, 0x300) == 0x300);

    // AM=1 masks the high address bits; instruction fetch stays big-endian.
    writeInstruction(memory, 0, encodeMemory(0x00, 2, 1, true, 0));
    state.setPCAndNPC(0, 4); state.setPState(SPARC64ISAState::PStateAM);
    state.writeRegister(1, 0x1234567800000304ULL);
    memory.Write(0x304, data.data(), data.size());
    assert(vm.step() && state.readRegister(2) == 0xa1b2c3d4ULL);

    // A register-plus-signed-immediate sum wraps as unsigned 64-bit arithmetic.
    const auto wrappedData = wordBytes(0x89abcdefU);
    memory.Write(0, wrappedData.data(), wrappedData.size());
    writeInstruction(memory, 4, encodeMemory(0x00, 2, 1, true, 1));
    state.setPCAndNPC(4, 8); state.setPState(0);
    state.writeRegister(1, UINT64_MAX);
    assert(vm.step() && state.readRegister(2) == 0x89abcdefULL);

    // A trap handler at TL>0 selects PSTATE.TLE for data, independently of fetch order.
    writeInstruction(memory, 0, encodeMemory(0x00, 2, 1, true, 0));
    const std::array<uint8_t, 4> leData = {0x78, 0x56, 0x34, 0x12};
    memory.Write(0x300, leData.data(), leData.size());
    state.setPCAndNPC(0, 4); state.setTL(1);
    state.setPState(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateTLE);
    state.writeRegister(1, 0x300);
    assert(vm.step() && state.readRegister(2) == 0x12345678ULL);
    std::cout << "Address/register matrix: eight CWPs, four global banks, aliases, %g0, "
                 "AM=1, signed simm13, register indexing and TLE passed.\n";
}

void testSPARC64AlignmentResiduesAndPreciseState() {
    struct Access { uint8_t op3; unsigned width; bool store; };
    const std::array<Access, 8> accesses = {{
        {0x02,2,false}, {0x0a,2,false}, {0x06,2,true},
        {0x00,4,false}, {0x08,4,false}, {0x04,4,true},
        {0x0b,8,false}, {0x0e,8,true}
    }};
    for (const auto& access : accesses) {
        for (unsigned residue = 1; residue < access.width; ++residue) {
            VirtualMachine vm(64 * 1024, 1, "SPARC64");
            assert(vm.init());
            auto& memory = dynamic_cast<Memory&>(vm.getMemory());
            memory.SetMMUEnabled(false);
            writeInstruction(memory, 0, encodeMemory(access.op3, 4, 1, true,
                                                      static_cast<uint16_t>(residue)));
            const std::array<uint8_t, 8> before = {0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87};
            memory.Write(0x400, before.data(), before.size());
            auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
            assert(plugin != nullptr);
            auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
            state.setCWP(3); state.setCCR(0xa5); state.setASI(0x80);
            state.writeRegister(1, 0x400); state.writeRegister(4, 0xfeedfacecafebeefULL);
            state.writeRegister(3, 0x8877665544332211ULL);
            assert(vm.step());
            assert(!vm.getCPU().didLastStepRetire());
            assert(state.getTL() == 1 && state.getPC() == 0x680 && state.getNPC() == 0x684);
            const auto& trap = state.getTrapStackEntry(1);
            assert(trap.tpc == 0 && trap.tnpc == 4 && trap.tt == 0x034);
            assert((trap.tstate & 0x7U) == 3);
            assert(((trap.tstate >> 32) & 0xffU) == 0xa5);
            assert(((trap.tstate >> 24) & 0xffU) == 0x80);
            assert(state.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 4) ==
                   0xfeedfacecafebeefULL);
            assert(std::equal(before.begin(), before.end(), memory.GetRawData() + 0x400));
            (void)access.store;
        }
    }

    // Byte transfers have no alignment restriction, including nonzero residues.
    VirtualMachine byteVM(64 * 1024, 1, "SPARC64");
    assert(byteVM.init());
    auto& byteMemory = dynamic_cast<Memory&>(byteVM.getMemory());
    byteMemory.SetMMUEnabled(false);
    const std::array<uint8_t, 4> bytes = {0x12,0x80,0x34,0x56};
    byteMemory.Write(0x400, bytes.data(), bytes.size());
    writeInstruction(byteMemory, 0, encodeMemory(0x09, 2, 1, true, 1));
    auto& byteState = dynamic_cast<SPARC64ISAState&>(
        dynamic_cast<SPARC64ISAPlugin*>(byteVM.getISAPluginForCPU(0))->getState());
    byteState.writeRegister(1, 0x400);
    assert(byteVM.step() && byteState.readRegister(2) == 0xffffffffffffff80ULL);

    // Nested TL1 and the supported TL4->RED boundary preserve exact fault PC/nPC.
    for (uint8_t initialTL : {uint8_t{1}, uint8_t{4}}) {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        assert(vm.init());
        auto& memory = dynamic_cast<Memory&>(vm.getMemory());
        memory.SetMMUEnabled(false);
        writeInstruction(memory, 0, encodeMemory(0x0b, 4, 1, true, 0));
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.setTL(initialTL);
        state.setPState(SPARC64ISAState::PStatePriv);
        state.writeRegister(1, 0x401);
        assert(vm.step() && !vm.getCPU().didLastStepRetire());
        const unsigned level = initialTL + 1;
        const auto& trap = state.getTrapStackEntry(level);
        assert(trap.tpc == 0 && trap.tnpc == 4 && trap.tt == 0x34);
        if (initialTL == 1) {
            assert(state.getTL() == 2 && state.getPC() == 0x4680);
        } else {
            assert(state.getTL() == 5 && (state.getPState() & SPARC64ISAState::PStateRED));
            assert(state.getPC() == 0xfffffffff0000040ULL);
        }
    }
    std::cout << "Alignment residues: 26 half/word/doubleword faults were precise and "
                 "failure-atomic; byte, nested TL and RED-boundary behavior passed.\n";
}

void testSPARC64MemoryAccessFailureAndMalformedState() {
    // Every width succeeds at the last aligned location in the mapped guest memory.
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    assert(vm.init());
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    memory.SetMMUEnabled(false);
    writeInstruction(memory, 0, encodeMemory(0x0b, 2, 1, true, 0));
    auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
    const std::array<uint8_t, 8> endData = {1,2,3,4,5,6,7,8};
    memory.Write(0xfff8, endData.data(), endData.size());
    for (const auto& [op3, address, expected] :
         std::array<std::tuple<uint8_t,uint64_t,uint64_t>, 4>{
             std::tuple{uint8_t{0x01}, uint64_t{0xffff}, uint64_t{8}},
             std::tuple{uint8_t{0x02}, uint64_t{0xfffe}, uint64_t{0x0708}},
             std::tuple{uint8_t{0x00}, uint64_t{0xfffc}, uint64_t{0x05060708}},
             std::tuple{uint8_t{0x0b}, uint64_t{0xfff8},
                        uint64_t{0x0102030405060708ULL}}}) {
        writeInstruction(memory, 0, encodeMemory(op3, 2, 1, true, 0));
        state.setPCAndNPC(0, 4); state.writeRegister(1, address);
        assert(vm.step() && state.readRegister(2) == expected);
    }
    for (const auto& [op3, address] :
         std::array<std::pair<uint8_t,uint64_t>, 4>{
             std::pair{uint8_t{0x05}, uint64_t{0xffff}},
             std::pair{uint8_t{0x06}, uint64_t{0xfffe}},
             std::pair{uint8_t{0x04}, uint64_t{0xfffc}},
             std::pair{uint8_t{0x0e}, uint64_t{0xfff8}}}) {
        writeInstruction(memory, 0, encodeMemory(op3, 4, 1, true, 0));
        state.setPCAndNPC(0, 4); state.writeRegister(1, address);
        state.writeRegister(4, 0x1122334455667788ULL);
        assert(vm.step());
    }
    assert(memory.GetRawData()[0xffff] == 0x88);
    assert(readMemoryWord(memory, 0xfffc) == 0x55667788U);
    assert(readMemoryDoubleword(memory, 0xfff8) == 0x1122334455667788ULL);

    writeInstruction(memory, 0, encodeMemory(0x0b, 2, 1, true, 0));
    state.setPCAndNPC(0, 4);
    state.writeRegister(1, 0x10000);
    state.writeRegister(2, 0x12345678);
    assert(!vm.step() && !vm.getCPU().didLastStepRetire());
    assert(state.getTL() == 0 && state.getPC() == 0 && state.getNPC() == 4);
    assert(plugin->lastDiagnostic().find("data access failed") != std::string::npos);

    writeInstruction(memory, 0, encodeMemory(0x0e, 2, 1, true, 0));
    state.setPCAndNPC(0, 4);
    state.writeRegister(1, 0x10000);
    state.writeRegister(2, 0x1122334455667788ULL);
    const auto beforeFailedStore = rawMemory(memory);
    assert(!vm.step() && !vm.getCPU().didLastStepRetire());
    assert(state.getTL() == 0 && state.getPC() == 0 && state.getNPC() == 4);
    assert(rawMemory(memory) == beforeFailedStore);
    assert(plugin->lastDiagnostic().find("data access failed") != std::string::npos);

    // Misaligned host-initialized instruction state is diagnosed, not trapped as guest code.
    VirtualMachine malformed(64 * 1024, 1, "SPARC64");
    assert(malformed.init());
    dynamic_cast<Memory&>(malformed.getMemory()).SetMMUEnabled(false);
    auto* malformedPlugin = dynamic_cast<SPARC64ISAPlugin*>(malformed.getISAPluginForCPU(0));
    auto& malformedState = dynamic_cast<SPARC64ISAState&>(malformedPlugin->getState());
    malformedState.setPCAndNPC(2, 6);
    assert(!malformed.step());
    assert(malformedState.getTL() == 0 && malformedState.getPC() == 2);
    assert(malformedPlugin->lastDiagnostic().find("externally initialized VM state") !=
           std::string::npos);
    std::cout << "Access failures: out-of-range guest data access does not retire or trap; "
                 "malformed host PC remains a host diagnostic.\n";
}

void testSPARC64GuestAlignmentRetryAndDelaySlot(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase7_integer_memory.bin");
    {
        VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
        prepareFlatVM(a, image); prepareFlatVM(b, image);
        auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
        auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
        auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
        auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
        const std::array<uint8_t, 4> data = {0x55,0x66,0x77,0x88};
        for (auto* memory : {&dynamic_cast<Memory&>(a.getMemory()),
                             &dynamic_cast<Memory&>(b.getMemory())}) {
            memory->Write(0x300, data.data(), data.size());
        }
        for (SPARC64ISAState* state : {&stateA, &stateB}) {
            state->setPCAndNPC(0x400, 0x404);
            state->setCWP(2);
            state->writeRegister(17, 0x301); // %l1, visible to the TL1 handler
            state->writeRegister(18, 0xdeadbeef);
        }
        stepSPARC64Pair(a, b); // alignment trap, TPC/TNPC=400/404
        assert(!a.getCPU().didLastStepRetire());
        assert(stateA.getTL() == 1 && stateA.getPC() == 0x680);
        assert(stateA.getTrapStackEntry(1).tpc == 0x400);
        assert(stateA.getTrapStackEntry(1).tnpc == 0x404);
        assert(stateA.readRegister(18) == 0xdeadbeef);
        stepSPARC64Pair(a, b); // guest AND repairs %l1
        stepSPARC64Pair(a, b); // guest RETRY
        assert(stateA.getPC() == 0x400 && stateA.getNPC() == 0x404);
        stepSPARC64Pair(a, b); // repaired load retires
        assert(stateA.readRegister(18) == 0x55667788);
        assert(stateA.getPC() == 0x404);
    }

    {
        VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
        prepareFlatVM(a, image); prepareFlatVM(b, image);
        auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
        auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
        auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
        auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
        const std::array<uint8_t, 4> data = {0x11,0x22,0x33,0x44};
        for (auto* memory : {&dynamic_cast<Memory&>(a.getMemory()),
                             &dynamic_cast<Memory&>(b.getMemory())}) {
            memory->Write(0x300, data.data(), data.size());
        }
        for (SPARC64ISAState* state : {&stateA, &stateB}) {
            state->setPCAndNPC(0x500, 0x504);
            state->setCWP(4);
            state->writeRegister(1, 0x540);
            state->writeRegister(17, 0x301);
            state->writeRegister(18, 0xabcdef);
        }
        stepSPARC64Pair(a, b); // JMPL leaves its target pending
        assert(stateA.getPC() == 0x504 && stateA.getNPC() == 0x540);
        stepSPARC64Pair(a, b); // delay-slot load traps
        assert(!a.getCPU().didLastStepRetire());
        assert(stateA.getTrapStackEntry(1).tpc == 0x504);
        assert(stateA.getTrapStackEntry(1).tnpc == 0x540);
        stepSPARC64Pair(a, b); // handler repairs base
        stepSPARC64Pair(a, b); // RETRY restores delay-slot PC and pending target
        assert(stateA.getPC() == 0x504 && stateA.getNPC() == 0x540);
        stepSPARC64Pair(a, b); // load completes, then pending target becomes current PC
        assert(stateA.getPC() == 0x540 && stateA.getNPC() == 0x544);
        assert(stateA.readRegister(18) == 0x11223344);
        stepSPARC64Pair(a, b); // target instruction executes
        assert(stateA.readRegister(7) == 77);
    }
    std::cout << "Guest repair and delayed fault: handler RETRY preserved the pending "
                 "JMPL target; plugin+memory snapshots matched at every step.\n";
}

void testSPARC64GuestStackFixture(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase7_integer_memory.bin");
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
    prepareFlatVM(a, image); prepareFlatVM(b, image);
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
    auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
    stateA.setPCAndNPC(0x800, 0x804);
    stateB.setPCAndNPC(0x800, 0x804);
    runSPARC64PairUntil(a, b, 0x84c);
    stepSPARC64Pair(a, b); // nested callee reloads the outgoing argument from guest stack
    assert(stateA.readRegister(16) == 10);
    runSPARC64PairUntil(a, b, 0x900);
    assert(stateA.readRegister(2) == 27 && stateA.getCWP() == 0);
    assert(stateA.readRegister(8) == 27);
    const auto& memory = dynamic_cast<const Memory&>(a.getMemory());
    assert(readMemoryWord(memory, 0x17e0) == 10);
    assert(readMemoryWord(memory, 0x17e4) == 10);
    assert(readMemoryWord(memory, 0x1780) == 10);
    std::cout << "Stack fixture: CALL/SAVE, nested stack slots, overlapping caller/callee "
                 "registers, JMPL/RESTORE returns produced 27.\n";
}

void testSPARC64MemoryBackedWindowSpillFill(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase7_integer_memory.bin");
    VirtualMachine spillA(64 * 1024, 1, "SPARC64"), spillB(64 * 1024, 1, "SPARC64");
    prepareFlatVM(spillA, image); prepareFlatVM(spillB, image);
    auto* spillPluginA = dynamic_cast<SPARC64ISAPlugin*>(spillA.getISAPluginForCPU(0));
    auto* spillPluginB = dynamic_cast<SPARC64ISAPlugin*>(spillB.getISAPluginForCPU(0));
    auto& spillStateA = dynamic_cast<SPARC64ISAState&>(spillPluginA->getState());
    auto& spillStateB = dynamic_cast<SPARC64ISAState&>(spillPluginB->getState());
    for (SPARC64ISAState* state : {&spillStateA, &spillStateB}) {
        state->setPCAndNPC(0x200, 0x204);
        state->setCWP(7);
        for (uint8_t reg = 0; reg < 8; ++reg) {
            state->writeRegister(16 + reg, 0x1111000000000000ULL + reg);
            state->writeRegister(8 + reg, 0x2222000000000000ULL + reg);
        }
        state->setCWP(6);
        state->setCANSAVE(0); state->setCANRESTORE(6);
        state->setCLEANWIN(7); state->setOTHERWIN(0);
    }
    runSPARC64PairUntil(spillA, spillB, 0x204, 64);
    assert(spillStateA.getCWP() == 7);
    auto& spillMemory = dynamic_cast<Memory&>(spillA.getMemory());
    for (uint8_t reg = 0; reg < 8; ++reg) {
        assert(readMemoryDoubleword(spillMemory, 0x3000 + reg * 8) ==
               0x1111000000000000ULL + reg);
        assert(readMemoryDoubleword(spillMemory, 0x3040 + reg * 8) ==
               0x2222000000000000ULL + reg);
    }

    VirtualMachine fillA(64 * 1024, 1, "SPARC64"), fillB(64 * 1024, 1, "SPARC64");
    prepareFlatVM(fillA, image); prepareFlatVM(fillB, image);
    auto& fillMemoryA = dynamic_cast<Memory&>(fillA.getMemory());
    auto& fillMemoryB = dynamic_cast<Memory&>(fillB.getMemory());
    const auto spillSnapshot = spillMemory.CreateSnapshot();
    fillMemoryA.RestoreSnapshot(spillSnapshot);
    fillMemoryB.RestoreSnapshot(spillSnapshot);
    auto* fillPluginA = dynamic_cast<SPARC64ISAPlugin*>(fillA.getISAPluginForCPU(0));
    auto* fillPluginB = dynamic_cast<SPARC64ISAPlugin*>(fillB.getISAPluginForCPU(0));
    auto& fillStateA = dynamic_cast<SPARC64ISAState&>(fillPluginA->getState());
    auto& fillStateB = dynamic_cast<SPARC64ISAState&>(fillPluginB->getState());
    for (SPARC64ISAState* state : {&fillStateA, &fillStateB}) {
        state->setPCAndNPC(0x240, 0x244);
        state->setCWP(0);
        state->setCANSAVE(6); state->setCANRESTORE(0);
        state->setCLEANWIN(0); state->setOTHERWIN(0);
    }
    runSPARC64PairUntil(fillA, fillB, 0x244, 64);
    assert(fillStateA.getCWP() == 7);
    for (uint8_t reg = 0; reg < 8; ++reg) {
        assert(fillStateA.readRegister(16 + reg) == 0x1111000000000000ULL + reg);
        assert(fillStateA.readRegister(8 + reg) == 0x2222000000000000ULL + reg);
    }
    std::cout << "Window lifecycle: the guest spill handler stored 16 window registers; "
                 "a second guest fill handler loaded them and RETRY completed RESTORE.\n";
}

void testSPARC64MemorySerializationContinuations(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase7_integer_memory.bin");
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
    prepareFlatVM(a, image); prepareFlatVM(b, image);
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
    auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());

    // Store then load before a branch. Copy serialized plugin and memory state
    // between each instruction boundary, including the pending delay-slot load.
    writeInstruction(dynamic_cast<Memory&>(a.getMemory()), 0x600,
                     encodeMemory(0x0e, 2, 1, true, 0));
    writeInstruction(dynamic_cast<Memory&>(b.getMemory()), 0x600,
                     encodeMemory(0x0e, 2, 1, true, 0));
    writeInstruction(dynamic_cast<Memory&>(a.getMemory()), 0x604,
                     encodeMemory(0x0b, 3, 1, true, 0));
    writeInstruction(dynamic_cast<Memory&>(b.getMemory()), 0x604,
                     encodeMemory(0x0b, 3, 1, true, 0));
    writeInstruction(dynamic_cast<Memory&>(a.getMemory()), 0x608,
                     (1U << 30) | 6U); // CALL to 0x620, delay slot at 0x60c
    writeInstruction(dynamic_cast<Memory&>(b.getMemory()), 0x608,
                     (1U << 30) | 6U);
    writeInstruction(dynamic_cast<Memory&>(a.getMemory()), 0x60c,
                     encodeMemory(0x0b, 5, 1, true, 0)); // aligned target in pending delay slot
    writeInstruction(dynamic_cast<Memory&>(b.getMemory()), 0x60c,
                     encodeMemory(0x0b, 5, 1, true, 0));
    writeInstruction(dynamic_cast<Memory&>(a.getMemory()), 0x620, encodeAddOr(0x00, 6, 0, true, 1));
    writeInstruction(dynamic_cast<Memory&>(b.getMemory()), 0x620, encodeAddOr(0x00, 6, 0, true, 1));
    for (SPARC64ISAState* state : {&stateA, &stateB}) {
        state->setPCAndNPC(0x600, 0x604);
        state->writeRegister(1, 0x320);
        state->writeRegister(2, 0x1122334455667788ULL);
    }
    stepSPARC64Pair(a, b); // store
    stepSPARC64Pair(a, b); // load
    assert(stateA.readRegister(3) == 0x1122334455667788ULL);
    stepSPARC64Pair(a, b); // CALL leaves a pending delay slot
    assert(stateA.getPC() == 0x60c && stateA.getNPC() == 0x620);
    stepSPARC64Pair(a, b); // delay-slot memory operation
    assert(stateA.getPC() == 0x620 && stateA.getNPC() == 0x624);
    stepSPARC64Pair(a, b); // target
    assert(stateA.readRegister(6) == 1);
    std::cout << "Continuation: store/load, load-before-branch and pending delay-slot "
                 "memory operation matched after plugin+memory snapshot restores.\n";
}

void testSPARC64Phase7(const std::string& directory) {
    testSPARC64MemoryDisassemblyAndEncoding();
    testSPARC64ScalarMemoryFixture(directory);
    testSPARC64AddressAliasesWindowsAndBanks();
    testSPARC64AlignmentResiduesAndPreciseState();
    testSPARC64MemoryAccessFailureAndMalformedState();
    testSPARC64GuestAlignmentRetryAndDelaySlot(directory);
    testSPARC64GuestStackFixture(directory);
    testSPARC64MemoryBackedWindowSpillFill(directory);
    testSPARC64MemorySerializationContinuations(directory);
    std::cout << "SPARC64 integer memory qualification passed.\n";
}
