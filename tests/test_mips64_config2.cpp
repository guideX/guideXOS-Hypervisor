// MIPS64-36 CP0 Config2 encoded-instruction qualification.

#include "Mips64FullSnapshot.h"
#include "Mips64ISAPlugin.h"
#include "Mips64MaltaBootstrap.h"
#include "VirtualMachine.h"
#include "memory.h"
#include "mips64/Mips64Cpu.h"
#include "mips64_extended_test_support.h"
#include "mips64_mmu_setup.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

int runMips64Config2Authentic(const char* imagePath, const char* tracePath);

using namespace ia64;
using namespace mips64;

namespace {

unsigned gPass = 0;
unsigned gFail = 0;

#define CHECK(expr) do { \
    if (expr) ++gPass; \
    else { ++gFail; std::cout << "FAIL " << __func__ << ":" << __LINE__ \
                              << " " #expr "\n"; } \
} while (0)

constexpr uint32_t kConfig2Mfc0 = 0x40028002U;
constexpr uint32_t kConfig2Mfc0Zero = 0x40008002U;
constexpr uint32_t kConfig2Dmfc0 = 0x40228002U;
constexpr uint32_t kConfig2Mtc0 = 0x40888002U;
constexpr uint32_t kConfig2Dmtc0 = 0x40A88002U;
constexpr uint32_t kExpectedConfig0Big = 0x8000C483U;
constexpr uint32_t kExpectedConfig0Little = 0x80004483U;
constexpr uint32_t kExpectedConfig1 = 0x9E000000U;
constexpr uint32_t kExpectedConfig2 = 0x00000000U;
constexpr uint64_t kCodePa = 0x1000ULL;
constexpr uint64_t kCodeVa = kCKSeg0Base | kCodePa;
constexpr uint64_t kRamBytes = 2ULL * 1024ULL * 1024ULL;

uint32_t encCp0(uint8_t rs, uint8_t rt, uint8_t rd, uint8_t sel) {
    return (0x10U << 26) | (uint32_t(rs) << 21) |
           (uint32_t(rt) << 16) | (uint32_t(rd) << 11) | sel;
}

uint32_t encI(uint8_t op, uint8_t rs, uint8_t rt, uint16_t imm) {
    return (uint32_t(op) << 26) | (uint32_t(rs) << 21) |
           (uint32_t(rt) << 16) | imm;
}

void writeWord(IMemory& memory, uint64_t address, uint32_t word,
               Mips64Endianness endian) {
    uint8_t bytes[4]{};
    for (unsigned i = 0; i < 4; ++i)
        bytes[endian == Mips64Endianness::Little ? i : 3U - i] =
            static_cast<uint8_t>(word >> (i * 8));
    memory.Write(address, bytes, sizeof(bytes));
}

void writeProgram(IMemory& memory, const std::vector<uint32_t>& words,
                  Mips64Endianness endian, uint64_t pa = kCodePa) {
    for (size_t i = 0; i < words.size(); ++i)
        writeWord(memory, pa + i * 4, words[i], endian);
}

uint32_t readWord(const IMemory& memory, uint64_t address,
                  Mips64Endianness endian) {
    uint8_t bytes[4]{};
    memory.Read(address, bytes, sizeof(bytes));
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value |= uint32_t(bytes[endian == Mips64Endianness::Little ? i : 3U - i])
                 << (i * 8);
    return value;
}

bool sameReservation(const Mips64ReservationState& a,
                     const Mips64ReservationState& b) {
    return a.valid == b.valid && a.size == b.size &&
        a.cacheAttribute == b.cacheAttribute &&
        a.virtualAddress == b.virtualAddress &&
        a.physicalAddress == b.physicalAddress && a.backingId == b.backingId &&
        a.granuleOffset == b.granuleOffset && a.generation == b.generation;
}

bool sameTlb(const Mips64Cpu& cpu,
             const std::array<Mips64TlbEntry, kTlbEntries>& expected) {
    for (unsigned i = 0; i < kTlbEntries; ++i) {
        Mips64TlbEntry actual{};
        if (!cpu.tlbEntry(i, actual)) return false;
        const auto& before = expected[i];
        if (actual.vpn2 != before.vpn2 || actual.pfn0 != before.pfn0 ||
            actual.pfn1 != before.pfn1 || actual.mask != before.mask ||
            actual.asid != before.asid || actual.c0 != before.c0 ||
            actual.c1 != before.c1 || actual.v0 != before.v0 ||
            actual.d0 != before.d0 || actual.v1 != before.v1 ||
            actual.d1 != before.d1 || actual.g != before.g ||
            actual.badMask != before.badMask) return false;
    }
    return true;
}

bool samePhysicalMemory(const PhysicalAddressMapSnapshot& a,
                        const PhysicalAddressMapSnapshot& b) {
    if (a.payloadBytes != b.payloadBytes ||
        a.reservationTrackingVersion != b.reservationTrackingVersion ||
        a.nextReservationGeneration != b.nextReservationGeneration ||
        a.reservationGenerations != b.reservationGenerations ||
        a.regions.size() != b.regions.size()) return false;
    for (size_t i = 0; i < a.regions.size(); ++i) {
        const auto& x = a.regions[i];
        const auto& y = b.regions[i];
        if (x.info.base != y.info.base || x.info.size != y.info.size ||
            x.info.type != y.info.type || x.info.readable != y.info.readable ||
            x.info.writable != y.info.writable || x.info.accessWidths != y.info.accessWidths ||
            x.backendKind != y.backendKind || x.backingId != y.backingId ||
            x.sparseCapacity != y.sparseCapacity ||
            x.denseBytes != y.denseBytes || x.sparseBytes != y.sparseBytes)
            return false;
    }
    return true;
}

bool sameFullSnapshot(const Mips64FullVmSnapshot& a,
                      const Mips64FullVmSnapshot& b) {
    // Console generation is a host-side invalidation epoch that deliberately
    // increments on restore; each snapshot's integrity is validated above.
    return a.ValidateIntegrity() && b.ValidateIntegrity() &&
        a.magic == b.magic && a.formatVersion == b.formatVersion &&
        a.isaIdentity == b.isaIdentity &&
        a.boardProfileIdentity == b.boardProfileIdentity &&
        a.cpuCount == b.cpuCount && a.endianness == b.endianness &&
        a.byteOrderTag == b.byteOrderTag &&
        a.ramSize == b.ramSize && a.romBase == b.romBase &&
        a.romSize == b.romSize && a.romContentHash == b.romContentHash &&
        a.flashMirrorMapped == b.flashMirrorMapped &&
        a.configuredSwitches == b.configuredSwitches &&
        a.configuredJumpers == b.configuredJumpers &&
        a.builtInDemoRom == b.builtInDemoRom && a.mmuEnabled == b.mmuEnabled &&
        a.cpuComponentVersion == b.cpuComponentVersion &&
        a.memoryComponentVersion == b.memoryComponentVersion &&
        a.fpgaComponentVersion == b.fpgaComponentVersion &&
        a.uartComponentVersion == b.uartComponentVersion &&
        a.irqRoutingComponentVersion == b.irqRoutingComponentVersion &&
        a.consoleComponentVersion == b.consoleComponentVersion &&
        a.schedulerComponentVersion == b.schedulerComponentVersion &&
        a.vmComponentVersion == b.vmComponentVersion &&
        a.cpuComponentLength == b.cpuComponentLength &&
        a.memoryComponentLength == b.memoryComponentLength &&
        a.deviceComponentLength == b.deviceComponentLength &&
        a.vmComponentLength == b.vmComponentLength && a.totalSize == b.totalSize &&
        a.totalVirtualCycles == b.totalVirtualCycles &&
        a.cpuComponentLength == b.cpuComponentLength &&
        a.cpus.size() == b.cpus.size() && !a.cpus.empty() &&
        std::equal(a.cpus.begin(), a.cpus.end(), b.cpus.begin(),
            [](const auto& x, const auto& y) {
                return x.cpuId == y.cpuId && x.architecturalState == y.architecturalState &&
                    x.executionState == y.executionState && x.cyclesExecuted == y.cyclesExecuted &&
                    x.instructionsExecuted == y.instructionsExecuted && x.idleCycles == y.idleCycles &&
                    x.enabled == y.enabled && x.lastActivationTime == y.lastActivationTime;
            }) &&
        samePhysicalMemory(a.physicalMemory, b.physicalMemory) &&
        a.fpga.version == b.fpga.version && a.fpga.endianness == b.fpga.endianness &&
        a.fpga.switches == b.fpga.switches && a.fpga.jumpers == b.fpga.jumpers &&
        a.fpga.ledBar == b.fpga.ledBar && a.fpga.asciiDisplay == b.fpga.asciiDisplay &&
        a.fpga.breakReset == b.fpga.breakReset && a.fpga.resetPending == b.fpga.resetPending &&
        a.fpga.resetRequestCount == b.fpga.resetRequestCount &&
        a.uart.version == b.uart.version && a.uart.ier == b.uart.ier &&
        a.uart.fcrLastWrite == b.uart.fcrLastWrite && a.uart.lcr == b.uart.lcr &&
        a.uart.mcr == b.uart.mcr && a.uart.scratch == b.uart.scratch &&
        a.uart.divisorLatchLow == b.uart.divisorLatchLow &&
        a.uart.divisorLatchHigh == b.uart.divisorLatchHigh && a.uart.dlab == b.uart.dlab &&
        a.uart.transmitterReady == b.uart.transmitterReady &&
        a.uart.transmitCount == b.uart.transmitCount &&
        a.uart.fifoEnabled == b.uart.fifoEnabled &&
        a.uart.receiveTriggerLevel == b.uart.receiveTriggerLevel &&
        a.uart.receiveOverrun == b.uart.receiveOverrun &&
        a.uart.receiveFifo == b.uart.receiveFifo &&
        a.uart.pendingHostInput == b.uart.pendingHostInput &&
        a.uart.virtualTimeCycle == b.uart.virtualTimeCycle &&
        a.uart.receiveTimeoutDeadlineCycle == b.uart.receiveTimeoutDeadlineCycle &&
        a.uart.receiveTimeoutArmed == b.uart.receiveTimeoutArmed &&
        a.uart.receiveTimeoutPending == b.uart.receiveTimeoutPending &&
        a.uartInterruptTargetCpu == b.uartInterruptTargetCpu &&
        a.uartHardwareInterruptLine == b.uartHardwareInterruptLine &&
        a.uartCauseIp == b.uartCauseIp &&
        a.routedUartInterruptLevel == b.routedUartInterruptLevel &&
        a.console.capacityBytes == b.console.capacityBytes &&
        a.console.bytes == b.console.bytes &&
        a.console.sequence == b.console.sequence &&
        a.pendingDeferredBoardReset == b.pendingDeferredBoardReset &&
        a.vmStateValue == b.vmStateValue && a.activeCpuIndex == b.activeCpuIndex &&
        a.scheduler.lastCPUIndex == b.scheduler.lastCPUIndex &&
        a.scheduler.numCPUs == b.scheduler.numCPUs &&
        a.scheduler.quantumSize == b.scheduler.quantumSize &&
        a.scheduler.cpuBundleCounters == b.scheduler.cpuBundleCounters;
}

Mips64ISAPlugin* pluginOf(VirtualMachine& vm, int index = 0) {
    CPUContext* context = vm.getCPUContext(index);
    return context && context->isaPlugin
        ? dynamic_cast<Mips64ISAPlugin*>(context->isaPlugin.get()) : nullptr;
}

void testEncodingAndPresenceChain() {
    const Mips64Decoded decoded = decodeInstruction(kConfig2Mfc0);
    CHECK(decoded.valid && decoded.op == Mips64Op::Mfc0);
    CHECK(decoded.raw == 0x40028002U);
    CHECK(((kConfig2Mfc0 >> 26) & 0x3FU) == 0x10U);
    CHECK(((kConfig2Mfc0 >> 21) & 0x1FU) == 0U);
    CHECK(((kConfig2Mfc0 >> 16) & 0x1FU) == 2U);
    CHECK(((kConfig2Mfc0 >> 11) & 0x1FU) == 16U);
    CHECK((kConfig2Mfc0 & 7U) == 2U);
    CHECK((kConfig2Mfc0 & 0x7F8U) == 0U);
    CHECK(!decodeInstruction(kConfig2Mfc0 | (1U << 3)).valid);
    CHECK(!decodeInstruction(kConfig2Mfc0 | (1U << 10)).valid);
    CHECK(decodeInstruction(kConfig2Mfc0 | (1U << 2)).valid);

    CHECK(kExpectedConfig0Big == 0x8000C483U);
    CHECK(kExpectedConfig0Little == 0x80004483U);
    CHECK(kExpectedConfig1 == 0x9E000000U);
    CHECK(kExpectedConfig2 == 0x00000000U);
    CHECK((kExpectedConfig0Big >> 31) == 1U);        // Config1 present.
    CHECK((kExpectedConfig1 >> 25 & 0x3FU) == 15U); // 16 TLB entries - 1.
    CHECK((kExpectedConfig1 >> 31) == 1U);           // Config2 present.
    CHECK((kExpectedConfig2 >> 31) == 0U);            // Config3 absent.
    CHECK(((kExpectedConfig2 >> 23) & 0xFU) == 0U);  // TL: no L3.
    CHECK(((kExpectedConfig2 >> 4) & 0xFU) == 0U);   // SL: no L2.
    CHECK(((kExpectedConfig2 >> 30) & 7U) == 0U);    // TU not implemented.
    CHECK(((kExpectedConfig2 >> 12) & 0xFU) == 0U);  // SU not implemented.
    CHECK((kExpectedConfig2 & 0x0FFFFFFFU) == 0U);
    CHECK(kCp0RegConfig == 16 && kCp0SelConfig2 == 2);
    CHECK(kMips64CpuPrId == 0x00018900U);
    CHECK(kMips64SrscTlNoShadowBanks == 0U);
}

void testEncodedReadsBothEndianModesAndIsolation() {
    for (Mips64Endianness endian : {Mips64Endianness::Big,
                                    Mips64Endianness::Little}) {
        mips64_extended_test::SparsePhysicalMemory memory;
        Mips64Cpu cpu(endian);
        const std::vector<uint32_t> program = {
            encCp0(0, 8, 16, 0),   // Config0.
            encCp0(0, 9, 16, 1),   // Config1.
            kConfig2Mfc0,           // Exact authenticated Linux instruction.
            kConfig2Dmfc0,          // DMFC0 follows 32-bit CP0 zero-extension.
            kConfig2Mfc0Zero,       // $zero destination remains immutable.
            encCp0(0, 10, 16, 2),  // Repeated Config2 read.
            encCp0(0, 11, 15, 0),  // PRId.
            encCp0(0, 12, 16, 3),  // Config3 stays unsupported.
        };
        writeProgram(memory, program, endian);
        cpu.setPc(kCodeVa);
        for (unsigned i = 1; i < kNumGpr; ++i) cpu.writeGpr(i, 0xABC00000ULL + i);
        cpu.writeGpr(8, 0x1111222233334444ULL);
        cpu.writeGpr(9, 0x5555666677778888ULL);
        cpu.writeGpr(10, 0x9999AAAABBBBCCCCULL);
        cpu.writeGpr(11, 0x123456789ABCDEF0ULL);
        cpu.setHi(0x0123456789ABCDEFULL);
        cpu.setLo(0xFEDCBA9876543210ULL);
        cpu.setHardwareInterruptLine(0, true);

        const uint64_t status = cpu.cp0Status();
        const uint64_t cause = cpu.cp0Cause();
        const uint64_t epc = cpu.cp0Epc();
        const uint64_t badvaddr = cpu.cp0BadVAddr();
        const uint64_t ebase = cpu.cp0EBase();
        const uint64_t compare = cpu.cp0Compare();
        const uint64_t hi = cpu.hi(), lo = cpu.lo();
        std::array<uint64_t, kNumGpr> gprs{};
        for (unsigned i = 0; i < kNumGpr; ++i) gprs[i] = cpu.readGpr(i);
        std::array<Mips64TlbEntry, kTlbEntries> tlb{};
        for (unsigned i = 0; i < kTlbEntries; ++i) CHECK(cpu.tlbEntry(i, tlb[i]));
        const Mips64ReservationState reservation = cpu.reservationState();
        std::array<uint8_t, 32> instructionBytes{};
        memory.Read(kCodePa, instructionBytes.data(), instructionBytes.size());

        for (unsigned retired = 1; retired <= 7; ++retired) {
            const uint64_t pcBefore = cpu.pc();
            CHECK(cpu.step(memory) == Mips64StepResult::Continue);
            CHECK(cpu.fault() == Mips64Fault::None);
            CHECK(cpu.pc() == pcBefore + 4);
            CHECK(cpu.cp0Count() == retired);
            if (retired >= 1) CHECK(cpu.readGpr(8) ==
                (endian == Mips64Endianness::Big ? 0xFFFFFFFF8000C483ULL
                                                  : 0xFFFFFFFF80004483ULL));
            if (retired >= 2) CHECK(cpu.readGpr(9) == 0xFFFFFFFF9E000000ULL);
            if (retired >= 3) CHECK(cpu.readGpr(2) == 0U);
            if (retired >= 4) CHECK(cpu.readGpr(2) == 0U);
            if (retired >= 5) CHECK(cpu.readGpr(0) == 0U);
            if (retired >= 6) CHECK(cpu.readGpr(10) == 0U);
            if (retired >= 7) CHECK(cpu.readGpr(11) == kMips64CpuPrId);
            CHECK(cpu.cp0Status() == status && cpu.cp0Cause() == cause);
            CHECK(cpu.cp0Epc() == epc && cpu.cp0BadVAddr() == badvaddr);
            CHECK(cpu.cp0EBase() == ebase && cpu.cp0Compare() == compare);
            CHECK(cpu.hi() == hi && cpu.lo() == lo);
            CHECK(cpu.hardwareInterruptLine(0));
            CHECK(sameReservation(reservation, cpu.reservationState()));
            CHECK(sameTlb(cpu, tlb));
            for (unsigned i : {1U, 3U, 4U, 5U, 6U, 7U, 13U, 14U,
                               15U, 16U, 17U, 18U, 19U, 20U, 21U, 22U,
                               23U, 24U, 25U, 26U, 27U, 28U, 29U, 30U, 31U})
                CHECK(cpu.readGpr(i) == gprs[i]);
        }
        CHECK(readWord(memory, kCodePa + 8, endian) == kConfig2Mfc0);
        std::array<uint8_t, 32> afterBytes{};
        memory.Read(kCodePa, afterBytes.data(), afterBytes.size());
        CHECK(afterBytes == instructionBytes);

        Mips64Cpu serialized(Mips64Endianness::Big);
        const std::vector<uint8_t> cpuImage = cpu.serialize();
        CHECK(serialized.deserialize(cpuImage.data(), cpuImage.size()));
        CHECK(serialized.serialize() == cpuImage);
        CHECK(serialized.endianness() == endian);
        serialized.reset();
        writeProgram(memory, {kConfig2Mfc0}, endian);
        serialized.setPc(kCodeVa);
        CHECK(serialized.step(memory) == Mips64StepResult::Continue);
        CHECK(serialized.readGpr(2) == 0U);
        cpu.reset();
        CHECK(cpu.endianness() == endian);
        writeProgram(memory, {kConfig2Mfc0}, endian);
        cpu.setPc(kCodeVa);
        CHECK(cpu.step(memory) == Mips64StepResult::Continue);
        CHECK(cpu.readGpr(2) == 0U);
    }
}

void testUnknownSelectorsAndReadOnlyWrites() {
    for (uint8_t sel : {uint8_t(3), uint8_t(7)}) {
        mips64_extended_test::SparsePhysicalMemory memory;
        Mips64Cpu cpu(Mips64Endianness::Big);
        writeProgram(memory, {encCp0(0, 11, 16, sel)}, Mips64Endianness::Big);
        cpu.writeGpr(11, 0x123456789ABCDEF0ULL);
        cpu.setPc(kCodeVa);
        CHECK(cpu.step(memory) == Mips64StepResult::Fault);
        CHECK(cpu.fault() == Mips64Fault::Cp0Violation);
        CHECK(!cpu.faultEntersException(cpu.fault()));
        CHECK(cpu.readGpr(11) == 0x123456789ABCDEF0ULL);
        CHECK(cpu.pc() == kCodeVa && cpu.cp0Count() == 1);
        CHECK(!cpu.statusExl());
    }
    for (uint8_t rs : {uint8_t(4), uint8_t(5)}) {
        mips64_extended_test::SparsePhysicalMemory memory;
        Mips64Cpu cpu(Mips64Endianness::Big);
        writeProgram(memory, {encCp0(rs, 8, 16, 2)}, Mips64Endianness::Big);
        cpu.writeGpr(8, 0xFFFFFFFFFFFFFFFFULL);
        cpu.setPc(kCodeVa);
        const uint64_t status = cpu.cp0Status();
        CHECK(cpu.step(memory) == Mips64StepResult::Fault);
        CHECK(cpu.fault() == Mips64Fault::Cp0Violation);
        CHECK(!cpu.faultEntersException(cpu.fault()));
        CHECK(cpu.readGpr(8) == 0xFFFFFFFFFFFFFFFFULL);
        CHECK(cpu.pc() == kCodeVa && cpu.cp0Count() == 1);
        CHECK(cpu.cp0Status() == status && !cpu.statusExl());
    }
    CHECK(kConfig2Mtc0 == encCp0(4, 8, 16, 2));
    CHECK(kConfig2Dmtc0 == encCp0(5, 8, 16, 2));
}

void testPrivilegeAndBranchDelayReplay() {
    {
        mips64_extended_test::SparsePhysicalMemory memory;
        Mips64Cpu cpu(Mips64Endianness::Big);
        CHECK(mips64_test::setupKusegIdentityMap(cpu, memory));
        CHECK(mips64_extended_test::writeStatus(
            cpu, memory, kStatusBitBev | (2ULL << kStatusKsuShift)));
        CHECK(cpu.isUserMode());
        writeWord(memory, 0x1000, kConfig2Mfc0, Mips64Endianness::Big);
        cpu.writeGpr(2, 0xFEDCBA9876543210ULL);
        cpu.setPc(0x1000);
        CHECK(cpu.step(memory) == Mips64StepResult::Fault);
        CHECK(cpu.fault() == Mips64Fault::PrivilegeViolation);
        CHECK(cpu.faultEntersException(cpu.fault()));
        CHECK(cpu.causeExcCode() == static_cast<uint32_t>(Mips64ExcCode::RI));
        CHECK(cpu.readGpr(2) == 0xFEDCBA9876543210ULL);
        CHECK(cpu.cp0Epc() == 0x1000 && cpu.statusExl());
    }

    for (bool taken : {false, true}) {
        for (Mips64Endianness endian : {Mips64Endianness::Big,
                                        Mips64Endianness::Little}) {
            mips64_extended_test::SparsePhysicalMemory memory;
            Mips64Cpu cpu(endian);
            writeWord(memory, kCodePa, encI(0x04, 8, 9, 4), endian);
            writeWord(memory, kCodePa + 4, kConfig2Mfc0, endian);
            cpu.writeGpr(8, 1);
            cpu.writeGpr(9, taken ? 1 : 2);
            cpu.setPc(kCodeVa);
            CHECK(cpu.step(memory) == Mips64StepResult::Continue);
            CHECK(cpu.delayArmed() && cpu.pc() == kCodeVa + 4);
            const std::vector<uint8_t> armed = cpu.serialize();
            Mips64Cpu replay(Mips64Endianness::Little);
            CHECK(replay.deserialize(armed.data(), armed.size()));
            CHECK(replay.delayArmed() && replay.pc() == kCodeVa + 4);
            CHECK(cpu.step(memory) == Mips64StepResult::Continue);
            CHECK(replay.step(memory) == Mips64StepResult::Continue);
            CHECK(cpu.readGpr(2) == 0U && replay.readGpr(2) == 0U);
            CHECK(!cpu.delayArmed() && !replay.delayArmed());
            CHECK(cpu.pc() == (taken ? kCodeVa + 20 : kCodeVa + 8));
            CHECK(replay.serialize() == cpu.serialize());
            CHECK(cpu.cp0Count() == 2 && replay.cp0Count() == 2);
        }
    }
}

void testProductionVmAndFullSnapshotReplay() {
    for (Mips64Endianness endian : {Mips64Endianness::Big,
                                    Mips64Endianness::Little}) {
        VirtualMachine vm(kRamBytes, "MIPS64");
        MaltaBootstrapConfig config;
        config.endianness = endian;
        config.guestRamSize = kRamBytes;
        vm.configureMips64MaltaBootstrap(config);
        CHECK(vm.init());
        Mips64ISAPlugin* plugin = pluginOf(vm);
        CPUContext* context = vm.getCPUContext(0);
        CHECK(plugin != nullptr && context != nullptr);
        if (!plugin || !context) continue;
        Mips64Cpu& cpu = plugin->core();
        writeProgram(vm.getMemory(), {encCp0(0, 8, 16, 0),
                                      encCp0(0, 9, 16, 1),
                                      kConfig2Mfc0}, endian);
        vm.setEntryPoint(kCodeVa);
        const Mips64FullVmSnapshot before = vm.captureMips64FullSnapshot();
        CHECK(before.ValidateIntegrity() && before.formatVersion == Mips64FullVmSnapshot::kFormatVersion);
        CHECK(before.cpuComponentVersion == 6 &&
              before.cpus[0].architecturalState.size() == 1001);
        CHECK(before.memoryComponentVersion == 2 &&
              before.uartComponentVersion == 4 &&
              before.irqRoutingComponentVersion == 1);

        Mips64FullVmSnapshot malformed = before;
        malformed.integrityChecksum ^= 1U;
        const std::vector<uint8_t> cpuBeforeReject = cpu.serialize();
        const uint64_t cyclesBeforeReject = vm.getCyclesExecuted();
        std::string error;
        CHECK(!vm.restoreMips64FullSnapshot(malformed, &error));
        CHECK(!error.empty());
        CHECK(cpu.serialize() == cpuBeforeReject);
        CHECK(vm.getCyclesExecuted() == cyclesBeforeReject);
        CHECK(context->instructionsExecuted == 0);

        CHECK(vm.run(3) == 3);
        CHECK(cpu.readGpr(8) == (endian == Mips64Endianness::Big
            ? 0xFFFFFFFF8000C483ULL : 0xFFFFFFFF80004483ULL));
        CHECK(cpu.readGpr(9) == 0xFFFFFFFF9E000000ULL);
        CHECK(cpu.readGpr(2) == 0U);
        CHECK(cpu.pc() == kCodeVa + 12 && cpu.cp0Count() == 3);
        CHECK(context->instructionsExecuted == 3 && vm.getCyclesExecuted() == 3);
        const Mips64FullVmSnapshot first = vm.captureMips64FullSnapshot();
        CHECK(first.ValidateIntegrity());

        CHECK(vm.restoreMips64FullSnapshot(before, &error));
        CHECK(context->instructionsExecuted == 0 && vm.getCyclesExecuted() == 0);
        CHECK(vm.run(3) == 3);
        const Mips64FullVmSnapshot replay = vm.captureMips64FullSnapshot();
        CHECK(replay.ValidateIntegrity());
        CHECK(sameFullSnapshot(first, replay));
        CHECK(cpu.readGpr(2) == 0U && context->instructionsExecuted == 3);

        Mips64Cpu peer(endian);
        mips64_extended_test::SparsePhysicalMemory peerMemory;
        writeProgram(peerMemory, {kConfig2Mfc0}, endian);
        peer.setPc(kCodeVa);
        CHECK(peer.step(peerMemory) == Mips64StepResult::Continue);
        CHECK(peer.readGpr(2) == cpu.readGpr(2));
    }
}

void runFocusedTests() {
    testEncodingAndPresenceChain();
    testEncodedReadsBothEndianModesAndIsolation();
    testUnknownSelectorsAndReadOnlyWrites();
    testPrivilegeAndBranchDelayReplay();
    testProductionVmAndFullSnapshotReplay();
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3) return runMips64Config2Authentic(argv[1], argv[2]);
    if (argc != 1) {
        std::cerr << "Usage: test_mips64_config2 [<OpenWrt-ELF> <trace.jsonl>]\n";
        return 2;
    }
    try {
        runFocusedTests();
        std::cout << "test_mips64_config2: " << gPass << " passed, " << gFail
                  << " failed\n";
        return gFail == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "test_mips64_config2: " << error.what() << "\n";
        return 1;
    }
}
