// PPC64 Phase 55: MFCR, XFX decoding and authenticated Linux continuation.
#define PPC64_PHASE54_EMBEDDED
#include "test_ppc64_phase54.cpp"
#undef PPC64_PHASE54_EMBEDDED

namespace {
constexpr uint64_t kMfcrNip55 = 0xC000000000721C68ULL;
constexpr uint32_t kMfcrWord55 = 0x7D600026U;

uint32_t mfcrWord55(unsigned rt, unsigned fxm = 0, unsigned bit20 = 0,
                    unsigned bit31 = 0, unsigned bit11 = 0) {
    return (31U << 26U) | ((rt & 31U) << 21U) | ((bit11 & 1U) << 20U) |
        ((fxm & 255U) << 12U) | ((bit20 & 1U) << 11U) | (19U << 1U) |
        (bit31 & 1U);
}

uint64_t referenceMfcr55(uint32_t cr) { return static_cast<uint64_t>(cr); }

void testMfcrDecoder55() {
    const int start = checks;
    std::puts("[phase55-A-B-I-L XFX decoder and isolation]");
    CHECK(mfcrWord55(11) == kMfcrWord55);
    const auto d = PPC64ISAPlugin::decodeWord(kMfcrWord55);
    CHECK(d.supported && d.kind == DecodedKind::MFCR && d.opcode == 31U &&
          d.rt == 11U && !d.l);
    CHECK(PPC64ISAPlugin::disassembleDecoded(d, kMfcrNip55) == "mfcr r11");
    CHECK((kMfcrWord55 >> 26U) == 31U && ((kMfcrWord55 >> 20U) & 1U) == 0U &&
          ((kMfcrWord55 >> 12U) & 255U) == 0U &&
          ((kMfcrWord55 >> 11U) & 1U) == 0U &&
          ((kMfcrWord55 >> 1U) & 1023U) == 19U && (kMfcrWord55 & 1U) == 0U);
    for (unsigned rt = 0; rt < 32; ++rt)
        for (unsigned fxm = 0; fxm < 256; ++fxm)
            for (unsigned b20 = 0; b20 < 2; ++b20)
                for (unsigned b31 = 0; b31 < 2; ++b31) {
                    const auto a = PPC64ISAPlugin::decodeWord(mfcrWord55(rt, fxm, b20, b31));
                    CHECK(a.supported && a.kind == DecodedKind::MFCR && a.rt == rt);
                    const auto b = PPC64ISAPlugin::decodeWord(mfcrWord55(rt, fxm, b20, b31, 1));
                    CHECK(b.supported && b.kind == DecodedKind::MFOCRF &&
                          b.rt == rt && b.fxm == fxm);
                }
    for (unsigned xo : {144U, 339U, 467U, 83U, 0U, 32U, 143U, 20U}) {
        const auto n = PPC64ISAPlugin::decodeWord((31U << 26U) | (3U << 21U) |
                                                  (1U << 20U) | (xo << 1U));
        CHECK(n.kind != DecodedKind::MFCR);
    }
    const auto mt = PPC64ISAPlugin::decodeWord((31U << 26U) | (3U << 21U) |
                                                (1U << 20U) | (0x80U << 12U) | (144U << 1U));
    CHECK(mt.supported && mt.kind == DecodedKind::MTOCRF);
    CHECK(writeText(runDirectory / "mfcr-decoder.txt",
        "word=0x7d600026 primary=31 RT=11 bit11=0 FXM=0 bit20=0 XO=19 bit31=0\n"
        "Bit 11 selects MFOCRF when set. Slash fields 12–19, 20 and 31 are ignored.\n"
        "All RT, FXM, bit20 and bit31 combinations tested with both bit11 values.\n"));
    focusedChecks += checks - start;
}

void testMfcrTransfer55() {
    const int start = checks;
    std::puts("[phase55-C-H-J-K CR transfer and architectural state]");
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {kMfcrWord55}));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* mem = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(cpu != nullptr && mem != nullptr);
    if (!cpu || !mem) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    const auto ram = fingerprintRam(*mem);
    const auto interrupts = vm.getPPC64InterruptSnapshot();
    const auto fdt = vm.getPPC64FDT();
    const bool mmu = mem->IsMMUEnabled();
    std::ostringstream rows;
    rows << "rt,cr,expected,actual,mode\n";
    unsigned ordinal = 0;
    auto run = [&](uint32_t cr, unsigned rt, unsigned fxm, unsigned mode) {
        writeWord(vm.getMemory(), kEntry, mfcrWord55(rt, fxm, mode & 1U, (mode >> 1U) & 1U));
        state.msr = MSR_RI | ((mode & 1U) ? MSR_SF : 0U) |
            ((mode & 2U) ? MSR_PR : 0U);
        state.cr = cr;
        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 |
            ((ordinal & 1U) ? XER_SO : 0U) | 0x25U;
        for (unsigned r = 0; r < 32; ++r)
            state.gpr[r] = 0x1234567800000000ULL ^ (uint64_t(r) << 40U) ^ ordinal;
        const uint64_t initial[] = {0xFFFFFFFFFFFFFFFFULL, 0xAAAAAAAAAAAAAAAAULL,
            0x8000000000000000ULL, 0x1234567800000000ULL};
        state.gpr[rt] = initial[ordinal & 3U];
        state.nip = kEntry;
        const auto before = vm.getPPC64RegisterView();
        auto expected = before;
        expected.gpr[rt] = referenceMfcr55(cr);
        expected.nip += 4U;
        const auto cycles = vm.getCyclesExecuted();
        const auto tb = vm.getPPC64Timebase();
        const bool ok = vm.step();
        const auto after = vm.getPPC64RegisterView();
        CHECK(ok && !cpu->hasFault());
        CHECK(sameRegisters(expected, after));
        CHECK(after.gpr[rt] == referenceMfcr55(cr) && after.cr == cr);
        CHECK(vm.getCyclesExecuted() == cycles + 1U && vm.getPPC64Timebase() == tb + 1U);
        rows << rt << ',' << wordHex(cr) << ',' << hex(expected.gpr[rt]) << ','
             << hex(after.gpr[rt]) << ',' << mode << '\n';
        ++ordinal;
    };
    for (uint32_t cr : {0U, 0xFFFFFFFFU, 0x80000000U, 1U, 0x12345678U,
                        0xA1B2C3D4U, 0x84000484U, 0xFU})
        for (unsigned mode = 0; mode < 4; ++mode) run(cr, 11, 0, mode);
    for (unsigned bit = 0; bit < 32; ++bit) run(uint32_t{1} << bit, bit, 0, bit & 3U);
    for (unsigned field = 0; field < 8; ++field)
        for (unsigned nibble = 0; nibble < 16; ++nibble)
            for (uint32_t background : {0U, 0xA1B2C3D4U}) {
                const unsigned shift = 28U - 4U * field;
                const uint32_t cr = (background & ~(15U << shift)) | (nibble << shift);
                run(cr, field, 0xA5U, field & 3U);
            }
    for (unsigned rt = 0; rt < 32; ++rt)
        for (unsigned mode = 0; mode < 4; ++mode)
            run(0xA1B2C3D4U, rt, 255U, mode);
    uint32_t seed = 0xC001D00DU;
    for (unsigned i = 0; i < 256; ++i) {
        seed ^= seed << 13U; seed ^= seed >> 17U; seed ^= seed << 5U;
        run(seed, i & 31U, i & 255U, i & 3U);
    }
    writeWord(vm.getMemory(), kEntry, kMfcrWord55);
    CHECK(fingerprintRam(*mem) == ram);
    CHECK(sameInterruptSnapshot43(interrupts, vm.getPPC64InterruptSnapshot()));
    CHECK(vm.getPPC64FDT() == fdt && mem->IsMMUEnabled() == mmu);
    CHECK(PPC64ISAState::v11Size() == STATE_SIZE_V11);
    CHECK(writeText(runDirectory / "mfcr-transfer-matrix.csv", rows.str()));
    focusedChecks += checks - start;
}

void testMfcrIsolation55() {
    const int start = checks;
    VirtualMachine a(kRamSize, 1U, "PPC64", platformConfig());
    VirtualMachine b(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(a, {mfcrWord55(0)}));
    CHECK(prepareProgram(b, {mfcrWord55(31)}));
    auto* ac = a.getPPC64ISAPlugin(); auto* bc = b.getPPC64ISAPlugin();
    CHECK(ac && bc);
    if (ac && bc) {
        auto& as = dynamic_cast<PPC64ISAState&>(ac->getState());
        auto& bs = dynamic_cast<PPC64ISAState&>(bc->getState());
        as.cr = 0x80000000U; bs.cr = 0x12345678U;
        as.msr = bs.msr = MSR_SF | MSR_RI;
        CHECK(a.step() && b.step());
        CHECK(a.getPPC64RegisterView().gpr[0] == 0x80000000ULL);
        CHECK(b.getPPC64RegisterView().gpr[31] == 0x12345678ULL);
        CHECK(as.cr == 0x80000000U && bs.cr == 0x12345678U);
    }
    VirtualMachine hv(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(hv.init());
    auto* hc = hv.getPPC64ISAPlugin();
    CHECK(hc != nullptr);
    if (hc) {
        std::string reason;
        CHECK(hc->configureHypervisorMemory(hv.getMemory(), 0U, 0x1000U, reason));
        writeWord(hv.getMemory(), 0x100U, mfcrWord55(3));
        auto& hs = dynamic_cast<PPC64ISAState&>(hc->getState());
        hs.msr = MSR_SF | MSR_HV | MSR_RI; hs.cr = 0xFEDCBA98U;
        hc->setPC(0x100U);
        CHECK(hv.step() && hv.getPPC64RegisterView().gpr[3] == 0xFEDCBA98ULL);
        CHECK((hv.getPPC64RegisterView().msr & MSR_HV) != 0U);
    }
    VirtualMachine lp(kLinuxRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(lp, {mfcrWord55(3)}));
    std::shared_ptr<PPC64PartitionContext> context;
    std::string reason;
    CHECK(configureLinuxPartition(lp, context, reason));
    auto* pc = lp.getPPC64ISAPlugin();
    CHECK(pc && pc->getActiveLPID() == 1U);
    if (pc) {
        auto& ps = dynamic_cast<PPC64ISAState&>(pc->getState());
        ps.msr = MSR_SF | MSR_RI; ps.cr = 0x84000484U; pc->setPC(kEntry);
        CHECK(lp.step() && lp.getPPC64RegisterView().gpr[3] == 0x84000484ULL);
        CHECK(pc->getActiveLPID() == 1U);
    }
    focusedChecks += checks - start;
}

void testAuthenticMfcr55() {
    const int start = checks;
    std::puts("[phase55-M-N authenticated Linux MFCR and continuation]");
    const auto kp = kernelPath(), cp = configPath(), fp = fdtPath();
    std::vector<uint8_t> kernel, fdt;
    CHECK(readFile(kp, kernel) && readFile(fp, fdt));
    CHECK(verifyLinuxArtifact(kp, runDirectory / "artifact-verification.txt"));
    std::string kh, ch, fh;
    CHECK(sha256File(kp, runDirectory / "kernel-sha256.txt", kh));
    CHECK(sha256File(cp, runDirectory / "config-sha256.txt", ch));
    CHECK(sha256File(fp, runDirectory / "fdt-sha256.txt", fh));
    CHECK(kh == "c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd");
    CHECK(ch == "592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa");
    CHECK(fh == "780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37");
    const auto sym = runDirectory / "linux-elf-symbol-evidence.txt";
    CHECK(inspectLinuxSymbols(kp, sym));
    std::ifstream sf(sym, std::ios::binary); std::ostringstream st; st << sf.rdbuf();
    LinuxElfEvidence elf;
    CHECK(parseLinuxElfEvidence(st.str(), elf));
    if (kernel.empty() || fdt.empty()) return;
    const auto root = runDirectory;
    auto replay = [&](const char* name) {
        runDirectory = root / name;
        std::error_code ec; std::filesystem::create_directories(runDirectory, ec);
        CHECK(!ec);
        return runAuthenticLinux(kernel, fdt, elf, false, false, 0U, false,
            false, true, false, 0xC000000000BA0DB0ULL, kPower9SetupEntry43, true, true, false,
            true, true, true, true, 1'000'000ULL, true);
    };
    const auto a = replay("fresh-run-1");
    const auto b = replay("fresh-run-2");
    runDirectory = root;
    for (const auto* r : {&a, &b}) {
        CHECK(r->setup && r->fdtMatches && r->phase52NorRetired &&
              r->phase53DivwRetired && r->phase54MullwRetired);
        CHECK(r->phase55EntrySeen && r->phase55Entry.nip == kMfcrNip55 - 0x10U);
        CHECK(r->phase55MfcrFetched && r->phase55MfcrRetired &&
              r->phase55Word == kMfcrWord55 && r->phase55MfcrTotalBefore == 2863871ULL);
        auto expected = r->phase55Before;
        expected.gpr[11] = referenceMfcr55(expected.cr); expected.nip += 4;
        CHECK(sameRegisters(expected, r->phase55After));
        CHECK(r->phase55LPID == 1U && r->phase55After.nip == kMfcrNip55 + 4);
        CHECK(r->phase55RamBefore == r->phase55RamAfter);
        CHECK(sameInterruptSnapshot43(r->phase55InterruptBefore, r->phase55InterruptAfter));
        CHECK(r->phase55CyclesAfter == r->phase55CyclesBefore + 1 &&
              r->phase55TimeAfter == r->phase55TimeBefore + 1);
        CHECK(r->phase55Preceding.size() >= 32 && r->phase55Following.size() >= 16);
        CHECK(r->totalRetired > 2863872ULL && r->stopNip != kMfcrNip55);
    }
    CHECK(sameRegisters(a.phase55Before, b.phase55Before));
    CHECK(sameRegisters(a.phase55After, b.phase55After));
    CHECK(a.phase55Preceding == b.phase55Preceding && a.phase55Following == b.phase55Following);
    CHECK(a.totalRetired == b.totalRetired && a.stopNip == b.stopNip &&
          a.stopWord == b.stopWord && a.stopClass == b.stopClass);
    CHECK(a.traceDigest == b.traceDigest && a.trace == b.trace);
    CHECK(a.stopClass == "explicit-authentic-frontier" &&
          (a.stopWord >> 26U) == 31U && ((a.stopWord >> 20U) & 1U) == 1U &&
          ((a.stopWord >> 1U) & 1023U) == 19U);
    CHECK(PPC64ISAPlugin::decodeWord(a.stopWord).kind == DecodedKind::MFOCRF);
    bool storedCr = false;
    for (size_t i = 0; i < a.phase55Following.size(); ++i) {
        if (a.phase55Following[i].find("instruction=stw r11,8(r1)") != std::string::npos) {
            storedCr = a.phase55FollowingStates[i].gpr[11] ==
                referenceMfcr55(a.phase55Before.cr);
        }
    }
    CHECK(storedCr);
    CHECK(sameRegisters(a.final, b.final) && a.finalRam == b.finalRam);
    CHECK(sameInterruptSnapshot43(a.finalInterrupts, b.finalInterrupts));
    CHECK(a.finalCycles == b.finalCycles && a.finalTimebase == b.finalTimebase);
    CHECK(inspectLinuxMMCR2Frontier46(kp, root / "memblock-elf-disassembly.txt", kMfcrNip55));
    CHECK(inspectLinuxMMCR2Frontier46(kp, root / "next-frontier-elf-disassembly.txt", a.stopNip));
    std::ostringstream stopTrace;
    for (const auto& line : a.phase55StopPreceding) stopTrace << line << '\n';
    CHECK(writeText(root / "next-frontier-preceding.txt", stopTrace.str()));
    std::ostringstream report;
    report << "function_entry=" << hex(a.phase55Entry.nip)
        << "\nentry_r3=" << hex(a.phase55Entry.gpr[3])
        << "\nentry_r4=" << hex(a.phase55Entry.gpr[4])
        << "\nentry_r5=" << hex(a.phase55Entry.gpr[5])
        << "\nentry_r6=" << hex(a.phase55Entry.gpr[6])
        << "\nentry_r7=" << hex(a.phase55Entry.gpr[7])
        << "\nNIP=" << hex(kMfcrNip55) << "\nword=" << wordHex(a.phase55Word)
        << "\nCR_before=" << wordHex(a.phase55Before.cr)
        << "\nR11_before=" << hex(a.phase55Before.gpr[11])
        << "\nR11_expected=" << hex(referenceMfcr55(a.phase55Before.cr))
        << "\nR11_after=" << hex(a.phase55After.gpr[11])
        << "\nCR_after=" << wordHex(a.phase55After.cr)
        << "\nXER_before=" << wordHex(a.phase55Before.xer)
        << "\nXER_after=" << wordHex(a.phase55After.xer)
        << "\nMSR=" << hex(a.phase55Before.msr) << "\nLR=" << hex(a.phase55Before.lr)
        << "\nCTR=" << hex(a.phase55Before.ctr) << "\nSPRG1=" << hex(a.phase55Before.sprg1)
        << "\nFSCR=" << hex(a.phase55Before.fscr) << "\nLPID=" << a.phase55LPID
        << "\nstop_fault_category=" << static_cast<unsigned>(a.stopFault.category)
        << "\nstop_fault_reason=" << a.stopFault.reason
        << "\nfetch_translated=" << a.stopFetchTranslated
        << "\nfetch_execute_allowed=" << a.stopFetchExecuteAllowed
        << "\nfinal_CR=" << wordHex(a.final.cr) << "\nfinal_XER=" << wordHex(a.final.xer)
        << "\nfinal_MSR=" << hex(a.final.msr) << "\nfinal_LR=" << hex(a.final.lr)
        << "\nfinal_CTR=" << hex(a.final.ctr) << "\nfinal_SPRG1=" << hex(a.final.sprg1)
        << "\nfinal_LPID=" << a.stopLPID
        << "\nnext_primary=" << ((a.stopWord >> 26U) & 63U)
        << "\nnext_RT=" << ((a.stopWord >> 21U) & 31U)
        << "\nnext_bit11=" << ((a.stopWord >> 20U) & 1U)
        << "\nnext_FXM=" << ((a.stopWord >> 12U) & 255U)
        << "\nnext_XO=" << ((a.stopWord >> 1U) & 1023U)
        << "\nnext_bit31=" << (a.stopWord & 1U)
        << "\npost_NIP=" << hex(a.phase55After.nip)
        << "\nretired_before=" << a.phase55MfcrTotalBefore
        << "\ntotal_retired=" << a.totalRetired << "\nlast_retired_NIP=" << hex(a.lastSuccessfulNip)
        << "\nnext_NIP=" << hex(a.stopNip) << "\nnext_word=" << wordHex(a.stopWord)
        << "\nnext_decode=" << a.stopDisassembly << "\nstop_class=" << a.stopClass
        << "\ntrace_digest=" << hex(a.traceDigest) << "\nRAM=" << hex(a.finalRam)
        << "\nsecond_trace_digest=" << hex(b.traceDigest) << "\nsecond_RAM=" << hex(b.finalRam)
        << "\nsecond_total=" << b.totalRetired << '\n';
    CHECK(writeText(root / "mfcr-authentic-state.txt", report.str()));
    std::ostringstream pre, post;
    for (const auto& line : a.phase55Preceding) pre << line << '\n';
    for (const auto& line : a.phase55Following) post << line << '\n';
    CHECK(writeText(root / "memblock-preceding.txt", pre.str()));
    CHECK(writeText(root / "memblock-following.txt", post.str()));
    CHECK(writeText(root / "continued-trace.txt", a.trace));
    CHECK(writeText(root / "two-run-comparison.txt",
        "Compared full CPU views, interrupt snapshots, RAM fingerprints, trace and retirement counts.\n"
        "run1=" + hex(a.traceDigest) + "\nrun2=" + hex(b.traceDigest) + "\n"));
    focusedChecks += checks - start;
}
} // namespace

int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE55_RUN")) runDirectory = configured;
    else runDirectory = std::filesystem::path(R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase55)") /
        ("run-" + std::to_string(now));
    std::error_code ec; std::filesystem::create_directories(runDirectory, ec); CHECK(!ec);
    const int start = checks;
    testMfcrDecoder55(); testMfcrTransfer55(); testMfcrIsolation55(); testAuthenticMfcr55();
    const int unique = checks - start;
    CHECK(writeText(runDirectory / "focused-checks.txt", "phase55_unique=" +
        std::to_string(unique) + "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 55: checks=%d phase55_unique=%d failures=%d\n", checks, unique, failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
