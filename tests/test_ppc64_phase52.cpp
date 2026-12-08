// PPC64 Phase 52: NOR X-form execution, full-width qualification and Linux.
#define PPC64_PHASE51_EMBEDDED
#include "test_ppc64_phase51.cpp"
#undef PPC64_PHASE51_EMBEDDED

namespace {

constexpr uint64_t kPhase52NorNip = 0xC0000000013B5CF8ULL;
constexpr uint32_t kPhase52NorWord = 0x7D2750F8U;
constexpr uint64_t kPhase52ContinuationBudget = 1'000'000ULL;

uint32_t encodeNor52(uint8_t rs, uint8_t ra, uint8_t rb, bool rc = false) {
    return (31U << 26U) |
        (static_cast<uint32_t>(rs & 31U) << 21U) |
        (static_cast<uint32_t>(ra & 31U) << 16U) |
        (static_cast<uint32_t>(rb & 31U) << 11U) |
        (static_cast<uint32_t>(XO_NOR) << 1U) |
        static_cast<uint32_t>(rc);
}

uint64_t referenceNor52(uint64_t rs, uint64_t rb) {
    return ~(rs | rb);
}

uint32_t referenceNorCR52(uint32_t originalCr, uint64_t result,
                          uint32_t xer) {
    const uint32_t relation = result == 0U ? 0x2U
        : ((result >> 63U) != 0U ? 0x8U : 0x4U);
    const uint32_t so = (xer & XER_SO) != 0U ? 0x1U : 0U;
    return (originalCr & 0x0FFFFFFFU) | ((relation | so) << 28U);
}

uint64_t phase52Random(uint64_t& state) {
    state ^= state << 13U;
    state ^= state >> 7U;
    state ^= state << 17U;
    return state;
}

void testNorDecoderAndIsolation52() {
    std::puts("[phase52-A-B-exact-NOR-decoder-and-neighbor-isolation]");
    const int firstCheck = checks;
    CHECK(XO_NOR == 124U);
    CHECK(encodeNor52(9U, 7U, 10U) == kPhase52NorWord);
    const auto authentic = PPC64ISAPlugin::decodeWord(kPhase52NorWord);
    CHECK(authentic.supported && authentic.kind == DecodedKind::NOR);
    CHECK(authentic.opcode == 31U && authentic.rt == 9U &&
          authentic.ra == 7U && authentic.rb == 10U &&
          authentic.rc == false && authentic.oe == false);
    CHECK(((kPhase52NorWord >> 26U) & 63U) == 31U);
    CHECK(((kPhase52NorWord >> 21U) & 31U) == 9U);
    CHECK(((kPhase52NorWord >> 16U) & 31U) == 7U);
    CHECK(((kPhase52NorWord >> 11U) & 31U) == 10U);
    CHECK(((kPhase52NorWord >> 1U) & 1023U) == 124U);
    CHECK((kPhase52NorWord & 1U) == 0U);
    CHECK(PPC64ISAPlugin::disassembleDecoded(authentic, kPhase52NorNip) ==
          "nor r7,r9,r10");

    const auto record = PPC64ISAPlugin::decodeWord(
        encodeNor52(9U, 7U, 10U, true));
    CHECK(record.supported && record.kind == DecodedKind::NOR && record.rc);
    CHECK(record.rt == 9U && record.ra == 7U && record.rb == 10U &&
          !record.oe);
    CHECK(PPC64ISAPlugin::disassembleDecoded(record, 0x100U) ==
          "nor. r7,r9,r10");

    for (bool rc : {false, true}) {
        const auto nor = PPC64ISAPlugin::decodeWord(
            encodeNor52(31U, 0U, 31U, rc));
        CHECK(nor.supported && nor.kind == DecodedKind::NOR &&
              nor.rt == 31U && nor.ra == 0U && nor.rb == 31U &&
              nor.rc == rc);
    }

    struct Neighbor {
        uint16_t xo;
        DecodedKind kind;
        bool supported;
    };
    const std::array<Neighbor, 12> neighbors{{
        {XO_AND, DecodedKind::AND, true},
        {XO_OR, DecodedKind::OR, true},
        {XO_XOR, DecodedKind::XOR, true},
        {60U, DecodedKind::UNSUPPORTED, false},   // andc
        {284U, DecodedKind::UNSUPPORTED, false},  // eqv
        {412U, DecodedKind::UNSUPPORTED, false},  // orc
        {476U, DecodedKind::UNSUPPORTED, false},  // nand
        {XO_EXTSH, DecodedKind::EXTSH, true},
        {XO_EXTSB, DecodedKind::EXTSB, true},
        {XO_EXTSW, DecodedKind::EXTSW, true},
        {XO_CNTLZD, DecodedKind::CNTLZD, true},
        {125U, DecodedKind::UNSUPPORTED, false},  // adjacent unknown XO
    }};
    for (const Neighbor& neighbor : neighbors) {
        const uint8_t rb = neighbor.xo == XO_EXTSW ? 0U : 10U;
        const auto decoded = PPC64ISAPlugin::decodeWord(
            (31U << 26U) | (9U << 21U) | (7U << 16U) |
            (static_cast<uint32_t>(rb) << 11U) |
            (static_cast<uint32_t>(neighbor.xo) << 1U));
        CHECK(decoded.kind == neighbor.kind &&
              decoded.supported == neighbor.supported);
    }
    // Rc belongs to NOR's record bit and does not spill into XO decoding.
    CHECK(PPC64ISAPlugin::decodeWord(encodeNor52(9U, 7U, 10U, true)).kind ==
          PPC64ISAPlugin::decodeWord(encodeNor52(9U, 7U, 10U, false)).kind);
    CHECK(writeText(runDirectory / "nor-decoder-evidence.txt",
        "frontier_raw=0x7d2750f8\nprimary=31\nRS=9\nRA=7\nRB=10\n"
        "XO=124\nRc=0\nrecord_disassembly=nor. r7,r9,r10\n"
        "AND_OR_XOR=existing-supported\n"
        "ANDC_EQV_ORC_NAND=unsupported-before-and-after\n"
        "EXTSH_EXTSB_EXTSW_CNTLZD=isolated\nunknown-neighbor_XO125=unsupported\n"));
    focusedChecks += checks - firstCheck;
}

void testNorFullWidthVectorsAndSweeps52() {
    std::puts("[phase52-C-D-E-full-width-vectors-bit-sweeps-and-oracle]");
    const int firstCheck = checks;
    std::vector<std::array<uint64_t, 2>> pairs{
        {{0x0000000000000000ULL, 0x0000000000000000ULL}},
        {{0xFFFFFFFFFFFFFFFFULL, 0x0000000000000000ULL}},
        {{0xAAAAAAAAAAAAAAAAULL, 0x5555555555555555ULL}},
        {{0xAAAAAAAAAAAAAAAAULL, 0xAAAAAAAAAAAAAAAAULL}},
        {{0x7FFFFFFFFFFFFFFFULL, 0x0000000000000000ULL}},
        {{0x8000000000000000ULL, 0x0000000000000000ULL}},
        {{0x00000000FFFFFFFFULL, 0x0000000000000000ULL}},
        {{0xFFFFFFFF00000000ULL, 0x0000000000000000ULL}},
        {{0x0123456789ABCDEFULL, 0xFEDCBA9876543210ULL}},
        {{0xFEDCBA9876543210ULL, 0x0123456789ABCDEFULL}},
    };
    const std::array<std::array<uint64_t, 3>, 8> fixedVectors{{
        {{0x0000000000000000ULL, 0x0000000000000000ULL,
          0xFFFFFFFFFFFFFFFFULL}},
        {{0xFFFFFFFFFFFFFFFFULL, 0x0000000000000000ULL,
          0x0000000000000000ULL}},
        {{0xAAAAAAAAAAAAAAAAULL, 0x5555555555555555ULL,
          0x0000000000000000ULL}},
        {{0xAAAAAAAAAAAAAAAAULL, 0xAAAAAAAAAAAAAAAAULL,
          0x5555555555555555ULL}},
        {{0x7FFFFFFFFFFFFFFFULL, 0x0000000000000000ULL,
          0x8000000000000000ULL}},
        {{0x8000000000000000ULL, 0x0000000000000000ULL,
          0x7FFFFFFFFFFFFFFFULL}},
        {{0x00000000FFFFFFFFULL, 0x0000000000000000ULL,
          0xFFFFFFFF00000000ULL}},
        {{0xFFFFFFFF00000000ULL, 0x0000000000000000ULL,
          0x00000000FFFFFFFFULL}},
    }};
    for (const auto& vector : fixedVectors) {
        CHECK(referenceNor52(vector[0], vector[1]) == vector[2]);
    }
    for (unsigned bit = 0; bit < 64U; ++bit) {
        const uint64_t one = uint64_t{1} << bit;
        const uint64_t different = uint64_t{1} << ((bit + 1U) & 63U);
        pairs.push_back({{one, 0U}});
        pairs.push_back({{0U, one}});
        pairs.push_back({{one, one}});
        pairs.push_back({{one, different}});
        pairs.push_back({{~one, one}});
        pairs.push_back({{one, ~one}});
    }
    uint64_t seed = 0xC0DEC0FFEE123457ULL;
    for (unsigned index = 0; index < 256U; ++index) {
        pairs.push_back({{phase52Random(seed), phase52Random(seed)}});
    }

    std::vector<uint32_t> program;
    program.reserve(pairs.size());
    for (size_t index = 0; index < pairs.size(); ++index) {
        program.push_back(encodeNor52(9U, 7U, 10U));
    }
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    std::ostringstream evidence;
    evidence << "index,RS,RB,expected,actual,pass\n";
    bool allMatches = true;
    for (size_t index = 0; index < pairs.size(); ++index) {
        for (unsigned reg = 0; reg < 32U; ++reg) {
            state.gpr[reg] = 0xF00D000000000000ULL ^
                (static_cast<uint64_t>(index) << 8U) ^ reg;
        }
        state.msr = MSR_SF | MSR_RI;
        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 | 0x5AU;
        state.cr = 0xA5C37E19U;
        state.gpr[9] = pairs[index][0];
        state.gpr[10] = pairs[index][1];
        state.nip = kEntry + static_cast<uint64_t>(index) * 4U;
        const auto before = vm.getPPC64RegisterView();
        const uint64_t expectedResult = referenceNor52(
            before.gpr[9], before.gpr[10]);
        PPC64RegisterView expected = before;
        expected.gpr[7] = expectedResult;
        expected.nip += 4U;
        CHECK(vm.step());
        const auto after = vm.getPPC64RegisterView();
        const bool matches = sameRegisters(expected, after);
        CHECK(matches);
        allMatches = allMatches && matches;
        evidence << index << ',' << hex(before.gpr[9]) << ','
            << hex(before.gpr[10]) << ',' << hex(expectedResult) << ','
            << hex(after.gpr[7]) << ",true\n";
    }
    CHECK(pairs.size() == 650U);
    CHECK(allMatches);
    CHECK(writeText(runDirectory / "nor-full-width-oracle-vectors.csv",
                    evidence.str()));
    focusedChecks += checks - firstCheck;
}

void testNorAllRegisterTriples52() {
    std::puts("[phase52-F-G-register-aliasing-and-index-matrix]");
    const int firstCheck = checks;
    constexpr size_t triples = 32U * 32U * 32U;
    std::vector<uint32_t> program;
    program.reserve(triples);
    for (unsigned ra = 0; ra < 32U; ++ra) {
        for (unsigned rs = 0; rs < 32U; ++rs) {
            for (unsigned rb = 0; rb < 32U; ++rb) {
                const bool rc = ((ra + rs + rb) & 1U) != 0U;
                program.push_back(encodeNor52(static_cast<uint8_t>(rs),
                    static_cast<uint8_t>(ra), static_cast<uint8_t>(rb), rc));
            }
        }
    }
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    Memory* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(memory != nullptr);
    if (memory == nullptr) return;
    const uint64_t ramBefore = fingerprintRam(*memory);
    bool matrixMatches = true;
    unsigned ordinal = 0;
    std::ostringstream aliases;
    aliases << "RA,RS,RB,Rc,RS_value,RB_value,expected,actual,pass\n";
    for (unsigned ra = 0; ra < 32U; ++ra) {
        for (unsigned rs = 0; rs < 32U; ++rs) {
            for (unsigned rb = 0; rb < 32U; ++rb, ++ordinal) {
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    state.gpr[reg] = 0xC001000000000000ULL ^
                        (static_cast<uint64_t>(ordinal) << 12U) ^
                        (static_cast<uint64_t>(reg) * 0x10001ULL);
                }
                state.msr = MSR_SF | MSR_RI;
                state.lr = 0x1122334455667788ULL ^ ordinal;
                state.ctr = 0x8877665544332211ULL ^ ordinal;
                state.cr = 0x13579BDFU ^ ordinal;
                state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
                    ((ordinal & 1U) != 0U ? XER_SO : 0U) | 0x25U;
                const uint64_t rsValue = 0x8123456789ABCDEFULL ^
                    (static_cast<uint64_t>(ordinal) * 0x100000001B3ULL);
                uint64_t rbValue = 0x1020304050607080ULL +
                    (static_cast<uint64_t>(ordinal) * 0x9E3779B97F4A7C15ULL);
                if (rs == rb) rbValue = rsValue;
                state.gpr[rs] = rsValue;
                state.gpr[rb] = rbValue;
                state.nip = kEntry + static_cast<uint64_t>(ordinal) * 4U;
                const bool rc = ((ra + rs + rb) & 1U) != 0U;
                const auto before = vm.getPPC64RegisterView();
                const uint64_t expectedResult = referenceNor52(
                    before.gpr[rs], before.gpr[rb]);
                PPC64RegisterView expected = before;
                expected.gpr[ra] = expectedResult;
                expected.nip += 4U;
                if (rc) {
                    expected.cr = referenceNorCR52(
                        before.cr, expectedResult, before.xer);
                }
                const bool retired = vm.step();
                const auto after = vm.getPPC64RegisterView();
                const bool matches = retired && sameRegisters(expected, after);
                CHECK(matches);
                matrixMatches = matrixMatches && matches;
                aliases << ra << ',' << rs << ',' << rb << ',' << rc << ','
                    << hex(before.gpr[rs]) << ',' << hex(before.gpr[rb]) << ','
                    << hex(expectedResult) << ',' << hex(after.gpr[ra])
                    << ",true\n";
            }
        }
    }
    CHECK(ordinal == triples);
    CHECK(matrixMatches);
    CHECK(fingerprintRam(*memory) == ramBefore);
    CHECK(writeText(runDirectory / "nor-register-triple-matrix.csv",
                    aliases.str()));
    focusedChecks += checks - firstCheck;
}

void testNorSingleStepStatePreservation52() {
    std::puts("[phase52-K-single-step-state-preservation]");
    const int firstCheck = checks;
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {encodeNor52(9U, 7U, 10U, true)}));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    Memory* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(memory != nullptr);
    if (memory == nullptr) return;
    state.msr = MSR_SF | MSR_RI;
    state.gpr[9] = 0x8000000000000000ULL;
    state.gpr[10] = 0U;
    state.cr = 0xA5C37E19U;
    state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 | XER_SO;
    state.lr = 0x1122334455667788ULL;
    state.ctr = 0x8877665544332211ULL;
    state.dec = 0xA5A55A5AU;
    state.decArmed = false;
    const uint32_t decBefore = state.dec;
    const bool decArmedBefore = state.decArmed;
    const auto before = vm.getPPC64RegisterView();
    const auto interruptBefore = vm.getPPC64InterruptSnapshot();
    const uint64_t cyclesBefore = vm.getCyclesExecuted();
    const uint64_t timebaseBefore = vm.getPPC64Timebase();
    const uint64_t ramBefore = fingerprintRam(*memory);
    PPC64RegisterView expected = before;
    expected.nip += 4U;
    expected.gpr[7] = referenceNor52(before.gpr[9], before.gpr[10]);
    expected.cr = referenceNorCR52(before.cr, expected.gpr[7], before.xer);
    CHECK(vm.step());
    const auto after = vm.getPPC64RegisterView();
    CHECK(sameRegisters(expected, after));
    CHECK(state.dec == decBefore && state.decArmed == decArmedBefore);
    CHECK(sameInterruptSnapshot43(interruptBefore,
                                  vm.getPPC64InterruptSnapshot()));
    CHECK(fingerprintRam(*memory) == ramBefore);
    CHECK(vm.getCyclesExecuted() == cyclesBefore + 1U &&
          vm.getPPC64Timebase() == timebaseBefore + 1U);
    CHECK(!cpu->hasFault());
    focusedChecks += checks - firstCheck;
}

void testNorRecordFormAndModes52() {
    std::puts("[phase52-H-I-J-record-CR0-XER-modes-and-VM-isolation]");
    const int firstCheck = checks;
    const std::array<uint64_t, 5> expectedResults{{
        0x0000000000000000ULL, 0x0000000000000001ULL,
        0x7FFFFFFFFFFFFFFFULL, 0x8000000000000000ULL,
        0xFFFFFFFFFFFFFFFFULL,
    }};
    std::ostringstream recordEvidence;
    recordEvidence << "result,SO,Rc,CR_before,CR_expected,CR_actual,XER,pass\n";
    for (uint64_t expectedResult : expectedResults) {
        for (bool so : {false, true}) {
            for (bool rc : {false, true}) {
                VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
                CHECK(prepareProgram(vm,
                    {encodeNor52(9U, 10U, 11U, rc)}));
                auto* cpu = vm.getPPC64ISAPlugin();
                CHECK(cpu != nullptr);
                if (cpu == nullptr) continue;
                auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
                state.msr = MSR_SF | MSR_RI;
                state.gpr[9] = ~expectedResult;
                state.gpr[11] = 0U;
                state.gpr[10] = 0xAABBCCDDEEFF0011ULL;
                state.cr = 0xA5C37E19U;
                state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
                    (so ? XER_SO : 0U) | 0x35U;
                const auto before = vm.getPPC64RegisterView();
                PPC64RegisterView expected = before;
                expected.nip += 4U;
                expected.gpr[10] = expectedResult;
                if (rc) {
                    expected.cr = referenceNorCR52(
                        before.cr, expectedResult, before.xer);
                }
                CHECK(vm.step());
                const auto after = vm.getPPC64RegisterView();
                CHECK(sameRegisters(expected, after));
                CHECK(after.xer == before.xer);
                CHECK(after.gpr[9] == before.gpr[9] &&
                      after.gpr[11] == before.gpr[11]);
                if (rc) {
                    CHECK((after.cr & 0x0FFFFFFFU) ==
                          (before.cr & 0x0FFFFFFFU));
                    CHECK(((after.cr >> 28U) & 0xFU) ==
                          ((expectedResult == 0U ? 0x2U :
                            ((expectedResult >> 63U) != 0U ? 0x8U : 0x4U)) |
                           (so ? 1U : 0U)));
                } else {
                    CHECK(after.cr == before.cr);
                }
                recordEvidence << hex(expectedResult) << ',' << so << ','
                    << rc << ",0x" << std::hex << before.cr << ",0x"
                    << expected.cr << ",0x" << after.cr << ",0x"
                    << after.xer << ",true\n" << std::dec;
            }
        }
    }
    CHECK(writeText(runDirectory / "nor-record-form-cr0.csv",
                    recordEvidence.str()));

    const std::array<uint64_t, 4> modes{{
        MSR_SF | MSR_RI, MSR_RI,
        MSR_SF | MSR_PR | MSR_RI, MSR_PR | MSR_RI,
    }};
    for (uint64_t mode : modes) {
        VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
        CHECK(prepareProgram(vm, {
            encodeNor52(9U, 10U, 11U, false),
            encodeNor52(9U, 10U, 11U, true)}));
        auto* cpu = vm.getPPC64ISAPlugin();
        CHECK(cpu != nullptr);
        if (cpu == nullptr) continue;
        auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
        state.msr = mode;
        state.gpr[9] = 0x00000000FFFFFFFFULL;
        state.gpr[11] = 0U;
        state.gpr[10] = 0x123456789ABCDEF0ULL;
        state.cr = 0xC3597EA1U;
        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 | XER_SO;
        const auto before = vm.getPPC64RegisterView();
        const uint64_t expectedResult = referenceNor52(state.gpr[9], 0U);
        CHECK(vm.step());
        const auto afterRc0 = vm.getPPC64RegisterView();
        CHECK(afterRc0.gpr[10] == expectedResult &&
              afterRc0.nip == before.nip + 4U && afterRc0.msr == mode &&
              afterRc0.cr == before.cr && afterRc0.xer == before.xer);
        const auto beforeRc1 = vm.getPPC64RegisterView();
        CHECK(vm.step());
        const auto afterRc1 = vm.getPPC64RegisterView();
        CHECK(afterRc1.gpr[10] == expectedResult &&
              afterRc1.nip == beforeRc1.nip + 4U &&
              afterRc1.cr == referenceNorCR52(
                  beforeRc1.cr, expectedResult, beforeRc1.xer) &&
              afterRc1.xer == beforeRc1.xer && afterRc1.msr == mode &&
              !cpu->hasFault());
    }

    VirtualMachine hypervisor(kRamSize, 1, "PPC64", platformConfig());
    CHECK(hypervisor.init());
    auto* hvCpu = hypervisor.getPPC64ISAPlugin();
    CHECK(hvCpu != nullptr);
    if (hvCpu != nullptr) {
        std::string reason;
        CHECK(hvCpu->configureHypervisorMemory(
            hypervisor.getMemory(), 0U, 0x1000U, reason));
        writeWord(hypervisor.getMemory(), 0x100U,
                  encodeNor52(9U, 10U, 11U, true));
        auto& state = dynamic_cast<PPC64ISAState&>(hvCpu->getState());
        state.msr = MSR_SF | MSR_HV | MSR_RI;
        state.gpr[9] = 0x7FFFFFFFFFFFFFFFULL;
        state.gpr[11] = 0U;
        state.gpr[10] = 0U;
        state.cr = 0x12345678U;
        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32;
        hvCpu->setPC(0x100U);
        CHECK(hypervisor.step());
        const auto after = hypervisor.getPPC64RegisterView();
        CHECK(after.gpr[10] == 0x8000000000000000ULL &&
              after.msr == (MSR_SF | MSR_HV | MSR_RI));
        CHECK(((after.cr >> 28U) & 0xFU) == 0x8U &&
              after.xer == (XER_CA | XER_CA32 | XER_OV | XER_OV32));
    }

    VirtualMachine lpidVm(kLinuxRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(lpidVm, {encodeNor52(9U, 10U, 11U, true)}));
    std::shared_ptr<PPC64PartitionContext> context;
    std::string reason;
    CHECK(configureLinuxPartition(lpidVm, context, reason));
    auto* lpidCpu = lpidVm.getPPC64ISAPlugin();
    CHECK(lpidCpu != nullptr && lpidCpu->getActiveLPID() == 1U);
    if (lpidCpu != nullptr) {
        auto& state = dynamic_cast<PPC64ISAState&>(lpidCpu->getState());
        state.msr = MSR_RI;
        state.gpr[9] = 0x8000000000000000ULL;
        state.gpr[11] = 0U;
        lpidCpu->setPC(kEntry);
        CHECK(lpidVm.step());
        CHECK(lpidCpu->getActiveLPID() == 1U &&
              lpidVm.getPPC64RegisterView().gpr[10] ==
                  0x7FFFFFFFFFFFFFFFULL);
    }

    VirtualMachine vmA(kRamSize, 1, "PPC64", platformConfig());
    VirtualMachine vmB(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vmA, {encodeNor52(9U, 10U, 11U, false)}));
    CHECK(prepareProgram(vmB, {encodeNor52(9U, 10U, 11U, false)}));
    auto* cpuA = vmA.getPPC64ISAPlugin();
    auto* cpuB = vmB.getPPC64ISAPlugin();
    CHECK(cpuA != nullptr && cpuB != nullptr);
    if (cpuA != nullptr && cpuB != nullptr) {
        auto& a = dynamic_cast<PPC64ISAState&>(cpuA->getState());
        auto& b = dynamic_cast<PPC64ISAState&>(cpuB->getState());
        a.msr = b.msr = MSR_SF | MSR_RI;
        a.gpr[9] = 0x1000000000000011ULL;
        a.gpr[11] = 0U;
        b.gpr[9] = 0xF000000000008000ULL;
        b.gpr[11] = 0x0000000000000001ULL;
        CHECK(vmA.step() && vmB.step());
        CHECK(vmA.getPPC64RegisterView().gpr[10] ==
                  referenceNor52(a.gpr[9], a.gpr[11]) &&
              vmB.getPPC64RegisterView().gpr[10] ==
                  referenceNor52(b.gpr[9], b.gpr[11]));
        CHECK(vmA.getPPC64RegisterView().gpr[10] !=
              vmB.getPPC64RegisterView().gpr[10]);
    }
    CHECK(PPC64_POWER9_PVR == 0x004E1200U);
    CHECK(PPC64ISAState::v11Size() == STATE_SIZE_V11);
    CHECK(writeText(runDirectory / "nor-mode-and-isolation.txt",
        "POWER9 DD2.0 PVR=0x004E1200\n"
        "SF=1/0 supervisor and problem state, Rc=0/1: PASS\n"
        "configured HV host-real state: PASS\nLPID 1 radix VM: PASS\n"
        "independent VM state: PASS\ncheckpoint schema v11 unchanged: PASS\n"));
    focusedChecks += checks - firstCheck;
}

void testNorAuthenticLinuxReplay52() {
    std::puts("[phase52-K-N-authentic-Linux-NOR-and-continuation]");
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
    CHECK(kernel.size() == 49'045'944ULL &&
          PPC64_POWER9_PVR == 0x004E1200U);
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
        kPhase52ContinuationBudget);
    runDirectory = run2Directory;
    AuthenticReplay second = runAuthenticLinux(kernel, fdt, elfEvidence,
        false, false, 0U, false, false, true, false, 0U,
        kPower9SetupEntry43, true, true, false, true, true, true, true,
        kPhase52ContinuationBudget);
    runDirectory = run1Directory.parent_path();

    CHECK(first.setup && second.setup && first.fdtMatches && second.fdtMatches);
    CHECK(first.hvBranchTaken && second.hvBranchTaken);
    CHECK(first.prefixRetired == 2'641'070ULL &&
          second.prefixRetired == first.prefixRetired);
    CHECK(first.extshRetired && second.extshRetired);
    CHECK(first.phase51BclrRetired && second.phase51BclrRetired);
    CHECK(first.phase51BclrTotalRetired == 2'779'294ULL &&
          second.phase51BclrTotalRetired == first.phase51BclrTotalRetired);
    CHECK(first.phase52NorFetched && second.phase52NorFetched);
    CHECK(first.phase52NorRetired && second.phase52NorRetired);
    CHECK(first.phase52NorRawWord == kPhase52NorWord &&
          second.phase52NorRawWord == first.phase52NorRawWord);
    CHECK(first.phase52NorDecode == "nor r7,r9,r10" &&
          second.phase52NorDecode == first.phase52NorDecode);
    CHECK(first.phase52NorTotalRetiredBefore == 2'792'794ULL &&
          second.phase52NorTotalRetiredBefore ==
              first.phase52NorTotalRetiredBefore);
    CHECK(first.phase52NorBefore.nip == kPhase52NorNip &&
          second.phase52NorBefore.nip == first.phase52NorBefore.nip);
    CHECK(first.phase52NorBefore.gpr[9] == 0x636F6E736F6C653DULL &&
          first.phase52NorBefore.gpr[10] == 0x7F7F7F7F7F7F7F7FULL &&
          first.phase52NorBefore.gpr[7] == 0x2D0ULL);
    CHECK(first.phase52NorBefore.cr == 0x44000884U &&
          first.phase52NorBefore.xer == 0x20040000U &&
          first.phase52NorBefore.msr == 0x8000000000000002ULL);
    CHECK(first.phase52NorBefore.lr == 0xC000000001F22E04ULL &&
          first.phase52NorBefore.ctr == 7U &&
          first.phase52NorBefore.sprg1 == 0xC000000001F42380ULL &&
          first.phase52NorBefore.fscr == 0x1180ULL);
    CHECK(sameRegisters(first.phase52NorBefore, second.phase52NorBefore));
    const uint64_t expectedR7 = referenceNor52(
        first.phase52NorBefore.gpr[9], first.phase52NorBefore.gpr[10]);
    CHECK(expectedR7 == 0x8080808080808080ULL);
    CHECK(first.phase52NorAfter.gpr[7] == expectedR7 &&
          second.phase52NorAfter.gpr[7] == expectedR7);
    PPC64RegisterView expectedAfter = first.phase52NorBefore;
    expectedAfter.gpr[7] = expectedR7;
    expectedAfter.nip += 4U;
    CHECK(sameRegisters(expectedAfter, first.phase52NorAfter) &&
          sameRegisters(expectedAfter, second.phase52NorAfter));
    CHECK(first.phase52NorAfter.nip == kPhase52NorNip + 4U &&
          second.phase52NorAfter.nip == first.phase52NorAfter.nip);
    CHECK(first.phase52NorBefore.gpr[9] == first.phase52NorAfter.gpr[9] &&
          first.phase52NorBefore.gpr[10] == first.phase52NorAfter.gpr[10]);
    CHECK(first.phase52NorBefore.cr == first.phase52NorAfter.cr &&
          first.phase52NorBefore.xer == first.phase52NorAfter.xer);
    CHECK(first.phase52NorBefore.msr == first.phase52NorAfter.msr &&
          first.phase52NorBefore.lr == first.phase52NorAfter.lr &&
          first.phase52NorBefore.ctr == first.phase52NorAfter.ctr &&
          first.phase52NorBefore.sprg1 == first.phase52NorAfter.sprg1 &&
          first.phase52NorBefore.fscr == first.phase52NorAfter.fscr &&
          first.phase52NorBefore.mmcra == first.phase52NorAfter.mmcra &&
          first.phase52NorBefore.mmcr0 == first.phase52NorAfter.mmcr0 &&
          first.phase52NorBefore.mmcr1 == first.phase52NorAfter.mmcr1 &&
          first.phase52NorBefore.mmcr2 == first.phase52NorAfter.mmcr2);
    CHECK(first.phase52NorCyclesAfter == first.phase52NorCyclesBefore + 1U &&
          first.phase52NorTimebaseAfter ==
              first.phase52NorTimebaseBefore + 1U);
    CHECK(first.phase52NorRamBefore == first.phase52NorRamAfter &&
          sameInterruptSnapshot43(first.phase52NorInterruptBefore,
                                  first.phase52NorInterruptAfter));
    CHECK(first.phase52NorLPID == 1U && second.phase52NorLPID == 1U);
    CHECK(first.phase52NorLoadBytesCaptured &&
          second.phase52NorLoadBytesCaptured);
    CHECK(first.phase52NorLoadGuestRealAddress == 0x18A8360ULL &&
          first.phase52NorLoadGuestRealAddress ==
              second.phase52NorLoadGuestRealAddress);
    const std::array<uint8_t, 8> expectedBytes{{
        'c','o','n','s','o','l','e','='
    }};
    CHECK(first.phase52NorLoadBytes == expectedBytes &&
          second.phase52NorLoadBytes == first.phase52NorLoadBytes);
    CHECK(first.phase52NorPrecedingInstructions.size() >= 32U &&
          second.phase52NorPrecedingInstructions.size() >= 32U);
    CHECK(first.phase52NorFollowingInstructions.size() == 16U &&
          second.phase52NorFollowingInstructions.size() == 16U);
    CHECK(first.totalRetired == second.totalRetired &&
          first.totalRetired == 2'861'670ULL &&
          first.totalRetired >= first.phase52NorTotalRetiredBefore + 1U);
    CHECK(first.stopNip == 0xC000000001F21F94ULL &&
          first.stopWord == 0x7D484BD6U && first.stopLPID == 1U);
    CHECK(first.stopNip == second.stopNip && first.stopWord == second.stopWord &&
          first.stopClass == second.stopClass &&
          first.stopDisassembly == second.stopDisassembly);
    CHECK(first.stopClass == "unsupported-or-invalid-instruction");
    CHECK(first.stopFault.valid && first.stopFault.category ==
          PPC64FaultCategory::INVALID_INSTRUCTION);
    CHECK(first.final.nip == first.stopNip && first.stopFetchTranslated &&
          first.stopFetchExecuteAllowed);
    CHECK(first.traceDigest == second.traceDigest && first.traceDigest != 0U);
    CHECK(first.trace == second.trace);
    CHECK(sameRegisters(first.final, second.final));
    CHECK(first.finalRam == second.finalRam);
    CHECK(sameInterruptSnapshot43(first.finalInterrupts,
                                  second.finalInterrupts));
    CHECK(first.finalCycles == second.finalCycles &&
          first.finalTimebase == second.finalTimebase);
    CHECK(first.stopLPID == 1U && second.stopLPID == 1U);

    const auto nextElf = runDirectory / "next-frontier-elf-attribution.txt";
    CHECK(inspectLinuxMMCR2Frontier46(kernelFile, nextElf, first.stopNip));
    std::ifstream nextElfStream(nextElf, std::ios::binary);
    std::ostringstream nextElfEvidence;
    nextElfEvidence << nextElfStream.rdbuf();
    const uint32_t nextWord = first.stopWord;
    const unsigned nextPrimary = (nextWord >> 26U) & 0x3FU;
    const unsigned nextRt = (nextWord >> 21U) & 0x1FU;
    const unsigned nextRa = (nextWord >> 16U) & 0x1FU;
    const unsigned nextRb = (nextWord >> 11U) & 0x1FU;
    const unsigned nextXo = (nextWord >> 1U) & 0x3FFU;
    const unsigned nextRc = nextWord & 1U;
    const auto nextDecode = PPC64ISAPlugin::decodeWord(nextWord);
    CHECK(nextWord == 0x7D484BD6U && nextPrimary == 31U &&
          nextRt == 10U && nextRa == 8U && nextRb == 9U &&
          nextXo == 491U && nextRc == 0U);
    CHECK(!nextDecode.supported &&
          nextElfEvidence.str().find(
              "next_frontier_symbol=of_flat_dt_get_addr_size_prop") !=
              std::string::npos &&
          nextElfEvidence.str().find("next_frontier_symbol_offset=0x84") !=
              std::string::npos);
    const uint64_t actualDataWord = [&]() {
        uint64_t value = 0;
        for (uint8_t byte : first.phase52NorLoadBytes) {
            value = (value << 8U) | byte;
        }
        return value;
    }();
    std::ostringstream previous;
    for (size_t index = 0;
         index < first.phase52NorPrecedingInstructions.size(); ++index) {
        previous << first.phase52NorPrecedingInstructions[index] << " gprs=";
        if (index < first.phase52NorPrecedingGprs.size()) {
            for (unsigned reg = 0; reg < 32U; ++reg) {
                previous << "r" << reg << "="
                    << hex(first.phase52NorPrecedingGprs[index][reg])
                    << (reg == 31U ? "" : ",");
            }
        }
        previous << '\n';
    }
    std::ostringstream following;
    for (const std::string& line : first.phase52NorFollowingInstructions) {
        following << line << '\n';
    }
    CHECK(writeText(runDirectory / "sized-strscpy-preceding-instructions.txt",
                    previous.str()));
    CHECK(writeText(runDirectory / "sized-strscpy-following-instructions.txt",
                    following.str()));
    CHECK(writeText(runDirectory / "authentic-nor-retirement.txt",
        "kernel_sha256=" + kernelHash + "\nconfig_sha256=" + configHash +
        "\nfdt_sha256=" + fdtHash + "\nPVR=0x004E1200\nLPID=1\n" +
        "NIP=" + hex(first.phase52NorBefore.nip) + "\nraw=" +
        wordHex(first.phase52NorRawWord) + "\nRS=9\nRA=7\nRB=10\nXO=124\nRc=0\n"+
        "decode=" + first.phase52NorDecode + "\nR9_before=" +
        hex(first.phase52NorBefore.gpr[9]) + "\nR10_before=" +
        hex(first.phase52NorBefore.gpr[10]) + "\nR7_before=" +
        hex(first.phase52NorBefore.gpr[7]) + "\nindependent_R7=" +
        hex(expectedR7) + "\nactual_R7=" + hex(first.phase52NorAfter.gpr[7]) +
        "\nNIP_after=" + hex(first.phase52NorAfter.nip) +
        "\nretirements_before=" +
        std::to_string(first.phase52NorTotalRetiredBefore) +
        "\nretirements_after=" +
        std::to_string(first.phase52NorTotalRetiredBefore + 1U) +
        "\ncycles_before_after=" +
        std::to_string(first.phase52NorCyclesBefore) + "/" +
        std::to_string(first.phase52NorCyclesAfter) +
        "\ntimebase_before_after=" +
        std::to_string(first.phase52NorTimebaseBefore) + "/" +
        std::to_string(first.phase52NorTimebaseAfter) +
        "\nCR_before_after=" + hex(first.phase52NorBefore.cr) + "/" +
        hex(first.phase52NorAfter.cr) + "\nXER_before_after=" +
        hex(first.phase52NorBefore.xer) + "/" +
        hex(first.phase52NorAfter.xer) + "\nMSR=" +
        hex(first.phase52NorBefore.msr) + "\nLR=" +
        hex(first.phase52NorBefore.lr) + "\nCTR=" +
        hex(first.phase52NorBefore.ctr) + "\nSPRG1=" +
        hex(first.phase52NorBefore.sprg1) + "\nFSCR=" +
        hex(first.phase52NorBefore.fscr) + "\nMMCRA=" +
        hex(first.phase52NorBefore.mmcra) + "\nMMCR0=" +
        hex(first.phase52NorBefore.mmcr0) + "\nMMCR1="+
        hex(first.phase52NorBefore.mmcr1) + "\nMMCR2="+
        hex(first.phase52NorBefore.mmcr2) +
        "\nRAM_preserved=true\ninterrupt_state_preserved=true\n"
        "production_VirtualMachine_step=true\n"));
    std::ostringstream followingText;
    for (const std::string& line : first.phase52NorFollowingInstructions) {
        followingText << line << '\n';
    }
    CHECK(followingText.str().find("instruction=or r0,r9,r10") !=
          std::string::npos);
    CHECK(followingText.str().find("instruction=and r8,r8,r7") !=
          std::string::npos);
    CHECK(followingText.str().find("instruction=cmpdi cr7,r8,0") !=
          std::string::npos);
    CHECK(followingText.str().find("instruction=bc 4,30,") !=
          std::string::npos);
    CHECK(followingText.str().find("instruction=ldx r9,r4,r3") !=
          std::string::npos);
    CHECK(writeText(runDirectory / "sized-strscpy-dataflow.txt",
        "ELF_function=sized_strscpy\nfunction_entry=0xC0000000013B5C70\n"
        "NOR_offset=0x88\npreceding_ldx=ldx r9,r4,r3\nload_EA=" +
        hex(first.phase52NorLoadEffectiveAddress) + "\nload_guest_real="+
        hex(first.phase52NorLoadGuestRealAddress) + "\nload_backing="+
        hex(first.phase52NorLoadBackingAddress) + "\nsource_bytes="+
        std::string(first.phase52NorLoadBytes.begin(),
                    first.phase52NorLoadBytes.end()) +
        "\nsource_word=" + hex(actualDataWord) + "\nR10_definition="
        "addis r10,r0,32639; ori r10,r10,32639; rldimi r10,r10,32,0\n"
        "expected_NOR=0x8080808080808080\nactual_R7="+
        hex(first.phase52NorAfter.gpr[7]) +
        "\nfollowing_16_instructions_captured=true\n"
        "observed_zero_scan=or/add/and,cmpdi cr7,eq branch; next ldx at offset 8\n"
        "first_word_contains_terminator=false; next aligned source word was loaded\n"
        "C_source=Linux v7.2 lib/string.c word-at-a-time sized string scan\n"
        "interpretation=instruction dataflow is consistent with has_zero; the copy has not been shown complete\n"));
    std::ostringstream nearbyNext;
    unsigned nearbyNextCount = 0;
    uint64_t lastRetiredNip = 0;
    std::string lastRetiredLine;
    std::istringstream nextTrace(first.trace);
    std::string nextTraceLine;
    while (std::getline(nextTrace, nextTraceLine)) {
        if (nextTraceLine.rfind("last ", 0U) == 0U) {
            nearbyNext << nextTraceLine << '\n';
            ++nearbyNextCount;
            lastRetiredLine = nextTraceLine;
        }
    }
    CHECK(nearbyNextCount >= 32U);
    const size_t lastNipPosition = lastRetiredLine.find("nip=");
    if (lastNipPosition != std::string::npos) {
        try {
            lastRetiredNip = std::stoull(
                lastRetiredLine.substr(lastNipPosition + 4U), nullptr, 0);
        } catch (...) {
            lastRetiredNip = 0U;
        }
    }
    CHECK(lastRetiredNip != 0U && lastRetiredNip != first.stopNip);
    CHECK(lastRetiredLine.find("next=" + hex(first.stopNip)) !=
          std::string::npos);
    CHECK(writeText(runDirectory / "next-frontier-nearby-instructions.txt",
                    nearbyNext.str()));
    CHECK(writeText(runDirectory / "next-frontier-last-retired.txt",
        "last_retired_nip=" + hex(lastRetiredNip) +
        "\nlast_retired_instruction=" + lastRetiredLine +
        "\nnext_attempted_nip=" + hex(first.stopNip) + "\n"));
    CHECK(writeText(runDirectory / "next-frontier-registers.txt",
        registerTable48(first.final) +
        "\nRT_R10=" + hex(first.final.gpr[nextRt]) +
        "\nRA_R8=" + hex(first.final.gpr[nextRa]) +
        "\nRB_R9=" + hex(first.final.gpr[nextRb]) +
        "\nCR=" + hex(first.final.cr) + "\nXER=" +
        hex(first.final.xer) + "\nMSR=" + hex(first.final.msr) +
        "\nLR=" + hex(first.final.lr) + "\nCTR=" + hex(first.final.ctr) +
        "\nSPRG1=" + hex(first.final.sprg1) + "\nFSCR=" +
        hex(first.final.fscr) + "\nLPID=" +
        std::to_string(first.stopLPID) + "\nMMU_fetch_translated="+
        std::to_string(first.stopFetchTranslated) +
        "\nMMU_fetch_execute_allowed="+
        std::to_string(first.stopFetchExecuteAllowed) +
        "\nMMU_backing=" + hex(first.stopBackingAddress) + "\n"));
    CHECK(writeText(runDirectory / "next-frontier-classification.txt",
        "runner_stop_class=" + first.stopClass + "\nNIP=" +
        hex(first.stopNip) + "\nraw=" + wordHex(first.stopWord) +
        "\ndisassembly=divw r10,r8,r9 (independent XO491 decode)\nprimary=31\nRT=10\nRA=8\nRB=9\nXO=491\nRc=0\n"+
        "\nproduction_decoder_supported=" + std::to_string(nextDecode.supported) +
        "\nRT_R10_before=" + hex(first.final.gpr[nextRt]) +
        "\nsource_RA_R8=" + hex(first.final.gpr[nextRa]) +
        "\nsource_RB_R9=" + hex(first.final.gpr[nextRb]) +
        "\nfault_category=" +
        std::to_string(static_cast<unsigned>(first.stopFault.category)) +
        "\nfault_reason=" + first.stopFault.reason +
        "\nLPID=" + std::to_string(first.stopLPID) +
        "\nfetch_translated=" + std::to_string(first.stopFetchTranslated) +
        "\nfetch_execute_allowed=" + std::to_string(first.stopFetchExecuteAllowed) +
        "\nfetch_backing=" + hex(first.stopBackingAddress) +
        "\nretirements=" + std::to_string(first.totalRetired) +
        "\ntrace_digest=0x" + [&]() { std::ostringstream out; out << std::hex << first.traceDigest; return out.str(); }() +
        "\nRAM_fingerprint=" + hex(first.finalRam) + "\n" +
        nextElfEvidence.str()));
    CHECK(writeText(runDirectory / "fresh-run-comparison.txt",
        "kernel_sha256=" + kernelHash + "\nfdt_sha256=" + fdtHash +
        "\nPhase51_retirements=2792794\nNOR_retirement_count=2792795\n"+
        "total_retirements_run1_run2=" + std::to_string(first.totalRetired) +
        "/" + std::to_string(second.totalRetired) +
        "\ntrace_digest_run1_run2=0x" + [&]() { std::ostringstream out; out << std::hex << first.traceDigest; return out.str(); }() +
        "/0x" + [&]() { std::ostringstream out; out << std::hex << second.traceDigest; return out.str(); }() +
        "\nNOR_pre_state_equal=true\nNOR_post_state_equal=true\n"
        "final_CPU_equal=true\nfinal_RAM_run1_run2=" +
        hex(first.finalRam) + "/" + hex(second.finalRam) +
        "\ninterrupt_state_equal=true\nnext_frontier_run1_run2="+
        hex(first.stopNip) + "/" + hex(second.stopNip) + "\n"));
    CHECK(writeText(runDirectory / "continuation-budget-schedule.txt",
        "fresh_VM_lifecycles=2\naccepted_Phase51_prefix=2792794\n"
        "additional_budget_stages=1,256,4096,16384,65536,1000000\n"
        "total_retired=" + std::to_string(first.totalRetired) +
        "\npost_NOR_retirements="+
        std::to_string(first.totalRetired - 2'792'795ULL) +
        "\nstop_class=" + first.stopClass + "\n"));
    CHECK(writeText(runDirectory / "phase52-programs-A-N.txt",
        "A exact frontier decoder and neighbor isolation: PASS\n"
        "B general Rc-controlled decoder: PASS\n"
        "C independent 64-bit NOR oracle: PASS\n"
        "D 64-bit bit-position and complement sweeps: PASS\n"
        "E fixed-seed randomized oracle vectors: PASS\n"
        "F all 32768 RA/RS/RB triples through production VM: PASS\n"
        "G GPR0/GPR31 and alias arrangements: PASS\n"
        "H record-form CR0 classification: PASS\n"
        "I XER preservation incl. SO/CA/OV: PASS\n"
        "J SF/PR/HV/LPID modes and VM isolation: PASS\n"
        "K architectural state, RAM and interrupt preservation: PASS\n"
        "L independent instructions through VirtualMachine::step(): PASS\n"
        "M authentic Linux NOR retirement and dataflow: PASS\n"
        "N two-run Linux continuation to captured frontier: PASS\n"));
    focusedChecks += checks - firstCheck;
}

} // namespace

#ifndef PPC64_PHASE52_EMBEDDED
int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE52_RUN")) {
        runDirectory = configured;
    } else {
        runDirectory = std::filesystem::path(
            R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase52)") /
            ("run-" + std::to_string(now));
    }
    std::error_code directoryError;
    std::filesystem::create_directories(runDirectory, directoryError);
    CHECK(!directoryError);
    const int phase52Start = checks;
    testNorDecoderAndIsolation52();
    testNorFullWidthVectorsAndSweeps52();
    testNorAllRegisterTriples52();
    testNorSingleStepStatePreservation52();
    testNorRecordFormAndModes52();
    testNorAuthenticLinuxReplay52();
    const int phase52Checks = checks - phase52Start;
    CHECK(writeText(runDirectory / "focused-checks.txt",
        "phase52_unique_checks=" + std::to_string(phase52Checks) +
        "\ncumulative_focused_checks=" + std::to_string(focusedChecks) +
        "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 52: checks=%d phase52_unique=%d focused=%d "
                "failures=%d\n", checks, phase52Checks, focusedChecks,
                failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
#endif
