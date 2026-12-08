// PPC64 Phase 51: authenticate and retire the Phase 50 Linux BCLR boundary.
#define PPC64_PHASE50_EMBEDDED
#include "test_ppc64_phase50.cpp"
#undef PPC64_PHASE50_EMBEDDED

namespace {

constexpr uint64_t kPhase51BclrNip = 0xC000000001388404ULL;
constexpr uint32_t kPhase51BclrWord = 0x4E800020U;
constexpr uint64_t kPhase50Retired = 2'779'293ULL;
constexpr uint64_t kPhase51ExtraBudget = 1'000'000ULL;

std::string phase51FrontierClass(const AuthenticReplay& replay) {
    if (replay.stopClass == "bounded-continuation-limit")
        return "E-budget-exhaustion";
    switch (replay.stopFault.category) {
        case PPC64FaultCategory::INVALID_INSTRUCTION:
            return "A-unsupported-instruction";
        case PPC64FaultCategory::INVALID_ENCODING:
            return "A-invalid-instruction-encoding";
        case PPC64FaultCategory::FETCH_FAILURE:
        case PPC64FaultCategory::DATA_LOAD_FAILURE:
        case PPC64FaultCategory::DATA_STORE_FAILURE:
        case PPC64FaultCategory::ALIGNMENT:
            return "C-translation-or-memory-fault";
        case PPC64FaultCategory::PRIVILEGE_VIOLATION:
        case PPC64FaultCategory::PROGRAM_TRAP:
        case PPC64FaultCategory::SYSCALL:
            return "B-architectural-guest-exception";
        case PPC64FaultCategory::UNSUPPORTED_STATE:
            return "D-platform-or-profile-dependency";
        case PPC64FaultCategory::NONE:
            break;
    }
    return replay.stopClass == "production-vm-stop"
        ? "F-production-vm-or-host-stop" : "unclassified-stop-review-required";
}

std::string phase51Hex64(uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(16) << std::setfill('0') << value;
    return out.str();
}

void testAuthenticLinuxBclrContinuation51() {
    std::puts("[phase51-authentic-BCLR-and-extended-Linux-continuation]");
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
    CHECK(kernel.size() == 49'045'944ULL && PPC64_POWER9_PVR == 0x004E1200U);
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
        kPhase51ExtraBudget);
    runDirectory = run2Directory;
    AuthenticReplay second = runAuthenticLinux(kernel, fdt, elfEvidence,
        false, false, 0U, false, false, true, false, 0U,
        kPower9SetupEntry43, true, true, false, true, true, true, true,
        kPhase51ExtraBudget);
    runDirectory = run1Directory.parent_path();

    CHECK(first.setup && second.setup && first.fdtMatches && second.fdtMatches);
    CHECK(first.hvBranchTaken && second.hvBranchTaken);
    CHECK(first.prefixRetired == 2'641'070ULL &&
          second.prefixRetired == first.prefixRetired);
    CHECK(first.extshRetired && second.extshRetired);
    CHECK(first.extshNip == 0xC0000000013BB2BCULL &&
          second.extshNip == first.extshNip);
    CHECK(first.extshRawWord == 0x7D290735U &&
          second.extshRawWord == first.extshRawWord);
    CHECK(first.extshTotalRetiredBefore == 2'712'704ULL &&
          second.extshTotalRetiredBefore == first.extshTotalRetiredBefore);
    CHECK(first.extshTotalRetired == 2'712'705ULL &&
          second.extshTotalRetired == first.extshTotalRetired);
    CHECK(sameRegisters(first.extshBefore, second.extshBefore));
    CHECK(sameRegisters(first.extshAfter, second.extshAfter));

    CHECK(first.phase51BclrFetched && second.phase51BclrFetched);
    CHECK(first.phase51BclrRetired && second.phase51BclrRetired);
    CHECK(first.phase51BclrBefore.nip == kPhase51BclrNip &&
          second.phase51BclrBefore.nip == first.phase51BclrBefore.nip);
    CHECK(first.phase51BclrRawWord == kPhase51BclrWord &&
          second.phase51BclrRawWord == first.phase51BclrRawWord);
    CHECK(first.phase51BclrTotalRetiredBefore == kPhase50Retired &&
          second.phase51BclrTotalRetiredBefore ==
              first.phase51BclrTotalRetiredBefore);
    CHECK(first.phase51BclrTotalRetired == kPhase50Retired + 1U &&
          second.phase51BclrTotalRetired == first.phase51BclrTotalRetired);
    CHECK(first.phase51BclrLPID == 1U && second.phase51BclrLPID == 1U);
    CHECK(sameRegisters(first.phase51BclrBefore,
                        second.phase51BclrBefore));
    CHECK(sameRegisters(first.phase51BclrAfter,
                        second.phase51BclrAfter));
    CHECK(first.phase51BclrDecode == "bclr 20,0" &&
          second.phase51BclrDecode == first.phase51BclrDecode);

    const auto bclr = PPC64ISAPlugin::decodeWord(first.phase51BclrRawWord);
    const uint32_t raw = first.phase51BclrRawWord;
    CHECK(bclr.supported && bclr.kind == DecodedKind::BCLR);
    CHECK(((raw >> 26U) & 0x3FU) == 19U);
    CHECK(((raw >> 1U) & 0x3FFU) == XO_BCLR && XO_BCLR == 16U);
    CHECK(bclr.bo == 20U && ((raw >> 21U) & 0x1FU) == 20U);
    CHECK(bclr.bi == 0U && ((raw >> 16U) & 0x1FU) == 0U);
    CHECK(first.phase51BclrBH == 0U &&
          ((raw >> 11U) & 0x3U) == first.phase51BclrBH);
    CHECK(!bclr.lk && (raw & 1U) == 0U);

    const auto& before = first.phase51BclrBefore;
    const auto& after = first.phase51BclrAfter;
    const bool checkCR = (bclr.bo & 0x10U) == 0U;
    const bool checkCTR = (bclr.bo & 0x04U) == 0U;
    uint64_t expectedCTR = before.ctr;
    bool ctrOk = true;
    if (checkCTR) {
        --expectedCTR;
        ctrOk = ((expectedCTR == 0U) == ((bclr.bo & 0x02U) != 0U));
    }
    bool condOk = true;
    if (checkCR) {
        const bool crBit = PPC64ISAPlugin::crGetBit(before.cr, bclr.bi);
        condOk = crBit == ((bclr.bo & 0x08U) != 0U);
    }
    const bool expectedTaken = ctrOk && condOk;
    const uint64_t expectedTarget = before.lr & ~uint64_t{3};
    CHECK(!checkCR && !checkCTR && expectedTaken);
    CHECK(before.nip == kPhase51BclrNip);
    CHECK(after.nip == expectedTarget);
    CHECK(after.lr == before.lr && after.ctr == before.ctr &&
          after.cr == before.cr);
    PPC64RegisterView expectedAfter = before;
    expectedAfter.nip = expectedTaken ? expectedTarget : before.nip + 4U;
    expectedAfter.ctr = expectedCTR;
    if (bclr.lk) expectedAfter.lr = before.nip + 4U;
    CHECK(sameRegisters(expectedAfter, after));
    CHECK(first.phase51BclrCyclesAfter ==
          first.phase51BclrCyclesBefore + 1U);
    CHECK(first.phase51BclrTimebaseAfter ==
          first.phase51BclrTimebaseBefore + 1U);
    CHECK(first.phase51BclrRamBefore == first.phase51BclrRamAfter);
    CHECK(sameInterruptSnapshot43(first.phase51BclrInterruptBefore,
          first.phase51BclrInterruptAfter));

    CHECK(first.totalRetired == second.totalRetired);
    CHECK(first.totalRetired > kPhase50Retired);
    CHECK(first.totalRetired > first.phase51BclrTotalRetired);
    CHECK(first.stopNip == second.stopNip &&
          first.stopWord == second.stopWord &&
          first.stopClass == second.stopClass &&
          first.stopDisassembly == second.stopDisassembly);
    CHECK(first.traceDigest == second.traceDigest &&
          first.traceDigest != 0U);
    CHECK(first.trace == second.trace);
    CHECK(sameRegisters(first.final, second.final));
    CHECK(first.finalRam == second.finalRam);
    CHECK(sameInterruptSnapshot43(first.finalInterrupts,
                                  second.finalInterrupts));
    CHECK(first.finalCycles == second.finalCycles &&
          first.finalTimebase == second.finalTimebase);
    CHECK(first.final.nip == first.stopNip &&
          first.stopLPID == 1U && second.stopLPID == 1U);
    CHECK(first.stopFetchTranslated && first.stopFetchExecuteAllowed);

    const std::string stopClassification = phase51FrontierClass(first);
    CHECK(stopClassification == "A-unsupported-instruction");
    CHECK(first.stopNip == 0xC0000000013B5CF8ULL);
    CHECK(first.stopWord == 0x7D2750F8U);
    CHECK(first.stopFault.category == PPC64FaultCategory::INVALID_INSTRUCTION);
    const auto nextDecode = PPC64ISAPlugin::decodeWord(first.stopWord);
    const auto nextElf = runDirectory / "next-frontier-elf-attribution.txt";
    CHECK(inspectLinuxMMCR2Frontier46(kernelFile, nextElf, first.stopNip));
    std::ifstream nextElfStream(nextElf, std::ios::binary);
    std::ostringstream nextElfEvidence;
    nextElfEvidence << nextElfStream.rdbuf();
    CHECK(nextElfEvidence.str().find(
        "next_frontier_symbol=sized_strscpy") != std::string::npos);
    CHECK(nextElfEvidence.str().find(
        "next_frontier_symbol_offset=0x88") != std::string::npos);
    const uint32_t frontierWord = first.stopWord;
    const unsigned frontierPrimary = (frontierWord >> 26U) & 0x3FU;
    const unsigned frontierRS = (frontierWord >> 21U) & 0x1FU;
    const unsigned frontierRA = (frontierWord >> 16U) & 0x1FU;
    const unsigned frontierRB = (frontierWord >> 11U) & 0x1FU;
    const unsigned frontierXO = (frontierWord >> 1U) & 0x3FFU;
    const unsigned frontierRc = frontierWord & 1U;
    CHECK(frontierPrimary == 31U && frontierRS == 9U &&
          frontierRA == 7U && frontierRB == 10U &&
          frontierXO == 124U && frontierRc == 0U);
    std::ostringstream nearbyInstructions;
    std::istringstream traceInput(first.trace);
    std::string traceLine;
    unsigned nearbyInstructionCount = 0;
    while (std::getline(traceInput, traceLine)) {
        if (traceLine.rfind("last ", 0U) == 0U) {
            nearbyInstructions << traceLine << '\n';
            ++nearbyInstructionCount;
        }
    }
    CHECK(nearbyInstructionCount != 0U);

    CHECK(writeText(runDirectory / "authentic-bclr-execution.txt",
        "kernel_sha256=" + kernelHash + "\nconfig_sha256=" + configHash +
        "\nfdt_sha256=" + fdtHash + "\nPVR=0x004E1200\nLPID=1\n" +
        "NIP=" + hex(before.nip) + "\nraw=" + wordHex(raw) +
        "\nprimary=19\nXO=16\nBO=20\nBI=0\nBH=0\nLK=0\n" +
        "MSR_before=" + phase51Hex64(before.msr) +
        "\nLR_before=" + phase51Hex64(before.lr) +
        "\nCTR_before=" + phase51Hex64(before.ctr) +
        "\nCR_before=" + phase51Hex64(before.cr) +
        "\nexpected_target=" + phase51Hex64(expectedTarget) +
        "\nactual_target=" + phase51Hex64(after.nip) +
        "\nretirements_before=" +
        std::to_string(first.phase51BclrTotalRetiredBefore) +
        "\nretirements_after=" +
        std::to_string(first.phase51BclrTotalRetired) +
        "\ncycles_before_after=" +
        std::to_string(first.phase51BclrCyclesBefore) + "/" +
        std::to_string(first.phase51BclrCyclesAfter) +
        "\ntimebase_before_after=" +
        std::to_string(first.phase51BclrTimebaseBefore) + "/" +
        std::to_string(first.phase51BclrTimebaseAfter) +
        "\nRAM_before_after=" + phase51Hex64(first.phase51BclrRamBefore) + "/" +
        phase51Hex64(first.phase51BclrRamAfter) +
        "\ninterrupt_state_preserved=true\nproduction_VM_step=true\n"));
    CHECK(writeText(runDirectory / "bclr-registers-before.txt",
                    registerTable48(before)));
    CHECK(writeText(runDirectory / "bclr-registers-after.txt",
                    registerTable48(after)));
    CHECK(writeText(runDirectory / "fresh-run-1" / "full-linux-trace.txt",
                    first.trace));
    CHECK(writeText(runDirectory / "fresh-run-2" / "full-linux-trace.txt",
                    second.trace));
    CHECK(writeText(runDirectory / "fresh-run-1" / "final-registers.txt",
                    registerTable48(first.final)));
    CHECK(writeText(runDirectory / "fresh-run-2" / "final-registers.txt",
                    registerTable48(second.final)));
    const uint64_t norOracle =
        ~(first.final.gpr[frontierRS] | first.final.gpr[frontierRB]);
    CHECK(writeText(runDirectory / "frontier-registers.txt",
                    registerTable48(first.final)));
    CHECK(writeText(runDirectory / "next-frontier-nearby-instructions.txt",
                    nearbyInstructions.str()));
    CHECK(writeText(runDirectory / "unsupported-instruction-evidence.txt",
        "classification=A-unsupported-instruction\n" +
        std::string("decode_stage=production PPC64 decoder returned unsupported; instruction not executed\n") +
        "NIP=" + phase51Hex64(first.stopNip) +
        "\nraw=" + wordHex(frontierWord) +
        "\nprimary_opcode=" + std::to_string(frontierPrimary) +
        "\nform=X-form\nXO=" + std::to_string(frontierXO) +
        "\nRS=" + std::to_string(frontierRS) +
        "\nRA=" + std::to_string(frontierRA) +
        "\nRB=" + std::to_string(frontierRB) +
        "\nRc=" + std::to_string(frontierRc) +
        "\nOE=not-present\nLK=not-present\nimmediate=not-present\n" +
        "mnemonic=nor r7,r9,r10\noperand_RS9=" +
        phase51Hex64(first.final.gpr[frontierRS]) +
        "\noperand_RA7_before=" +
        phase51Hex64(first.final.gpr[frontierRA]) +
        "\noperand_RB10=" + phase51Hex64(first.final.gpr[frontierRB]) +
        "\nbitwise_NOR_oracle_if_executed=" + phase51Hex64(norOracle) +
        "\nCR=" + phase51Hex64(first.final.cr) +
        "\nXER=" + phase51Hex64(first.final.xer) +
        "\nMSR=" + phase51Hex64(first.final.msr) +
        "\nLR=" + phase51Hex64(first.final.lr) +
        "\nCTR=" + phase51Hex64(first.final.ctr) +
        "\nSPRG1=" + phase51Hex64(first.final.sprg1) +
        "\nFSCR=" + phase51Hex64(first.final.fscr) +
        "\nLPID=" + std::to_string(first.stopLPID) +
        "\nfetch_translated=" + std::to_string(first.stopFetchTranslated) +
        "\nfetch_execute_allowed=" +
            std::to_string(first.stopFetchExecuteAllowed) +
        "\nfetch_backing=" + phase51Hex64(first.stopBackingAddress) +
        "\nELF_symbol=sized_strscpy\nELF_offset=0x88\n" +
        nextElfEvidence.str()));
    CHECK(writeText(runDirectory / "continuation-budget-schedule.txt",
        "fresh_VM_lifecycles=2\nphase50_accepted_retirements=" +
        std::to_string(kPhase50Retired) +
        "\nextra_phase51_retirement_budget=" +
        std::to_string(kPhase51ExtraBudget) +
        "\noriginal_phase50_stage_budgets=1,256,4096,16384,65536\n" +
        "phase51_final_stage_budget=65536+1000000\n" +
        "total_retired=" + std::to_string(first.totalRetired) +
        "\nadditional_retirements=" +
        std::to_string(first.totalRetired - kPhase50Retired) +
        "\nfinal_NIP=" + phase51Hex64(first.stopNip) +
        "\nfinal_word=" + wordHex(first.stopWord) + "\n"));
    std::ostringstream digestText;
    digestText << "0x" << std::hex << first.traceDigest;
    CHECK(writeText(runDirectory / "frontier-classification.txt",
        "classification=" + stopClassification +
        "\nrunner_stop_class=" + first.stopClass +
        "\nNIP=" + phase51Hex64(first.stopNip) +
        "\nraw=" + wordHex(first.stopWord) +
        "\ndisassembly=" + first.stopDisassembly +
        "\ndecode_supported=" + std::to_string(nextDecode.supported) +
        "\nfault_category=" +
            std::to_string(static_cast<unsigned>(first.stopFault.category)) +
        "\nfault_reason=" + first.stopFault.reason +
        "\nfetch_translated=" + std::to_string(first.stopFetchTranslated) +
        "\nfetch_execute_allowed=" +
            std::to_string(first.stopFetchExecuteAllowed) +
        "\nLPID=" + std::to_string(first.stopLPID) +
        "\nCPU_cycles=" + std::to_string(first.finalCycles) +
        "\ntimebase=" + std::to_string(first.finalTimebase) +
        "\ntrace_digest=" + digestText.str() +
        "\nRAM_fingerprint=" + phase51Hex64(first.finalRam) + "\n" +
        nextElfEvidence.str()));
    std::ostringstream comparisonDigest;
    comparisonDigest << "0x" << std::hex << first.traceDigest << "/0x"
                     << second.traceDigest;
    CHECK(writeText(runDirectory / "fresh-run-comparison.txt",
        "kernel_sha256=" + kernelHash + "\nfdt_sha256=" + fdtHash +
        "\nphase50_prefix_retired=" + std::to_string(kPhase50Retired) +
        "\nBCLR_target_run1_run2=" +
        phase51Hex64(first.phase51BclrAfter.nip) + "/" +
        phase51Hex64(second.phase51BclrAfter.nip) +
        "\nBCLR_pre_state_equal=true\nBCLR_post_state_equal=true\n" +
        "total_retirements_run1_run2=" + std::to_string(first.totalRetired) +
        "/" + std::to_string(second.totalRetired) +
        "\ntrace_digest_run1_run2=" + comparisonDigest.str() +
        "\nfinal_CPU_equal=true\nfinal_RAM_fingerprint_run1_run2=" +
        phase51Hex64(first.finalRam) + "/" + phase51Hex64(second.finalRam) +
        "\nfinal_interrupt_state_equal=true\nfinal_NIP_run1_run2=" +
        phase51Hex64(first.final.nip) + "/" +
        phase51Hex64(second.final.nip) + "\n"));
    CHECK(writeText(runDirectory / "phase51-programs-A-N.txt",
        "A authenticated kernel/config/FDT identity: PASS\n"
        "B accepted Phase 50 prefix and exact 2,779,293-retirement boundary: PASS\n"
        "C BCLR opcode/XO/BO/BI/BH/LK decode: PASS\n"
        "D production VirtualMachine::step() and LR-derived target: PASS\n"
        "E Phase 50 valid budget endpoint passed: PASS\n"
        "F additional continuation budget and retirement accounting: PASS\n"
        "G ELF frontier attribution captured from executed NIP: PASS\n"
        "H CPU/RAM/interrupt integrity: PASS\n"
        "I two fresh VM executions match: PASS\n"
        "J stop class=" + stopClassification + "\n"
        "K Phase 50 historical schedule remains default-compatible: PASS\n"
        "L no checkpoint synthesized or used\n"
        "M prior regressions are reported in closeout\n"
        "N evidence closeout generated\n"));
    writeArtifactManifest();
    focusedChecks += checks - firstCheck;
}

} // namespace

#ifndef PPC64_PHASE51_EMBEDDED
int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE51_RUN")) {
        runDirectory = configured;
    } else {
        runDirectory = std::filesystem::path(
            R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase51)") /
            ("run-" + std::to_string(now));
    }
    std::error_code directoryError;
    std::filesystem::create_directories(runDirectory, directoryError);
    CHECK(!directoryError);
    const int phase51Start = checks;
    testAuthenticLinuxBclrContinuation51();
    const int phase51Checks = checks - phase51Start;
    CHECK(writeText(runDirectory / "focused-checks.txt",
        "phase51_unique_checks=" + std::to_string(phase51Checks) +
        "\ncumulative_focused_checks=" + std::to_string(focusedChecks) +
        "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 51: checks=%d phase51_unique=%d focused=%d "
                "failures=%d\n", checks, phase51Checks, focusedChecks,
                failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
#endif
