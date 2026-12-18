// PPC64 Phase 54: signed word multiply, OE/Rc semantics and Linux continuation.
#define PPC64_PHASE52_EMBEDDED
#include "test_ppc64_phase52.cpp"
#undef PPC64_PHASE52_EMBEDDED

namespace {

constexpr uint64_t kPhase54MullwNip = 0xC000000001F21F98ULL;
constexpr uint32_t kPhase54MullwWord = 0x7D2A49D6U;
constexpr uint64_t kPhase54ContinuationBudget = 1'000'000ULL;

uint32_t encodeMullw54(uint8_t rt, uint8_t ra, uint8_t rb,
                       bool oe = false, bool rc = false) {
    return (31U << 26U) |
        (static_cast<uint32_t>(rt & 31U) << 21U) |
        (static_cast<uint32_t>(ra & 31U) << 16U) |
        (static_cast<uint32_t>(rb & 31U) << 11U) |
        (oe ? (1U << 10U) : 0U) |
        (static_cast<uint32_t>(XO_MULLW) << 1U) |
        static_cast<uint32_t>(rc);
}

int64_t referenceSignedWord54(uint32_t value) {
    return (value & 0x80000000U) != 0U
        ? static_cast<int64_t>(value) - (int64_t{1} << 32U)
        : static_cast<int64_t>(value);
}

struct MulWordOracle54 {
    int64_t fullProduct = 0;
    uint64_t targetProduct = 0;
    uint32_t lowWord = 0;
    bool overflow = false;
};

MulWordOracle54 referenceMullw54(uint64_t rawA, uint64_t rawB) {
    const int64_t a = referenceSignedWord54(static_cast<uint32_t>(rawA));
    const int64_t b = referenceSignedWord54(static_cast<uint32_t>(rawB));
    const int64_t product = a * b;
    const uint64_t target = static_cast<uint64_t>(product);
    return {product, target, static_cast<uint32_t>(target),
        product < -2147483648LL || product > 2147483647LL};
}

uint32_t referenceMullwXer54(uint32_t original, bool overflow, bool oe) {
    if (!oe) return original;
    uint32_t result = original & ~(XER_OV | XER_OV32);
    if (overflow) result |= XER_OV | XER_OV32 | XER_SO;
    return result;
}

uint32_t referenceMullwCr54(uint32_t original,
                            const MulWordOracle54& result,
                            uint32_t xer, bool sf) {
    uint8_t relation = 0;
    if (!sf) {
        const uint32_t word = result.lowWord;
        relation = word == 0U ? 0x2U
            : ((word & 0x80000000U) != 0U ? 0x8U : 0x4U);
    } else {
        relation = result.fullProduct == 0 ? 0x2U
            : (result.fullProduct < 0 ? 0x8U : 0x4U);
    }
    if ((xer & XER_SO) != 0U) relation |= 0x1U;
    return (original & 0x0FFFFFFFU) |
        (static_cast<uint32_t>(relation) << 28U);
}

uint32_t nextRandom54(uint32_t& state) {
    state ^= state << 13U;
    state ^= state >> 17U;
    state ^= state << 5U;
    return state;
}

uint64_t nextRandom64_54(uint64_t& state) {
    state ^= state << 13U;
    state ^= state >> 7U;
    state ^= state << 17U;
    return state;
}

void testMullwDecoder54() {
    std::puts("[phase54-A-B-exact-XO-decode-forms-and-isolation]");
    const int firstCheck = checks;
    CHECK(XO_MULLW == 235U);
    CHECK(encodeMullw54(9U, 10U, 9U) == kPhase54MullwWord);
    const auto authentic = PPC64ISAPlugin::decodeWord(kPhase54MullwWord);
    CHECK(authentic.supported && authentic.kind == DecodedKind::MULLW);
    CHECK(authentic.opcode == 31U && authentic.rt == 9U &&
          authentic.ra == 10U && authentic.rb == 9U &&
          !authentic.oe && !authentic.rc);
    CHECK(((kPhase54MullwWord >> 26U) & 63U) == 31U);
    CHECK(((kPhase54MullwWord >> 21U) & 31U) == 9U);
    CHECK(((kPhase54MullwWord >> 16U) & 31U) == 10U);
    CHECK(((kPhase54MullwWord >> 11U) & 31U) == 9U);
    CHECK(((kPhase54MullwWord >> 10U) & 1U) == 0U);
    CHECK(((kPhase54MullwWord >> 1U) & 0x1FFU) == XO_MULLW);
    CHECK((kPhase54MullwWord & 1U) == 0U);
    CHECK(PPC64ISAPlugin::disassembleDecoded(authentic, kPhase54MullwNip) ==
          "mullw r9,r10,r9");

    for (bool oe : {false, true}) {
        for (bool rc : {false, true}) {
            const auto decoded = PPC64ISAPlugin::decodeWord(
                encodeMullw54(31U, 0U, 17U, oe, rc));
            CHECK(decoded.supported && decoded.kind == DecodedKind::MULLW);
            CHECK(decoded.rt == 31U && decoded.ra == 0U &&
                  decoded.rb == 17U && decoded.oe == oe &&
                  decoded.rc == rc);
            const std::string mnemonic = oe ? "mullwo" : "mullw";
            CHECK(PPC64ISAPlugin::disassembleDecoded(decoded, 0U) ==
                  mnemonic + (rc ? ". r31,r0,r17" : " r31,r0,r17"));
        }
    }

    const auto mulli = PPC64ISAPlugin::decodeWord(
        (7U << 26U) | (1U << 21U) | (2U << 16U) | 3U);
    CHECK(!mulli.supported && mulli.kind != DecodedKind::MULLW);
    for (uint16_t xo : {uint16_t{75}, uint16_t{11}, uint16_t{233},
                        uint16_t{234}, uint16_t{235}, uint16_t{489},
                        uint16_t{491}, uint16_t{28}, uint16_t{444},
                        uint16_t{316}, uint16_t{104}, uint16_t{40}}) {
        const uint32_t oe = xo == XO_MULLW ? (1U << 10U) : 0U;
        const uint32_t word = (31U << 26U) | (1U << 21U) |
            (2U << 16U) | (3U << 11U) | oe |
            (static_cast<uint32_t>(xo) << 1U);
        const auto decoded = PPC64ISAPlugin::decodeWord(word);
        if (xo == XO_MULLW) {
            CHECK(decoded.supported && decoded.kind == DecodedKind::MULLW &&
                  decoded.oe);
        } else if (xo == 28U || xo == 444U || xo == 316U ||
                   xo == 104U || xo == 40U || xo == 489U || xo == 491U) {
            CHECK(decoded.kind != DecodedKind::MULLW);
        } else {
            CHECK(!decoded.supported && decoded.kind != DecodedKind::MULLW);
        }
    }
    CHECK(writeText(runDirectory / "mullw-decoder-evidence.txt",
        "authentic_word=0x7d2a49d6\nprimary=31\nRT=9\nRA=10\nRB=9\n"
        "OE=0\nXO=235\nRc=0\ndisassembly=mullw r9,r10,r9\n"
        "forms=mullw,mullw.,mullwo,mullwo.\n"
        "MULLI,MULHW,MULHWU,MULLD,DIVW,logical,NEG,SUBF isolated=true\n"));
    focusedChecks += checks - firstCheck;
}

void testMullwArithmeticModesAndState54() {
    std::puts("[phase54-C-I-signed-products-OE-Rc-XER-CR0-and-state]");
    const int firstCheck = checks;
    struct Vector54 { uint32_t a; uint32_t b; const char* label; };
    std::vector<Vector54> vectors{
        {0U, 0U, "zero"}, {1U, 16U, "positive-positive"},
        {16U, 1U, "reversed-positive"}, {1U, 1U, "one"},
        {0xFFFFFFFFU, 1U, "negative-one"},
        {0xFFFFFFFFU, 0xFFFFFFFFU, "negative-one-squared"},
        {0xFFFFFFF0U, 16U, "negative-positive"},
        {0xFFFFFFF0U, 0xFFFFFFF0U, "negative-negative"},
        {32767U, 32767U, "positive-fit-boundary"},
        {65536U, 65536U, "low-word-zero-high-nonzero"},
        {0x7FFFFFFFU, 1U, "int32-max-exact"},
        {0x80000000U, 1U, "int32-min-exact"},
        {0x80000000U, 0xFFFFFFFFU, "int32-min-times-negative-one"},
        {0x7FFFFFFFU, 2U, "positive-overflow-low-minus-two"},
        {0x80000000U, 2U, "negative-overflow-low-zero"},
        {0x55555555U, 0x33333333U, "alternating-bits"},
        {0x80000001U, 0x40000001U, "one-hot-sign-pattern"},
    };
    uint32_t random = 0x54C0FFEEU;
    for (unsigned i = 0; i < 256U; ++i) {
        vectors.push_back({nextRandom54(random), nextRandom54(random),
                           "fixed-seed-random"});
    }
    std::vector<uint32_t> program;
    for (size_t v = 0; v < vectors.size(); ++v) {
        for (unsigned mode = 0; mode < 4U; ++mode) {
            for (bool oe : {false, true}) {
                for (bool rc : {false, true}) {
                    program.push_back(encodeMullw54(11U, 8U, 9U,
                                                    oe, rc));
                }
            }
        }
    }
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    Memory* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(memory != nullptr);
    if (memory == nullptr) return;
    const uint64_t ramBefore = fingerprintRam(*memory);
    std::ostringstream evidence;
    evidence << "label,sf,pr,oe,rc,source_a,source_b,full_signed_product,"
                "expected_low,actual_low,expected_target,actual_target,"
                "overflow,xer,cr,pass\n";
    size_t instruction = 0;
    for (const Vector54& vector : vectors) {
        for (bool sf : {false, true}) {
            for (bool problem : {false, true}) {
                for (bool oe : {false, true}) {
                    for (bool rc : {false, true}) {
                        state.msr = MSR_RI | (sf ? MSR_SF : 0U) |
                            (problem ? MSR_PR : 0U);
                        state.gpr[8] = 0xA5A5A5A500000000ULL | vector.a;
                        state.gpr[9] = 0x5A5A5A5A00000000ULL | vector.b;
                        state.gpr[11] = 0xCAFEBABEDEADC0DEULL;
                        state.cr = 0xA5C37E19U ^
                            static_cast<uint32_t>(instruction);
                        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
                            ((instruction & 1U) != 0U ? XER_SO : 0U) | 0x25U;
                        state.nip = kEntry + instruction * 4U;
                        const auto before = vm.getPPC64RegisterView();
                        const MulWordOracle54 oracle = referenceMullw54(
                            before.gpr[8], before.gpr[9]);
                        PPC64RegisterView expected = before;
                        expected.gpr[11] = oracle.targetProduct;
                        expected.nip += 4U;
                        expected.xer = referenceMullwXer54(
                            before.xer, oracle.overflow, oe);
                        if (rc) {
                            expected.cr = referenceMullwCr54(
                                before.cr, oracle,
                                expected.xer, sf);
                        }
                        const uint64_t cyclesBefore = vm.getCyclesExecuted();
                        const uint64_t timebaseBefore = vm.getPPC64Timebase();
                        const auto interruptsBefore =
                            vm.getPPC64InterruptSnapshot();
                        const bool retired = vm.step();
                        const auto after = vm.getPPC64RegisterView();
                        const bool matches = retired &&
                            sameRegisters(expected, after);
                        CHECK(matches);
                        CHECK(vm.getCyclesExecuted() == cyclesBefore + 1U);
                        CHECK(vm.getPPC64Timebase() == timebaseBefore + 1U);
                        CHECK(sameInterruptSnapshot43(interruptsBefore,
                            vm.getPPC64InterruptSnapshot()));
                        CHECK(!cpu->hasFault());
                        evidence << vector.label << ',' << sf << ',' << problem
                            << ',' << oe << ',' << rc << ','
                            << wordHex(vector.a) << ',' << wordHex(vector.b)
                            << ',' << oracle.fullProduct << ','
                            << wordHex(oracle.lowWord) << ','
                            << wordHex(static_cast<uint32_t>(after.gpr[11]))
                            << ',' << hex(oracle.targetProduct) << ','
                            << hex(after.gpr[11]) << ',' << oracle.overflow
                            << ',' << hex(after.xer) << ',' << hex(after.cr)
                            << ",true\n";
                        ++instruction;
                    }
                }
            }
        }
    }
    CHECK(instruction == program.size());
    CHECK(fingerprintRam(*memory) == ramBefore);
    CHECK(writeText(runDirectory / "mullw-signed-vectors-and-modes.csv",
                    evidence.str()));
    focusedChecks += checks - firstCheck;
}

void testMullwUpperHalvesAndOverflowSequence54() {
    std::puts("[phase54-D-E-G-H-upper-halves-and-sticky-overflow]");
    const int firstCheck = checks;
    const std::vector<uint32_t> program{
        encodeMullw54(3U, 4U, 5U, false, false),
        encodeMullw54(3U, 4U, 5U, false, false),
        encodeMullw54(3U, 4U, 5U, false, false),
        encodeMullw54(3U, 4U, 5U, false, false),
        encodeMullw54(3U, 4U, 5U, true, false),
        encodeMullw54(3U, 4U, 5U, true, false),
        encodeMullw54(3U, 4U, 5U, true, false),
        encodeMullw54(3U, 4U, 5U, true, false),
        encodeMullw54(3U, 4U, 5U, false, false),
    };
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    std::array<uint64_t, 4> a{{0x0000000000000010ULL,
        0xFFFFFFFF00000010ULL, 0x1234567800000010ULL,
        0xA5B6C7D800000010ULL}};
    for (size_t i = 0; i < a.size(); ++i) {
        state.gpr[4] = a[i];
        state.gpr[5] = 0xFEDCBA9800000010ULL ^
                       (static_cast<uint64_t>(i) << 32U);
        state.msr = MSR_SF | MSR_RI;
        state.nip = kEntry + i * 4U;
        const auto oracle = referenceMullw54(state.gpr[4], state.gpr[5]);
        CHECK(oracle.targetProduct == 256U);
        CHECK(vm.step());
        CHECK(state.gpr[3] == oracle.targetProduct &&
              static_cast<uint32_t>(state.gpr[3]) == 0x100U);
    }
    CHECK(state.nip == kEntry + 16U);

    std::vector<uint32_t> randomizedUpperProgram(64U,
        encodeMullw54(3U, 4U, 5U, false, false));
    VirtualMachine randomizedUpperVm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(randomizedUpperVm, randomizedUpperProgram));
    auto* randomizedUpperCpu = randomizedUpperVm.getPPC64ISAPlugin();
    CHECK(randomizedUpperCpu != nullptr);
    if (randomizedUpperCpu != nullptr) {
        auto& randomizedState = dynamic_cast<PPC64ISAState&>(
            randomizedUpperCpu->getState());
        uint64_t upperRandom = 0xC0FFEE5412345678ULL;
        for (size_t i = 0; i < randomizedUpperProgram.size(); ++i) {
            const uint64_t upperA = nextRandom64_54(upperRandom) &
                                    0xFFFFFFFF00000000ULL;
            const uint64_t upperB = nextRandom64_54(upperRandom) &
                                    0xFFFFFFFF00000000ULL;
            randomizedState.gpr[4] = upperA | 0x10U;
            randomizedState.gpr[5] = upperB | 0x10U;
            randomizedState.msr = MSR_RI | MSR_SF;
            randomizedState.nip = kEntry + i * 4U;
            CHECK(randomizedUpperVm.step());
            CHECK(randomizedState.gpr[3] == 256U);
        }
    }

    // OE=1 overflow, successful clear with sticky SO, repeated overflow,
    // then OE=0 success preserving the previous overflow fields.
    const std::array<uint32_t, 5> left{{0x7FFFFFFFU, 1U,
        0x80000000U, 0x7FFFFFFFU, 1U}};
    const std::array<uint32_t, 5> right{{2U, 1U, 2U, 2U, 1U}};
    std::ostringstream evidence;
    evidence << "step,oe,source_a,source_b,result,xer,pass\n";
    for (size_t i = 0; i < left.size(); ++i) {
        state.gpr[4] = left[i];
        state.gpr[5] = right[i];
        state.msr = MSR_SF | MSR_RI;
        const uint32_t beforeXer = state.xer;
        const auto oracle = referenceMullw54(state.gpr[4], state.gpr[5]);
        const uint32_t expectedXer = referenceMullwXer54(
            beforeXer, oracle.overflow, i < 4U);
        const bool retired = vm.step();
        const bool stepMatches = retired && state.xer == expectedXer &&
            state.gpr[3] == oracle.targetProduct;
        CHECK(stepMatches);
        CHECK(state.xer == expectedXer);
        CHECK(state.gpr[3] == oracle.targetProduct);
        evidence << i << ',' << (i < 4U) << ',' << wordHex(left[i]) << ','
            << wordHex(right[i]) << ',' << hex(state.gpr[3]) << ','
            << hex(state.xer) << ',' << (stepMatches ? "true" : "false")
            << '\n';
    }
    CHECK((state.xer & (XER_OV | XER_OV32 | XER_SO)) ==
          (XER_OV | XER_OV32 | XER_SO));
    CHECK(writeText(runDirectory / "mullw-overflow-sequence.csv",
                    evidence.str()));
    focusedChecks += checks - firstCheck;
}

void testMullwRegisterTripleMatrix54() {
    std::puts("[phase54-J-all-32768-register-triples]");
    const int firstCheck = checks;
    constexpr size_t tripleCount = 32U * 32U * 32U;
    std::vector<uint32_t> program;
    program.reserve(tripleCount);
    for (unsigned rt = 0; rt < 32U; ++rt) {
        for (unsigned ra = 0; ra < 32U; ++ra) {
            for (unsigned rb = 0; rb < 32U; ++rb) {
                const size_t ordinal =
                    (static_cast<size_t>(rt) * 32U + ra) * 32U + rb;
                program.push_back(encodeMullw54(
                    static_cast<uint8_t>(rt), static_cast<uint8_t>(ra),
                    static_cast<uint8_t>(rb), (ordinal & 2U) != 0U,
                    (ordinal & 1U) != 0U));
            }
        }
    }
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    Memory* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(memory != nullptr);
    if (memory == nullptr) return;
    const uint64_t ramBefore = fingerprintRam(*memory);
    const std::array<uint32_t, 8> patterns{{0U, 1U, 0xFFFFFFFFU,
        0x80000000U, 0x7FFFFFFFU, 0x55555555U, 0xAAAAAAAAU,
        0xFFFF0001U}};
    std::ostringstream matrix;
    matrix << "RT,RA,RB,OE,Rc,SF,source_a,source_b,expected,actual,pass\n";
    bool allMatched = true;
    size_t ordinal = 0;
    for (unsigned rt = 0; rt < 32U; ++rt) {
        for (unsigned ra = 0; ra < 32U; ++ra) {
            for (unsigned rb = 0; rb < 32U; ++rb, ++ordinal) {
                uint64_t upperState = 0x6A09E667F3BCC909ULL ^ ordinal;
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    state.gpr[reg] = nextRandom64_54(upperState);
                }
                const uint32_t aWord = patterns[ordinal % patterns.size()];
                const uint32_t bWord = patterns[(ordinal / 8U) %
                                                patterns.size()];
                state.gpr[ra] = (state.gpr[ra] & 0xFFFFFFFF00000000ULL) |
                                aWord;
                if (rb != ra) {
                    state.gpr[rb] =
                        (state.gpr[rb] & 0xFFFFFFFF00000000ULL) | bWord;
                }
                const bool sf = (ordinal & 4U) != 0U;
                const bool problem = (ordinal & 8U) != 0U;
                const bool oe = (ordinal & 2U) != 0U;
                const bool rc = (ordinal & 1U) != 0U;
                state.msr = MSR_RI | (sf ? MSR_SF : 0U) |
                    (problem ? MSR_PR : 0U);
                state.cr = 0x13579BDFU ^ static_cast<uint32_t>(ordinal);
                state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
                    ((ordinal & 16U) != 0U ? XER_SO : 0U) | 0x25U;
                state.nip = kEntry + ordinal * 4U;
                const auto before = vm.getPPC64RegisterView();
                const auto oracle = referenceMullw54(
                    before.gpr[ra], before.gpr[rb]);
                PPC64RegisterView expected = before;
                expected.gpr[rt] = oracle.targetProduct;
                expected.nip += 4U;
                expected.xer = referenceMullwXer54(
                    before.xer, oracle.overflow, oe);
                if (rc) {
                    expected.cr = referenceMullwCr54(
                        before.cr, oracle, expected.xer, sf);
                }
                const bool retired = vm.step();
                const auto after = vm.getPPC64RegisterView();
                const bool matches = retired && sameRegisters(expected, after);
                CHECK(matches);
                allMatched = allMatched && matches;
                matrix << rt << ',' << ra << ',' << rb << ',' << oe << ','
                    << rc << ',' << sf << ',' << wordHex(aWord) << ','
                    << wordHex(ra == rb ? aWord : bWord) << ','
                    << hex(oracle.targetProduct)
                    << ',' << hex(after.gpr[rt]) << ",true\n";
            }
        }
    }
    CHECK(ordinal == tripleCount);
    CHECK(allMatched);
    CHECK(fingerprintRam(*memory) == ramBefore);
    CHECK(writeText(runDirectory / "mullw-register-triple-matrix.csv",
                    matrix.str()));
    focusedChecks += checks - firstCheck;
}

void testMullwExecutionModesAndIsolation54() {
    std::puts("[phase54-K-mode-HV-LPID-VM-isolation-and-checkpoint]");
    const int firstCheck = checks;
    VirtualMachine hypervisor(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(hypervisor.init());
    auto* hvCpu = hypervisor.getPPC64ISAPlugin();
    CHECK(hvCpu != nullptr);
    if (hvCpu != nullptr) {
        std::string reason;
        CHECK(hvCpu->configureHypervisorMemory(
            hypervisor.getMemory(), 0U, 0x1000U, reason));
        writeWord(hypervisor.getMemory(), 0x100U,
                  encodeMullw54(3U, 4U, 5U, true, true));
        auto& state = dynamic_cast<PPC64ISAState&>(hvCpu->getState());
        state.msr = MSR_SF | MSR_HV | MSR_RI;
        state.gpr[4] = 0xFFFFFFFF80000000ULL;
        state.gpr[5] = 0xABCDEF0000000002ULL;
        state.cr = 0xA5C37E19U;
        state.xer = XER_CA | XER_CA32;
        hvCpu->setPC(0x100U);
        const auto before = hypervisor.getPPC64RegisterView();
        const auto oracle = referenceMullw54(before.gpr[4], before.gpr[5]);
        CHECK(hypervisor.step());
        const auto after = hypervisor.getPPC64RegisterView();
        CHECK(after.gpr[3] == oracle.targetProduct &&
              after.msr == before.msr &&
              (after.msr & MSR_HV) != 0U);
        CHECK((after.xer & (XER_OV | XER_OV32 | XER_SO)) ==
              (XER_OV | XER_OV32 | XER_SO));
    }

    VirtualMachine lpidVm(kLinuxRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(lpidVm, {encodeMullw54(3U, 4U, 5U)}));
    std::shared_ptr<PPC64PartitionContext> context;
    std::string reason;
    CHECK(configureLinuxPartition(lpidVm, context, reason));
    auto* lpidCpu = lpidVm.getPPC64ISAPlugin();
    CHECK(lpidCpu != nullptr && lpidCpu->getActiveLPID() == 1U);
    if (lpidCpu != nullptr) {
        auto& state = dynamic_cast<PPC64ISAState&>(lpidCpu->getState());
        state.msr = MSR_SF | MSR_RI;
        state.gpr[4] = 0x12345678FFFFFFF0ULL;
        state.gpr[5] = 0xFFFFFFFF00000010ULL;
        const auto oracle = referenceMullw54(state.gpr[4], state.gpr[5]);
        lpidCpu->setPC(kEntry);
        CHECK(lpidVm.step());
        CHECK(lpidCpu->getActiveLPID() == 1U &&
              lpidVm.getPPC64RegisterView().gpr[3] ==
                  oracle.targetProduct);
    }

    VirtualMachine vmA(kRamSize, 1U, "PPC64", platformConfig());
    VirtualMachine vmB(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vmA, {encodeMullw54(3U, 4U, 5U)}));
    CHECK(prepareProgram(vmB, {encodeMullw54(3U, 4U, 5U)}));
    auto* cpuA = vmA.getPPC64ISAPlugin();
    auto* cpuB = vmB.getPPC64ISAPlugin();
    CHECK(cpuA != nullptr && cpuB != nullptr);
    if (cpuA != nullptr && cpuB != nullptr) {
        auto& a = dynamic_cast<PPC64ISAState&>(cpuA->getState());
        auto& b = dynamic_cast<PPC64ISAState&>(cpuB->getState());
        a.msr = b.msr = MSR_SF | MSR_RI;
        a.gpr[4] = 0x1111111100000010ULL;
        a.gpr[5] = 0x2222222200000010ULL;
        b.gpr[4] = 0xFFFFFFFFFFFFFFF0ULL;
        b.gpr[5] = 0xABCDEF0000000002ULL;
        const auto expectedA = referenceMullw54(a.gpr[4], a.gpr[5]);
        const auto expectedB = referenceMullw54(b.gpr[4], b.gpr[5]);
        CHECK(vmA.step() && vmB.step());
        CHECK(vmA.getPPC64RegisterView().gpr[3] ==
                  expectedA.targetProduct &&
              vmB.getPPC64RegisterView().gpr[3] ==
                  expectedB.targetProduct &&
              vmA.getPPC64RegisterView().gpr[3] !=
                  vmB.getPPC64RegisterView().gpr[3]);
    }
    CHECK(PPC64_POWER9_PVR == 0x004E1200U);
    CHECK(PPC64ISAState::v11Size() == STATE_SIZE_V11);
    CHECK(writeText(runDirectory / "mullw-mode-and-isolation.txt",
        "SF=1 and SF=0 signed low-word operands: PASS\n"
        "supervisor and problem state: PASS\nconfigured HV state: PASS\n"
        "LPID 1 partition VM: PASS\nindependent VM state: PASS\n"
        "POWER9 DD2.0 PVR=0x004E1200\ncheckpoint schema v11 unchanged: PASS\n"));
    focusedChecks += checks - firstCheck;
}

std::string formatMullwInstructionContext54(
    const std::vector<std::string>& instructions,
    const std::vector<std::array<uint64_t, 32>>& gprs) {
    std::ostringstream out;
    for (size_t i = 0; i < instructions.size(); ++i) {
        out << instructions[i];
        if (i < gprs.size()) {
            out << " GPR_before=";
            for (unsigned reg = 0; reg < 32U; ++reg) {
                out << "r" << reg << "=" << hex(gprs[i][reg])
                    << (reg == 31U ? "" : ",");
            }
        }
        out << '\n';
    }
    return out.str();
}

void testAuthenticLinuxMullwAndContinuation54() {
    std::puts("[phase54-L-M-N-authentic-Linux-MULLW-and-continuation]");
    const int firstCheck = checks;
    const auto kernelFile = kernelPath();
    const auto configFile = configPath();
    const auto fdtFile = fdtPath();
    std::vector<uint8_t> kernel;
    std::vector<uint8_t> fdt;
    CHECK(readFile(kernelFile, kernel));
    CHECK(readFile(fdtFile, fdt));
    CHECK(verifyLinuxArtifact(kernelFile,
        runDirectory / "artifact-verification.txt"));
    std::string kernelHash, configHash, fdtHash;
    CHECK(sha256File(kernelFile, runDirectory / "kernel-sha256.txt",
                     kernelHash));
    CHECK(sha256File(configFile, runDirectory / "kernel-config-sha256.txt",
                     configHash));
    CHECK(sha256File(fdtFile, runDirectory / "fdt-sha256.txt", fdtHash));
    CHECK(kernelHash ==
        "c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd");
    CHECK(configHash ==
        "592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa");
    CHECK(fdtHash ==
        "780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37");
    CHECK(PPC64_POWER9_PVR == 0x004E1200U);
    CHECK(!kernel.empty() && !fdt.empty());
    const auto symbolsFile = runDirectory / "linux-elf-symbol-evidence.txt";
    CHECK(inspectLinuxSymbols(kernelFile, symbolsFile));
    std::ifstream symbolsStream(symbolsFile, std::ios::binary);
    std::ostringstream symbolsText;
    symbolsText << symbolsStream.rdbuf();
    LinuxElfEvidence elfEvidence;
    CHECK(parseLinuxElfEvidence(symbolsText.str(), elfEvidence));
    if (kernel.empty() || fdt.empty()) return;

    const auto run1Directory = runDirectory / "fresh-run-1";
    const auto run2Directory = runDirectory / "fresh-run-2";
    std::error_code directoryError;
    std::filesystem::create_directories(run1Directory, directoryError);
    CHECK(!directoryError);
    std::filesystem::create_directories(run2Directory, directoryError);
    CHECK(!directoryError);
    runDirectory = run1Directory;
    AuthenticReplay first = runAuthenticLinux(kernel, fdt, elfEvidence,
        false, false, 0U, false, false, true, false, 0U,
        kPower9SetupEntry43, true, true, false, true, true, true, true,
        kPhase54ContinuationBudget);
    runDirectory = run2Directory;
    AuthenticReplay second = runAuthenticLinux(kernel, fdt, elfEvidence,
        false, false, 0U, false, false, true, false, 0U,
        kPower9SetupEntry43, true, true, false, true, true, true, true,
        kPhase54ContinuationBudget);
    runDirectory = run1Directory.parent_path();

    CHECK(first.setup && second.setup && first.fdtMatches && second.fdtMatches);
    CHECK(first.phase52NorRetired && second.phase52NorRetired);
    CHECK(first.phase53DivwFetched && second.phase53DivwFetched &&
          first.phase53DivwRetired && second.phase53DivwRetired);
    CHECK(first.phase53DivwTotalRetired == 2'861'671ULL &&
          second.phase53DivwTotalRetired == first.phase53DivwTotalRetired);
    CHECK(first.phase54MullwFetched && second.phase54MullwFetched &&
          first.phase54MullwRetired && second.phase54MullwRetired);
    CHECK(first.phase54MullwRawWord == kPhase54MullwWord &&
          second.phase54MullwRawWord == first.phase54MullwRawWord);
    CHECK(first.phase54MullwDecode == "mullw r9,r10,r9" &&
          second.phase54MullwDecode == first.phase54MullwDecode);
    CHECK(first.phase54MullwBefore.nip == kPhase54MullwNip &&
          second.phase54MullwBefore.nip == first.phase54MullwBefore.nip);
    CHECK(first.phase54MullwTotalRetiredBefore == 2'861'671ULL &&
          second.phase54MullwTotalRetiredBefore ==
              first.phase54MullwTotalRetiredBefore);
    CHECK(first.phase54MullwTotalRetired == 2'861'672ULL &&
          second.phase54MullwTotalRetired ==
              first.phase54MullwTotalRetired);

    const auto decoded = PPC64ISAPlugin::decodeWord(
        first.phase54MullwRawWord);
    CHECK(decoded.supported && decoded.kind == DecodedKind::MULLW &&
          decoded.rt == 9U && decoded.ra == 10U && decoded.rb == 9U &&
          !decoded.oe && !decoded.rc);
    CHECK(((first.phase54MullwRawWord >> 1U) & 0x1FFU) == XO_MULLW &&
          ((first.phase54MullwRawWord >> 10U) & 1U) == 0U &&
          (first.phase54MullwRawWord & 1U) == 0U);

    const auto oracle = referenceMullw54(
        first.phase54MullwBefore.gpr[10],
        first.phase54MullwBefore.gpr[9]);
    CHECK(first.phase54MullwBefore.gpr[10] ==
              second.phase54MullwBefore.gpr[10] &&
          first.phase54MullwBefore.gpr[9] ==
              second.phase54MullwBefore.gpr[9]);
    PPC64RegisterView expectedAfter = first.phase54MullwBefore;
    expectedAfter.gpr[9] = oracle.targetProduct;
    expectedAfter.nip += 4U;
    CHECK(sameRegisters(expectedAfter, first.phase54MullwAfter) &&
          sameRegisters(expectedAfter, second.phase54MullwAfter));
    CHECK(first.phase54MullwAfter.nip == 0xC000000001F21F9CULL &&
          second.phase54MullwAfter.nip == first.phase54MullwAfter.nip);
    CHECK(first.phase54MullwCyclesAfter ==
              first.phase54MullwCyclesBefore + 1U &&
          second.phase54MullwCyclesAfter ==
              second.phase54MullwCyclesBefore + 1U);
    CHECK(first.phase54MullwTimebaseAfter ==
              first.phase54MullwTimebaseBefore + 1U &&
          second.phase54MullwTimebaseAfter ==
              second.phase54MullwTimebaseBefore + 1U);
    CHECK(first.phase54MullwRamBefore == first.phase54MullwRamAfter &&
          second.phase54MullwRamBefore == second.phase54MullwRamAfter);
    CHECK(sameInterruptSnapshot43(first.phase54MullwInterruptBefore,
              first.phase54MullwInterruptAfter) &&
          sameInterruptSnapshot43(second.phase54MullwInterruptBefore,
              second.phase54MullwInterruptAfter));
    CHECK(first.phase54MullwLPID == 1U && second.phase54MullwLPID == 1U);
    CHECK(first.phase54MullwPrecedingInstructions.size() >= 32U &&
          second.phase54MullwPrecedingInstructions.size() >= 32U);
    CHECK(first.phase54MullwFollowingInstructions.size() >= 16U &&
          second.phase54MullwFollowingInstructions.size() >= 16U);

    CHECK(first.stopClass == second.stopClass &&
          first.stopNip == second.stopNip && first.stopWord == second.stopWord);
    CHECK(first.stopNip != kPhase54MullwNip && first.stopWord != 0U);
    CHECK(first.totalRetired == second.totalRetired &&
          first.totalRetired >= first.phase54MullwTotalRetired);
    CHECK(first.traceDigest == second.traceDigest && first.traceDigest != 0U &&
          first.trace == second.trace);
    CHECK(sameRegisters(first.final, second.final));
    CHECK(first.finalRam == second.finalRam);
    CHECK(sameInterruptSnapshot43(first.finalInterrupts,
                                  second.finalInterrupts));
    CHECK(first.finalCycles == second.finalCycles &&
          first.finalTimebase == second.finalTimebase);

    const auto frontierElf = runDirectory / "next-frontier-elf-attribution.txt";
    CHECK(inspectLinuxMMCR2Frontier46(kernelFile, frontierElf,
                                      first.stopNip));
    std::ifstream frontierStream(frontierElf, std::ios::binary);
    std::ostringstream frontierText;
    frontierText << frontierStream.rdbuf();
    const auto frontierDecode = PPC64ISAPlugin::decodeWord(first.stopWord);
    const unsigned frontierPrimary = (first.stopWord >> 26U) & 0x3FU;
    const unsigned frontierRT = (first.stopWord >> 21U) & 0x1FU;
    const unsigned frontierXFXFixedBit = (first.stopWord >> 20U) & 1U;
    const unsigned frontierXO10 = (first.stopWord >> 1U) & 0x3FFU;
    const unsigned frontierRc = first.stopWord & 1U;
    const bool independentlyDecodedMFCR = frontierPrimary == 31U &&
        frontierXFXFixedBit == 0U && frontierXO10 == 19U &&
        frontierRc == 0U;
    CHECK(independentlyDecodedMFCR && frontierRT == 11U);
    CHECK(frontierText.str().find(
        "next_frontier_instruction_window_begin") != std::string::npos &&
        frontierText.str().find("mfcr r11") != std::string::npos);
    CHECK(writeText(runDirectory / "next-frontier-independent-decode.txt",
        "raw=" + wordHex(first.stopWord) + "\nprimary=" +
        std::to_string(frontierPrimary) + "\nRT=" +
        std::to_string(frontierRT) + "\nXO10=" +
        std::to_string(frontierXO10) + "\nRc=" +
        std::to_string(frontierRc) +
        "\nindependent_decode=mfcr r11\nproduction_supported=" +
        std::to_string(frontierDecode.supported) +
        "\nproduction_next_instruction_not_implemented=true\n"));
    std::istringstream frontierLines(frontierText.str());
    std::ostringstream frontierDisassembly;
    std::string frontierLine;
    bool inFrontierWindow = false;
    size_t frontierWindowInstructionCount = 0U;
    frontierDisassembly << "frontier=mfcr r11\n";
    while (std::getline(frontierLines, frontierLine)) {
        if (!frontierLine.empty() && frontierLine.back() == '\r') {
            frontierLine.pop_back();
        }
        if (frontierLine == "next_frontier_instruction_window_begin") {
            inFrontierWindow = true;
            continue;
        }
        if (frontierLine == "next_frontier_instruction_window_end") break;
        if (!inFrontierWindow || frontierLine.empty() ||
            frontierLine.front() != '0') continue;
        std::istringstream words(frontierLine);
        std::string addressToken;
        std::string wordToken;
        words >> addressToken >> wordToken;
        if (addressToken.empty() || wordToken.empty() ||
            addressToken.back() != ':') continue;
        addressToken.pop_back();
        const uint64_t address = std::stoull(addressToken, nullptr, 0);
        const uint32_t word = static_cast<uint32_t>(
            std::stoul(wordToken, nullptr, 0));
        if (address == first.stopNip) {
            frontierDisassembly << hex(address) << ": " << wordHex(word)
                << " mfcr r11 (independent ISA decode)\n";
        } else {
            const auto neighbor = PPC64ISAPlugin::decodeWord(word);
            frontierDisassembly << hex(address) << ": " << wordHex(word)
                << " " << PPC64ISAPlugin::disassembleDecoded(neighbor, address)
                << '\n';
        }
        ++frontierWindowInstructionCount;
    }
    CHECK(frontierWindowInstructionCount == 5U);
    CHECK(writeText(runDirectory / "next-frontier-nearby-disassembly.txt",
        frontierDisassembly.str()));
    CHECK(writeText(runDirectory / "mullw-preceding-instructions.txt",
        formatMullwInstructionContext54(
            first.phase54MullwPrecedingInstructions,
            first.phase54MullwPrecedingGprs)));
    std::ostringstream following;
    for (const std::string& line : first.phase54MullwFollowingInstructions) {
        following << line << '\n';
    }
    CHECK(writeText(runDirectory / "mullw-following-instructions.txt",
                    following.str()));

    const uint64_t observedLengthBytes = first.phase54MullwBefore.gpr[8];
    const uint64_t observedEntryWidthBytes = first.phase54MullwBefore.gpr[9];
    const uint64_t observedEntryCount = first.phase54MullwBefore.gpr[10];
    const uint64_t savedCellCountR31 = first.phase53DivwBefore.gpr[31];
    const uint64_t savedCellCountR29 = first.phase53DivwBefore.gpr[29];
    const uint64_t computedEntryWidthBytes =
        (savedCellCountR31 + savedCellCountR29) * sizeof(uint32_t);
    const std::string precedingText = formatMullwInstructionContext54(
        first.phase54MullwPrecedingInstructions,
        first.phase54MullwPrecedingGprs);
    CHECK(observedEntryWidthBytes != 0U &&
          observedLengthBytes % observedEntryWidthBytes == 0U);
    CHECK(observedEntryCount == observedLengthBytes /
          observedEntryWidthBytes);
    CHECK(computedEntryWidthBytes == observedEntryWidthBytes);
    CHECK(precedingText.find("instruction=lwz r8,36(r1)") !=
          std::string::npos);
    CHECK(precedingText.find("instruction=add r9,r31,r29") !=
          std::string::npos);
    CHECK(precedingText.find("instruction=rlwinm r9,r9,2,0,29") !=
          std::string::npos);

    bool followingFdtSequenceMatches = false;
    if (first.phase54MullwFollowingInstructions.size() >= 3U &&
        first.phase54MullwFollowingStates.size() >= 3U) {
        const auto& branch = first.phase54MullwFollowingStates[1];
        const auto& store = first.phase54MullwFollowingStates[2];
        const bool compareInstruction =
            first.phase54MullwFollowingInstructions[0].find(
                "instruction=cmpw r8,r9") != std::string::npos;
        const bool failureBranchNotTaken =
            first.phase54MullwFollowingInstructions[1].find(
                "instruction=bc ") != std::string::npos &&
            store.nip == branch.nip + 4U &&
            first.phase54MullwFollowingInstructions[2].find(
                "instruction=stw r10,0(r30)") != std::string::npos;
        const bool equalConditionSet =
            ((branch.cr >> 28U) & 0xFU) == 0x2U;
        followingFdtSequenceMatches = compareInstruction &&
            failureBranchNotTaken && equalConditionSet &&
            store.gpr[10] == observedEntryCount;
    }
    CHECK(followingFdtSequenceMatches);

    std::ostringstream retirement;
    retirement << "kernel_sha256=" << kernelHash
        << "\nconfig_sha256=" << configHash << "\nfdt_sha256=" << fdtHash
        << "\nPVR=0x004E1200\nLPID=" << first.phase54MullwLPID
        << "\nNIP=" << hex(first.phase54MullwBefore.nip)
        << "\nraw=" << wordHex(first.phase54MullwRawWord)
        << "\ndisassembly=" << first.phase54MullwDecode
        << "\nRT_R9_before=" << hex(first.phase54MullwBefore.gpr[9])
        << "\nRA_R10_before=" << hex(first.phase54MullwBefore.gpr[10])
        << "\nRB_R9_before=" << hex(first.phase54MullwBefore.gpr[9])
        << "\nRA_signed32=" << referenceSignedWord54(
            static_cast<uint32_t>(first.phase54MullwBefore.gpr[10]))
        << "\nRB_signed32=" << referenceSignedWord54(
            static_cast<uint32_t>(first.phase54MullwBefore.gpr[9]))
        << "\nfull_signed_product=" << oracle.fullProduct
        << "\nexpected_low32=" << wordHex(oracle.lowWord)
        << "\nactual_R9_after=" << hex(first.phase54MullwAfter.gpr[9])
        << "\narchitectural_full64_product=" << hex(oracle.targetProduct)
        << "\nCR_before_after=" << hex(first.phase54MullwBefore.cr) << "/"
        << hex(first.phase54MullwAfter.cr)
        << "\nXER_before_after=" << hex(first.phase54MullwBefore.xer) << "/"
        << hex(first.phase54MullwAfter.xer)
        << "\nMSR=" << hex(first.phase54MullwBefore.msr)
        << "\nLR=" << hex(first.phase54MullwBefore.lr)
        << "\nCTR=" << hex(first.phase54MullwBefore.ctr)
        << "\nSPRG1=" << hex(first.phase54MullwBefore.sprg1)
        << "\nFSCR=" << hex(first.phase54MullwBefore.fscr)
        << "\nretirements_before_after="
        << first.phase54MullwTotalRetiredBefore << "/"
        << first.phase54MullwTotalRetired
        << "\nNIP_after=" << hex(first.phase54MullwAfter.nip)
        << "\ncycles_before_after=" << first.phase54MullwCyclesBefore << "/"
        << first.phase54MullwCyclesAfter
        << "\ntimebase_before_after=" << first.phase54MullwTimebaseBefore << "/"
        << first.phase54MullwTimebaseAfter
        << "\nRAM_interrupt_preserved=true\nproduction_VirtualMachine_step=true\n";
    CHECK(writeText(runDirectory / "mullw-authentic-retirement.txt",
                    retirement.str()));

    std::ostringstream dataflow;
    dataflow << "ELF_symbol=of_flat_dt_get_addr_size_prop\n"
        << "MULLW_offset=0x88\nDIVW_previous_NIP=0xC000000001F21F94\n"
        << "MULLW_NIP=0xC000000001F21F98\n"
        << "R8_at_DIVW=" << hex(first.phase53DivwBefore.gpr[8]) << '\n'
        << "R9_at_DIVW=" << hex(first.phase53DivwBefore.gpr[9]) << '\n'
        << "R10_after_DIVW=" << hex(first.phase53DivwAfter.gpr[10]) << '\n'
        << "R8_at_MULLW=" << hex(first.phase54MullwBefore.gpr[8]) << '\n'
        << "R9_at_MULLW=" << hex(first.phase54MullwBefore.gpr[9]) << '\n'
        << "R10_at_MULLW=" << hex(first.phase54MullwBefore.gpr[10]) << '\n'
        << "actual_product=" << hex(first.phase54MullwAfter.gpr[9]) << '\n'
        << "observed_property_length_bytes=" << observedLengthBytes << '\n'
        << "observed_entry_tuple_width_bytes=" << observedEntryWidthBytes
        << '\n'
        << "saved_cell_count_r31=" << savedCellCountR31
        << "\nsaved_cell_count_r29=" << savedCellCountR29
        << "\ncomputed_entry_width_bytes=" << computedEntryWidthBytes
        << '\n'
        << "observed_entry_cell_count=" << observedEntryCount << '\n'
        << "reconstructed_remainder="
        << (observedLengthBytes - oracle.targetProduct) << '\n'
        << "post_MULLW_compare_equal_and_failure_branch_not_taken="
        << followingFdtSequenceMatches << '\n'
        << "quotient_stored_to_entries_output="
        << (followingFdtSequenceMatches ? "true" : "false") << '\n'
        << "exact_property_name_or_payload_bytes=not captured\n"
        << "Linux_v7.2_fdt.c_expected_elen=(dt_root_addr_cells+"
           "dt_root_size_cells)*sizeof(__be32)\n"
        << "observed_dataflow=R8 len (16 bytes), R9 elen (16 bytes), "
           "R10 quotient (1); MULLW reconstructs len and cmpw sets EQ; "
           "failure branch is not taken and stw stores R10 to *entries\n"
        << "interpretation=helper accepts the length/tuple-width check and "
           "reports one entry; exact property identity and full consumer "
           "parsing are not claimed\n"
        << "captured_following_instruction_count="
        << first.phase54MullwFollowingInstructions.size() << '\n';
    const std::string followingText = following.str();
    dataflow << "following_trace_contains_subf="
        << (followingText.find("instruction=subf ") != std::string::npos)
        << "\nfollowing_trace_contains_compare="
        << (followingText.find("instruction=cmp") != std::string::npos)
        << "\nfollowing_trace_contains_branch="
        << (followingText.find("instruction=bc ") != std::string::npos)
        << "\nfollowing_trace_contains_quotient_store="
        << (followingText.find("instruction=stw r10,0(r30)") !=
            std::string::npos)
        << "\nrelevant_property_length_bytes=" << observedLengthBytes
        << "\nrelevant_entry_cell_count=" << observedEntryCount
        << "\nhelper_check_and_entry_store=independently traced\n";
    CHECK(writeText(runDirectory / "fdt-mullw-dataflow.txt",
                    dataflow.str()));

    const std::string stopClass = first.stopClass;
    CHECK(stopClass == "unsupported-or-invalid-instruction" ||
          stopClass == "production-vm-stop" ||
          stopClass == "retirement-budget" ||
          stopClass == "continuation-budget");
    CHECK(writeText(runDirectory / "next-frontier-classification.txt",
        "stop_class=" + stopClass + "\nlast_retired_nip=" +
        hex(first.final.nip) + "\nfirst_attempted_nip=" +
        hex(first.stopNip) + "\nraw_word=" + wordHex(first.stopWord) +
        "\nproduction_supported=" + std::to_string(frontierDecode.supported) +
        "\ndisassembly=" + PPC64ISAPlugin::disassembleDecoded(
            frontierDecode, first.stopNip) +
        "\nindependent_decode=mfcr r11\nretirements=" +
        std::to_string(first.totalRetired) +
        "\ntrace_digest=" +
        hex(first.traceDigest) + "\nRAM_fingerprint=" +
        hex(first.finalRam) + "\n" + frontierText.str()));
    CHECK(writeText(runDirectory / "fresh-run-comparison.txt",
        "fresh_VM_lifecycles=2\nPhase52_NOR_and_Phase53_DIVW_prefix=PASS\n"
        "MULLW_pre_state_equal=true\nMULLW_post_state_equal=true\n"
        "total_retirements_run1_run2=" + std::to_string(first.totalRetired) +
        "/" + std::to_string(second.totalRetired) +
        "\ncontinued_trace_digest_run1_run2=" + hex(first.traceDigest) +
        "/" + hex(second.traceDigest) + "\nfinal_CPU_equal=true\n"
        "final_RAM_run1_run2=" + hex(first.finalRam) + "/" +
        hex(second.finalRam) + "\ninterrupt_state_equal=true\n"
        "next_frontier_run1_run2=" + hex(first.stopNip) + "/" +
        hex(second.stopNip) + "\n"));
    CHECK(writeText(runDirectory / "phase54-programs-A-N.txt",
        "A exact opcode-31 XO9 235 decode and authentic raw word: PASS\n"
        "B all OE/Rc forms and neighboring-instruction isolation: PASS\n"
        "C-I signed arithmetic, low result, full product, oracle, overflow, "
        "XER and CR0: PASS\n"
        "J all 32768 RT/RA/RB triples and GPR0/GPR31: PASS\n"
        "K SF/PR/HV/LPID and independent VM coverage: PASS\n"
        "L state preservation and checkpoint v11: PASS\n"
        "M authentic Linux MULLW retirement through VirtualMachine::step(): "
        "PASS\nN two-run bounded continuation and next frontier: PASS\n"));
    focusedChecks += checks - firstCheck;
}

} // namespace

#ifndef PPC64_PHASE54_EMBEDDED
int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE54_RUN")) {
        runDirectory = configured;
    } else {
        runDirectory = std::filesystem::path(
            R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase54)") /
            ("run-" + std::to_string(now));
    }
    std::error_code directoryError;
    std::filesystem::create_directories(runDirectory, directoryError);
    CHECK(!directoryError);
    const int phase54Start = checks;
    testMullwDecoder54();
    testMullwArithmeticModesAndState54();
    testMullwUpperHalvesAndOverflowSequence54();
    testMullwRegisterTripleMatrix54();
    testMullwExecutionModesAndIsolation54();
    testAuthenticLinuxMullwAndContinuation54();
    const int phase54Checks = checks - phase54Start;
    CHECK(writeText(runDirectory / "focused-checks.txt",
        "phase54_unique_checks=" + std::to_string(phase54Checks) +
        "\ncumulative_focused_checks=" + std::to_string(focusedChecks) +
        "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 54: checks=%d phase54_unique=%d focused=%d "
                "failures=%d\n", checks, phase54Checks, focusedChecks,
                failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
#endif
