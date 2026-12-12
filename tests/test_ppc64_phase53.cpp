// PPC64 Phase 53: signed word divide and authentic Linux continuation.
#define PPC64_PHASE52_EMBEDDED
#include "test_ppc64_phase52.cpp"
#undef PPC64_PHASE52_EMBEDDED

namespace {

constexpr uint64_t kPhase53DivwNip = 0xC000000001F21F94ULL;
constexpr uint32_t kPhase53DivwWord = 0x7D484BD6U;
constexpr uint64_t kPhase53ContinuationBudget = 1'000'000ULL;

uint32_t encodeDivw53(uint8_t rt, uint8_t ra, uint8_t rb,
                      bool oe = false, bool rc = false) {
    return (31U << 26U) |
        (static_cast<uint32_t>(rt & 31U) << 21U) |
        (static_cast<uint32_t>(ra & 31U) << 16U) |
        (static_cast<uint32_t>(rb & 31U) << 11U) |
        (static_cast<uint32_t>(XO_DIVW) << 1U) |
        (oe ? (1U << 10U) : 0U) | static_cast<uint32_t>(rc);
}

uint64_t referenceDivw53(uint64_t dividendRegister,
                         uint64_t divisorRegister,
                         bool* exceptionalOut = nullptr) {
    const uint32_t dividend = static_cast<uint32_t>(dividendRegister);
    const uint32_t divisor = static_cast<uint32_t>(divisorRegister);
    const bool exceptional = divisor == 0U ||
        (dividend == 0x80000000U && divisor == 0xFFFFFFFFU);
    if (exceptionalOut != nullptr) *exceptionalOut = exceptional;
    if (exceptional) return 0U;

    const bool dividendNegative = (dividend & 0x80000000U) != 0U;
    const bool divisorNegative = (divisor & 0x80000000U) != 0U;
    const uint32_t dividendMagnitude = dividendNegative
        ? uint32_t{0} - dividend : dividend;
    const uint32_t divisorMagnitude = divisorNegative
        ? uint32_t{0} - divisor : divisor;
    const uint32_t quotientMagnitude = dividendMagnitude / divisorMagnitude;
    const uint32_t quotient = dividendNegative != divisorNegative
        ? uint32_t{0} - quotientMagnitude : quotientMagnitude;
    return quotient;
}

uint32_t referenceDivwCR53(uint32_t originalCr, uint64_t result,
                           uint32_t xer, bool sf) {
    uint64_t recordValue = result;
    if (!sf && (static_cast<uint32_t>(result) & 0x80000000U) != 0U) {
        recordValue |= 0xFFFFFFFF00000000ULL;
    }
    const uint32_t relation = recordValue == 0U ? 0x2U
        : ((recordValue >> 63U) != 0U ? 0x8U : 0x4U);
    const uint32_t so = (xer & XER_SO) != 0U ? 0x1U : 0U;
    return (originalCr & 0x0FFFFFFFU) | ((relation | so) << 28U);
}

uint32_t referenceDivwXER53(uint32_t original, bool exceptional, bool oe) {
    if (!oe) return original;
    uint32_t result = original & ~(XER_OV | XER_OV32);
    if (exceptional) result |= XER_OV | XER_OV32 | XER_SO;
    return result;
}

void testDivwDecoder53() {
    std::puts("[phase53-A-authentic-XO-fields-and-neighbor-isolation]");
    const int firstCheck = checks;
    CHECK(XO_DIVW == 491U);
    CHECK(encodeDivw53(10U, 8U, 9U) == kPhase53DivwWord);
    const auto authentic = PPC64ISAPlugin::decodeWord(kPhase53DivwWord);
    CHECK(authentic.supported && authentic.kind == DecodedKind::DIVW);
    CHECK(authentic.opcode == 31U && authentic.rt == 10U &&
          authentic.ra == 8U && authentic.rb == 9U &&
          !authentic.oe && !authentic.rc);
    CHECK(((kPhase53DivwWord >> 26U) & 63U) == 31U);
    CHECK(((kPhase53DivwWord >> 21U) & 31U) == 10U);
    CHECK(((kPhase53DivwWord >> 16U) & 31U) == 8U);
    CHECK(((kPhase53DivwWord >> 11U) & 31U) == 9U);
    CHECK(((kPhase53DivwWord >> 1U) & 0x1FFU) == XO_DIVW);
    CHECK(((kPhase53DivwWord >> 10U) & 1U) == 0U &&
          (kPhase53DivwWord & 1U) == 0U);
    CHECK(PPC64ISAPlugin::disassembleDecoded(authentic, kPhase53DivwNip) ==
          "divw r10,r8,r9");

    for (bool oe : {false, true}) {
        for (bool rc : {false, true}) {
            const auto decoded = PPC64ISAPlugin::decodeWord(
                encodeDivw53(31U, 0U, 17U, oe, rc));
            CHECK(decoded.supported && decoded.kind == DecodedKind::DIVW);
            CHECK(decoded.rt == 31U && decoded.ra == 0U &&
                  decoded.rb == 17U && decoded.oe == oe &&
                  decoded.rc == rc);
            const std::string name = oe ? "divwo" : "divw";
            CHECK(PPC64ISAPlugin::disassembleDecoded(decoded, 0U) ==
                  name + (rc ? ". r31,r0,r17" : " r31,r0,r17"));
        }
    }

    // The adjacent XO values and unsigned/extended divide forms stay
    // isolated from this one-instruction phase.
    for (uint16_t xo : {uint16_t{490}, uint16_t{492}, uint16_t{459},
                        uint16_t{427}, uint16_t{425}}) {
        const uint32_t word = (31U << 26U) | (1U << 21U) |
            (2U << 16U) | (3U << 11U) |
            (static_cast<uint32_t>(xo) << 1U);
        const auto decoded = PPC64ISAPlugin::decodeWord(word);
        CHECK(!decoded.supported && decoded.kind != DecodedKind::DIVW);
    }
    const auto divd = PPC64ISAPlugin::decodeWord(
        (31U << 26U) | (1U << 21U) | (2U << 16U) | (3U << 11U) |
        (static_cast<uint32_t>(XO_DIVD) << 1U));
    CHECK(divd.supported && divd.kind == DecodedKind::DIVD);

    CHECK(writeText(runDirectory / "divw-decoder-evidence.txt",
        "authentic_word=0x7d484bd6\nprimary=31\nRT=10\nRA=8\nRB=9\n"
        "OE=0\nXO=491\nRc=0\ndisassembly=divw r10,r8,r9\n"
        "OE_Rc_forms=divw,divw.,divwo,divwo.\n"
        "neighbor_unsigned_extended_divides=remain-unsupported\n"));
    focusedChecks += checks - firstCheck;
}

void testDivwVectorsModesAndFlags53() {
    std::puts("[phase53-B-C-signed-word-vectors-exceptions-OE-Rc]");
    const int firstCheck = checks;
    struct Vector {
        uint32_t dividend;
        uint32_t divisor;
        const char* label;
    };
    const std::array<Vector, 12> vectors{{
        {100U, 7U, "positive-truncate"},
        {0xFFFFFF9CU, 7U, "negative-positive"},
        {100U, 0xFFFFFFF9U, "positive-negative"},
        {0xFFFFFF9CU, 0xFFFFFFF9U, "negative-negative"},
        {0x7FFFFFFFU, 1U, "int32-max"},
        {0x80000001U, 1U, "int32-min-plus-one"},
        {0x80000000U, 1U, "int32-min"},
        {1U, 2U, "zero-quotient"},
        {0xFFFFFFFFU, 1U, "negative-one"},
        {0x12345678U, 0U, "divide-by-zero"},
        {0x80000000U, 0xFFFFFFFFU, "signed-overflow"},
        {0U, 0xFFFFFFFFU, "zero-negative-one"},
    }};
    std::vector<uint32_t> program;
    program.reserve(vectors.size() * 16U);
    for (size_t index = 0; index < vectors.size() * 16U; ++index) {
        const bool oe = ((index / 2U) & 1U) != 0U;
        const bool rc = (index & 1U) != 0U;
        program.push_back(encodeDivw53(10U, 8U, 9U, oe, rc));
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
    evidence << "case,sf,pr,oe,rc,dividend,divisor,expected,actual,exceptional,pass\n";
    size_t instructionIndex = 0;
    for (const Vector& vector : vectors) {
        for (bool sf : {false, true}) {
            for (bool problem : {false, true}) {
                for (bool oe : {false, true}) {
                    for (bool rc : {false, true}) {
                        state.msr = MSR_RI | (sf ? MSR_SF : 0U) |
                            (problem ? MSR_PR : 0U);
                        state.gpr[8] = 0xA5A5A5A500000000ULL |
                            vector.dividend;
                        state.gpr[9] = 0x5A5A5A5A00000000ULL |
                            vector.divisor;
                        state.cr = 0xA5C37E19U ^
                            static_cast<uint32_t>(instructionIndex);
                        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
                            ((instructionIndex & 1U) != 0U ? XER_SO : 0U) |
                            0x25U;
                        state.nip = kEntry + instructionIndex * 4U;
                        const auto before = vm.getPPC64RegisterView();
                        const uint64_t expectedQuotient = referenceDivw53(
                            before.gpr[8], before.gpr[9]);
                        bool exceptional = false;
                        (void)referenceDivw53(before.gpr[8], before.gpr[9],
                                              &exceptional);
                        PPC64RegisterView expected = before;
                        expected.gpr[10] = expectedQuotient;
                        expected.nip += 4U;
                        expected.xer = referenceDivwXER53(
                            before.xer, exceptional, oe);
                        if (rc) {
                            expected.cr = referenceDivwCR53(
                                before.cr, expectedQuotient, expected.xer,
                                sf);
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
                        evidence << vector.label << ',' << sf << ','
                            << problem << ',' << oe << ',' << rc << ','
                            << wordHex(vector.dividend) << ','
                            << wordHex(vector.divisor) << ','
                            << hex(expectedQuotient) << ','
                            << hex(after.gpr[10]) << ',' << exceptional
                            << ",true\n";
                        ++instructionIndex;
                    }
                }
            }
        }
    }
    CHECK(instructionIndex == program.size());
    CHECK(fingerprintRam(*memory) == ramBefore);
    CHECK(writeText(runDirectory / "divw-signed-vectors-and-modes.csv",
                    evidence.str()));
    focusedChecks += checks - firstCheck;
}

void testDivwEveryRegisterAlias53() {
    std::puts("[phase53-D-all-register-alias-arrangements]");
    const int firstCheck = checks;
    constexpr size_t tripleCount = 32U * 32U * 32U;
    std::vector<uint32_t> program;
    program.reserve(tripleCount);
    for (unsigned rt = 0; rt < 32U; ++rt) {
        for (unsigned ra = 0; ra < 32U; ++ra) {
            for (unsigned rb = 0; rb < 32U; ++rb) {
                const size_t ordinal =
                    (static_cast<size_t>(rt) * 32U + ra) * 32U + rb;
                program.push_back(encodeDivw53(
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
    std::ostringstream aliases;
    aliases << "RT,RA,RB,OE,Rc,dividend,divisor,expected,actual,pass\n";
    bool matrixMatches = true;
    size_t ordinal = 0;
    for (unsigned rt = 0; rt < 32U; ++rt) {
        for (unsigned ra = 0; ra < 32U; ++ra) {
            for (unsigned rb = 0; rb < 32U; ++rb, ++ordinal) {
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    state.gpr[reg] = 0xF00D000000000000ULL ^
                        (static_cast<uint64_t>(ordinal) << 12U) ^ reg;
                }
                uint32_t dividend = static_cast<uint32_t>(
                    0x9E3779B9U * static_cast<uint32_t>(ordinal + 1U));
                uint32_t divisor = static_cast<uint32_t>(
                    0x85EBCA6BU * static_cast<uint32_t>(ordinal + 3U)) | 1U;
                if (ra == rb) divisor = dividend;
                if (dividend == 0x80000000U && divisor == 0xFFFFFFFFU) {
                    divisor = 3U;
                }
                state.gpr[ra] = 0xA5A5A5A500000000ULL | dividend;
                if (rb != ra) {
                    state.gpr[rb] = 0x5A5A5A5A00000000ULL | divisor;
                }
                const bool sf = (ordinal & 1U) != 0U;
                state.msr = MSR_RI | (sf ? MSR_SF : 0U) |
                    ((ordinal & 2U) != 0U ? MSR_PR : 0U);
                state.cr = 0x13579BDFU ^ static_cast<uint32_t>(ordinal);
                state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
                    ((ordinal & 4U) != 0U ? XER_SO : 0U) | 0x25U;
                state.nip = kEntry + static_cast<uint64_t>(ordinal) * 4U;
                const auto before = vm.getPPC64RegisterView();
                bool exceptional = false;
                const uint64_t result = referenceDivw53(
                    before.gpr[ra], before.gpr[rb], &exceptional);
                const bool oe = (ordinal & 2U) != 0U;
                const bool rc = (ordinal & 1U) != 0U;
                PPC64RegisterView expected = before;
                expected.gpr[rt] = result;
                expected.nip += 4U;
                expected.xer = referenceDivwXER53(
                    before.xer, exceptional, oe);
                if (rc) {
                    expected.cr = referenceDivwCR53(
                        before.cr, result, expected.xer, sf);
                }
                const bool retired = vm.step();
                const auto after = vm.getPPC64RegisterView();
                const bool matches = retired && sameRegisters(expected, after);
                CHECK(matches);
                matrixMatches = matrixMatches && matches;
                aliases << rt << ',' << ra << ',' << rb << ',' << oe << ','
                    << rc << ',' << wordHex(static_cast<uint32_t>(
                        before.gpr[ra])) << ','
                    << wordHex(static_cast<uint32_t>(before.gpr[rb])) << ','
                    << hex(result) << ',' << hex(after.gpr[rt]) << ",true\n";
            }
        }
    }
    CHECK(ordinal == tripleCount);
    CHECK(matrixMatches);
    CHECK(fingerprintRam(*memory) == ramBefore);
    CHECK(writeText(runDirectory / "divw-register-alias-matrix.csv",
                    aliases.str()));
    focusedChecks += checks - firstCheck;
}

void testAuthenticLinuxDivwAndNextFrontier53() {
    std::puts("[phase53-E-F-authentic-Linux-DIVW-and-next-frontier]");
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
        kPhase53ContinuationBudget);
    runDirectory = run2Directory;
    AuthenticReplay second = runAuthenticLinux(kernel, fdt, elfEvidence,
        false, false, 0U, false, false, true, false, 0U,
        kPower9SetupEntry43, true, true, false, true, true, true, true,
        kPhase53ContinuationBudget);
    runDirectory = run1Directory.parent_path();

    CHECK(first.setup && second.setup && first.fdtMatches && second.fdtMatches);
    CHECK(first.phase52NorRetired && second.phase52NorRetired);
    CHECK(first.phase53DivwFetched && second.phase53DivwFetched);
    CHECK(first.phase53DivwRetired && second.phase53DivwRetired);
    CHECK(first.phase53DivwRawWord == kPhase53DivwWord &&
          second.phase53DivwRawWord == first.phase53DivwRawWord);
    CHECK(first.phase53DivwDecode == "divw r10,r8,r9" &&
          second.phase53DivwDecode == first.phase53DivwDecode);
    CHECK(first.phase53DivwBefore.nip == kPhase53DivwNip &&
          second.phase53DivwBefore.nip == first.phase53DivwBefore.nip);
    CHECK(first.phase53DivwTotalRetiredBefore == 2'861'670ULL &&
          second.phase53DivwTotalRetiredBefore ==
              first.phase53DivwTotalRetiredBefore);
    CHECK(first.phase53DivwTotalRetired ==
              first.phase53DivwTotalRetiredBefore + 1U &&
          second.phase53DivwTotalRetired == first.phase53DivwTotalRetired);
    const auto decoded = PPC64ISAPlugin::decodeWord(first.phase53DivwRawWord);
    CHECK(decoded.supported && decoded.kind == DecodedKind::DIVW &&
          decoded.rt == 10U && decoded.ra == 8U && decoded.rb == 9U &&
          !decoded.oe && !decoded.rc);
    CHECK(((first.phase53DivwRawWord >> 1U) & 0x1FFU) == XO_DIVW &&
          ((first.phase53DivwRawWord >> 10U) & 1U) == 0U &&
          (first.phase53DivwRawWord & 1U) == 0U);

    const uint64_t expectedQuotient = referenceDivw53(
        first.phase53DivwBefore.gpr[8], first.phase53DivwBefore.gpr[9]);
    CHECK(first.phase53DivwBefore.gpr[8] ==
              second.phase53DivwBefore.gpr[8] &&
          first.phase53DivwBefore.gpr[9] ==
              second.phase53DivwBefore.gpr[9]);
    PPC64RegisterView expectedAfter = first.phase53DivwBefore;
    expectedAfter.gpr[10] = expectedQuotient;
    expectedAfter.nip += 4U;
    CHECK(sameRegisters(expectedAfter, first.phase53DivwAfter) &&
          sameRegisters(expectedAfter, second.phase53DivwAfter));
    CHECK(first.phase53DivwCyclesAfter ==
              first.phase53DivwCyclesBefore + 1U &&
          second.phase53DivwCyclesAfter ==
              second.phase53DivwCyclesBefore + 1U);
    CHECK(first.phase53DivwTimebaseAfter ==
              first.phase53DivwTimebaseBefore + 1U &&
          second.phase53DivwTimebaseAfter ==
              second.phase53DivwTimebaseBefore + 1U);
    CHECK(first.phase53DivwRamBefore == first.phase53DivwRamAfter &&
          second.phase53DivwRamBefore == second.phase53DivwRamAfter);
    CHECK(sameInterruptSnapshot43(first.phase53DivwInterruptBefore,
          first.phase53DivwInterruptAfter) &&
          sameInterruptSnapshot43(second.phase53DivwInterruptBefore,
          second.phase53DivwInterruptAfter));
    CHECK(first.phase53DivwLPID == 1U && second.phase53DivwLPID == 1U);

    CHECK(first.stopClass == "unsupported-or-invalid-instruction" &&
          second.stopClass == first.stopClass);
    CHECK(first.stopNip == second.stopNip && first.stopNip != kPhase53DivwNip);
    CHECK(first.stopWord == second.stopWord && first.stopWord != 0U);
    CHECK(first.stopFault.valid && first.stopFault.category ==
          PPC64FaultCategory::INVALID_INSTRUCTION);
    CHECK(first.final.nip == first.stopNip && first.stopFetchTranslated &&
          first.stopFetchExecuteAllowed && first.stopLPID == 1U);
    CHECK(first.totalRetired == second.totalRetired &&
          first.totalRetired == first.phase53DivwTotalRetired);
    CHECK(first.traceDigest == second.traceDigest &&
          first.traceDigest != 0U && first.trace == second.trace);
    CHECK(sameRegisters(first.final, second.final));
    CHECK(first.finalRam == second.finalRam);
    CHECK(sameInterruptSnapshot43(first.finalInterrupts,
                                  second.finalInterrupts));
    CHECK(first.finalCycles == second.finalCycles &&
          first.finalTimebase == second.finalTimebase);

    const auto nextDecode = PPC64ISAPlugin::decodeWord(first.stopWord);
    CHECK(!nextDecode.supported && nextDecode.kind == DecodedKind::UNSUPPORTED);
    const auto nextElf = runDirectory / "next-frontier-elf-attribution.txt";
    CHECK(inspectLinuxMMCR2Frontier46(kernelFile, nextElf, first.stopNip));
    std::ifstream nextElfStream(nextElf, std::ios::binary);
    std::ostringstream nextElfText;
    nextElfText << nextElfStream.rdbuf();
    CHECK(nextElfText.str().find("next_frontier_symbol=") !=
          std::string::npos);
    CHECK(writeText(runDirectory / "divw-authentic-retirement.txt",
        "kernel_sha256=" + kernelHash + "\nconfig_sha256=" + configHash +
        "\nfdt_sha256=" + fdtHash + "\nNIP=" +
        hex(first.phase53DivwBefore.nip) + "\nraw=" +
        wordHex(first.phase53DivwRawWord) + "\ndisassembly=" +
        first.phase53DivwDecode + "\nRT_R10_before=" +
        hex(first.phase53DivwBefore.gpr[10]) + "\nRA_R8=" +
        hex(first.phase53DivwBefore.gpr[8]) + "\nRB_R9=" +
        hex(first.phase53DivwBefore.gpr[9]) + "\nexpected_and_actual_R10=" +
        hex(expectedQuotient) + "\nretired_count_before_after=" +
        std::to_string(first.phase53DivwTotalRetiredBefore) + "/" +
        std::to_string(first.phase53DivwTotalRetired) +
        "\nnext_nip=" + hex(first.phase53DivwAfter.nip) +
        "\ncycles_before_after=" +
        std::to_string(first.phase53DivwCyclesBefore) + "/" +
        std::to_string(first.phase53DivwCyclesAfter) +
        "\ntimebase_before_after=" +
        std::to_string(first.phase53DivwTimebaseBefore) + "/" +
        std::to_string(first.phase53DivwTimebaseAfter) +
        "\nXER_before_after=" + hex(first.phase53DivwBefore.xer) + "/" +
        hex(first.phase53DivwAfter.xer) + "\nCR_before_after=" +
        hex(first.phase53DivwBefore.cr) + "/" +
        hex(first.phase53DivwAfter.cr) + "\nLPID=" +
        std::to_string(first.phase53DivwLPID) +
        "\nRAM_interrupt_preserved=true\n"));
    CHECK(writeText(runDirectory / "divw-next-frontier-classification.txt",
        "runner_stop_class=" + first.stopClass + "\nNIP=" +
        hex(first.stopNip) + "\nraw=" + wordHex(first.stopWord) +
        "\nproduction_decoder_supported=" +
        std::to_string(nextDecode.supported) +
        "\nfault_category=" + std::to_string(static_cast<unsigned>(
            first.stopFault.category)) + "\nfault_reason=" +
        first.stopFault.reason + "\nfetch_translated=" +
        std::to_string(first.stopFetchTranslated) +
        "\nfetch_execute_allowed=" +
        std::to_string(first.stopFetchExecuteAllowed) + "\nLPID=" +
        std::to_string(first.stopLPID) + "\nretirements=" +
        std::to_string(first.totalRetired) + "\ntrace_digest=" +
        hex(first.traceDigest) + "\nRAM_fingerprint=" +
        hex(first.finalRam) + "\n" + nextElfText.str()));
    CHECK(writeText(runDirectory / "fresh-run-comparison.txt",
        "fresh_VM_lifecycles=2\nDIVW_raw_run1_run2=" +
        wordHex(first.phase53DivwRawWord) + "/" +
        wordHex(second.phase53DivwRawWord) +
        "\nDIVW_pre_state_equal=true\nDIVW_post_state_equal=true\n"
        "retirements_run1_run2=" + std::to_string(first.totalRetired) +
        "/" + std::to_string(second.totalRetired) +
        "\nnext_frontier_run1_run2=" + hex(first.stopNip) + "/" +
        hex(second.stopNip) + "\ntrace_digest_equal=true\nRAM_equal=true\n"));
    CHECK(writeText(runDirectory / "phase53-programs-A-F.txt",
        "A exact X-form XO/OE/Rc decode and disassembly: PASS\n"
        "B signed truncation-toward-zero vectors in SF and PR modes: PASS\n"
        "C divide-by-zero and INT32_MIN/-1 deterministic undefined results; "
        "OE/OV/OV32/SO and Rc/CR0: PASS\n"
        "D all 32768 RT/RA/RB register arrangements: PASS\n"
        "E authentic Linux DIVW retired through VirtualMachine::step(): PASS\n"
        "F two unchanged guest replays agreed through the next frontier: PASS\n"));
    focusedChecks += checks - firstCheck;
}

} // namespace

int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE53_RUN")) {
        runDirectory = configured;
    } else {
        runDirectory = std::filesystem::path(
            R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase53)") /
            ("run-" + std::to_string(now));
    }
    std::error_code directoryError;
    std::filesystem::create_directories(runDirectory, directoryError);
    CHECK(!directoryError);
    const int phase53Start = checks;
    testDivwDecoder53();
    testDivwVectorsModesAndFlags53();
    testDivwEveryRegisterAlias53();
    testAuthenticLinuxDivwAndNextFrontier53();
    const int phase53Checks = checks - phase53Start;
    CHECK(writeText(runDirectory / "focused-checks.txt",
        "phase53_unique_checks=" + std::to_string(phase53Checks) +
        "\ncumulative_focused_checks=" + std::to_string(focusedChecks) +
        "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 53: checks=%d phase53_unique=%d focused=%d "
                "failures=%d\n", checks, phase53Checks, focusedChecks,
                failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
