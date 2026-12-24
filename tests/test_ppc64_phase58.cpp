// PPC64 Phase 58: MULLI immediate multiplication and authenticated Linux.
#define PPC64_PHASE54_EMBEDDED
#include "test_ppc64_phase54.cpp"
#undef PPC64_PHASE54_EMBEDDED

namespace {
constexpr uint64_t kMulliNip58 = 0xC000000000BA0E4CULL;
constexpr uint32_t kMulliWord58 = 0x1E7E0003U;
constexpr uint64_t kPhase58ContinuationBudget = 1'000'000ULL;

uint32_t encodeMulli58(unsigned rt, unsigned ra, int16_t immediate) {
    return (static_cast<uint32_t>(OPCODE_MULLI) << 26U) |
        ((rt & 31U) << 21U) | ((ra & 31U) << 16U) |
        static_cast<uint16_t>(immediate);
}

uint64_t referenceMulli58(uint64_t source, int16_t immediate) {
    // Independent shift-and-add magnitude calculation followed by two's-
    // complement negation. Only low 64 product bits are architecturally used.
    const int32_t signedImmediate = immediate;
    uint32_t magnitude = signedImmediate < 0
        ? static_cast<uint32_t>(-signedImmediate)
        : static_cast<uint32_t>(signedImmediate);
    uint64_t product = 0;
    uint64_t addend = source;
    while (magnitude != 0U) {
        if ((magnitude & 1U) != 0U) product += addend;
        addend <<= 1U;
        magnitude >>= 1U;
    }
    return signedImmediate < 0 ? uint64_t{0} - product : product;
}

PPC64RegisterView expectedMulli58(PPC64RegisterView before, unsigned rt,
                                  unsigned ra, int16_t immediate) {
    const uint64_t source = before.gpr[ra];
    before.gpr[rt] = referenceMulli58(source, immediate);
    before.nip += 4U;
    return before;
}

void testMulliDecode58() {
    CHECK(OPCODE_MULLI == 7U);
    CHECK(encodeMulli58(19, 30, 3) == kMulliWord58);
    const auto authentic = PPC64ISAPlugin::decodeWord(kMulliWord58);
    CHECK(authentic.supported && authentic.kind == DecodedKind::MULLI);
    CHECK(authentic.rt == 19U && authentic.ra == 30U && authentic.simm == 3);
    CHECK(PPC64ISAPlugin::disassembleDecoded(authentic, kMulliNip58) ==
          "mulli r19,r30,3");

    // Every possible SI bit pattern decodes to the exact signed value.
    for (uint32_t bits = 0; bits <= 0xFFFFU; ++bits) {
        const uint32_t word = (7U << 26U) | (13U << 21U) |
            (0U << 16U) | bits;
        const auto decoded = PPC64ISAPlugin::decodeWord(word);
        const int32_t expected = bits < 0x8000U
            ? static_cast<int32_t>(bits)
            : static_cast<int32_t>(bits) - 0x10000;
        CHECK(decoded.supported && decoded.kind == DecodedKind::MULLI);
        CHECK(decoded.rt == 13U && decoded.ra == 0U &&
              decoded.simm == expected);
    }
    for (unsigned rt = 0; rt < 32U; ++rt) {
        for (unsigned ra = 0; ra < 32U; ++ra) {
            for (const int16_t si : {int16_t{-32768}, int16_t{-32767},
                    int16_t{-1}, int16_t{0}, int16_t{1}, int16_t{3},
                    int16_t{32767}}) {
                const auto d = PPC64ISAPlugin::decodeWord(
                    encodeMulli58(rt, ra, si));
                CHECK(d.supported && d.kind == DecodedKind::MULLI &&
                      d.rt == rt && d.ra == ra && d.simm == si);
            }
        }
    }
    for (const unsigned primary : {6U, 9U, 17U, 63U}) {
        const auto d = PPC64ISAPlugin::decodeWord(primary << 26U);
        CHECK(!d.supported && d.kind == DecodedKind::UNSUPPORTED);
    }
}

void testMulliExecution58() {
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {kMulliWord58}));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(cpu != nullptr && memory != nullptr);
    if (cpu == nullptr || memory == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    const auto ram = fingerprintRam(*memory);
    const auto interrupts = vm.getPPC64InterruptSnapshot();
    uint64_t seed = 0x58D00D5EED1234A7ULL;
    const std::array<uint64_t, 15> sources{
        0, 1, 2, 3, 0x7FFFFFFFFFFFFFFFULL, 0x8000000000000000ULL,
        0x8000000000000001ULL, 0xFFFFFFFFFFFFFFFFULL,
        0xFFFFFFFFFFFFFFFEULL, 0xFFFFFFFF00000000ULL,
        0x00000000FFFFFFFFULL, 0x0000000100000000ULL,
        0x4000000000000000ULL, 0xAAAAAAAAAAAAAAAAULL,
        0x5555555555555555ULL};
    const std::array<int16_t, 15> immediates{
        0, 1, 2, 3, 7, 255, 32767, -1, -2, -3, -7, -255,
        -32767, -32768, 16384};
    auto execute = [&](unsigned rt, unsigned ra, int16_t immediate,
                       uint64_t source, unsigned flags) {
        writeWord(vm.getMemory(), kEntry,
                  encodeMulli58(rt, ra, immediate));
        for (unsigned reg = 0; reg < 32U; ++reg) {
            state.gpr[reg] = seed ^
                (0x0102040810204081ULL * static_cast<uint64_t>(reg + 1U));
        }
        state.gpr[ra] = source;
        state.nip = kEntry;
        state.msr = MSR_RI | ((flags & 1U) != 0U ? MSR_SF : 0U) |
            ((flags & 2U) != 0U ? MSR_PR : 0U);
        state.cr = 0xA5B6C7D8U ^ flags;
        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 | XER_SO |
            (0x25U ^ (flags << 8U));
        const auto before = vm.getPPC64RegisterView();
        const auto expected = expectedMulli58(before, rt, ra, immediate);
        const auto cycles = vm.getCyclesExecuted();
        CHECK(vm.step() && !cpu->hasFault());
        const auto after = vm.getPPC64RegisterView();
        CHECK(sameRegisters(expected, after));
        CHECK(after.cr == before.cr && after.xer == before.xer);
        CHECK(vm.getCyclesExecuted() == cycles + 1U);
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    };

    for (unsigned rt = 0; rt < 32U; ++rt) {
        for (unsigned ra = 0; ra < 32U; ++ra) {
            for (size_t i = 0; i < immediates.size(); ++i) {
                execute(rt, ra, immediates[i], sources[(rt + ra + i) % sources.size()],
                        static_cast<unsigned>((rt + ra + i) & 3U));
            }
        }
    }
    // Explicitly exercise the destination/source alias and GPR0 operand.
    for (unsigned reg = 0; reg < 32U; ++reg) {
        execute(reg, reg, -3, 0xFEDCBA9876543211ULL ^ reg, reg & 3U);
    }
    execute(0, 0, -32768, 0x123456789ABCDEF0ULL, 3U);
    execute(31, 0, 0, 0xFFFFFFFFFFFFFFFFULL, 1U);

    for (unsigned i = 0; i < 8192U; ++i) {
        const uint64_t source = nextRandom64_54(seed);
        const int16_t immediate = static_cast<int16_t>(nextRandom64_54(seed));
        execute(i & 31U, (i >> 5U) & 31U, immediate, source, i & 3U);
    }
    writeWord(vm.getMemory(), kEntry, kMulliWord58);
    CHECK(fingerprintRam(*memory) == ram);
    CHECK(sameInterruptSnapshot43(interrupts,
                                  vm.getPPC64InterruptSnapshot()));
}

void testMulliCheckpoint58() {
    const uint32_t firstWord = encodeMulli58(0, 0, -32768);
    const uint32_t secondWord = encodeMulli58(31, 0, 3);
    VirtualMachine original(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(original, {firstWord, secondWord}));
    auto& source = dynamic_cast<PPC64ISAState&>(
        original.getPPC64ISAPlugin()->getState());
    source.gpr[0] = 0x123456789ABCDEF0ULL;
    source.msr = MSR_SF | MSR_RI;
    source.nip = kEntry;
    std::string reason;
    const auto checkpointPath = runDirectory / "mulli-checkpoint.bin";
    CHECK(VMCheckpointCodec::write(original, checkpointPath.string(),
                                   "ppc64-phase58", &reason));

    VirtualMachine restored(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(restored, {firstWord, secondWord}));
    CHECK(VMCheckpointCodec::read(restored, checkpointPath.string(),
                                  "ppc64-phase58", &reason));
    CHECK(sameRegisters(original.getPPC64RegisterView(),
                        restored.getPPC64RegisterView()));
    for (int i = 0; i < 2; ++i) {
        const auto before = original.getPPC64RegisterView();
        const auto expected = expectedMulli58(before,
            i == 0 ? 0U : 31U, 0U, i == 0 ? int16_t{-32768} : int16_t{3});
        CHECK(original.step() && restored.step());
        CHECK(sameRegisters(expected, original.getPPC64RegisterView()));
        CHECK(sameRegisters(expected, restored.getPPC64RegisterView()));
    }
}

void testAuthenticLinuxMulli58() {
    uint64_t continuationBudget = kPhase58ContinuationBudget;
    if (const char* configured =
            std::getenv("GUIDEXOS_PPC64_PHASE58_CONTINUATION_BUDGET")) {
        continuationBudget = std::stoull(configured);
    }
    const auto kernelFile = kernelPath();
    const auto fdtFile = fdtPath();
    const auto configFile = configPath();
    std::vector<uint8_t> kernel, fdt;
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
    const auto symbolsFile = runDirectory / "linux-elf-symbol-evidence.txt";
    CHECK(inspectLinuxSymbols(kernelFile, symbolsFile));
    std::ifstream symbolsStream(symbolsFile, std::ios::binary);
    std::ostringstream symbolsText;
    symbolsText << symbolsStream.rdbuf();
    LinuxElfEvidence elfEvidence;
    CHECK(parseLinuxElfEvidence(symbolsText.str(), elfEvidence));
    if (kernel.empty() || fdt.empty()) return;

    const auto root = runDirectory;
    auto replay = [&](const char* name) {
        runDirectory = root / name;
        std::error_code error;
        std::filesystem::create_directories(runDirectory, error);
        CHECK(!error);
        return runAuthenticLinux(kernel, fdt, elfEvidence,
            false, false, 0U, false, false, true, false, 0U,
            kPower9SetupEntry43, true, true, false, true, true, true, true,
            continuationBudget, true, true, true);
    };
    const auto first = replay("fresh-run-1");
    const auto second = std::getenv("GUIDEXOS_PPC64_PHASE58_SINGLE_PROBE")
        ? first : replay("fresh-run-2");
    runDirectory = root;

    for (const auto* result : {&first, &second}) {
        CHECK(result->setup && result->fdtMatches);
        CHECK(result->phase58MulliFetched && result->phase58MulliRetired);
        CHECK(result->phase58MulliRawWord == kMulliWord58);
        CHECK(result->phase58MulliDecode == "mulli r19,r30,3");
        CHECK(result->phase58MulliBefore.nip == kMulliNip58);
        CHECK(result->phase58MulliTotalBefore == 2'866'794ULL);
        CHECK(result->phase58MulliTotalAfter == 2'866'795ULL);
        auto expected = result->phase58MulliBefore;
        expected.gpr[19] = referenceMulli58(expected.gpr[30], 3);
        expected.nip += 4U;
        CHECK(sameRegisters(expected, result->phase58MulliAfter));
        CHECK(result->phase58MulliLPID == 1U);
        CHECK(result->phase58MulliCyclesAfter ==
              result->phase58MulliCyclesBefore + 1U);
        CHECK(result->phase58MulliTimebaseAfter ==
              result->phase58MulliTimebaseBefore + 1U);
        CHECK(result->phase58MulliRamBefore == result->phase58MulliRamAfter);
        CHECK(sameInterruptSnapshot43(result->phase58MulliInterruptBefore,
                                      result->phase58MulliInterruptAfter));
        CHECK(result->stopClass == "unsupported-or-invalid-instruction" ||
              result->stopClass == "continuation-budget" ||
              result->stopClass == "retirement-budget" ||
              result->stopClass == "bounded-continuation-limit");
        if (result->stopClass == "unsupported-or-invalid-instruction") {
            CHECK(!PPC64ISAPlugin::decodeWord(result->stopWord).supported);
        } else {
            CHECK(PPC64ISAPlugin::decodeWord(result->stopWord).supported);
        }
    }
    CHECK(sameRegisters(first.phase58MulliBefore, second.phase58MulliBefore));
    CHECK(sameRegisters(first.phase58MulliAfter, second.phase58MulliAfter));
    CHECK(first.phase58MulliRawWord == second.phase58MulliRawWord);
    CHECK(first.phase58MulliRamBefore == second.phase58MulliRamBefore &&
          first.phase58MulliRamAfter == second.phase58MulliRamAfter);
    CHECK(sameInterruptSnapshot43(first.phase58MulliInterruptBefore,
          second.phase58MulliInterruptBefore));
    CHECK(sameInterruptSnapshot43(first.phase58MulliInterruptAfter,
          second.phase58MulliInterruptAfter));
    CHECK(first.totalRetired == second.totalRetired &&
          first.stopNip == second.stopNip && first.stopWord == second.stopWord);
    CHECK(first.traceDigest == second.traceDigest && first.trace == second.trace);
    CHECK(sameRegisters(first.final, second.final));
    CHECK(first.finalRam == second.finalRam);
    CHECK(sameInterruptSnapshot43(first.finalInterrupts, second.finalInterrupts));
    CHECK(first.finalCycles == second.finalCycles &&
          first.finalTimebase == second.finalTimebase);

    std::ostringstream state;
    state << "authenticated_kernel_sha256=" << kernelHash
          << "\nauthenticated_config_sha256=" << configHash
          << "\nauthenticated_fdt_sha256=" << fdtHash
          << "\nNIP_before=" << hex(first.phase58MulliBefore.nip)
          << "\nword=" << wordHex(first.phase58MulliRawWord)
          << "\ndisassembly=" << first.phase58MulliDecode
          << "\nRT=r19 RA=r30 SI=3"
          << "\nRA_value=" << hex(first.phase58MulliBefore.gpr[30])
          << "\nRT_before=" << hex(first.phase58MulliBefore.gpr[19])
          << "\nexpected_RT=" << hex(referenceMulli58(
                 first.phase58MulliBefore.gpr[30], 3))
          << "\nRT_after=" << hex(first.phase58MulliAfter.gpr[19])
          << "\nCR_before=" << wordHex(first.phase58MulliBefore.cr)
          << "\nCR_after=" << wordHex(first.phase58MulliAfter.cr)
          << "\nXER_before=" << wordHex(first.phase58MulliBefore.xer)
          << "\nXER_after=" << wordHex(first.phase58MulliAfter.xer)
          << "\nMSR_before=" << hex(first.phase58MulliBefore.msr)
          << "\nMSR_after=" << hex(first.phase58MulliAfter.msr)
          << "\nLR_before=" << hex(first.phase58MulliBefore.lr)
          << "\nLR_after=" << hex(first.phase58MulliAfter.lr)
          << "\nCTR_before=" << hex(first.phase58MulliBefore.ctr)
          << "\nCTR_after=" << hex(first.phase58MulliAfter.ctr)
          << "\nNIP_after=" << hex(first.phase58MulliAfter.nip)
          << "\nretired_before=" << first.phase58MulliTotalBefore
          << "\nretired_after=" << first.phase58MulliTotalAfter
          << "\ncycles_before=" << first.phase58MulliCyclesBefore
          << "\ncycles_after=" << first.phase58MulliCyclesAfter
          << "\ntimebase_before=" << first.phase58MulliTimebaseBefore
          << "\ntimebase_after=" << first.phase58MulliTimebaseAfter
          << "\nRAM_before=" << hex(first.phase58MulliRamBefore)
          << "\nRAM_after=" << hex(first.phase58MulliRamAfter)
          << "\nLPID=" << first.phase58MulliLPID
          << "\ncontinuation_budget=" << continuationBudget
          << "\nstop_class=" << first.stopClass
          << "\nnext_frontier_status="
          << (first.stopClass == "unsupported-or-invalid-instruction"
              ? "found" : "not-reached-within-continuation-budget")
          << "\nnext_NIP=" << hex(first.stopNip)
          << "\nnext_word=" << wordHex(first.stopWord)
          << "\nnext_decode=" << first.stopDisassembly
          << "\ntotal_retired_at_stop=" << first.totalRetired
          << "\ntrace_digest=" << hex(first.traceDigest)
          << "\nfinal_RAM=" << hex(first.finalRam)
          << "\nrun2_trace_digest=" << hex(second.traceDigest)
          << "\nrun2_final_RAM=" << hex(second.finalRam) << '\n';
    auto appendFullState = [&](const char* label,
                               const PPC64RegisterView& registers) {
        for (unsigned reg = 0; reg < 32U; ++reg) {
            state << label << ".gpr" << reg << "="
                  << hex(registers.gpr[reg]) << '\n';
        }
        state << label << ".nip=" << hex(registers.nip)
              << '\n' << label << ".lr=" << hex(registers.lr)
              << '\n' << label << ".ctr=" << hex(registers.ctr)
              << '\n' << label << ".cr=" << wordHex(registers.cr)
              << '\n' << label << ".xer=" << wordHex(registers.xer)
              << '\n' << label << ".msr=" << hex(registers.msr)
              << '\n' << label << ".pidr=" << wordHex(registers.pidr)
              << '\n' << label << ".sprg1=" << hex(registers.sprg1)
              << '\n' << label << ".fscr=" << hex(registers.fscr)
              << '\n' << label << ".mmcra=" << hex(registers.mmcra)
              << '\n' << label << ".mmcr0=" << hex(registers.mmcr0)
              << '\n' << label << ".mmcr1=" << hex(registers.mmcr1)
              << '\n' << label << ".mmcr2=" << hex(registers.mmcr2)
              << '\n' << label << ".srr0=" << hex(registers.srr0)
              << '\n' << label << ".srr1=" << hex(registers.srr1)
              << '\n' << label << ".dar=" << hex(registers.dar)
              << '\n' << label << ".dsisr=" << wordHex(registers.dsisr)
              << '\n' << label << ".hsrr0=" << hex(registers.hsrr0)
              << '\n' << label << ".hsrr1=" << hex(registers.hsrr1)
              << '\n' << label << ".hdar=" << hex(registers.hdar)
              << '\n' << label << ".hdsisr=" << wordHex(registers.hdsisr)
              << '\n';
    };
    appendFullState("before", first.phase58MulliBefore);
    appendFullState("after", first.phase58MulliAfter);
    appendFullState("run2.before", second.phase58MulliBefore);
    appendFullState("run2.after", second.phase58MulliAfter);
    appendFullState("run1.final", first.final);
    appendFullState("run2.final", second.final);
    auto appendInterruptState = [&](const char* label,
                                    const PPC64VirtualInterruptSnapshot& irq) {
        state << label << ".version=" << irq.version
              << '\n' << label << ".decrementer_pending="
              << irq.decrementerPending
              << '\n' << label << ".external_pending="
              << irq.externalPending
              << '\n' << label << ".external_asserted="
              << irq.externalAsserted
              << '\n' << label << ".external_lpid=" << irq.externalLPID
              << '\n' << label << ".external_routing_profile="
              << static_cast<unsigned>(irq.externalRoutingProfile)
              << '\n' << label << ".last_delivery_source="
              << static_cast<unsigned>(irq.lastDeliverySource)
              << '\n' << label << ".last_delivery_vector="
              << hex(irq.lastDeliveryVector)
              << '\n' << label << ".last_delivery_srr0="
              << hex(irq.lastDeliverySRR0)
              << '\n' << label << ".last_delivery_lpid="
              << irq.lastDeliveryLPID
              << '\n' << label << ".delivery_count="
              << irq.deliveryCount << '\n';
    };
    appendInterruptState("run1.interrupt.before",
                         first.phase58MulliInterruptBefore);
    appendInterruptState("run1.interrupt.after",
                         first.phase58MulliInterruptAfter);
    appendInterruptState("run1.interrupt.final", first.finalInterrupts);
    appendInterruptState("run2.interrupt.before",
                         second.phase58MulliInterruptBefore);
    appendInterruptState("run2.interrupt.after",
                         second.phase58MulliInterruptAfter);
    appendInterruptState("run2.interrupt.final", second.finalInterrupts);
    CHECK(writeText(root / "mulli-authentic-state.txt", state.str()));
    CHECK(writeText(root / "continued-trace.txt", first.trace));
}
} // namespace

int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE58_RUN")) {
        runDirectory = configured;
    } else {
        runDirectory = std::filesystem::path(
            R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase58)") /
            ("run-" + std::to_string(now));
    }
    std::error_code error;
    std::filesystem::create_directories(runDirectory, error);
    CHECK(!error);
    const int start = checks;
    testMulliDecode58();
    testMulliExecution58();
    testMulliCheckpoint58();
    testAuthenticLinuxMulli58();
    const int unique = checks - start;
    focusedChecks += unique;
    CHECK(writeText(runDirectory / "focused-checks.txt",
        "phase58_unique=" + std::to_string(unique) +
        "\ncumulative_focused_checks=" +
        std::to_string(2'242'582ULL + static_cast<uint64_t>(unique)) +
        "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 58: checks=%d phase58_unique=%d cumulative=%llu failures=%d\n",
        checks, unique,
        static_cast<unsigned long long>(2'242'582ULL +
                                         static_cast<uint64_t>(unique)),
        failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
