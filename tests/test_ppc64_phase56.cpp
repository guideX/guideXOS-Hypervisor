// PPC64 Phase 56: MFOCRF and authenticated Linux continuation.
#define PPC64_PHASE54_EMBEDDED
#include "test_ppc64_phase54.cpp"
#undef PPC64_PHASE54_EMBEDDED

namespace {
constexpr uint64_t kMfocrfNip56 = 0xC000000000BA0DB0ULL;
constexpr uint32_t kMfocrfWord56 = 0x7D708026U;

uint32_t mfocrfWord56(unsigned rt, unsigned fxm, unsigned bit20 = 0,
                       unsigned bit31 = 0, unsigned selector = 1) {
    return (31U << 26U) | ((rt & 31U) << 21U) | ((selector & 1U) << 20U) |
        ((fxm & 255U) << 12U) | ((bit20 & 1U) << 11U) | (19U << 1U) | (bit31 & 1U);
}

// Independent table of architectural field positions, expressed as masks.
uint64_t referenceMfocrf56(uint32_t cr, uint8_t fxm, uint64_t oldRt) {
    constexpr uint32_t masks[] = {0xF0000000U, 0x0F000000U, 0x00F00000U, 0x000F0000U,
                                   0x0000F000U, 0x00000F00U, 0x000000F0U, 0x0000000FU};
    for (unsigned i = 0; i < 8; ++i)
        if (fxm == (0x80U >> i)) return static_cast<uint64_t>(cr & masks[i]);
    return oldRt;
}

void testDecoder56() {
    const int start = checks;
    std::puts("[phase56-XFX decoder and controls]");
    CHECK(mfocrfWord56(11, 8) == kMfocrfWord56);
    const auto authentic = PPC64ISAPlugin::decodeWord(kMfocrfWord56);
    CHECK(authentic.supported && authentic.kind == DecodedKind::MFOCRF &&
          authentic.rt == 11 && authentic.l && authentic.fxm == 8);
    CHECK(PPC64ISAPlugin::disassembleDecoded(authentic, kMfocrfNip56) == "mfocrf r11,0x08");
    for (unsigned rt = 0; rt < 32; ++rt)
        for (unsigned fxm = 0; fxm < 256; ++fxm)
            for (unsigned slash = 0; slash < 4; ++slash) {
                auto d = PPC64ISAPlugin::decodeWord(mfocrfWord56(rt, fxm, slash & 1U, slash >> 1U));
                CHECK(d.supported && d.kind == DecodedKind::MFOCRF && d.rt == rt && d.fxm == fxm);
                auto m = PPC64ISAPlugin::decodeWord(mfocrfWord56(rt, fxm, slash & 1U, slash >> 1U, 0));
                CHECK(m.supported && m.kind == DecodedKind::MFCR && m.rt == rt);
            }
    for (unsigned xo : {0U, 20U, 32U, 83U, 144U, 339U, 467U}) {
        const auto d = PPC64ISAPlugin::decodeWord((31U << 26U) | (1U << 20U) | (xo << 1U));
        CHECK(d.kind != DecodedKind::MFOCRF);
    }
    CHECK(!PPC64ISAPlugin::decodeWord(0U).supported);
    focusedChecks += checks - start;
}

void testTransfer56() {
    const int start = checks;
    std::puts("[phase56-field selection, undefined masks and state]");
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {kMfocrfWord56}));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* mem = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(cpu && mem);
    if (!cpu || !mem) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    const auto ram = fingerprintRam(*mem);
    const auto interrupts = vm.getPPC64InterruptSnapshot();
    const auto fdt = vm.getPPC64FDT();
    const auto mmu = mem->IsMMUEnabled();
    unsigned ordinal = 0;
    std::ostringstream rows;
    rows << "rt,fxm,cr,old_rt,expected,actual\n";
    auto run = [&](uint32_t cr, unsigned rt, unsigned fxm, unsigned mode) {
        writeWord(vm.getMemory(), kEntry, mfocrfWord56(rt, fxm, mode & 1U, (mode >> 1U) & 1U));
        state.msr = MSR_RI | ((mode & 1U) ? MSR_SF : 0U) | ((mode & 2U) ? MSR_PR : 0U);
        state.cr = cr;
        state.xer = XER_CA | XER_CA32 | XER_OV | XER_OV32 | XER_SO | 0x25U;
        for (unsigned r = 0; r < 32; ++r)
            state.gpr[r] = 0xFEDCBA9800000000ULL ^ (uint64_t(r) << 40U) ^ ordinal;
        state.nip = kEntry;
        const auto before = vm.getPPC64RegisterView();
        auto expected = before;
        expected.gpr[rt] = referenceMfocrf56(cr, static_cast<uint8_t>(fxm), before.gpr[rt]);
        expected.nip += 4U;
        const auto cycles = vm.getCyclesExecuted(), tb = vm.getPPC64Timebase();
        const bool ok = vm.step();
        const auto after = vm.getPPC64RegisterView();
        CHECK(ok && !cpu->hasFault());
        CHECK(sameRegisters(expected, after));
        CHECK(after.gpr[rt] == expected.gpr[rt] && after.cr == cr && after.xer == before.xer);
        CHECK(vm.getCyclesExecuted() == cycles + 1U && vm.getPPC64Timebase() == tb + 1U);
        if (ordinal < 1024)
            rows << rt << ',' << fxm << ',' << wordHex(cr) << ',' << hex(before.gpr[rt])
                 << ',' << hex(expected.gpr[rt]) << ',' << hex(after.gpr[rt]) << '\n';
        ++ordinal;
    };
    for (unsigned field = 0; field < 8; ++field)
        for (unsigned nibble = 0; nibble < 16; ++nibble)
            for (uint32_t background : {0U, 0xFFFFFFFFU, 0xA1B2C3D4U})
                for (unsigned rt = 0; rt < 32; ++rt) {
                    const unsigned shift = 28U - 4U * field;
                    const uint32_t cr = (background & ~(15U << shift)) | (nibble << shift);
                    run(cr, rt, 0x80U >> field, rt & 3U);
                }
    for (unsigned fxm = 0; fxm < 256; ++fxm) {
        if (fxm && !(fxm & (fxm - 1U))) continue;
        for (uint32_t cr : {0U, 0xFFFFFFFFU, 0x12345678U})
            run(cr, fxm & 31U, fxm, fxm & 3U);
    }
    uint32_t seed = 0xC001D00DU;
    for (unsigned i = 0; i < 1024; ++i) {
        seed ^= seed << 13U; seed ^= seed >> 17U; seed ^= seed << 5U;
        run(seed, i & 31U, 0x80U >> ((seed >> 8U) & 7U), i & 3U);
    }
    writeWord(vm.getMemory(), kEntry, kMfocrfWord56);
    CHECK(fingerprintRam(*mem) == ram);
    CHECK(sameInterruptSnapshot43(interrupts, vm.getPPC64InterruptSnapshot()));
    CHECK(vm.getPPC64FDT() == fdt && mem->IsMMUEnabled() == mmu);
    CHECK(PPC64ISAState::v11Size() == STATE_SIZE_V11);
    CHECK(writeText(runDirectory / "mfocrf-transfer-matrix.csv", rows.str()));
    focusedChecks += checks - start;
}

void testQemuFixture56() {
    const int start = checks;
    std::puts("[phase56 QEMU user-mode reference fixture]");
    const auto fixture = std::filesystem::path(PPC64_PHASE33_SOURCE_DIR) /
        "tests/fixtures/ppc64_phase56_qemu.csv";
    std::ifstream input(fixture);
    CHECK(input.good());
    if (!input) return;
    std::string line;
    std::getline(input, line);
    CHECK(line.find("rt,fxm,cr,old_rt,xer,result,cr_after,xer_after") == 0);
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {kMfocrfWord56}));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (!cpu) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    unsigned count = 0;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::array<uint64_t, 8> values{};
        std::string item;
        unsigned n = 0;
        while (n < values.size() && std::getline(row, item, ','))
            values[n++] = std::stoull(item);
        CHECK(n == values.size());
        if (n != values.size()) continue;
        const auto rt = static_cast<unsigned>(values[0]);
        const auto fxm = static_cast<unsigned>(values[1]);
        CHECK(rt < 32 && fxm > 0 && fxm <= 128 && !(fxm & (fxm - 1)));
        if (rt >= 32) continue;
        writeWord(vm.getMemory(), kEntry, mfocrfWord56(rt, fxm));
        state.msr = MSR_SF | MSR_RI;
        state.nip = kEntry;
        state.cr = static_cast<uint32_t>(values[2]);
        state.xer = static_cast<uint32_t>(values[4]);
        state.gpr[rt] = values[3];
        auto expected = vm.getPPC64RegisterView();
        expected.gpr[rt] = values[5];
        expected.cr = static_cast<uint32_t>(values[6]);
        expected.xer = static_cast<uint32_t>(values[7]);
        expected.nip += 4;
        CHECK(vm.step() && !cpu->hasFault());
        CHECK(sameRegisters(expected, vm.getPPC64RegisterView()));
        ++count;
    }
    CHECK(count == 256);
    focusedChecks += checks - start;
}

void testAuthentic56() {
    const int start = checks;
    std::puts("[phase56 authenticated Linux MFOCRF and continuation]");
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
            false, true, false, 0U, kPower9SetupEntry43, true, true, false,
            true, true, true, true, 1'000'000ULL, true, true);
    };
    const auto a = replay("fresh-run-1");
    const auto b = replay("fresh-run-2");
    runDirectory = root;
    for (const auto* r : {&a, &b}) {
        CHECK(r->setup && r->fdtMatches && r->phase55MfcrRetired);
        CHECK(r->phase56MfocrfFetched && r->phase56MfocrfRetired &&
              r->phase56Word == kMfocrfWord56 && r->phase56TotalBefore == 2866754ULL);
        auto expected = r->phase56Before;
        expected.gpr[11] = referenceMfocrf56(expected.cr, 8, expected.gpr[11]);
        expected.nip += 4U;
        CHECK(sameRegisters(expected, r->phase56After));
        CHECK(r->phase56LPID == 1U && r->phase56After.nip == kMfocrfNip56 + 4U);
        CHECK(r->phase56RamBefore == r->phase56RamAfter);
        CHECK(sameInterruptSnapshot43(r->phase56InterruptBefore, r->phase56InterruptAfter));
        CHECK(r->phase56CyclesAfter == r->phase56CyclesBefore + 1U &&
              r->phase56TimeAfter == r->phase56TimeBefore + 1U);
        CHECK(r->phase56Preceding.size() >= 32U && r->phase56Following.empty());
        CHECK(r->totalRetired == 2866755ULL && r->stopNip == kMfocrfNip56 + 4U &&
              r->stopWord == 0x7F3929D2U && r->stopClass == "unsupported-or-invalid-instruction");
        CHECK(r->stopFetchTranslated && r->stopFetchExecuteAllowed);
    }
    CHECK(sameRegisters(a.phase56Before, b.phase56Before) && sameRegisters(a.phase56After, b.phase56After));
    CHECK(a.phase56Preceding == b.phase56Preceding && a.phase56Following == b.phase56Following);
    CHECK(a.totalRetired == b.totalRetired && a.stopNip == b.stopNip && a.stopWord == b.stopWord);
    CHECK(a.traceDigest == b.traceDigest && a.trace == b.trace);
    CHECK(sameRegisters(a.final, b.final) && a.finalRam == b.finalRam);
    CHECK(sameInterruptSnapshot43(a.finalInterrupts, b.finalInterrupts));
    CHECK(a.finalCycles == b.finalCycles && a.finalTimebase == b.finalTimebase);
    CHECK(!PPC64ISAPlugin::decodeWord(a.stopWord).supported);
    CHECK(inspectLinuxMMCR2Frontier46(kp, root / "next-frontier-elf-disassembly.txt", a.stopNip));
    std::ostringstream report;
    report << "NIP=" << hex(a.phase56Before.nip) << "\nword=" << wordHex(a.phase56Word)
        << "\nFXM=0x08\nCR_before=" << wordHex(a.phase56Before.cr)
        << "\nR11_before=" << hex(a.phase56Before.gpr[11])
        << "\nR11_expected=" << hex(referenceMfocrf56(a.phase56Before.cr, 8, a.phase56Before.gpr[11]))
        << "\nR11_after=" << hex(a.phase56After.gpr[11])
        << "\nCR_after=" << wordHex(a.phase56After.cr)
        << "\nXER_before=" << wordHex(a.phase56Before.xer)
        << "\nXER_after=" << wordHex(a.phase56After.xer)
        << "\nMSR=" << hex(a.phase56Before.msr) << "\nLR=" << hex(a.phase56Before.lr)
        << "\nCTR=" << hex(a.phase56Before.ctr) << "\nLPID=" << a.phase56LPID
        << "\npost_NIP=" << hex(a.phase56After.nip)
        << "\nretired_before=" << a.phase56TotalBefore
        << "\nretired_after=" << a.phase56TotalBefore + 1U
        << "\ntotal_retired=" << a.totalRetired << "\nnext_NIP=" << hex(a.stopNip)
        << "\nnext_word=" << wordHex(a.stopWord) << "\nnext_decode=" << a.stopDisassembly
        << "\nstop_class=" << a.stopClass << "\ntrace_digest=" << hex(a.traceDigest)
        << "\nRAM=" << hex(a.finalRam) << "\nsecond_trace_digest=" << hex(b.traceDigest)
        << "\nsecond_RAM=" << hex(b.finalRam) << "\nsecond_total=" << b.totalRetired << '\n';
    CHECK(writeText(root / "mfocrf-authentic-state.txt", report.str()));
    std::ostringstream pre, post;
    for (const auto& line : a.phase56Preceding) pre << line << '\n';
    for (const auto& line : a.phase56Following) post << line << '\n';
    CHECK(writeText(root / "mfocrf-preceding.txt", pre.str()));
    CHECK(writeText(root / "mfocrf-following.txt", post.str()));
    CHECK(writeText(root / "continued-trace.txt", a.trace));
    CHECK(writeText(root / "two-run-comparison.txt",
        "Full CPU views, interrupt snapshots, RAM fingerprints, trace and retirement counts compared.\n"
        "run1=" + hex(a.traceDigest) + "\nrun2=" + hex(b.traceDigest) + "\n"));
    focusedChecks += checks - start;
}
} // namespace

int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE56_RUN")) runDirectory = configured;
    else runDirectory = std::filesystem::path(R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase56)") /
        ("run-" + std::to_string(now));
    std::error_code ec; std::filesystem::create_directories(runDirectory, ec); CHECK(!ec);
    const int start = checks;
    testDecoder56(); testTransfer56(); testQemuFixture56(); testAuthentic56();
    const int unique = checks - start;
    CHECK(writeText(runDirectory / "focused-checks.txt", "phase56_unique=" +
        std::to_string(unique) + "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 56: checks=%d phase56_unique=%d failures=%d\n", checks, unique, failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
