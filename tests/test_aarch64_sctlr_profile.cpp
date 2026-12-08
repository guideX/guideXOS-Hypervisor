#include "aarch64/AArch64Cpu.h"
#include "aarch64/AArch64ISAPlugin.h"
#include "aarch64/AArch64MMU.h"

#include "IMemory.h"

#include <algorithm>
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
        std::cerr << "AArch64 SCTLR profile FAILED line " << line << ": "
                  << expression << '\n';
    }
}

void checkEq(uint64_t expected, uint64_t actual, const char* expression,
             unsigned line) {
    ++checks;
    if (expected != actual) {
        ++failures;
        std::cerr << "AArch64 SCTLR profile FAILED line " << line << ": "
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

private:
    void checkRange(uint64_t address, size_t size) const {
        if (address > bytes_.size() || size > bytes_.size() - static_cast<size_t>(address))
            throw std::out_of_range("SCTLR profile memory range");
    }
    std::vector<uint8_t> bytes_;
};

constexpr uint64_t kLinuxSctlrMmuOff = UINT64_C(0x30500800);
constexpr uint64_t kExpectedLinuxFixedBits = (UINT64_C(1) << 29) |
    (UINT64_C(1) << 28) | (UINT64_C(1) << 23) | (UINT64_C(1) << 22) |
    (UINT64_C(1) << 21) | (UINT64_C(1) << 20) | (UINT64_C(1) << 11) |
    (UINT64_C(1) << 8) | (UINT64_C(1) << 5);
constexpr uint32_t kMsrSctlrX0 = 0xD5181000u;
constexpr uint32_t kMrsX1Sctlr = 0xD5381001u;
constexpr uint32_t kIsb = 0xD5033FDFu;

void put32(ia64::IMemory& memory, uint64_t address, uint32_t value) {
    const uint8_t bytes[4] = {
        static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8),
        static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 24)};
    memory.Write(address, bytes, sizeof(bytes));
}

void put64(ia64::IMemory& memory, uint64_t address, uint64_t value) {
    uint8_t bytes[8] = {};
    for (unsigned index = 0; index < 8; ++index)
        bytes[index] = static_cast<uint8_t>(value >> (8u * index));
    memory.Write(address, bytes, sizeof(bytes));
}

constexpr uint64_t make39BitTcr() {
    return 25u | (25ULL << 16) | (2ULL << 30) | (5ULL << 32);
}

uint64_t writableExecutablePage(uint64_t physicalAddress) {
    return (physicalAddress & UINT64_C(0x0000FFFFFFFFF000)) |
           3u | (3ULL << 8) | (1ULL << 10);
}

void mapVa1000ToPa8000(ia64::IMemory& memory) {
    constexpr uint64_t root = 0x4000;
    constexpr uint64_t level2 = 0x5000;
    constexpr uint64_t level3 = 0x6000;
    put64(memory, root, level2 | 3u);
    put64(memory, level2, level3 | 3u);
    put64(memory, level3 + 8, writableExecutablePage(0x8000));
}

void testAuthenticLinuxMmuOffValue() {
    FlatMemory memory(0x1000);
    put32(memory, 0x100, kMsrSctlrX0);
    put32(memory, 0x104, kIsb);
    put32(memory, 0x108, kMrsX1Sctlr);

    Cpu cpu(0x100, ExceptionLevel::EL1);
    cpu.writeX(0, kLinuxSctlrMmuOff);
    const uint32_t initialPstate = cpu.pstate();

    CHECK_EQ(kExpectedLinuxFixedBits, kSctlrEl1FixedOneMask);
    CHECK_EQ(UINT64_C(0x30F00920), kSctlrEl1FixedOneMask);
    CHECK_EQ(UINT64_C(0x30500800), kLinuxSctlrMmuOff);
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.sctlrEl1());
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.effectiveSctlrEl1());
    CHECK(cpu.step(memory) == Fault::None);
    const uint64_t expectedReadback = kLinuxSctlrMmuOff | kSctlrEl1FixedOneMask;
    CHECK_EQ(expectedReadback, cpu.sctlrEl1());
    CHECK_EQ(expectedReadback, cpu.effectiveSctlrEl1());
    CHECK_EQ(0x104, cpu.pc());
    CHECK_EQ(initialPstate, cpu.pstate());
    CHECK_EQ(0, cpu.sctlrEl1() & 1u); // Linux keeps the MMU disabled here.

    CHECK(cpu.step(memory) == Fault::None); // authentic following ISB
    CHECK_EQ(expectedReadback, cpu.effectiveSctlrEl1());
    CHECK_EQ(0x108, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(expectedReadback, cpu.readX(1));
    CHECK_EQ(0x10C, cpu.pc());
}

void testCachelessCiAndProfileRes0Readback() {
    FlatMemory memory(0x1000);
    put32(memory, 0x100, kMsrSctlrX0);
    put32(memory, 0x104, kIsb);
    put32(memory, 0x108, kMrsX1Sctlr);

    constexpr uint64_t c = UINT64_C(1) << 2;
    constexpr uint64_t i = UINT64_C(1) << 12;
    constexpr uint64_t res0Writes = (UINT64_C(1) << 63) |
        (UINT64_C(1) << 25) | (UINT64_C(1) << 24) |
        (UINT64_C(1) << 17) | (UINT64_C(1) << 13) |
        (UINT64_C(1) << 10) | (UINT64_C(1) << 6);
    constexpr uint64_t razWiWrite = UINT64_C(1) << 7;

    Cpu cpu(0x100, ExceptionLevel::EL1);
    cpu.writeX(0, kLinuxSctlrMmuOff | c | i | res0Writes | razWiWrite);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kExpectedLinuxFixedBits | c | i, cpu.sctlrEl1());
    CHECK_EQ(kExpectedLinuxFixedBits, cpu.effectiveSctlrEl1());
    CHECK_EQ(0x104, cpu.pc());

    // C/I update the programmed state while memory stays cacheless and
    // coherent; all attempted profile-RES0 writes read back as zero.
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kExpectedLinuxFixedBits | c | i, cpu.effectiveSctlrEl1());
    CHECK_EQ(0x108, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kExpectedLinuxFixedBits | c | i, cpu.readX(1));
    CHECK_EQ(0, cpu.readX(1) & (res0Writes | razWiWrite));
    CHECK_EQ(0x10C, cpu.pc());

    // Replace an instruction that has already executed, branch back, and
    // confirm that I=1 observes coherent memory without a simulated I-cache.
    put32(memory, 0x108, 0xD2800541u); // movz x1, #42
    put32(memory, 0x10C, 0x17FFFFFFu); // b 0x108
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0x108, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(42, cpu.readX(1));
    CHECK_EQ(0x10C, cpu.pc());
}

void testPendingMmuControlAndAtomicUnsupportedWrite() {
    FlatMemory memory(0x1000);
    put32(memory, 0x100, kMsrSctlrX0);
    put32(memory, 0x104, kIsb);

    Cpu cpu(0x100, ExceptionLevel::EL1);
    const uint64_t pending = kSctlrEl1FixedOneMask | (uint64_t{1} << 19) | 1u;
    cpu.writeX(0, pending);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(pending, cpu.sctlrEl1());
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.effectiveSctlrEl1());
    CHECK_EQ(0x104, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(pending, cpu.effectiveSctlrEl1());

    Cpu rejected(0x100, ExceptionLevel::EL1);
    const uint64_t unsupported = kSctlrEl1FixedOneMask | 1u | (uint64_t{1} << 1);
    rejected.writeX(0, unsupported); // SCTLR_EL1.A is outside this profile.
    const uint64_t beforeSctlr = rejected.sctlrEl1();
    const uint64_t beforeEffective = rejected.effectiveSctlrEl1();
    CHECK(rejected.step(memory) == Fault::UnsupportedFeature);
    CHECK_EQ(0x100, rejected.pc());
    CHECK_EQ(unsupported, rejected.readX(0));
    CHECK_EQ(beforeSctlr, rejected.sctlrEl1());
    CHECK_EQ(beforeEffective, rejected.effectiveSctlrEl1());
    CHECK(rejected.lastError().find("outside the implemented") != std::string::npos);

    Cpu umaRejected(0x100, ExceptionLevel::EL1);
    const uint64_t unsupportedUma =
        kSctlrEl1FixedOneMask | (uint64_t{1} << 9);
    umaRejected.writeX(0, unsupportedUma); // UMA requires EL0 DAIF trap behavior.
    CHECK(umaRejected.step(memory) == Fault::UnsupportedFeature);
    CHECK_EQ(0x100, umaRejected.pc());
    CHECK_EQ(kSctlrEl1FixedOneMask, umaRejected.sctlrEl1());
    CHECK_EQ(kSctlrEl1FixedOneMask, umaRejected.effectiveSctlrEl1());

    put32(memory, 0x100, kMrsX1Sctlr);
    rejected.reset(0x100, ExceptionLevel::EL1);
    CHECK(rejected.step(memory) == Fault::None);
    CHECK_EQ(beforeSctlr, rejected.readX(1)); // failed write preserved readback
}

void testGuestMmuEnableSameValueAndDisableTransitions() {
    FlatMemory memory(0x10000);
    mapVa1000ToPa8000(memory);
    put32(memory, 0x1000, kMsrSctlrX0); // M=0 -> M=1
    put32(memory, 0x1004, kIsb);
    put32(memory, 0x1020, 0xD2800C63u); // MOVZ X3, #99 after M is disabled
    put32(memory, 0x8008, 0xD2800541u); // MOVZ X1, #42 through translated fetch
    put32(memory, 0x800C, kMsrSctlrX0); // M=1 -> M=1
    put32(memory, 0x8010, kIsb);
    put32(memory, 0x8014, 0xD2800000u); // MOVZ X0, #0
    put32(memory, 0x8018, kMsrSctlrX0); // M=1 -> M=0
    put32(memory, 0x801C, kIsb);

    Cpu cpu(0x1000, ExceptionLevel::EL1);
    cpu.setTcrEl1(make39BitTcr());
    cpu.setTtbr0El1(0x4000);
    cpu.setMairEl1(0xFF);
    cpu.writeX(0, kSctlrEl1FixedOneMask | 1u);

    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0x1004, cpu.pc());
    CHECK_EQ(1, cpu.sctlrEl1() & 1u);
    CHECK_EQ(0, cpu.effectiveSctlrEl1() & 1u);
    CHECK(cpu.step(memory) == Fault::None); // ISB commits M=1
    CHECK_EQ(1, cpu.effectiveSctlrEl1() & 1u);
    CHECK_EQ(0x1008, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // fetch from PA 0x8008
    CHECK_EQ(42, cpu.readX(1));
    CHECK_EQ(0x100C, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // M=1 -> M=1
    CHECK_EQ(1, cpu.effectiveSctlrEl1() & 1u);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(1, cpu.effectiveSctlrEl1() & 1u);
    CHECK_EQ(0x1014, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // prepare SCTLR.M=0
    CHECK_EQ(0x1018, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // M=1 -> M=0 remains pending
    CHECK_EQ(0, cpu.sctlrEl1() & 1u);
    CHECK_EQ(1, cpu.effectiveSctlrEl1() & 1u);
    CHECK(cpu.step(memory) == Fault::None); // ISB commits M=0
    CHECK_EQ(0, cpu.effectiveSctlrEl1() & 1u);
    CHECK_EQ(0x1020, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // fetch returns to physical memory
    CHECK_EQ(99, cpu.readX(3));
    CHECK_EQ(0x1024, cpu.pc());
}

void testWxNTransitionIsSynchronizedWhileMmuEnabled() {
    FlatMemory memory(0x10000);
    mapVa1000ToPa8000(memory);
    put32(memory, 0x8000, kMsrSctlrX0);
    put32(memory, 0x8004, kIsb);

    Cpu cpu(0x1000, ExceptionLevel::EL1);
    cpu.setSctlrEl1(kSctlrEl1FixedOneMask | 1u);
    cpu.setTcrEl1(make39BitTcr());
    cpu.setTtbr0El1(0x4000);
    cpu.setMairEl1(0xFF);
    cpu.writeX(0, kSctlrEl1FixedOneMask | 1u | (uint64_t{1} << 19));

    const auto translateInstruction = [&]() {
        return AArch64MMU::translate(memory, 0x1000, 1, MMUAccess::Instruction,
            cpu.effectiveTcrEl1(), cpu.effectiveTtbr0El1(),
            cpu.effectiveTtbr1El1(), cpu.effectiveMairEl1(),
            (cpu.effectiveSctlrEl1() & (uint64_t{1} << 19)) != 0);
    };
    CHECK(translateInstruction().success);
    CHECK(cpu.step(memory) == Fault::None); // WXN=0 -> WXN=1 while M=1
    CHECK((cpu.sctlrEl1() & (uint64_t{1} << 19)) != 0);
    CHECK_EQ(0, cpu.effectiveSctlrEl1() & (uint64_t{1} << 19));
    CHECK_EQ(1, cpu.effectiveSctlrEl1() & 1u);
    CHECK(cpu.step(memory) == Fault::None); // ISB runs with the old effective WXN
    CHECK((cpu.effectiveSctlrEl1() & (uint64_t{1} << 19)) != 0);
    CHECK_EQ(1, cpu.effectiveSctlrEl1() & 1u);
    const MMUResult execute = translateInstruction();
    CHECK(!execute.success);
    CHECK(execute.fault == MMUFaultKind::Permission);
    const MMUResult write = AArch64MMU::translate(memory, 0x1000, 1,
        MMUAccess::Write, cpu.effectiveTcrEl1(), cpu.effectiveTtbr0El1(),
        cpu.effectiveTtbr1El1(), cpu.effectiveMairEl1(), true);
    CHECK(write.success); // WXN affects instruction permission, not write access
}

void testFixedRes1ReadbackAndLegacySnapshotUpgrade() {
    FlatMemory memory(0x1000);
    put32(memory, 0x100, kMsrSctlrX0);
    put32(memory, 0x104, kMrsX1Sctlr);
    Cpu cpu(0x100, ExceptionLevel::EL1);
    cpu.writeX(0, 0); // writes cannot clear architecturally fixed RES1 fields.
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.sctlrEl1());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.readX(1));

    AArch64State captured(cpu);
    std::vector<uint8_t> oldVersion3(kSerializedStateSize);
    captured.serialize(oldVersion3.data());
    for (size_t i = 320; i < 328; ++i) oldVersion3[i] = 0; // programmed SCTLR
    for (size_t i = 360; i < 368; ++i) oldVersion3[i] = 0; // effective SCTLR

    AArch64State restored;
    restored.deserialize(oldVersion3.data());
    CHECK_EQ(kSctlrEl1FixedOneMask, restored.sctlrEl1());
    Cpu restoredCpu;
    restored.applyTo(restoredCpu);
    CHECK_EQ(kSctlrEl1FixedOneMask, restoredCpu.effectiveSctlrEl1());
}

void testEl0CannotReadOrWriteSctlr() {
    FlatMemory memory(0x2000);
    put32(memory, 0x100, kMrsX1Sctlr);
    put32(memory, 0x104, kMsrSctlrX0);

    Cpu read(0x100, ExceptionLevel::EL0);
    read.setVbarEl1(0x1000);
    read.writeX(1, UINT64_C(0x1122334455667788));
    CHECK(read.step(memory) == Fault::None); // architectural EL0 trap to EL1
    CHECK_EQ(0, read.esrEl1() >> 26); // privileged SCTLR access is UNDEFINED at EL0
    CHECK_EQ(0x100, read.elrEl1());
    CHECK_EQ(0x1400, read.pc());
    CHECK_EQ(UINT64_C(0x1122334455667788), read.readX(1));
    CHECK_EQ(kSctlrEl1FixedOneMask, read.sctlrEl1());

    Cpu write(0x104, ExceptionLevel::EL0);
    write.setVbarEl1(0x1000);
    write.writeX(0, kLinuxSctlrMmuOff);
    CHECK(write.step(memory) == Fault::None);
    CHECK_EQ(0, write.esrEl1() >> 26);
    CHECK_EQ(0x104, write.elrEl1());
    CHECK_EQ(0x1400, write.pc());
    CHECK_EQ(kSctlrEl1FixedOneMask, write.sctlrEl1());
}

} // namespace

int main() {
    testAuthenticLinuxMmuOffValue();
    testCachelessCiAndProfileRes0Readback();
    testPendingMmuControlAndAtomicUnsupportedWrite();
    testGuestMmuEnableSameValueAndDisableTransitions();
    testWxNTransitionIsSynchronizedWhileMmuEnabled();
    testFixedRes1ReadbackAndLegacySnapshotUpgrade();
    testEl0CannotReadOrWriteSctlr();
    std::cout << "AArch64 SCTLR profile checks=" << checks
              << " failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
