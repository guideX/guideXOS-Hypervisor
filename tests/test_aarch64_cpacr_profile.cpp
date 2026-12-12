#include "aarch64/AArch64Cpu.h"
#include "aarch64/AArch64ExecutionSnapshot.h"
#include "aarch64/AArch64ISAPlugin.h"
#include "IMemory.h"
#include "memory.h"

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
        std::cerr << "AARCH64-24 CPACR FAILED line " << line << ": "
                  << expression << '\n';
    }
}

void checkEq(uint64_t expected, uint64_t actual, const char* expression,
             unsigned line) {
    ++checks;
    if (expected != actual) {
        ++failures;
        std::cerr << "AARCH64-24 CPACR FAILED line " << line << ": "
                  << expression << " expected=0x" << std::hex << expected
                  << " actual=0x" << actual << std::dec << '\n';
    }
}

#define CHECK(value) check((value), #value, __LINE__)
#define CHECK_EQ(expected, actual) checkEq((expected), (actual), #expected " == " #actual, __LINE__)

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
            throw std::out_of_range("CPACR FlatMemory range");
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

uint32_t encodeSys(bool read, uint8_t op0, uint8_t op1, uint8_t crn,
                   uint8_t crm, uint8_t op2, uint8_t rt) {
    return (read ? 0xD5200000u : 0xD5000000u) |
           (static_cast<uint32_t>(op0) << 19) |
           (static_cast<uint32_t>(op1) << 16) |
           (static_cast<uint32_t>(crn) << 12) |
           (static_cast<uint32_t>(crm) << 8) |
           (static_cast<uint32_t>(op2) << 5) | rt;
}

constexpr uint32_t kMrsX1Cpacr = 0xD5381041u;
constexpr uint32_t kMrsX4Cpacr = 0xD5381044u;
constexpr uint32_t kMrsXzrCpacr = 0xD538105Fu;
constexpr uint32_t kMsrX0Cpacr = 0xD5181040u;
constexpr uint32_t kLinuxMsrXzrCpacr = 0xD518105Fu;
constexpr uint32_t kMrsX1Sctlr = 0xD5381001u;
constexpr uint32_t kMsrX0Sctlr = 0xD5181000u;
constexpr uint32_t kIsb = 0xD5033FDFu;

void testEncodingAndLinuxXzrInstruction() {
    const Decoded linuxWrite = Cpu::decodeWord(kLinuxMsrXzrCpacr, 0x1D23934);
    CHECK(linuxWrite.valid);
    CHECK(linuxWrite.op == Op::Msr);
    CHECK_EQ(31, linuxWrite.rd);
    CHECK_EQ(3, linuxWrite.sysOp0);
    CHECK_EQ(0, linuxWrite.sysOp1);
    CHECK_EQ(1, linuxWrite.sysCrn);
    CHECK_EQ(0, linuxWrite.sysCrm);
    CHECK_EQ(2, linuxWrite.sysOp2);
    CHECK(linuxWrite.disassembly == "msr cpacr_el1, xzr");
    CHECK_EQ(0xD518105Fu, encodeSys(false, 3, 0, 1, 0, 2, 31));

    const Decoded read = Cpu::decodeWord(kMrsX1Cpacr, 0);
    CHECK(read.valid && read.op == Op::Mrs);
    CHECK_EQ(1, read.rd);
    CHECK(read.disassembly == "mrs x1, cpacr_el1");
    CHECK_EQ(0xD5381041u, encodeSys(true, 3, 0, 1, 0, 2, 1));

    FlatMemory memory(0x2000);
    put32(memory, 0x0FC, kMrsX4Cpacr); // inspect reset/readback before Linux's write
    put32(memory, 0x100, kLinuxMsrXzrCpacr);
    put32(memory, 0x104, kMrsX1Cpacr);
    put32(memory, 0x108, kMrsXzrCpacr);
    put32(memory, 0x10C, kIsb);
    put32(memory, 0x110, 0x91000484u); // ADD X4, X4, #1 after synchronization

    Cpu cpu(0x0FC, ExceptionLevel::EL1);
    cpu.writeX(0, UINT64_C(0xABCDEF0123456789));
    cpu.writeX(1, UINT64_C(0x1122334455667788));
    cpu.writeX(2, UINT64_C(0x8877665544332211));
    cpu.writeX(3, UINT64_C(0x5A5AA5A5C3C33C3C));
    cpu.writeX(4, UINT64_C(0xFFFFFFFFFFFFFFFF));
    cpu.setSpEl1(UINT64_C(0x1800));
    cpu.setNzcv(true, false, true, false);
    const uint32_t flags = cpu.pstate() & 0xF0000000u;
    const uint64_t sp = cpu.spEl1();
    const uint64_t sctlr = cpu.sctlrEl1();

    CHECK_EQ(0, cpu.cpacrEl1());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0, cpu.readX(4));
    CHECK_EQ(0x100, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // authentic Linux MSR XZR at 0x100
    CHECK_EQ(0x104, cpu.pc());
    CHECK_EQ(0, cpu.cpacrEl1());
    CHECK_EQ(0, cpu.esrEl1());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0, cpu.readX(1));
    CHECK_EQ(0x108, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0x10C, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // ISB after CPACR write
    CHECK_EQ(0x110, cpu.pc());
    CHECK(cpu.step(memory) == Fault::None); // ordinary integer work continues
    CHECK_EQ(1, cpu.readX(4));
    CHECK_EQ(0x114, cpu.pc());
    CHECK_EQ(UINT64_C(0xABCDEF0123456789), cpu.readX(0));
    CHECK_EQ(UINT64_C(0x8877665544332211), cpu.readX(2));
    CHECK_EQ(UINT64_C(0x5A5AA5A5C3C33C3C), cpu.readX(3));
    CHECK_EQ(sp, cpu.spEl1());
    CHECK_EQ(flags, cpu.pstate() & 0xF0000000u);
    CHECK_EQ(sctlr, cpu.sctlrEl1());
    CHECK_EQ(0, cpu.tcrEl1());
    CHECK_EQ(0, cpu.ttbr0El1());
    CHECK_EQ(0, cpu.ttbr1El1());
    CHECK_EQ(0, cpu.mairEl1());
}

void testFeatureAbsentRes0ReadbackAndIgnoredWrites() {
    CHECK_EQ(UINT64_MAX, kCpacrEl1ProfileRes0Mask);

    constexpr uint64_t e0poe = UINT64_C(1) << 29;
    constexpr uint64_t tta = UINT64_C(1) << 28;
    constexpr uint64_t smen = UINT64_C(3) << 24;
    constexpr uint64_t fpen = UINT64_C(3) << 20;
    constexpr uint64_t zen = UINT64_C(3) << 16;
    const uint64_t attemptedValues[] = {
        UINT64_MAX, e0poe, tta, smen, fpen, zen,
        e0poe | tta | smen | fpen | zen,
        UINT64_C(0x5555555555555555), 0,
    };

    FlatMemory memory(0x1000);
    put32(memory, 0, kMsrX0Cpacr);
    put32(memory, 4, kMrsX1Cpacr);
    Cpu cpu(0, ExceptionLevel::EL1);
    for (uint64_t value : attemptedValues) {
        cpu.writeX(0, value);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(value, cpu.readX(0));
        CHECK_EQ(4, cpu.pc());
        CHECK_EQ(0, cpu.cpacrEl1());
        CHECK_EQ(0, cpu.esrEl1());
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0, cpu.readX(1));
        CHECK_EQ(8, cpu.pc());
        cpu.setPc(0);
    }

    // A following context synchronization does not reveal hidden mutable
    // permission state: all CPACR fields remain architecturally RES0.
    put32(memory, 0, kMsrX0Cpacr);
    put32(memory, 4, kIsb);
    put32(memory, 8, kMrsX1Cpacr);
    cpu.reset(0, ExceptionLevel::EL1);
    cpu.writeX(0, UINT64_MAX);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(0, cpu.readX(1));
    CHECK_EQ(12, cpu.pc());
}

void testEl0AccessIsUndefinedForReadAndWrite() {
    FlatMemory memory(0x2000);
    put32(memory, 0x100, kMrsX1Cpacr);
    put32(memory, 0x104, kMsrX0Cpacr);

    Cpu read(0x100, ExceptionLevel::EL0);
    read.setVbarEl1(0x1000);
    read.writeX(1, UINT64_C(0x1122334455667788));
    read.setNzcv(true, false, true, false);
    const uint32_t readFlags = read.pstate() & 0xF0000000u;
    CHECK(read.step(memory) == Fault::None);
    CHECK_EQ(0x100, read.elrEl1());
    CHECK_EQ(0x1400, read.pc());
    CHECK_EQ(0, read.esrEl1() >> 26); // UNDEFINED has EC=0.
    CHECK(read.exceptionLevel() == ExceptionLevel::EL1);
    CHECK_EQ(UINT64_C(0x1122334455667788), read.readX(1));
    CHECK_EQ(readFlags, read.pstate() & 0xF0000000u);

    Cpu write(0x104, ExceptionLevel::EL0);
    write.setVbarEl1(0x1000);
    write.writeX(0, UINT64_MAX);
    CHECK(write.step(memory) == Fault::None);
    CHECK_EQ(0x104, write.elrEl1());
    CHECK_EQ(0x1400, write.pc());
    CHECK_EQ(0, write.esrEl1() >> 26);
    CHECK_EQ(0, write.cpacrEl1());
    CHECK_EQ(UINT64_MAX, write.readX(0));
}

void testNeighboringRegisterAndUnsupportedEncoding() {
    FlatMemory memory(0x1000);
    put32(memory, 0, kMsrX0Sctlr);
    put32(memory, 4, kMrsX1Sctlr);
    put32(memory, 8, encodeSys(true, 3, 0, 1, 0, 3, 1)); // wrong op2

    Cpu cpu(0, ExceptionLevel::EL1);
    cpu.writeX(0, 0);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK(cpu.step(memory) == Fault::None);
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.readX(1));
    CHECK_EQ(8, cpu.pc());

    cpu.setVbarEl1(0x800);
    CHECK(cpu.step(memory) == Fault::UnsupportedFeature);
    CHECK_EQ(8, cpu.pc());
    CHECK_EQ(kSctlrEl1FixedOneMask, cpu.sctlrEl1());
}

void testSnapshotCompatibilityForFixedProfileRegister() {
    FlatMemory memory(0x1000);
    put32(memory, 0x00, kMrsX4Cpacr);
    put32(memory, 0x04, kLinuxMsrXzrCpacr);
    put32(memory, 0x08, kMrsX1Cpacr);
    put32(memory, 0x0C, kMrsXzrCpacr);
    put32(memory, 0x10, kIsb);
    put32(memory, 0x14, 0x91000484u); // ADD X4, X4, #1
    Cpu original(0, ExceptionLevel::EL1);
    original.writeX(4, UINT64_MAX);
    original.setSpEl1(0x800);
    original.setNzcv(true, false, true, false);
    CHECK(original.step(memory) == Fault::None);
    CHECK(original.step(memory) == Fault::None);
    CHECK_EQ(0, original.cpacrEl1());

    // Snapshot the same guest program after its authentic XZR write. The
    // continuation includes readback, ISB, and ordinary integer execution.
    const std::vector<uint8_t> originalRam(
        memory.GetRawData(), memory.GetRawData() + memory.GetTotalSize());
    AArch64State captured(original);
    std::vector<uint8_t> bytes(kSerializedStateSize);
    captured.serialize(bytes.data());
    CHECK_EQ(400, bytes.size());
    CHECK_EQ(kStateVersion, static_cast<uint32_t>(bytes[4]));

    const uint32_t flags = original.pstate() & 0xF0000000u;
    while (original.pc() < 0x18) CHECK(original.step(memory) == Fault::None);
    CHECK_EQ(0x18, original.pc());
    CHECK_EQ(1, original.readX(4));
    CHECK_EQ(0, original.cpacrEl1());
    CHECK_EQ(flags, original.pstate() & 0xF0000000u);

    AArch64State restored;
    restored.deserialize(bytes.data());
    Cpu resumed;
    restored.applyTo(resumed);
    CHECK_EQ(0x08, resumed.pc());
    CHECK_EQ(original.sctlrEl1(), resumed.sctlrEl1());
    CHECK_EQ(0, resumed.cpacrEl1());
    while (resumed.pc() < 0x18) CHECK(resumed.step(memory) == Fault::None);
    CHECK_EQ(original.pc(), resumed.pc());
    for (unsigned reg = 0; reg < 31; ++reg)
        CHECK_EQ(original.readX(reg), resumed.readX(reg));
    CHECK_EQ(original.pstate(), resumed.pstate());
    CHECK_EQ(original.spEl1(), resumed.spEl1());
    CHECK_EQ(original.esrEl1(), resumed.esrEl1());
    CHECK_EQ(original.elrEl1(), resumed.elrEl1());
    CHECK_EQ(original.farEl1(), resumed.farEl1());
    CHECK_EQ(original.sctlrEl1(), resumed.sctlrEl1());
    CHECK_EQ(original.tcrEl1(), resumed.tcrEl1());
    CHECK_EQ(original.ttbr0El1(), resumed.ttbr0El1());
    CHECK_EQ(original.ttbr1El1(), resumed.ttbr1El1());
    CHECK_EQ(original.mairEl1(), resumed.mairEl1());
    CHECK_EQ(0, resumed.cpacrEl1());
    CHECK(std::memcmp(memory.GetRawData(), originalRam.data(),
                      memory.GetTotalSize()) == 0);
    std::cout << "Integrated CPACR guest snapshot replay: setup retired=2, "
                 "continuation retired=4, final_pc=0x18, CPACR=0, "
                 "CPU state identical, RAM unchanged\n";
}

const char* faultText(Fault fault) {
    switch (fault) {
    case Fault::None: return "None";
    case Fault::UnalignedPC: return "UnalignedPC";
    case Fault::InvalidFetch: return "InvalidFetch";
    case Fault::UnallocatedEncoding: return "UnallocatedEncoding";
    case Fault::UnsupportedFeature: return "UnsupportedFeature";
    case Fault::MemoryFault: return "MemoryFault";
    case Fault::TranslationFault: return "TranslationFault";
    case Fault::SnapshotBoundary: return "SnapshotBoundary";
    }
    return "unknown";
}

void testAbsentFeatureInstructionsNeverExecute() {
    struct FeatureInstruction {
        uint32_t word;
        const char* mnemonic;
    };
    // Independent encodings assembled with LLVM's AArch64 target and checked
    // by llvm-objdump with +sve,+sme enabled. They are valid instructions for
    // CPUs implementing the named optional features.
    constexpr FeatureInstruction cases[] = {
        {0x1E622820u, "fadd d0, d1, d2 (FP)"},
        {0x4E228420u, "add v0.16b, v1.16b, v2.16b (Advanced SIMD)"},
        {0x2518E3E0u, "ptrue p0.b (SVE)"},
        {0xC00800FFu, "zero {za} (SME)"},
    };

    for (const FeatureInstruction& item : cases) {
        FlatMemory memory(0x1000);
        put32(memory, 0, item.word);
        Cpu cpu(0, ExceptionLevel::EL1);
        cpu.writeX(0, UINT64_C(0x0123456789ABCDEF));
        cpu.writeX(1, UINT64_C(0xFEDCBA9876543210));
        cpu.setNzcv(true, false, true, false);
        const uint64_t x0 = cpu.readX(0);
        const uint64_t x1 = cpu.readX(1);
        const uint32_t flags = cpu.pstate() & 0xF0000000u;
        const Fault result = cpu.step(memory);

        CHECK(result == Fault::UnsupportedFeature ||
              result == Fault::UnallocatedEncoding);
        CHECK_EQ(0, cpu.pc()); // unsupported feature never retires
        CHECK_EQ(x0, cpu.readX(0));
        CHECK_EQ(x1, cpu.readX(1));
        CHECK_EQ(flags, cpu.pstate() & 0xF0000000u);
        CHECK_EQ(0, cpu.cpacrEl1());
        std::cout << "Absent feature instruction word=0x" << std::hex
                  << item.word << std::dec << " (" << item.mnemonic
                  << "): host Fault::" << faultText(result)
                  << ", no retirement, no architectural feature trap modeled\n";
    }
}

} // namespace

int main() {
    testEncodingAndLinuxXzrInstruction();
    testFeatureAbsentRes0ReadbackAndIgnoredWrites();
    testEl0AccessIsUndefinedForReadAndWrite();
    testNeighboringRegisterAndUnsupportedEncoding();
    testSnapshotCompatibilityForFixedProfileRegister();
    testAbsentFeatureInstructionsNeverExecute();
    std::cout << "AArch64 CPACR profile checks=" << checks
              << " failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
