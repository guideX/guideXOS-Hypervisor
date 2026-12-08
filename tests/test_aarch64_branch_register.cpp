#include "aarch64/AArch64Cpu.h"
#include "aarch64/AArch64ISAPlugin.h"
#include "aarch64/AArch64VirtualPlatform.h"
#include "aarch64/AArch64GICv3.h"
#include "aarch64/AArch64GenericTimer.h"
#include "aarch64/AArch64MMU.h"
#include "aarch64/AArch64PL011.h"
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
int checks = 0;
int failures = 0;

void check(bool value, const char* expression, unsigned line) {
    ++checks;
    if (!value) {
        ++failures;
        std::cerr << "AARCH64-22 BLR FAILED line " << line << ": "
                  << expression << '\n';
    }
}

void checkEq(uint64_t expected, uint64_t actual,
             const char* expression, unsigned line) {
    ++checks;
    if (expected != actual) {
        ++failures;
        std::cerr << "AARCH64-22 BLR FAILED line " << line << ": "
                  << expression << " expected=0x" << std::hex << expected
                  << " actual=0x" << actual << std::dec << '\n';
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)
#define CHECK_EQ(expected, actual) checkEq((expected), (actual), \
    #expected " == " #actual, __LINE__)

class FlatMemory final : public ia64::IMemory {
public:
    explicit FlatMemory(size_t size) : bytes_(size, 0) {}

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
        if (address > bytes_.size() ||
            size > bytes_.size() - static_cast<size_t>(address))
            throw std::out_of_range("BLR test memory access out of range");
    }

    std::vector<uint8_t> bytes_;
};

uint32_t encodeBlr(unsigned rn) {
    return 0xD63F0000u | (static_cast<uint32_t>(rn & 31u) << 5);
}

void put32(FlatMemory& memory, uint64_t address, uint32_t value) {
    const uint8_t bytes[4] = {
        static_cast<uint8_t>(value),
        static_cast<uint8_t>(value >> 8),
        static_cast<uint8_t>(value >> 16),
        static_cast<uint8_t>(value >> 24)};
    memory.Write(address, bytes, sizeof(bytes));
}

void put64(FlatMemory& memory, uint64_t address, uint64_t value) {
    uint8_t bytes[8] = {};
    for (unsigned index = 0; index < 8; ++index)
        bytes[index] = static_cast<uint8_t>(value >> (index * 8));
    memory.Write(address, bytes, sizeof(bytes));
}

void put32(ia64::Memory& memory, uint64_t address, uint32_t value) {
    const uint8_t bytes[4] = {
        static_cast<uint8_t>(value),
        static_cast<uint8_t>(value >> 8),
        static_cast<uint8_t>(value >> 16),
        static_cast<uint8_t>(value >> 24)};
    memory.Write(address, bytes, sizeof(bytes));
}

void put64(ia64::Memory& memory, uint64_t address, uint64_t value) {
    uint8_t bytes[8] = {};
    for (unsigned index = 0; index < 8; ++index)
        bytes[index] = static_cast<uint8_t>(value >> (index * 8));
    memory.Write(address, bytes, sizeof(bytes));
}

uint64_t makeTcr(uint8_t t0sz = 25, uint8_t t1sz = 25, uint8_t ips = 5) {
    return static_cast<uint64_t>(t0sz) |
           (static_cast<uint64_t>(t1sz) << 16) |
           (2ULL << 30) | (static_cast<uint64_t>(ips) << 32);
}

uint64_t pageDescriptor(uint64_t pa, uint8_t ap = 0, bool af = true,
                        bool uxn = false, bool pxn = false, uint8_t attr = 0) {
    return (pa & 0x0000FFFFFFFFF000ULL) | 3u |
           (static_cast<uint64_t>(attr & 7u) << 2) |
           (static_cast<uint64_t>(ap & 3u) << 6) | (3ULL << 8) |
           (af ? 1ULL << 10 : 0) | (uxn ? 1ULL << 54 : 0) |
           (pxn ? 1ULL << 53 : 0);
}

void map39(FlatMemory& memory, uint64_t root, uint64_t l2, uint64_t l3,
           uint64_t va, uint64_t pa, uint64_t descriptorFlags = 0,
           uint8_t ap = 0, uint8_t attr = 0) {
    put64(memory, root + (((va >> 30) & 0x1FFu) * 8), l2 | 3u);
    put64(memory, l2 + (((va >> 21) & 0x1FFu) * 8), l3 | 3u);
    put64(memory, l3 + (((va >> 12) & 0x1FFu) * 8),
          pageDescriptor(pa, ap, true, false, false, attr) | descriptorFlags);
}

void map39Physical(ia64::Memory& memory, uint64_t root, uint64_t l2,
                   uint64_t l3, uint64_t va, uint64_t pa,
                   uint64_t descriptorFlags = 0, uint8_t ap = 0,
                   uint8_t attr = 0) {
    put64(memory, root + (((va >> 30) & 0x1FFu) * 8), l2 | 3u);
    put64(memory, l2 + (((va >> 21) & 0x1FFu) * 8), l3 | 3u);
    put64(memory, l3 + (((va >> 12) & 0x1FFu) * 8),
          pageDescriptor(pa, ap, true, false, false, attr) | descriptorFlags);
}

void configureMmu(Cpu& cpu, uint64_t root, ExceptionLevel level = ExceptionLevel::EL1) {
    cpu.setPstate(level == ExceptionLevel::EL0 ? 0u : 0x5u);
    cpu.setSctlrEl1(1);
    cpu.setTcrEl1(makeTcr());
    cpu.setTtbr0El1(root);
    cpu.setMairEl1(0xFF);
    cpu.setVbarEl1(0x8000);
}

void testEncodingAndNeighborRejection() {
    constexpr std::array<unsigned, 7> registers = {0, 2, 16, 17, 29, 30, 31};
    for (const unsigned rn : registers) {
        const uint32_t word = encodeBlr(rn);
        const Decoded decoded = Cpu::decodeWord(word, 0x1D23128);
        CHECK(decoded.valid);
        CHECK(decoded.op == Op::Blr);
        CHECK_EQ(rn, decoded.rn);
        CHECK_EQ(word, decoded.word);
        const std::string expected = rn == 31 ? "blr xzr"
                                              : "blr x" + std::to_string(rn);
        CHECK(decoded.disassembly == expected);
    }
    CHECK_EQ(0xD63F0040u, encodeBlr(2));

    FlatMemory brMemory(0x1000);
    put32(brMemory, 0x100, 0xD61F0040u);
    Cpu brCpu(0x100, ExceptionLevel::EL1);
    brCpu.writeX(2, 0x500);
    brCpu.writeX(30, 0xCAFEBABE);
    CHECK(brCpu.step(brMemory) == Fault::None);
    CHECK_EQ(0x500, brCpu.pc());
    CHECK_EQ(0xCAFEBABE, brCpu.readX(30));

    const Decoded br = Cpu::decodeWord(0xD61F0040u, 0x1000);
    const Decoded ret = Cpu::decodeWord(0xD65F0040u, 0x1000);
    const Decoded bl = Cpu::decodeWord(0x94000000u, 0x1000);
    const Decoded eret = Cpu::decodeWord(0xD69F03E0u, 0x1000);
    const Decoded drps = Cpu::decodeWord(0xD6BF03E0u, 0x1000);
    CHECK(br.valid && br.op == Op::Br);
    CHECK(ret.valid && ret.op == Op::Ret);
    CHECK(bl.valid && bl.op == Op::Bl);
    CHECK(eret.valid && eret.op == Op::Eret);
    CHECK(!drps.valid || drps.op != Op::Blr);

    // Authenticated branches and single-bit changes to fixed fields must not
    // be accepted as ordinary BLR.
    const std::array<uint32_t, 10> neighbors = {
        0xD73F0843u, // BLRAA X2, X3
        0xD63F081Fu, // BLRAAZ X0
        0xD73F0C43u, // BLRAB X2, X3
        0xD63F0C1Fu, // BLRABZ X0
        0xD63F0400u, // reserved M bit
        0xD63F0800u, // reserved A bit
        0xD63F8000u, // changed fixed class bit
        0xD63F0041u, // nonzero low fixed bit
        0xD61F0000u, // BR X0
        0xD65F0000u  // RET X0
    };
    for (const uint32_t word : neighbors) {
        const Decoded decoded = Cpu::decodeWord(word, 0x1000);
        CHECK(!decoded.valid || decoded.op != Op::Blr);
    }

    AArch64ISAPlugin plugin(0x1000, ExceptionLevel::EL1);
    CHECK(plugin.hasFeature("BLR"));
    CHECK(plugin.hasFeature("BR"));
    CHECK(!plugin.hasFeature("BLRAA"));
}

void testLinkTargetStateAndOverlap() {
    constexpr std::array<unsigned, 6> registers = {0, 2, 16, 17, 29, 30};
    for (const unsigned rn : registers) {
        FlatMemory memory(0x4000);
        constexpr uint64_t pc = 0x100;
        const uint64_t target = 0x500 + static_cast<uint64_t>(rn) * 4;
        put32(memory, pc, encodeBlr(rn));

        Cpu cpu(pc, ExceptionLevel::EL1);
        cpu.setPstate(0xB00003C5u);
        cpu.setSpEl0(0x1111222233334444ULL);
        cpu.setSpEl1(0xAAAABBBBCCCCDDDDULL);
        for (unsigned index = 0; index < 31; ++index)
            cpu.writeX(index, 0x1000000000000000ULL + index);
        cpu.writeX(30, 0xDEADBEEFDEADBEEFULL);
        cpu.writeX(rn, target); // for rn==30 this is the original BLR X30 target
        std::array<uint64_t, 31> before{};
        for (unsigned index = 0; index < before.size(); ++index)
            before[index] = cpu.readX(index);
        const uint32_t pstate = cpu.pstate();
        const uint64_t sp0 = cpu.spEl0();
        const uint64_t sp1 = cpu.spEl1();
        const std::vector<uint8_t> ramBefore = memory.bytes();

        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(target, cpu.pc());
        CHECK_EQ(pc + 4, cpu.readX(30));
        CHECK_EQ(pstate, cpu.pstate());
        CHECK_EQ(sp0, cpu.spEl0());
        CHECK_EQ(sp1, cpu.spEl1());
        CHECK(memory.bytes() == ramBefore);
        for (unsigned index = 0; index < before.size(); ++index) {
            if (index != 30) CHECK_EQ(before[index], cpu.readX(index));
        }
    }

    // PC+4 is independently checked at low, nonzero, and page-edge addresses.
    constexpr std::array<uint64_t, 4> pcs = {0, 4, 0x8FC, 0xFFC};
    for (const uint64_t pc : pcs) {
        FlatMemory memory(0x3000);
        put32(memory, pc, encodeBlr(2));
        Cpu cpu(pc, ExceptionLevel::EL1);
        cpu.writeX(2, 0x1800);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(pc + 4, cpu.readX(30));
        CHECK_EQ(0x1800, cpu.pc());
    }

    // The architectural X target remains 64-bit; this direct decoded execution
    // proves that high address bits are retained without host dereferencing.
    FlatMemory unusedMemory(0x1000);
    constexpr uint64_t highPc = 0x0000000200000100ULL;
    constexpr uint64_t highTarget = 0x00000001ABCDEF00ULL;
    Cpu highAddressCpu(highPc, ExceptionLevel::EL1);
    highAddressCpu.writeX(2, highTarget);
    const Decoded highBlr = Cpu::decodeWord(encodeBlr(2), highPc);
    CHECK(highAddressCpu.executeDecoded(highBlr, unusedMemory) == Fault::None);
    CHECK_EQ(highTarget, highAddressCpu.pc());
    CHECK_EQ(highPc + 4, highAddressCpu.readX(30));

    // Rn=31 reads XZR, not SP; address zero then follows normal fetch behavior.
    FlatMemory zeroMemory(0x1000);
    put32(zeroMemory, 0, kNopEncoding);
    put32(zeroMemory, 0x100, encodeBlr(31));
    Cpu zeroCpu(0x100, ExceptionLevel::EL1);
    zeroCpu.setSpEl1(0x76543210);
    CHECK(zeroCpu.step(zeroMemory) == Fault::None);
    CHECK_EQ(0, zeroCpu.pc());
    CHECK_EQ(0x104, zeroCpu.readX(30));
    CHECK_EQ(0x76543210, zeroCpu.spEl1());
    CHECK(zeroCpu.step(zeroMemory) == Fault::None);
    CHECK_EQ(4, zeroCpu.pc());

    // BLR itself is legal in EL0 and does not change EL, PSTATE or SP banks.
    FlatMemory el0Memory(0x1000);
    put32(el0Memory, 0x100, encodeBlr(2));
    put32(el0Memory, 0x300, kNopEncoding);
    Cpu el0Cpu(0x100, ExceptionLevel::EL0);
    el0Cpu.setPstate(0x50000000u);
    el0Cpu.setSpEl0(0x12345678);
    el0Cpu.setSpEl1(0x87654321);
    el0Cpu.writeX(2, 0x300);
    const uint32_t el0Pstate = el0Cpu.pstate();
    CHECK(el0Cpu.step(el0Memory) == Fault::None);
    CHECK_EQ(0x300, el0Cpu.pc());
    CHECK_EQ(0x104, el0Cpu.readX(30));
    CHECK(el0Cpu.exceptionLevel() == ExceptionLevel::EL0);
    CHECK_EQ(el0Pstate, el0Cpu.pstate());
    CHECK_EQ(0x12345678, el0Cpu.spEl0());
    CHECK_EQ(0x87654321, el0Cpu.spEl1());
}

void testFetchFaultBoundariesAndStage1() {
    {
        FlatMemory memory(0x1000);
        put32(memory, 0x100, encodeBlr(2));
        Cpu cpu(0x100, ExceptionLevel::EL1);
        cpu.writeX(2, 0x202);
        CHECK(cpu.step(memory) == Fault::None); // branch itself succeeds
        CHECK_EQ(0x202, cpu.pc());
        CHECK(cpu.step(memory) == Fault::UnalignedPC); // alignment belongs to fetch
        CHECK_EQ(0x202, cpu.pc());
    }
    {
        FlatMemory memory(0x1000);
        put32(memory, 0x100, encodeBlr(2));
        Cpu cpu(0x100, ExceptionLevel::EL1);
        cpu.writeX(2, 0x3000);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x3000, cpu.pc());
        CHECK(cpu.step(memory) == Fault::InvalidFetch);
        CHECK_EQ(0x3000, cpu.pc());
    }

    constexpr uint64_t root = 0x1000;
    constexpr uint64_t l2 = 0x2000;
    constexpr uint64_t l3 = 0x3000;
    constexpr uint64_t executable = 1ULL << 54; // UXN, but executable at EL1

    // Valid Stage-1 target: the branch changes VA, and the next fetch translates it.
    {
        FlatMemory memory(0x20000);
        map39(memory, root, l2, l3, 0x1000, 0x4000, executable);
        map39(memory, root, l2, l3, 0x2000, 0x6000, executable);
        put32(memory, 0x4000, encodeBlr(2));
        put32(memory, 0x6000, kNopEncoding);
        Cpu cpu(0x1000, ExceptionLevel::EL1);
        configureMmu(cpu, root);
        cpu.writeX(2, 0x2000);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x2000, cpu.pc());
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x2004, cpu.pc());
        CHECK_EQ(0x1004, cpu.readX(30));
    }

    // A branch at the last word of one page targets the first word of the next.
    {
        FlatMemory memory(0x20000);
        map39(memory, root, l2, l3, 0x1000, 0x4000, executable);
        map39(memory, root, l2, l3, 0x2000, 0x6000, executable);
        put32(memory, 0x4FFC, encodeBlr(2));
        put32(memory, 0x6000, kNopEncoding);
        Cpu cpu(0x1FFC, ExceptionLevel::EL1);
        configureMmu(cpu, root);
        cpu.writeX(2, 0x2000);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x2000, cpu.pc());
        CHECK_EQ(0x2000, cpu.readX(30));
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x2004, cpu.pc());
    }

    const auto expectInstructionAbort = [&](uint64_t target,
                                             bool mapTarget,
                                             uint64_t targetFlags,
                                             uint8_t targetAttr) {
        FlatMemory memory(0x20000);
        map39(memory, root, l2, l3, 0x1000, 0x4000, executable);
        if (mapTarget)
            map39(memory, root, l2, l3, 0x3000, 0x8000,
                  targetFlags, 0, targetAttr);
        put32(memory, 0x4000, encodeBlr(2));
        put32(memory, 0x8000, kNopEncoding);
        Cpu cpu(0x1000, ExceptionLevel::EL1);
        configureMmu(cpu, root);
        CHECK_EQ(1, cpu.sctlrEl1() & 1u);
        const MMUResult expectedTranslation = AArch64MMU::translate(
            memory, target, 1, MMUAccess::Instruction, makeTcr(), root, 0,
            0xFF, false);
        CHECK(!expectedTranslation.success);
        cpu.writeX(2, target);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(target, cpu.pc());
        CHECK(cpu.step(memory) == Fault::None); // architectural instruction abort entry
        CHECK_EQ(target, cpu.elrEl1());
        CHECK_EQ(target, cpu.farEl1());
        CHECK_EQ(0x21, (cpu.esrEl1() >> 26) & 0x3F); // same-EL instruction abort
        CHECK_EQ(0x8200, cpu.pc()); // EL1h vector
        CHECK_EQ(0x1004, cpu.readX(30));
    };

    expectInstructionAbort(0x3000, false, 0, 0); // aligned unmapped target
    expectInstructionAbort(0x3000, true, 1ULL << 53, 0); // PXN target page
    expectInstructionAbort(0x0000008000000000ULL, false, 0, 0); // noncanonical VA

    // EL0 can branch to a translated user executable page without elevation.
    {
        FlatMemory memory(0x20000);
        map39(memory, root, l2, l3, 0x1000, 0x4000, 0, 1);
        map39(memory, root, l2, l3, 0x2000, 0x6000, 0, 1);
        put32(memory, 0x4000, encodeBlr(2));
        put32(memory, 0x6000, kNopEncoding);
        Cpu cpu(0x1000, ExceptionLevel::EL0);
        configureMmu(cpu, root, ExceptionLevel::EL0);
        cpu.writeX(2, 0x2000);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x2000, cpu.pc());
        CHECK(cpu.exceptionLevel() == ExceptionLevel::EL0);
        CHECK(cpu.step(memory) == Fault::None);
        CHECK_EQ(0x2004, cpu.pc());
        CHECK(cpu.exceptionLevel() == ExceptionLevel::EL0);
    }
}

void testDeviceMemoryTargetFetch() {
    constexpr uint64_t root = 0x1000;
    constexpr uint64_t l2 = 0x2000;
    constexpr uint64_t l3 = 0x3000;
    constexpr uint64_t executable = 1ULL << 54;
    AArch64VirtualPlatform platform;
    ia64::Memory& memory = platform.ram();
    map39Physical(memory, root, l2, l3, 0x1000, 0x4000, executable);
    map39Physical(memory, root, l2, l3, 0x3000, 0x09000000, 0, 0, 1);
    put32(memory, 0x4000, encodeBlr(2));

    Cpu& cpu = platform.cpu().cpu();
    cpu.setPc(0x1000);
    cpu.setPstate(0x5);
    cpu.setSctlrEl1(1);
    cpu.setTcrEl1(makeTcr());
    cpu.setTtbr0El1(root);
    cpu.setMairEl1(0xFF); // AttrIdx 1 is Device with this MAIR value.
    cpu.setVbarEl1(0x8000);
    cpu.writeX(2, 0x3000);

    CHECK(cpu.step(platform.physicalBus()) == Fault::None);
    CHECK_EQ(0x3000, cpu.pc());
    CHECK_EQ(0x1004, cpu.readX(30));
    // The bus permits this device read and returns the UART register value;
    // the resulting word is then rejected by the ordinary A64 decoder.
    const Fault targetFetch = cpu.step(platform.physicalBus());
    CHECK(targetFetch == Fault::UnallocatedEncoding);
    CHECK(!cpu.lastError().empty());
    CHECK_EQ(0x3000, cpu.pc());
    CHECK_EQ(0x1004, cpu.readX(30));
    CHECK(cpu.exceptionLevel() == ExceptionLevel::EL1);
    CHECK_EQ(0, cpu.esrEl1());
    CHECK_EQ(0, cpu.farEl1());
}

std::vector<uint8_t> makeGuestImage() {
    const std::array<uint32_t, 10> words = {
        0xD2800500u, // movz x0, #40
        0xD2800041u, // movz x1, #2
        0xD2820402u, // movz x2, #0x1020
        encodeBlr(2), // blr x2; returns to 0x1010
        0xD28000E3u, // movz x3, #7
        0x14000000u, // b . (stable caller boundary)
        0xD503201Fu, 0xD503201Fu, // padding to 0x1020
        0x91000800u, // add x0, x0, #2
        0xD65F03C0u  // ret x30
    };
    std::vector<uint8_t> image(words.size() * 4);
    for (size_t index = 0; index < words.size(); ++index) {
        const uint32_t word = words[index];
        image[index * 4] = static_cast<uint8_t>(word);
        image[index * 4 + 1] = static_cast<uint8_t>(word >> 8);
        image[index * 4 + 2] = static_cast<uint8_t>(word >> 16);
        image[index * 4 + 3] = static_cast<uint8_t>(word >> 24);
    }
    return image;
}

bool stepPlatform(AArch64VirtualPlatform& platform, uint64_t expectedPc) {
    const Fault fault = platform.cpu().cpu().step(platform.physicalBus());
    CHECK(fault == Fault::None);
    CHECK_EQ(expectedPc, platform.cpu().cpu().pc());
    return fault == Fault::None;
}

void testGuestCallReturnTimerAndSnapshot() {
    AArch64PlatformConfig config;
    config.guestImageBase = 0x1000;
    config.guestImageCapacity = 0x1000;
    config.guestEntry = 0x1000;
    const std::vector<uint8_t> image = makeGuestImage();

    AArch64VirtualPlatform source(config);
    AArch64VirtualPlatform restored(config);
    std::string error;
    CHECK(source.loadRawGuestImage(image, 0x1000, &error));
    CHECK(restored.loadRawGuestImage(image, 0x1000, &error));

    for (AArch64VirtualPlatform* platform : {&source, &restored}) {
        Cpu& cpu = platform->cpu().cpu();
        cpu.setPstate(0xA00003C5u);
        cpu.setSpEl0(0x100000);
        cpu.setSpEl1(0x200000);
    }

    CHECK(stepPlatform(source, 0x1004));
    CHECK(stepPlatform(source, 0x1008));
    CHECK(stepPlatform(source, 0x100C));
    CHECK_EQ(3, source.timer().counter());

    const std::vector<uint8_t> cpuRecord = source.cpu().serialize_state();
    CHECK_EQ(400, cpuRecord.size());
    const uint32_t version = static_cast<uint32_t>(cpuRecord[4]) |
        (static_cast<uint32_t>(cpuRecord[5]) << 8) |
        (static_cast<uint32_t>(cpuRecord[6]) << 16) |
        (static_cast<uint32_t>(cpuRecord[7]) << 24);
    CHECK_EQ(3, version);
    CHECK_EQ(0x100C, source.cpu().cpu().pc());

    std::vector<uint8_t> snapshot;
    CHECK(source.captureSnapshot(snapshot, &error));
    CHECK(!snapshot.empty());
    CHECK(restored.restoreSnapshot(snapshot, &error));
    CHECK(source.cpu().serialize_state() == restored.cpu().serialize_state());
    CHECK_EQ(3, restored.timer().counter());

    Cpu& caller = source.cpu().cpu();
    const uint32_t flagsBeforeBlr = caller.pstate();
    const uint64_t sp0BeforeBlr = caller.spEl0();
    const uint64_t sp1BeforeBlr = caller.spEl1();
    const uint64_t timerBeforeBlr = source.timer().counter();
    uint8_t codeBefore[40] = {};
    source.ram().Read(0x1000, codeBefore, sizeof(codeBefore));
    CHECK(stepPlatform(source, 0x1020)); // BLR X2
    CHECK_EQ(0x1010, caller.readX(30));
    CHECK_EQ(0x1020, caller.readX(2));
    CHECK_EQ(flagsBeforeBlr, caller.pstate());
    CHECK_EQ(sp0BeforeBlr, caller.spEl0());
    CHECK_EQ(sp1BeforeBlr, caller.spEl1());
    CHECK_EQ(timerBeforeBlr + 1, source.timer().counter());
    uint8_t codeAfter[40] = {};
    source.ram().Read(0x1000, codeAfter, sizeof(codeAfter));
    CHECK(std::memcmp(codeBefore, codeAfter, sizeof(codeBefore)) == 0);

    CHECK(stepPlatform(source, 0x1024)); // callee ADD
    CHECK_EQ(42, caller.readX(0));
    CHECK(stepPlatform(source, 0x1010)); // RET X30
    CHECK(stepPlatform(source, 0x1014)); // caller resumes and sets X3
    CHECK(stepPlatform(source, 0x1014)); // B . holds a stable boundary

    for (const uint64_t expectedPc : {0x1020ULL, 0x1024ULL, 0x1010ULL,
                                      0x1014ULL, 0x1014ULL})
        CHECK(stepPlatform(restored, expectedPc));

    CHECK_EQ(8, source.timer().counter());
    CHECK_EQ(8, restored.timer().counter());
    CHECK_EQ(42, source.cpu().cpu().readX(0));
    CHECK_EQ(7, source.cpu().cpu().readX(3));
    CHECK_EQ(0x1010, source.cpu().cpu().readX(30));
    CHECK(source.cpu().serialize_state() == restored.cpu().serialize_state());
    CHECK(std::equal(source.ram().GetRawData(),
                     source.ram().GetRawData() + source.ram().GetTotalSize(),
                     restored.ram().GetRawData()));
    CHECK(!source.gic().irqOutputAsserted());
    CHECK(!restored.gic().irqOutputAsserted());
    CHECK(source.uart().outputBytes().empty());
    CHECK(restored.uart().outputBytes().empty());
}

} // namespace

int main() {
    try {
        testEncodingAndNeighborRejection();
        testLinkTargetStateAndOverlap();
        testFetchFaultBoundariesAndStage1();
        testDeviceMemoryTargetFetch();
        testGuestCallReturnTimerAndSnapshot();
    } catch (const std::exception& exception) {
        ++failures;
        std::cerr << "AARCH64-22 BLR exception: " << exception.what() << '\n';
    }
    std::cout << "AARCH64-22 BLR checks=" << checks
              << " failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
