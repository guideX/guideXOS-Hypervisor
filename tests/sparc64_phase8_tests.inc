uint32_t encodeASIImmediate(uint8_t op3, uint8_t rd, uint8_t rs1,
                            uint8_t asi, uint8_t rs2) {
    return (3U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14) |
           (static_cast<uint32_t>(asi) << 5) | (rs2 & 0x1fU);
}

uint32_t encodeASIRegister(uint8_t op3, uint8_t rd, uint8_t rs1, uint16_t simm13) {
    return (3U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14) | (1U << 13) | (simm13 & 0x1fffU);
}

uint32_t encodeCASAImmediate(uint8_t op3, uint8_t rd, uint8_t rs1,
                             uint8_t asi, uint8_t compareReg) {
    return (3U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14) |
           (static_cast<uint32_t>(asi) << 5) | (compareReg & 0x1fU);
}

uint32_t encodeCASARegister(uint8_t op3, uint8_t rd, uint8_t rs1,
                            uint8_t compareReg) {
    return (3U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14) | (1U << 13) |
           (compareReg & 0x1fU);
}

void writeBigEndian(Memory& memory, uint64_t address, unsigned width, uint64_t value) {
    std::array<uint8_t, 8> bytes{};
    for (unsigned i = 0; i < width; ++i) {
        bytes[i] = static_cast<uint8_t>(value >> (8U * (width - 1U - i)));
    }
    memory.Write(address, bytes.data(), width);
}

void testSPARC64Phase8EncodingAndDisassembly() {
    Memory memory(4096, false);
    SPARC64ISAPlugin plugin;
    const std::array<std::pair<uint32_t, const char*>, 8> encodings = {{
        {encodeASIImmediate(0x10, 2, 1, 0x80, 3), "lduwa [%g1 + %g3] 0x80, %g2"},
        {encodeASIRegister(0x18, 2, 1, 12), "ldswa [%g1 + 12] %asi, %g2"},
        {encodeASIImmediate(0x1e, 9, 1, 0x88, 4), "stxa %o1, [%g1 + %g4] 0x88"},
        {encodeASIImmediate(0x1f, 9, 1, 0x80, 4), "swapa [%g1 + %g4] 0x80, %o1"},
        {encodeCASAImmediate(0x3c, 9, 1, 0x80, 4), "casa [%g1] 0x80, %g4, %o1"},
        {encodeCASARegister(0x3e, 9, 1, 4), "casxa [%g1] %asi, %g4, %o1"},
        {encodeASIImmediate(0x1d, 9, 1, 0x80, 4), "ldstuba [%g1 + %g4] 0x80, %o1"},
        {encodeASIRegister(0x0f, 9, 1, 12), "swap [%g1 + 12], %o1"}
    }};
    for (const auto& [word, expected] : encodings) {
        writeInstruction(memory, 0, word);
        const ISADecodeResult decoded = plugin.decode(memory);
        assert(decoded.valid);
        assert(plugin.disassemble(memory, 0) == expected);
    }

    // CASA/CASXA i=1 reserves bits 12:5; an i=0 encoding uses them for imm_asi.
    writeInstruction(memory, 0, encodeCASARegister(0x3c, 2, 1, 3) | (1U << 5));
    assert(!plugin.decode(memory).valid);
    writeInstruction(memory, 0, encodeCASAImmediate(0x3c, 2, 1, 0x80, 3));
    assert(plugin.decode(memory).valid);
    std::cout << "Phase 8 encodings: alternate ASI source fields, CASA/CASXA reserved bits, "
                 "SWAP[A], and LDSTUB[A] decode and disassemble as V9 operations.\n";
}

void testSPARC64Phase8GuestASIAndAtomics(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase8_asi_atomics.bin");
    assert(image.size() > 0x720);
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
    prepareFlatVM(a, image);
    prepareFlatVM(b, image);
    auto& memoryA = dynamic_cast<Memory&>(a.getMemory());
    auto& memoryB = dynamic_cast<Memory&>(b.getMemory());
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
    assert(pluginA != nullptr && pluginB != nullptr);
    auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
    for (Memory* memory : {&memoryA, &memoryB}) {
        writeBigEndian(*memory, 0x400, 1, 0x80);
        writeBigEndian(*memory, 0x402, 2, 0x1234);
        writeBigEndian(*memory, 0x404, 4, 0x89abcdef);
        writeBigEndian(*memory, 0x408, 8, 0x0123456789abcdefULL);
        writeBigEndian(*memory, 0x410, 1, 0x80);
        writeBigEndian(*memory, 0x412, 2, 0x8001);
        writeBigEndian(*memory, 0x414, 4, 0x80000001);
        writeBigEndian(*memory, 0x424, 4, 0x0badcafe);
        writeBigEndian(*memory, 0x428, 4, 0x01020304);
        writeBigEndian(*memory, 0x42c, 1, 0x5a);
        writeBigEndian(*memory, 0x430, 4, 0x55667788);
        writeBigEndian(*memory, 0x434, 1, 0x5a);
        writeBigEndian(*memory, 0x440, 4, 0x11223344);
        writeBigEndian(*memory, 0x448, 8, 0x0123456789abcdefULL);
    }
    for (SPARC64ISAState* state : {&stateA, &stateB}) {
        state->setPState(SPARC64ISAState::PStateCLE); // explicit ASIs override CLE
        state->setASI(0x80);
        state->writeRegister(1, 0x400);
        state->writeRegister(3, 2); state->writeRegister(4, 4);
        state->writeRegister(5, 8); state->writeRegister(6, 16);
        state->writeRegister(7, 18); state->writeRegister(8, 20);
        state->writeRegister(9, 0x89); state->writeRegister(10, 0x1234);
        state->writeRegister(11, 0xdeadbeef); state->writeRegister(12, 0x1122334455667788ULL);
        state->writeRegister(14, 4);
        state->writeRegister(15, 0xa1b2c3d4); state->writeRegister(17, 0xaabbccdd);
        state->writeRegister(20, 40); state->writeRegister(21, 44);
        state->writeRegister(22, 0x440); state->writeRegister(23, 0x11223344);
        state->writeRegister(24, 0xaabbccdd); state->writeRegister(25, 0xdeadbeef);
        state->writeRegister(26, 0x55667788);
        state->writeRegister(27, 0x448); state->writeRegister(28, 0x0123456789abcdefULL);
        state->writeRegister(29, 0xfedcba9876543210ULL); state->writeRegister(30, 0);
        state->writeRegister(31, 0x8877665544332211ULL);
    }

    for (unsigned instruction = 0; instruction < 21; ++instruction) {
        stepSPARC64Pair(a, b);
    }
    assert(stateA.readRegister(2) == 0x80);
    assert(stateA.readRegister(3) == 0x1234);
    assert(stateA.readRegister(4) == 0x89abcdef);
    assert(stateA.readRegister(5) == 0x0123456789abcdefULL);
    assert(stateA.readRegister(6) == 0xffffffffffffff80ULL);
    assert(stateA.readRegister(7) == 0xffffffffffff8001ULL);
    assert(stateA.readRegister(8) == 0xffffffff80000001ULL);
    assert(stateA.readRegister(13) == 0x55667788); // upper word of prior STXA value
    assert(stateA.readRegister(14) == 0xefcdab89);
    assert(stateA.readRegister(15) == 0x01020304);
    assert(stateA.readRegister(16) == 0x5a);
    assert(stateA.readRegister(17) == 0x88776655); // implicit atomic follows PSTATE.CLE
    assert(stateA.readRegister(18) == 0x5a);
    assert(stateA.readRegister(24) == 0x11223344); // successful CASA
    assert(stateA.readRegister(26) == 0xaabbccdd); // failed CASA returns old word
    assert(stateA.readRegister(29) == 0x0123456789abcdefULL); // successful CASXA
    assert(stateA.readRegister(31) == 0xfedcba9876543210ULL); // failed CASXA
    assert(readMemoryWord(memoryA, 0x418) == 0x89001234);
    assert(readMemoryWord(memoryA, 0x41a) == 0x1234dead);
    assert(readMemoryWord(memoryA, 0x41c) == 0xdeadbeef);
    assert(readMemoryDoubleword(memoryA, 0x420) == 0x1122334455667788ULL);
    assert(readMemoryWord(memoryA, 0x428) == 0xa1b2c3d4);
    assert(memoryA.GetRawData()[0x42c] == 0xff);
    assert(readMemoryWord(memoryA, 0x430) == 0xddccbbaa); // little endian SWAP
    assert(memoryA.GetRawData()[0x434] == 0xff);
    assert(readMemoryWord(memoryA, 0x440) == 0xaabbccdd);
    assert(readMemoryDoubleword(memoryA, 0x448) == 0xfedcba9876543210ULL);
    std::cout << "Guest trace: alternate byte/half/word/double loads and stores, both ASI "
                 "forms, CASA success/failure, CASXA success/failure, SWAP[A], and "
                 "LDSTUB[A] matched in two VMs after every serialized step.\n";
}

void testSPARC64Phase8UnsupportedASIAndPrivilege() {
    const uint32_t unsupported = encodeASIImmediate(0x10, 2, 1, 0x81, 0);
    VirtualMachine unsupportedVM(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(unsupportedVM, {{0, unsupported}});
    auto& unsupportedMemory = dynamic_cast<Memory&>(unsupportedVM.getMemory());
    auto& unsupportedPlugin = sparcPlugin(unsupportedVM);
    auto& unsupportedState = sparcState(unsupportedPlugin);
    unsupportedState.writeRegister(1, 0x400);
    unsupportedState.writeRegister(2, 0xfeedfacecafebeefULL);
    writeBigEndian(unsupportedMemory, 0x400, 4, 0x12345678);
    const auto memoryBefore = rawMemory(unsupportedMemory);
    assert(!unsupportedVM.step());
    assert(!unsupportedVM.getCPU().didLastStepRetire());
    assert(unsupportedState.getTL() == 0 && unsupportedState.getPC() == 0 &&
           unsupportedState.getNPC() == 4);
    assert(unsupportedState.readRegister(2) == 0xfeedfacecafebeefULL);
    assert(rawMemory(unsupportedMemory) == memoryBefore);
    assert(unsupportedPlugin.lastDiagnostic().find("Unsupported SPARC V9 ASI 0x81") !=
           std::string::npos);

    // Restricted ASI privilege has priority over the word-alignment fault.
    VirtualMachine restrictedVM(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(restrictedVM, {{0, encodeASIImmediate(0x10, 2, 1, 0x04, 0)}});
    auto& restrictedMemory = dynamic_cast<Memory&>(restrictedVM.getMemory());
    auto& restrictedState = sparcState(sparcPlugin(restrictedVM));
    restrictedState.setCCR(0xa5);
    restrictedState.setASI(0x80);
    restrictedState.writeRegister(1, 0x401);
    restrictedState.writeRegister(2, 0xfeedfacecafebeefULL);
    writeBigEndian(restrictedMemory, 0x400, 4, 0x12345678);
    const auto restrictedBefore = rawMemory(restrictedMemory);
    assert(restrictedVM.step());
    assert(!restrictedVM.getCPU().didLastStepRetire());
    assert(restrictedState.getTL() == 1);
    const auto& trap = restrictedState.getTrapStackEntry(1);
    assert(trap.tpc == 0 && trap.tnpc == 4 && trap.tt == 0x37);
    assert(trap.tstate == packTState(0xa5, 0x80, 0, 0));
    assert(restrictedState.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 2) ==
           0xfeedfacecafebeefULL);
    assert(rawMemory(restrictedMemory) == restrictedBefore);
    std::cout << "ASI faults: unsupported secondary 0x81 did not alias primary; user use of "
                 "restricted ASI 0x04 trapped as privileged_action before alignment.\n";
}

void testSPARC64Phase8AtomicFaultsAndDelayRetry(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase8_asi_atomics.bin");
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
    prepareFlatVM(a, image); prepareFlatVM(b, image);
    auto& memoryA = dynamic_cast<Memory&>(a.getMemory());
    auto& memoryB = dynamic_cast<Memory&>(b.getMemory());
    auto& stateA = sparcState(sparcPlugin(a));
    auto& stateB = sparcState(sparcPlugin(b));
    for (Memory* memory : {&memoryA, &memoryB}) writeBigEndian(*memory, 0x440, 4, 0x11223344);
    for (SPARC64ISAState* state : {&stateA, &stateB}) {
        state->setPCAndNPC(0x500, 0x504);
        state->setCWP(2);
        state->setCCR(0xa5);
        state->setASI(0x80);
        state->setPState(SPARC64ISAState::PStateCLE);
        state->writeRegister(1, 0x540);
        state->writeRegister(17, 0x441); // %l1, repaired by the guest trap handler
        state->writeRegister(18, 0x11223344);
        state->writeRegister(19, 0xaabbccdd);
    }
    const auto bytesBefore = rawMemory(memoryA);
    stepSPARC64Pair(a, b); // JMPL leaves the CAS delay slot pending.
    assert(stateA.getPC() == 0x504 && stateA.getNPC() == 0x540);
    stepSPARC64Pair(a, b); // misaligned CASA traps before reading or writing memory
    assert(!a.getCPU().didLastStepRetire());
    const auto& trap = stateA.getTrapStackEntry(1);
    assert(trap.tpc == 0x504 && trap.tnpc == 0x540 && trap.tt == 0x34);
    assert(trap.tstate == packTState(0xa5, 0x80, SPARC64ISAState::PStateCLE, 2));
    assert(stateA.readRegister(19) == 0xaabbccdd);
    assert(rawMemory(memoryA) == bytesBefore);
    stepSPARC64Pair(a, b); // guest handler aligns %l1
    stepSPARC64Pair(a, b); // RETRY restores delay-slot PC and pending target
    assert(stateA.getPC() == 0x504 && stateA.getNPC() == 0x540);
    stepSPARC64Pair(a, b); // CASA retires and stores only after repair
    assert(stateA.getPC() == 0x540 && stateA.readRegister(19) == 0x11223344);
    assert(readMemoryWord(memoryA, 0x440) == 0xaabbccdd);
    stepSPARC64Pair(a, b); // target instruction
    assert(stateA.readRegister(7) == 77);

    VirtualMachine faultVM(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(faultVM, {{0, encodeCASAImmediate(0x3c, 3, 1, 0x80, 2)}});
    auto& faultMemory = dynamic_cast<Memory&>(faultVM.getMemory());
    auto& faultPlugin = sparcPlugin(faultVM);
    auto& faultState = sparcState(faultPlugin);
    faultState.writeRegister(1, 0x10000); // outside finite guest RAM
    faultState.writeRegister(2, 0x11223344);
    faultState.writeRegister(3, 0xdeadbeef);
    const auto faultBefore = rawMemory(faultMemory);
    assert(!faultVM.step());
    assert(!faultVM.getCPU().didLastStepRetire());
    assert(faultState.getTL() == 0 && faultState.getPC() == 0 && faultState.getNPC() == 4);
    assert(faultState.readRegister(3) == 0xdeadbeef);
    assert(rawMemory(faultMemory) == faultBefore);
    assert(faultPlugin.lastDiagnostic().find("atomic access failed") != std::string::npos);
    std::cout << "Atomic fault trace: delay-slot CASA saved TPC/TNPC=0x504/0x540, made no "
                 "partial change, RETRY completed the atomic operation; out-of-range CAS "
                 "did not retire or mutate state.\n";
}

void testSPARC64Phase8GuestCASLock(const std::string& directory) {
    const auto image = loadFixture(directory + "/phase8_asi_atomics.bin");
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64");
    prepareFlatVM(a, image); prepareFlatVM(b, image);
    auto& memoryA = dynamic_cast<Memory&>(a.getMemory());
    auto& memoryB = dynamic_cast<Memory&>(b.getMemory());
    auto& stateA = sparcState(sparcPlugin(a));
    auto& stateB = sparcState(sparcPlugin(b));
    for (Memory* memory : {&memoryA, &memoryB}) writeBigEndian(*memory, 0x480, 4, 0);
    for (SPARC64ISAState* state : {&stateA, &stateB}) {
        state->setPCAndNPC(0x700, 0x704);
        state->setCWP(3);
        state->setASI(0x80);
        state->writeRegister(16, 0); // expected unlocked value
        state->writeRegister(17, 0x480); // lock word
        state->writeRegister(18, 1); // replacement locked value
    }
    runSPARC64PairUntil(a, b, 0x720);
    assert(stateA.readRegister(19) == 1);
    assert(readMemoryWord(memoryA, 0x480) == 1);

    // A pre-held word exercises the sequential failed-compare branch; this is
    // not a claim that two execution contexts contended simultaneously.
    for (Memory* memory : {&memoryA, &memoryB}) writeBigEndian(*memory, 0x480, 4, 1);
    for (SPARC64ISAState* state : {&stateA, &stateB}) {
        state->setPCAndNPC(0x700, 0x704);
        state->writeRegister(19, 0);
    }
    runSPARC64PairUntil(a, b, 0x720);
    assert(stateA.readRegister(19) == 2);
    assert(readMemoryWord(memoryA, 0x480) == 1);
    std::cout << "Guest CAS lock: acquire-on-zero and failed compare paths executed; no "
                 "concurrent contention is modeled.\n";
}

void testSPARC64Phase8AddressMaskAliasesAndHostAtomicity() {
    VirtualMachine addressMaskVM(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(addressMaskVM, {
        {0, encodeASIImmediate(0x10, 2, 1, 0x80, 0)},
        {4, encodeASIImmediate(0x14, 3, 1, 0x80, 0)}
    });
    auto& addressMaskMemory = dynamic_cast<Memory&>(addressMaskVM.getMemory());
    auto& addressMaskState = sparcState(sparcPlugin(addressMaskVM));
    addressMaskState.setPState(SPARC64ISAState::PStateAM | SPARC64ISAState::PStateCLE);
    addressMaskState.setASI(0x80);
    addressMaskState.writeRegister(1, 0x100000500ULL);
    addressMaskState.writeRegister(3, 0x12345678);
    writeBigEndian(addressMaskMemory, 0x500, 4, 0x89abcdef);
    assert(addressMaskVM.step() && addressMaskState.readRegister(2) == 0x89abcdefULL);
    assert(addressMaskVM.step());
    assert(readMemoryWord(addressMaskMemory, 0x500) == 0x12345678);
    assert(addressMaskMemory.GetRawData()[0x500] == 0x12);
    std::cout << "Address mode: PSTATE.AM masked alternate-space load/store addresses to 32 bits; "
                 "ASI 0x80 retained big-endian behavior with PSTATE.CLE set.\n";

    VirtualMachine aliasVM(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(aliasVM, {
        {0, encodeCASARegister(0x3c, 1, 1, 2)},
        {4, encodeCASAImmediate(0x3c, 5, 4, 0x80, 5)},
        {8, encodeCASAImmediate(0x3c, 7, 4, 0x80, 6)},
        {12, encodeCASARegister(0x3c, 9, 10, 11)}
    });
    auto& aliasMemory = dynamic_cast<Memory&>(aliasVM.getMemory());
    auto& aliasState = sparcState(sparcPlugin(aliasVM));
    aliasState.setASI(0x80);
    aliasState.writeRegister(1, 0x4c0); // rd == rs1: address and replacement are captured first
    aliasState.writeRegister(2, 0x01020304);
    aliasState.writeRegister(4, 0x4c4);
    aliasState.writeRegister(5, 0x55667788); // rd == compare register
    aliasState.writeRegister(6, 0);
    aliasState.writeRegister(7, 0xdeadbeef);
    aliasState.writeRegister(9, 0xaabbccdd);
    aliasState.writeRegister(10, 0x4d0);
    aliasState.writeRegister(11, 0x11223344);
    writeBigEndian(aliasMemory, 0x4c0, 4, 0x01020304);
    writeBigEndian(aliasMemory, 0x4c4, 4, 0x55667788);
    writeBigEndian(aliasMemory, 0x4c8, 4, 0x89abcdef);
    writeBigEndian(aliasMemory, 0x4d0, 4, 0x44332211); // LE view is 0x11223344
    assert(aliasVM.step());
    assert(aliasState.readRegister(1) == 0x01020304ULL);
    assert(readMemoryWord(aliasMemory, 0x4c0) == 0x000004c0);
    assert(aliasVM.step());
    assert(aliasState.readRegister(5) == 0x55667788ULL);
    assert(readMemoryWord(aliasMemory, 0x4c4) == 0x55667788);
    aliasState.writeRegister(4, 0x4c8);
    assert(aliasVM.step());
    assert(aliasState.readRegister(7) == 0x89abcdefULL); // CASA word result is zero-extended
    assert(readMemoryWord(aliasMemory, 0x4c8) == 0x89abcdef);
    aliasState.setASI(0x88);
    assert(aliasVM.step()); // CASA i=1 selects %asi and uses primary-little byte order
    assert(aliasState.readRegister(9) == 0x11223344ULL);
    assert(readMemoryWord(aliasMemory, 0x4d0) == 0xddccbbaa);
    std::cout << "CAS aliases: rd==rs1 and rd==rs2 operands were captured; failed CASA returned "
                 "a high-bit word zero-extended unchanged; %asi CASA used little-endian bytes.\n";

    Memory concurrentMemory(4096, false);
    writeBigEndian(concurrentMemory, 0x100, 4, 0);
    std::atomic<unsigned> ready{0};
    std::atomic<bool> go{false};
    std::array<uint64_t, 2> observed{};
    std::array<std::thread, 2> workers = {
        std::thread([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
            observed[0] = concurrentMemory.AtomicCompareExchange(0x100, 4, 0, 1, false);
        }),
        std::thread([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
            observed[1] = concurrentMemory.AtomicCompareExchange(0x100, 4, 0, 2, false);
        })
    };
    while (ready.load(std::memory_order_acquire) != 2) std::this_thread::yield();
    go.store(true, std::memory_order_release);
    for (auto& worker : workers) worker.join();
    assert((observed[0] == 0) != (observed[1] == 0));
    const uint32_t winner = readMemoryWord(concurrentMemory, 0x100);
    assert((winner == 1 && observed[0] == 0 && observed[1] == 1) ||
           (winner == 2 && observed[1] == 0 && observed[0] == 2));
    std::cout << "Memory atomicity: two concurrent Memory CAS calls produced one winner and "
                 "one observation of that winner's value.\n";

    Memory readOnlyMemory(4096, false);
    writeBigEndian(readOnlyMemory, 0x100, 4, 0x12345678);
    const auto readOnlyBefore = rawMemory(readOnlyMemory);
    readOnlyMemory.GetMMU().MapIdentityRange(0, 4096, PermissionFlags::READ);
    readOnlyMemory.GetMMU().SetEnabled(true);
    bool writePermissionRejected = false;
    try {
        (void)readOnlyMemory.AtomicCompareExchange(0x100, 4, 0, 0xaabbccdd, false);
    } catch (const std::exception&) {
        writePermissionRejected = true;
    }
    assert(writePermissionRejected);
    assert(rawMemory(readOnlyMemory) == readOnlyBefore);
    std::cout << "CAS permission: a failed compare still required write permission and faulted "
                 "without changing memory.\n";
}

void testSPARC64Phase8(const std::string& directory) {
    testSPARC64Phase8EncodingAndDisassembly();
    testSPARC64Phase8GuestASIAndAtomics(directory);
    testSPARC64Phase8UnsupportedASIAndPrivilege();
    testSPARC64Phase8AtomicFaultsAndDelayRetry(directory);
    testSPARC64Phase8GuestCASLock(directory);
    testSPARC64Phase8AddressMaskAliasesAndHostAtomicity();
    std::cout << "SPARC64 alternate primary ASI and atomic qualification passed.\n";
}
