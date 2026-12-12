#include "SPARC64ISAPlugin.h"
#include "VirtualMachine.h"
#include "ISAPluginRegistry.h"
#include "memory.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(NDEBUG)
#error "SPARC64 qualification assertions must remain enabled in every build type"
#endif

namespace {

using namespace ia64;

const std::array<uint32_t, 16> kExpectedWords = {
    0x01000000, 0x03048d14, 0x82106678, 0x84007fff, 0x80003fff,
    0x86084002, 0x8818c002, 0xa0204002, 0x8b28b001, 0x8d317001,
    0x0f200000, 0x8f29f020, 0x9139f03f, 0x9331f03f, 0x94022001,
    0x8929f000
};

void prepareFlatVM(VirtualMachine& vm, const std::vector<uint8_t>& bytes) {
    assert(vm.init());
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    // The current shared MMU is IA-64-specific. This fixture deliberately
    // qualifies the plugin's architectural fetch/execute path on flat memory.
    memory.GetMMU().SetEnabled(false);
    assert(vm.loadProgram(bytes.data(), bytes.size(), 0));
    vm.setEntryPoint(0);
}

std::vector<std::vector<uint8_t>> runFixture(const std::vector<uint8_t>& bytes,
                                             const std::string& instanceName) {
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, bytes);

    auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    assert(plugin != nullptr);
    assert(ISAPluginRegistry::instance().isRegistered("SPARC64"));
    auto& initialState = dynamic_cast<SPARC64ISAState&>(plugin->getState());
    assert(initialState.getPC() == 0 && initialState.getNPC() == 4);
    assert(initialState.getCWP() == 0 && initialState.getCCR() == 0);
    initialState.setCCR(0xa5); // Non-cc instructions must preserve both V9 CCR nibbles.
    vm.writeGR(0, 0, 0xfeedfaceULL);
    assert(vm.readGR(0, 0) == 0);

    std::vector<std::vector<uint8_t>> statesAfterStep;
    for (size_t instruction = 0; instruction < kExpectedWords.size(); ++instruction) {
        assert(vm.step());
        const auto& state = dynamic_cast<const SPARC64ISAState&>(plugin->getState());

        assert(state.getPC() == static_cast<uint64_t>((instruction + 1) * 4));
        assert(state.getNPC() == static_cast<uint64_t>((instruction + 2) * 4));
        assert(state.readRegister(0) == 0);
        assert(vm.readGR(0, 0) == state.readRegister(0));
        assert(state.getCCR() == 0xa5);

        switch (instruction) {
            case 1: assert(state.readRegister(1) == 0x12345000ULL); break;
            case 2: assert(state.readRegister(1) == 0x12345678ULL); break;
            case 3: assert(state.readRegister(2) == 0x12345677ULL); break;
            case 4: assert(state.readRegister(0) == 0); break;
            case 5: assert(state.readRegister(3) == 0x12345670ULL); break;
            case 6: assert(state.readRegister(4) == 7); break;
            case 7: assert(state.readRegister(16) == 1); break;
            case 8: assert(state.readRegister(5) == 0x2468aceeULL); break;
            case 9: assert(state.readRegister(6) == 0x12345677ULL); break;
            case 10: assert(state.readRegister(7) == 0x80000000ULL); break;
            case 11: assert(state.readRegister(7) == 0x8000000000000000ULL); break;
            case 12: assert(state.readRegister(8) == UINT64_MAX); break;
            case 13: assert(state.readRegister(9) == 1); break;
            case 14: assert(state.readRegister(10) == 0); break;
            case 15: assert(state.readRegister(4) == 0x8000000000000000ULL); break;
            default: break;
        }

        statesAfterStep.push_back(plugin->serialize_state());
        std::cout << instanceName << " step=" << std::dec << (instruction + 1)
                  << " word=0x" << std::hex << std::setw(8) << std::setfill('0')
                  << kExpectedWords[instruction] << " pc=0x" << std::setw(4) << state.getPC()
                  << " npc=0x" << std::setw(4) << state.getNPC()
                  << " g0=0x" << state.readRegister(0)
                  << " g1=0x" << state.readRegister(1)
                  << " g2=0x" << state.readRegister(2)
                  << " g3=0x" << state.readRegister(3)
                  << " g4=0x" << state.readRegister(4)
                  << " g5=0x" << state.readRegister(5)
                  << " g6=0x" << state.readRegister(6)
                  << " g7=0x" << state.readRegister(7)
                  << " o0=0x" << state.readRegister(8)
                  << " o1=0x" << state.readRegister(9)
                  << " o2=0x" << state.readRegister(10) << '\n';
    }

    assert(vm.getState() == VMState::RUNNING);
    return statesAfterStep;
}

uint32_t encodeFormat3(uint8_t op3, uint8_t rd, uint8_t rs1,
                       bool immediate, uint16_t operand) {
    return (2U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14) |
           (immediate ? (1U << 13) : 0U) |
           (immediate ? (operand & 0x1fffU) : (operand & 0x1fU));
}

uint32_t encodeLoadStore(uint8_t op3, uint8_t rd, uint8_t rs1) {
    return (3U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (static_cast<uint32_t>(op3) << 19) |
           (static_cast<uint32_t>(rs1) << 14);
}

std::vector<uint8_t> oneInstruction(uint32_t word) {
    return {
        static_cast<uint8_t>(word >> 24), static_cast<uint8_t>(word >> 16),
        static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word)
    };
}

void checkUnsupportedOrReserved(uint32_t word, bool expectedDecodeValidity,
                                const std::string& diagnosticPrefix) {
    const std::vector<uint8_t> bytes = oneInstruction(word);
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vm, bytes);

    auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    assert(plugin != nullptr);
    const ISADecodeResult decoded = plugin->decode(vm.getMemory());
    assert(decoded.valid == expectedDecodeValidity);

    assert(!vm.step());
    assert(vm.getState() == VMState::ERROR);
    const auto& state = dynamic_cast<const SPARC64ISAState&>(plugin->getState());
    assert(state.getPC() == 0);
    assert(state.getNPC() == 4);
    assert(plugin->lastDiagnostic().find(diagnosticPrefix) != std::string::npos);
}

void testReservedAndUnsupportedEncodings() {
    // MULX is a defined V9 instruction (Table 32), but is outside this profile.
    checkUnsupportedOrReserved(encodeFormat3(0x09, 1, 0, true, 2), true,
                               "Valid SPARC V9 instruction is unsupported");
    // ADDcc is recognized as valid but condition-code arithmetic is not implemented.
    checkUnsupportedOrReserved(encodeFormat3(0x10, 1, 0, true, 1), true,
                               "Valid SPARC V9 instruction is unsupported");
    // op3=0x19 and format-2 op2=7 are reserved by the V9 opcode maps.
    checkUnsupportedOrReserved(encodeFormat3(0x19, 0, 0, true, 0), false,
                               "Reserved or illegal SPARC V9 encoding");
    checkUnsupportedOrReserved(7U << 22, false,
                               "Reserved or illegal SPARC V9 encoding");
    // LDUBA (op3=0x11) is defined; LDFA's neighboring op3=0x31 is reserved.
    checkUnsupportedOrReserved(encodeLoadStore(0x11, 1, 0), true,
                               "Valid SPARC V9 instruction is unsupported");
    checkUnsupportedOrReserved(encodeLoadStore(0x31, 1, 0), false,
                               "Reserved or illegal SPARC V9 encoding");
}

void testRegisterWindowsAndSerialization() {
    SPARC64ISAState state;
    state.writeRegister(0, 0xfeedfaceULL);
    assert(state.readRegister(0) == 0);
    state.writeRegister(1, 0xfedcba9876543210ULL);
    assert(state.readRegister(1) == 0xfedcba9876543210ULL);

    state.writeRegister(8, 0x1122334455667788ULL); // window 0 %o0
    state.writeRegister(16, 0xa0);                 // window 0 %l0
    state.setCWP(1);
    assert(state.readRegister(24) == 0x1122334455667788ULL); // window 1 %i0
    assert(state.readRegister(16) == 0);                     // distinct %l0
    state.writeRegister(24, 0x8877665544332211ULL);
    state.writeRegister(16, 0xb0);
    state.setCWP(0);
    assert(state.readRegister(8) == 0x8877665544332211ULL);
    assert(state.readRegister(16) == 0xa0);

    state.setPCAndNPC(0x123456789abcdef0ULL, 0x123456789abcdef4ULL);
    state.setCCR(0xab);
    std::vector<uint8_t> encoded(state.getStateSize());
    state.serialize(encoded.data());
    SPARC64ISAState restored;
    restored.deserialize(encoded.data());
    assert(restored.toString() == state.toString());
    assert(restored.getCWP() == state.getCWP());
    assert(restored.getPC() == state.getPC());
    assert(restored.getNPC() == state.getNPC());
    assert(restored.getCCR() == 0xab);

    SPARC64ISAPlugin originalPlugin;
    originalPlugin.setState(state);
    const std::vector<uint8_t> pluginBytes = originalPlugin.serialize_state();
    SPARC64ISAPlugin restoredPlugin;
    assert(restoredPlugin.deserialize_state(pluginBytes));
    assert(restoredPlugin.serialize_state() == pluginBytes);
    std::vector<uint8_t> corruptBytes = pluginBytes;
    corruptBytes[0] ^= 0xffU;
    assert(!restoredPlugin.deserialize_state(corruptBytes));
    assert(restoredPlugin.serialize_state() == pluginBytes);
}

uint32_t encodeIlltrap(uint32_t constant) {
    return constant & 0x3fffffU;
}

std::vector<uint8_t> loadBytes(const std::string& path) {
    std::ifstream fixture(path, std::ios::binary);
    assert(fixture.good());
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(fixture)),
                                 std::istreambuf_iterator<char>());
}

uint32_t readWord(const std::vector<uint8_t>& bytes, size_t offset) {
    assert(offset + 4 <= bytes.size());
    return (static_cast<uint32_t>(bytes[offset]) << 24) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
           static_cast<uint32_t>(bytes[offset + 3]);
}

void restoreISAState(const SPARC64ISAPlugin& source, SPARC64ISAPlugin& target) {
    assert(target.deserialize_state(source.serialize_state()));
    assert(target.serialize_state() == source.serialize_state());
}

void testGlobalBanks() {
    SPARC64ISAState state;
    using Bank = SPARC64ISAState::GlobalBank;
    state.writeRegister(1, 0x1111);
    state.setPState(SPARC64ISAState::PStateAG);
    state.writeRegister(1, 0x2222);
    state.setPState(SPARC64ISAState::PStateIG);
    state.writeRegister(1, 0x3333);
    state.setPState(SPARC64ISAState::PStateMG);
    state.writeRegister(1, 0x4444);

    assert(state.readGlobalRegister(Bank::Primary, 1) == 0x1111);
    assert(state.readGlobalRegister(Bank::Alternate, 1) == 0x2222);
    assert(state.readGlobalRegister(Bank::Interrupt, 1) == 0x3333);
    assert(state.readGlobalRegister(Bank::MMU, 1) == 0x4444);
    state.setTBA(0x123456789abcdef0ULL);
    assert(state.getTBA() == (0x123456789abcdef0ULL & ~uint64_t{0x7fff}));
    for (const Bank bank : {Bank::Primary, Bank::Alternate, Bank::Interrupt, Bank::MMU}) {
        state.writeGlobalRegister(bank, 0, 0xfeedface);
        assert(state.readGlobalRegister(bank, 0) == 0);
    }
    std::vector<uint8_t> serialized(state.getStateSize());
    state.serialize(serialized.data());
    SPARC64ISAState restored;
    restored.deserialize(serialized.data());
    assert(restored.readGlobalRegister(Bank::Primary, 1) == 0x1111);
    assert(restored.readGlobalRegister(Bank::Alternate, 1) == 0x2222);
    assert(restored.readGlobalRegister(Bank::Interrupt, 1) == 0x3333);
    assert(restored.readGlobalRegister(Bank::MMU, 1) == 0x4444);
    assert(restored.getTBA() == state.getTBA());

    bool rejectedReservedBank = false;
    try {
        state.setPState(SPARC64ISAState::PStateAG | SPARC64ISAState::PStateIG);
    } catch (const std::invalid_argument&) {
        rejectedReservedBank = true;
    }
    assert(rejectedReservedBank);
}

std::vector<uint8_t> legacyStateBytes() {
    std::vector<uint8_t> bytes(1116, 0);
    size_t offset = 0;
    bytes[offset++] = 'S'; bytes[offset++] = '9';
    bytes[offset++] = 'S'; bytes[offset++] = 'T';
    bytes[offset++] = 0; bytes[offset++] = 0;
    bytes[offset++] = 0; bytes[offset++] = 1;
    bytes[offset++] = 2; // CWP
    bytes[offset++] = 0xa5; // CCR
    bytes[offset++] = 0; bytes[offset++] = 0;
    const auto putU64 = [&bytes, &offset](uint64_t value) {
        for (int shift = 56; shift >= 0; shift -= 8) {
            bytes[offset++] = static_cast<uint8_t>(value >> shift);
        }
    };
    putU64(0x1000);
    putU64(0x1004);
    for (size_t i = 0; i < 8; ++i) putU64(i == 1 ? 0x12345678 : 0);
    for (size_t i = 0; i < 128; ++i) putU64(i + 0x100);
    assert(offset == bytes.size());
    return bytes;
}

void testLegacyStateSerializationCompatibility() {
    const std::vector<uint8_t> legacy = legacyStateBytes();
    SPARC64ISAState restored;
    restored.deserialize(legacy.data());
    assert(restored.getTL() == 0);
    assert(restored.getTBA() == 0);
    assert(restored.getPState() == 0);
    assert(restored.getCWP() == 2);
    assert(restored.getCCR() == 0xa5);
    assert(restored.getPC() == 0x1000 && restored.getNPC() == 0x1004);
    assert(restored.readRegister(1) == 0x12345678);
    assert(restored.readGlobalRegister(SPARC64ISAState::GlobalBank::Alternate, 1) == 0);
    SPARC64ISAPlugin plugin;
    assert(plugin.deserialize_state(legacy));
    assert(plugin.serialize_state().size() == plugin.getState().getStateSize());
}

void testSynchronousTrapFixture(const std::string& path) {
    const std::vector<uint8_t> bytes = loadBytes(path);
    constexpr size_t kLevelOneVector = 0x200;
    constexpr size_t kNestedVector = 0x4200;
    assert(bytes.size() == kNestedVector + 8);
    assert(readWord(bytes, 0) == 0x01000000U); // nop
    assert(readWord(bytes, 4) == encodeIlltrap(1));
    assert(readWord(bytes, kLevelOneVector) == 0x01000000U); // handler nop
    assert(readWord(bytes, kLevelOneVector + 4) == encodeIlltrap(2));
    assert(readWord(bytes, kNestedVector) == 0x03048d14U); // sethi 0x48d14, %g1
    assert(readWord(bytes, kNestedVector + 4) == encodeIlltrap(3));

    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vmA, bytes);
    prepareFlatVM(vmB, bytes);
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(vmA.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(vmB.getISAPluginForCPU(0));
    assert(pluginA && pluginB);
    auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());

    for (SPARC64ISAPlugin* plugin : {pluginA, pluginB}) {
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.setTBA(0);
        state.setCWP(3);
        state.setCCR(0xa5);
        state.setASI(0x80);
        state.setPState(static_cast<uint16_t>(SPARC64ISAState::PStateTLE |
                                              (1U << 6) |
                                              SPARC64ISAState::PStateIE |
                                              SPARC64ISAState::PStateAM));
        state.writeRegister(1, 0xaabbccdd);
    }

    // First ordinary instruction retires at TL=0. Its state is restored into
    // an independent VM before both instances encounter ILLTRAP.
    assert(vmA.step() && vmB.step());
    assert(vmA.getCPU().didLastStepRetire() && vmB.getCPU().didLastStepRetire());
    stateB.writeRegister(2, 0xdeadbeef); // prove deserialization replaces target state
    restoreISAState(*pluginA, *pluginB);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(vmA.step() && vmB.step());
    assert(!vmA.getCPU().didLastStepRetire() && !vmB.getCPU().didLastStepRetire());
    assert(vmA.getState() == VMState::RUNNING && vmB.getState() == VMState::RUNNING);
    assert(stateA.getTL() == 1 && stateA.getPC() == kLevelOneVector && stateA.getNPC() == kLevelOneVector + 4);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    const auto& trap1 = stateA.getTrapStackEntry(1);
    assert(trap1.tpc == 4 && trap1.tnpc == 8 && trap1.tt == 0x10);
    const uint64_t expectedTState1 = (uint64_t{0xa5} << 32) | (uint64_t{0x80} << 24) |
        (uint64_t{SPARC64ISAState::PStateTLE | (1U << 6) |
                  SPARC64ISAState::PStateIE | SPARC64ISAState::PStateAM} << 8) | 3U;
    assert(trap1.tstate == expectedTState1);
    assert(stateA.getCWP() == 3);
    assert(stateA.getPState() == (SPARC64ISAState::PStateAG | SPARC64ISAState::PStatePriv |
                                  SPARC64ISAState::PStateTLE | SPARC64ISAState::PStateCLE |
                                  (1U << 6)));
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 1) == 0xaabbccdd);
    assert(stateA.readRegister(1) == 0); // trap selected the isolated alternate bank
    stateB.setCWP(6);
    restoreISAState(*pluginA, *pluginB); // round trip at TL=1

    // The ordinary handler executes a supported instruction, then faults again.
    assert(vmA.step() && vmB.step());
    assert(vmA.getCPU().didLastStepRetire());
    assert(stateA.getPC() == kLevelOneVector + 4 && stateA.getNPC() == kLevelOneVector + 8);
    assert(vmA.step() && vmB.step());
    assert(!vmA.getCPU().didLastStepRetire());
    assert(stateA.getTL() == 2 && stateA.getPC() == kNestedVector && stateA.getNPC() == kNestedVector + 4);
    assert(stateA.getTrapStackEntry(2).tpc == kLevelOneVector + 4);
    assert(stateA.getTrapStackEntry(2).tnpc == kLevelOneVector + 8);
    assert(stateA.getTrapStackEntry(2).tt == 0x10);
    assert(stateA.getTrapStackEntry(2).tstate ==
           ((uint64_t{0xa5} << 32) | (uint64_t{0x80} << 24) |
            (uint64_t{stateA.getPState()} << 8) | 3U));
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    stateB.writeRegister(1, 0xdeadbeef); // restore the nested alternate-bank value
    restoreISAState(*pluginA, *pluginB); // round trip at nested TL=2

    assert(vmA.step() && vmB.step()); // execute handler SETHI at nested vector
    assert(vmA.getCPU().didLastStepRetire());
    assert(stateA.readRegister(1) == 0x12345000);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 1) == 0xaabbccdd);
    assert(pluginA->serialize_state() == pluginB->serialize_state());

    // Keep taking the same precise exception from the nested handler until the
    // UltraSPARC-IIi MAXTL-1 -> MAXTL RED_state transition is reached.
    for (uint8_t level = 3; level <= SPARC64ISAState::MaxTrapLevel; ++level) {
        assert(vmA.step() && vmB.step()); // nested handler ILLTRAP
        assert(!vmA.getCPU().didLastStepRetire());
        assert(stateA.getTL() == level);
        assert(pluginA->serialize_state() == pluginB->serialize_state());
        if (level < SPARC64ISAState::MaxTrapLevel) {
            assert(stateA.getPC() == kNestedVector && stateA.getNPC() == kNestedVector + 4);
            assert(stateA.getTrapStackEntry(level).tpc == kNestedVector + 4);
            assert(vmA.step() && vmB.step()); // nested handler SETHI
            assert(vmA.getCPU().didLastStepRetire());
        }
    }

    const auto& redEntry = stateA.getTrapStackEntry(SPARC64ISAState::MaxTrapLevel);
    assert(redEntry.tpc == kNestedVector + 4 && redEntry.tnpc == kNestedVector + 8);
    assert(redEntry.tt == 0x10);
    assert(stateA.getTL() == SPARC64ISAState::MaxTrapLevel);
    assert((stateA.getPState() & SPARC64ISAState::PStateRED) != 0);
    assert(stateA.getPC() == 0xFFFFFFFFF0000040ULL);
    assert(stateA.getNPC() == 0xFFFFFFFFF0000044ULL);
    assert(pluginA->serialize_state() == pluginB->serialize_state());

    const std::vector<uint8_t> beforeUnsupportedBoundary = pluginA->serialize_state();
    assert(!pluginA->enterSynchronousTrap(0x10));
    assert(pluginA->serialize_state() == beforeUnsupportedBoundary);
    assert(pluginA->lastDiagnostic().find("error_state") != std::string::npos);
    bool rejectedTL6 = false;
    try {
        stateA.setTL(6);
    } catch (const std::out_of_range&) {
        rejectedTL6 = true;
    }
    assert(rejectedTL6);
    bool rejectedStackZero = false;
    try {
        stateA.getTrapStackEntry(0);
    } catch (const std::out_of_range&) {
        rejectedStackZero = true;
    }
    assert(rejectedStackZero);

    VirtualMachine malformedPCVM(64 * 1024, 1, "SPARC64");
    prepareFlatVM(malformedPCVM, bytes);
    auto* malformedPCPlugin = dynamic_cast<SPARC64ISAPlugin*>(malformedPCVM.getISAPluginForCPU(0));
    assert(malformedPCPlugin != nullptr);
    auto& malformedPCState = dynamic_cast<SPARC64ISAState&>(malformedPCPlugin->getState());
    malformedPCState.setPCAndNPC(2, 6);
    const std::vector<uint8_t> malformedStateBefore = malformedPCPlugin->serialize_state();
    assert(!malformedPCVM.step());
    assert(malformedPCVM.getState() == VMState::ERROR);
    assert(!malformedPCVM.getCPU().didLastStepRetire());
    assert(malformedPCPlugin->serialize_state() == malformedStateBefore);
    assert(malformedPCPlugin->lastDiagnostic().find("externally initialized VM state") != std::string::npos);
    assert(malformedPCPlugin->lastDiagnostic().find("mem_address_not_aligned") != std::string::npos);

    bool rejectedCheckpoint = false;
    try {
        (void)vmA.captureVMSnapshot();
    } catch (const std::runtime_error& error) {
        rejectedCheckpoint = std::string(error.what()).find("not supported for SPARC64") != std::string::npos;
    }
    assert(rejectedCheckpoint);
    const VMStateSnapshot unsupportedSnapshot{};
    assert(!vmA.restoreVMSnapshot(unsupportedSnapshot));
    bool rejectedLegacyState = false;
    try {
        (void)vmA.getCPUState();
    } catch (const std::logic_error& error) {
        rejectedLegacyState = std::string(error.what()).find("not IA-64 CPUState") != std::string::npos;
    }
    assert(rejectedLegacyState);

    // A subsequent guest trap at TL=MAXTL must enter error_state/WDR on this
    // CPU profile. The WDR transition is deferred, so the VM reports the
    // unsupported boundary without modifying trap state or counting retirement.
    stateA.setPCAndNPC(4, 8);
    const std::vector<uint8_t> stateBeforeMaxTLTrap = pluginA->serialize_state();
    assert(!vmA.step());
    assert(vmA.getState() == VMState::ERROR);
    assert(!vmA.getCPU().didLastStepRetire());
    assert(pluginA->serialize_state() == stateBeforeMaxTLTrap);
    assert(pluginA->lastDiagnostic().find("error_state") != std::string::npos);
    assert(pluginA->lastDiagnostic().find("WDR") != std::string::npos);

    std::cout << "SPARC64 ILLTRAP and nested traps qualified through VirtualMachine::step: "
              << "TL0->TL1->TL2->TL3->TL4->RED/TL5, two VMs, handler execution and state restore.\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--trap") {
        testGlobalBanks();
        testLegacyStateSerializationCompatibility();
        testSynchronousTrapFixture(argv[2]);
        return 0;
    }

    assert(argc == 2);
    std::ifstream fixture(argv[1], std::ios::binary);
    assert(fixture.good());
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(fixture)),
                                     std::istreambuf_iterator<char>());
    assert(bytes.size() == kExpectedWords.size() * 4);
    for (size_t i = 0; i < kExpectedWords.size(); ++i) {
        const size_t offset = i * 4;
        const uint32_t word = (static_cast<uint32_t>(bytes[offset]) << 24) |
                              (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
                              (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
                              static_cast<uint32_t>(bytes[offset + 3]);
        assert(word == kExpectedWords[i]);
    }

    testRegisterWindowsAndSerialization();
    testGlobalBanks();
    testLegacyStateSerializationCompatibility();
    const auto firstRun = runFixture(bytes, "vm-a");
    const auto secondRun = runFixture(bytes, "vm-b");
    assert(firstRun == secondRun);
    testReservedAndUnsupportedEncodings();
    std::cout << "SPARC64 qualification passed: " << std::dec << kExpectedWords.size()
              << " instructions, two independent VMs, window mapping, serialization "
                 "and invalid/unsupported diagnostics.\n";
    return 0;
}
