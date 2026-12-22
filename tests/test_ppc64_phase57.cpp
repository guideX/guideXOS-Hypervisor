#define PPC64_PHASE54_EMBEDDED
#include "test_ppc64_phase54.cpp"
#undef PPC64_PHASE54_EMBEDDED

namespace {
constexpr uint64_t kMulldNip57 = 0xC000000000BA0DB4ULL;
constexpr uint32_t kMulldWord57 = 0x7F3929D2U;

uint32_t encodeMulld57(unsigned rt, unsigned ra, unsigned rb, bool oe, bool rc) {
    return (31U << 26U) | (rt << 21U) | (ra << 16U) | (rb << 11U) |
           (unsigned(oe) << 10U) | (233U << 1U) | unsigned(rc);
}

// Independent 128-bit shift-and-add magnitude oracle.
struct Product57 { uint64_t low; bool overflow; };
Product57 reference57(uint64_t a, uint64_t b) {
    const bool negative = ((a ^ b) >> 63U) != 0;
    const uint64_t x = (a >> 63U) ? ~a + 1U : a;
    uint64_t y = (b >> 63U) ? ~b + 1U : b;
    uint64_t lo = 0, hi = 0, xl = x, xh = 0;
    while (y) {
        if (y & 1U) {
            const uint64_t old = lo;
            lo += xl;
            hi += xh + uint64_t(lo < old);
        }
        xh = (xh << 1U) | (xl >> 63U);
        xl <<= 1U;
        y >>= 1U;
    }
    const bool overflow = hi != 0 || lo > (negative ? 0x8000000000000000ULL : 0x7FFFFFFFFFFFFFFFULL);
    return {negative ? ~lo + 1U : lo, overflow};
}

PPC64RegisterView expected57(PPC64RegisterView before, unsigned rt, unsigned ra,
                            unsigned rb, bool oe, bool rc) {
    const auto product = reference57(before.gpr[ra], before.gpr[rb]);
    before.gpr[rt] = product.low;
    if (oe) {
        before.xer &= ~(XER_OV | XER_OV32);
        if (product.overflow) before.xer |= XER_OV | XER_OV32 | XER_SO;
    }
    if (rc) {
        uint32_t field = product.low == 0 ? 2U : (product.low >> 63U) ? 8U : 4U;
        if (before.xer & XER_SO) field |= 1U;
        before.cr = (before.cr & 0x0FFFFFFFU) | (field << 28U);
    }
    before.nip += 4U;
    return before;
}

void testDecode57() {
    CHECK(XO_MULLD == 233U);
    CHECK(encodeMulld57(25, 25, 5, false, false) == kMulldWord57);
    for (bool oe : {false, true}) for (bool rc : {false, true}) {
        for (unsigned rt = 0; rt < 32; ++rt) {
            auto d = PPC64ISAPlugin::decodeWord(encodeMulld57(rt, 31-rt, rt, oe, rc));
            CHECK(d.supported && d.kind == DecodedKind::MULLD);
            CHECK(d.rt == rt && d.ra == 31-rt && d.rb == rt && d.oe == oe && d.rc == rc);
            const std::string name = std::string(oe ? "mulldo" : "mulld") + (rc ? "." : "");
            CHECK(PPC64ISAPlugin::disassembleDecoded(d, 0) == name + " r" +
                std::to_string(rt) + ",r" + std::to_string(31-rt) + ",r" + std::to_string(rt));
        }
    }
    for (unsigned xo : {11U, 75U, 232U, 234U, 236U, 457U}) {
        auto d = PPC64ISAPlugin::decodeWord((31U << 26U) | (xo << 1U));
        CHECK(!d.supported && d.kind != DecodedKind::MULLD);
    }
    CHECK(!PPC64ISAPlugin::decodeWord(kMulldWord57 ^ (1U << 26U)).supported);
}

void testExecution57() {
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {kMulldWord57}));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* mem = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(cpu && mem);
    if (!cpu || !mem) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    const auto ram = fingerprintRam(*mem);
    const auto interrupts = vm.getPPC64InterruptSnapshot();
    uint64_t seed = 0x9E3779B97F4A7C15ULL;
    auto run = [&](unsigned rt, unsigned ra, unsigned rb, bool oe, bool rc,
                   uint64_t a, uint64_t b, unsigned flags) {
        writeWord(vm.getMemory(), kEntry, encodeMulld57(rt, ra, rb, oe, rc));
        for (unsigned i = 0; i < 32; ++i) state.gpr[i] = seed ^ (uint64_t(i) << 48U);
        state.gpr[ra] = a;
        state.gpr[rb] = b;
        state.nip = kEntry;
        state.msr = MSR_RI | ((flags & 4U) ? MSR_SF : 0U);
        state.cr = 0xA5B6C7D8U;
        state.xer = XER_CA | XER_CA32 | XER_OV32 | 0x25U |
            ((flags & 1U) ? XER_SO : 0U) | ((flags & 2U) ? XER_OV : 0U);
        const auto before = vm.getPPC64RegisterView();
        const auto expected = expected57(before, rt, ra, rb, oe, rc);
        const auto cycles = vm.getCyclesExecuted();
        CHECK(vm.step() && !cpu->hasFault());
        CHECK(sameRegisters(expected, vm.getPPC64RegisterView()));
        CHECK(vm.getCyclesExecuted() == cycles + 1U);
    };
    const std::array<uint64_t, 13> values{0, 1, 2, 3, ~uint64_t{0}, ~uint64_t{1},
        0x8000000000000000ULL, 0x8000000000000001ULL, 0x7FFFFFFFFFFFFFFFULL,
        0x4000000000000000ULL, 0x100000000ULL, 0xFFFFFFFFULL, 0xFFFFFFFF00000000ULL};
    for (auto a : values) for (auto b : values)
        for (unsigned flags = 0; flags < 8; ++flags)
            for (bool oe : {false, true}) for (bool rc : {false, true})
                run(3, 4, 5, oe, rc, a, b, flags);
    for (unsigned rt = 0; rt < 32; ++rt)
        for (unsigned ra = 0; ra < 32; ++ra)
            for (unsigned rb = 0; rb < 32; ++rb)
                run(rt, ra, rb, (rt & 1U) != 0, (ra & 1U) != 0,
                    0x8000000000000001ULL, 0xFFFFFFFFFFFFFFFEULL, rb & 7U);
    for (unsigned i = 0; i < 4096; ++i) {
        const auto a = nextRandom64_54(seed);
        const auto b = nextRandom64_54(seed);
        run(i & 31U, (i >> 5U) & 31U, (i >> 10U) & 3U, i & 1U, i & 2U, a, b, i & 7U);
    }
    writeWord(vm.getMemory(), kEntry, kMulldWord57);
    CHECK(fingerprintRam(*mem) == ram);
    CHECK(sameInterruptSnapshot43(interrupts, vm.getPPC64InterruptSnapshot()));
}

void testQemu57() {
    const auto path = std::filesystem::path(PPC64_PHASE33_SOURCE_DIR) /
        "tests/fixtures/ppc64_phase57_qemu.csv";
    std::ifstream input(path);
    CHECK(input.good());
    if (!input) return;
    std::string line;
    std::getline(input, line);
    CHECK(line == "a,b,cr,xer,oe,rc,result,cr_after,xer_after" ||
          line == "a,b,cr,xer,oe,rc,result,cr_after,xer_after\r");
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {kMulldWord57}));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (!cpu) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    unsigned count = 0;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::array<uint64_t, 9> v{};
        std::string item;
        unsigned n = 0;
        while (n < v.size() && std::getline(row, item, ',')) v[n++] = std::stoull(item);
        CHECK(n == v.size());
        if (n != v.size()) continue;
        writeWord(vm.getMemory(), kEntry, encodeMulld57(3, 4, 5, v[4] != 0, v[5] != 0));
        state.msr = MSR_SF | MSR_RI;
        state.nip = kEntry;
        state.gpr[4] = v[0]; state.gpr[5] = v[1];
        state.cr = static_cast<uint32_t>(v[2]);
        state.xer = static_cast<uint32_t>(v[3]);
        auto expected = vm.getPPC64RegisterView();
        expected.gpr[3] = v[6];
        expected.cr = static_cast<uint32_t>(v[7]);
        expected.xer = static_cast<uint32_t>(v[8]);
        expected.nip += 4U;
        CHECK(vm.step() && !cpu->hasFault());
        CHECK(sameRegisters(expected, vm.getPPC64RegisterView()));
        ++count;
    }
    CHECK(count == 2064);
}

void testCheckpoint57() {
    VirtualMachine vm(kRamSize, 1U, "PPC64", platformConfig());
    const auto word = encodeMulld57(3, 3, 4, true, true);
    CHECK(prepareProgram(vm, {word, word}));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (!cpu) return;
    auto& s = dynamic_cast<PPC64ISAState&>(cpu->getState());
    s.gpr[3] = 0x8000000000000000ULL; s.gpr[4] = ~uint64_t{0};
    s.msr = MSR_SF | MSR_RI; s.nip = kEntry; s.xer = 0;
    CHECK(vm.resume());
    CHECK(vm.pause());
    std::string reason;
    const auto path = runDirectory / "mulld-checkpoint.bin";
    CHECK(VMCheckpointCodec::write(vm, path.string(), "ppc64-phase57", &reason));
    VirtualMachine restored(kRamSize, 1U, "PPC64", platformConfig());
    CHECK(prepareProgram(restored, {word, word}));
    CHECK(VMCheckpointCodec::read(restored, path.string(), "ppc64-phase57", &reason));
    CHECK(sameRegisters(vm.getPPC64RegisterView(), restored.getPPC64RegisterView()));
    CHECK(vm.resume() && restored.resume());
    for (int i = 0; i < 2; ++i) {
        const auto expected = expected57(vm.getPPC64RegisterView(), 3, 3, 4, true, true);
        CHECK(vm.step() && restored.step());
        CHECK(sameRegisters(expected, vm.getPPC64RegisterView()));
        CHECK(sameRegisters(expected, restored.getPPC64RegisterView()));
    }
}

void testLinux57() {
    std::vector<uint8_t> kernel, fdt;
    CHECK(readFile(kernelPath(), kernel) && readFile(fdtPath(), fdt));
    const auto sym = runDirectory / "linux-elf-symbol-evidence.txt";
    CHECK(inspectLinuxSymbols(kernelPath(), sym));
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
        CHECK(r->setup && r->fdtMatches);
        CHECK(r->mulldFetched && r->mulldRetired && r->mulldWord == kMulldWord57);
        CHECK(r->mulldTotalBefore == 2866755ULL && r->mulldBefore.nip == kMulldNip57);
        CHECK(sameRegisters(expected57(r->mulldBefore, 25, 25, 5, false, false), r->mulldAfter));
        CHECK(r->mulldRamBefore == r->mulldRamAfter);
        CHECK(sameInterruptSnapshot43(r->mulldInterruptBefore, r->mulldInterruptAfter));
        CHECK(r->mulldCyclesAfter == r->mulldCyclesBefore + 1U &&
              r->mulldTimeAfter == r->mulldTimeBefore + 1U);
        CHECK(r->totalRetired > 2866756ULL && r->stopClass == "unsupported-or-invalid-instruction");
        CHECK(r->stopFetchTranslated && r->stopFetchExecuteAllowed);
        CHECK(!PPC64ISAPlugin::decodeWord(r->stopWord).supported);
    }
    CHECK(sameRegisters(a.mulldBefore, b.mulldBefore) && sameRegisters(a.mulldAfter, b.mulldAfter));
    CHECK(a.mulldPreceding == b.mulldPreceding && a.mulldFollowing == b.mulldFollowing);
    CHECK(a.totalRetired == b.totalRetired && a.stopNip == b.stopNip && a.stopWord == b.stopWord);
    CHECK(a.traceDigest == b.traceDigest && a.trace == b.trace);
    CHECK(sameRegisters(a.final, b.final) && a.finalRam == b.finalRam);
    CHECK(sameInterruptSnapshot43(a.finalInterrupts, b.finalInterrupts));
    CHECK(a.finalCycles == b.finalCycles && a.finalTimebase == b.finalTimebase);
    std::ostringstream out;
    out << "NIP_before=" << hex(a.mulldBefore.nip) << "\nword=" << wordHex(a.mulldWord)
        << "\nNIP_after=" << hex(a.mulldAfter.nip)
        << "\nR25_before=" << hex(a.mulldBefore.gpr[25]) << "\nR25_after=" << hex(a.mulldAfter.gpr[25])
        << "\nR5_before=" << hex(a.mulldBefore.gpr[5]) << "\nR5_after=" << hex(a.mulldAfter.gpr[5])
        << "\nCR_before=" << wordHex(a.mulldBefore.cr) << "\nCR_after=" << wordHex(a.mulldAfter.cr)
        << "\nXER_before=" << wordHex(a.mulldBefore.xer) << "\nXER_after=" << wordHex(a.mulldAfter.xer)
        << "\nMSR_before=" << hex(a.mulldBefore.msr) << "\nMSR_after=" << hex(a.mulldAfter.msr)
        << "\nLR_before=" << hex(a.mulldBefore.lr) << "\nLR_after=" << hex(a.mulldAfter.lr)
        << "\nCTR_before=" << hex(a.mulldBefore.ctr) << "\nCTR_after=" << hex(a.mulldAfter.ctr)
        << "\nRAM_before=" << hex(a.mulldRamBefore) << "\nRAM_after=" << hex(a.mulldRamAfter)
        << "\ncycles_before=" << a.mulldCyclesBefore << "\ncycles_after=" << a.mulldCyclesAfter
        << "\ntimebase_before=" << a.mulldTimeBefore << "\ntimebase_after=" << a.mulldTimeAfter
        << "\ninterrupt_snapshot_unchanged="
        << sameInterruptSnapshot43(a.mulldInterruptBefore, a.mulldInterruptAfter)
        << "\nretired_before=" << a.mulldTotalBefore << "\nretired_after=" << a.mulldTotalBefore+1
        << "\nnext_NIP=" << hex(a.stopNip) << "\nnext_word=" << wordHex(a.stopWord)
        << "\nnext_decode=" << a.stopDisassembly << "\ntotal_retired=" << a.totalRetired
        << "\ntrace_digest=" << hex(a.traceDigest) << "\nRAM=" << hex(a.finalRam)
        << "\nsecond_trace_digest=" << hex(b.traceDigest) << "\nsecond_RAM=" << hex(b.finalRam) << '\n';
    CHECK(writeText(root / "mulld-authentic-state.txt", out.str()));
    CHECK(writeText(root / "continued-trace.txt", a.trace));
    std::ostringstream post;
    for (const auto& line : a.mulldFollowing) post << line << '\n';
    CHECK(writeText(root / "mulld-following.txt", post.str()));
}
}

int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* path = std::getenv("GUIDEXOS_PPC64_PHASE57_RUN")) runDirectory = path;
    else runDirectory = std::filesystem::path(R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase57)") /
        ("run-" + std::to_string(now));
    std::error_code ec; std::filesystem::create_directories(runDirectory, ec); CHECK(!ec);
    const int start = checks;
    testDecode57(); testExecution57(); testQemu57(); testCheckpoint57(); testLinux57();
    const int unique = checks - start;
    CHECK(writeText(runDirectory / "focused-checks.txt", "phase57_unique=" + std::to_string(unique) +
        "\nfailures=" + std::to_string(failures) + "\n"));
    writeArtifactManifest();
    std::printf("PPC64 Phase 57: checks=%d phase57_unique=%d failures=%d\n", checks, unique, failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
