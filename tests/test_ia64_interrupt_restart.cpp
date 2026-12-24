#include "IA64ISAPlugin.h"
#include "cpu.h"
#include "decoder.h"
#include "memory.h"

#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace ia64;

constexpr uint64_t kLoadBundle = 0x10000;
constexpr uint64_t kStageBundle = kLoadBundle + 0x10;
constexpr uint64_t kStoreBundle = kStageBundle + 0x10;
constexpr uint64_t kAfterCopyBundle = kStoreBundle + 0x10;
constexpr uint64_t kInterruptVectorBase = 0x1000;
constexpr uint64_t kInterruptHandler = 0x4000;
constexpr uint64_t kParent = 0x8000;
constexpr uint64_t kChild = 0x9000;
constexpr uint64_t kChildCanaryBefore = 0xA55AA55AA55AA55AULL;
constexpr uint64_t kChildCanaryAfter = 0x5AA55AA55AA55AA5ULL;
constexpr uint64_t kPrefNodeFork = 0x00000000FFFF0000ULL;
constexpr uint64_t kRestartSlotShift = 41;
constexpr uint64_t kRestartSlotMask = 3ULL << kRestartSlotShift;
constexpr uint64_t kRfi = 0x40000000ULL;
constexpr uint64_t kNopM = 1ULL << 27;
constexpr uint64_t kAuthenticLinuxLoad = 0xA0C0310810ULL;
constexpr uint64_t kAuthenticLinuxNopI = 0x08000000ULL;
constexpr uint64_t kAuthenticLinuxBrp = 0xE800000048ULL;
constexpr uint64_t kAuthenticLinuxStore = 0xACC0270228ULL;
constexpr uint64_t kAuthenticLinuxNopF = 0x08000000ULL;
constexpr uint64_t kAuthenticLinuxCtop = 0x95FFFFE1C0ULL;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::array<uint8_t, 16> makeBundle(uint8_t templateId,
                                   const std::array<uint64_t, 3>& slots) {
    std::array<uint8_t, 16> bytes{};
    const auto putBits = [&bytes](size_t firstBit, uint64_t value, size_t count) {
        for (size_t bit = 0; bit < count; ++bit) {
            if (((value >> bit) & 1ULL) != 0) {
                const size_t target = firstBit + bit;
                bytes[target / 8] |= static_cast<uint8_t>(1U << (target % 8));
            }
        }
    };
    putBits(0, templateId, 5);
    putBits(5, slots[0], 41);
    putBits(46, slots[1], 41);
    putBits(87, slots[2], 41);
    return bytes;
}

void writeBundle(Memory& memory, uint64_t address, uint8_t templateId,
                 const std::array<uint64_t, 3>& slots) {
    const auto bytes = makeBundle(templateId, slots);
    memory.Write(address, bytes.data(), bytes.size());
}

void writeQword(Memory& memory, uint64_t address, uint64_t value) {
    std::array<uint8_t, 8> bytes{};
    for (size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] = static_cast<uint8_t>(value >> (index * 8));
    }
    memory.Write(address, bytes.data(), bytes.size());
}

uint64_t readQword(const Memory& memory, uint64_t address) {
    std::array<uint8_t, 8> bytes{};
    memory.Read(address, bytes.data(), bytes.size());
    uint64_t value = 0;
    for (size_t index = 0; index < bytes.size(); ++index) {
        value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    }
    return value;
}

void installInterruptHandler(Memory& memory) {
    // The handler's only operation is the real decoded rfi in a B-unit slot.
    writeBundle(memory, kInterruptHandler, 0x11,
                {kNopM, kAuthenticLinuxNopI, kRfi});
}

void initializeInterrupts(IA64ISAPlugin& plugin, CPUState& cpu) {
    plugin.setInterruptVectorBase(kInterruptVectorBase);
    plugin.setInterruptsEnabled(true);
    cpu.SetCR(IA64_CR_IVA, kInterruptVectorBase);
}

void returnFromInterrupt(IA64ISAPlugin& plugin, Memory& memory,
                         CPUState& cpu, uint64_t expectedIP,
                         size_t expectedSlot) {
    require(cpu.GetIP() == kInterruptHandler,
            "external interrupt must enter the configured IVA vector");
    require(plugin.getCurrentSlot() == 0,
            "interrupt handler must begin at slot zero");
    for (size_t step = 0; step < 3; ++step) {
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE,
                "rfi handler stopped before returning");
    }
    require(cpu.GetIP() == expectedIP,
            "rfi must restore the saved bundle address");
    require(plugin.getCurrentSlot() == expectedSlot,
            "rfi must restore the saved instruction slot");
}

uint64_t makeTestCfm() {
    // SOF/SOL=64, SOR=32, and nonzero GR/FR/PR rotation bases.
    return 64ULL | (64ULL << 7) | (4ULL << 14) |
           (2ULL << 18) | (7ULL << 25) | (5ULL << 32);
}

void runResumeSlotCase(size_t interruptedSlot) {
    InstructionDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.reset();
    Memory memory(1U << 20);
    installInterruptHandler(memory);
    writeBundle(memory, kLoadBundle, 0x01,
                {kNopM, kAuthenticLinuxNopI, kAuthenticLinuxNopI});
    writeBundle(memory, kLoadBundle + 0x10, 0x01,
                {kNopM, kAuthenticLinuxNopI, kAuthenticLinuxNopI});

    CPUState& cpu = plugin.getCPUState();
    initializeInterrupts(plugin, cpu);
    const uint64_t cfm = makeTestCfm();
    cpu.SetCFM(cfm);
    cpu.SetIP(kLoadBundle);
    const uint64_t staleRi = interruptedSlot == 0 ? 2ULL : 0ULL;
    const uint64_t savedPsr = IA64_PSR_IC | IA64_PSR_I |
                              (staleRi << kRestartSlotShift);
    cpu.SetPSR(savedPsr);
    for (size_t physical = 32; physical < 64; ++physical) {
        cpu.SetGRPhysical(physical, 0xA000000000000000ULL + physical);
    }
    std::array<bool, NUM_PREDICATE_REGISTERS> predicates{};
    for (size_t physical = 0; physical < NUM_PREDICATE_REGISTERS; ++physical) {
        cpu.SetPRPhysical(physical, (physical % 3) == 1);
        predicates[physical] = cpu.GetPRPhysical(physical);
    }

    for (size_t slot = 0; slot < interruptedSlot; ++slot) {
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE,
                "pre-interrupt no-op instruction failed");
    }
    require(plugin.getCurrentSlot() == interruptedSlot &&
                cpu.GetIP() == kLoadBundle,
            "test did not reach the requested in-bundle restart point");

    plugin.queueInterrupt(0xEF);
    require(plugin.tryDeliverPendingInterrupt(),
            "eligible external interrupt was not delivered");
    const uint64_t expectedSavedPsr =
        (savedPsr & ~kRestartSlotMask) |
        (static_cast<uint64_t>(interruptedSlot) << kRestartSlotShift);
    require(cpu.GetCR(IA64_CR_IIP) == kLoadBundle,
            "in-bundle interruption saved the wrong IIP");
    require(cpu.GetCR(IA64_CR_IPSR) == expectedSavedPsr,
            "interrupt entry did not save the live restart slot in IPSR.RI");
    require(plugin.getCurrentSlot() == 0,
            "interrupt entry did not reset the handler cursor to slot zero");

    returnFromInterrupt(plugin, memory, cpu, kLoadBundle, interruptedSlot);
    require(cpu.GetPSR() == expectedSavedPsr,
            "rfi did not restore the saved PSR including PSR.RI");
    require(cpu.GetCFM() == cfm,
            "interrupt entry and rfi changed CFM or rotating-register bases");
    for (size_t physical = 32; physical < 64; ++physical) {
        require(cpu.GetGRPhysical(physical) ==
                    0xA000000000000000ULL + physical,
                "interrupt entry and rfi changed a rotating general register");
    }
    for (size_t physical = 0; physical < NUM_PREDICATE_REGISTERS; ++physical) {
        require(cpu.GetPRPhysical(physical) == predicates[physical],
                "interrupt entry and rfi changed a predicate register");
    }

    require(plugin.step(memory) == ISAExecutionResult::CONTINUE,
            "first restored instruction failed after bundle refetch");
    if (interruptedSlot < 2) {
        require(cpu.GetIP() == kLoadBundle &&
                    plugin.getCurrentSlot() == interruptedSlot + 1,
                "bundle refetch skipped or replayed a restored instruction slot");
    } else {
        require(cpu.GetIP() == kLoadBundle + 0x10 &&
                    plugin.getCurrentSlot() == 0,
                "slot-two resume did not retire with a reset next-bundle cursor");
    }
}

struct CopyResult {
    uint64_t childMempolicy = 0;
    uint64_t childNextQword = 0;
    uint64_t childBefore = 0;
    uint64_t childAfter = 0;
    uint64_t sourceAfterLoad = 0;
    uint64_t sourceAtEnd = 0;
    uint64_t destinationAtEnd = 0;
    uint8_t rrbAtStore = 0;
    uint8_t rrbAfterCountedBranch = 0;
    uint64_t restartIipAtBoundary = 0;
    uint64_t restartPsrAtBoundary = 0;
};

CopyResult runMempolicyCopy(bool interruptAfterLoad,
                            bool injectStaleRestartSlot = false) {
    InstructionDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.reset();
    Memory memory(1U << 20);
    installInterruptHandler(memory);

    // These two bundles are the exact Linux 3.2.78 memcpy+0xa0/+0xb0
    // bundles recorded in evidence-9r32/r32-memcpy-loop-objdump.txt.
    const auto authenticLoad = makeBundle(
        0x10, {kAuthenticLinuxLoad, kAuthenticLinuxNopI, kAuthenticLinuxBrp});
    const std::array<uint8_t, 16> expectedLoadBytes = {
        0x10, 0x02, 0x21, 0x06, 0x18, 0x14, 0x00, 0x00,
        0x00, 0x02, 0x00, 0x24, 0x00, 0x00, 0x00, 0x74};
    require(authenticLoad == expectedLoadBytes,
            "Linux memcpy load fixture does not match the authenticated bundle bytes");
    memory.Write(kLoadBundle, authenticLoad.data(), authenticLoad.size());

    // The intervening counted-branch loop models the 24 rotating stages
    // between logical r32 and r56 in the 25-stage software pipeline. Its
    // br.ctop syllable is copied from the authentic Linux store bundle.
    constexpr uint64_t kBranchDisplacementMask =
        (0xFFFFFULL << 13) | (1ULL << 36);
    const uint64_t selfCtop = kAuthenticLinuxCtop & ~kBranchDisplacementMask;
    const InstructionEx decodedSelfCtop =
        decoder.DecodeSlot(selfCtop, UnitType::B_UNIT, kStageBundle);
    require(decodedSelfCtop.GetType() == InstructionType::BR_CTOP &&
                decodedSelfCtop.GetBranchTarget() == kStageBundle,
            "authentic br.ctop encoding did not form the stage-loop back edge");
    writeBundle(memory, kStageBundle, 0x11,
                {kNopM, kAuthenticLinuxNopI, selfCtop});

    const auto authenticStore = makeBundle(
        0x1D, {kAuthenticLinuxStore, kAuthenticLinuxNopF,
               kAuthenticLinuxCtop});
    const std::array<uint8_t, 16> expectedStoreBytes = {
        0x1D, 0x45, 0xE0, 0x04, 0x98, 0x15, 0x00, 0x00,
        0x00, 0x02, 0x00, 0xE0, 0xF0, 0xFF, 0xFF, 0x4A};
    require(authenticStore == expectedStoreBytes,
            "Linux memcpy store fixture does not match the authenticated bundle bytes");
    memory.Write(kStoreBundle, authenticStore.data(), authenticStore.size());
    writeBundle(memory, kAfterCopyBundle, 0x01,
                {kNopM, kAuthenticLinuxNopI, kAuthenticLinuxNopI});

    // task_struct.mempolicy is the first qword; the adjacent pref_node_fork
    // field contributes this sentinel to the second qword on the R32 replay.
    writeQword(memory, kParent, 0);
    writeQword(memory, kParent + 8, kPrefNodeFork);
    writeQword(memory, kParent + 16, 0x1122334455667788ULL);
    writeQword(memory, kChild - 8, kChildCanaryBefore);
    writeQword(memory, kChild, 0xDEADBEEFDEADBEEFULL);
    writeQword(memory, kChild + 8, kChildCanaryAfter);
    writeQword(memory, kChild + 16, 0x8877665544332211ULL);

    CPUState& cpu = plugin.getCPUState();
    initializeInterrupts(plugin, cpu);
    const uint64_t cfm = 64ULL | (64ULL << 7) | (4ULL << 14) |
                         (2ULL << 18);
    cpu.SetCFM(cfm);
    cpu.SetIP(kLoadBundle);
    // Deliberately leave PSR.RI stale at zero. The pending cursor is slot 1
    // after the post-incrementing load has committed.
    cpu.SetPSR(IA64_PSR_IC | IA64_PSR_I);
    for (size_t physical = 16; physical < NUM_PREDICATE_REGISTERS; ++physical) {
        cpu.SetPRPhysical(physical, true);
    }
    cpu.SetGR(2, kChild);
    cpu.SetGR(3, kParent);
    cpu.SetAR(65, 24);
    cpu.SetAR(66, 0);

    require(plugin.step(memory) == ISAExecutionResult::CONTINUE,
            "authentic post-incrementing Linux ld8 failed");
    require(plugin.getCurrentSlot() == 1 && cpu.GetIP() == kLoadBundle,
            "load did not leave the executor at the next instruction slot");
    require(cpu.GetGR(3) == kParent + 8 && cpu.GetGR(32) == 0,
            "first Linux memcpy load did not commit the expected source qword and increment");
    const uint64_t sourceAfterLoad = cpu.GetGR(3);
    if (interruptAfterLoad) {
        plugin.queueInterrupt(0xEF);
        require(plugin.tryDeliverPendingInterrupt(),
                "controlled post-increment-load interrupt was not delivered");
        require(cpu.GetCR(IA64_CR_IIP) == kLoadBundle &&
                    ((cpu.GetCR(IA64_CR_IPSR) & kRestartSlotMask) >>
                     kRestartSlotShift) == 1,
                "post-load interrupt did not save slot one as its restart point");
        if (injectStaleRestartSlot) {
            // Control run for the R32 failure mechanism: substitute the stale
            // slot zero that the old interrupt-entry path copied from PSR.
            cpu.SetCR(IA64_CR_IPSR,
                      cpu.GetCR(IA64_CR_IPSR) & ~kRestartSlotMask);
        }
        returnFromInterrupt(plugin, memory, cpu, kLoadBundle,
                            injectStaleRestartSlot ? 0 : 1);
        if (injectStaleRestartSlot) {
            require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                        plugin.getCurrentSlot() == 1 &&
                        cpu.GetGR(3) == kParent + 16 &&
                        cpu.GetGR(32) == kPrefNodeFork,
                    "stale slot-zero replay did not load the adjacent pref_node_fork qword");
        } else {
            require(cpu.GetGR(3) == sourceAfterLoad && cpu.GetGR(32) == 0,
                    "rfi replayed the committed post-incrementing source load");
        }
        require(plugin.readControlRegister(IA64_CR_IVR) == 0xEF,
                "interrupt handler did not acknowledge the injected vector through IVR");
        plugin.writeControlRegister(IA64_CR_EOI, 0);
    }

    const uint64_t expectedSourceAfterResume =
        injectStaleRestartSlot ? kParent + 16 : sourceAfterLoad;
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                plugin.getCurrentSlot() == 2 &&
                cpu.GetGR(3) == expectedSourceAfterResume,
            "resumed slot one was skipped or replayed the completed source load");
    const ISAExecutionResult loadBundleTailResult = plugin.step(memory);
    require(loadBundleTailResult == ISAExecutionResult::CONTINUE &&
                cpu.GetIP() == kStageBundle && plugin.getCurrentSlot() == 0,
            "authentic load bundle did not continue to its following bundle: ip=" +
                std::to_string(cpu.GetIP()) + " slot=" +
                std::to_string(plugin.getCurrentSlot()));

    // Twenty-four br.ctop rotations move the loaded logical r32 value to the
    // physical stage read as Linux's logical r56 by the authentic store.
    uint64_t stageSteps = 0;
    while (cpu.GetIP() == kStageBundle && stageSteps < 100) {
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE,
                "rotating memcpy pipeline stage failed");
        ++stageSteps;
    }
    require(cpu.GetIP() == kStoreBundle && plugin.getCurrentSlot() == 0,
            "counted rotating pipeline did not drain to the store bundle");
    require(cpu.GetAR(65) == 0 && cpu.GetRRB_GR() == 10,
            "24 br.ctop stages did not produce the expected RRB.GR pipeline phase");

    // The store bundle's final EC stage rotates once and falls through. Normal
    // bundle retirement leaves the cursor at slot zero of the next bundle.
    cpu.SetAR(66, 1);
    const uint8_t rrbAtStore = cpu.GetRRB_GR();
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                plugin.getCurrentSlot() == 1,
            "authentic Linux memcpy st8 did not execute in slot zero");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                plugin.getCurrentSlot() == 2,
            "authentic Linux store-bundle slot one did not retire");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                cpu.GetIP() == kAfterCopyBundle && plugin.getCurrentSlot() == 0,
            "final br.ctop did not fall through to the next bundle boundary");

    CopyResult result;
    result.childMempolicy = readQword(memory, kChild);
    result.childNextQword = readQword(memory, kChild + 8);
    result.childBefore = readQword(memory, kChild - 8);
    result.childAfter = readQword(memory, kChild + 16);
    result.sourceAfterLoad = sourceAfterLoad;
    result.sourceAtEnd = cpu.GetGR(3);
    result.destinationAtEnd = cpu.GetGR(2);
    result.rrbAtStore = rrbAtStore;
    result.rrbAfterCountedBranch = cpu.GetRRB_GR();

    plugin.queueInterrupt(0xF0);
    require(plugin.tryDeliverPendingInterrupt(),
            "bundle-boundary interrupt after the counted branch was not delivered");
    result.restartIipAtBoundary = cpu.GetCR(IA64_CR_IIP);
    result.restartPsrAtBoundary = cpu.GetCR(IA64_CR_IPSR);
    require(result.restartIipAtBoundary == kAfterCopyBundle &&
                ((result.restartPsrAtBoundary & kRestartSlotMask) >>
                 kRestartSlotShift) == 0,
            "next-bundle boundary interrupt did not preserve slot zero in interruption state");
    returnFromInterrupt(plugin, memory, cpu, kAfterCopyBundle, 0);
    require(cpu.GetRRB_GR() == result.rrbAfterCountedBranch,
            "rfi replayed the completed counted branch or rotated registers twice");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                cpu.GetIP() == kAfterCopyBundle && plugin.getCurrentSlot() == 1,
            "bundle refetch skipped slot zero after a normalized boundary rfi");
    return result;
}

void testUserMaskFaultRestart() {
    InstructionDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.reset();
    Memory memory(1U << 20);
    CPUState& cpu = plugin.getCPUState();
    initializeInterrupts(plugin, cpu);
    constexpr uint64_t reservedRum = 0x28000047ULL; // rum 1, p7
    constexpr uint64_t validRum = 0x28000207ULL;    // rum 8, p7
    constexpr uint64_t vector = kInterruptVectorBase + 0x5400;
    writeBundle(memory, kLoadBundle, 0x09,
                {kNopM, reservedRum, kAuthenticLinuxNopI});
    writeBundle(memory, kLoadBundle + 16, 0x01,
                {0x2108000200ULL, kAuthenticLinuxNopI, kAuthenticLinuxNopI});
    writeBundle(memory, vector, 0x11, {kNopM, kAuthenticLinuxNopI, kRfi});
    const uint64_t psr = IA64_PSR_IC | IA64_PSR_I | 0x3e;
    cpu.SetPSR(psr);
    cpu.SetIP(kLoadBundle);
    cpu.SetPR(7, false);
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            plugin.getCurrentSlot() == 1, "reach predicated mask");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            plugin.getCurrentSlot() == 2 && cpu.GetPSR() == psr,
            "nullified reserved mask must not fault");
    plugin.reset();
    initializeInterrupts(plugin, cpu);
    cpu.SetPSR(psr);
    cpu.SetIP(kLoadBundle);
    cpu.SetPR(7, true);
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            plugin.getCurrentSlot() == 1, "reach faulting mask");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            cpu.GetIP() == vector && plugin.getCurrentSlot() == 0,
            "reserved mask enters general exception vector");
    require(cpu.GetCR(IA64_CR_IIP) == kLoadBundle &&
            cpu.GetCR(IA64_CR_IPSR) == (psr | (1ULL << 41)) &&
            cpu.GetCR(IA64_CR_ISR) == ((1ULL << 41) | 0x30),
            "reserved mask saves the original slot and fault code");
    writeBundle(memory, kLoadBundle, 0x09,
                {kNopM, validRum, kAuthenticLinuxNopI});
    for (int i = 0; i < 3; ++i)
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE, "fault handler rfi");
    require(cpu.GetIP() == kLoadBundle && plugin.getCurrentSlot() == 1 &&
            cpu.GetPSR() == (psr | (1ULL << 41)), "rfi restores fault slot and PSR");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            plugin.getCurrentSlot() == 2 && (cpu.GetPSR() & 0x3f) == 0x36,
            "restarted rum clears only ac");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            cpu.GetIP() == kLoadBundle + 16 && plugin.getCurrentSlot() == 0,
            "user mask instruction group boundary");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
            cpu.GetGR(8) == 0x36, "next group reads the committed user mask");
}

void testRestartSlotsAndRefetch() {
    runResumeSlotCase(1);
    runResumeSlotCase(0);
    runResumeSlotCase(2);
}

void testInterruptedAndUninterruptedMempolicyCopy() {
    const CopyResult uninterrupted = runMempolicyCopy(false);
    const CopyResult interrupted = runMempolicyCopy(true);
    const CopyResult staleRestartControl = runMempolicyCopy(true, true);

    for (const auto* result : {&uninterrupted, &interrupted}) {
        require(result->childMempolicy == 0,
                "controlled memcpy copied the adjacent pref_node_fork sentinel into mempolicy");
        require(result->childNextQword == kChildCanaryAfter,
                "controlled memcpy wrote beyond the single-qword destination span");
        require(result->childBefore == kChildCanaryBefore &&
                    result->childAfter == 0x8877665544332211ULL,
                "controlled memcpy overwrote a neighboring destination canary");
        require(result->sourceAfterLoad == kParent + 8 &&
                    result->sourceAtEnd == kParent + 8 &&
                    result->destinationAtEnd == kChild + 8,
                "controlled memcpy repeated a committed load or advanced a pointer unexpectedly");
        require(result->rrbAtStore == 10 && result->rrbAfterCountedBranch == 9,
                "counted branch rotation did not occur exactly once at the final stage");
    }
    require(uninterrupted.childMempolicy == interrupted.childMempolicy &&
                uninterrupted.childNextQword == interrupted.childNextQword,
            "interrupted and uninterrupted task-field copies produced different bytes");
    require(staleRestartControl.childMempolicy == kPrefNodeFork &&
                staleRestartControl.sourceAtEnd == kParent + 16,
            "stale-RI control did not reproduce the R32 mempolicy overwrite mechanism");
}

} // namespace

int main() {
    try {
        testUserMaskFaultRestart();
        testRestartSlotsAndRefetch();
        testInterruptedAndUninterruptedMempolicyCopy();
        std::cout << "IA-64 interrupt restart and Linux memcpy regression passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "IA-64 interrupt restart regression failed: "
                  << error.what() << '\n';
        return 1;
    }
}
