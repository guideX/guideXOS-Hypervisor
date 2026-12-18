// Included by the SPARC64 VM qualification harness.
size_t phase4Steps = 0;
size_t phase4Retirements = 0;

bool phase4Step(VirtualMachine& vm) {
    const bool ok = vm.step();
    ++phase4Steps;
    if (vm.getCPU().didLastStepRetire()) ++phase4Retirements;
    return ok;
}

struct OracleResult {
    uint64_t value;
    uint8_t flags;
};

// Bit-serial arithmetic provides a separate carry/borrow and overflow oracle.
OracleResult oracleInteger(uint64_t a, uint64_t b, unsigned width, unsigned op) {
    bool carry = false;
    bool intoSign = false;
    uint64_t value = 0;
    for (unsigned bit = 0; bit < width; ++bit) {
        const bool x = ((a >> bit) & 1) != 0;
        const bool y = ((b >> bit) & 1) != 0;
        bool out = false;
        bool result = false;
        if (bit == width - 1) intoSign = carry;
        switch (op) {
            case 0x10:
                result = x ^ y ^ carry;
                out = (x && y) || (x && carry) || (y && carry);
                break;
            case 0x14:
                result = x ^ y ^ carry;
                out = (!x && (y || carry)) || (y && carry);
                break;
            case 0x11: result = x && y; break;
            case 0x12: result = x || y; break;
            case 0x13: result = x != y; break;
            default: assert(false);
        }
        if (result) value |= uint64_t{1} << bit;
        carry = out;
    }
    const bool arithmetic = op == 0x10 || op == 0x14;
    const uint8_t flags = static_cast<uint8_t>(
        (((value >> (width - 1)) & 1) << 3) |
        ((value == 0) << 2) |
        ((arithmetic && (intoSign != carry)) << 1) |
        (arithmetic && carry));
    return {value, flags};
}

bool oracleBranch(unsigned condition, unsigned flags) {
    const bool n = (flags & 8) != 0, z = (flags & 4) != 0;
    const bool v = (flags & 2) != 0, c = (flags & 1) != 0;
    const bool truth[16] = {
        false, z, z || n != v, n != v, c || z, c, n, v,
        true, !z, !z && n == v, n == v, !c && !z, !c, !n, !v
    };
    return truth[condition];
}

uint32_t phase4Branch(bool predicted, unsigned cond, bool annul, unsigned cc,
                      bool hint, int displacementWords) {
    return (static_cast<uint32_t>(annul) << 29) | (cond << 25) |
           ((predicted ? 1U : 2U) << 22) |
           (predicted ? (cc << 20) | (static_cast<uint32_t>(hint) << 19) |
                        (static_cast<uint32_t>(displacementWords) & 0x7ffffU)
                      : (static_cast<uint32_t>(displacementWords) & 0x3fffffU));
}

void testPhase4Arithmetic() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    auto& plugin = *dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
    std::mt19937_64 random(0x535041524334ULL);
    size_t cases = 0;
    auto run = [&](unsigned op, unsigned rd, unsigned rs1, bool imm,
                   unsigned operand, uint64_t a, uint64_t b) {
        state.setCWP(static_cast<uint8_t>(cases % 8));
        const uint16_t banks[] = {0, SPARC64ISAState::PStateAG,
            SPARC64ISAState::PStateIG, SPARC64ISAState::PStateMG};
        state.setPState(banks[(cases / 8) % 4]);
        state.writeRegister(rs1, a);
        if (!imm) state.writeRegister(operand, b);
        const uint64_t lhs = state.readRegister(rs1);
        const uint64_t rhs = imm
            ? static_cast<uint64_t>((operand & 0x1000) ? static_cast<int64_t>(operand) - 8192
                                                        : static_cast<int64_t>(operand))
            : state.readRegister(operand);
        const auto lo = oracleInteger(lhs, rhs, 32, op);
        const auto hi = oracleInteger(lhs, rhs, 64, op);
        const uint32_t word = encodeFormat3(static_cast<uint8_t>(op), static_cast<uint8_t>(rd),
            static_cast<uint8_t>(rs1), imm, static_cast<uint16_t>(operand));
        writeInstruction(memory, 0, word);
        state.setCCR(0xff);
        state.setPCAndNPC(0, 4);
        std::unique_ptr<SPARC64ISAState> expectedState;
        if (cases % 257 == 0) {
            expectedState = std::make_unique<SPARC64ISAState>(state);
            expectedState->writeRegister(rd, hi.value);
            expectedState->setCCR(static_cast<uint8_t>((hi.flags << 4) | lo.flags));
            expectedState->setPCAndNPC(4, 8);
        }
        assert(phase4Step(vm) && vm.getCPU().didLastStepRetire());
        assert(state.readRegister(rd) == (rd == 0 ? 0 : hi.value));
        assert(state.getCCR() == static_cast<uint8_t>((hi.flags << 4) | lo.flags));
        assert(state.getPC() == 4 && state.getNPC() == 8);
        if (expectedState) {
            std::vector<uint8_t> bytes(expectedState->getStateSize());
            expectedState->serialize(bytes.data());
            assert(plugin.serialize_state() == bytes);
        }
        ++cases;
    };
    const uint64_t boundaries[] = {0, 1, UINT64_MAX, 0x7fffffff, 0x80000000,
        0xffffffff, 0x100000000ULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL};
    const unsigned immediates[] = {0, 1, 0xfff, 0x1000, 0x1fff};
    for (unsigned op = 0x10; op <= 0x14; ++op) {
        for (uint64_t a : boundaries) for (uint64_t b : boundaries)
            run(op, 3, 1, false, 2, a, b);
        for (unsigned rd = 0; rd < 32; ++rd)
            for (unsigned rs1 = 0; rs1 < 32; ++rs1) {
                for (unsigned rs2 = 0; rs2 < 32; ++rs2)
                    run(op, rd, rs1, false, rs2, random(), random());
                for (unsigned imm : immediates)
                    run(op, rd, rs1, true, imm, random(), 0);
            }
        for (unsigned i = 0; i < 1000; ++i)
            run(op, 3, 1, false, 2, random(), random());
        writeInstruction(memory, 0, encodeFormat3(static_cast<uint8_t>(op), 0, 1, true, 0));
        const std::string dis = plugin.disassemble(memory, 0);
        const char* names[] = {"addcc", "andcc", "orcc", "xorcc", "subcc"};
        assert(dis.find(names[op - 0x10]) == 0);
    }
    std::cout << "SPARC64-4 arithmetic VM cases=" << cases << '\n';
}

void testPhase4Branches() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    auto& plugin = *dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
    size_t cases = 0;
    for (unsigned family = 0; family < 2; ++family)
        for (unsigned cond = 0; cond < 16; ++cond)
            for (unsigned icc = 0; icc < 16; ++icc)
                for (unsigned xcc = 0; xcc < 16; ++xcc)
                    for (unsigned annul = 0; annul < 2; ++annul)
                        for (unsigned group = 0; group < (family ? 2U : 1U); ++group)
                            for (unsigned hint = 0; hint < (family ? 2U : 1U); ++hint) {
                                const int disp = (cases & 1) ? -8 : 12;
                                const uint32_t word = phase4Branch(family != 0, cond, annul != 0,
                                    group ? 2 : 0, hint != 0, disp);
                                writeInstruction(memory, 0x100, word);
                                state.setCCR(static_cast<uint8_t>((xcc << 4) | icc));
                                state.setPCAndNPC(0x100, 0x304);
                                const bool taken = oracleBranch(cond, group ? xcc : icc);
                                const uint64_t target = 0x100 + static_cast<uint64_t>(disp * 4);
                                uint64_t pc = 0x304, npc = taken ? target : 0x308;
                                if (annul && cond == 8) { pc = target; npc = target + 4; }
                                else if (annul && !taken) { pc = 0x308; npc = 0x30c; }
                                assert(phase4Step(vm) && vm.getCPU().didLastStepRetire());
                                assert(state.getPC() == pc && state.getNPC() == npc);
                                assert(state.getCCR() == ((xcc << 4) | icc));
                                if (cases % 1024 == 0) {
                                    const auto saved = plugin.serialize_state();
                                    assert(plugin.deserialize_state(saved));
                                    assert(plugin.serialize_state() == saved);
                                }
                                ++cases;
                            }
    // Reserved BPcc selectors trap before changing the branch continuation.
    for (unsigned cc : {1U, 3U}) {
        state.reset();
        state.setPCAndNPC(0x100, 0x304);
        writeInstruction(memory, 0x100, phase4Branch(true, 8, false, cc, true, 1));
        assert(phase4Step(vm) && !vm.getCPU().didLastStepRetire());
        const auto& frame = state.getTrapStackEntry(1);
        assert(state.getTL() == 1 && frame.tt == 0x10 && frame.tpc == 0x100 && frame.tnpc == 0x304);
    }
    for (bool predicted : {false, true}) {
        const unsigned bits = predicted ? 19 : 22;
        const int limit = 1 << (bits - 1);
        for (int disp : {-limit, -1, 0, 1, limit - 1}) {
            state.reset();
            state.setPCAndNPC(0x100, 0x104);
            writeInstruction(memory, 0x100, phase4Branch(predicted, 8, false, 0, true, disp));
            assert(phase4Step(vm));
            assert(state.getPC() == 0x104);
            assert(state.getNPC() == 0x100 + static_cast<uint64_t>(int64_t{disp} * 4));
        }
        state.reset();
        state.setPState(SPARC64ISAState::PStateAM);
        state.setPCAndNPC(0x100000100ULL, 0x100000104ULL);
        writeInstruction(memory, 0x100, phase4Branch(predicted, 8, false, 0, false, 4));
        writeInstruction(memory, 0x104, 0x01000000);
        assert(phase4Step(vm) && state.getPC() == 0x100000104ULL &&
               state.getNPC() == 0x100000110ULL);
        assert(phase4Step(vm) && state.getPC() == 0x100000110ULL);
    }
    // The annulled slot is outside flat memory and is never fetched.
    state.reset();
    state.setPCAndNPC(0x100, 0x10000);
    writeInstruction(memory, 0x100, phase4Branch(false, 8, true, 0, false, 4));
    writeInstruction(memory, 0x110, 0x01000000);
    assert(phase4Step(vm) && state.getPC() == 0x110);
    assert(phase4Step(vm) && vm.getCPU().didLastStepRetire() && state.getTL() == 0);
    std::cout << "SPARC64-4 branch VM combinations=" << cases << '\n';
}

void testPhase4CallsAndCouples() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    auto& plugin = *dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
    for (uint32_t field : {0U, 1U, 0x1fffffffU, 0x20000000U, 0x3fffffffU}) {
        for (bool am : {false, true}) {
            state.reset();
            state.setCWP(3);
            state.setPState(am ? SPARC64ISAState::PStateAM : 0);
            const uint64_t pc = am ? 0x100000100ULL : 0x100;
            state.setPCAndNPC(pc, 0x304);
            writeInstruction(memory, 0x100, 0x40000000U | field);
            assert(phase4Step(vm) && vm.getCPU().didLastStepRetire());
            const int64_t signedField = field >= 0x20000000U
                ? static_cast<int64_t>(field) - 0x40000000LL : field;
            assert(state.getPC() == 0x304);
            assert(state.getNPC() == pc + static_cast<uint64_t>(signedField * 4));
            assert(state.readRegister(15) == 0x100 && state.getCWP() == 3);
        }
    }
    state.reset();
    state.setPCAndNPC(0x100, 0x104);
    writeInstruction(memory, 0x100, 0x40000004U);
    writeInstruction(memory, 0x104, encodeFormat3(0x02, 4, 15, true, 0));
    assert(phase4Step(vm) && state.readRegister(15) == 0x100);
    assert(plugin.deserialize_state(plugin.serialize_state()));
    assert(phase4Step(vm) && state.readRegister(4) == 0x100 && state.getPC() == 0x110);
    // V9 Table 13 applies to each transfer in a couple, including nonsequential nPC.
    const uint32_t call16 = 0x40000004U;
    const uint32_t call32From4 = 0x40000007U;
    const uint32_t jump32 = encodeJmpl(0, 1, true, 0);
    const uint32_t branch16 = phase4Branch(false, 8, false, 0, false, 4);
    const uint32_t branch32From4 = phase4Branch(false, 8, false, 0, false, 7);
    for (uint32_t first : {call16, branch16}) {
        for (uint32_t second : {call32From4, jump32, branch32From4}) {
            state.reset();
            state.writeRegister(1, 32);
            writeInstruction(memory, 0, first);
            writeInstruction(memory, 4, second);
            writeInstruction(memory, 16, 0x01000000);
            assert(phase4Step(vm) && state.getPC() == 4 && state.getNPC() == 16);
            assert(phase4Step(vm) && state.getPC() == 16 && state.getNPC() == 32);
            assert(phase4Step(vm) && state.getPC() == 32 && state.getNPC() == 36);
        }
    }
    // An annulled transfer must never execute, even when it would trap.
    state.reset();
    writeInstruction(memory, 0, phase4Branch(false, 8, true, 0, false, 4));
    writeInstruction(memory, 4, 0xffffffffU);
    writeInstruction(memory, 16, 0x01000000);
    assert(phase4Step(vm) && state.getPC() == 16 && state.getNPC() == 20);
    assert(phase4Step(vm) && vm.getCPU().didLastStepRetire() && state.getTL() == 0);
}

void testPhase4TrapAndVisibility() {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, wordBytes(0x01000000));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    auto& plugin = *dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin.getState());
    for (unsigned kind = 0; kind < 3; ++kind) {
        state.reset();
        state.setCCR(4);
        state.writeRegister(15, 0xfeed);
        const uint32_t transfer = kind == 0 ? 0x40000004U :
            phase4Branch(false, 1, false, 0, false, 4);
        writeInstruction(memory, 0, transfer);
        writeInstruction(memory, 4, 0);
        writeInstruction(memory, 0x200, encodeDoneRetry(0));
        assert(phase4Step(vm) && vm.getCPU().didLastStepRetire());
        assert(state.getPC() == 4 && state.getNPC() == 16);
        if (kind == 0) assert(state.readRegister(15) == 0);
        if (kind == 2) {
            writeInstruction(memory, 0, phase4Branch(false, 1, true, 0, false, 4));
            state.reset();
            state.setCCR(0);
            assert(phase4Step(vm) && state.getPC() == 8 && state.getNPC() == 12);
            writeInstruction(memory, 8, 0x01000000);
            assert(phase4Step(vm) && vm.getCPU().didLastStepRetire() && state.getTL() == 0);
            continue;
        }
        assert(phase4Step(vm) && !vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 1 && state.getPC() == 0x200);
        const auto frame = state.getTrapStackEntry(1);
        assert(frame.tt == 0x10 && frame.tpc == 4 && frame.tnpc == 16);
        if (kind == 0) assert(state.readRegister(15) == 0);
        assert(plugin.deserialize_state(plugin.serialize_state()));
        assert(phase4Step(vm) && vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 0 && state.getPC() == 16 && state.getNPC() == 20);
    }
    // A not-taken branch still executes its slot without annul. RETRY
    // restores the nonsequential pair and the slot traps again.
    state.reset();
    writeInstruction(memory, 0, phase4Branch(true, 1, false, 2, true, 4));
    writeInstruction(memory, 4, 0);
    writeInstruction(memory, 0x200, encodeDoneRetry(1));
    assert(phase4Step(vm) && state.getPC() == 4 && state.getNPC() == 8);
    assert(phase4Step(vm) && !vm.getCPU().didLastStepRetire());
    assert(state.getTrapStackEntry(1).tpc == 4 && state.getTrapStackEntry(1).tnpc == 8);
    assert(plugin.deserialize_state(plugin.serialize_state()));
    assert(phase4Step(vm) && state.getPC() == 4 && state.getNPC() == 8);
    assert(phase4Step(vm) && !vm.getCPU().didLastStepRetire() && state.getTL() == 1);
    // Arithmetic in the slot changes CCR only after the first branch decides.
    state.reset();
    state.writeRegister(1, 1);
    writeInstruction(memory, 0, encodeFormat3(0x14, 0, 1, true, 1));
    writeInstruction(memory, 4, phase4Branch(false, 1, false, 0, false, 3));
    writeInstruction(memory, 8, encodeFormat3(0x14, 0, 0, true, 1));
    writeInstruction(memory, 16, phase4Branch(false, 3, false, 0, false, 4));
    writeInstruction(memory, 20, 0x01000000);
    assert(phase4Step(vm) && state.getCCR() == 0x44);
    assert(phase4Step(vm) && state.getPC() == 8 && state.getNPC() == 16);
    assert(phase4Step(vm) && state.getPC() == 16 && state.getCCR() == 0x99);
    assert(phase4Step(vm) && state.getPC() == 20 && state.getNPC() == 32);
    state.reset();
    state.writeRegister(1, 2);
    writeInstruction(memory, 4, phase4Branch(false, 1, true, 0, false, 3));
    writeInstruction(memory, 12, 0x01000000);
    assert(phase4Step(vm) && state.getCCR() == 0);
    assert(phase4Step(vm) && state.getPC() == 12 && state.getCCR() == 0);
    assert(phase4Step(vm) && state.getCCR() == 0);

    // Handler changes both nibbles, then DONE restores them for an XCC branch.
    state.reset();
    state.writeRegister(1, 0x100000000ULL);
    writeInstruction(memory, 0, encodeFormat3(0x12, 0, 1, true, 0));
    writeInstruction(memory, 4, 0);
    writeInstruction(memory, 0x200, encodeFormat3(0x14, 0, 0, true, 1));
    writeInstruction(memory, 0x204, encodeDoneRetry(0));
    writeInstruction(memory, 8, phase4Branch(true, 9, false, 2, true, 4));
    assert(phase4Step(vm) && state.getCCR() == 0x04);
    assert(phase4Step(vm) && state.getTL() == 1);
    assert(phase4Step(vm) && state.getCCR() == 0x99);
    assert(phase4Step(vm) && state.getCCR() == 0x04 && state.getPC() == 8);
    assert(phase4Step(vm) && state.getPC() == 12 && state.getNPC() == 24);
}

void testPhase4Program(const std::string& path, bool loop, bool negative) {
    const auto bytes = loadFixture(path);
    VirtualMachine a(64 * 1024, 1, "SPARC64"), b(64 * 1024, 1, "SPARC64"),
                   restored(64 * 1024, 1, "SPARC64");
    prepareFlatVM(a, bytes);
    prepareFlatVM(b, bytes);
    prepareFlatVM(restored, bytes);
    auto& pa = *dynamic_cast<SPARC64ISAPlugin*>(a.getISAPluginForCPU(0));
    auto& pb = *dynamic_cast<SPARC64ISAPlugin*>(b.getISAPluginForCPU(0));
    auto& pr = *dynamic_cast<SPARC64ISAPlugin*>(restored.getISAPluginForCPU(0));
    auto& state = dynamic_cast<SPARC64ISAState&>(pa.getState());
    size_t retired = 0, taken = 0, notTaken = 0, slots = 0;
    const size_t expected = loop ? 403 : 10;
    while (retired < expected) {
        const size_t index = retired;
        const uint64_t pc = state.getPC();
        // Restore the complete plugin state at every boundary before continuing
        // in the second independently initialized VM.
        assert(pr.deserialize_state(pa.serialize_state()));
        assert(phase4Step(a) && phase4Step(b) && phase4Step(restored));
        assert(a.getCPU().didLastStepRetire() && b.getCPU().didLastStepRetire() &&
               restored.getCPU().didLastStepRetire());
        assert(pa.serialize_state() == pb.serialize_state());
        assert(pa.serialize_state() == pr.serialize_state());
        if (loop) {
            if (index == 0) {
                assert(state.getPC() == 4 && state.getNPC() == 8);
            } else if (index == 1) {
                assert(state.getPC() == 8 && state.getNPC() == 12);
            } else if (index < 402) {
                const size_t iteration = (index - 2) / 4;
                const size_t phase = (index - 2) % 4;
                const uint64_t n = iteration + 1;
                const uint64_t pcs[] = {12, 16, 20, iteration < 99 ? 8ULL : 24ULL};
                const uint64_t npcs[] = {16, 20, iteration < 99 ? 8ULL : 24ULL,
                                         iteration < 99 ? 12ULL : 28ULL};
                assert(state.getPC() == pcs[phase] && state.getNPC() == npcs[phase]);
                assert(state.readRegister(1) == n * (n + 1) / 2);
                assert(state.readRegister(2) == n + (phase == 3 ? 1 : 0));
                const uint8_t flags = phase == 0 ? (iteration == 0 ? 0 : 0x99)
                                                  : (iteration == 99 ? 0x44 : 0x99);
                assert(state.getCCR() == flags);
            } else {
                assert(state.getPC() == 28 && state.getNPC() == 32);
            }
        } else {
            const uint64_t pcs[] = {4, 8, 20, 24, 28, negative ? 44ULL : 32ULL,
                                    negative ? 48ULL : 36ULL, negative ? 52ULL : 40ULL,
                                    12, 16};
            const uint64_t npcs[] = {8, 20, 24, 28, negative ? 44ULL : 32ULL,
                                     negative ? 48ULL : 36ULL, negative ? 52ULL : 40ULL,
                                     12, 16, 20};
            assert(state.getPC() == pcs[index] && state.getNPC() == npcs[index]);
        }
        ++retired;
        if (loop && pc == 16) {
            if (state.getNPC() == 8) ++taken;
            else ++notTaken;
        }
        if (loop && pc == 20) ++slots;
        std::cout << "fixture=" << (loop ? "loop" : "call") << " step=" << retired
                  << " pc=" << std::hex << pc << " next=" << state.getPC()
                  << " npc=" << state.getNPC() << " ccr=" << unsigned(state.getCCR())
                  << " g1=" << state.readRegister(1) << " g2=" << state.readRegister(2)
                  << " g3=" << state.readRegister(3) << " o7=" << state.readRegister(15)
                  << std::dec << '\n';
    }
    if (loop) {
        assert(state.readRegister(1) == 5050 && state.readRegister(2) == 101);
        assert(state.readRegister(3) == 1 && taken == 99 && notTaken == 1 && slots == 100);
        assert(state.getPC() == 28 && state.getNPC() == 32 && state.getCCR() == 0x44);
    } else {
        assert(state.readRegister(1) == (negative ? UINT64_MAX - 1 : 4));
        assert(state.readRegister(2) == 7 && state.readRegister(3) == (negative ? 22 : 11));
        assert(state.readRegister(6) == 1 && state.readRegister(15) == 4);
        assert(state.getPC() == 16 && state.getNPC() == 20 && state.getCWP() == 0);
    }
}

void testSPARC64Phase4(const std::string& directory) {
    testPhase4Arithmetic();
    testPhase4Branches();
    testPhase4CallsAndCouples();
    testPhase4TrapAndVisibility();
    testPhase4Program(directory + "/phase4_loop.bin", true, false);
    testPhase4Program(directory + "/phase4_call.bin", false, false);
    testPhase4Program(directory + "/phase4_call_negative.bin", false, true);
    std::cout << "SPARC64-4 three fixture paths, 423 instructions per VM stream, "
                 "1269 retirements across three VMs; total VM steps=" << phase4Steps
              << " retired=" << phase4Retirements << '\n';
}
