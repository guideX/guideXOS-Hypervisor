#include "aarch64/AArch64Cpu.h"
#include "aarch64/AArch64ISAPlugin.h"
#include "IMemory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace aarch64;

namespace {

unsigned checks = 0;
unsigned failures = 0;

void check(bool condition, const char* expression, unsigned line) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "AARCH64-24R1 FAILED line " << line << ": "
                  << expression << '\n';
    }
}

void checkEq(uint64_t expected, uint64_t actual, const char* expression,
             unsigned line) {
    ++checks;
    if (expected != actual) {
        ++failures;
        std::cerr << "AARCH64-24R1 FAILED line " << line << ": "
                  << expression << " expected=0x" << std::hex << expected
                  << " actual=0x" << actual << std::dec << '\n';
    }
}

#define CHECK(value) check((value), #value, __LINE__)
#define CHECK_EQ(expected, actual) \
    checkEq((expected), (actual), #expected " == " #actual, __LINE__)

class FlatMemory final : public ia64::IMemory {
public:
    explicit FlatMemory(size_t bytes) : bytes_(bytes, 0) {}
    FlatMemory(const FlatMemory& other) : bytes_(other.bytes_) {}
    FlatMemory& operator=(const FlatMemory& other) {
        if (this != &other) bytes_ = other.bytes_;
        return *this;
    }

    void Read(uint64_t address, uint8_t* destination, size_t size) const override {
        checkRange(address, size);
        std::memcpy(destination, bytes_.data() + static_cast<size_t>(address), size);
    }
    void Write(uint64_t address, const uint8_t* source, size_t size) override {
        checkRange(address, size);
        std::memcpy(bytes_.data() + static_cast<size_t>(address), source, size);
    }
    void loadBuffer(uint64_t address, const uint8_t* source, size_t size) override {
        Write(address, source, size);
    }
    void loadBuffer(uint64_t address, const std::vector<uint8_t>& source) override {
        Write(address, source.data(), source.size());
    }
    size_t GetTotalSize() const override { return bytes_.size(); }
    void Clear() override { std::fill(bytes_.begin(), bytes_.end(), 0); }
    const uint8_t* GetRawData() const override { return bytes_.data(); }
    const std::vector<uint8_t>& bytes() const { return bytes_; }

private:
    void checkRange(uint64_t address, size_t size) const {
        if (address > bytes_.size() || size > bytes_.size() - static_cast<size_t>(address))
            throw std::out_of_range("AArch64 undefined-feature test memory range");
    }
    std::vector<uint8_t> bytes_;
};

void put32(ia64::IMemory& memory, uint64_t address, uint32_t value) {
    const uint8_t bytes[4] = {static_cast<uint8_t>(value),
                              static_cast<uint8_t>(value >> 8),
                              static_cast<uint8_t>(value >> 16),
                              static_cast<uint8_t>(value >> 24)};
    memory.Write(address, bytes, sizeof(bytes));
}

uint32_t encodeMovz(uint8_t rd, uint16_t imm16) {
    return 0xD2800000u | (static_cast<uint32_t>(imm16) << 5) | rd;
}

uint32_t encodeAddImm(uint8_t rd, uint8_t rn, uint16_t imm12) {
    return 0x91000000u | (static_cast<uint32_t>(imm12) << 10) |
           (static_cast<uint32_t>(rn) << 5) | rd;
}

uint32_t encodeSys(bool read, uint8_t op0, uint8_t op1, uint8_t crn,
                   uint8_t crm, uint8_t op2, uint8_t rt) {
    return (read ? 0xD5200000u : 0xD5000000u) |
           (static_cast<uint32_t>(op0) << 19) |
           (static_cast<uint32_t>(op1) << 16) |
           (static_cast<uint32_t>(crn) << 12) |
           (static_cast<uint32_t>(crm) << 8) |
           (static_cast<uint32_t>(op2) << 5) | rt;
}

constexpr uint32_t kMrsEsrX1 = 0xD5385201u;
constexpr uint32_t kMrsElrX2 = 0xD5384022u;
constexpr uint32_t kMrsSpsrX3 = 0xD5384003u;
constexpr uint32_t kMrsCurrentElX4 = 0xD5384244u;
constexpr uint32_t kMsrVbarX0 = 0xD518C000u;
constexpr uint32_t kMsrElrX1 = 0xD5184021u;
constexpr uint32_t kMsrSpsrX1 = 0xD5184001u;
constexpr uint32_t kEret = 0xD69F03E0u;
constexpr uint32_t kAddX2X2Four = 0x91001042u;
constexpr uint32_t kMsrElrX2 = 0xD5184022u;
constexpr uint64_t kInitPc = 0x1000;
constexpr uint64_t kVbar = 0x2000;
constexpr uint64_t kEl0App = 0x3000;
constexpr uint32_t kUndefinedEsr = 0x02000000u;
constexpr uint32_t kNzcvMask = 0xF0000000u;
constexpr uint32_t kDaifMask = 0x000003C0u;

struct Fixture {
    const char* family;
    const char* disassembly;
    uint32_t word;
};

// The encodings and disassemblies below are independently documented in the
// fixture manifest. The FP/SIMD words also occur in LLVM's AArch64 MC tests;
// PTRUE and ZERO are defined by the Arm A64 instruction descriptions; FMOPA
// is cross-checked by Arm's disassembly guide and the SME architecture supplement.
constexpr Fixture kFixtures[] = {
    {"FP", "fadd d0, d1, d2", 0x1E622820u},
    {"Advanced SIMD", "add v0.16b, v1.16b, v2.16b", 0x4E228420u},
    {"SVE", "ptrue p0.b", 0x2518E3E0u},
    {"SME", "zero {za}", 0xC00800FFu},
    {"SME", "fmopa za0.s, p0/m, p0/m, z0.s, z1.s", 0x80810000u},
};

uint64_t vectorForOrigin(uint32_t pstate, uint64_t vbar) {
    const uint32_t mode = pstate & 0x1Fu;
    const uint64_t offset = mode == 0x5u ? 0x200u :
                            (mode == 0x4u ? 0x000u : 0x400u);
    return vbar + offset;
}

void installUndefinedHandler(FlatMemory& memory, uint64_t vector) {
    const uint32_t handler[] = {
        kMrsEsrX1,
        kMrsElrX2,
        kMrsSpsrX3,
        kMrsCurrentElX4,
        kAddX2X2Four,
        kMsrElrX2,
        kEret,
    };
    for (size_t i = 0; i < std::size(handler); ++i)
        put32(memory, vector + i * 4u, handler[i]);
}

std::vector<uint8_t> serializeCpu(const Cpu& cpu) {
    AArch64State state(cpu);
    std::vector<uint8_t> bytes(kSerializedStateSize);
    state.serialize(bytes.data());
    return bytes;
}

void restoreCpu(const std::vector<uint8_t>& bytes, Cpu& cpu) {
    AArch64State state;
    state.deserialize(bytes.data());
    state.applyTo(cpu);
}

struct GuestScenario {
    FlatMemory memory{0x8000};
    Cpu cpu{kInitPc, ExceptionLevel::EL1};
    uint32_t originalPstate = 0;
    uint64_t faultPc = 0;
    uint64_t vector = 0;
};

GuestScenario makeScenario(const Fixture& fixture, bool fromEl0,
                           uint32_t initialMode) {
    GuestScenario scenario;
    scenario.originalPstate = initialMode;
    scenario.cpu.setPstate(initialMode);
    scenario.cpu.setSpEl0(0x7000);
    scenario.cpu.setSpEl1(0x7800);
    scenario.cpu.writeX(10, 9);
    scenario.cpu.writeX(11, 0xDEADBEEFCAFEBABEULL);

    const uint64_t vectorOffset = fromEl0 ? 0x400u :
        (initialMode == 5u ? 0x200u : 0x000u);
    scenario.vector = kVbar + vectorOffset;
    installUndefinedHandler(scenario.memory, scenario.vector);

    if (!fromEl0) {
        put32(scenario.memory, kInitPc, encodeMovz(0, static_cast<uint16_t>(kVbar)));
        put32(scenario.memory, kInitPc + 4, kMsrVbarX0);
        put32(scenario.memory, kInitPc + 8, fixture.word);
        put32(scenario.memory, kInitPc + 12, encodeAddImm(11, 10, 1));
        scenario.faultPc = kInitPc + 8;
        return scenario;
    }

    put32(scenario.memory, kInitPc, encodeMovz(0, static_cast<uint16_t>(kVbar)));
    put32(scenario.memory, kInitPc + 4, kMsrVbarX0);
    put32(scenario.memory, kInitPc + 8, encodeMovz(1, static_cast<uint16_t>(kEl0App)));
    put32(scenario.memory, kInitPc + 12, kMsrElrX1);
    put32(scenario.memory, kInitPc + 16, encodeMovz(1, 0));
    put32(scenario.memory, kInitPc + 20, kMsrSpsrX1);
    put32(scenario.memory, kInitPc + 24, kEret);
    put32(scenario.memory, kEl0App, fixture.word);
    put32(scenario.memory, kEl0App + 4, encodeAddImm(11, 10, 1));
    scenario.faultPc = kEl0App;
    return scenario;
}

void runSetup(GuestScenario& scenario, bool fromEl0) {
    const unsigned count = fromEl0 ? 7u : 2u;
    for (unsigned i = 0; i < count; ++i)
        CHECK(scenario.cpu.step(scenario.memory) == Fault::None);
    CHECK_EQ(scenario.faultPc, scenario.cpu.pc());
    CHECK_EQ(fromEl0 ? 0u : 1u,
             static_cast<uint32_t>(scenario.cpu.exceptionLevel()));
}

void checkEntryState(GuestScenario& scenario, uint32_t pstateBefore,
                     const std::array<uint64_t, 31>& regsBefore,
                     uint64_t sp0Before, uint64_t sp1Before,
                     uint64_t farBefore,
                     const std::vector<uint8_t>& ramBefore) {
    CHECK(scenario.cpu.step(scenario.memory) == Fault::None);
    CHECK_EQ(scenario.vector, scenario.cpu.pc());
    CHECK_EQ(scenario.faultPc, scenario.cpu.elrEl1());
    CHECK_EQ(pstateBefore, scenario.cpu.spsrEl1());
    CHECK_EQ(kUndefinedEsr, scenario.cpu.esrEl1());
    CHECK_EQ(farBefore, scenario.cpu.farEl1()); // FAR is not written for UNDEFINED.
    CHECK_EQ((pstateBefore & kNzcvMask) | kDaifMask | 0x5u,
             scenario.cpu.pstate());
    CHECK(scenario.cpu.exceptionLevel() == ExceptionLevel::EL1);
    CHECK_EQ(sp0Before, scenario.cpu.spEl0());
    CHECK_EQ(sp1Before, scenario.cpu.spEl1());
    CHECK_EQ(sp1Before, scenario.cpu.sp());
    for (unsigned i = 0; i < regsBefore.size(); ++i)
        CHECK_EQ(regsBefore[i], scenario.cpu.readX(i));
    CHECK(scenario.memory.bytes() == ramBefore);
}

void runHandlerAndContinuation(GuestScenario& scenario, uint32_t savedPstate,
                               bool fromEl0) {
    for (unsigned i = 0; i < 7; ++i)
        CHECK(scenario.cpu.step(scenario.memory) == Fault::None);
    CHECK_EQ(scenario.faultPc + 4, scenario.cpu.pc());
    CHECK_EQ(kUndefinedEsr, scenario.cpu.readX(1));
    CHECK_EQ(scenario.faultPc + 4, scenario.cpu.readX(2));
    CHECK_EQ(savedPstate, scenario.cpu.readX(3));
    CHECK_EQ(4, scenario.cpu.readX(4)); // CurrentEL reports EL1 as 0b0100.
    CHECK_EQ(fromEl0 ? 0u : 1u,
             static_cast<uint32_t>(scenario.cpu.exceptionLevel()));
    CHECK_EQ(savedPstate, scenario.cpu.pstate());
    CHECK_EQ(0xDEADBEEFCAFEBABEULL, scenario.cpu.readX(11));
    CHECK(scenario.cpu.step(scenario.memory) == Fault::None);
    CHECK_EQ(scenario.faultPc + 8, scenario.cpu.pc());
    CHECK_EQ(10, scenario.cpu.readX(11));
    CHECK_EQ(savedPstate, scenario.cpu.pstate());
}

void testClassificationAndHostFailureSeparation() {
    for (const Fixture& fixture : kFixtures) {
        const Decoded decoded = Cpu::decodeWord(fixture.word, 0x1000);
        CHECK(!decoded.valid);
        CHECK(decoded.generatesUndefinedInstruction);
        CHECK(decoded.fault == Fault::UnallocatedEncoding);

        FlatMemory memory(0x6000);
        put32(memory, 0x800, fixture.word);
        Cpu cpu(0x800, ExceptionLevel::EL1);
        cpu.setVbarEl1(0x1000);
        cpu.setSpEl1(0x5000);
        cpu.writeX(0, 0x0123456789ABCDEFULL);
        cpu.writeX(1, 0xFEDCBA9876543210ULL);
        cpu.setNzcv(true, false, true, true);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x1200, cpu.pc());
        CHECK_EQ(0x800, cpu.elrEl1());
        CHECK_EQ(kUndefinedEsr, cpu.esrEl1());
        CHECK_EQ(0x0123456789ABCDEFULL, cpu.readX(0));
        CHECK_EQ(0xFEDCBA9876543210ULL, cpu.readX(1));
        CHECK_EQ(0, cpu.cpacrEl1());
    }

    // Neighboring baseline integer and system instructions remain supported.
    CHECK(Cpu::decodeWord(0x91000420u, 0).op == Op::AddImm);
    CHECK(Cpu::decodeWord(0xD5381041u, 0).op == Op::Mrs);
    CHECK(Cpu::decodeWord(0xD503201Fu, 0).op == Op::Nop);

    // Valid baseline ADD extended-register is a known implementation gap and
    // remains a host-side UnsupportedFeature result.
    const Decoded unsupportedBaseline = Cpu::decodeWord(0x8B224020u, 0);
    CHECK(!unsupportedBaseline.valid);
    CHECK(!unsupportedBaseline.generatesUndefinedInstruction);
    CHECK(unsupportedBaseline.fault == Fault::UnsupportedFeature);
    FlatMemory unsupportedMemory(64);
    put32(unsupportedMemory, 0, 0x8B224020u);
    Cpu unsupportedCpu(0, ExceptionLevel::EL1);
    CHECK(unsupportedCpu.step(unsupportedMemory) == Fault::UnsupportedFeature);
    CHECK_EQ(0, unsupportedCpu.pc());
    CHECK_EQ(0, unsupportedCpu.esrEl1());

    // An invalid Decoded object that lacks the explicit architectural-event
    // tag remains a host error even if its legacy fault value says
    // UnallocatedEncoding. There is no blanket decode-failure conversion.
    Decoded untaggedInvalid;
    untaggedInvalid.valid = false;
    untaggedInvalid.fault = Fault::UnallocatedEncoding;
    untaggedInvalid.error = "synthetic untagged invalid decode";
    Cpu untaggedCpu(0, ExceptionLevel::EL1);
    CHECK(!untaggedInvalid.generatesUndefinedInstruction);
    CHECK(untaggedCpu.executeDecoded(untaggedInvalid) ==
          Fault::UnallocatedEncoding);
    CHECK_EQ(0, untaggedCpu.pc());
    CHECK_EQ(0, untaggedCpu.esrEl1());

    // An architecturally unallocated B.cond fixed bit is explicitly marked
    // guest-undefined, while an out-of-range host fetch stays InvalidFetch.
    const Decoded unallocated = Cpu::decodeWord(0x54000010u, 0);
    CHECK(!unallocated.valid && unallocated.generatesUndefinedInstruction);
    FlatMemory unallocatedMemory(0x1000);
    put32(unallocatedMemory, 0, 0x54000010u);
    Cpu unallocatedCpu(0, ExceptionLevel::EL1);
    unallocatedCpu.setVbarEl1(0x800);
    CHECK(unallocatedCpu.step(unallocatedMemory) == Fault::None);
    CHECK_EQ(0xA00, unallocatedCpu.pc());
    CHECK_EQ(kUndefinedEsr, unallocatedCpu.esrEl1());

    FlatMemory shortMemory(16);
    Cpu fetchFailure(0x1000, ExceptionLevel::EL1);
    fetchFailure.setVbarEl1(0x800);
    CHECK(fetchFailure.step(shortMemory) == Fault::InvalidFetch);
    CHECK_EQ(0x1000, fetchFailure.pc());
    CHECK_EQ(0, fetchFailure.esrEl1());

    // UDF #imm16, including the all-zero encoding, is a permanently
    // undefined architectural instruction rather than an empty-memory host
    // sentinel.
    constexpr uint32_t udfWord = 0x00001234u; // UDF #0x1234
    const Decoded udf = Cpu::decodeWord(udfWord, 0);
    CHECK(!udf.valid && udf.generatesUndefinedInstruction);
    FlatMemory udfMemory(0x1000);
    put32(udfMemory, 0, udfWord);
    Cpu udfCpu(0, ExceptionLevel::EL1);
    udfCpu.setVbarEl1(0x800);
    CHECK(udfCpu.step(udfMemory) == Fault::None);
    CHECK_EQ(0xA00, udfCpu.pc());
    CHECK_EQ(0, udfCpu.elrEl1());
    CHECK_EQ(kUndefinedEsr, udfCpu.esrEl1());

    const Decoded zeroUdf = Cpu::decodeWord(0, 0);
    CHECK(!zeroUdf.valid && zeroUdf.generatesUndefinedInstruction);
}

void testRunRetirementAccounting() {
    FlatMemory memory(0x2000);
    put32(memory, 0, 0x54000010u); // B.cond with architecturally reserved bit[4]
    put32(memory, 0xA00, 0xD503201Fu); // handler NOP
    Cpu cpu(0, ExceptionLevel::EL1);
    cpu.setVbarEl1(0x800);

    const RunOutcome undefinedRun = cpu.run(memory, 1);
    CHECK(!undefinedRun.stoppedOnFault);
    CHECK_EQ(1, undefinedRun.stepsExecuted);
    CHECK_EQ(0, undefinedRun.instructionsRetired);
    CHECK_EQ(0xA00, cpu.pc());
    CHECK_EQ(kUndefinedEsr, cpu.esrEl1());

    const RunOutcome handlerRun = cpu.run(memory, 1);
    CHECK(!handlerRun.stoppedOnFault);
    CHECK_EQ(1, handlerRun.stepsExecuted);
    CHECK_EQ(1, handlerRun.instructionsRetired);
    CHECK_EQ(0xA04, cpu.pc());
}

void testEntryRoutingAndSideEffects() {
    constexpr uint32_t nzcv = 0xB0000000u;
    constexpr uint64_t faultPc = 0xFFC;
    constexpr uint32_t pageBoundaryFixture = 0x1E622820u;
    const uint32_t modes[] = {5u, 4u, 0u}; // EL1h, EL1t, EL0t.
    for (uint32_t mode : modes) {
        FlatMemory memory(0x6000);
        put32(memory, faultPc, pageBoundaryFixture);
        Cpu cpu(faultPc, mode == 0 ? ExceptionLevel::EL0 : ExceptionLevel::EL1);
        const uint32_t priorPstate = nzcv | (mode == 0 ? 0u : mode) | 0x80u;
        cpu.setPstate(priorPstate);
        cpu.setVbarEl1(0x2000);
        cpu.setSpEl0(0x4440);
        cpu.setSpEl1(0x5550);
        cpu.setFarEl1(0xABCDEF00u);
        cpu.writeX(0, 0x1111222233334444ULL);
        cpu.writeX(30, 0xAAAABBBBCCCCDDDDULL);
        std::array<uint64_t, 31> regsBefore{};
        for (unsigned i = 0; i < regsBefore.size(); ++i)
            regsBefore[i] = cpu.readX(i);
        const uint64_t sp0 = cpu.spEl0();
        const uint64_t sp1 = cpu.spEl1();
        const std::vector<uint8_t> ramBefore = memory.bytes();
        GuestScenario scenario;
        scenario.memory = memory;
        scenario.cpu = cpu;
        scenario.faultPc = faultPc;
        scenario.vector = vectorForOrigin(priorPstate, 0x2000);
        checkEntryState(scenario, priorPstate, regsBefore, sp0, sp1,
                        0xABCDEF00u, ramBefore);
    }
}

void testFeatureIdReadbackAndPrivilege() {
    FlatMemory memory(0x2000);
    const uint32_t mrsPfr0 = encodeSys(true, 3, 0, 0, 4, 0, 0);
    const uint32_t mrsPfr1 = encodeSys(true, 3, 0, 0, 4, 1, 1);
    const uint32_t msrPfr0 = encodeSys(false, 3, 0, 0, 4, 0, 2);
    put32(memory, 0, mrsPfr0);
    put32(memory, 4, mrsPfr1);
    put32(memory, 8, msrPfr0);

    Cpu cpu(0, ExceptionLevel::EL1);
    cpu.writeX(2, UINT64_MAX);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kIdAa64Pfr0El1Value, cpu.readX(0));
    CHECK_EQ(0x01FF0011u, cpu.readX(0));
    CHECK_EQ(0xFu, (cpu.readX(0) >> 16) & 0xFu); // FP absent
    CHECK_EQ(0xFu, (cpu.readX(0) >> 20) & 0xFu); // AdvSIMD absent
    CHECK_EQ(0u, (cpu.readX(0) >> 32) & 0xFu); // SVE absent
    CHECK_EQ(1u, cpu.readX(0) & 0xFu); // EL0 AArch64 only
    CHECK_EQ(1u, (cpu.readX(0) >> 4) & 0xFu); // EL1 AArch64 only
    CHECK_EQ(0u, (cpu.readX(0) >> 8) & 0xFu); // EL2 absent
    CHECK_EQ(0u, (cpu.readX(0) >> 12) & 0xFu); // EL3 absent
    CHECK_EQ(1u, (cpu.readX(0) >> 24) & 0xFu); // GICv3 system-register interface
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kIdAa64Pfr1El1Value, cpu.readX(1));
    CHECK_EQ(0u, (cpu.readX(1) >> 24) & 0xFu); // SME absent
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0x02000000u, cpu.esrEl1()); // ID registers are read-only.
    CHECK_EQ(8, cpu.elrEl1());
    CHECK_EQ(0x200, cpu.pc());
    CHECK_EQ(UINT64_MAX, cpu.readX(2));

    FlatMemory el0Memory(0x2000);
    put32(el0Memory, 0, mrsPfr0);
    Cpu el0(0, ExceptionLevel::EL0);
    el0.setVbarEl1(0x800);
    CHECK(el0.step(el0Memory) == Fault::None);
    CHECK_EQ(0xC00, el0.pc());
    CHECK_EQ(0, el0.readX(0));
    CHECK_EQ(0, el0.elrEl1());
    CHECK_EQ(kUndefinedEsr, el0.esrEl1());
}

void testGuestHandlerAndSnapshotReplay(const Fixture& fixture, bool fromEl0,
                                       uint32_t initialMode) {
    GuestScenario beforeException = makeScenario(fixture, fromEl0, initialMode);
    runSetup(beforeException, fromEl0);
    const std::vector<uint8_t> beforeSnapshot = serializeCpu(beforeException.cpu);
    CHECK_EQ(400, beforeSnapshot.size());
    CHECK_EQ(kStateVersion, beforeSnapshot[4]);

    std::array<uint64_t, 31> regsBefore{};
    for (unsigned i = 0; i < regsBefore.size(); ++i)
        regsBefore[i] = beforeException.cpu.readX(i);
    const uint64_t sp0Before = beforeException.cpu.spEl0();
    const uint64_t sp1Before = beforeException.cpu.spEl1();
    const uint64_t farBefore = beforeException.cpu.farEl1();
    const std::vector<uint8_t> ramBefore = beforeException.memory.bytes();
    const uint32_t pstateBefore = beforeException.cpu.pstate();
    checkEntryState(beforeException, pstateBefore, regsBefore,
                    sp0Before, sp1Before, farBefore, ramBefore);

    GuestScenario afterEntry = makeScenario(fixture, fromEl0, initialMode);
    runSetup(afterEntry, fromEl0);
    CHECK(afterEntry.cpu.step(afterEntry.memory) == Fault::None);
    CHECK_EQ(afterEntry.vector, afterEntry.cpu.pc());
    CHECK_EQ(kUndefinedEsr, afterEntry.cpu.esrEl1());
    const std::vector<uint8_t> afterEntrySnapshot = serializeCpu(afterEntry.cpu);
    CHECK_EQ(400, afterEntrySnapshot.size());
    CHECK_EQ(kStateVersion, afterEntrySnapshot[4]);

    const uint32_t savedPstate = afterEntry.cpu.spsrEl1();
    runHandlerAndContinuation(afterEntry, savedPstate, fromEl0);
    const std::vector<uint8_t> expectedFinalCpu = serializeCpu(afterEntry.cpu);
    const std::vector<uint8_t> expectedFinalRam = afterEntry.memory.bytes();

    // Restore a pre-exception CPU checkpoint into an independent CPU and
    // replay the fault, vector handler, ERET and integer continuation.
    FlatMemory beforeReplayRam = makeScenario(fixture, fromEl0, initialMode).memory;
    // Use the exact initialized guest bytes from the captured scenario.
    beforeReplayRam = beforeException.memory;
    Cpu beforeReplay(kInitPc, ExceptionLevel::EL1);
    restoreCpu(beforeSnapshot, beforeReplay);
    const uint32_t replaySavedPstate = beforeReplay.pstate();
    CHECK(beforeReplay.step(beforeReplayRam) == Fault::None);
    CHECK_EQ(beforeReplay.pc(), beforeException.vector);
    GuestScenario replayBefore;
    replayBefore.memory = beforeReplayRam;
    replayBefore.cpu = beforeReplay;
    replayBefore.faultPc = beforeException.faultPc;
    replayBefore.vector = beforeException.vector;
    runHandlerAndContinuation(replayBefore, replaySavedPstate, fromEl0);

    // Restore independently after exception entry: hidden decode state must
    // not be required to resume at the saved vector.
    FlatMemory afterReplayRam = afterEntry.memory;
    Cpu afterReplay(kInitPc, ExceptionLevel::EL1);
    restoreCpu(afterEntrySnapshot, afterReplay);
    CHECK_EQ(afterEntry.vector, afterReplay.pc());
    CHECK_EQ(kUndefinedEsr, afterReplay.esrEl1());
    GuestScenario replayAfter;
    replayAfter.memory = afterReplayRam;
    replayAfter.cpu = afterReplay;
    replayAfter.faultPc = afterEntry.faultPc;
    replayAfter.vector = afterEntry.vector;
    runHandlerAndContinuation(replayAfter, replayAfter.cpu.spsrEl1(), fromEl0);

    CHECK(serializeCpu(replayBefore.cpu) == expectedFinalCpu);
    CHECK(replayBefore.memory.bytes() == expectedFinalRam);
    CHECK(serializeCpu(replayAfter.cpu) == expectedFinalCpu);
    CHECK(replayAfter.memory.bytes() == expectedFinalRam);
    std::cout << "guest " << fixture.family << " / " << fixture.disassembly
              << (fromEl0 ? " EL0" : (initialMode == 4u ? " EL1t" : " EL1h"))
              << ": ESR=0x02000000, ERET and before/after v3 snapshots PASS\n";
}

void testCpacrRegressionAndUnchangedStateSchema() {
    FlatMemory memory(0x1000);
    put32(memory, 0, 0xD5381041u); // MRS X1, CPACR_EL1
    put32(memory, 4, 0xD518105Fu); // MSR CPACR_EL1, XZR
    put32(memory, 8, 0xD538105Fu); // MRS XZR, CPACR_EL1
    put32(memory, 12, 0xD5033FDFu); // ISB
    put32(memory, 16, encodeAddImm(4, 4, 1));
    Cpu cpu(0, ExceptionLevel::EL1);
    cpu.writeX(4, 0);
    CHECK_EQ(400, serializeCpu(cpu).size());
    for (unsigned i = 0; i < 5; ++i) CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0, cpu.readX(1));
    CHECK_EQ(1, cpu.readX(4));
    CHECK_EQ(0, cpu.cpacrEl1());
    CHECK_EQ(20, cpu.pc());

    FlatMemory el0Memory(0x1000);
    put32(el0Memory, 0, 0xD5381041u);
    Cpu el0(0, ExceptionLevel::EL0);
    el0.setVbarEl1(0x800);
    CHECK(el0.step(el0Memory) == Fault::None);
    CHECK_EQ(0xC00, el0.pc());
    CHECK_EQ(kUndefinedEsr, el0.esrEl1());
    CHECK_EQ(0, el0.readX(1));
}

} // namespace

int main() {
    testClassificationAndHostFailureSeparation();
    testRunRetirementAccounting();
    testEntryRoutingAndSideEffects();
    testFeatureIdReadbackAndPrivilege();
    for (const Fixture& fixture : kFixtures) {
        testGuestHandlerAndSnapshotReplay(fixture, false, 5u);
        if (std::string(fixture.family) == "FP")
            testGuestHandlerAndSnapshotReplay(fixture, true, 5u);
    }
    testGuestHandlerAndSnapshotReplay(kFixtures[0], false, 4u);
    testCpacrRegressionAndUnchangedStateSchema();
    std::cout << "AArch64 undefined-feature checks=" << checks
              << " failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
