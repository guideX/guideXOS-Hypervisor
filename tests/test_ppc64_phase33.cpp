// PPC64 Phase 33: SPRG1 architectural access and authentic Linux continuation.

#include "PPC64ElfLoader.h"
#include "PPC64ISAPlugin.h"
#include "PPC64PartitionMMU.h"
#include "PPC64Platform.h"
#include "VMCheckpoint.h"
#include "VirtualMachine.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace ia64;
using namespace ia64::ppc64;

namespace {

int checks = 0;
int failures = 0;
int focusedChecks = 0;
int linuxReplayChecks = 0;
std::filesystem::path runDirectory;

#define CHECK(condition)                                                       \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__,              \
                        #condition);                                           \
        }                                                                      \
    } while (0)

constexpr uint64_t kRamSize = 2ULL * 1024ULL * 1024ULL;
constexpr uint64_t kLinuxRamSize = 128ULL * 1024ULL * 1024ULL;
constexpr uint64_t kEntry = 0x10000ULL;
constexpr uint64_t kKernelEnd = 0x029C2158ULL;
constexpr uint64_t kGuestRealMask = 0x0FFFFFFFFFFFFFFFULL;
constexpr uint64_t kLinuxBudget = 65'536ULL;
constexpr uint32_t kRfid = 0x4C000024U;

PPC64PlatformConfiguration platformConfig() {
    PPC64PlatformConfiguration config;
    config.profile = PPC64PlatformProfile::POWER9_PSERIES_FOUNDATION;
    config.entryMode = PPC64GuestEntryMode::DIRECT_FDT;
    config.cpuCount = 1;
    config.interruptMode = PPC64InterruptMode::XICS_COMPAT;
    config.timebaseFrequency = 512'000'000ULL;
    config.ticksPerInstruction = 1;
    return config;
}

void writeWord(IMemory& memory, uint64_t address, uint32_t word) {
    const std::array<uint8_t, 4> bytes{
        static_cast<uint8_t>(word >> 24U),
        static_cast<uint8_t>(word >> 16U),
        static_cast<uint8_t>(word >> 8U),
        static_cast<uint8_t>(word)};
    memory.Write(address, bytes.data(), bytes.size());
}

uint32_t readBE32(const uint8_t* bytes) {
    return (static_cast<uint32_t>(bytes[0]) << 24U) |
           (static_cast<uint32_t>(bytes[1]) << 16U) |
           (static_cast<uint32_t>(bytes[2]) << 8U) |
           static_cast<uint32_t>(bytes[3]);
}

uint32_t encodeXfx(uint8_t reg, uint16_t spr, uint16_t xo) {
    return (31U << 26U) |
           (static_cast<uint32_t>(reg & 31U) << 21U) |
           (static_cast<uint32_t>(spr & 31U) << 16U) |
           (static_cast<uint32_t>((spr >> 5U) & 31U) << 11U) |
           (static_cast<uint32_t>(xo) << 1U);
}

uint32_t encodeMtspr(uint8_t rs, uint16_t spr) {
    return encodeXfx(rs, spr, XO_MTSPR);
}

uint32_t encodeMfspr(uint8_t rt, uint16_t spr) {
    return encodeXfx(rt, spr, XO_MFSPR);
}

uint32_t encodeAddi(uint8_t rt, uint8_t ra, int16_t immediate) {
    return (14U << 26U) | (static_cast<uint32_t>(rt & 31U) << 21U) |
           (static_cast<uint32_t>(ra & 31U) << 16U) |
           static_cast<uint16_t>(immediate);
}

std::vector<uint8_t> wordsToBytes(const std::vector<uint32_t>& words) {
    std::vector<uint8_t> bytes;
    bytes.reserve(words.size() * 4U);
    for (uint32_t word : words) {
        bytes.push_back(static_cast<uint8_t>(word >> 24U));
        bytes.push_back(static_cast<uint8_t>(word >> 16U));
        bytes.push_back(static_cast<uint8_t>(word >> 8U));
        bytes.push_back(static_cast<uint8_t>(word));
    }
    return bytes;
}

bool prepareProgram(VirtualMachine& vm,
                    const std::vector<uint32_t>& instructions,
                    uint64_t entry = kEntry) {
    if (!vm.init()) return false;
    const auto bytes = wordsToBytes(instructions);
    std::string error;
    return vm.preparePPC64Platform(bytes, entry, entry, &error);
}

bool readFile(const std::filesystem::path& path, std::vector<uint8_t>& bytes) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    if (size < 0) return false;
    input.seekg(0, std::ios::beg);
    bytes.resize(static_cast<size_t>(size));
    input.read(reinterpret_cast<char*>(bytes.data()), size);
    return input.good() || input.eof();
}

bool readHexField(const std::string& text, const std::string& name,
                  uint64_t& value) {
    const std::string prefix = name + "=";
    const size_t position = text.find(prefix);
    if (position == std::string::npos ||
        (position != 0 && text[position - 1] != '\n')) {
        return false;
    }
    const size_t begin = position + prefix.size();
    const size_t end = text.find_first_of("\r\n", begin);
    const std::string field = text.substr(
        begin, end == std::string::npos ? std::string::npos : end - begin);
    try {
        size_t parsed = 0;
        value = std::stoull(field, &parsed, 0);
        return parsed == field.size();
    } catch (...) {
        return false;
    }
}

struct LinuxElfEvidence {
    uint64_t setupPaca = 0;
    uint64_t sprg1Nip = 0;
    uint64_t sprg1Word = 0;
    uint64_t bootPaca = 0;
    uint64_t hvBranchNip = 0;
    uint64_t hvBranchWord = 0;
};

bool parseLinuxElfEvidence(const std::string& report,
                           LinuxElfEvidence& evidence) {
    uint64_t sprg1Offset = 0;
    uint64_t hvBranchOffset = 0;
    if (!readHexField(report, "setup_paca_symbol", evidence.setupPaca) ||
        !readHexField(report, "sprg1_install_offset", sprg1Offset) ||
        !readHexField(report, "sprg1_install_address", evidence.sprg1Nip) ||
        !readHexField(report, "sprg1_install_word", evidence.sprg1Word) ||
        !readHexField(report, "boot_paca_value", evidence.bootPaca) ||
        !readHexField(report, "hv_state_branch_offset", hvBranchOffset) ||
        !readHexField(report, "hv_state_branch_word", evidence.hvBranchWord) ||
        evidence.sprg1Nip != evidence.setupPaca + sprg1Offset) {
        return false;
    }
    evidence.hvBranchNip = evidence.setupPaca + hvBranchOffset;
    return true;
}

bool writeText(const std::filesystem::path& path, const std::string& value) {
    std::ofstream output(path, std::ios::binary | std::ios::out);
    output.write(value.data(), static_cast<std::streamsize>(value.size()));
    return output.good();
}

std::string hex(uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(16) << std::setfill('0') << value;
    return out.str();
}

std::string wordHex(uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

uint64_t fingerprintRam(const Memory& memory) {
    constexpr uint64_t basis = 14695981039346656037ULL;
    constexpr uint64_t prime = 1099511628211ULL;
    const uint8_t* bytes = memory.GetRawData();
    uint64_t hash = basis;
    for (size_t i = 0; i < memory.GetTotalSize(); ++i) {
        hash ^= bytes[i];
        hash *= prime;
    }
    return hash;
}

bool sameRegisters(const PPC64RegisterView& lhs,
                   const PPC64RegisterView& rhs) {
    return lhs.nip == rhs.nip && lhs.sprg1 == rhs.sprg1 &&
        lhs.fscr == rhs.fscr && lhs.mmcra == rhs.mmcra &&
        lhs.mmcr0 == rhs.mmcr0 && lhs.mmcr1 == rhs.mmcr1 &&
        lhs.mmcr2 == rhs.mmcr2 &&
        std::equal(lhs.gpr, lhs.gpr + 32, rhs.gpr) &&
        lhs.lr == rhs.lr && lhs.ctr == rhs.ctr && lhs.cr == rhs.cr &&
        lhs.xer == rhs.xer && lhs.msr == rhs.msr && lhs.pidr == rhs.pidr &&
        lhs.srr0 == rhs.srr0 && lhs.srr1 == rhs.srr1 &&
        lhs.dar == rhs.dar && lhs.dsisr == rhs.dsisr &&
        lhs.hsrr0 == rhs.hsrr0 && lhs.hsrr1 == rhs.hsrr1 &&
        lhs.hdar == rhs.hdar && lhs.hdsisr == rhs.hdsisr;
}

bool sameRegistersExceptNipAndSPRG1(PPC64RegisterView lhs,
                                   PPC64RegisterView rhs) {
    lhs.nip = rhs.nip;
    lhs.sprg1 = rhs.sprg1;
    return sameRegisters(lhs, rhs);
}

void testSpecialRegisterXfxAliases() {
    std::puts("[phase33-xfx-lr-ctr-xer-aliases]");
    const int firstCheck = checks;
    const std::array<uint16_t, 3> sprs{SPR_LR, SPR_CTR, SPR_XER};
    for (uint16_t spr : sprs) {
        const uint32_t mtsprWord = encodeMtspr(3U, spr);
        const uint32_t mfsprWord = encodeMfspr(4U, spr);
        const auto writeDecode = PPC64ISAPlugin::decodeWord(mtsprWord);
        const auto readDecode = PPC64ISAPlugin::decodeWord(mfsprWord);
        const uint16_t low = static_cast<uint16_t>((mtsprWord >> 16U) & 31U);
        const uint16_t high = static_cast<uint16_t>((mtsprWord >> 11U) & 31U);
        CHECK(((high << 5U) | low) == spr);
        CHECK(writeDecode.supported && writeDecode.kind == DecodedKind::MTSPR);
        CHECK(readDecode.supported && readDecode.kind == DecodedKind::MFSPR);
        CHECK(writeDecode.sprn == spr && writeDecode.rt == 3U);
        CHECK(readDecode.sprn == spr && readDecode.rt == 4U);
    }

    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    const std::vector<uint32_t> program{
        encodeMtspr(3U, SPR_LR), encodeMfspr(4U, SPR_LR),
        encodeMtspr(5U, SPR_CTR), encodeMfspr(6U, SPR_CTR),
        encodeMtspr(7U, SPR_XER), encodeMfspr(8U, SPR_XER)};
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu != nullptr) {
        auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
        state.msr = MSR_SF | MSR_RI;
        state.gpr[3] = 0x8123456789ABCDEFULL;
        state.gpr[5] = 0xFEDCBA9876543210ULL;
        state.gpr[7] = 0xAABBCCDD11223344ULL;
        CHECK(vm.step());
        CHECK(cpu->getLR() == 0x8123456789ABCDEFULL);
        CHECK(vm.step());
        CHECK(vm.getPPC64RegisterView().gpr[4] == 0x8123456789ABCDEFULL);
        CHECK(vm.step());
        CHECK(cpu->getCTR() == 0xFEDCBA9876543210ULL);
        CHECK(vm.step());
        CHECK(vm.getPPC64RegisterView().gpr[6] == 0xFEDCBA9876543210ULL);
        CHECK(vm.step());
        CHECK(cpu->getXER() == 0x11223344U);
        CHECK(vm.step());
        CHECK(vm.getPPC64RegisterView().gpr[8] == 0x11223344U);
        CHECK(cpu->getNIP() == kEntry + program.size() * 4U);
    }
    focusedChecks += checks - firstCheck;
}

void testEncodingAndFullWidthExecution() {
    std::puts("[phase33-encoding-full-width-and-step-execution]");
    const int firstCheck = checks;

    // The independent encoder places the low SPR field at RA and high field
    // at RB, matching the architectural XFX encoding's reversed halves.
    const uint32_t authenticEncoding = encodeMtspr(3, SPR_SPRG1);
    CHECK(authenticEncoding == 0x7C7143A6U);
    CHECK(((authenticEncoding >> 26U) & 0x3FU) == 31U);
    CHECK(((authenticEncoding >> 21U) & 0x1FU) == 3U);
    CHECK(((authenticEncoding >> 16U) & 0x1FU) == 17U);
    CHECK(((authenticEncoding >> 11U) & 0x1FU) == 8U);
    CHECK(((((authenticEncoding >> 11U) & 0x1FU) << 5U) |
           ((authenticEncoding >> 16U) & 0x1FU)) == 273U);
    CHECK(((authenticEncoding >> 1U) & 0x3FFU) == 467U);
    CHECK((authenticEncoding & 1U) == 0);
    CHECK(encodeMfspr(5, SPR_SPRG1) == 0x7CB142A6U);

    const auto mtspr = PPC64ISAPlugin::decodeWord(authenticEncoding);
    const auto mfspr = PPC64ISAPlugin::decodeWord(encodeMfspr(5, SPR_SPRG1));
    CHECK(mtspr.supported && mtspr.kind == DecodedKind::MTSPR);
    CHECK(mtspr.sprn == 273U && mtspr.rt == 3U);
    CHECK(mfspr.supported && mfspr.kind == DecodedKind::MFSPR);
    CHECK(mfspr.sprn == 273U && mfspr.rt == 5U);

    const std::array<uint64_t, 8> values{
        0ULL, 1ULL, 0xFFFFFFFFFFFFFFFFULL, 0x0123456789ABCDEFULL,
        0x00000000FEDCBA98ULL, 0xFEDCBA9800001234ULL,
        0xA1B2C3D4E5F60718ULL, 0x8000000000000001ULL};
    const std::array<uint8_t, 4> sourceRegs{3U, 0U, 31U, 31U};
    const std::array<uint8_t, 4> targetRegs{5U, 31U, 0U, 31U};
    std::vector<uint32_t> program;
    for (size_t i = 0; i < values.size(); ++i) {
        const size_t lane = i % sourceRegs.size();
        program.push_back(encodeMtspr(sourceRegs[lane], SPR_SPRG1));
        program.push_back(encodeAddi(30U, 30U, 1));
        program.push_back(encodeMfspr(targetRegs[lane], SPR_SPRG1));
    }
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(cpu != nullptr && memory != nullptr);
    if (cpu == nullptr || memory == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    state.msr = MSR_SF | MSR_RI;
    state.cr = 0xA5C39E71U;
    state.xer = 0x91345678U;
    state.srr0 = 0x1020304050607080ULL;
    state.srr1 = 0x8877665544332211ULL;
    state.dar = 0xDEADBEEF01234567ULL;
    state.dsisr = 0xAABBCCDDU;
    state.hsrr0 = 0x0123456789ABCDEFULL;
    state.hsrr1 = 0xFEDCBA9876543210ULL;
    state.hdar = 0x1122334455667788ULL;
    state.hdsisr = 0x55667788U;
    state.lr = 0x8123456789ABCDEFULL;
    state.ctr = 0xFEDCBA9876543210ULL;
    for (size_t reg = 0; reg < state.gpr.size(); ++reg) {
        state.gpr[reg] = 0xA500000000000000ULL | (0x12340000ULL + reg);
    }
    const uint64_t initialNip = cpu->getNIP();
    const bool mmuInitiallyEnabled = memory->IsMMUEnabled();
    const uint64_t initialRam = fingerprintRam(*memory);
    CHECK(cpu->getSPRG1() == 0U);
    for (size_t i = 0; i < values.size(); ++i) {
        const size_t lane = i % sourceRegs.size();
        const uint8_t rs = sourceRegs[lane];
        const uint8_t rt = targetRegs[lane];
        state.gpr[rs] = values[i];
        const PPC64RegisterView beforeWrite = vm.getPPC64RegisterView();
        const uint64_t cyclesBefore = vm.getCyclesExecuted();
        CHECK(vm.step());
        const PPC64RegisterView afterWrite = vm.getPPC64RegisterView();
        CHECK(afterWrite.sprg1 == values[i]);
        CHECK(afterWrite.gpr[rs] == values[i]);
        CHECK(afterWrite.nip == beforeWrite.nip + 4U);
        CHECK(afterWrite.cr == beforeWrite.cr && afterWrite.xer == beforeWrite.xer);
        CHECK(afterWrite.msr == beforeWrite.msr && afterWrite.lr == beforeWrite.lr &&
              afterWrite.ctr == beforeWrite.ctr);
        CHECK(sameRegistersExceptNipAndSPRG1(beforeWrite, afterWrite));
        CHECK(vm.getCyclesExecuted() == cyclesBefore + 1U);
        for (size_t reg = 0; reg < 32U; ++reg) {
            CHECK(afterWrite.gpr[reg] == beforeWrite.gpr[reg]);
        }
        CHECK(memory->IsMMUEnabled() == mmuInitiallyEnabled);
        CHECK(fingerprintRam(*memory) == initialRam);

        CHECK(vm.step()); // Ordinary instruction between write and readback.
        const PPC64RegisterView afterOrdinary = vm.getPPC64RegisterView();
        CHECK(afterOrdinary.sprg1 == values[i]);
        CHECK(afterOrdinary.gpr[30] == afterWrite.gpr[30] + 1U);
        CHECK(afterOrdinary.cr == afterWrite.cr && afterOrdinary.xer == afterWrite.xer);

        const PPC64RegisterView beforeRead = vm.getPPC64RegisterView();
        CHECK(vm.step());
        const PPC64RegisterView afterRead = vm.getPPC64RegisterView();
        CHECK(afterRead.gpr[rt] == values[i]);
        CHECK(afterRead.sprg1 == values[i]);
        CHECK(afterRead.nip == beforeRead.nip + 4U);
        CHECK(afterRead.cr == beforeRead.cr && afterRead.xer == beforeRead.xer);
        CHECK(afterRead.msr == beforeRead.msr && afterRead.lr == beforeRead.lr &&
              afterRead.ctr == beforeRead.ctr);
        for (size_t reg = 0; reg < 32U; ++reg) {
            if (reg != rt) CHECK(afterRead.gpr[reg] == beforeRead.gpr[reg]);
        }
        CHECK(fingerprintRam(*memory) == initialRam);
    }
    CHECK(cpu->getNIP() == initialNip + program.size() * 4ULL);
    CHECK(cpu->getMSR() == (MSR_SF | MSR_RI));
    CHECK(cpu->getCR() == 0xA5C39E71U && cpu->getXER() == 0x91345678U);
    focusedChecks += checks - firstCheck;
}

bool runProblemStateFault(uint32_t opcode, uint8_t sourceOrTarget,
                          uint64_t seedValue, bool isWrite) {
    const uint8_t destination = sourceOrTarget;
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {encodeMtspr(3U, SPR_SPRG1), opcode,
                              encodeAddi(9U, 9U, 1)}));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* memory = dynamic_cast<Memory*>(&vm.getMemory());
    CHECK(cpu != nullptr && memory != nullptr);
    if (cpu == nullptr || memory == nullptr) return false;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    state.msr = MSR_SF | MSR_RI;
    state.gpr[3] = 0xA1B2C3D4E5F60718ULL;
    state.gpr[4] = seedValue;
    state.gpr[5] = seedValue;
    state.gpr[8] = 0x1111222233334444ULL;
    state.gpr[9] = 4;
    state.srr0 = 0xAAAAAAAAAAAAAAAAULL;
    state.srr1 = 0xBBBBBBBBBBBBBBBBULL;
    CHECK(vm.step()); // Establish old SPRG1 only through a valid guest mtspr.
    CHECK(cpu->getSPRG1() == state.gpr[3]);
    cpu->setPC(kEntry + 4U);
    cpu->setMSR(MSR_SF | MSR_PR | MSR_RI);
    cpu->setGuestDeliveryEnabled(true);
    if (!isWrite) state.gpr[destination] = 0xDEADBEEF01234567ULL;
    const uint64_t sourceBefore = state.gpr[destination];
    const uint64_t sprgBefore = cpu->getSPRG1();
    writeWord(vm.getMemory(), VEC_PROG,
              encodeMfspr(8U, SPR_SRR0));
    writeWord(vm.getMemory(), VEC_PROG + 4U, encodeAddi(8U, 8U, 4));
    writeWord(vm.getMemory(), VEC_PROG + 8U,
              encodeMtspr(8U, SPR_SRR0));
    writeWord(vm.getMemory(), VEC_PROG + 12U, kRfid);
    const uint64_t ramBefore = fingerprintRam(*memory);

    const PPC64RegisterView before = vm.getPPC64RegisterView();
    const uint64_t oldMSR = before.msr;
    CHECK(vm.step());
    const PPC64RegisterView entered = vm.getPPC64RegisterView();
    CHECK(cpu->hasFault());
    CHECK(cpu->getLastFault().category == PPC64FaultCategory::PRIVILEGE_VIOLATION);
    CHECK(cpu->getLastFault().cia == before.nip);
    CHECK(entered.nip == VEC_PROG && entered.srr0 == before.nip);
    CHECK(entered.srr1 == ((oldMSR & SRR1_MSR_MASK) | SRR1_PROGPRIV));
    CHECK(entered.msr == ((oldMSR & ~(MSR_EE | MSR_PR | MSR_IR | MSR_DR | MSR_RI)) |
                          MSR_SF));
    CHECK((entered.srr1 & MSR_PR) != 0 && (entered.msr & MSR_PR) == 0);
    CHECK(entered.sprg1 == sprgBefore);
    CHECK(entered.gpr[destination] == sourceBefore);
    CHECK(entered.cr == before.cr && entered.xer == before.xer);
    CHECK(entered.lr == before.lr && entered.ctr == before.ctr);
    CHECK(fingerprintRam(*memory) == ramBefore);

    // The real guest handler skips the unauthorized access and returns via
    // SRR0/SRR1, after which an ordinary problem-state instruction retires.
    CHECK(vm.step());
    CHECK(vm.step());
    CHECK(vm.step());
    CHECK(vm.step());
    CHECK(cpu->getNIP() == kEntry + 8U);
    CHECK((cpu->getMSR() & MSR_PR) != 0);
    CHECK(vm.step());
    CHECK(cpu->getNIP() == kEntry + 12U);
    CHECK(state.gpr[9] == 5U);
    CHECK(cpu->getSPRG1() == sprgBefore);
    CHECK(fingerprintRam(*memory) == ramBefore);
    return true;
}

void testPrivilegeAndExceptionDelivery() {
    std::puts("[phase33-supervisor-problem-state-and-handler]");
    const int firstCheck = checks;
    CHECK(runProblemStateFault(encodeMtspr(4U, SPR_SPRG1), 4U,
                               0x1122334455667788ULL, true));
    CHECK(runProblemStateFault(encodeMfspr(5U, SPR_SPRG1), 5U,
                               0x8877665544332211ULL, false));
    VirtualMachine supervisor(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(supervisor, {encodeMtspr(3U, SPR_SPRG1),
                                      encodeMfspr(5U, SPR_SPRG1)}));
    auto* cpu = supervisor.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu != nullptr) {
        auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
        state.msr = MSR_SF | MSR_RI;
        state.gpr[3] = 0x8123456789ABCDEFULL;
        CHECK(supervisor.step());
        CHECK(cpu->getSPRG1() == 0x8123456789ABCDEFULL);
        CHECK(supervisor.step());
        CHECK(supervisor.getPPC64RegisterView().gpr[5] ==
              0x8123456789ABCDEFULL);
        CHECK(cpu->getNIP() == kEntry + 8U);
        CHECK((cpu->getMSR() & (MSR_PR | MSR_HV)) == 0);
    }
    focusedChecks += checks - firstCheck;
}

void testPVRAndUnrelatedSPRIsolation() {
    std::puts("[phase33-pvr-and-unknown-spr-isolation]");
    const int firstCheck = checks;
    for (uint16_t spr : {SPR_SPRG0, SPR_SPRG2, SPR_SPRG3,
                         SPR_HSPRG0, SPR_HSPRG1, uint16_t{999}}) {
        const uint32_t mtsprWord = encodeMtspr(3U, spr);
        const uint16_t low = static_cast<uint16_t>((mtsprWord >> 16U) & 31U);
        const uint16_t high = static_cast<uint16_t>((mtsprWord >> 11U) & 31U);
        CHECK(((high << 5U) | low) == spr);
        CHECK(!PPC64ISAPlugin::decodeWord(encodeMfspr(5U, spr)).supported);
        const auto unsupported = PPC64ISAPlugin::decodeWord(mtsprWord);
        CHECK(!unsupported.supported && unsupported.kind == DecodedKind::MTSPR);
        CHECK(unsupported.sprn == spr);
    }
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {encodeMtspr(3U, SPR_SPRG1),
                              encodeMtspr(4U, SPR_PVR),
                              encodeMfspr(6U, SPR_PVR),
                              encodeMfspr(7U, SPR_SPRG1)}));
    auto* cpu = vm.getPPC64ISAPlugin();
    CHECK(cpu != nullptr);
    if (cpu != nullptr) {
        auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
        state.msr = MSR_SF | MSR_RI;
        state.gpr[3] = 0x8000000000000001ULL;
        state.gpr[4] = 0xFFFFFFFFFFFFFFFFULL;
        CHECK(vm.step());
        const uint64_t beforePvrWrite = cpu->getSPRG1();
        CHECK(vm.step());
        CHECK(cpu->getSPRG1() == beforePvrWrite);
        CHECK(state.gpr[4] == 0xFFFFFFFFFFFFFFFFULL);
        CHECK(vm.step());
        CHECK(state.gpr[6] == PPC64_POWER9_PVR);
        CHECK(vm.step());
        CHECK(state.gpr[7] == beforePvrWrite);
        CHECK(cpu->getSPRG1() == beforePvrWrite);
    }

    VirtualMachine hypervisorSpr(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(hypervisorSpr,
                        {encodeMtspr(3U, SPR_SPRG1),
                         encodeMtspr(4U, SPR_HSPRG0)}));
    auto* hypervisorCpu = hypervisorSpr.getPPC64ISAPlugin();
    CHECK(hypervisorCpu != nullptr);
    if (hypervisorCpu != nullptr) {
        auto& state = dynamic_cast<PPC64ISAState&>(hypervisorCpu->getState());
        state.msr = MSR_SF | MSR_RI;
        state.gpr[3] = 0x8123456789ABCDEFULL;
        state.gpr[4] = 0xFEDCBA9876543210ULL;
        CHECK(hypervisorSpr.step());
        const PPC64RegisterView before = hypervisorSpr.getPPC64RegisterView();
        CHECK(!hypervisorSpr.step());
        const PPC64RegisterView after = hypervisorSpr.getPPC64RegisterView();
        CHECK(hypervisorCpu->hasFault());
        CHECK(hypervisorCpu->getLastFault().category ==
              PPC64FaultCategory::INVALID_ENCODING);
        CHECK(sameRegisters(before, after));
        CHECK(hypervisorCpu->getSPRG1() == 0x8123456789ABCDEFULL);
        CHECK(state.gpr[4] == 0xFEDCBA9876543210ULL);
    }
    focusedChecks += checks - firstCheck;
}

void testLifecycleOwnershipAndCheckpoint() {
    std::puts("[phase33-reset-vcpu-lpid-pause-checkpoint]");
    const int firstCheck = checks;
    const auto program = std::vector<uint32_t>{encodeMtspr(3U, SPR_SPRG1),
                                                 encodeMfspr(5U, SPR_SPRG1),
                                                 encodeAddi(6U, 6U, 1)};
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    VirtualMachine other(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, program));
    CHECK(prepareProgram(other, program));
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* otherCpu = other.getPPC64ISAPlugin();
    auto* manager = vm.getPPC64PartitionManager();
    CHECK(cpu != nullptr && otherCpu != nullptr && manager != nullptr);
    if (cpu == nullptr || otherCpu == nullptr || manager == nullptr) return;
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    auto& otherState = dynamic_cast<PPC64ISAState&>(otherCpu->getState());
    state.msr = MSR_SF | MSR_RI;
    state.gpr[3] = 0xA1B2C3D4E5F60718ULL;
    otherState.msr = MSR_SF | MSR_RI;
    otherState.gpr[3] = 0x8000000000001234ULL;
    CHECK(cpu->getSPRG1() == 0U && otherCpu->getSPRG1() == 0U);
    CHECK(vm.step());
    CHECK(other.step());
    CHECK(cpu->getSPRG1() == 0xA1B2C3D4E5F60718ULL);
    CHECK(otherCpu->getSPRG1() == 0x8000000000001234ULL);
    CHECK(cpu->getSPRG1() != otherCpu->getSPRG1());

    std::string reason;
    CHECK(manager->configurePartitionTable(vm.getMemory(), 0x40000,
          PPC64_POWER9_PARTITION_TABLE_PATS, reason));
    auto lpid1 = manager->createPartition(1U, reason);
    auto lpid2 = manager->createPartition(2U, reason);
    CHECK(lpid1 != nullptr && lpid2 != nullptr);
    if (lpid1 && lpid2) {
        CHECK(cpu->activatePartitionContext(lpid1, reason));
        CHECK(cpu->getActiveLPID() == 1U);
        CHECK(cpu->getSPRG1() == 0xA1B2C3D4E5F60718ULL);
        CHECK(cpu->activatePartitionContext(lpid2, reason));
        CHECK(cpu->getActiveLPID() == 2U);
        // SPRG1 belongs to this VM's single vCPU; LPID selects translation
        // context and does not create a second architectural register bank.
        CHECK(cpu->getSPRG1() == 0xA1B2C3D4E5F60718ULL);
    }
    cpu->deactivatePartitionContext();
    CHECK(vm.pause());
    CHECK(vm.resume());
    CHECK(vm.getPPC64RegisterView().sprg1 == 0xA1B2C3D4E5F60718ULL);
    CHECK(vm.step());
    CHECK(vm.getPPC64RegisterView().gpr[5] == 0xA1B2C3D4E5F60718ULL);

    const std::filesystem::path checkpoint = runDirectory / "sprg1.gxcp";
    VirtualMachine checkpointVM(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(checkpointVM, program));
    auto* checkpointCpu = checkpointVM.getPPC64ISAPlugin();
    CHECK(checkpointCpu != nullptr);
    if (checkpointCpu == nullptr) return;
    auto& checkpointState = dynamic_cast<PPC64ISAState&>(checkpointCpu->getState());
    checkpointState.msr = MSR_SF | MSR_RI;
    checkpointState.gpr[3] = 0xA1B2C3D4E5F60718ULL;
    checkpointState.srr0 = 0x1020304050607080ULL;
    checkpointState.srr1 = 0x8877665544332211ULL;
    checkpointState.dar = 0xDEADBEEF01234567ULL;
    checkpointState.dsisr = 0xAABBCCDDU;
    checkpointState.pidr = 0x1234U;
    checkpointState.hsrr0 = 0x0123456789ABCDEFULL;
    checkpointState.hsrr1 = 0xFEDCBA9876543210ULL;
    checkpointState.hdar = 0x1122334455667788ULL;
    checkpointState.hdsisr = 0x55667788U;
    checkpointState.dec = 0x12345678U;
    checkpointState.decArmed = true;
    CHECK(checkpointVM.step());
    CHECK(checkpointCpu->getSPRG1() == 0xA1B2C3D4E5F60718ULL);
    CHECK(checkpointVM.pause());
    const std::vector<uint8_t> cpuBytes = checkpointCpu->serialize_state();
    CHECK(cpuBytes.size() == PPC64ISAState::v6Size());
    CHECK(cpuBytes.size() >= 8U && cpuBytes[4] == 6U);
    CHECK(VMCheckpointCodec::write(checkpointVM, checkpoint.string(),
                                   "ppc64-phase33-sprg1", &reason));
    VirtualMachine restored(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(restored, program));
    CHECK(VMCheckpointCodec::read(restored, checkpoint.string(),
                                  "ppc64-phase33-sprg1", &reason));
    auto* restoredCpu = restored.getPPC64ISAPlugin();
    CHECK(restoredCpu != nullptr);
    if (restoredCpu != nullptr) {
        CHECK(sameRegisters(checkpointVM.getPPC64RegisterView(),
                            restored.getPPC64RegisterView()));
        CHECK(restoredCpu->getSPRG1() == 0xA1B2C3D4E5F60718ULL);
        CHECK(checkpointVM.resume());
        CHECK(restored.resume());
        CHECK(restored.step());
        CHECK(checkpointVM.step());
        CHECK(restored.getPPC64RegisterView().gpr[5] ==
              0xA1B2C3D4E5F60718ULL);
        CHECK(sameRegisters(checkpointVM.getPPC64RegisterView(),
                            restored.getPPC64RegisterView()));
        CHECK(restoredCpu->getSPRG1() == 0xA1B2C3D4E5F60718ULL);
    }

    // Every accepted older CPU-state payload remains readable and defaults
    // the newly modeled SPRG1 field to its reset value.
    for (uint32_t version = 1U; version <= 5U; ++version) {
        PPC64ISAState oldState;
        std::vector<uint8_t> bytes;
        if (version == 1U) {
            bytes.resize(STATE_SIZE);
            oldState.serialize(bytes.data());
        } else if (version == 2U) {
            bytes.resize(PPC64ISAState::v2Size());
            oldState.serializeV2(bytes.data());
        } else if (version == 3U) {
            oldState.pidr = 1U;
            bytes.resize(PPC64ISAState::v3Size());
            oldState.serializeV3(bytes.data());
        } else if (version == 4U) {
            oldState.pidr = 1U;
            oldState.hsrr0 = 0x1234U;
            bytes.resize(PPC64ISAState::v4Size());
            oldState.serializeV4(bytes.data());
        } else {
            oldState.pidr = 1U;
            oldState.hsrr0 = 0x1234U;
            oldState.dec = 125U;
            oldState.decArmed = true;
            bytes.resize(PPC64ISAState::v5Size());
            oldState.serializeV5(bytes.data());
        }
        PPC64ISAPlugin legacyCpu;
        CHECK(legacyCpu.deserialize_state(bytes));
        CHECK(legacyCpu.getSPRG1() == 0U);
    }

    CHECK(vm.reset());
    CHECK(vm.getPPC64RegisterView().sprg1 == 0U);
    CHECK(otherCpu->getSPRG1() == 0x8000000000001234ULL);
    focusedChecks += checks - firstCheck;
    std::ostringstream report;
    report << "cpu_state_version=6\nsprg1_storage=per-vcpu\n"
           << "lpid1_to_lpid2_register_banking=false\n"
           << "vm_a_vm_b_independent=true\n"
           << "platform_vcpu_limit=1; two-vCPU construction rejected\n"
           << "pause_resume_preserved=true\n"
           << "full_vm_checkpoint_readback=0xc000000001f42380\n"
           << "legacy_cpu_payload_versions=1,2,3,4,5 accepted; SPRG1=0\n"
           << "reset_value=0\n";
    CHECK(writeText(runDirectory / "lifecycle-checkpoint.txt", report.str()));
}

void testHypervisorSupervisorAccess() {
    std::puts("[phase33-hypervisor-context-access]");
    const int firstCheck = checks;
    VirtualMachine vm(kRamSize, 1, "PPC64", platformConfig());
    CHECK(prepareProgram(vm, {encodeMtspr(3U, SPR_SPRG1),
                              encodeMfspr(5U, SPR_SPRG1)}));
    auto* cpu = vm.getPPC64ISAPlugin();
    std::string reason;
    CHECK(cpu != nullptr);
    if (cpu == nullptr) return;
    CHECK(cpu->configureHypervisorMemory(vm.getMemory(), 0, 0x1000U, reason));
    writeWord(vm.getMemory(), 0x100U, encodeMtspr(3U, SPR_SPRG1));
    writeWord(vm.getMemory(), 0x104U, encodeMfspr(5U, SPR_SPRG1));
    auto& state = dynamic_cast<PPC64ISAState&>(cpu->getState());
    state.gpr[3] = 0xFEDCBA9876543210ULL;
    cpu->setMSR(MSR_SF | MSR_HV);
    cpu->setPC(0x100U);
    CHECK(vm.step());
    CHECK(cpu->getSPRG1() == 0xFEDCBA9876543210ULL);
    CHECK(vm.step());
    CHECK(vm.getPPC64RegisterView().gpr[5] == 0xFEDCBA9876543210ULL);
    CHECK(cpu->getMSR() == (MSR_SF | MSR_HV));
    focusedChecks += checks - firstCheck;
}

std::filesystem::path kernelPath() {
    if (const char* root = std::getenv("GUIDEXOS_PPC64_PHASE20R1_ROOT")) {
        return std::filesystem::path(root) / "candidate" /
            "vmlinuz-7.2.14+deb14-powerpc64";
    }
    return R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase20R1\candidate\vmlinuz-7.2.14+deb14-powerpc64)";
}

std::filesystem::path configPath() {
    return kernelPath().parent_path() / "config-7.2.14+deb14-powerpc64";
}

std::filesystem::path fdtPath() {
    if (const char* root = std::getenv("GUIDEXOS_PPC64_PHASE28_RUN")) {
        return std::filesystem::path(root) / "entry-fdt.dtb";
    }
    return R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase28\ctest-final\run-1793798021385\entry-fdt.dtb)";
}

std::string quote(const std::filesystem::path& path) {
    return "\"" + path.string() + "\"";
}

bool sha256File(const std::filesystem::path& input,
                const std::filesystem::path& output, std::string& hash) {
    const std::string command =
        "python -c \"import hashlib,sys;print(hashlib.sha256(open(sys.argv[1],'rb').read()).hexdigest())\" " +
        quote(input) + " > " + quote(output) + " 2>&1";
    if (std::system(command.c_str()) != 0) return false;
    std::ifstream hashFile(output);
    std::getline(hashFile, hash);
    return hashFile.good() || hashFile.eof();
}

bool verifyLinuxArtifact(const std::filesystem::path& kernel,
                         const std::filesystem::path& output) {
#ifndef PPC64_PHASE33_SOURCE_DIR
#define PPC64_PHASE33_SOURCE_DIR "."
#endif
    const auto source = std::filesystem::path(PPC64_PHASE33_SOURCE_DIR);
    const auto manifest = source / "docs" / "ppc64" /
        "PPC64_PHASE20R1_LINUX_KERNEL_MANIFEST.json";
    const auto artifactRoot = kernel.parent_path().parent_path();
    const std::string command = "python " +
        quote(source / "tools" / "ppc64_linux_artifact_verify.py") +
        " --kernel " + quote(kernel) + " --manifest " + quote(manifest) +
        " --artifact-root " + quote(artifactRoot) + " > " + quote(output) +
        " 2>&1";
    return std::system(command.c_str()) == 0;
}

bool inspectLinuxSymbols(const std::filesystem::path& kernel,
                         const std::filesystem::path& output) {
#ifndef PPC64_PHASE33_SOURCE_DIR
#define PPC64_PHASE33_SOURCE_DIR "."
#endif
    const auto script = std::filesystem::path(PPC64_PHASE33_SOURCE_DIR) /
        "tools" / "ppc64_phase33_elf_inspect.py";
    const std::string command = "python " + quote(script) + " --kernel " +
        quote(kernel) + " --output " + quote(output) + " > " +
        quote(runDirectory / "linux-symbol-inspection.log") + " 2>&1";
    return std::system(command.c_str()) == 0;
}

bool configureLinuxPartition(
    VirtualMachine& vm,
    std::shared_ptr<PPC64PartitionContext>& context,
    std::string& reason) {
    auto* memory = dynamic_cast<Memory*>(&vm.getMemory());
    auto* manager = vm.getPPC64PartitionManager();
    auto* plugin = vm.getPPC64ISAPlugin();
    if (memory == nullptr || manager == nullptr || plugin == nullptr) {
        reason = "Linux setup lacks PPC64 Memory, partition manager, or CPU";
        return false;
    }
    constexpr uint64_t ptcr = 0x04000000ULL;
    constexpr uint64_t root = 0x04010000ULL;
    constexpr uint64_t l1 = 0x04020000ULL;
    constexpr uint64_t l2 = 0x04021000ULL;
    constexpr uint64_t l3Base = 0x04022000ULL;
    if (!manager->configurePartitionTable(
            *memory, ptcr, PPC64_POWER9_PARTITION_TABLE_PATS, reason)) {
        return false;
    }
    context = manager->createPartition(1U, reason);
    if (!context) return false;
    constexpr uint64_t valid = 0x8000000000000000ULL;
    constexpr uint64_t leaf = 0x4000000000000000ULL;
    constexpr uint64_t reference = 0x100ULL;
    constexpr uint64_t change = 0x080ULL;
    constexpr uint64_t rpn = 0x01FFFFFFFFFFF000ULL;
    constexpr uint64_t readWriteExecute = 0x3ULL;
    constexpr uint64_t rts = 21;
    const uint64_t rootDescriptor = (root & 0x0FFFFFFFFFFFFF00ULL) |
        ((rts & 0x18ULL) << 58U) | ((rts & 0x7ULL) << 5U) | 13ULL;
    auto writeBE64 = [](IMemory& memory, uint64_t address, uint64_t value) {
        uint8_t bytes[8]{};
        for (unsigned i = 0; i < 8U; ++i) {
            bytes[i] = static_cast<uint8_t>(value >> (56U - i * 8U));
        }
        memory.Write(address, bytes, sizeof(bytes));
    };
    writeBE64(*memory, root, valid | l1 | 9ULL);
    writeBE64(*memory, l1, valid | l2 | 9ULL);
    for (uint64_t i = 0; i < 64U; ++i) {
        const uint64_t l3 = l3Base + i * 0x1000ULL;
        writeBE64(*memory, l2 + i * 8ULL, valid | l3 | 9ULL);
        for (uint64_t j = 0; j < 512U; ++j) {
            const uint64_t gra = (i * 512ULL + j) * 0x1000ULL;
            writeBE64(*memory, l3 + j * 8ULL,
                valid | leaf | reference | change | (gra & rpn) |
                readWriteExecute);
        }
    }
    writeBE64(*memory, ptcr + 16ULL, PPC64_PATE0_HR | rootDescriptor);
    writeBE64(*memory, ptcr + 24ULL, 0);
    return manager->registerPrivateBackingRange(context, 0, kLinuxRamSize,
                                                reason) &&
        plugin->activatePartitionContext(context, reason);
}

struct AuthenticFscrAccess {
    bool write = false;
    bool retired = false;
    uint64_t nip = 0;
    uint64_t operand = 0;
    uint64_t fscrBefore = 0;
    uint64_t fscrAfter = 0;
    uint64_t readback = 0;
    uint32_t raw = 0;
    uint8_t reg = 0;
    uint16_t lpid = 0;
    std::string disassembly;
};

struct AuthenticReplay {
    bool setup = false;
    bool fetchedFrontier = false;
    bool frontierRetired = false;
    bool pointerMapped = false;
    bool fdtMatches = false;
    bool hvBranchTaken = false;
    bool setupPacaReturned = false;
    bool stoppedOnUnsupported = false;
    bool extswFetched = false;
    bool extswRetired = false;
    bool rldicFetched = false;
    bool rldicRetired = false;
    bool dcbtFetched = false;
    bool dcbtRetired = false;
    bool sldFetched = false;
    bool sldRetired = false;
    bool srdFetched = false;
    bool srdRetired = false;
    bool subficFetched = false;
    bool subficRetired = false;
    bool cntlzdFetched = false;
    bool cntlzdRetired = false;
    bool mtocrfFetched = false;
    bool mtocrfRetired = false;
    bool negFetched = false;
    bool negRetired = false;
    bool negFetchTranslated = false;
    bool negFetchExecuteAllowed = false;
    bool negAlignmentFetched = false;
    bool negAlignmentRetired = false;
    bool negDcbtFetched = false;
    bool negDcbtRetired = false;
    bool fscrFetched = false;
    bool fscrRetired = false;
    bool fscrWriteFetched = false;
    bool fscrWriteRetired = false;
    bool fscrEntryTransferCaptured = false;
    bool fscrEntryBranchTaken = false;
    bool fscrEntryBranchLink = false;
    uint64_t prefixRetired = 0;
    uint64_t continuationRetired = 0;
    uint64_t totalRetired = 0;
    uint64_t totalRetiredBeforeExtsw = 0;
    uint64_t rldicPostRetired = 0;
    uint64_t dcbtEffectiveAddress = 0;
    uint64_t dcbtStorageEffectiveAddress = 0;
    uint64_t sldShiftCount = 0;
    uint64_t sldExpected = 0;
    uint64_t srdShiftCount = 0;
    uint64_t srdExpected = 0;
    uint64_t srdCyclesBefore = 0;
    uint64_t srdCyclesAfter = 0;
    uint64_t srdTimebaseBefore = 0;
    uint64_t srdTimebaseAfter = 0;
    uint64_t srdRamBefore = 0;
    uint64_t srdRamAfter = 0;
    uint64_t subficCyclesBefore = 0;
    uint64_t subficCyclesAfter = 0;
    uint64_t subficTimebaseBefore = 0;
    uint64_t subficTimebaseAfter = 0;
    uint64_t subficRamBefore = 0;
    uint64_t subficRamAfter = 0;
    uint64_t cntlzdNip = 0;
    uint64_t cntlzdCyclesBefore = 0;
    uint64_t cntlzdCyclesAfter = 0;
    uint64_t cntlzdTimebaseBefore = 0;
    uint64_t cntlzdTimebaseAfter = 0;
    uint64_t cntlzdRamBefore = 0;
    uint64_t cntlzdRamAfter = 0;
    uint64_t cntlzdTotalRetired = 0;
    uint64_t mtocrfCyclesBefore = 0;
    uint64_t mtocrfCyclesAfter = 0;
    uint64_t mtocrfTimebaseBefore = 0;
    uint64_t mtocrfTimebaseAfter = 0;
    uint64_t mtocrfRamBefore = 0;
    uint64_t mtocrfRamAfter = 0;
    uint64_t negNip = 0;
    uint64_t negCyclesBefore = 0;
    uint64_t negCyclesAfter = 0;
    uint64_t negTimebaseBefore = 0;
    uint64_t negTimebaseAfter = 0;
    uint64_t negRamBefore = 0;
    uint64_t negRamAfter = 0;
    uint64_t negFetchBackingAddress = 0;
    uint64_t negAlignmentNip = 0;
    uint64_t negDcbtNip = 0;
    uint64_t negDcbtEffectiveAddress = 0;
    uint16_t mtocrfLPID = 0;
    uint16_t negLPID = 0;
    uint64_t mtocrfFetchBackingAddress = 0;
    bool mtocrfFetchTranslated = false;
    bool mtocrfFetchExecuteAllowed = false;
    uint64_t mtocrfFirstBranchNip = 0;
    uint32_t mtocrfFirstBranchRaw = 0;
    bool mtocrfFirstBranchCaptured = false;
    bool mtocrfFirstBranchTaken = false;
    uint16_t subficLPID = 0;
    uint16_t cntlzdLPID = 0;
    uint64_t subficRetiredAtContinuation = 0;
    uint16_t stopLPID = 0;
    uint64_t sldCyclesBefore = 0;
    uint64_t sldCyclesAfter = 0;
    uint64_t sldTimebaseBefore = 0;
    uint64_t sldTimebaseAfter = 0;
    uint64_t sldRamBefore = 0;
    uint64_t sldRamAfter = 0;
    uint16_t sldLPID = 0;
    uint16_t srdLPID = 0;
    uint64_t sldContextFollowing = 0;
    uint64_t dcbtCyclesBefore = 0;
    uint64_t dcbtCyclesAfter = 0;
    uint64_t dcbtTimebaseBefore = 0;
    uint64_t dcbtTimebaseAfter = 0;
    uint64_t dcbtRamBefore = 0;
    uint64_t dcbtRamAfter = 0;
    uint16_t dcbtLPID = 0;
    uint8_t dcbtTH = 0;
    uint8_t dcbtRA = 0;
    uint8_t dcbtRB = 0;
    bool dcbtFdtPreserved = false;
    bool dcbtFetchTranslated = false;
    bool dcbtFetchExecuteAllowed = false;
    uint64_t dcbtFetchBackingAddress = 0;
    uint64_t dcbtFdtBackingHashBefore = 0;
    uint64_t dcbtFdtBackingHashAfter = 0;
    uint64_t lastSuccessfulNip = 0;
    uint64_t pacaBacking = 0;
    uint64_t pacaBytesHash = 0;
    uint64_t ramBeforeSPRG1 = 0;
    uint64_t ramAfterSPRG1 = 0;
    uint64_t finalRam = 0;
    uint64_t prefixTraceDigest = 14695981039346656037ULL;
    uint64_t traceDigest = 14695981039346656037ULL;
    uint64_t sprg1Reads = 0;
    bool sprg1ReadbackCorrect = true;
    uint32_t rawWord = 0;
    uint32_t extswRawWord = 0;
    uint32_t rldicRawWord = 0;
    uint32_t dcbtRawWord = 0;
    uint32_t sldRawWord = 0;
    uint32_t srdRawWord = 0;
    uint32_t subficRawWord = 0;
    uint32_t cntlzdRawWord = 0;
    uint32_t extsbRawWord = 0;
    uint32_t mtocrfRawWord = 0;
    uint32_t negRawWord = 0;
    uint32_t negAlignmentRawWord = 0;
    uint32_t negDcbtRawWord = 0;
    uint32_t fscrRawWord = 0;
    uint32_t fscrWriteRawWord = 0;
    uint8_t mtocrfFXM = 0;
    uint32_t stopWord = 0;
    uint64_t stopNip = 0;
    uint64_t stopBackingAddress = 0;
    bool stopFetchTranslated = false;
    bool stopFetchExecuteAllowed = false;
    PPC64Fault stopFault{};
    uint64_t extswNip = 0;
    uint16_t extswLPID = 0;
    uint64_t extswRamBefore = 0;
    uint64_t extswRamAfter = 0;
    uint64_t rldicNip = 0;
    uint64_t dcbtNip = 0;
    uint64_t sldNip = 0;
    uint64_t srdNip = 0;
    uint64_t subficNip = 0;
    uint64_t extsbNip = 0;
    uint16_t extsbLPID = 0;
    uint64_t extsbTotalRetiredBefore = 0;
    uint64_t extsbTotalRetired = 0;
    uint64_t extsbCyclesBefore = 0;
    uint64_t extsbCyclesAfter = 0;
    uint64_t extsbTimebaseBefore = 0;
    uint64_t extsbTimebaseAfter = 0;
    uint64_t extsbRamBefore = 0;
    uint64_t extsbRamAfter = 0;
    uint64_t extsbFormatPointer = 0;
    uint64_t extsbFormatCursorPointer = 0;
    bool extsbFormatWindowRead = false;
    std::string extsbFormatWindow;
    uint64_t mtocrfNip = 0;
    uint64_t rldicGuestRealAddress = 0;
    uint64_t rldicFetchBackingAddress = 0;
    uint64_t rldicTagLoadEffectiveAddress = 0;
    uint64_t rldicTagLoadGuestRealAddress = 0;
    uint64_t rldicTagLoadBackingAddress = 0;
    uint64_t rldicJumpTableEffectiveAddress = 0;
    uint64_t rldicJumpTableGuestRealAddress = 0;
    uint64_t rldicJumpTableBackingAddress = 0;
    uint64_t rldicCyclesBefore = 0;
    uint64_t rldicCyclesAfter = 0;
    uint64_t rldicTimebaseBefore = 0;
    uint64_t rldicTimebaseAfter = 0;
    uint16_t rldicLPID = 0;
    bool rldicFetchTranslated = false;
    bool rldicFetchExecuteAllowed = false;
    bool rldicTagLoadTranslated = false;
    bool rldicJumpTableTranslated = false;
    uint32_t rldicTagLoadValue = 0;
    uint32_t rldicJumpTableRaw = 0;
    int32_t rldicJumpTableOffset = 0;
    uint64_t rldicRamBefore = 0;
    uint64_t rldicRamAfter = 0;
    uint64_t fdtBase = 0;
    uint64_t fdtSize = 0;
    uint64_t fdtBackingAddress = 0;
    uint64_t fdtBackingHashBeforeRldic = 0;
    uint64_t fdtBackingHashAfterRldic = 0;
    bool fdtBackingMapped = false;
    bool fdtBackingMatches = false;
    bool fdtBackingPreservedByRldic = false;
    uint64_t msrAtFrontier = 0;
    uint32_t crAtFrontier = 0;
    uint32_t xerAtFrontier = 0;
    uint64_t lpidAtFrontier = 0;
    uint64_t initialSprg1 = 0;
    uint64_t finalSprg1 = 0;
    uint64_t fscrNip = 0;
    uint64_t fscrValueBefore = 0;
    uint64_t fscrValueAfter = 0;
    uint64_t fscrCyclesBefore = 0;
    uint64_t fscrCyclesAfter = 0;
    uint64_t fscrTimebaseBefore = 0;
    uint64_t fscrTimebaseAfter = 0;
    uint64_t fscrRamBefore = 0;
    uint64_t fscrRamAfter = 0;
    uint16_t fscrLPID = 0;
    uint16_t fscrLPIDAfter = 0;
    bool mmcraFetched = false;
    bool mmcraRetired = false;
    uint64_t mmcraNip = 0;
    uint32_t mmcraRawWord = 0;
    uint16_t mmcraLPID = 0;
    uint64_t mmcraSourceValue = 0;
    uint64_t mmcraValueBefore = 0;
    uint64_t mmcraValueAfter = 0;
    uint64_t mmcraCyclesBefore = 0;
    uint64_t mmcraCyclesAfter = 0;
    uint64_t mmcraTimebaseBefore = 0;
    uint64_t mmcraTimebaseAfter = 0;
    uint64_t mmcraRamBefore = 0;
    uint64_t mmcraRamAfter = 0;
    bool mmcr0Fetched = false;
    bool mmcr0Retired = false;
    uint64_t mmcr0Nip = 0;
    uint32_t mmcr0RawWord = 0;
    uint16_t mmcr0LPID = 0;
    uint64_t mmcr0SourceValue = 0;
    uint64_t mmcr0ValueBefore = 0;
    uint64_t mmcr0ValueAfter = 0;
    uint64_t mmcr0CyclesBefore = 0;
    uint64_t mmcr0CyclesAfter = 0;
    uint64_t mmcr0TimebaseBefore = 0;
    uint64_t mmcr0TimebaseAfter = 0;
    uint64_t mmcr0RamBefore = 0;
    uint64_t mmcr0RamAfter = 0;
    bool mmcr1Fetched = false;
    bool mmcr1Retired = false;
    uint64_t mmcr1Nip = 0;
    uint32_t mmcr1RawWord = 0;
    uint16_t mmcr1LPID = 0;
    uint64_t mmcr1SourceValue = 0;
    uint64_t mmcr1ValueBefore = 0;
    uint64_t mmcr1ValueAfter = 0;
    uint64_t mmcr1CyclesBefore = 0;
    uint64_t mmcr1CyclesAfter = 0;
    uint64_t mmcr1TimebaseBefore = 0;
    uint64_t mmcr1TimebaseAfter = 0;
    uint64_t mmcr1RamBefore = 0;
    uint64_t mmcr1RamAfter = 0;
    bool mmcr2Fetched = false;
    bool mmcr2Retired = false;
    bool mmcr2FunctionReturned = false;
    uint64_t mmcr2FunctionReturnNip = 0;
    uint64_t mmcr2TotalRetired = 0;
    uint64_t continuationAfterMMCR2 = 0;
    uint64_t mmcr2Nip = 0;
    uint32_t mmcr2RawWord = 0;
    uint16_t mmcr2LPID = 0;
    uint64_t mmcr2SourceValue = 0;
    uint64_t mmcr2ValueBefore = 0;
    uint64_t mmcr2ValueAfter = 0;
    uint64_t mmcr2CyclesBefore = 0;
    uint64_t mmcr2CyclesAfter = 0;
    uint64_t mmcr2TimebaseBefore = 0;
    uint64_t mmcr2TimebaseAfter = 0;
    uint64_t mmcr2RamBefore = 0;
    uint64_t mmcr2RamAfter = 0;
    std::vector<std::string> mmcr2PostInstructions;
    uint64_t fscrWriteNip = 0;
    uint16_t fscrWriteLPID = 0;
    uint64_t fscrWriteSource = 0;
    uint64_t fscrWriteValueBefore = 0;
    uint64_t fscrWriteValueAfter = 0;
    uint64_t fscrEntryBranchNip = 0;
    uint64_t fscrEntryTarget = 0;
    uint64_t fscrEntryCTRBefore = 0;
    uint64_t fscrEntryCTRAfter = 0;
    uint64_t fscrEntryLRBefore = 0;
    uint64_t fscrEntryLRAfter = 0;
    uint32_t fscrEntryBranchRaw = 0;
    uint64_t extswContextFollowing = 0;
    uint64_t rldicContextFollowing = 0;
    std::string decode;
    std::string extswDecode;
    std::string rldicDecode;
    std::string dcbtDecode;
    std::string sldDecode;
    std::string srdDecode;
    std::string subficDecode;
    std::string mtocrfDecode;
    std::string negDecode;
    std::string fscrDecode;
    std::string fscrEntryBranchDisassembly;
    std::vector<std::string> fscrPrecedingInstructions;
    std::vector<std::string> fscrEntryPrecedingInstructions;
    std::vector<AuthenticFscrAccess> fscrAccesses;
    std::string mtocrfFirstBranch;
    std::string stopClass;
    std::string stopDisassembly;
    std::vector<std::string> extswContext;
    std::vector<std::string> rldicContext;
    std::vector<std::string> rldicContinuationTrace;
    std::vector<std::string> dcbtPrecedingInstructions;
    std::vector<std::string> sldPrecedingInstructions;
    std::vector<std::string> sldFollowingInstructions;
    std::vector<std::string> mtocrfPrecedingInstructions;
    std::vector<std::string> mtocrfCR7BranchOutcomes;
    std::vector<std::string> negContinuationTrace;
    std::string error;
    PPC64RegisterView before{};
    PPC64RegisterView after{};
    PPC64RegisterView extswBefore{};
    PPC64RegisterView extswAfter{};
    PPC64RegisterView rldicBefore{};
    PPC64RegisterView rldicAfter{};
    PPC64RegisterView dcbtBefore{};
    PPC64RegisterView dcbtAfter{};
    PPC64RegisterView sldBefore{};
    PPC64RegisterView sldAfter{};
    PPC64RegisterView srdBefore{};
    PPC64RegisterView srdAfter{};
    PPC64RegisterView subficBefore{};
    PPC64RegisterView subficAfter{};
    PPC64RegisterView cntlzdBefore{};
    PPC64RegisterView cntlzdAfter{};
    PPC64RegisterView extsbBefore{};
    PPC64RegisterView extsbAfter{};
    PPC64RegisterView mtocrfBefore{};
    PPC64RegisterView mtocrfAfter{};
    PPC64RegisterView negBefore{};
    PPC64RegisterView negAfter{};
    PPC64RegisterView negAlignmentBefore{};
    PPC64RegisterView negAlignmentAfter{};
    PPC64RegisterView negDcbtBefore{};
    PPC64RegisterView negDcbtAfter{};
    PPC64RegisterView fscrBefore{};
    PPC64RegisterView fscrAfter{};
    PPC64RegisterView fscrWriteBefore{};
    PPC64RegisterView fscrWriteAfter{};
    PPC64RegisterView mmcraBefore{};
    PPC64RegisterView mmcraAfter{};
    PPC64RegisterView mmcr0Before{};
    PPC64RegisterView mmcr0After{};
    PPC64RegisterView mmcr1Before{};
    PPC64RegisterView mmcr1After{};
    PPC64RegisterView mmcr2Before{};
    PPC64RegisterView mmcr2After{};
    PPC64VirtualInterruptSnapshot mmcraInterruptBefore{};
    PPC64VirtualInterruptSnapshot mmcraInterruptAfter{};
    PPC64VirtualInterruptSnapshot mmcr0InterruptBefore{};
    PPC64VirtualInterruptSnapshot mmcr0InterruptAfter{};
    PPC64VirtualInterruptSnapshot mmcr1InterruptBefore{};
    PPC64VirtualInterruptSnapshot mmcr1InterruptAfter{};
    PPC64VirtualInterruptSnapshot mmcr2InterruptBefore{};
    PPC64VirtualInterruptSnapshot mmcr2InterruptAfter{};
    PPC64VirtualInterruptSnapshot cntlzdInterruptBefore{};
    PPC64VirtualInterruptSnapshot cntlzdInterruptAfter{};
    PPC64VirtualInterruptSnapshot extsbInterruptBefore{};
    PPC64VirtualInterruptSnapshot extsbInterruptAfter{};
    std::string cntlzdDecode;
    std::string cntlzdTraceLine;
    std::vector<std::string> cntlzdPrecedingInstructions;
    std::vector<std::string> cntlzdFollowingInstructions;
    bool extsbFetched = false;
    bool extsbRetired = false;
    std::string extsbDecode;
    std::string extsbTraceLine;
    std::vector<std::string> extsbPrecedingInstructions;
    std::vector<std::string> extsbFollowingInstructions;
    bool sradiFetched = false;
    bool sradiRetired = false;
    uint64_t sradiNip = 0;
    uint64_t sradiTotalRetiredBefore = 0;
    uint64_t sradiTotalRetired = 0;
    uint64_t sradiCyclesBefore = 0;
    uint64_t sradiCyclesAfter = 0;
    uint64_t sradiTimebaseBefore = 0;
    uint64_t sradiTimebaseAfter = 0;
    uint64_t sradiRamBefore = 0;
    uint64_t sradiRamAfter = 0;
    uint16_t sradiLPID = 0;
    uint32_t sradiRawWord = 0;
    PPC64RegisterView sradiBefore{};
    PPC64RegisterView sradiAfter{};
    PPC64VirtualInterruptSnapshot sradiInterruptBefore{};
    PPC64VirtualInterruptSnapshot sradiInterruptAfter{};
    std::string sradiDecode;
    std::string sradiTraceLine;
    std::vector<std::string> sradiPrecedingInstructions;
    std::vector<std::string> sradiFollowingInstructions;
    bool extshFetched = false;
    bool extshRetired = false;
    uint64_t extshNip = 0;
    uint64_t extshTotalRetiredBefore = 0;
    uint64_t extshTotalRetired = 0;
    uint64_t extshCyclesBefore = 0;
    uint64_t extshCyclesAfter = 0;
    uint64_t extshTimebaseBefore = 0;
    uint64_t extshTimebaseAfter = 0;
    uint64_t extshRamBefore = 0;
    uint64_t extshRamAfter = 0;
    uint16_t extshLPID = 0;
    uint32_t extshRawWord = 0;
    bool extshStackMapped = false;
    uint64_t extshStackGuestReal = 0;
    uint64_t extshStackBackingAddress = 0;
    std::vector<uint8_t> extshStackWindow;
    PPC64RegisterView extshBefore{};
    PPC64RegisterView extshAfter{};
    PPC64VirtualInterruptSnapshot extshInterruptBefore{};
    PPC64VirtualInterruptSnapshot extshInterruptAfter{};
    bool phase51BclrFetched = false;
    bool phase51BclrRetired = false;
    uint64_t phase51BclrTotalRetiredBefore = 0;
    uint64_t phase51BclrTotalRetired = 0;
    uint64_t phase51BclrCyclesBefore = 0;
    uint64_t phase51BclrCyclesAfter = 0;
    uint64_t phase51BclrTimebaseBefore = 0;
    uint64_t phase51BclrTimebaseAfter = 0;
    uint64_t phase51BclrRamBefore = 0;
    uint64_t phase51BclrRamAfter = 0;
    uint16_t phase51BclrLPID = 0;
    uint32_t phase51BclrRawWord = 0;
    uint8_t phase51BclrBH = 0;
    PPC64RegisterView phase51BclrBefore{};
    PPC64RegisterView phase51BclrAfter{};
    PPC64VirtualInterruptSnapshot phase51BclrInterruptBefore{};
    PPC64VirtualInterruptSnapshot phase51BclrInterruptAfter{};
    std::string phase51BclrDecode;
    bool phase52NorFetched = false;
    bool phase52NorRetired = false;
    uint64_t phase52NorTotalRetiredBefore = 0;
    uint64_t phase52NorCyclesBefore = 0;
    uint64_t phase52NorCyclesAfter = 0;
    uint64_t phase52NorTimebaseBefore = 0;
    uint64_t phase52NorTimebaseAfter = 0;
    uint64_t phase52NorRamBefore = 0;
    uint64_t phase52NorRamAfter = 0;
    uint16_t phase52NorLPID = 0;
    uint32_t phase52NorRawWord = 0;
    uint64_t phase52NorLoadEffectiveAddress = 0;
    uint64_t phase52NorLoadGuestRealAddress = 0;
    uint64_t phase52NorLoadBackingAddress = 0;
    std::array<uint8_t, 8> phase52NorLoadBytes{};
    bool phase52NorLoadBytesCaptured = false;
    PPC64RegisterView phase52NorBefore{};
    PPC64RegisterView phase52NorAfter{};
    PPC64VirtualInterruptSnapshot phase52NorInterruptBefore{};
    PPC64VirtualInterruptSnapshot phase52NorInterruptAfter{};
    std::string phase52NorDecode;
    std::vector<std::string> phase52NorPrecedingInstructions;
    std::vector<std::array<uint64_t, 32>> phase52NorPrecedingGprs;
    std::vector<std::string> phase52NorFollowingInstructions;
    bool phase53DivwFetched = false;
    bool phase53DivwRetired = false;
    uint64_t phase53DivwTotalRetiredBefore = 0;
    uint64_t phase53DivwTotalRetired = 0;
    uint64_t phase53DivwCyclesBefore = 0;
    uint64_t phase53DivwCyclesAfter = 0;
    uint64_t phase53DivwTimebaseBefore = 0;
    uint64_t phase53DivwTimebaseAfter = 0;
    uint64_t phase53DivwRamBefore = 0;
    uint64_t phase53DivwRamAfter = 0;
    uint16_t phase53DivwLPID = 0;
    uint32_t phase53DivwRawWord = 0;
    PPC64RegisterView phase53DivwBefore{};
    PPC64RegisterView phase53DivwAfter{};
    PPC64VirtualInterruptSnapshot phase53DivwInterruptBefore{};
    PPC64VirtualInterruptSnapshot phase53DivwInterruptAfter{};
    std::string phase53DivwDecode;
    bool phase54MullwFetched = false;
    bool phase54MullwRetired = false;
    uint64_t phase54MullwTotalRetiredBefore = 0;
    uint64_t phase54MullwTotalRetired = 0;
    uint64_t phase54MullwCyclesBefore = 0;
    uint64_t phase54MullwCyclesAfter = 0;
    uint64_t phase54MullwTimebaseBefore = 0;
    uint64_t phase54MullwTimebaseAfter = 0;
    uint64_t phase54MullwRamBefore = 0;
    uint64_t phase54MullwRamAfter = 0;
    uint16_t phase54MullwLPID = 0;
    uint32_t phase54MullwRawWord = 0;
    PPC64RegisterView phase54MullwBefore{};
    PPC64RegisterView phase54MullwAfter{};
    PPC64VirtualInterruptSnapshot phase54MullwInterruptBefore{};
    PPC64VirtualInterruptSnapshot phase54MullwInterruptAfter{};
    std::string phase54MullwDecode;
    std::vector<std::string> phase54MullwPrecedingInstructions;
    std::vector<std::array<uint64_t, 32>> phase54MullwPrecedingGprs;
    std::vector<std::string> phase54MullwFollowingInstructions;
    std::vector<PPC64RegisterView> phase54MullwFollowingStates;
    bool mulldFetched = false, mulldRetired = false;
    uint64_t mulldTotalBefore = 0, mulldCyclesBefore = 0, mulldCyclesAfter = 0;
    uint64_t mulldTimeBefore = 0, mulldTimeAfter = 0;
    uint64_t mulldRamBefore = 0, mulldRamAfter = 0;
    uint32_t mulldWord = 0;
    PPC64RegisterView mulldBefore{}, mulldAfter{};
    PPC64VirtualInterruptSnapshot mulldInterruptBefore{}, mulldInterruptAfter{};
    std::vector<std::string> mulldPreceding, mulldFollowing;
    bool phase58MulliFetched = false, phase58MulliRetired = false;
    uint64_t phase58MulliTotalBefore = 0, phase58MulliTotalAfter = 0;
    uint64_t phase58MulliCyclesBefore = 0, phase58MulliCyclesAfter = 0;
    uint64_t phase58MulliTimebaseBefore = 0, phase58MulliTimebaseAfter = 0;
    uint64_t phase58MulliRamBefore = 0, phase58MulliRamAfter = 0;
    uint16_t phase58MulliLPID = 0;
    uint32_t phase58MulliRawWord = 0;
    PPC64RegisterView phase58MulliBefore{}, phase58MulliAfter{};
    PPC64VirtualInterruptSnapshot phase58MulliInterruptBefore{};
    PPC64VirtualInterruptSnapshot phase58MulliInterruptAfter{};
    std::string phase58MulliDecode;
    bool phase56MfocrfFetched = false, phase56MfocrfRetired = false;
    uint64_t phase56TotalBefore = 0, phase56CyclesBefore = 0, phase56CyclesAfter = 0;
    uint64_t phase56TimeBefore = 0, phase56TimeAfter = 0;
    uint64_t phase56RamBefore = 0, phase56RamAfter = 0;
    uint32_t phase56Word = 0;
    uint16_t phase56LPID = 0;
    PPC64RegisterView phase56Before{}, phase56After{};
    PPC64VirtualInterruptSnapshot phase56InterruptBefore{}, phase56InterruptAfter{};
    std::vector<std::string> phase56Preceding, phase56Following;
    bool phase55MfcrFetched = false;
    bool phase55MfcrRetired = false;
    uint64_t phase55MfcrTotalBefore = 0;
    uint64_t phase55CyclesBefore = 0, phase55CyclesAfter = 0;
    uint64_t phase55TimeBefore = 0, phase55TimeAfter = 0;
    uint64_t phase55RamBefore = 0, phase55RamAfter = 0;
    uint16_t phase55LPID = 0;
    uint32_t phase55Word = 0;
    bool phase55EntrySeen = false;
    PPC64RegisterView phase55Entry{};
    std::vector<std::string> phase55StopPreceding;
    PPC64RegisterView phase55Before{}, phase55After{};
    PPC64VirtualInterruptSnapshot phase55InterruptBefore{}, phase55InterruptAfter{};
    std::vector<std::string> phase55Preceding, phase55Following;
    std::vector<PPC64RegisterView> phase55FollowingStates;
    std::string extshDecode;
    std::string extshTraceLine;
    std::vector<std::string> extshPrecedingInstructions;
    std::vector<std::string> extshFollowingInstructions;
    PPC64RegisterView final{};
    PPC64VirtualInterruptSnapshot finalInterrupts{};
    uint64_t finalCycles = 0;
    uint64_t finalTimebase = 0;
    std::string trace;
};

void addDigest(uint64_t& digest, uint64_t value) {
    constexpr uint64_t prime = 1099511628211ULL;
    for (unsigned i = 0; i < 8U; ++i) {
        digest ^= static_cast<uint8_t>(value >> (i * 8U));
        digest *= prime;
    }
}

AuthenticReplay runAuthenticLinux(const std::vector<uint8_t>& kernel,
                                 const std::vector<uint8_t>& referenceFdt,
                                 const LinuxElfEvidence& elfEvidence,
                                 bool stopAtExtsw = true,
                                 bool stopAtRldic = false,
                                 uint64_t rldicContinuationBudget = 0,
                                 bool stopAtDcbt = false,
                                 bool stopAtSld = false,
                                 bool retireSubfic = false,
                                 bool stopAtNeg = false,
                                 uint64_t stopAtNip = 0,
                                 uint64_t fscrFunctionEntryNip = 0,
                                 bool retireMMCRA = false,
                                 bool retireMMCR0 = false,
                                 bool stopAtMMCR0 = false,
                                 bool retireMMCR1 = false,
                                 bool retireMMCR2 = false,
                                 bool retireSRADI = false,
                                 bool retireExtsh = false,
                                 uint64_t phase51ExtraContinuationBudget = 0,
                                 bool retireMfcr = false,
                                 bool captureMfocrf = false,
                                 bool capturePhase58Mulli = false) {
    AuthenticReplay result;
    VirtualMachine vm(static_cast<size_t>(kLinuxRamSize), 1, "PPC64",
                      platformConfig());
    if (!vm.init()) {
        result.error = "VirtualMachine::init failed";
        return result;
    }
    PPC64ElfImage elf;
    if (!loadPPC64Elf(vm, kernel, elf, result.error)) return result;
    if (elf.physicalEntry != 0 || elf.physicalBase != 0 ||
        elf.physicalEnd != kKernelEnd || elf.loadSegments.size() != 1U) {
        result.error = "ELF load map differs from authenticated Phase 20R1 image";
        return result;
    }
    std::shared_ptr<PPC64PartitionContext> partition;
    if (!configureLinuxPartition(vm, partition, result.error)) return result;
    auto* cpu = vm.getPPC64ISAPlugin();
    auto* memory = dynamic_cast<Memory*>(&vm.getMemory());
    if (cpu == nullptr || memory == nullptr || !partition ||
        cpu->getActiveLPID() != 1U) {
        result.error = "production VM did not retain PPC64 LPID 1 state";
        return result;
    }
    result.setup = true;
    result.fdtMatches = vm.getPPC64FDT() == referenceFdt;
    if (!result.fdtMatches) {
        result.error = "loaded FDT differs from the authenticated reference FDT";
        return result;
    }
    const PPC64PlatformSnapshot platformSnapshot = vm.getPPC64PlatformSnapshot();
    result.fdtBase = platformSnapshot.memoryLayout.fdtBase;
    result.fdtSize = platformSnapshot.memoryLayout.fdtSize;
    const auto fdtTranslation = PPC64PartitionMMU::translateGuestReal(
        vm.getMemory(), *partition, result.fdtBase & kGuestRealMask,
        PPC64TranslationAccess::READ);
    result.fdtBackingMapped = fdtTranslation.success &&
        fdtTranslation.readAllowed &&
        fdtTranslation.hostBackingAddress <= kLinuxRamSize &&
        referenceFdt.size() <= kLinuxRamSize - fdtTranslation.hostBackingAddress;
    std::vector<uint8_t> fdtBackingBefore;
    std::vector<uint8_t> dcbtFdtBackingBefore;
    if (result.fdtBackingMapped) {
        result.fdtBackingAddress = fdtTranslation.hostBackingAddress;
        fdtBackingBefore.resize(referenceFdt.size());
        memory->ReadGuestReal(result.fdtBackingAddress, fdtBackingBefore.data(),
                              fdtBackingBefore.size());
        result.fdtBackingMatches = fdtBackingBefore == referenceFdt;
        for (uint8_t byte : fdtBackingBefore) {
            result.fdtBackingHashBeforeRldic ^= byte;
            result.fdtBackingHashBeforeRldic *= 1099511628211ULL;
        }
    }

    while (cpu->getNIP() != elfEvidence.sprg1Nip &&
           result.prefixRetired < 3'000'000ULL) {
        const uint64_t before = cpu->getNIP();
        addDigest(result.prefixTraceDigest, before);
        const uint64_t msrBefore = cpu->getMSR();
        const ISADecodeResult branchDecode =
            before == elfEvidence.hvBranchNip ? cpu->decode(vm.getMemory()) :
                                                ISADecodeResult{};
        DecodedInstruction branchInstruction{};
        const bool hasBranchInstruction = branchDecode.internalData != nullptr;
        if (hasBranchInstruction) {
            branchInstruction = *static_cast<const DecodedInstruction*>(
                branchDecode.internalData);
        }
        if (!vm.step()) {
            result.error = "guest stopped before SPRG1 frontier at " + hex(before) +
                ": " + cpu->getLastExecutionDiagnostic();
            return result;
        }
        if (before == elfEvidence.hvBranchNip && hasBranchInstruction &&
            vm.getPPC64RegisterView().nip == elfEvidence.sprg1Nip) {
            result.hvBranchTaken = branchDecode.valid &&
                branchInstruction.kind == DecodedKind::BC &&
                branchInstruction.raw == elfEvidence.hvBranchWord &&
                (msrBefore & MSR_HV) == 0;
        }
        ++result.prefixRetired;
    }
    if (cpu->getNIP() != elfEvidence.sprg1Nip) {
        result.error = "bounded replay ended before the SPRG1 frontier";
        return result;
    }
    result.before = vm.getPPC64RegisterView();
    result.msrAtFrontier = result.before.msr;
    result.crAtFrontier = result.before.cr;
    result.xerAtFrontier = result.before.xer;
    result.lpidAtFrontier = cpu->getActiveLPID();
    result.initialSprg1 = result.before.sprg1;
    const uint64_t gra = elfEvidence.sprg1Nip & kGuestRealMask;
    const auto translation = PPC64PartitionMMU::translateGuestReal(
        vm.getMemory(), *partition, gra, PPC64TranslationAccess::FETCH);
    if (!translation.success || !translation.executeAllowed ||
        translation.hostBackingAddress > kLinuxRamSize - 4U) {
        result.error = "frontier instruction has no executable guest-real mapping";
        return result;
    }
    std::array<uint8_t, 4> bytes{};
    memory->ReadGuestReal(translation.hostBackingAddress, bytes.data(), bytes.size());
    result.rawWord = readBE32(bytes.data());
    const ISADecodeResult decoded = cpu->decode(vm.getMemory());
    if (!decoded.valid || decoded.internalData == nullptr) {
        result.error = "production decoder rejected the fetched SPRG1 instruction";
        return result;
    }
    const auto& instruction =
        *static_cast<const DecodedInstruction*>(decoded.internalData);
    result.decode = decoded.disassembly;
    const uint16_t encodedLow = static_cast<uint16_t>((result.rawWord >> 16U) & 31U);
    const uint16_t encodedHigh = static_cast<uint16_t>((result.rawWord >> 11U) & 31U);
    const uint16_t independentSpr = static_cast<uint16_t>((encodedHigh << 5U) |
                                                          encodedLow);
    result.fetchedFrontier = result.rawWord == elfEvidence.sprg1Word &&
        ((result.rawWord >> 26U) & 0x3FU) == 31U &&
        ((result.rawWord >> 21U) & 31U) == 3U &&
        encodedLow == 17U && encodedHigh == 8U && independentSpr == 273U &&
        ((result.rawWord >> 1U) & 0x3FFU) == 467U &&
        (result.rawWord & 1U) == 0 && instruction.kind == DecodedKind::MTSPR &&
        instruction.sprn == 273U && instruction.rt == 3U &&
        result.decode == "mtspr 273,r3";
    if (!result.fetchedFrontier) {
        result.error = "actual fetched frontier encoding differs from mtspr SPRG1,r3";
        return result;
    }
    if (!result.hvBranchTaken ||
        result.before.gpr[3] != result.before.gpr[13] ||
        result.before.gpr[3] != elfEvidence.bootPaca ||
        result.before.sprg1 != 0 || (result.before.msr & MSR_PR) != 0 ||
        (result.before.msr & MSR_HV) != 0 || result.lpidAtFrontier != 1U) {
        result.error = "live frontier register or execution state differs from Phase 32 evidence";
        return result;
    }

    const auto pacaTranslation = PPC64PartitionMMU::translateGuestReal(
        vm.getMemory(), *partition, result.before.gpr[3] & kGuestRealMask,
        PPC64TranslationAccess::READ);
    result.pointerMapped = pacaTranslation.success && pacaTranslation.readAllowed &&
        pacaTranslation.hostBackingAddress ==
            (elfEvidence.bootPaca & kGuestRealMask) &&
        pacaTranslation.hostBackingAddress < kLinuxRamSize - 32U;
    if (!result.pointerMapped) {
        result.error = "original Linux PACA pointer does not map to guest backing RAM";
        return result;
    }
    result.pacaBacking = pacaTranslation.hostBackingAddress;
    std::array<uint8_t, 32> pacaBytes{};
    memory->ReadGuestReal(result.pacaBacking, pacaBytes.data(), pacaBytes.size());
    for (uint8_t byte : pacaBytes) {
        result.pacaBytesHash ^= byte;
        result.pacaBytesHash *= 1099511628211ULL;
    }

    result.ramBeforeSPRG1 = fingerprintRam(*memory);
    const uint64_t cyclesBefore = vm.getCyclesExecuted();
    const uint64_t timebaseBefore = vm.getPPC64Timebase();
    result.frontierRetired = vm.step();
    result.after = vm.getPPC64RegisterView();
    result.ramAfterSPRG1 = fingerprintRam(*memory);
    if (!result.frontierRetired || result.after.sprg1 != result.before.gpr[3] ||
        result.after.gpr[3] != result.before.gpr[3] ||
        !sameRegistersExceptNipAndSPRG1(result.before, result.after) ||
        result.after.nip != elfEvidence.sprg1Nip + 4U ||
        result.after.cr != result.before.cr || result.after.xer != result.before.xer ||
        result.after.msr != result.before.msr || result.after.lr != result.before.lr ||
        result.after.ctr != result.before.ctr ||
        result.ramAfterSPRG1 != result.ramBeforeSPRG1 ||
        vm.getCyclesExecuted() != cyclesBefore + 1U ||
        vm.getPPC64Timebase() != timebaseBefore + 1U ||
        cpu->getActiveLPID() != 1U || cpu->hasFault()) {
        result.error = "authentic mtspr did not retire with exact architectural effects";
        return result;
    }
    result.continuationRetired = 1U;
    std::ostringstream trace;
    trace << "frontier_nip=" << hex(result.before.nip)
          << " raw=" << wordHex(result.rawWord)
          << " instruction=" << result.decode
          << " r3=" << hex(result.before.gpr[3])
          << " r13=" << hex(result.before.gpr[13])
          << " sprg1_before=" << hex(result.before.sprg1)
          << " sprg1_after=" << hex(result.after.sprg1)
          << " next_nip=" << hex(result.after.nip) << " retired=1\n";
    addDigest(result.traceDigest, result.before.nip);
    addDigest(result.traceDigest, result.rawWord);

    const std::array<uint64_t, 5> stageBudgets{1U, 128U, 1024U, 16384U,
                                               kLinuxBudget};
    std::deque<std::string> lastInstructions;
    std::deque<std::array<uint64_t, 32>> lastGprs;
    std::deque<std::pair<uint32_t, uint32_t>> lastConditions;
    bool stopped = false;
    std::vector<uint64_t> activeStageBudgets(stageBudgets.begin(),
                                             stageBudgets.end());
    uint64_t cumulativeStageTarget = 0;
    if (rldicContinuationBudget != 0U) {
        activeStageBudgets = {1U, 128U, 1024U, 16384U,
                              rldicContinuationBudget};
    }
    if (retireSubfic && !retireMMCR2) {
        activeStageBudgets = {1U, 256U, 4096U, 16384U, 65536U};
    }
    if (retireExtsh) {
        activeStageBudgets = {1U, 256U, 4096U, 16384U,
            65536ULL + phase51ExtraContinuationBudget};
    }
    const bool phase39RetirementMode = retireSubfic && !retireMMCR2;
    for (uint64_t budget : activeStageBudgets) {
        const uint64_t stageTarget = retireMMCR2
            ? (cumulativeStageTarget += budget) : budget;
        while (!stopped && (retireMMCR2
            ? (!result.mmcr2Retired ||
               result.continuationAfterMMCR2 < stageTarget)
            : (phase39RetirementMode
                ? (!result.subficRetired || result.continuationRetired <
                   result.subficRetiredAtContinuation + budget)
                : (rldicContinuationBudget != 0U
                    ? (!result.rldicRetired ||
                       result.rldicPostRetired < budget)
                    : result.continuationRetired < stageTarget)))) {
            const PPC64RegisterView before = vm.getPPC64RegisterView();
            cpu->clearFault();
            const ISADecodeResult next = cpu->decode(vm.getMemory());
            if (!next.valid || next.internalData == nullptr) {
                result.stoppedOnUnsupported = true;
                result.stopClass = "unsupported-or-invalid-instruction";
                result.stopNip = before.nip;
                result.stopDisassembly = next.disassembly;
                result.stopWord = cpu->hasFault() && cpu->getLastFault().hasRaw
                    ? cpu->getLastFault().raw : 0U;
                result.stopLPID = cpu->getActiveLPID();
                result.stopFault = cpu->getLastFault();
                if (result.sldRetired &&
                    result.sldFollowingInstructions.empty()) {
                    std::ostringstream attempted;
                    attempted << "nip=" << hex(before.nip)
                              << " raw=" << wordHex(result.stopWord)
                              << " instruction=" << next.disassembly
                              << " retired=0 R9_input=" << hex(before.gpr[9])
                              << " R6_input=" << hex(before.gpr[6])
                              << " gprs=";
                    for (size_t reg = 0; reg < 32U; ++reg) {
                        attempted << "r" << reg << "=" << hex(before.gpr[reg])
                                  << (reg + 1U == 32U ? "" : ",");
                    }
                    result.sldFollowingInstructions.push_back(attempted.str());
                }
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.stopFetchTranslated = translation.success;
                result.stopFetchExecuteAllowed = translation.executeAllowed;
                result.stopBackingAddress = translation.hostBackingAddress;
                result.stopFault = cpu->getLastFault();
                stopped = true;
                break;
            }
            const auto& following =
                *static_cast<const DecodedInstruction*>(next.internalData);
            if (stopAtNip != 0U && before.nip == stopAtNip) {
                result.stopClass = "explicit-authentic-frontier";
                result.stopNip = before.nip;
                result.stopWord = following.raw;
                result.stopDisassembly = next.disassembly;
                result.stopLPID = cpu->getActiveLPID();
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.stopFetchTranslated = translation.success;
                result.stopFetchExecuteAllowed = translation.executeAllowed;
                result.stopBackingAddress = translation.hostBackingAddress;
                stopped = true;
                break;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCRA && !retireMMCRA) {
                result.stopClass = "explicit-authentic-frontier";
                result.stopNip = before.nip;
                result.stopWord = following.raw;
                result.stopDisassembly = next.disassembly;
                result.stopLPID = cpu->getActiveLPID();
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.stopFetchTranslated = translation.success;
                result.stopFetchExecuteAllowed = translation.executeAllowed;
                result.stopBackingAddress = translation.hostBackingAddress;
                result.mmcraFetched = true;
                result.mmcraNip = before.nip;
                result.mmcraRawWord = following.raw;
                result.mmcraLPID = cpu->getActiveLPID();
                result.mmcraSourceValue = before.gpr[following.rt];
                result.mmcraBefore = before;
                result.mmcraInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.mmcraValueBefore = before.mmcra;
                result.mmcraCyclesBefore = vm.getCyclesExecuted();
                result.mmcraTimebaseBefore = vm.getPPC64Timebase();
                result.mmcraRamBefore = fingerprintRam(*memory);
                stopped = true;
                break;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCRA && !result.mmcraFetched) {
                result.mmcraFetched = true;
                result.mmcraNip = before.nip;
                result.mmcraRawWord = following.raw;
                result.mmcraLPID = cpu->getActiveLPID();
                result.mmcraSourceValue = before.gpr[following.rt];
                result.mmcraBefore = before;
                result.mmcraInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.mmcraValueBefore = before.mmcra;
                result.mmcraCyclesBefore = vm.getCyclesExecuted();
                result.mmcraTimebaseBefore = vm.getPPC64Timebase();
                result.mmcraRamBefore = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR0 && !result.mmcr0Fetched) {
                result.mmcr0Fetched = true;
                result.mmcr0Nip = before.nip;
                result.mmcr0RawWord = following.raw;
                result.mmcr0LPID = cpu->getActiveLPID();
                result.mmcr0SourceValue = before.gpr[following.rt];
                result.mmcr0Before = before;
                result.mmcr0InterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.mmcr0ValueBefore = before.mmcr0;
                result.mmcr0CyclesBefore = vm.getCyclesExecuted();
                result.mmcr0TimebaseBefore = vm.getPPC64Timebase();
                result.mmcr0RamBefore = fingerprintRam(*memory);
                if (stopAtMMCR0 || !retireMMCR0) {
                    result.stopClass = stopAtMMCR0
                        ? "phase43-historical-MMCR0-boundary"
                        : "explicit-authentic-frontier";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    result.stopLPID = cpu->getActiveLPID();
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation =
                        PPC64PartitionMMU::translateGuestReal(
                            vm.getMemory(), *partition, gra,
                            PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed =
                        translation.executeAllowed;
                    result.stopBackingAddress =
                        translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR1 && !result.mmcr1Fetched) {
                result.mmcr1Fetched = true;
                result.mmcr1Nip = before.nip;
                result.mmcr1RawWord = following.raw;
                result.mmcr1LPID = cpu->getActiveLPID();
                result.mmcr1SourceValue = before.gpr[following.rt];
                result.mmcr1Before = before;
                result.mmcr1InterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.mmcr1ValueBefore = before.mmcr1;
                result.mmcr1CyclesBefore = vm.getCyclesExecuted();
                result.mmcr1TimebaseBefore = vm.getPPC64Timebase();
                result.mmcr1RamBefore = fingerprintRam(*memory);
                if (!retireMMCR1) {
                    result.stopClass = "phase44-authenticated-MMCR1-boundary";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    result.stopLPID = cpu->getActiveLPID();
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation =
                        PPC64PartitionMMU::translateGuestReal(
                            vm.getMemory(), *partition, gra,
                            PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed =
                        translation.executeAllowed;
                    result.stopBackingAddress =
                        translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR2 && !result.mmcr2Fetched) {
                result.mmcr2Fetched = true;
                result.mmcr2Nip = before.nip;
                result.mmcr2RawWord = following.raw;
                result.mmcr2LPID = cpu->getActiveLPID();
                result.mmcr2SourceValue = before.gpr[following.rt];
                result.mmcr2Before = before;
                result.mmcr2InterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.mmcr2ValueBefore = before.mmcr2;
                result.mmcr2CyclesBefore = vm.getCyclesExecuted();
                result.mmcr2TimebaseBefore = vm.getPPC64Timebase();
                result.mmcr2RamBefore = fingerprintRam(*memory);
                if (!retireMMCR2) {
                    result.stopClass = "phase46-authenticated-MMCR2-boundary";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    result.stopLPID = cpu->getActiveLPID();
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation =
                        PPC64PartitionMMU::translateGuestReal(
                            vm.getMemory(), *partition, gra,
                            PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed =
                        translation.executeAllowed;
                    result.stopBackingAddress =
                        translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (following.kind == DecodedKind::MFSPR &&
                following.sprn == SPR_FSCR && !result.fscrFetched) {
                result.fscrFetched = true;
                result.fscrNip = before.nip;
                result.fscrRawWord = following.raw;
                result.fscrDecode = next.disassembly;
                result.fscrBefore = before;
                result.fscrValueBefore = before.fscr;
                result.fscrCyclesBefore = vm.getCyclesExecuted();
                result.fscrTimebaseBefore = vm.getPPC64Timebase();
                result.fscrRamBefore = fingerprintRam(*memory);
                result.fscrLPID = cpu->getActiveLPID();
                const size_t contextStart = lastInstructions.size() > 32U
                    ? lastInstructions.size() - 32U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    result.fscrPrecedingInstructions.push_back(
                        lastInstructions[index]);
                }
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_FSCR && !result.fscrWriteFetched) {
                result.fscrWriteFetched = true;
                result.fscrWriteNip = before.nip;
                result.fscrWriteLPID = cpu->getActiveLPID();
                result.fscrWriteRawWord = following.raw;
                result.fscrWriteSource = before.gpr[following.rt];
                result.fscrWriteValueBefore = before.fscr;
                result.fscrWriteBefore = before;
            }
            if (following.kind == DecodedKind::NEG &&
                !result.negFetched) {
                result.negFetched = true;
                result.negNip = before.nip;
                result.negRawWord = following.raw;
                result.negDecode = next.disassembly;
                result.negBefore = before;
                result.negLPID = cpu->getActiveLPID();
                result.negCyclesBefore = vm.getCyclesExecuted();
                result.negTimebaseBefore = vm.getPPC64Timebase();
                result.negRamBefore = fingerprintRam(*memory);
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.negFetchTranslated = translation.success;
                result.negFetchExecuteAllowed = translation.executeAllowed;
                result.negFetchBackingAddress =
                    translation.hostBackingAddress;
                if (stopAtNeg) {
                    result.stopClass = "phase41-neg-checkpoint";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    result.stopLPID = cpu->getActiveLPID();
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed =
                        translation.executeAllowed;
                    result.stopBackingAddress =
                        translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (following.kind == DecodedKind::MTOCRF &&
                !result.mtocrfFetched) {
                result.mtocrfFetched = true;
                result.mtocrfNip = before.nip;
                result.mtocrfRawWord = following.raw;
                result.mtocrfFXM = following.fxm;
                result.mtocrfDecode = next.disassembly;
                result.mtocrfBefore = before;
                result.mtocrfLPID = cpu->getActiveLPID();
                result.mtocrfCyclesBefore = vm.getCyclesExecuted();
                result.mtocrfTimebaseBefore = vm.getPPC64Timebase();
                result.mtocrfRamBefore = fingerprintRam(*memory);
                const size_t contextStart = lastInstructions.size() > 32U
                    ? lastInstructions.size() - 32U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                    << hex(lastGprs[index][reg])
                                    << (reg + 1U == lastGprs[index].size()
                                        ? "" : ",");
                        }
                    }
                    result.mtocrfPrecedingInstructions.push_back(
                        context.str());
                }
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.mtocrfFetchTranslated = translation.success;
                result.mtocrfFetchExecuteAllowed = translation.executeAllowed;
                result.mtocrfFetchBackingAddress =
                    translation.hostBackingAddress;
            }
            if (following.kind == DecodedKind::SUBFIC &&
                !result.subficFetched) {
                result.subficFetched = true;
                result.subficNip = before.nip;
                result.subficRawWord = following.raw;
                result.subficDecode = next.disassembly;
                result.subficBefore = before;
                result.subficLPID = cpu->getActiveLPID();
                result.subficCyclesBefore = vm.getCyclesExecuted();
                result.subficTimebaseBefore = vm.getPPC64Timebase();
                result.subficRamBefore = fingerprintRam(*memory);
                if (!retireSubfic) {
                    result.stopClass = "phase39-subfic-frontier";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    result.stopLPID = cpu->getActiveLPID();
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation = PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, gra,
                        PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed = translation.executeAllowed;
                    result.stopBackingAddress = translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (result.negRetired && !result.negAlignmentFetched &&
                following.kind == DecodedKind::ANDI_DOT) {
                result.negAlignmentFetched = true;
                result.negAlignmentNip = before.nip;
                result.negAlignmentRawWord = following.raw;
                result.negAlignmentBefore = before;
            }
            if (result.negRetired && !result.negDcbtFetched &&
                following.kind == DecodedKind::DCBT) {
                result.negDcbtFetched = true;
                result.negDcbtNip = before.nip;
                result.negDcbtRawWord = following.raw;
                result.negDcbtBefore = before;
                result.negDcbtEffectiveAddress =
                    (following.ra == 0U ? 0U : before.gpr[following.ra]) +
                    before.gpr[following.rb];
            }
            if (result.rldicRetired &&
                following.kind == DecodedKind::LWAX &&
                following.rt == 9U && following.ra == 8U &&
                following.rb == 9U &&
                result.rldicJumpTableEffectiveAddress == 0U) {
                result.rldicJumpTableEffectiveAddress =
                    before.gpr[following.ra] + before.gpr[following.rb];
                result.rldicJumpTableGuestRealAddress =
                    result.rldicJumpTableEffectiveAddress & kGuestRealMask;
                const auto tableTranslation =
                    PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition,
                        result.rldicJumpTableGuestRealAddress,
                        PPC64TranslationAccess::READ);
                result.rldicJumpTableTranslated = tableTranslation.success &&
                    tableTranslation.readAllowed &&
                    tableTranslation.hostBackingAddress <= kLinuxRamSize - 4U;
                if (result.rldicJumpTableTranslated) {
                    result.rldicJumpTableBackingAddress =
                        tableTranslation.hostBackingAddress;
                    std::array<uint8_t, 4> tableBytes{};
                    memory->ReadGuestReal(result.rldicJumpTableBackingAddress,
                                          tableBytes.data(), tableBytes.size());
                    result.rldicJumpTableRaw = readBE32(tableBytes.data());
                    result.rldicJumpTableOffset =
                        static_cast<int32_t>(result.rldicJumpTableRaw);
                }
            }
            if (following.kind == DecodedKind::RLDIC &&
                !result.rldicFetched) {
                result.rldicFetched = true;
                result.rldicNip = before.nip;
                result.rldicRawWord = following.raw;
                result.rldicDecode = next.disassembly;
                result.rldicBefore = before;
                result.rldicLPID = cpu->getActiveLPID();
                result.rldicGuestRealAddress = before.nip & kGuestRealMask;
                const auto rldicFetch = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, result.rldicGuestRealAddress,
                    PPC64TranslationAccess::FETCH);
                result.rldicFetchTranslated = rldicFetch.success;
                result.rldicFetchExecuteAllowed = rldicFetch.executeAllowed;
                result.rldicFetchBackingAddress =
                    rldicFetch.hostBackingAddress;
                result.rldicTagLoadEffectiveAddress = before.gpr[3];
                result.rldicTagLoadGuestRealAddress =
                    before.gpr[3] & kGuestRealMask;
                const auto tagTranslation =
                    PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition,
                        result.rldicTagLoadGuestRealAddress,
                        PPC64TranslationAccess::READ);
                result.rldicTagLoadTranslated = tagTranslation.success &&
                    tagTranslation.readAllowed &&
                    tagTranslation.hostBackingAddress <= kLinuxRamSize - 4U;
                if (result.rldicTagLoadTranslated) {
                    result.rldicTagLoadBackingAddress =
                        tagTranslation.hostBackingAddress;
                    std::array<uint8_t, 4> tagBytes{};
                    memory->ReadGuestReal(result.rldicTagLoadBackingAddress,
                                          tagBytes.data(), tagBytes.size());
                    result.rldicTagLoadValue = readBE32(tagBytes.data());
                }
                result.rldicCyclesBefore = vm.getCyclesExecuted();
                result.rldicTimebaseBefore = vm.getPPC64Timebase();
                result.rldicRamBefore = fingerprintRam(*memory);
                const size_t contextStart = lastInstructions.size() > 16U
                    ? lastInstructions.size() - 16U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                    << hex(lastGprs[index][reg])
                                    << (reg + 1U == lastGprs[index].size()
                                        ? "" : ",");
                        }
                    }
                    result.rldicContext.push_back(context.str());
                }
                if (stopAtRldic) {
                    result.stopClass = "phase34-rldic-frontier";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation = PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, gra,
                        PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed = translation.executeAllowed;
                    result.stopBackingAddress = translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (following.kind == DecodedKind::DCBT && !result.dcbtFetched) {
                result.dcbtFetched = true;
                result.dcbtNip = before.nip;
                result.dcbtRawWord = following.raw;
                result.dcbtDecode = next.disassembly;
                result.dcbtBefore = before;
                result.dcbtTH = following.th;
                result.dcbtRA = following.ra;
                result.dcbtRB = following.rb;
                result.dcbtLPID = cpu->getActiveLPID();
                result.dcbtEffectiveAddress =
                    (following.ra == 0U ? 0U : before.gpr[following.ra]) +
                    before.gpr[following.rb];
                result.dcbtStorageEffectiveAddress =
                    (before.msr & MSR_SF) != 0
                        ? result.dcbtEffectiveAddress
                        : static_cast<uint32_t>(result.dcbtEffectiveAddress);
                const uint64_t dcbtGra = before.nip & kGuestRealMask;
                const auto dcbtFetch = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, dcbtGra,
                    PPC64TranslationAccess::FETCH);
                result.dcbtFetchTranslated = dcbtFetch.success;
                result.dcbtFetchExecuteAllowed = dcbtFetch.executeAllowed;
                result.dcbtFetchBackingAddress = dcbtFetch.hostBackingAddress;
                result.dcbtCyclesBefore = vm.getCyclesExecuted();
                result.dcbtTimebaseBefore = vm.getPPC64Timebase();
                result.dcbtRamBefore = fingerprintRam(*memory);
                const size_t precedingStart = lastInstructions.size() > 16U
                    ? lastInstructions.size() - 16U : 0U;
                for (size_t index = precedingStart;
                     index < lastInstructions.size(); ++index) {
                    result.dcbtPrecedingInstructions.push_back(
                        lastInstructions[index]);
                }
                if (result.fdtBackingMapped) {
                    dcbtFdtBackingBefore.resize(referenceFdt.size());
                    memory->ReadGuestReal(result.fdtBackingAddress,
                        dcbtFdtBackingBefore.data(), dcbtFdtBackingBefore.size());
                    for (uint8_t byte : dcbtFdtBackingBefore) {
                        result.dcbtFdtBackingHashBefore ^= byte;
                        result.dcbtFdtBackingHashBefore *=
                            1099511628211ULL;
                    }
                }
            }
            if (stopAtDcbt && following.kind == DecodedKind::DCBT) {
                result.stopClass = "phase35-dcbt-boundary";
                result.stopNip = before.nip;
                result.stopWord = following.raw;
                result.stopDisassembly = next.disassembly;
                result.stopLPID = cpu->getActiveLPID();
                result.stopFetchTranslated = result.dcbtFetchTranslated;
                result.stopFetchExecuteAllowed =
                    result.dcbtFetchExecuteAllowed;
                result.stopBackingAddress = result.dcbtFetchBackingAddress;
                stopped = true;
                break;
            }
            if (following.kind == DecodedKind::SLD && !result.sldFetched) {
                result.sldFetched = true;
                result.sldNip = before.nip;
                result.sldRawWord = following.raw;
                result.sldDecode = next.disassembly;
                result.sldBefore = before;
                result.sldLPID = cpu->getActiveLPID();
                result.sldShiftCount = before.gpr[following.rb] & 0x7FULL;
                result.sldExpected = result.sldShiftCount < 64U
                    ? before.gpr[following.rt] << result.sldShiftCount : 0U;
                result.sldCyclesBefore = vm.getCyclesExecuted();
                result.sldTimebaseBefore = vm.getPPC64Timebase();
                result.sldRamBefore = fingerprintRam(*memory);
                const size_t contextStart = lastInstructions.size() > 16U
                    ? lastInstructions.size() - 16U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                    << hex(lastGprs[index][reg])
                                    << (reg + 1U == lastGprs[index].size()
                                        ? "" : ",");
                        }
                    }
                    result.sldPrecedingInstructions.push_back(context.str());
                }
                if (stopAtSld) {
                    result.stopClass = "phase36-sld-boundary";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation = PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, gra,
                        PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed = translation.executeAllowed;
                    result.stopBackingAddress = translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            if (following.kind == DecodedKind::SRD && result.sldRetired &&
                before.nip == result.sldAfter.nip && !result.srdFetched) {
                // Capture the first authentic SRD immediately after the
                // Phase 37 SLD from the live VM state. The expected value is
                // computed independently with the architectural seven-bit
                // count and a guarded unsigned host shift.
                result.srdFetched = true;
                result.srdNip = before.nip;
                result.srdRawWord = following.raw;
                result.srdDecode = next.disassembly;
                result.srdBefore = before;
                result.srdLPID = cpu->getActiveLPID();
                result.srdShiftCount = before.gpr[following.rb] & 0x7FULL;
                result.srdExpected = result.srdShiftCount < 64U
                    ? before.gpr[following.rt] >> result.srdShiftCount : 0U;
                result.srdCyclesBefore = vm.getCyclesExecuted();
                result.srdTimebaseBefore = vm.getPPC64Timebase();
                result.srdRamBefore = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::MFSPR && following.sprn == SPR_SPRG1) {
                ++result.sprg1Reads;
            }
            if (following.kind == DecodedKind::CNTLZD &&
                !result.cntlzdFetched) {
                result.cntlzdFetched = true;
                result.cntlzdNip = before.nip;
                result.cntlzdRawWord = following.raw;
                result.cntlzdDecode = next.disassembly;
                result.cntlzdBefore = before;
                result.cntlzdLPID = cpu->getActiveLPID();
                result.cntlzdCyclesBefore = vm.getCyclesExecuted();
                result.cntlzdTimebaseBefore = vm.getPPC64Timebase();
                result.cntlzdRamBefore = fingerprintRam(*memory);
                result.cntlzdInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                const size_t contextStart = lastInstructions.size() > 32U
                    ? lastInstructions.size() - 32U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                << hex(lastGprs[index][reg])
                                << (reg + 1U == lastGprs[index].size()
                                    ? "" : ",");
                        }
                    }
                    result.cntlzdPrecedingInstructions.push_back(
                        context.str());
                }
            }
            if (following.kind == DecodedKind::EXTSB &&
                !result.extsbFetched) {
                result.extsbFetched = true;
                result.extsbNip = before.nip;
                result.extsbRawWord = following.raw;
                result.extsbDecode = next.disassembly;
                result.extsbBefore = before;
                result.extsbLPID = cpu->getActiveLPID();
                result.extsbFormatPointer = before.gpr[7];
                result.extsbFormatCursorPointer = before.gpr[9];
                result.extsbTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.extsbCyclesBefore = vm.getCyclesExecuted();
                result.extsbTimebaseBefore = vm.getPPC64Timebase();
                result.extsbRamBefore = fingerprintRam(*memory);
                result.extsbInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                constexpr size_t formatWindowSize = 16U;
                const uint64_t formatGuestReal =
                    result.extsbFormatPointer & kGuestRealMask;
                const auto formatTranslation =
                    PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, formatGuestReal,
                        PPC64TranslationAccess::READ);
                if (formatTranslation.success &&
                    formatTranslation.readAllowed &&
                    formatTranslation.hostBackingAddress <=
                        memory->GetTotalSize() - formatWindowSize) {
                    std::array<uint8_t, formatWindowSize> formatBytes{};
                    memory->ReadGuestReal(formatTranslation.hostBackingAddress,
                        formatBytes.data(), formatBytes.size());
                    std::ostringstream formatWindow;
                    formatWindow << "bytes=";
                    for (size_t index = 0; index < formatBytes.size(); ++index) {
                        formatWindow << (index == 0U ? "" : " ")
                            << wordHex(formatBytes[index]).substr(6U);
                    }
                    formatWindow << "\ntext=";
                    for (uint8_t byte : formatBytes) {
                        if (byte == 0U) {
                            formatWindow << "\\0";
                            break;
                        }
                        if (byte >= 0x20U && byte <= 0x7EU) {
                            formatWindow << static_cast<char>(byte);
                        } else {
                            formatWindow << "\\x" << std::hex
                                << static_cast<unsigned>(byte) << std::dec;
                        }
                    }
                    result.extsbFormatWindow = formatWindow.str();
                    result.extsbFormatWindowRead = true;
                }
                const size_t contextStart = lastInstructions.size() > 32U
                    ? lastInstructions.size() - 32U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                << hex(lastGprs[index][reg])
                                << (reg + 1U == lastGprs[index].size()
                                    ? "" : ",");
                        }
                    }
                    result.extsbPrecedingInstructions.push_back(
                        context.str());
                }
            }
            if (following.kind == DecodedKind::SRADI &&
                !retireSRADI) {
                // Preserve the accepted Phase 48 endpoint after SRADI becomes
                // implemented: decode the genuine frontier, but leave the
                // instruction unretired for historical replay callers.
                result.stopClass = "explicit-authentic-frontier";
                result.stopNip = before.nip;
                result.stopWord = following.raw;
                result.stopDisassembly = next.disassembly;
                result.stopLPID = cpu->getActiveLPID();
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.stopFetchTranslated = translation.success;
                result.stopFetchExecuteAllowed = translation.executeAllowed;
                result.stopBackingAddress = translation.hostBackingAddress;
                stopped = true;
                break;
            }
            if (following.kind == DecodedKind::EXTSH && !retireExtsh) {
                // Preserve the accepted Phase 49 endpoint when EXTSH is
                // implemented: later authentic Linux replays opt in to
                // retiring this next instruction explicitly.
                result.stopClass = "explicit-authentic-frontier";
                result.stopNip = before.nip;
                result.stopWord = following.raw;
                result.stopDisassembly = next.disassembly;
                result.stopLPID = cpu->getActiveLPID();
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.stopFetchTranslated = translation.success;
                result.stopFetchExecuteAllowed = translation.executeAllowed;
                result.stopBackingAddress = translation.hostBackingAddress;
                stopped = true;
                break;
            }
            if (following.kind == DecodedKind::EXTSH && retireExtsh &&
                !result.extshFetched) {
                result.extshFetched = true;
                result.extshNip = before.nip;
                result.extshRawWord = following.raw;
                result.extshDecode = next.disassembly;
                result.extshBefore = before;
                result.extshLPID = cpu->getActiveLPID();
                result.extshTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.extshCyclesBefore = vm.getCyclesExecuted();
                result.extshTimebaseBefore = vm.getPPC64Timebase();
                result.extshRamBefore = fingerprintRam(*memory);
                result.extshInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.extshStackGuestReal =
                    before.gpr[1] & kGuestRealMask;
                const auto stackTranslation =
                    PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, result.extshStackGuestReal,
                        PPC64TranslationAccess::READ);
                if (stackTranslation.success && stackTranslation.readAllowed &&
                    stackTranslation.hostBackingAddress <=
                        kLinuxRamSize - 256U) {
                    result.extshStackMapped = true;
                    result.extshStackBackingAddress =
                        stackTranslation.hostBackingAddress;
                    result.extshStackWindow.resize(256U);
                    memory->ReadGuestReal(result.extshStackBackingAddress,
                        result.extshStackWindow.data(),
                        result.extshStackWindow.size());
                }
                const size_t contextStart = lastInstructions.size() > 32U
                    ? lastInstructions.size() - 32U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                << hex(lastGprs[index][reg])
                                << (reg + 1U == lastGprs[index].size()
                                    ? "" : ",");
                        }
                    }
                    result.extshPrecedingInstructions.push_back(
                        context.str());
                }
            }
            if (following.kind == DecodedKind::SRADI &&
                retireSRADI && !result.sradiFetched) {
                result.sradiFetched = true;
                result.sradiNip = before.nip;
                result.sradiRawWord = following.raw;
                result.sradiDecode = next.disassembly;
                result.sradiBefore = before;
                result.sradiLPID = cpu->getActiveLPID();
                result.sradiTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.sradiCyclesBefore = vm.getCyclesExecuted();
                result.sradiTimebaseBefore = vm.getPPC64Timebase();
                result.sradiRamBefore = fingerprintRam(*memory);
                result.sradiInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                const size_t contextStart = lastInstructions.size() > 32U
                    ? lastInstructions.size() - 32U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    std::ostringstream context;
                    context << lastInstructions[index] << " gprs=";
                    if (index < lastGprs.size()) {
                        for (size_t reg = 0; reg < lastGprs[index].size(); ++reg) {
                            context << "r" << reg << "="
                                << hex(lastGprs[index][reg])
                                << (reg + 1U == lastGprs[index].size()
                                    ? "" : ",");
                        }
                    }
                    result.sradiPrecedingInstructions.push_back(
                        context.str());
                }
            }
            if (following.kind == DecodedKind::EXTSW && !result.extswFetched) {
                result.extswFetched = true;
                result.extswNip = before.nip;
                result.extswRawWord = following.raw;
                result.extswDecode = next.disassembly;
                result.extswBefore = before;
                result.totalRetiredBeforeExtsw =
                    result.prefixRetired + result.continuationRetired;
                result.extswLPID = cpu->getActiveLPID();
                result.extswRamBefore = fingerprintRam(*memory);
                const size_t contextStart = lastInstructions.size() > 16U
                    ? lastInstructions.size() - 16U : 0U;
                for (size_t index = contextStart;
                     index < lastInstructions.size(); ++index) {
                    result.extswContext.push_back(lastInstructions[index]);
                }
                if (stopAtExtsw) {
                    result.stopClass = "phase33-authenticated-extsw-boundary";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    const uint64_t gra = before.nip & kGuestRealMask;
                    const auto translation = PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, gra,
                        PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = translation.success;
                    result.stopFetchExecuteAllowed = translation.executeAllowed;
                    result.stopBackingAddress = translation.hostBackingAddress;
                    stopped = true;
                    break;
                }
            }
            const bool phase52NorInstruction =
                before.nip == 0xC0000000013B5CF8ULL &&
                following.kind == DecodedKind::NOR &&
                !result.phase52NorFetched;
            if (phase52NorInstruction) {
                result.phase52NorFetched = true;
                result.phase52NorRawWord = following.raw;
                result.phase52NorDecode = next.disassembly;
                result.phase52NorBefore = before;
                result.phase52NorTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.phase52NorLPID = cpu->getActiveLPID();
                result.phase52NorCyclesBefore = vm.getCyclesExecuted();
                result.phase52NorTimebaseBefore = vm.getPPC64Timebase();
                result.phase52NorRamBefore = fingerprintRam(*memory);
                result.phase52NorInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.phase52NorPrecedingInstructions.assign(
                    lastInstructions.begin(), lastInstructions.end());
                result.phase52NorPrecedingGprs.assign(
                    lastGprs.begin(), lastGprs.end());
                for (size_t index = 0;
                     index < lastInstructions.size() &&
                         index < lastGprs.size(); ++index) {
                    if (lastInstructions[index].find(
                            "instruction=ldx r9,r4,r3") == std::string::npos) {
                        continue;
                    }
                    result.phase52NorLoadEffectiveAddress =
                        lastGprs[index][4] + lastGprs[index][3];
                    result.phase52NorLoadGuestRealAddress =
                        result.phase52NorLoadEffectiveAddress &
                        kGuestRealMask;
                    const auto loadTranslation =
                        PPC64PartitionMMU::translateGuestReal(
                            vm.getMemory(), *partition,
                            result.phase52NorLoadGuestRealAddress,
                            PPC64TranslationAccess::READ);
                    if (loadTranslation.success && loadTranslation.readAllowed &&
                        loadTranslation.hostBackingAddress <=
                            kLinuxRamSize - result.phase52NorLoadBytes.size()) {
                        memory->ReadGuestReal(
                            loadTranslation.hostBackingAddress,
                            result.phase52NorLoadBytes.data(),
                            result.phase52NorLoadBytes.size());
                        result.phase52NorLoadBackingAddress =
                            loadTranslation.hostBackingAddress;
                        result.phase52NorLoadBytesCaptured = true;
                    }
                }
            }
            const bool phase53DivwInstruction =
                before.nip == 0xC000000001F21F94ULL &&
                following.kind == DecodedKind::DIVW &&
                !result.phase53DivwFetched;
            if (phase53DivwInstruction) {
                result.phase53DivwFetched = true;
                result.phase53DivwRawWord = following.raw;
                result.phase53DivwDecode = next.disassembly;
                result.phase53DivwBefore = before;
                result.phase53DivwTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.phase53DivwLPID = cpu->getActiveLPID();
                result.phase53DivwCyclesBefore = vm.getCyclesExecuted();
                result.phase53DivwTimebaseBefore = vm.getPPC64Timebase();
                result.phase53DivwRamBefore = fingerprintRam(*memory);
                result.phase53DivwInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
            }
            if (captureMfocrf && before.nip == 0xC000000000BA0DB4ULL &&
                following.kind == DecodedKind::MULLD && !result.mulldFetched) {
                result.mulldFetched = true;
                result.mulldWord = following.raw;
                result.mulldBefore = before;
                result.mulldTotalBefore = result.prefixRetired + result.continuationRetired;
                result.mulldCyclesBefore = vm.getCyclesExecuted();
                result.mulldTimeBefore = vm.getPPC64Timebase();
                result.mulldRamBefore = fingerprintRam(*memory);
                result.mulldInterruptBefore = vm.getPPC64InterruptSnapshot();
                result.mulldPreceding.assign(lastInstructions.begin(), lastInstructions.end());
            }
            if (capturePhase58Mulli &&
                before.nip == 0xC000000000BA0E4CULL &&
                following.kind == DecodedKind::MULLI &&
                !result.phase58MulliFetched) {
                result.phase58MulliFetched = true;
                result.phase58MulliRawWord = following.raw;
                result.phase58MulliDecode = next.disassembly;
                result.phase58MulliBefore = before;
                result.phase58MulliTotalBefore =
                    result.prefixRetired + result.continuationRetired;
                result.phase58MulliLPID = cpu->getActiveLPID();
                result.phase58MulliCyclesBefore = vm.getCyclesExecuted();
                result.phase58MulliTimebaseBefore = vm.getPPC64Timebase();
                result.phase58MulliRamBefore = fingerprintRam(*memory);
                result.phase58MulliInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
            }
            if (captureMfocrf && following.kind == DecodedKind::MFOCRF &&
                before.nip == 0xC000000000BA0DB0ULL && !result.phase56MfocrfFetched) {
                result.phase56MfocrfFetched = true;
                result.phase56Word = following.raw;
                result.phase56Before = before;
                result.phase56TotalBefore = result.prefixRetired + result.continuationRetired;
                result.phase56LPID = cpu->getActiveLPID();
                result.phase56CyclesBefore = vm.getCyclesExecuted();
                result.phase56TimeBefore = vm.getPPC64Timebase();
                result.phase56RamBefore = fingerprintRam(*memory);
                result.phase56InterruptBefore = vm.getPPC64InterruptSnapshot();
                result.phase56Preceding.assign(lastInstructions.begin(), lastInstructions.end());
            }
            if (retireMfcr && !result.phase55MfcrFetched &&
                before.nip == 0xC000000000721C58ULL) {
                result.phase55EntrySeen = true;
                result.phase55Entry = before;
            }
            if (following.kind == DecodedKind::MFCR &&
                before.nip == 0xC000000000721C68ULL &&
                !result.phase55MfcrFetched) {
                if (!retireMfcr) {
                    // Preserve the accepted Phase 54 boundary for historical tests.
                    result.stopClass = "continuation-budget";
                    result.stopNip = before.nip;
                    result.stopWord = following.raw;
                    result.stopDisassembly = next.disassembly;
                    result.stopLPID = cpu->getActiveLPID();
                    const auto tr = PPC64PartitionMMU::translateGuestReal(
                        vm.getMemory(), *partition, before.nip & kGuestRealMask,
                        PPC64TranslationAccess::FETCH);
                    result.stopFetchTranslated = tr.success;
                    result.stopFetchExecuteAllowed = tr.executeAllowed;
                    result.stopBackingAddress = tr.hostBackingAddress;
                    stopped = true;
                    break;
                }
                result.phase55MfcrFetched = true;
                result.phase55Word = following.raw;
                result.phase55Before = before;
                result.phase55MfcrTotalBefore = result.prefixRetired + result.continuationRetired;
                result.phase55LPID = cpu->getActiveLPID();
                result.phase55CyclesBefore = vm.getCyclesExecuted();
                result.phase55TimeBefore = vm.getPPC64Timebase();
                result.phase55RamBefore = fingerprintRam(*memory);
                result.phase55InterruptBefore = vm.getPPC64InterruptSnapshot();
                for (size_t i = 0; i < lastInstructions.size(); ++i) {
                    std::ostringstream context;
                    context << lastInstructions[i] << " CR_before=" << wordHex(lastConditions[i].first)
                        << " XER_before=" << wordHex(lastConditions[i].second) << " GPR_before=";
                    for (unsigned r = 0; r < 32; ++r)
                        context << "r" << r << "=" << hex(lastGprs[i][r])
                            << (r == 31 ? "" : ",");
                    result.phase55Preceding.push_back(context.str());
                }
            }
            const bool phase54MullwInstruction =
                before.nip == 0xC000000001F21F98ULL &&
                following.kind == DecodedKind::MULLW &&
                !result.phase54MullwFetched;
            if (phase54MullwInstruction) {
                result.phase54MullwFetched = true;
                result.phase54MullwRawWord = following.raw;
                result.phase54MullwDecode = next.disassembly;
                result.phase54MullwBefore = before;
                result.phase54MullwTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.phase54MullwLPID = cpu->getActiveLPID();
                result.phase54MullwCyclesBefore = vm.getCyclesExecuted();
                result.phase54MullwTimebaseBefore = vm.getPPC64Timebase();
                result.phase54MullwRamBefore = fingerprintRam(*memory);
                result.phase54MullwInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
                result.phase54MullwPrecedingInstructions.assign(
                    lastInstructions.begin(), lastInstructions.end());
                result.phase54MullwPrecedingGprs.assign(
                    lastGprs.begin(), lastGprs.end());
            }
            const bool phase51BclrInstruction =
                before.nip == 0xC000000001388404ULL &&
                following.kind == DecodedKind::BCLR &&
                result.prefixRetired + result.continuationRetired ==
                    2'779'293ULL &&
                !result.phase51BclrFetched;
            if (phase51BclrInstruction) {
                result.phase51BclrFetched = true;
                result.phase51BclrRawWord = following.raw;
                result.phase51BclrBH = static_cast<uint8_t>(
                    (following.raw >> 11U) & 0x3U);
                result.phase51BclrDecode = next.disassembly;
                result.phase51BclrBefore = before;
                result.phase51BclrTotalRetiredBefore =
                    result.prefixRetired + result.continuationRetired;
                result.phase51BclrLPID = cpu->getActiveLPID();
                result.phase51BclrCyclesBefore = vm.getCyclesExecuted();
                result.phase51BclrTimebaseBefore = vm.getPPC64Timebase();
                result.phase51BclrRamBefore = fingerprintRam(*memory);
                result.phase51BclrInterruptBefore =
                    vm.getPPC64InterruptSnapshot();
            }
            const bool retired = vm.step();
            const PPC64RegisterView after = vm.getPPC64RegisterView();
            if (result.mulldFetched && !result.mulldRetired &&
                before.nip == 0xC000000000BA0DB4ULL) {
                result.mulldAfter = after;
                result.mulldRetired = retired && after.nip == before.nip + 4U;
                result.mulldCyclesAfter = vm.getCyclesExecuted();
                result.mulldTimeAfter = vm.getPPC64Timebase();
                result.mulldRamAfter = fingerprintRam(*memory);
                result.mulldInterruptAfter = vm.getPPC64InterruptSnapshot();
            } else if (result.mulldRetired && result.mulldFollowing.size() < 32U) {
                std::ostringstream context;
                context << "nip=" << hex(before.nip) << " raw=" << wordHex(following.raw)
                    << " instruction=" << next.disassembly << " next=" << hex(after.nip);
                result.mulldFollowing.push_back(context.str());
            }
            if (result.phase58MulliFetched && !result.phase58MulliRetired &&
                before.nip == 0xC000000000BA0E4CULL) {
                result.phase58MulliAfter = after;
                result.phase58MulliRetired =
                    retired && after.nip == before.nip + 4U;
                result.phase58MulliTotalAfter =
                    result.phase58MulliTotalBefore +
                    (result.phase58MulliRetired ? 1U : 0U);
                result.phase58MulliCyclesAfter = vm.getCyclesExecuted();
                result.phase58MulliTimebaseAfter = vm.getPPC64Timebase();
                result.phase58MulliRamAfter = fingerprintRam(*memory);
                result.phase58MulliInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            }
            if (result.phase56MfocrfFetched && !result.phase56MfocrfRetired &&
                before.nip == 0xC000000000BA0DB0ULL) {
                result.phase56After = after;
                result.phase56MfocrfRetired = retired && after.nip == before.nip + 4U;
                result.phase56CyclesAfter = vm.getCyclesExecuted();
                result.phase56TimeAfter = vm.getPPC64Timebase();
                result.phase56RamAfter = fingerprintRam(*memory);
                result.phase56InterruptAfter = vm.getPPC64InterruptSnapshot();
            } else if (result.phase56MfocrfRetired && result.phase56Following.size() < 32U) {
                std::ostringstream context;
                context << "nip=" << hex(before.nip) << " raw=" << wordHex(following.raw)
                    << " instruction=" << next.disassembly << " next=" << hex(after.nip)
                    << " CR=" << wordHex(before.cr) << " XER=" << wordHex(before.xer);
                result.phase56Following.push_back(context.str());
            }
            if (result.phase55MfcrFetched && !result.phase55MfcrRetired &&
                before.nip == 0xC000000000721C68ULL) {
                result.phase55After = after;
                result.phase55MfcrRetired = retired && after.nip == before.nip + 4U;
                result.phase55CyclesAfter = vm.getCyclesExecuted();
                result.phase55TimeAfter = vm.getPPC64Timebase();
                result.phase55RamAfter = fingerprintRam(*memory);
                result.phase55InterruptAfter = vm.getPPC64InterruptSnapshot();
            } else if (result.phase55MfcrRetired && result.phase55Following.size() < 32U) {
                std::ostringstream context;
                context << "nip=" << hex(before.nip) << " raw=" << wordHex(following.raw)
                    << " instruction=" << next.disassembly << " next=" << hex(after.nip)
                    << " CR_before=0x" << std::hex << before.cr << " CR_after=0x"
                    << after.cr << " XER_before=0x" << before.xer << " XER_after=0x"
                    << after.xer << std::dec << " R11_before=" << hex(before.gpr[11])
                    << " R11_after=" << hex(after.gpr[11]) << " GPR_before=";
                for (unsigned reg = 0; reg < 32U; ++reg)
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                result.phase55Following.push_back(context.str());
                result.phase55FollowingStates.push_back(before);
            }
            if (result.phase54MullwRetired &&
                result.phase54MullwFollowingInstructions.size() < 16U) {
                std::ostringstream context;
                context << "nip=" << hex(before.nip) << " raw="
                    << wordHex(following.raw) << " instruction="
                    << next.disassembly << " next=" << hex(after.nip)
                    << " CR=0x" << std::hex << before.cr << " XER=0x"
                    << before.xer << std::dec << " GPR=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                result.phase54MullwFollowingInstructions.push_back(
                    context.str());
                result.phase54MullwFollowingStates.push_back(before);
            }
            if (phase52NorInstruction) {
                result.phase52NorAfter = after;
                result.phase52NorRetired = retired &&
                    after.nip == before.nip + 4U;
                result.phase52NorCyclesAfter = vm.getCyclesExecuted();
                result.phase52NorTimebaseAfter = vm.getPPC64Timebase();
                result.phase52NorRamAfter = fingerprintRam(*memory);
                result.phase52NorInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            } else if (phase53DivwInstruction) {
                result.phase53DivwAfter = after;
                result.phase53DivwRetired = retired &&
                    after.nip == before.nip + 4U;
                result.phase53DivwTotalRetired =
                    result.phase53DivwTotalRetiredBefore +
                    (result.phase53DivwRetired ? 1U : 0U);
                result.phase53DivwCyclesAfter = vm.getCyclesExecuted();
                result.phase53DivwTimebaseAfter = vm.getPPC64Timebase();
                result.phase53DivwRamAfter = fingerprintRam(*memory);
                result.phase53DivwInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            } else if (phase54MullwInstruction) {
                result.phase54MullwAfter = after;
                result.phase54MullwRetired = retired &&
                    after.nip == before.nip + 4U;
                result.phase54MullwTotalRetired =
                    result.phase54MullwTotalRetiredBefore +
                    (result.phase54MullwRetired ? 1U : 0U);
                result.phase54MullwCyclesAfter = vm.getCyclesExecuted();
                result.phase54MullwTimebaseAfter = vm.getPPC64Timebase();
                result.phase54MullwRamAfter = fingerprintRam(*memory);
                result.phase54MullwInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            } else if (result.phase52NorRetired &&
                       result.phase52NorFollowingInstructions.size() < 16U) {
                std::ostringstream context;
                context << "nip=" << hex(before.nip) << " raw="
                    << wordHex(following.raw) << " instruction="
                    << next.disassembly << " next=" << hex(after.nip)
                    << " CR_before=0x" << std::hex << before.cr
                    << " CR_after=0x" << after.cr << " XER_before=0x"
                    << before.xer << " XER_after=0x" << after.xer
                    << std::dec << " GPR_before=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                context << " GPR_after=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(after.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                result.phase52NorFollowingInstructions.push_back(
                    context.str());
            }
            if (phase51BclrInstruction) {
                result.phase51BclrAfter = after;
                result.phase51BclrRetired = retired &&
                    after.nip != before.nip;
                result.phase51BclrTotalRetired =
                    result.phase51BclrTotalRetiredBefore +
                    (result.phase51BclrRetired ? 1U : 0U);
                result.phase51BclrCyclesAfter = vm.getCyclesExecuted();
                result.phase51BclrTimebaseAfter = vm.getPPC64Timebase();
                result.phase51BclrRamAfter = fingerprintRam(*memory);
                result.phase51BclrInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
                trace << "phase51_authentic_bclr nip=" << hex(before.nip)
                      << " raw=" << wordHex(following.raw)
                      << " decode=" << next.disassembly
                      << " BO=" << static_cast<unsigned>(following.bo)
                      << " BI=" << static_cast<unsigned>(following.bi)
                      << " BH=" << static_cast<unsigned>(result.phase51BclrBH)
                      << " LK=" << following.lk
                      << " LR_before=" << hex(before.lr)
                      << " CTR_before=" << hex(before.ctr)
                      << " CR_before=0x" << std::hex << before.cr << std::dec
                      << " expected_target=" << hex(before.lr & ~3ULL)
                      << " observed_NIP=" << hex(after.nip)
                      << " retired=" << std::boolalpha
                      << result.phase51BclrRetired << "\n";
            }
            if (following.kind == DecodedKind::CNTLZD &&
                result.cntlzdFetched && before.nip == result.cntlzdNip) {
                result.cntlzdAfter = after;
                result.cntlzdRetired = retired &&
                    after.nip == before.nip + 4U;
                result.cntlzdCyclesAfter = vm.getCyclesExecuted();
                result.cntlzdTimebaseAfter = vm.getPPC64Timebase();
                result.cntlzdRamAfter = fingerprintRam(*memory);
                result.cntlzdInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            }
            if (following.kind == DecodedKind::EXTSB &&
                result.extsbFetched && before.nip == result.extsbNip) {
                result.extsbAfter = after;
                result.extsbRetired = retired &&
                    after.nip == before.nip + 4U;
                result.extsbCyclesAfter = vm.getCyclesExecuted();
                result.extsbTimebaseAfter = vm.getPPC64Timebase();
                result.extsbRamAfter = fingerprintRam(*memory);
                result.extsbInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            }
            if (following.kind == DecodedKind::SRADI &&
                result.sradiFetched && before.nip == result.sradiNip) {
                result.sradiAfter = after;
                result.sradiRetired = retired &&
                    after.nip == before.nip + 4U;
                result.sradiTotalRetired = result.sradiRetired
                    ? result.sradiTotalRetiredBefore + 1U
                    : result.sradiTotalRetiredBefore;
                result.sradiCyclesAfter = vm.getCyclesExecuted();
                result.sradiTimebaseAfter = vm.getPPC64Timebase();
                result.sradiRamAfter = fingerprintRam(*memory);
                result.sradiInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
            }
            if (following.kind == DecodedKind::EXTSH &&
                result.extshFetched && before.nip == result.extshNip) {
                result.extshAfter = after;
                result.extshRetired = retired &&
                    after.nip == before.nip + 4U;
                result.extshTotalRetired = result.extshRetired
                    ? result.extshTotalRetiredBefore + 1U
                    : result.extshTotalRetiredBefore;
                result.extshCyclesAfter = vm.getCyclesExecuted();
                result.extshTimebaseAfter = vm.getPPC64Timebase();
                result.extshRamAfter = fingerprintRam(*memory);
                result.extshInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
                result.extshTraceLine = "nip=" + hex(before.nip) +
                    " raw=" + wordHex(following.raw) +
                    " instruction=" + next.disassembly;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCRA &&
                before.nip == result.mmcraNip) {
                result.mmcraAfter = after;
                result.mmcraInterruptAfter =
                    vm.getPPC64InterruptSnapshot();
                result.mmcraValueAfter = after.mmcra;
                result.mmcraCyclesAfter = vm.getCyclesExecuted();
                result.mmcraTimebaseAfter = vm.getPPC64Timebase();
                result.mmcraRamAfter = fingerprintRam(*memory);
                result.mmcraRetired = retired &&
                    after.nip == before.nip + 4U;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR0 &&
                before.nip == result.mmcr0Nip) {
                result.mmcr0After = after;
                result.mmcr0InterruptAfter =
                    vm.getPPC64InterruptSnapshot();
                result.mmcr0ValueAfter = after.mmcr0;
                result.mmcr0CyclesAfter = vm.getCyclesExecuted();
                result.mmcr0TimebaseAfter = vm.getPPC64Timebase();
                result.mmcr0RamAfter = fingerprintRam(*memory);
                result.mmcr0Retired = retired &&
                    after.nip == before.nip + 4U;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR1 &&
                before.nip == result.mmcr1Nip) {
                result.mmcr1After = after;
                result.mmcr1InterruptAfter =
                    vm.getPPC64InterruptSnapshot();
                result.mmcr1ValueAfter = after.mmcr1;
                result.mmcr1CyclesAfter = vm.getCyclesExecuted();
                result.mmcr1TimebaseAfter = vm.getPPC64Timebase();
                result.mmcr1RamAfter = fingerprintRam(*memory);
                result.mmcr1Retired = retired &&
                    after.nip == before.nip + 4U;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR2 &&
                before.nip == result.mmcr2Nip) {
                result.mmcr2After = after;
                result.mmcr2InterruptAfter =
                    vm.getPPC64InterruptSnapshot();
                result.mmcr2ValueAfter = after.mmcr2;
                result.mmcr2CyclesAfter = vm.getCyclesExecuted();
                result.mmcr2TimebaseAfter = vm.getPPC64Timebase();
                result.mmcr2RamAfter = fingerprintRam(*memory);
                result.mmcr2Retired = retired &&
                    after.nip == before.nip + 4U;
            }
            if (!retired) {
                result.stopClass = "production-vm-stop";
                result.stopNip = before.nip;
                result.stopWord = following.raw;
                result.stopDisassembly = next.disassembly;
                const uint64_t gra = before.nip & kGuestRealMask;
                const auto translation = PPC64PartitionMMU::translateGuestReal(
                    vm.getMemory(), *partition, gra,
                    PPC64TranslationAccess::FETCH);
                result.stopFetchTranslated = translation.success;
                result.stopFetchExecuteAllowed = translation.executeAllowed;
                result.stopBackingAddress = translation.hostBackingAddress;
                stopped = true;
                break;
            }
            const bool isBranch = following.kind == DecodedKind::B ||
                following.kind == DecodedKind::BC ||
                following.kind == DecodedKind::BCLR ||
                following.kind == DecodedKind::BCCTR;
            if (fscrFunctionEntryNip != 0U && isBranch &&
                !result.fscrEntryTransferCaptured &&
                after.nip == fscrFunctionEntryNip) {
                result.fscrEntryTransferCaptured = true;
                result.fscrEntryBranchTaken =
                    after.nip != before.nip + 4U;
                result.fscrEntryBranchLink = following.lk;
                result.fscrEntryBranchNip = before.nip;
                result.fscrEntryBranchRaw = following.raw;
                result.fscrEntryTarget = after.nip;
                result.fscrEntryCTRBefore = before.ctr;
                result.fscrEntryCTRAfter = after.ctr;
                result.fscrEntryLRBefore = before.lr;
                result.fscrEntryLRAfter = after.lr;
                result.fscrEntryBranchDisassembly = next.disassembly;
                result.fscrEntryPrecedingInstructions.assign(
                    lastInstructions.begin(), lastInstructions.end());
            }
            if ((following.kind == DecodedKind::MFSPR ||
                 following.kind == DecodedKind::MTSPR) &&
                following.sprn == SPR_FSCR) {
                AuthenticFscrAccess access;
                access.write = following.kind == DecodedKind::MTSPR;
                access.retired = after.nip == before.nip + 4U;
                access.nip = before.nip;
                access.operand = access.write ? before.gpr[following.rt] : 0U;
                access.fscrBefore = before.fscr;
                access.fscrAfter = after.fscr;
                access.readback = after.gpr[following.rt];
                access.raw = following.raw;
                access.reg = following.rt;
                access.lpid = cpu->getActiveLPID();
                access.disassembly = next.disassembly;
                result.fscrAccesses.push_back(std::move(access));
            }
            if (following.kind == DecodedKind::MFSPR &&
                following.sprn == SPR_FSCR && result.fscrFetched &&
                before.nip == result.fscrNip && !result.fscrRetired) {
                result.fscrAfter = after;
                result.fscrValueAfter = after.fscr;
                result.fscrCyclesAfter = vm.getCyclesExecuted();
                result.fscrTimebaseAfter = vm.getPPC64Timebase();
                result.fscrRamAfter = fingerprintRam(*memory);
                result.fscrLPIDAfter = cpu->getActiveLPID();
                result.fscrRetired = after.nip == before.nip + 4U;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_FSCR && result.fscrWriteFetched &&
                before.nip == result.fscrWriteNip &&
                !result.fscrWriteRetired) {
                result.fscrWriteAfter = after;
                result.fscrWriteValueAfter = after.fscr;
                result.fscrWriteRetired = after.nip == before.nip + 4U;
            }
            ++result.continuationRetired;
            if (following.kind == DecodedKind::CNTLZD &&
                result.cntlzdRetired && before.nip == result.cntlzdNip) {
                result.cntlzdTotalRetired = result.prefixRetired +
                    result.continuationRetired;
            }
            if (following.kind == DecodedKind::EXTSB &&
                result.extsbRetired && before.nip == result.extsbNip) {
                result.extsbTotalRetired = result.prefixRetired +
                    result.continuationRetired;
            }
            if (following.kind == DecodedKind::MTSPR &&
                following.sprn == SPR_MMCR2 &&
                before.nip == result.mmcr2Nip && result.mmcr2Retired) {
                result.mmcr2TotalRetired = result.prefixRetired +
                    result.continuationRetired;
            } else if (result.mmcr2TotalRetired != 0U &&
                       result.continuationRetired >
                           result.mmcr2TotalRetired - result.prefixRetired) {
                ++result.continuationAfterMMCR2;
            }
            result.lastSuccessfulNip = before.nip;
            if (following.kind == DecodedKind::SUBFIC &&
                result.subficRetired && before.nip == result.subficNip) {
                result.subficRetiredAtContinuation = result.continuationRetired;
            }
            const bool isConditionalBranch =
                following.kind == DecodedKind::BC ||
                following.kind == DecodedKind::BCLR ||
                following.kind == DecodedKind::BCCTR;
            if (result.mtocrfRetired && isConditionalBranch &&
                !result.mtocrfFirstBranchCaptured) {
                result.mtocrfFirstBranchCaptured = true;
                result.mtocrfFirstBranchNip = before.nip;
                result.mtocrfFirstBranchRaw = following.raw;
                result.mtocrfFirstBranchTaken = after.nip != before.nip + 4U;
                std::ostringstream branch;
                branch << "nip=" << hex(before.nip)
                    << " raw=" << wordHex(following.raw)
                    << " instruction=" << next.disassembly
                    << " BO=" << static_cast<unsigned>(following.bo)
                    << " BI=" << static_cast<unsigned>(following.bi)
                    << " CR_before=0x" << std::hex << before.cr
                    << " CR_after=0x" << after.cr
                    << " taken=" << std::boolalpha
                    << result.mtocrfFirstBranchTaken
                    << " next_NIP=" << hex(after.nip);
                result.mtocrfFirstBranch = branch.str();
            }
            if (result.mtocrfRetired && isConditionalBranch &&
                following.bi >= 28U) {
                std::ostringstream branch;
                branch << "nip=" << hex(before.nip)
                    << " raw=" << wordHex(following.raw)
                    << " instruction=" << next.disassembly
                    << " BO=" << static_cast<unsigned>(following.bo)
                    << " BI=" << static_cast<unsigned>(following.bi)
                    << " CR_before=0x" << std::hex << before.cr
                    << " CR_after=0x" << after.cr
                    << " taken=" << std::boolalpha
                    << (after.nip != before.nip + 4U)
                    << " next_NIP=" << hex(after.nip);
                result.mtocrfCR7BranchOutcomes.push_back(branch.str());
            }
            if (result.rldicRetired) {
                ++result.rldicPostRetired;
            }
            if (following.kind == DecodedKind::EXTSW &&
                result.extswFetched && before.nip == result.extswNip &&
                !result.extswRetired) {
                result.extswAfter = after;
                result.extswRetired = after.nip == before.nip + 4U;
                result.extswRamAfter = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::RLDIC &&
                result.rldicFetched && before.nip == result.rldicNip &&
                !result.rldicRetired) {
                result.rldicAfter = after;
                result.rldicRetired = after.nip == before.nip + 4U;
                result.rldicCyclesAfter = vm.getCyclesExecuted();
                result.rldicTimebaseAfter = vm.getPPC64Timebase();
                result.rldicRamAfter = fingerprintRam(*memory);
                if (result.fdtBackingMapped) {
                    std::vector<uint8_t> fdtBackingAfter(referenceFdt.size());
                    memory->ReadGuestReal(result.fdtBackingAddress,
                                          fdtBackingAfter.data(),
                                          fdtBackingAfter.size());
                    result.fdtBackingPreservedByRldic =
                        fdtBackingAfter == fdtBackingBefore &&
                        fdtBackingAfter == referenceFdt;
                    for (uint8_t byte : fdtBackingAfter) {
                        result.fdtBackingHashAfterRldic ^= byte;
                        result.fdtBackingHashAfterRldic *= 1099511628211ULL;
                    }
                }
            }
            if (following.kind == DecodedKind::DCBT &&
                result.dcbtFetched && before.nip == result.dcbtNip &&
                !result.dcbtRetired) {
                result.dcbtAfter = after;
                result.dcbtRetired = after.nip == before.nip + 4U;
                result.dcbtCyclesAfter = vm.getCyclesExecuted();
                result.dcbtTimebaseAfter = vm.getPPC64Timebase();
                result.dcbtRamAfter = fingerprintRam(*memory);
                if (result.fdtBackingMapped &&
                    dcbtFdtBackingBefore.size() == referenceFdt.size()) {
                    std::vector<uint8_t> dcbtFdtBackingAfter(
                        referenceFdt.size());
                    memory->ReadGuestReal(result.fdtBackingAddress,
                        dcbtFdtBackingAfter.data(), dcbtFdtBackingAfter.size());
                    for (uint8_t byte : dcbtFdtBackingAfter) {
                        result.dcbtFdtBackingHashAfter ^= byte;
                        result.dcbtFdtBackingHashAfter *=
                            1099511628211ULL;
                    }
                    result.dcbtFdtPreserved =
                        dcbtFdtBackingBefore == dcbtFdtBackingAfter &&
                        dcbtFdtBackingAfter == referenceFdt;
                }
            }
            if (following.kind == DecodedKind::SLD && result.sldFetched &&
                before.nip == result.sldNip && !result.sldRetired) {
                result.sldAfter = after;
                result.sldRetired = after.nip == before.nip + 4U;
                result.sldCyclesAfter = vm.getCyclesExecuted();
                result.sldTimebaseAfter = vm.getPPC64Timebase();
                result.sldRamAfter = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::SRD && result.srdFetched &&
                before.nip == result.srdNip && !result.srdRetired) {
                result.srdAfter = after;
                result.srdRetired = after.nip == before.nip + 4U;
                result.srdCyclesAfter = vm.getCyclesExecuted();
                result.srdTimebaseAfter = vm.getPPC64Timebase();
                result.srdRamAfter = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::SUBFIC &&
                result.subficFetched && before.nip == result.subficNip &&
                !result.subficRetired) {
                result.subficAfter = after;
                result.subficRetired = after.nip == before.nip + 4U;
                result.subficCyclesAfter = vm.getCyclesExecuted();
                result.subficTimebaseAfter = vm.getPPC64Timebase();
                result.subficRamAfter = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::NEG && result.negFetched &&
                before.nip == result.negNip && !result.negRetired) {
                result.negAfter = after;
                result.negRetired = after.nip == before.nip + 4U;
                result.negCyclesAfter = vm.getCyclesExecuted();
                result.negTimebaseAfter = vm.getPPC64Timebase();
                result.negRamAfter = fingerprintRam(*memory);
            }
            if (following.kind == DecodedKind::ANDI_DOT &&
                result.negAlignmentFetched &&
                before.nip == result.negAlignmentNip &&
                !result.negAlignmentRetired) {
                result.negAlignmentAfter = after;
                result.negAlignmentRetired = after.nip == before.nip + 4U;
            }
            if (following.kind == DecodedKind::DCBT &&
                result.negDcbtFetched && before.nip == result.negDcbtNip &&
                !result.negDcbtRetired) {
                result.negDcbtAfter = after;
                result.negDcbtRetired = after.nip == before.nip + 4U;
            }
            if (following.kind == DecodedKind::MTOCRF &&
                result.mtocrfFetched && before.nip == result.mtocrfNip &&
                !result.mtocrfRetired) {
                result.mtocrfAfter = after;
                result.mtocrfRetired = after.nip == before.nip + 4U;
                result.mtocrfCyclesAfter = vm.getCyclesExecuted();
                result.mtocrfTimebaseAfter = vm.getPPC64Timebase();
                result.mtocrfRamAfter = fingerprintRam(*memory);
            }
            if (before.nip == elfEvidence.sprg1Nip + 4U &&
                following.kind == DecodedKind::BCLR && after.nip == before.lr) {
                result.setupPacaReturned = true;
            }
            addDigest(result.traceDigest, before.nip);
            addDigest(result.traceDigest, following.raw);
            if (following.kind == DecodedKind::MFSPR &&
                following.sprn == SPR_SPRG1) {
                result.sprg1ReadbackCorrect = result.sprg1ReadbackCorrect &&
                    after.gpr[following.rt] == before.sprg1;
            }
            std::ostringstream line;
            line << "nip=" << hex(before.nip) << " raw="
                 << wordHex(following.raw) << " instruction="
                 << next.disassembly << " next=" << hex(after.nip)
                 << " sprg1=" << hex(after.sprg1)
                 << " r3=" << hex(before.gpr[3])
                 << " r4=" << hex(before.gpr[4])
                 << " r5=" << hex(before.gpr[5])
                 << " r31=" << hex(before.gpr[31]);
            if (following.kind == DecodedKind::CNTLZD &&
                before.nip == result.cntlzdNip) {
                std::ostringstream cntlzdLine;
                cntlzdLine << line.str()
                    << " R9_before=" << hex(before.gpr[9])
                    << " R10_before=" << hex(before.gpr[10])
                    << " R10_after=" << hex(after.gpr[10])
                    << " CR_before=0x" << std::hex << before.cr
                    << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " retired=" << std::boolalpha
                    << result.cntlzdRetired;
                result.cntlzdTraceLine = cntlzdLine.str();
            }
            if (following.kind == DecodedKind::EXTSB &&
                before.nip == result.extsbNip) {
                std::ostringstream extsbLine;
                extsbLine << line.str()
                    << " R10_before=" << hex(before.gpr[10])
                    << " low_byte=0x" << std::hex
                    << (before.gpr[10] & 0xFFU)
                    << " R10_after=" << hex(after.gpr[10])
                    << " CR_before=0x" << before.cr
                    << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " retired=" << std::boolalpha << result.extsbRetired;
                result.extsbTraceLine = extsbLine.str();
            }
            if (following.kind == DecodedKind::SRADI &&
                before.nip == result.sradiNip) {
                std::ostringstream sradiLine;
                sradiLine << line.str()
                    << " R9_before=" << hex(before.gpr[9])
                    << " R9_after=" << hex(after.gpr[9])
                    << " shift=" << static_cast<unsigned>(following.sh)
                    << " CR_before=0x" << std::hex << before.cr
                    << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " retired=" << std::boolalpha << result.sradiRetired;
                result.sradiTraceLine = sradiLine.str();
            }
            if (result.cntlzdRetired && before.nip != result.cntlzdNip &&
                result.cntlzdFollowingInstructions.size() < 16U) {
                std::ostringstream context;
                context << line.str() << " CR_before=0x" << std::hex
                    << before.cr << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " GPR_before=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                context << " GPR_after=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(after.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                result.cntlzdFollowingInstructions.push_back(context.str());
            }
            if (result.extsbRetired && before.nip != result.extsbNip &&
                result.extsbFollowingInstructions.size() < 32U) {
                std::ostringstream context;
                context << line.str() << " CR_before=0x" << std::hex
                    << before.cr << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " GPR_before=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                context << " GPR_after=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(after.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                result.extsbFollowingInstructions.push_back(context.str());
            }
            if (result.sradiRetired && before.nip != result.sradiNip &&
                result.sradiFollowingInstructions.size() < 32U) {
                std::ostringstream context;
                context << line.str() << " CR_before=0x" << std::hex
                    << before.cr << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " GPR_before=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                context << " GPR_after=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(after.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                result.sradiFollowingInstructions.push_back(context.str());
            }
            if (result.extshRetired && before.nip != result.extshNip &&
                result.extshFollowingInstructions.size() < 16U) {
                std::ostringstream context;
                context << line.str() << " CR_before=0x" << std::hex
                    << before.cr << " CR_after=0x" << after.cr
                    << " XER_before=0x" << before.xer
                    << " XER_after=0x" << after.xer << std::dec
                    << " GPR_before=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                context << " GPR_after=";
                for (unsigned reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(after.gpr[reg])
                        << (reg == 31U ? "" : ",");
                }
                result.extshFollowingInstructions.push_back(context.str());
            }
            if (result.mmcr2Retired && before.nip > result.mmcr2Nip &&
                before.nip <= result.mmcr2Nip + 0x2CU) {
                result.mmcr2PostInstructions.push_back(line.str());
                if (before.nip == result.mmcr2Nip + 0x2CU &&
                    following.kind == DecodedKind::BCLR &&
                    after.nip == before.lr) {
                    result.mmcr2FunctionReturned = true;
                    result.mmcr2FunctionReturnNip = after.nip;
                }
            }
            if (result.negFetched) {
                line << " r6_before=" << hex(before.gpr[6])
                     << " r6_after=" << hex(after.gpr[6]);
            }
            if (result.negRetired && before.nip != result.negNip &&
                result.negContinuationTrace.size() < 32U) {
                result.negContinuationTrace.push_back(line.str());
            }
            if (result.rldicRetired && before.nip != result.rldicNip) {
                result.rldicContinuationTrace.push_back(line.str());
            }
            if (result.extswFetched && result.extswContextFollowing < 16U) {
                result.extswContext.push_back(line.str());
                if (before.nip != result.extswNip) {
                    ++result.extswContextFollowing;
                }
            }
            if (result.rldicFetched && result.rldicContextFollowing < 16U) {
                std::ostringstream context;
                context << line.str() << " gprs=";
                for (size_t reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                            << (reg + 1U == 32U ? "" : ",");
                }
                result.rldicContext.push_back(context.str());
                ++result.rldicContextFollowing;
            }
            if (result.sldFetched && result.sldContextFollowing < 24U &&
                before.nip != result.sldNip) {
                std::ostringstream context;
                context << line.str() << " gprs=";
                for (size_t reg = 0; reg < 32U; ++reg) {
                    context << "r" << reg << "=" << hex(before.gpr[reg])
                            << (reg + 1U == 32U ? "" : ",");
                }
                result.sldFollowingInstructions.push_back(context.str());
                ++result.sldContextFollowing;
            }
            if (lastInstructions.size() == 64U) lastInstructions.pop_front();
            if (lastGprs.size() == 64U) lastGprs.pop_front();
            if (lastConditions.size() == 64U) lastConditions.pop_front();
            lastConditions.emplace_back(before.cr, before.xer);
            lastInstructions.push_back(line.str());
            std::array<uint64_t, 32> gprSnapshot{};
            std::copy_n(before.gpr, gprSnapshot.size(), gprSnapshot.begin());
            lastGprs.push_back(gprSnapshot);
            if (result.continuationRetired <= 128U ||
                (result.continuationRetired % 1024U) == 0U) {
                trace << line.str() << "\n";
            }
        }
        if (stopped) break;
        trace << "stage_budget=" << budget << " reached=true nip="
              << hex(cpu->getNIP()) << " retired="
              << result.continuationRetired << " sprg1="
              << hex(cpu->getSPRG1()) << "\n";
    }
    if (retireMfcr) {
        for (size_t i = 0; i < lastInstructions.size(); ++i) {
            std::ostringstream context;
            context << lastInstructions[i] << " CR_before=" << wordHex(lastConditions[i].first)
                << " XER_before=" << wordHex(lastConditions[i].second) << " GPR_before=";
            for (unsigned r = 0; r < 32; ++r)
                context << "r" << r << "=" << hex(lastGprs[i][r])
                    << (r == 31 ? "" : ",");
            result.phase55StopPreceding.push_back(context.str());
        }
    }
    result.final = vm.getPPC64RegisterView();
    result.finalInterrupts = vm.getPPC64InterruptSnapshot();
    result.finalCycles = vm.getCyclesExecuted();
    result.finalTimebase = vm.getPPC64Timebase();
    result.finalSprg1 = result.final.sprg1;
    result.finalRam = fingerprintRam(*memory);
    result.fdtMatches = result.fdtMatches && vm.getPPC64FDT() == referenceFdt;
    for (const auto& line : lastInstructions) trace << "last " << line << "\n";
    if (!stopped) {
        result.stopClass = "bounded-continuation-limit";
        result.stopNip = result.final.nip;
        result.stopLPID = cpu->getActiveLPID();
        const uint64_t gra = result.stopNip & kGuestRealMask;
        const auto translation = PPC64PartitionMMU::translateGuestReal(
            vm.getMemory(), *partition, gra, PPC64TranslationAccess::FETCH);
        result.stopFetchTranslated = translation.success;
        result.stopFetchExecuteAllowed = translation.executeAllowed;
        result.stopBackingAddress = translation.hostBackingAddress;
        cpu->clearFault();
        const ISADecodeResult endpoint = cpu->decode(vm.getMemory());
        if (endpoint.internalData != nullptr) {
            const auto& instruction = *static_cast<const DecodedInstruction*>(
                endpoint.internalData);
            result.stopWord = instruction.raw;
            result.stopDisassembly = endpoint.disassembly;
        } else if (cpu->hasFault() && cpu->getLastFault().hasRaw) {
            result.stopWord = cpu->getLastFault().raw;
            result.stopDisassembly = endpoint.disassembly;
        }
        result.stopFault = cpu->getLastFault();
    }
    result.totalRetired = result.prefixRetired + result.continuationRetired;
    if (result.extswFetched) {
        trace << "authentic_extsw_dataflow_context_begin\n";
        for (const auto& line : result.extswContext) trace << line << "\n";
        trace << "authentic_extsw_dataflow_context_end\n";
    }
    if (result.rldicFetched) {
        trace << "authentic_rldic_dataflow_context_begin\n";
        for (const auto& line : result.rldicContext) trace << line << "\n";
        trace << "authentic_rldic_dataflow_context_end\n";
        trace << "authentic_rldic_continuation_trace_begin\n";
        for (const auto& line : result.rldicContinuationTrace) {
            trace << line << "\n";
        }
        trace << "authentic_rldic_continuation_trace_end\n";
    }
    if (result.dcbtFetched) {
        trace << "authentic_dcbt_dataflow_context_begin\n";
        for (const auto& line : result.dcbtPrecedingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_dcbt_dataflow_context_end\n";
    }
    if (result.sldFetched) {
        trace << "authentic_sld_preceding_context_begin\n";
        for (const auto& line : result.sldPrecedingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_sld_preceding_context_end\n";
        trace << "authentic_sld_following_context_begin\n";
        for (const auto& line : result.sldFollowingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_sld_following_context_end\n";
    }
    if (result.srdFetched) {
        trace << "authentic_srd_retirement nip=" << hex(result.srdNip)
              << " raw=" << wordHex(result.srdRawWord)
              << " instruction=" << result.srdDecode
              << " RS=" << static_cast<unsigned>(
                     (result.srdRawWord >> 21U) & 31U)
              << " RA=" << static_cast<unsigned>(
                     (result.srdRawWord >> 16U) & 31U)
              << " RB=" << static_cast<unsigned>(
                     (result.srdRawWord >> 11U) & 31U)
              << " XO=" << ((result.srdRawWord >> 1U) & 1023U)
              << " Rc=" << (result.srdRawWord & 1U)
              << " R9_before=" << hex(result.srdBefore.gpr[9])
              << " R6_before=" << hex(result.srdBefore.gpr[6])
              << " shift=" << std::dec << result.srdShiftCount
              << " expected_R9=" << hex(result.srdExpected)
              << " actual_R9=" << hex(result.srdAfter.gpr[9])
              << " post_NIP=" << hex(result.srdAfter.nip)
              << " retired=" << result.srdRetired
              << " CR_before_after=0x" << std::hex
              << result.srdBefore.cr << "/0x" << result.srdAfter.cr
              << " XER_before_after=0x" << result.srdBefore.xer << "/0x"
              << result.srdAfter.xer
              << " MSR_before_after=" << hex(result.srdBefore.msr) << "/"
              << hex(result.srdAfter.msr)
              << " SPRG1_before_after=" << hex(result.srdBefore.sprg1) << "/"
              << hex(result.srdAfter.sprg1)
              << " LPID=" << std::dec << result.srdLPID
              << " RAM_before_after=" << hex(result.srdRamBefore) << "/"
              << hex(result.srdRamAfter) << "\n";
    }
    if (result.subficFetched) {
        trace << "authentic_subfic_retirement nip=" << hex(result.subficNip)
              << " raw=" << wordHex(result.subficRawWord)
              << " instruction=" << result.subficDecode
              << " R6_before=" << hex(result.subficBefore.gpr[6])
              << " R6_after=" << hex(result.subficAfter.gpr[6])
              << " CA_before_after="
              << ((result.subficBefore.xer & XER_CA) != 0U) << "/"
              << ((result.subficAfter.xer & XER_CA) != 0U)
              << " CA32_before_after="
              << ((result.subficBefore.xer & XER_CA32) != 0U) << "/"
              << ((result.subficAfter.xer & XER_CA32) != 0U)
              << " post_NIP=" << hex(result.subficAfter.nip)
              << " retired=" << result.subficRetired
              << " CR_before_after=0x" << std::hex
              << result.subficBefore.cr << "/0x" << result.subficAfter.cr
              << " XER_before_after=0x" << result.subficBefore.xer << "/0x"
              << result.subficAfter.xer
              << " MSR_before_after=" << hex(result.subficBefore.msr) << "/"
              << hex(result.subficAfter.msr)
              << " SPRG1_before_after=" << hex(result.subficBefore.sprg1) << "/"
              << hex(result.subficAfter.sprg1)
              << " LPID=" << std::dec << result.subficLPID
              << " RAM_before_after=" << hex(result.subficRamBefore) << "/"
              << hex(result.subficRamAfter) << "\n";
    }
    if (result.mtocrfFetched) {
        trace << "authentic_mtocrf_retirement nip=" << hex(result.mtocrfNip)
              << " raw=" << wordHex(result.mtocrfRawWord)
              << " instruction=" << result.mtocrfDecode
              << " RS=" << static_cast<unsigned>(
                     (result.mtocrfRawWord >> 21U) & 31U)
              << " L=" << ((result.mtocrfRawWord >> 20U) & 1U)
              << " FXM=0x" << std::hex << static_cast<unsigned>(result.mtocrfFXM)
              << " XO=" << std::dec << ((result.mtocrfRawWord >> 1U) & 1023U)
              << " reserved_bit11=" << ((result.mtocrfRawWord >> 11U) & 1U)
              << " Rc=" << (result.mtocrfRawWord & 1U)
              << " R5_before=" << hex(result.mtocrfBefore.gpr[5])
              << " CR_before=0x" << std::hex << result.mtocrfBefore.cr
              << " CR7_before=0x"
              << static_cast<unsigned>(
                     PPC64ISAPlugin::crGetField(result.mtocrfBefore.cr, 7))
              << " expected_CR7=0x"
              << static_cast<unsigned>(result.mtocrfBefore.gpr[5] & 0xFU)
              << " CR_after=0x" << result.mtocrfAfter.cr
              << " CR7_after=0x"
              << static_cast<unsigned>(
                     PPC64ISAPlugin::crGetField(result.mtocrfAfter.cr, 7))
              << " post_NIP=" << hex(result.mtocrfAfter.nip)
              << " retired=" << result.mtocrfRetired
              << " XER_before_after=0x" << result.mtocrfBefore.xer << "/0x"
              << result.mtocrfAfter.xer
              << " MSR_before_after=" << hex(result.mtocrfBefore.msr) << "/"
              << hex(result.mtocrfAfter.msr)
              << " SPRG1_before_after=" << hex(result.mtocrfBefore.sprg1) << "/"
              << hex(result.mtocrfAfter.sprg1)
              << " LPID=" << std::dec << result.mtocrfLPID
              << " fetch_translated=" << result.mtocrfFetchTranslated
              << " execute_allowed=" << result.mtocrfFetchExecuteAllowed
              << " fetch_backing=" << hex(result.mtocrfFetchBackingAddress)
              << " RAM_before_after=" << hex(result.mtocrfRamBefore) << "/"
              << hex(result.mtocrfRamAfter)
              << " cycles_before_after=" << result.mtocrfCyclesBefore << "/"
              << result.mtocrfCyclesAfter
              << " timebase_before_after=" << result.mtocrfTimebaseBefore << "/"
              << result.mtocrfTimebaseAfter << "\n";
        trace << "authentic_mtocrf_preceding_context_begin\n";
        for (const auto& line : result.mtocrfPrecedingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_mtocrf_preceding_context_end\n";
        if (result.mtocrfFirstBranchCaptured) {
            trace << "authentic_mtocrf_first_following_branch="
                  << result.mtocrfFirstBranch << "\n";
        }
        for (const auto& branch : result.mtocrfCR7BranchOutcomes) {
            trace << "authentic_mtocrf_cr7_branch=" << branch << "\n";
        }
    }
    if (result.negFetched) {
        trace << "authentic_neg_nip=" << hex(result.negNip)
              << " raw=" << wordHex(result.negRawWord)
              << " decode=" << result.negDecode
              << " retired=" << result.negRetired
              << " r3=" << hex(result.negBefore.gpr[3])
              << " r6_before=" << hex(result.negBefore.gpr[6])
              << " r6_after=" << hex(result.negAfter.gpr[6])
              << " post_nip=" << hex(result.negAfter.nip)
              << " lpid=" << result.negLPID
              << " fetch_translated=" << result.negFetchTranslated
              << " fetch_execute_allowed="
              << result.negFetchExecuteAllowed
              << " backing=" << hex(result.negFetchBackingAddress)
              << " cycles=" << result.negCyclesBefore << "/"
              << result.negCyclesAfter
              << " timebase=" << result.negTimebaseBefore << "/"
              << result.negTimebaseAfter
              << " ram=" << hex(result.negRamBefore) << "/"
              << hex(result.negRamAfter) << "\n";
        for (const auto& line : result.negContinuationTrace) {
            trace << "neg_continuation " << line << "\n";
        }
    }
    if (!result.fscrAccesses.empty()) {
        trace << "authentic_fscr_accesses_begin\n";
        for (const auto& access : result.fscrAccesses) {
            trace << "kind=" << (access.write ? "mtspr" : "mfspr")
                  << " nip=" << hex(access.nip)
                  << " raw=" << wordHex(access.raw)
                  << " instruction=" << access.disassembly
                  << " reg=" << static_cast<unsigned>(access.reg)
                  << " operand=" << hex(access.operand)
                  << " FSCR_before=" << hex(access.fscrBefore)
                  << " FSCR_after=" << hex(access.fscrAfter)
                  << " readback=" << hex(access.readback)
                  << " LPID=" << access.lpid
                  << " retired=" << std::boolalpha << access.retired << "\n";
        }
        trace << "authentic_fscr_accesses_end\n";
    }
    if (result.fscrEntryTransferCaptured) {
        trace << "authentic_fscr_function_entry_branch="
              << "nip=" << hex(result.fscrEntryBranchNip)
              << " raw=" << wordHex(result.fscrEntryBranchRaw)
              << " instruction=" << result.fscrEntryBranchDisassembly
              << " taken=" << std::boolalpha
              << result.fscrEntryBranchTaken
              << " link=" << result.fscrEntryBranchLink
              << " target=" << hex(result.fscrEntryTarget)
              << " CTR_before=" << hex(result.fscrEntryCTRBefore)
              << " CTR_after=" << hex(result.fscrEntryCTRAfter)
              << " LR_before=" << hex(result.fscrEntryLRBefore)
              << " LR_after=" << hex(result.fscrEntryLRAfter) << "\n";
        trace << "authentic_fscr_function_entry_preceding_context_begin\n";
        for (const auto& line : result.fscrEntryPrecedingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_fscr_function_entry_preceding_context_end\n";
    }
    if (!result.fscrPrecedingInstructions.empty()) {
        trace << "authentic_fscr_read_preceding_context_begin\n";
        for (const auto& line : result.fscrPrecedingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_fscr_read_preceding_context_end\n";
    }
    if (result.cntlzdFetched) {
        trace << "authentic_cntlzd_retirement="
              << result.cntlzdTraceLine << "\n";
        trace << "authentic_cntlzd_following_context_begin\n";
        for (const auto& line : result.cntlzdFollowingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_cntlzd_following_context_end\n";
    }
    if (result.extsbFetched) {
        trace << "authentic_extsb_retirement="
              << result.extsbTraceLine << "\n"
              << "authentic_extsb_preceding_context_begin\n";
        for (const auto& line : result.extsbPrecedingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_extsb_preceding_context_end\n"
              << "authentic_extsb_following_context_begin\n";
        for (const auto& line : result.extsbFollowingInstructions) {
            trace << line << "\n";
        }
        trace << "authentic_extsb_following_context_end\n";
    }
    if (result.sradiFetched) {
        trace << "authentic_sradi_preceding_context_begin\n";
        for (const auto& line : result.sradiPrecedingInstructions)
            trace << line << "\n";
        trace << "authentic_sradi_preceding_context_end\n";
        trace << "authentic_sradi_following_context_begin\n";
        for (const auto& line : result.sradiFollowingInstructions)
            trace << line << "\n";
        trace << "authentic_sradi_following_context_end\n";
    }
    result.trace = trace.str();
    return result;
}

void testAuthenticLinuxContinuation() {
    std::puts("[phase33-authenticated-linux-sprg1-frontier]");
    const int firstCheck = checks;
    std::vector<uint8_t> kernel;
    std::vector<uint8_t> fdt;
    const auto kernelFile = kernelPath();
    const auto configFile = configPath();
    const auto fdtFile = fdtPath();
    CHECK(readFile(kernelFile, kernel));
    CHECK(readFile(fdtFile, fdt));
    CHECK(kernel.size() == 49'045'944ULL);
    CHECK(verifyLinuxArtifact(kernelFile, runDirectory / "artifact-verification.txt"));
    std::string kernelHash;
    std::string configHash;
    std::string fdtHash;
    CHECK(sha256File(kernelFile, runDirectory / "kernel-sha256.txt", kernelHash));
    CHECK(sha256File(configFile, runDirectory / "kernel-config-sha256.txt", configHash));
    CHECK(sha256File(fdtFile, runDirectory / "reference-fdt-sha256.txt", fdtHash));
    CHECK(kernelHash == "c3baf4467971e47dc8737780a17910349d6754b5c771b92d665ba12fccee50fd");
    CHECK(configHash == "592aabf1a65d0ca6b112921a7e323543727466fc394e312a1ea938d30b5b8bfa");
    CHECK(fdtHash == "780eac480de5f11773fded8b3bbd959859af9d8c508b10dded7b2243eb165c37");
    CHECK(inspectLinuxSymbols(kernelFile, runDirectory / "linux-symbol-inspection.txt"));
    std::string symbolEvidence;
    {
        std::ifstream symbols(runDirectory / "linux-symbol-inspection.txt",
                              std::ios::binary);
        std::ostringstream contents;
        contents << symbols.rdbuf();
        symbolEvidence = contents.str();
    }
    LinuxElfEvidence elfEvidence;
    CHECK(symbolEvidence.find("result=PASS") != std::string::npos);
    const bool elfEvidenceValid = parseLinuxElfEvidence(symbolEvidence, elfEvidence);
    CHECK(elfEvidenceValid);
    CHECK(symbolEvidence.find("sprg1_install_spr=273") != std::string::npos);
    CHECK(symbolEvidence.find("sprg1_install_rs=r3") != std::string::npos);
    CHECK(symbolEvidence.find("hv0_branch_target=") != std::string::npos);

    if (kernel.empty() || fdt.empty() || !elfEvidenceValid) return;
    AuthenticReplay first = runAuthenticLinux(kernel, fdt, elfEvidence);
    AuthenticReplay second = runAuthenticLinux(kernel, fdt, elfEvidence);
    CHECK(first.setup && second.setup);
    CHECK(first.fdtMatches && second.fdtMatches);
    CHECK(first.hvBranchTaken && second.hvBranchTaken);
    CHECK(first.setupPacaReturned && second.setupPacaReturned);
    CHECK(first.prefixRetired > 0 &&
          second.prefixRetired == first.prefixRetired);
    CHECK(first.fetchedFrontier && second.fetchedFrontier);
    CHECK(first.before.nip == elfEvidence.sprg1Nip &&
          second.before.nip == first.before.nip);
    CHECK(first.rawWord == elfEvidence.sprg1Word &&
          second.rawWord == first.rawWord);
    CHECK(first.decode == "mtspr 273,r3" && second.decode == first.decode);
    CHECK(first.before.gpr[3] == elfEvidence.bootPaca &&
          second.before.gpr[3] == first.before.gpr[3]);
    CHECK(first.before.gpr[13] == first.before.gpr[3] &&
          second.before.gpr[13] == second.before.gpr[3]);
    CHECK(first.initialSprg1 == 0 && second.initialSprg1 == first.initialSprg1);
    CHECK((first.before.msr & (MSR_PR | MSR_HV)) == 0 &&
          (second.before.msr & (MSR_PR | MSR_HV)) == 0 &&
          (first.before.msr & MSR_SF) != 0 && second.before.msr == first.before.msr);
    CHECK(first.before.cr == second.before.cr && first.before.xer == second.before.xer);
    CHECK(first.lpidAtFrontier == 1U && second.lpidAtFrontier == first.lpidAtFrontier);
    CHECK(first.pointerMapped && second.pointerMapped);
    CHECK(first.pacaBacking == (elfEvidence.bootPaca & kGuestRealMask) &&
          second.pacaBacking == first.pacaBacking);
    CHECK(first.pacaBytesHash == second.pacaBytesHash);
    CHECK(first.frontierRetired && second.frontierRetired);
    CHECK(first.after.sprg1 == first.before.gpr[3] &&
          second.after.sprg1 == second.before.gpr[3]);
    CHECK(first.after.nip == elfEvidence.sprg1Nip + 4U &&
          second.after.nip == first.after.nip);
    CHECK(first.ramBeforeSPRG1 == first.ramAfterSPRG1 &&
          second.ramBeforeSPRG1 == second.ramAfterSPRG1);
    CHECK(first.continuationRetired >= 10'000U &&
          second.continuationRetired == first.continuationRetired);
    CHECK(first.extswFetched && second.extswFetched);
    CHECK(first.extswRawWord == 0x7CA507B4U &&
          second.extswRawWord == first.extswRawWord);
    CHECK(!first.extswRetired && !second.extswRetired);
    CHECK(!first.stoppedOnUnsupported && !second.stoppedOnUnsupported);
    CHECK(first.stopClass == "phase33-authenticated-extsw-boundary");
    CHECK(first.sprg1ReadbackCorrect && second.sprg1ReadbackCorrect);
    CHECK(first.totalRetired == second.totalRetired);
    CHECK(first.stopClass == second.stopClass && first.stopNip == second.stopNip);
    CHECK(first.stopWord == second.stopWord &&
          first.stopDisassembly == second.stopDisassembly);
    CHECK(first.traceDigest == second.traceDigest);
    CHECK(first.finalSprg1 == second.finalSprg1);
    CHECK(first.finalRam == second.finalRam);
    CHECK(sameRegisters(first.before, second.before));
    CHECK(sameRegisters(first.after, second.after));
    CHECK(sameRegisters(first.final, second.final));

    std::ostringstream pre;
    pre << "kernel_sha256=" << kernelHash << "\nfdt_sha256=" << fdtHash
        << "\nsetup_paca_symbol=" << hex(elfEvidence.setupPaca)
        << "\nsetup_paca_sprg1_offset="
        << hex(elfEvidence.sprg1Nip - elfEvidence.setupPaca)
        << "\nboot_paca_symbol_value=" << hex(elfEvidence.bootPaca)
        << "\nSPRG1_install_word=" << wordHex(static_cast<uint32_t>(elfEvidence.sprg1Word))
        << "\nHPACA_branch_word=" << wordHex(static_cast<uint32_t>(elfEvidence.hvBranchWord))
        << "\nhv_branch_taken=" << first.hvBranchTaken
        << "\nsetup_paca_returned=" << first.setupPacaReturned
        << "\nprefix_retired=" << first.prefixRetired
        << "\nNIP=" << hex(first.before.nip)
        << "\ninstruction=" << first.decode
        << "\nraw_word=" << wordHex(first.rawWord)
        << "\nR3=" << hex(first.before.gpr[3])
        << "\nR13=" << hex(first.before.gpr[13])
        << "\nSPRG1_before=" << hex(first.before.sprg1)
        << "\nMSR=" << hex(first.before.msr)
        << "\nLPID=" << first.lpidAtFrontier
        << "\nCR=0x" << std::hex << first.before.cr
        << "\nXER=0x" << first.before.xer
        << "\nPACA_guest_real_backing=" << hex(first.pacaBacking)
        << "\nPACA_32_byte_hash=0x" << std::hex << first.pacaBytesHash << "\n";
    CHECK(writeText(runDirectory / "linux-pre-sprg1-state.txt", pre.str()));
    std::ostringstream retired;
    retired << "fetched_word=" << wordHex(first.rawWord)
        << "\nindependent_SPR=(8<<5)|17=" << 273
        << "\nproduction_decode=" << first.decode
        << "\nR3_before=" << hex(first.before.gpr[3])
        << "\nSPRG1_before=" << hex(first.before.sprg1)
        << "\nSPRG1_after=" << hex(first.after.sprg1)
        << "\nNIP_after=" << hex(first.after.nip)
        << "\nretired_through_instruction=" << (first.prefixRetired + 1U)
        << "\nCR_preserved=" << (first.after.cr == first.before.cr)
        << "\nXER_preserved=" << (first.after.xer == first.before.xer)
        << "\nMSR_preserved=" << (first.after.msr == first.before.msr)
        << "\nRAM_unchanged_by_instruction="
        << (first.ramBeforeSPRG1 == first.ramAfterSPRG1) << "\n";
    CHECK(writeText(runDirectory / "authentic-sprg1-retirement.txt", retired.str()));
    std::ostringstream continuation;
    continuation << "additional_retirements_after_old_frontier="
        << first.continuationRetired << "\ntotal_guest_retirements="
        << first.totalRetired << "\nstop_class=" << first.stopClass
        << "\nstop_nip=" << hex(first.stopNip)
        << "\nstop_word=" << wordHex(first.stopWord)
        << "\nstop_instruction=" << first.stopDisassembly
        << "\nSPRG1_final=" << hex(first.finalSprg1)
        << "\nSPRG1_guest_reads=" << first.sprg1Reads
        << "\ntrace_digest=0x" << std::hex << first.traceDigest
        << "\n" << first.trace;
    CHECK(writeText(runDirectory / "bounded-linux-continuation.txt", continuation.str()));
    std::ostringstream comparison;
    comparison << "runs=2\nrun1_prefix_retired=" << first.prefixRetired
        << "\nrun2_prefix_retired=" << second.prefixRetired
        << "\nrun1_R3=" << hex(first.before.gpr[3])
        << "\nrun2_R3=" << hex(second.before.gpr[3])
        << "\nrun1_SPRG1_after=" << hex(first.after.sprg1)
        << "\nrun2_SPRG1_after=" << hex(second.after.sprg1)
        << "\nrun1_post_NIP=" << hex(first.after.nip)
        << "\nrun2_post_NIP=" << hex(second.after.nip)
        << "\nrun1_total_retired=" << first.totalRetired
        << "\nrun2_total_retired=" << second.totalRetired
        << "\nrun1_stop=" << hex(first.stopNip) << " " << wordHex(first.stopWord)
        << "\nrun2_stop=" << hex(second.stopNip) << " " << wordHex(second.stopWord)
        << "\ntrace_digest_equal=" << (first.traceDigest == second.traceDigest)
        << "\nfinal_state_equal=" << sameRegisters(first.final, second.final)
        << "\n";
    CHECK(writeText(runDirectory / "two-run-comparison.txt", comparison.str()));
    CHECK(writeText(runDirectory / "authentic-linux-trace.txt", first.trace));
    CHECK(writeText(runDirectory / "programs-A-N.txt",
        "A exact fetched Linux instruction: authentic replay\n"
        "B reversed MTSPR SPR fields and RS cases: production VM-step tests\n"
        "C full-width SPRG1 writes: production VM-step tests\n"
        "D MFSPR read-after-write: production VM-step tests and replay history\n"
        "E supervisor access with PR=0, HV=0: production VM-step tests\n"
        "F problem-state Program exception and recovery: production VM-step tests\n"
        "G PVR preserved; SPRG0/2/3 and HSPRG0 stay unsupported: decoder tests\n"
        "H GPR/CR/XER/MSR/LR/CTR/RAM invariants: production VM-step tests\n"
        "I reset and pause/resume lifecycle: production VM tests\n"
        "J v6 full VM checkpoint and v1-v5 payload compatibility: tests\n"
        "K separate VM and active-LPID contexts: production VM tests\n"
        "L actual MTSPR/MFSPR words through VirtualMachine::step(): tests\n"
        "M authentic Linux setup_paca SPRG1 write: fresh replay\n"
        "N two fresh replays and bounded Linux continuation: artifacts\n"));
    CHECK(writeText(runDirectory / "regression-counts.txt",
        "phase33_focused_checks=" + std::to_string(focusedChecks) +
        "\nphase33_linux_replay_checks=" + std::to_string(checks - firstCheck) +
        "\nphase33_failures=" + std::to_string(failures) + "\n"));
    linuxReplayChecks += checks - firstCheck;
}

void writeArtifactManifest() {
    std::ostringstream manifest;
    const auto temporary = runDirectory / "_sha256.tmp";
    for (const auto& entry : std::filesystem::directory_iterator(runDirectory)) {
        if (!entry.is_regular_file() ||
            entry.path().filename() == "artifact-sha256-manifest.txt" ||
            entry.path().filename() == "_sha256.tmp") continue;
        std::string digest;
        if (sha256File(entry.path(), temporary, digest)) {
            manifest << digest << "  " << entry.path().filename().string() << "\n";
        }
    }
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    writeText(runDirectory / "artifact-sha256-manifest.txt", manifest.str());
}

} // namespace

int main() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (const char* configured = std::getenv("GUIDEXOS_PPC64_PHASE33_RUN")) {
        runDirectory = configured;
    } else {
        runDirectory = std::filesystem::path(
            R"(E:\CodexArtifacts\guideXOS_Hypervisor\PPC64\Phase33)") /
            ("run-" + std::to_string(now));
    }
    std::error_code directoryError;
    std::filesystem::create_directories(runDirectory, directoryError);
    CHECK(!directoryError);

    testSpecialRegisterXfxAliases();
    testEncodingAndFullWidthExecution();
    testPrivilegeAndExceptionDelivery();
    testPVRAndUnrelatedSPRIsolation();
    testLifecycleOwnershipAndCheckpoint();
    testHypervisorSupervisorAccess();
    testAuthenticLinuxContinuation();
    writeArtifactManifest();

    std::printf("PPC64 Phase 33: checks=%d focused=%d linux_replay=%d failures=%d\n",
                checks, focusedChecks, linuxReplayChecks, failures);
    std::printf("artifact_directory=%s\n", runDirectory.string().c_str());
    return failures == 0 ? 0 : 1;
}
