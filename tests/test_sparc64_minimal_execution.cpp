#include "SPARC64ISAPlugin.h"
#include "VirtualMachine.h"
#include "ISAPluginRegistry.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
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

uint32_t encodeJmpl(uint8_t rd, uint8_t rs1, bool immediate, uint16_t operand,
                    uint8_t reservedBits = 0) {
    return (2U << 30) | (static_cast<uint32_t>(rd) << 25) |
           (0x38U << 19) | (static_cast<uint32_t>(rs1) << 14) |
           (immediate ? (1U << 13) : 0U) |
           (immediate ? (operand & 0x1fffU)
                      : ((static_cast<uint32_t>(reservedBits) << 5) | (operand & 0x1fU)));
}

uint32_t encodeAddOr(uint8_t op3, uint8_t rd, uint8_t rs1,
                     bool immediate, uint16_t operand) {
    return encodeFormat3(op3, rd, rs1, immediate, operand);
}

uint32_t encodeRDPR(uint8_t rd, uint8_t selector, uint16_t reserved = 0) {
    return (2U << 30) | (static_cast<uint32_t>(rd) << 25) | (0x2aU << 19) |
           (static_cast<uint32_t>(selector) << 14) | (reserved & 0x3fffU);
}

uint32_t encodeWRPR(uint8_t selector, uint8_t rs1, bool immediate, uint16_t operand) {
    return encodeFormat3(0x32, selector, rs1, immediate, operand);
}

uint32_t encodeDoneRetry(uint8_t function, uint32_t reserved = 0) {
    return (2U << 30) | (static_cast<uint32_t>(function) << 25) |
           (0x3eU << 19) | (reserved & 0x7ffffU);
}

std::vector<uint8_t> wordBytes(uint32_t word) {
    return {
        static_cast<uint8_t>(word >> 24), static_cast<uint8_t>(word >> 16),
        static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word)
    };
}

void writeInstruction(Memory& memory, uint64_t address, uint32_t word) {
    const auto bytes = wordBytes(word);
    memory.Write(address, bytes.data(), bytes.size());
}

uint32_t readMemoryWord(const IMemory& memory, uint64_t address) {
    uint8_t bytes[4]{};
    memory.Read(address, bytes, sizeof(bytes));
    return (static_cast<uint32_t>(bytes[0]) << 24) |
           (static_cast<uint32_t>(bytes[1]) << 16) |
           (static_cast<uint32_t>(bytes[2]) << 8) |
           static_cast<uint32_t>(bytes[3]);
}

void prepareVMWithWords(VirtualMachine& vm, const std::map<uint64_t, uint32_t>& words) {
    assert(words.find(0) != words.end());
    prepareFlatVM(vm, wordBytes(words.at(0)));
    auto& memory = dynamic_cast<Memory&>(vm.getMemory());
    for (const auto& [address, word] : words) {
        if (address != 0) writeInstruction(memory, address, word);
    }
}

std::vector<uint8_t> loadFixture(const std::string& path) {
    std::ifstream fixture(path, std::ios::binary);
    assert(fixture.good());
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(fixture)),
                                 std::istreambuf_iterator<char>());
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
    const std::string decodeDiagnostic = plugin->lastDiagnostic();

    const auto& state = dynamic_cast<const SPARC64ISAState&>(plugin->getState());
    if (expectedDecodeValidity) {
        const bool stepped = vm.step();
        if (stepped) {
            const auto& after = dynamic_cast<const SPARC64ISAState&>(plugin->getState());
            std::cerr << "Unexpected retirement/trap for unsupported word 0x" << std::hex
                      << word << ": " << plugin->lastDiagnostic() << " TL="
                      << std::dec << static_cast<unsigned>(after.getTL()) << " PC=0x"
                      << std::hex << after.getPC() << " NPC=0x" << after.getNPC() << '\n';
        }
        assert(!stepped);
        assert(vm.getState() == VMState::ERROR);
        assert(state.getPC() == 0 && state.getNPC() == 4);
        assert(plugin->lastDiagnostic().find(diagnosticPrefix) != std::string::npos);
    } else {
        assert(decodeDiagnostic.find(diagnosticPrefix) != std::string::npos);
        assert(vm.step()); // architecturally illegal encodings enter illegal_instruction
        assert(vm.getState() == VMState::RUNNING);
        assert(!vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 1 && state.getPC() == 0x200 && state.getNPC() == 0x204);
        assert(state.getTrapStackEntry(1).tpc == 0);
        assert(state.getTrapStackEntry(1).tnpc == 4);
        assert(state.getTrapStackEntry(1).tt == 0x010);
    }
}

void testReservedAndUnsupportedEncodings() {
    // MULX is a defined V9 instruction (Table 32), but is outside this profile.
    checkUnsupportedOrReserved(encodeFormat3(0x09, 1, 0, true, 2), true,
                               "Valid SPARC V9 instruction is unsupported");
    // ADDC is recognized as valid and remains outside the implemented subset.
    checkUnsupportedOrReserved(encodeFormat3(0x08, 1, 0, true, 1), true,
                               "Valid SPARC V9 instruction is unsupported");
    // op3=0x19 and format-2 op2=7 are reserved by the V9 opcode maps.
    checkUnsupportedOrReserved(encodeFormat3(0x19, 0, 0, true, 0), false,
                               "Reserved or illegal SPARC V9 encoding");
    checkUnsupportedOrReserved(7U << 22, false,
                               "Reserved or illegal SPARC V9 encoding");
    // LDUBA now follows the ASI privilege path (qualified in Phase 8);
    // LDFA's neighboring op3=0x31 remains reserved.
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

void prepareVMWithImage(VirtualMachine& vm, const std::string& path) {
    const std::vector<uint8_t> bytes = loadBytes(path);
    prepareFlatVM(vm, bytes);
}

SPARC64ISAPlugin& sparcPlugin(VirtualMachine& vm) {
    auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    assert(plugin != nullptr);
    return *plugin;
}

SPARC64ISAState& sparcState(SPARC64ISAPlugin& plugin) {
    auto* state = dynamic_cast<SPARC64ISAState*>(&plugin.getState());
    assert(state != nullptr);
    return *state;
}

uint64_t packTState(uint8_t ccr, uint8_t asi, uint16_t pstate, uint8_t cwp) {
    return (static_cast<uint64_t>(ccr) << 32) |
           (static_cast<uint64_t>(asi) << 24) |
           (static_cast<uint64_t>(pstate) << 8) | cwp;
}

void stepPair(VirtualMachine& vmA, VirtualMachine& vmB,
              SPARC64ISAPlugin& pluginA, SPARC64ISAPlugin& pluginB,
              bool retired) {
    assert(vmA.step() && vmB.step());
    assert(vmA.getCPU().didLastStepRetire() == retired);
    assert(vmB.getCPU().didLastStepRetire() == retired);
    assert(pluginA.serialize_state() == pluginB.serialize_state());
    static size_t pairedStep = 0;
    const auto& state = sparcState(pluginA);
    const auto flags = std::cout.flags();
    const auto fill = std::cout.fill();
    std::cout << "[paired-step " << ++pairedStep << "] retired=" << retired
              << " PC=0x" << std::hex << state.getPC()
              << " nPC=0x" << state.getNPC() << " TL=" << std::dec
              << static_cast<unsigned>(state.getTL()) << " PSTATE=0x" << std::hex
              << state.getPState() << " CWP=" << std::dec
              << static_cast<unsigned>(state.getCWP()) << " CCR=0x" << std::hex
              << static_cast<unsigned>(state.getCCR()) << " ASI=0x"
              << static_cast<unsigned>(state.getASI());
    if (state.getTL() != 0) {
        const auto& entry = state.getTrapStackEntry(state.getTL());
        std::cout << " TT=0x" << entry.tt << " TPC=0x" << entry.tpc
                  << " TNPC=0x" << entry.tnpc;
    }
    std::cout << '\n';
    std::cout.flags(flags);
    std::cout.fill(fill);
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

void testJmplForwardFixture(const std::string& path) {
    const auto bytes = loadFixture(path);
    assert(bytes.size() == 16);
    assert(readWord(bytes, 0) == encodeJmpl(2, 1, false, 0));
    assert(readWord(bytes, 4) == encodeAddOr(0x02, 3, 2, false, 0));

    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vmA, bytes);
    prepareFlatVM(vmB, bytes);
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(vmA.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(vmB.getISAPluginForCPU(0));
    assert(pluginA && pluginB);
    auto& state = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
    for (SPARC64ISAState* initial : {&state, &stateB}) {
        initial->writeRegister(1, 12); // register-indirect target
        initial->writeRegister(2, 0xfeedfaceULL);
        initial->writeRegister(4, 0xcafebabedeadbeefULL);
    }

    assert(vmA.step() && vmB.step());
    assert(vmA.getCPU().didLastStepRetire() && vmB.getCPU().didLastStepRetire());
    assert(vmA.getCPUContext(0)->instructionsExecuted == 1);
    assert(state.getPC() == 4 && state.getNPC() == 12);
    assert(state.readRegister(2) == 0); // link is original PC, not PC+4/PC+8
    assert(pluginA->serialize_state() == pluginB->serialize_state());

    assert(vmA.step() && vmB.step()); // delay slot reads the newly written link register
    assert(state.getPC() == 12 && state.getNPC() == 16);
    assert(state.readRegister(3) == 0);
    assert(state.readRegister(4) == 0xcafebabedeadbeefULL); // address 8 was skipped
    assert(pluginA->serialize_state() == pluginB->serialize_state());

    assert(vmA.step() && vmB.step()); // genuine target instruction at address 12
    assert(state.getPC() == 16 && state.getNPC() == 20);
    assert(state.readRegister(4) == 2);
    assert(vmA.getCPUContext(0)->instructionsExecuted == 3);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    std::cout << "JMPL forward trace: 0/4 -> 4/12 -> 12/16 -> 16/20; "
                 "link=0, delay observed link, sequential 8 skipped; two VMs matched.\n";
}

void testJmplLeafCallFixture(const std::string& path) {
    const auto bytes = loadFixture(path);
    assert(bytes.size() == 28);
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareFlatVM(vmA, bytes);
    prepareFlatVM(vmB, bytes);
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(vmA.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(vmB.getISAPluginForCPU(0));
    assert(pluginA && pluginB);
    auto& state = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
    for (SPARC64ISAState* initial : {&state, &stateB}) {
        initial->writeRegister(1, 16);
        initial->writeRegister(4, 0x4444);
        initial->writeRegister(5, 0x5555);
        initial->writeRegister(6, 0x6666);
        initial->writeRegister(7, 0x7777);
    }

    assert(vmA.step() && vmB.step()); // jmpl %g1, %o7
    assert(state.getPC() == 4 && state.getNPC() == 16);
    assert(state.readRegister(15) == 0);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(vmA.step() && vmB.step()); // call delay slot sees %o7 == original JMPL PC
    assert(state.getPC() == 16 && state.getNPC() == 20);
    assert(state.readRegister(4) == 0);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(vmA.step() && vmB.step()); // leaf body
    assert(state.getPC() == 20 && state.getNPC() == 24);
    assert(state.readRegister(5) == 1);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(vmA.step() && vmB.step()); // jmpl %o7+8, %g0
    assert(state.getPC() == 24 && state.getNPC() == 8);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(vmA.step() && vmB.step()); // return delay slot
    assert(state.getPC() == 8 && state.getNPC() == 12);
    assert(state.readRegister(6) == 0x66);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    assert(vmA.step() && vmB.step()); // instruction following the call's delay slot
    assert(state.getPC() == 12 && state.getNPC() == 16);
    assert(state.readRegister(7) == 0x77);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    std::cout << "JMPL leaf call/return trace: call link=0, target=16, return=%o7+8=8; "
                 "both delay slots executed once; two VMs matched.\n";
}

void testJmplNonsequentialAndBackwardTransfers() {
    // SPARC V9 defines control-transfer couples. The pair itself must be
    // interpreted through the architectural PC/nPC progression: the second
    // JMPL is the first delay slot, then the first target is the second delay
    // slot before the second target is entered.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {
            {0, encodeJmpl(2, 1, false, 0)},
            {4, encodeJmpl(3, 3, true, 0)}, // DCTI in the first JMPL delay slot
            {0x20, encodeAddOr(0x00, 4, 0, true, 0x20)},
            {0x30, encodeAddOr(0x00, 5, 0, true, 0x30)}
        });
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.writeRegister(1, 0x20);
        state.writeRegister(3, 0x30); // second JMPL aliases rd=rs1
        assert(vm.step());
        assert(state.getPC() == 4 && state.getNPC() == 0x20);
        assert(vm.step());
        assert(state.readRegister(3) == 4);
        assert(state.getPC() == 0x20 && state.getNPC() == 0x30);
        assert(vm.step()); // first JMPL target is the second delay slot
        assert(state.readRegister(4) == 0x20);
        assert(state.getPC() == 0x30 && state.getNPC() == 0x34);
        assert(vm.step());
        assert(state.readRegister(5) == 0x30);
        std::cout << "JMPL DCTI couple trace: 0/4 -> 4/0x20 -> 0x20/0x30 -> "
                     "0x30/0x34; both delay slots followed PC/nPC state.\n";
    }

    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {
            {0, encodeJmpl(2, 1, false, 0)},
            {24, encodeAddOr(0x00, 4, 0, true, 1)},
            {32, encodeAddOr(0x00, 5, 4, true, 2)}
        });
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.writeRegister(1, 32);
        state.setPCAndNPC(0, 24); // incoming nPC is deliberately nonsequential
        assert(vm.step());
        assert(state.getPC() == 24 && state.getNPC() == 32);
        assert(vm.step());
        assert(state.getPC() == 32 && state.getNPC() == 36);
        assert(state.readRegister(4) == 1);
        assert(vm.step());
        assert(state.getPC() == 36 && state.getNPC() == 40);
        assert(state.readRegister(5) == 3);
        std::cout << "JMPL nonsequential nPC trace: 0/24 -> 24/32 -> 32/36 -> 36/40.\n";
    }

    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {
            {0, 0x01000000U},
            {4, encodeAddOr(0x00, 5, 0, true, 2)},
            {16, encodeJmpl(0, 1, true, 0)},
            {20, encodeAddOr(0x00, 6, 0, true, 1)}
        });
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.writeRegister(1, 4);
        state.setPCAndNPC(16, 20);
        assert(vm.step());
        assert(state.getPC() == 20 && state.getNPC() == 4);
        assert(vm.step());
        assert(state.getPC() == 4 && state.getNPC() == 8);
        assert(state.readRegister(6) == 1);
        assert(vm.step());
        assert(state.getPC() == 8 && state.getNPC() == 12);
        assert(state.readRegister(5) == 2);
        std::cout << "JMPL backward trace: 16/20 -> 20/4 -> 4/8 -> 8/12.\n";
    }
}

void testJmplOperandFormsAliasesAndWindowMapping() {
    constexpr uint64_t target = 0x100;
    for (int32_t immediate : {0, 1, -1, 4095, -4096}) {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(6, 5, true,
                                               static_cast<uint16_t>(immediate))}});
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.writeRegister(5, target - static_cast<uint64_t>(static_cast<int64_t>(immediate)));
        assert(vm.step());
        assert(state.getPC() == 4 && state.getNPC() == target);
        assert(state.readRegister(6) == 0);
    }

    // Source aliases are exercised exhaustively across all 32 x 32 x 32
    // rd/rs1/rs2 field combinations using the production decoder and handler.
    // End-to-end VM fixtures above and below independently cover representative
    // combinations, delay slots, and trap delivery.
    Memory memory(64 * 1024, false);
    SPARC64ISAState base;
    for (size_t reg = 1; reg < 32; ++reg) {
        base.writeRegister(reg, 0x100 + static_cast<uint64_t>(reg) * 4);
    }
    SPARC64ISAPlugin plugin;
    for (uint8_t rd = 0; rd < 32; ++rd) {
        for (uint8_t rs1 = 0; rs1 < 32; ++rs1) {
            for (uint8_t rs2 = 0; rs2 < 32; ++rs2) {
                plugin.setState(base);
                const uint64_t expectedTarget = base.readRegister(rs1) + base.readRegister(rs2);
                writeInstruction(memory, 0, encodeJmpl(rd, rs1, false, rs2));
                const ISADecodeResult decoded = plugin.decode(memory);
                assert(decoded.valid);
                assert(decoded.disassembly.find("jmpl") != std::string::npos ||
                       decoded.disassembly.find("jmp") == 0 ||
                       decoded.disassembly == "ret" || decoded.disassembly == "retl");
                assert(plugin.execute(memory, decoded) == ISAExecutionResult::CONTINUE);
                const auto& state = dynamic_cast<const SPARC64ISAState&>(plugin.getState());
                assert(state.getPC() == 4 && state.getNPC() == expectedTarget);
                assert(state.readRegister(rd) == 0);
            }
        }
    }

    // Reserved bits 12:5 in the register form are unspecified by V9's
    // reserved-field rule. This profile ignores them; they are not reclassified
    // as an architecturally illegal instruction.
    plugin.setState(base);
    writeInstruction(memory, 0, encodeJmpl(3, 1, false, 2, 0xff));
    const auto reservedFields = plugin.decode(memory);
    assert(reservedFields.valid);
    assert(plugin.execute(memory, reservedFields) == ISAExecutionResult::CONTINUE);
    assert(dynamic_cast<const SPARC64ISAState&>(plugin.getState()).getNPC() ==
           base.readRegister(1) + base.readRegister(2));

    for (uint8_t cwp : {uint8_t{0}, uint8_t{3}, uint8_t{7}}) {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(24, 8, true, 0)}});
        auto* vmPlugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(vmPlugin->getState());
        state.setCWP(cwp);
        state.writeRegister(8, target); // %o0 in current window
        state.writeRegister(24, 0x1122334455667788ULL); // overlapping %i0 sentinel
        assert(vm.step());
        assert(state.getCWP() == cwp);
        assert(state.getPC() == 4 && state.getNPC() == target);
        assert(state.readRegister(24) == 0); // destination receives original PC
        state.setCWP(static_cast<uint8_t>((cwp + SPARC64ISAState::WindowCount - 1U) %
                                          SPARC64ISAState::WindowCount));
        assert(state.readRegister(8) == 0); // prior window's %o0 was the destination
    }

    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(2, 1, false, 0)},
                                {4, encodeAddOr(0x02, 4, 2, false, 0)},
                                {0x20, encodeAddOr(0x00, 5, 0, true, 7)}});
        auto* vmPlugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(vmPlugin->getState());
        state.setPState(SPARC64ISAState::PStateAM);
        state.setPCAndNPC(0x0000000100000000ULL, 0x0000000100000004ULL);
        state.writeRegister(1, 0xfeed000000000020ULL);
        assert(vm.step());
        assert(state.getPC() == 0x0000000100000004ULL);
        assert(state.getNPC() == 0xfeed000000000020ULL);
        assert(state.readRegister(2) == 0); // IIi AM zeros high link bits
        assert(vm.step()); // fetch high PC through the low 32-bit memory address
        assert(state.getPC() == 0xfeed000000000020ULL);
        assert(state.getNPC() == 0xfeed000000000024ULL);
        assert(state.readRegister(4) == 0);
        assert(vm.step()); // target fetch is masked to 0x20
        assert(state.readRegister(5) == 7);
    }

    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(3, 1, false, 2)}});
        auto* vmPlugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(vmPlugin->getState());
        state.writeRegister(1, std::numeric_limits<uint64_t>::max());
        state.writeRegister(2, 5);
        assert(vm.step());
        assert(state.getNPC() == 4); // unsigned effective-address wraparound
    }

    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(0, 1, true, 0)}});
        auto* vmPlugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(vmPlugin->getState());
        state.writeRegister(1, 0x20);
        assert(vm.step());
        assert(state.readRegister(0) == 0);
        assert(state.getPC() == 4 && state.getNPC() == 0x20);
    }

    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(3, 4, true, 0)}});
        auto* vmPlugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(vmPlugin->getState());
        state.writeRegister(4, 0x0000080000000000ULL);
        const auto before = vmPlugin->serialize_state();
        assert(!vm.step());
        assert(vm.getState() == VMState::ERROR);
        assert(vmPlugin->serialize_state() == before);
        assert(vmPlugin->lastDiagnostic().find("VA hole") != std::string::npos);
    }

    std::cout << "JMPL operands: both forms, simm13 0/+1/-1/+4095/-4096, all 32768 "
                 "register-field triples, %g0, windows CWP0/3/7, AM=0/1 and wraparound.\n";
}

void testAlignmentExceptionCase(uint64_t pc, uint64_t npc, uint8_t tl,
                                uint8_t cwp, uint8_t rd, uint8_t residue,
                                bool immediate, bool activeTrap) {
    const uint16_t trapPState = activeTrap
        ? static_cast<uint16_t>(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG |
                                SPARC64ISAState::PStateTLE)
        : 0;
    const uint8_t source = immediate ? rd : ((rd == 1) ? 1 : 3);
    const uint8_t other = 2;
    const uint32_t jmpl = immediate
        ? encodeJmpl(rd, source, true, 0)
        : encodeJmpl(rd, source, false, other);
    std::map<uint64_t, uint32_t> words = {
        {0, jmpl}, {4, encodeAddOr(0x00, 7, 0, true, 1)},
        {pc, jmpl}, {npc, encodeAddOr(0x00, 7, 0, true, 1)},
        {0x680, encodeAddOr(0x00, 6, 0, true, 0x55)},
        {0x4680, encodeAddOr(0x00, 6, 0, true, 0x55)}
    };
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(vm, words);
    auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
    assert(plugin);
    auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
    state.setPCAndNPC(pc, npc);
    state.setCWP(cwp);
    if (activeTrap) {
        state.setPState(trapPState);
        state.saveTrapEntry(1, 0x1110, 0x1120, 0x1130, 0x10);
        state.setTL(tl);
    }

    uint64_t target = 0;
    if (immediate) {
        const uint64_t sentinel = 0x1122334455667700ULL + residue;
        state.writeRegister(source, sentinel);
        state.writeRegister(rd, sentinel); // rd==rs1, including all residues
        target = sentinel;
    } else {
        state.writeRegister(source, 0x200);
        const uint64_t rhs = (rd == other)
            ? (0x1122334455667700ULL + residue)
            : residue;
        state.writeRegister(other, rhs);
        if (rd == source) state.writeRegister(rd, 0x200);
        if (rd != source && rd != other) state.writeRegister(rd, 0xa1b2c3d4e5f60718ULL);
        target = uint64_t{0x200} + rhs;
    }
    assert((target & 3U) == residue);
    const uint64_t destinationSentinel = state.readRegister(rd);
    state.setCCR(0xa5);
    state.setASI(0x80);

    const auto cyclesBefore = vm.getCyclesExecuted();
    std::cout << "alignment case residue=" << std::dec << static_cast<unsigned>(residue)
              << " form=" << (immediate ? "simm13" : "register")
              << " rd=" << static_cast<unsigned>(rd) << " target=0x" << std::hex << target
              << " pc/npc=0x" << pc << "/0x" << npc << '\n';
    const ISADecodeResult alignmentDecode = plugin->decode(vm.getMemory());
    std::cout << "  encoded=0x" << std::hex << readMemoryWord(vm.getMemory(), pc)
              << " decode=" << alignmentDecode.disassembly
              << " rs1=0x" << state.readRegister(source)
              << " rs2=0x" << state.readRegister(other) << '\n';
    assert(vm.step()); // a guest-generated fault transfers to the existing trap path
    assert(vm.getCPU().didLastStepRetire() == false);
    assert(vm.getCPUContext(0)->instructionsExecuted == 0);
    assert(vm.getCyclesExecuted() == cyclesBefore + 1);
    assert(vm.getState() == VMState::RUNNING);
    assert(state.getTL() == static_cast<uint8_t>(tl + 1U));
    assert(state.getCWP() == cwp);
    const auto& entry = state.getTrapStackEntry(static_cast<size_t>(tl + 1U));
    assert(entry.tpc == pc && entry.tnpc == npc && entry.tt == 0x34);
    assert(entry.tstate == ((uint64_t{0xa5} << 32) | (uint64_t{0x80} << 24) |
                            (uint64_t{trapPState} << 8) | cwp));
    if (rd < 8) {
        assert(state.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, rd) ==
               destinationSentinel);
    } else {
        assert(state.readRegister(rd) == destinationSentinel);
    }
    assert(state.getPState() & SPARC64ISAState::PStateAG);
    const uint64_t expectedVector = (tl == 0 ? 0 : 0x4000) | 0x680;
    assert(state.getPC() == expectedVector && state.getNPC() == expectedVector + 4);
    assert(state.readRegister(7) == 0); // neither delay-slot nor target side effect ran
    std::cout << "Alignment trap trace: residue=" << std::dec
              << static_cast<unsigned>(residue) << " form="
              << (immediate ? "simm13" : "register") << " TL="
              << static_cast<unsigned>(tl) << "->"
              << static_cast<unsigned>(tl + 1U) << " TPC/TNPC=0x" << std::hex
              << entry.tpc << "/0x" << entry.tnpc << " TT=0x" << entry.tt
              << " destination retained; slot/target suppressed.\n";
}

void testPreciseAlignmentTraps() {
    for (uint8_t residue = 1; residue <= 3; ++residue) {
        testAlignmentExceptionCase(0, 4, 0, 0, residue == 1 ? 1 :
                                   (residue == 2 ? 2 : 16), residue, false, false);
        testAlignmentExceptionCase(0, 4, 0, 3, 1, residue, true, false);
    }

    // Active TL1, an already populated lower trap frame, and an input-window
    // destination demonstrate nested entry without corrupting the old entry.
    {
        const uint64_t pc = 0x1000;
        const uint64_t npc = 0x1004;
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(24, 1, false, 2)},
                                {pc, encodeJmpl(24, 1, false, 2)},
                                {npc, encodeAddOr(0x00, 7, 0, true, 1)},
                                {0x4680, encodeAddOr(0x00, 6, 0, true, 0x55)}});
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.setPCAndNPC(pc, npc);
        state.setCWP(5);
        state.setPState(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG |
                        SPARC64ISAState::PStateTLE);
        state.setTL(1);
        state.saveTrapEntry(1, 0x1110, 0x1120, 0x1130, 0x10);
        state.writeRegister(1, 0x200);
        state.writeRegister(2, 0x101); // target 0x301, residue 1
        state.writeRegister(24, 0xdeadbeefcafef00dULL);
        assert(vm.step());
        assert(!vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 2 && state.getCWP() == 5);
        assert(state.getTrapStackEntry(1).tpc == 0x1110);
        assert(state.getTrapStackEntry(1).tnpc == 0x1120);
        assert(state.getTrapStackEntry(1).tt == 0x10);
        assert(state.getTrapStackEntry(2).tpc == pc);
        assert(state.getTrapStackEntry(2).tnpc == npc);
        assert(state.getTrapStackEntry(2).tt == 0x34);
        assert(state.readRegister(24) == 0xdeadbeefcafef00dULL);
        assert(state.getPC() == 0x4680 && state.getNPC() == 0x4684);
        assert(vm.step()); // actual supported nested trap handler instruction
        assert(state.readRegister(6) == 0x55);
        std::cout << "Nested alignment handler trace: TL1->TL2, vector=0x4680, "
                     "handler wrote %g6=0x55.\n";
    }

    // TL4->TL5 alignment delivery uses the accepted RED-state entry path.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(1, 1, true, 0)}});
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.setCWP(2);
        state.setPState(SPARC64ISAState::PStatePriv);
        state.setTL(4);
        state.writeRegister(1, 0x123456789abcdef1ULL);
        const uint64_t sentinel = state.readRegister(1);
        assert(vm.step());
        assert(!vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 5 && (state.getPState() & SPARC64ISAState::PStateRED));
        assert(state.getTrapStackEntry(5).tpc == 0);
        assert(state.getTrapStackEntry(5).tnpc == 4);
        assert(state.getTrapStackEntry(5).tt == 0x34);
        assert(state.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 1) == sentinel);
        assert(state.getPC() == 0xFFFFFFFFF0000040ULL);
        assert(state.getNPC() == 0xFFFFFFFFF0000044ULL);
        std::cout << "TL4 alignment trace: TPC/TNPC=0/4 TT=0x34, TL5 RED vector="
                     "0xfffffffff0000040.\n";
    }

    // Unsupported MAXTL and already-RED boundaries must fail before a JMPL
    // link write, trap-stack write, or PC/nPC change.
    for (bool red : {false, true}) {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(3, 1, true, 0)}});
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.setTL(red ? 0 : SPARC64ISAState::MaxTrapLevel);
        if (red) state.setPState(SPARC64ISAState::PStateRED);
        state.writeRegister(1, 0x301);
        state.writeRegister(3, 0xfeedfacecafebeefULL);
        const auto before = plugin->serialize_state();
        assert(!vm.step());
        assert(vm.getState() == VMState::ERROR);
        assert(!vm.getCPU().didLastStepRetire());
        assert(plugin->serialize_state() == before);
    }

    // In AM=1, IIi stores low 32-bit TPC/TNPC values on a synchronous trap.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeJmpl(3, 1, true, 0)}});
        auto* plugin = dynamic_cast<SPARC64ISAPlugin*>(vm.getISAPluginForCPU(0));
        auto& state = dynamic_cast<SPARC64ISAState&>(plugin->getState());
        state.setPState(SPARC64ISAState::PStateAM);
        state.setPCAndNPC(0x100000000ULL, 0x100000004ULL);
        state.writeRegister(1, 0x100000003ULL);
        assert(vm.step());
        const auto& entry = state.getTrapStackEntry(1);
        assert(entry.tpc == 0 && entry.tnpc == 4 && entry.tt == 0x34);
    }

    std::cout << "JMPL alignment: register/immediate residues 1/2/3, precise TT=0x34, "
                 "TL0/TL1/TL4 delivery, preserved destinations, delay suppression and handler run.\n";
}

void testJmplSerializationAndDelaySlotException() {
    // Restore a pending JMPL through the plugin-state format, then execute a
    // normal delay slot and target in both VMs and compare ISA state at each
    // boundary. This is deliberately not a full VM checkpoint test.
    {
        const std::map<uint64_t, uint32_t> words = {
            {0, 0x01000000U}, // loader entry stub; execution begins at 0x100 below
            {0x100, encodeJmpl(2, 1, false, 3)},
            {0x104, encodeAddOr(0x02, 4, 2, false, 0)},
            {0x120, encodeAddOr(0x00, 5, 0, true, 0x66)}
        };
        VirtualMachine vmA(64 * 1024, 1, "SPARC64");
        VirtualMachine vmB(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vmA, words);
        prepareVMWithWords(vmB, words);
        auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(vmA.getISAPluginForCPU(0));
        auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(vmB.getISAPluginForCPU(0));
        assert(pluginA && pluginB);
        auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
        auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
        for (SPARC64ISAState* state : {&stateA, &stateB}) {
            state->setPCAndNPC(0x100, 0x104);
            state->setCWP(3);
            state->setCCR(0xa5);
            state->setASI(0x80);
            state->setPState(SPARC64ISAState::PStateAM);
            state->writeRegister(1, 0x120);
            state->writeRegister(2, 0x2222);
            state->writeRegister(4, 0x4444);
            state->writeRegister(5, 0x5555);
        }

        assert(vmA.step()); // JMPL retires; the normal delay slot is pending
        assert(stateA.getPC() == 0x104 && stateA.getNPC() == 0x120);
        assert(stateA.readRegister(2) == 0x100);
        restoreISAState(*pluginA, *pluginB);
        assert(pluginA->serialize_state() == pluginB->serialize_state());
        for (int step = 0; step < 2; ++step) {
            assert(vmA.step() && vmB.step());
            assert(pluginA->serialize_state() == pluginB->serialize_state());
        }
        assert(stateA.getPC() == 0x124 && stateA.getNPC() == 0x128);
        assert(stateA.readRegister(4) == 0x100); // delay slot observed the link
        assert(stateA.readRegister(5) == 0x66); // target executed after restoration
        assert(stateB.readRegister(4) == 0x100 && stateB.readRegister(5) == 0x66);
        std::cout << "Serialized normal continuation: restored PC/nPC=0x104/0x120, "
                     "delay saw link=0x100, target ran; two VMs matched each step.\n";
    }

    const std::map<uint64_t, uint32_t> words = {
        {0, encodeJmpl(1, 2, true, 0x20)},
        {4, encodeIlltrap(0x123)},
        {0x20, encodeAddOr(0x00, 4, 0, true, 0x66)},
        {0x200, encodeAddOr(0x00, 5, 0, true, 0x77)}
    };
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(vmA, words);
    prepareVMWithWords(vmB, words);
    auto* pluginA = dynamic_cast<SPARC64ISAPlugin*>(vmA.getISAPluginForCPU(0));
    auto* pluginB = dynamic_cast<SPARC64ISAPlugin*>(vmB.getISAPluginForCPU(0));
    auto& stateA = dynamic_cast<SPARC64ISAState&>(pluginA->getState());
    auto& stateB = dynamic_cast<SPARC64ISAState&>(pluginB->getState());
    for (SPARC64ISAState* state : {&stateA, &stateB}) {
        state->setCWP(3);
        state->setCCR(0xa5);
        state->setPState(SPARC64ISAState::PStateAM);
        state->writeRegister(2, 0);
        state->writeRegister(4, 0x4444);
        state->writeRegister(5, 0x5555);
    }

    assert(vmA.step()); // JMPL retires; the delay-slot ILLTRAP remains pending
    assert(vmA.getCPU().didLastStepRetire());
    assert(stateA.getPC() == 4 && stateA.getNPC() == 0x20);
    assert(stateA.readRegister(1) == 0);
    assert(stateA.getCWP() == 3 && stateA.getCCR() == 0xa5);
    const auto afterJump = pluginA->serialize_state();
    stateB.writeRegister(1, 0xdeadbeef);
    stateB.setCCR(0);
    restoreISAState(*pluginA, *pluginB); // plugin state only, not a VM checkpoint
    assert(pluginB->serialize_state() == afterJump);

    assert(vmA.step() && vmB.step()); // ILLTRAP in the delayed slot
    assert(!vmA.getCPU().didLastStepRetire() && !vmB.getCPU().didLastStepRetire());
    assert(stateA.getTrapStackEntry(1).tpc == 4);
    assert(stateA.getTrapStackEntry(1).tnpc == 0x20);
    assert(stateA.getTrapStackEntry(1).tt == 0x10);
    assert(stateA.readRegister(1) == 0); // original JMPL link remains committed
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 4) == 0x4444);
    // The trap switches PSTATE.AG, so inspect the interrupted global bank.
    // The target instruction has not run.
    assert(stateA.getPC() == 0x200 && stateA.getNPC() == 0x204);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    std::cout << "Delay-slot ILLTRAP trace: TPC/TNPC=0x4/0x20 TT=0x10, link retained, "
                 "handler PC/nPC=0x200/0x204.\n";

    assert(vmA.step() && vmB.step()); // genuine handler execution after restore
    assert(stateA.readRegister(5) == 0x77);
    assert(stateA.getPC() == 0x204 && stateA.getNPC() == 0x208);
    assert(pluginA->serialize_state() == pluginB->serialize_state());
    std::cout << "Serialized delayed state resumed: PC/nPC=4/0x20, slot ILLTRAP saved "
                 "TPC/TNPC=4/0x20, retained link, then executed handler.\n";
}

void testPrivilegedStateReadsAndEncoding() {
    const uint16_t savedPState = static_cast<uint16_t>(
        SPARC64ISAState::PStateAM | SPARC64ISAState::PStateMG |
        SPARC64ISAState::PStateTLE);
    const uint64_t savedTState = packTState(0xde, 0x91, savedPState, 5);
    const uint64_t rawSavedTState = savedTState | (uint64_t{1} << 50);
    const std::map<uint64_t, uint32_t> words = {
        {0, encodeRDPR(1, 0, 0x3fff)},
        {4, encodeRDPR(2, 1)},
        {8, encodeRDPR(3, 2)},
        {12, encodeRDPR(4, 3)},
        {16, encodeRDPR(5, 7)},
        {20, encodeRDPR(6, 6)},
        {24, encodeRDPR(7, 9)},
        {28, encodeRDPR(0, 0)},
    };
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(vm, words);
    auto& plugin = sparcPlugin(vm);
    auto& state = sparcState(plugin);
    state.setTL(2);
    state.setCWP(6);
    state.setCCR(0x89);
    state.setASI(0xa4);
    state.setPState(static_cast<uint16_t>(SPARC64ISAState::PStatePriv |
                                           SPARC64ISAState::PStateAG));
    state.saveTrapEntry(2, 0x000006789abcdef0ULL, 0x000006789abcdf10ULL,
                        rawSavedTState, 0x1ab);

    assert(plugin.disassemble(vm.getMemory(), 0) == "rdpr %tpc, %g1");
    auto decoded = plugin.decode(vm.getMemory());
    assert(decoded.valid); // erratum 77 allows reserved RDPR bits to be ignored
    const std::array<uint64_t, 7> expected = {
        0x000006789abcdef0ULL, 0x000006789abcdf10ULL, savedTState,
        0x1ab, 2, state.getPState(), 6
    };
    for (size_t index = 0; index < expected.size(); ++index) {
        assert(vm.step());
        assert(vm.getCPU().didLastStepRetire());
        assert(state.readRegister(index + 1) == expected[index]);
    }
    assert(vm.step()); // RDPR to %g0 reads the active TPC and suppresses the write
    assert(state.readRegister(0) == 0);
    assert(state.getPC() == 0x20 && state.getNPC() == 0x24);

    Memory disassemblyMemory(64 * 1024, false);
    SPARC64ISAPlugin disassembler;
    writeInstruction(disassemblyMemory, 0, encodeWRPR(1, 2, false, 3));
    assert(disassembler.disassemble(disassemblyMemory, 0) == "wrpr %g2, %g3, %tnpc");
    writeInstruction(disassemblyMemory, 0, encodeWRPR(2, 1, true, 0x1fff));
    assert(disassembler.disassemble(disassemblyMemory, 0) == "wrpr %g1, -1, %tstate");
    writeInstruction(disassemblyMemory, 0, encodeDoneRetry(0));
    assert(disassembler.disassemble(disassemblyMemory, 0) == "done");
    writeInstruction(disassemblyMemory, 0, encodeDoneRetry(1));
    assert(disassembler.disassemble(disassemblyMemory, 0) == "retry");
    std::cout << "RDPR trace: TL2 TPC/TNPC/TSTATE/TT/TL/PSTATE/CWP read with full-width "
                 "destinations; reserved read bits ignored and %g0 suppressed.\n";
}

void qualifyTrapPriority(uint32_t word, uint16_t initialPState, uint8_t initialTL,
                         uint16_t expectedTT) {
    const uint64_t vector = (initialTL == 0 ? 0 : 0x4000) |
                            (static_cast<uint64_t>(expectedTT) << 5);
    const std::map<uint64_t, uint32_t> words = {
        {0, word},
        {0x200, encodeAddOr(0x00, 4, 0, true, 0x10)},
        {0x220, encodeAddOr(0x00, 4, 0, true, 0x11)},
        {0x4200, encodeAddOr(0x00, 4, 0, true, 0x10)},
        {0x4220, encodeAddOr(0x00, 4, 0, true, 0x11)},
    };
    VirtualMachine vm(64 * 1024, 1, "SPARC64");
    prepareVMWithWords(vm, words);
    auto& plugin = sparcPlugin(vm);
    auto& state = sparcState(plugin);
    state.setPState(initialPState);
    state.setTL(initialTL);
    if (initialTL != 0) {
        state.saveTrapEntry(initialTL, 0x100, 0x104,
                            packTState(0x5a, 0x80, initialPState, 2), 0x10);
    }
    state.writeRegister(1, 0xfeedfacecafebeefULL);
    const auto oldBank = state.activeGlobalBank();
    assert(vm.step());
    assert(!vm.getCPU().didLastStepRetire());
    assert(vm.getCPUContext(0)->instructionsExecuted == 0);
    assert(state.getTL() == initialTL + 1);
    const auto& entry = state.getTrapStackEntry(initialTL + 1);
    assert(entry.tpc == 0 && entry.tnpc == 4 && entry.tt == expectedTT);
    assert(state.readGlobalRegister(oldBank, 1) == 0xfeedfacecafebeefULL);
    assert(state.getPC() == vector && state.getNPC() == vector + 4);
    assert(vm.step()); // vector instruction is executed by the guest
    assert(vm.getCPU().didLastStepRetire());
    assert(state.readRegister(4) == expectedTT);
}

void testPrivilegedOpcodePriorityAndBoundaries() {
    const uint16_t privileged = SPARC64ISAState::PStatePriv;
    qualifyTrapPriority(encodeRDPR(1, 0), 0, 0, 0x11);
    qualifyTrapPriority(encodeRDPR(1, 0), privileged, 0, 0x10);
    qualifyTrapPriority(encodeRDPR(1, 16), 0, 1, 0x11);
    qualifyTrapPriority(encodeRDPR(1, 16), privileged, 1, 0x10);
    qualifyTrapPriority(encodeDoneRetry(0), 0, 0, 0x11);
    qualifyTrapPriority(encodeDoneRetry(0), privileged, 0, 0x10);
    qualifyTrapPriority(encodeDoneRetry(1), privileged, 0, 0x10);
    qualifyTrapPriority(encodeDoneRetry(2), 0, 1, 0x11);
    qualifyTrapPriority(encodeDoneRetry(2, 0x7ffff), privileged, 1, 0x10);
    qualifyTrapPriority(encodeWRPR(2, 1, false, 2), 0, 0, 0x11);
    qualifyTrapPriority(encodeWRPR(2, 1, false, 2), privileged, 0, 0x10);
    qualifyTrapPriority(encodeWRPR(15, 1, false, 2), privileged, 1, 0x10);

    // A valid, privileged selector outside this phase is diagnosed without a
    // fabricated zero result or a trap-stack mutation.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeRDPR(1, 5)}}); // %tba is valid but deferred
        auto& plugin = sparcPlugin(vm);
        auto& state = sparcState(plugin);
        state.setTL(1);
        state.setPState(privileged);
        state.saveTrapEntry(1, 0, 4, packTState(0, 0, privileged, 0), 0x10);
        const auto before = plugin.serialize_state();
        assert(!vm.step());
        assert(vm.getState() == VMState::ERROR);
        assert(plugin.serialize_state() == before);
        assert(!vm.getCPU().didLastStepRetire());
    }

    // WRPR applies rs1 XOR sign-extended simm13, then masks TPC/TNPC's
    // nonwritable alignment bits. This path only reads back the chosen value.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeWRPR(1, 0, true, 0x1fff)},
                                {4, encodeRDPR(1, 1)}});
        auto& state = sparcState(sparcPlugin(vm));
        state.setTL(1);
        state.setPState(privileged);
        state.saveTrapEntry(1, 0x100, 0x104, packTState(0, 0, privileged, 0), 0x10);
        assert(vm.step());
        assert(vm.getCPU().didLastStepRetire());
        assert(state.getTrapStackEntry(1).tnpc == UINT64_C(0xfffffffffffffffc));
        assert(vm.step());
        assert(state.readRegister(1) == UINT64_C(0xfffffffffffffffc));
    }

    // Reserved DONE/RETRY function words remain distinguishable from valid
    // returns, while nonzero reserved low bits of DONE are ignored per erratum 77.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeDoneRetry(0, 0x7ffff)}});
        auto& plugin = sparcPlugin(vm);
        auto& state = sparcState(plugin);
        state.setTL(1);
        state.setPState(privileged);
        state.saveTrapEntry(1, 0x100, 0x104, packTState(0x81, 0xfe, 0, 7), 0x10);
        assert(plugin.decode(vm.getMemory()).valid);
        assert(plugin.disassemble(vm.getMemory(), 0) == "done");
        assert(vm.step());
        assert(vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 0 && state.getPC() == 0x104 && state.getNPC() == 0x108);
    }
    std::cout << "Privileged-opcode priority: TT=0x11 precedes reserved/TL=0 illegal "
                 "TT=0x10; valid deferred selectors diagnose; RDPR/WRPR/DONE fields qualified.\n";
}

void testGuestDoneFixture(const std::string& directory) {
    const std::string path = directory + "/phase3_done.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setCWP(2);
        state->setCCR(0xa5);
        state->setASI(0x80);
        state->setPState(0); // original instruction is nonprivileged
        state->writeRegister(15, 0xfeed); // %o7 in the active window
    }

    assert(vmA.step()); // ILLTRAP enters TL1 but does not retire
    assert(!vmA.getCPU().didLastStepRetire());
    assert(vmA.getCPUContext(0)->instructionsExecuted == 0);
    const auto& entry = stateA.getTrapStackEntry(1);
    assert(entry.tpc == 0 && entry.tnpc == 4 && entry.tt == 0x10);
    assert(entry.tstate == packTState(0xa5, 0x80, 0, 2));
    assert(stateA.getTL() == 1 && stateA.getPC() == 0x200 && stateA.getNPC() == 0x204);
    restoreISAState(pluginA, pluginB); // restore while a real trap is active
    std::cout << "DONE fixture trap: PC/nPC=0/4 TT=0x10 -> TL1 vector=0x200; "
                 "faulting instruction not retired.\n";

    const std::array<uint64_t, 5> savedReads = {0, 4, entry.tstate, 0x10, 1};
    for (size_t index = 0; index < savedReads.size(); ++index) {
        stepPair(vmA, vmB, pluginA, pluginB, true);
        assert(stateA.readRegister(index + 10) == savedReads[index]);
        std::cout << "DONE fixture handler step=" << index + 1
                  << " pc=0x" << std::hex << stateA.getPC()
                  << " npc=0x" << stateA.getNPC() << " tl=" << std::dec
                  << static_cast<unsigned>(stateA.getTL()) << " read=0x" << std::hex
                  << savedReads[index] << '\n';
    }
    restoreISAState(pluginA, pluginB); // restore the active frame immediately before DONE
    stepPair(vmA, vmB, pluginA, pluginB, true); // DONE is not delayed
    assert(stateA.getTL() == 0 && stateA.getPC() == 4 && stateA.getNPC() == 8);
    assert(stateA.getCCR() == 0xa5 && stateA.getASI() == 0x80 && stateA.getCWP() == 2);
    assert(stateA.getPState() == 0);
    assert(stateA.readRegister(15) == 0xfeed);
    restoreISAState(pluginA, pluginB); // serialize/restore immediately after DONE
    std::cout << "DONE fixture return: handler successor skipped; PC/nPC=4/8 TL0; "
                 "restored CCR/ASI/PSTATE/CWP.\n";
    stepPair(vmA, vmB, pluginA, pluginB, true);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 1) == 0x11);
    assert(stateA.getPC() == 8 && stateA.getNPC() == 12);
    stepPair(vmA, vmB, pluginA, pluginB, true);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 2) == 0x12);
    assert(vmA.getCPUContext(0)->instructionsExecuted == 8); // trap did not count
    std::cout << "DONE fixture resumed guest: PC/nPC=4/8 then 8/12; primary g1/g2=0x11/0x12.\n";
}

void testCorrectedRetryFixture(const std::string& directory) {
    const std::string path = directory + "/phase3_retry_repair.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setCWP(3);
        state->setPState(0);
        state->writeRegister(8, 0xfeedfacecafebeefULL); // JMPL link stays untouched on fault
        state->writeRegister(16, 0x301); // windowed %l0, unaligned target
        state->writeRegister(17, 0);
        state->writeRegister(18, 0);
    }

    assert(vmA.step());
    assert(!vmA.getCPU().didLastStepRetire());
    assert(vmA.getCPUContext(0)->instructionsExecuted == 0);
    const auto& entry = stateA.getTrapStackEntry(1);
    assert(entry.tpc == 0 && entry.tnpc == 4 && entry.tt == 0x34);
    assert(stateA.readRegister(8) == 0xfeedfacecafebeefULL);
    assert(stateA.readRegister(17) == 0 && stateA.readRegister(18) == 0);
    assert(stateA.getPC() == 0x680 && stateA.getNPC() == 0x684);
    restoreISAState(pluginA, pluginB);
    std::cout << "RETRY repair trap: JMPL target=0x301 TT=0x34 TPC/TNPC=0/4; "
                 "link/delay slot unchanged.\n";

    stepPair(vmA, vmB, pluginA, pluginB, true); // guest handler repairs %l0
    assert(stateA.readRegister(16) == 0x304);
    restoreISAState(pluginA, pluginB); // preserve the guest repair immediately before RETRY
    stepPair(vmA, vmB, pluginA, pluginB, true); // RETRY returns to the original JMPL
    assert(stateA.getTL() == 0 && stateA.getPC() == 0 && stateA.getNPC() == 4);
    assert(stateA.readRegister(8) == 0xfeedfacecafebeefULL);
    assert(stateA.readRegister(17) == 0 && stateA.readRegister(18) == 0);
    assert(stateA.readRegister(6) == 0);
    restoreISAState(pluginA, pluginB); // continue one VM uninterrupted, restore the other after RETRY
    std::cout << "RETRY repair return: TL1->TL0 PC/nPC=0/4; guest changed %l0 to 0x304.\n";

    stepPair(vmA, vmB, pluginA, pluginB, true); // corrected JMPL now retires
    assert(stateA.getPC() == 4 && stateA.getNPC() == 0x304);
    assert(stateA.readRegister(8) == 0); // original instruction PC becomes the link
    assert(vmA.getCPUContext(0)->instructionsExecuted == 3);
    stepPair(vmA, vmB, pluginA, pluginB, true); // the delayed slot executes once
    assert(stateA.readRegister(17) == 1 && stateA.getPC() == 0x304);
    stepPair(vmA, vmB, pluginA, pluginB, true); // aligned target executes
    assert(stateA.readRegister(18) == 1 && stateA.getPC() == 0x308);
    std::cout << "RETRY repair resumed: JMPL link=0; slot %l1=1 once; target %l2=1; TL0.\n";
}

void testUncorrectedRetryFixture(const std::string& directory) {
    const std::string path = directory + "/phase3_retry_repeat.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setCWP(1);
        state->setPState(0);
        state->writeRegister(8, 0xabcddcba);
        state->writeRegister(16, 0x301);
    }

    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        stepPair(vmA, vmB, pluginA, pluginB, false); // same misaligned JMPL faults
        const auto& entry = stateA.getTrapStackEntry(1);
        assert(stateA.getTL() == 1 && entry.tt == 0x34);
        assert(entry.tpc == 0 && entry.tnpc == 4);
        assert(stateA.readRegister(8) == 0xabcddcba);
        assert(stateA.readRegister(17) == 0 && stateA.readRegister(18) == 0);
        restoreISAState(pluginA, pluginB); // state round-trip between RETRY and the next bounded fault
        if (attempt == 0) restoreISAState(pluginA, pluginB);
        std::cout << "RETRY repeat attempt=" << attempt + 1 << " TL="
                  << static_cast<unsigned>(stateA.getTL()) << " TT=0x34 TPC/TNPC=0/4\n";
        stepPair(vmA, vmB, pluginA, pluginB, true); // no repair; handler executes RETRY
        assert(stateA.getTL() == 0 && stateA.getPC() == 0 && stateA.getNPC() == 4);
        assert(stateA.readRegister(8) == 0xabcddcba);
        assert(stateA.readRegister(17) == 0 && stateA.readRegister(18) == 0);
    }
    assert(vmA.getCPUContext(0)->instructionsExecuted == 3);
    assert(vmA.getCyclesExecuted() == 6);
    assert(stateA.getTL() == 0);
    std::cout << "RETRY repeat bounded: three unchanged JMPL faults, three returns, no level leak or side effect.\n";
}

void testDoneAfterDelaySlotException(const std::string& directory) {
    const std::string path = directory + "/phase3_delay_done.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setPState(0);
        state->writeRegister(1, 0x20);
        state->writeRegister(8, 0xfeed);
        state->writeRegister(5, 0);
        state->writeRegister(6, 0);
    }

    stepPair(vmA, vmB, pluginA, pluginB, true); // JMPL commits link and pending target
    assert(stateA.getPC() == 4 && stateA.getNPC() == 0x20 && stateA.readRegister(8) == 0);
    stepPair(vmA, vmB, pluginA, pluginB, false); // delay-slot ILLTRAP
    const auto& entry = stateA.getTrapStackEntry(1);
    assert(entry.tpc == 4 && entry.tnpc == 0x20 && entry.tt == 0x10);
    assert(stateA.readRegister(8) == 0);
    restoreISAState(pluginA, pluginB);
    std::cout << "Delay-slot DONE trap: committed link=0; TPC/TNPC=4/0x20 TT=0x10.\n";

    stepPair(vmA, vmB, pluginA, pluginB, true); // DONE skips its handler successor
    assert(stateA.getTL() == 0 && stateA.getPC() == 0x20 && stateA.getNPC() == 0x24);
    assert(stateA.readRegister(6) == 0);
    restoreISAState(pluginA, pluginB); // restore the post-DONE pending-target continuation
    stepPair(vmA, vmB, pluginA, pluginB, true); // pending target runs once, jump not re-executed
    assert(stateA.readRegister(5) == 1 && stateA.readRegister(8) == 0);
    assert(stateA.getPC() == 0x24 && stateA.getNPC() == 0x28);
    std::cout << "Delay-slot DONE resumed pending target at 0x20/0x24 exactly once; handler successor skipped.\n";
}

void testRetryAfterDelaySlotException(const std::string& directory) {
    const std::string path = directory + "/phase3_delay_retry.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setPState(0);
        state->writeRegister(1, 0x20);
        state->writeRegister(5, 0);
        state->writeRegister(6, 0);
        state->writeRegister(8, 0xfeed);
    }

    stepPair(vmA, vmB, pluginA, pluginB, true); // JMPL commits link and pending target
    assert(stateA.getPC() == 4 && stateA.getNPC() == 0x20);
    assert(stateA.readRegister(8) == 0);
    stepPair(vmA, vmB, pluginA, pluginB, false); // delayed ILLTRAP
    const auto firstTrap = stateA.getTrapStackEntry(1);
    assert(firstTrap.tpc == 4 && firstTrap.tnpc == 0x20 && firstTrap.tt == 0x10);
    assert(stateA.getTL() == 1 && stateA.readRegister(5) == 0);
    restoreISAState(pluginA, pluginB);
    std::cout << "Delay-slot RETRY trap: TPC/TNPC=4/0x20 TT=0x10; committed link preserved.\n";

    stepPair(vmA, vmB, pluginA, pluginB, true); // RETRY has no handler delay slot
    assert(stateA.getTL() == 0 && stateA.getPC() == 4 && stateA.getNPC() == 0x20);
    assert(stateA.readRegister(6) == 0);
    restoreISAState(pluginA, pluginB); // restore the exact nonsequential pair before it faults again
    stepPair(vmA, vmB, pluginA, pluginB, false); // same slot exception is genuinely repeated
    const auto repeatedTrap = stateA.getTrapStackEntry(1);
    assert(stateA.getTL() == 1 && repeatedTrap.tpc == 4 && repeatedTrap.tnpc == 0x20);
    assert(repeatedTrap.tt == firstTrap.tt && repeatedTrap.tstate == firstTrap.tstate);
    assert(stateA.readRegister(8) == 0 && stateA.readRegister(5) == 0);
    assert(vmA.getCPUContext(0)->instructionsExecuted == 2); // JMPL and RETRY only
    std::cout << "Delay-slot RETRY reproduced TT=0x10 at TPC/TNPC=4/0x20; "
                 "no jump replay or delay-slot side effect.\n";
}

void testGuestModifiedReturnContext(const std::string& directory) {
    const std::string path = directory + "/phase3_modify_context.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    const uint16_t originalPState = SPARC64ISAState::PStateAM;
    const uint64_t originalTState = packTState(0xa5, 0x80, originalPState, 2);
    const uint16_t restoredPState = static_cast<uint16_t>(
        SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAM |
        SPARC64ISAState::PStateIG);
    const uint64_t modifiedTState = packTState(0x5a, 0xe3, restoredPState, 5);
    const uint64_t tstateOperand2 = 0x55;
    const uint64_t tstateOperand1 = (modifiedTState ^ tstateOperand2) |
                                    (uint64_t{1} << 50);
    for (auto* state : {&stateA, &stateB}) {
        state->setCWP(2);
        state->setCCR(0xa5);
        state->setASI(0x80);
        state->setPState(originalPState);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::Alternate, 2, 0x24);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::Alternate, 3, 0x04);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::Alternate, 5, tstateOperand1);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::Alternate, 6, tstateOperand2);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::Interrupt, 5, 0x3333);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 5, 0x1111);
        state->writeGlobalRegister(SPARC64ISAState::GlobalBank::MMU, 5, 0x4444);
        state->writeRegister(16, 10); // window 2 local, deliberately distinct
        state->writeRegister(17, 0);
        state->setCWP(5);
        state->writeRegister(16, 10); // restored window 5 must be selected
        state->writeRegister(17, 0);
        state->setCWP(2);
    }

    stepPair(vmA, vmB, pluginA, pluginB, false); // enter the actual guest trap
    assert(stateA.getTrapStackEntry(1).tstate == originalTState);
    restoreISAState(pluginA, pluginB);
    for (unsigned step = 0; step < 7; ++step) {
        stepPair(vmA, vmB, pluginA, pluginB, true);
        if (step == 1) assert(stateA.getTrapStackEntry(1).tpc == 0x300);
        if (step == 2) assert(stateA.readGlobalRegister(
            SPARC64ISAState::GlobalBank::Alternate, 4) == 0x300);
        if (step == 3) assert(stateA.getTrapStackEntry(1).tnpc == 0x20);
        if (step == 4) assert(stateA.readGlobalRegister(
            SPARC64ISAState::GlobalBank::Alternate, 7) == 0x20);
        if (step == 5) {
            assert(stateA.getTrapStackEntry(1).tstate == modifiedTState);
            // WRPR changed only the saved frame; all live trap state stays put.
            assert(stateA.getPState() == (SPARC64ISAState::PStatePriv |
                                          SPARC64ISAState::PStateAG));
            assert(stateA.getCWP() == 2 && stateA.getCCR() == 0xa5 &&
                   stateA.getASI() == 0x80);
        }
        if (step == 6) assert(stateA.readRegister(8) == modifiedTState);
    }

    restoreISAState(pluginA, pluginB); // restore guest-edited TPC/TNPC/TSTATE immediately before DONE
    stepPair(vmA, vmB, pluginA, pluginB, true); // genuine DONE reads the edited frame
    assert(stateA.getTL() == 0 && stateA.getPC() == 0x20 && stateA.getNPC() == 0x24);
    assert(stateA.getCCR() == 0x5a && stateA.getASI() == 0xe3);
    assert(stateA.getPState() == restoredPState && stateA.getCWP() == 5);
    assert(stateA.readRegister(20) == 0);
    restoreISAState(pluginA, pluginB); // modified-context return serialization round-trip
    std::cout << "Modified context: WRPR changed TPC=0x300, TNPC=0x20 and TSTATE; "
                 "RDPR readback matched, live state stayed unchanged until DONE.\n";
    stepPair(vmA, vmB, pluginA, pluginB, true);
    assert(stateA.readRegister(17) == 11); // local register selected by restored CWP=5
    stepPair(vmA, vmB, pluginA, pluginB, true);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Interrupt, 5) == 1);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Primary, 5) == 0x1111);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::Alternate, 5) == tstateOperand1);
    assert(stateA.readGlobalRegister(SPARC64ISAState::GlobalBank::MMU, 5) == 0x4444);
    std::cout << "Modified context resumed: CWP5 window used; interrupt globals selected; "
                 "unrelated banks retained their sentinels.\n";
}

void testNestedGuestTrapReturns(const std::string& directory) {
    const std::string path = directory + "/phase3_nested_done.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setCWP(2);
        state->setCCR(0x96);
        state->setASI(0x87);
        state->setPState(0);
        state->writeRegister(16, 0);
        state->writeRegister(17, 0);
        state->writeRegister(18, 0);
        state->writeRegister(19, 0);
        state->writeRegister(15, 0);
    }

    stepPair(vmA, vmB, pluginA, pluginB, false); // outer TL1
    const SPARC64TrapStackEntry outer = stateA.getTrapStackEntry(1);
    assert(outer.tpc == 0 && outer.tnpc == 4 && outer.tt == 0x10);
    stepPair(vmA, vmB, pluginA, pluginB, true); // outer handler begins
    const uint16_t outerHandlerPState = stateA.getPState();
    const uint8_t outerHandlerCWP = stateA.getCWP();
    const uint8_t outerHandlerCCR = stateA.getCCR();
    const uint8_t outerHandlerASI = stateA.getASI();
    stepPair(vmA, vmB, pluginA, pluginB, false); // nested TL2 ILLTRAP
    const SPARC64TrapStackEntry inner = stateA.getTrapStackEntry(2);
    assert(inner.tpc == 0x204 && inner.tnpc == 0x208 && inner.tt == 0x10);
    assert(stateA.getTL() == 2 && stateA.getPC() == 0x4200);
    assert(stateA.getTrapStackEntry(1).tpc == outer.tpc &&
           stateA.getTrapStackEntry(1).tnpc == outer.tnpc &&
           stateA.getTrapStackEntry(1).tstate == outer.tstate);
    restoreISAState(pluginA, pluginB);
    std::cout << "Nested entry: TL1 outer TPC/TNPC=0/4; TL2 inner=0x204/0x208.\n";

    stepPair(vmA, vmB, pluginA, pluginB, true); // inner handler executes
    restoreISAState(pluginA, pluginB); // restore nested frame immediately before DONE
    stepPair(vmA, vmB, pluginA, pluginB, true); // inner DONE returns to outer handler
    assert(stateA.getTL() == 1 && stateA.getPC() == 0x208 && stateA.getNPC() == 0x20c);
    assert(stateA.getPState() == outerHandlerPState && stateA.getCWP() == outerHandlerCWP);
    assert(stateA.getCCR() == outerHandlerCCR && stateA.getASI() == outerHandlerASI);
    assert(stateA.getTrapStackEntry(1).tpc == outer.tpc &&
           stateA.getTrapStackEntry(1).tnpc == outer.tnpc &&
           stateA.getTrapStackEntry(1).tstate == outer.tstate);
    assert(stateA.getTrapStackEntry(2).tpc == inner.tpc &&
           stateA.getTrapStackEntry(2).tnpc == inner.tnpc);
    assert(stateA.readRegister(19) == 0); // instruction after inner DONE was skipped
    restoreISAState(pluginA, pluginB); // resume outer handler from restored TL1 state
    stepPair(vmA, vmB, pluginA, pluginB, true); // resumed outer handler
    assert(stateA.readRegister(17) == 1);
    restoreISAState(pluginA, pluginB); // restore outer TL1 frame immediately before DONE
    stepPair(vmA, vmB, pluginA, pluginB, true); // outer DONE to original guest
    assert(stateA.getTL() == 0 && stateA.getPC() == 4 && stateA.getNPC() == 8);
    assert(stateA.getCCR() == 0x96 && stateA.getASI() == 0x87 && stateA.getCWP() == 2);
    assert(stateA.getPState() == 0);
    assert(stateA.readRegister(15) == 0);
    restoreISAState(pluginA, pluginB); // serialize/restore immediately after outer DONE
    stepPair(vmA, vmB, pluginA, pluginB, true);
    assert(stateA.readRegister(1) == 1);
    assert(stateA.readRegister(16) == 1 && stateA.readRegister(18) == 1);
    std::cout << "Nested DONE return: TL2->TL1 PC/nPC=0x208/0x20c; TL1->TL0=4/8; "
                 "both frames preserved and both handler successors skipped.\n";
}

void testNestedGuestRetryReturn(const std::string& directory) {
    const std::string path = directory + "/phase3_nested_retry.bin";
    VirtualMachine vmA(64 * 1024, 1, "SPARC64");
    VirtualMachine vmB(64 * 1024, 1, "SPARC64");
    prepareVMWithImage(vmA, path);
    prepareVMWithImage(vmB, path);
    auto& pluginA = sparcPlugin(vmA);
    auto& pluginB = sparcPlugin(vmB);
    auto& stateA = sparcState(pluginA);
    auto& stateB = sparcState(pluginB);
    for (auto* state : {&stateA, &stateB}) {
        state->setCWP(3);
        state->setCCR(0x96);
        state->setASI(0x87);
        state->setPState(0);
        state->writeRegister(16, 0x301); // shared local survives the global-bank switch
        state->writeRegister(17, 0);
        state->writeRegister(18, 0);
        state->writeRegister(19, 0);
        state->writeRegister(15, 0);
    }

    stepPair(vmA, vmB, pluginA, pluginB, false); // outer TL1
    const auto outer = stateA.getTrapStackEntry(1);
    assert(outer.tpc == 0 && outer.tnpc == 4 && outer.tt == 0x10);
    stepPair(vmA, vmB, pluginA, pluginB, false); // unaligned JMPL traps at TL2
    const auto inner = stateA.getTrapStackEntry(2);
    assert(stateA.getTL() == 2 && inner.tpc == 0x200 && inner.tnpc == 0x204);
    assert(inner.tt == 0x34 && stateA.readRegister(8) == 0);
    assert(stateA.getPC() == 0x4680 && stateA.readRegister(17) == 0);
    restoreISAState(pluginA, pluginB);
    std::cout << "Nested RETRY entry: outer TL1=0/4; inner TL2=0x200/0x204 TT=0x34.\n";

    stepPair(vmA, vmB, pluginA, pluginB, true); // nested guest repair
    assert(stateA.readRegister(16) == 0x304);
    restoreISAState(pluginA, pluginB); // save the corrected outer handler before inner RETRY
    stepPair(vmA, vmB, pluginA, pluginB, true); // RETRY inner JMPL
    assert(stateA.getTL() == 1 && stateA.getPC() == 0x200 && stateA.getNPC() == 0x204);
    assert(stateA.getTrapStackEntry(1).tpc == outer.tpc &&
           stateA.getTrapStackEntry(1).tnpc == outer.tnpc &&
           stateA.getTrapStackEntry(1).tstate == outer.tstate);
    assert(stateA.readRegister(19) == 0);
    restoreISAState(pluginA, pluginB); // restore TL1 just before retrying the fixed JMPL
    stepPair(vmA, vmB, pluginA, pluginB, true); // corrected JMPL
    assert(stateA.getPC() == 0x204 && stateA.getNPC() == 0x304);
    assert(stateA.readRegister(8) == 0x200);
    stepPair(vmA, vmB, pluginA, pluginB, true); // original JMPL delay slot
    assert(stateA.readRegister(17) == 1 && stateA.getPC() == 0x304);
    stepPair(vmA, vmB, pluginA, pluginB, true); // corrected target
    assert(stateA.readRegister(18) == 1);
    assert(stateA.getPC() == 0x308 && stateA.getNPC() == 0x30c);
    restoreISAState(pluginA, pluginB); // restore outer TL1 immediately before DONE
    stepPair(vmA, vmB, pluginA, pluginB, true); // outer DONE
    assert(stateA.getTL() == 0 && stateA.getPC() == 4 && stateA.getNPC() == 8);
    assert(stateA.getCCR() == 0x96 && stateA.getASI() == 0x87 && stateA.getCWP() == 3);
    assert(stateA.getPState() == 0 && stateA.readRegister(15) == 0);
    assert(stateA.readRegister(19) == 0);
    restoreISAState(pluginA, pluginB); // serialize/restore immediately after nested outer DONE
    stepPair(vmA, vmB, pluginA, pluginB, true); // resumed original guest
    assert(stateA.readRegister(1) == 1);
    std::cout << "Nested RETRY return: TL2->TL1 resumes corrected JMPL; slot and target ran "
                 "once; TL1 DONE restores original TL0 context.\n";
}

void testCWPGlobalBankAndPStateRestoration(const std::string& directory) {
    const std::string path = directory + "/phase3_state_restore.bin";
    const std::array<uint16_t, 4> bankBits = {
        0, SPARC64ISAState::PStateAG,
        SPARC64ISAState::PStateIG, SPARC64ISAState::PStateMG
    };
    const std::array<SPARC64ISAState::GlobalBank, 4> banks = {
        SPARC64ISAState::GlobalBank::Primary,
        SPARC64ISAState::GlobalBank::Alternate,
        SPARC64ISAState::GlobalBank::Interrupt,
        SPARC64ISAState::GlobalBank::MMU
    };
    for (uint8_t cwp = 0; cwp < SPARC64ISAState::WindowCount; ++cwp) {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithImage(vm, path);
        auto& state = sparcState(sparcPlugin(vm));
        const uint16_t pstate = static_cast<uint16_t>(bankBits[cwp % 4] |
            (cwp % 2 ? SPARC64ISAState::PStateAM : 0) |
            (cwp & 4 ? SPARC64ISAState::PStatePriv : 0) |
            SPARC64ISAState::PStateIE |
            (cwp % 3 == 0 ? SPARC64ISAState::PStatePEF : 0) |
            (cwp % 2 ? (SPARC64ISAState::PStateTLE | SPARC64ISAState::PStateCLE) : 0) |
            (cwp % 3 == 1 ? (1U << 6) : (cwp % 3 == 2 ? (2U << 6) : 0)));
        state.setCWP(cwp);
        state.setCCR(static_cast<uint8_t>(0xa0U | cwp));
        state.setASI(static_cast<uint8_t>(0x80U + cwp));
        state.setPState(pstate);
        state.writeRegister(16, 10 + cwp);
        state.writeRegister(17, 0xeeee);
        for (size_t bank = 0; bank < banks.size(); ++bank) {
            state.writeGlobalRegister(banks[bank], 5, 0x1000 + bank);
        }

        assert(vm.step()); // ordinary synchronous trap
        assert(!vm.getCPU().didLastStepRetire());
        assert(state.getTrapStackEntry(1).tstate == packTState(
            static_cast<uint8_t>(0xa0U | cwp), static_cast<uint8_t>(0x80U + cwp),
            pstate, cwp));
        assert(vm.step()); // DONE restores saved CWP, PSTATE, globals, CCR, ASI
        assert(vm.getCPU().didLastStepRetire());
        assert(state.getTL() == 0 && state.getPC() == 4 && state.getNPC() == 8);
        assert(state.getCWP() == cwp && state.getPState() == pstate);
        assert(state.getCCR() == static_cast<uint8_t>(0xa0U | cwp));
        assert(state.getASI() == static_cast<uint8_t>(0x80U + cwp));
        assert(vm.step()); // writes only the selected global bank
        for (size_t bank = 0; bank < banks.size(); ++bank) {
            assert(state.readGlobalRegister(banks[bank], 5) ==
                   (bank == cwp % 4 ? 0x55 : 0x1000 + bank));
        }
        assert(vm.step()); // exercise the restored window selection
        assert(state.readRegister(17) == uint64_t{11} + cwp);
        assert(state.readRegister(0) == 0);
        std::cout << "State restore cwp=" << static_cast<unsigned>(cwp)
                  << " bank=" << cwp % 4 << " AM=" << ((pstate & SPARC64ISAState::PStateAM) != 0)
                  << " PRIV=" << ((pstate & SPARC64ISAState::PStatePriv) != 0)
                  << " CCR/ASI=0x" << std::hex << static_cast<unsigned>(state.getCCR())
                  << "/0x" << static_cast<unsigned>(state.getASI()) << '\n';
    }
}

void testReturnContextRejectionAndRedBoundary() {
    for (const uint64_t invalidTState : std::array<uint64_t, 4>{
             packTState(0, 0, 0, 0) | (uint64_t{1} << 50),
             packTState(0, 0, SPARC64ISAState::PStateRED, 0),
             packTState(0, 0, SPARC64ISAState::PStateMM, 0),
             packTState(0, 0, 0, 8)}) {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeDoneRetry(1)}});
        auto& plugin = sparcPlugin(vm);
        auto& state = sparcState(plugin);
        state.setTL(1);
        state.setPState(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG);
        state.saveTrapEntry(1, 0, 4, invalidTState, 0x10);
        const auto before = plugin.serialize_state();
        assert(!vm.step());
        assert(vm.getState() == VMState::ERROR);
        assert(plugin.serialize_state() == before); // invalid return is atomic
        assert(!vm.getCPU().didLastStepRetire());
    }

    // AM=1 retains the supported 44-bit saved PC/nPC in the architectural
    // pair; subsequent instruction fetches apply the existing low-32-bit mask.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeDoneRetry(0)}});
        auto& state = sparcState(sparcPlugin(vm));
        state.setTL(1);
        state.setPState(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG);
        const uint64_t savedNPC = 0x0000001234567804ULL;
        state.saveTrapEntry(1, 0x100, savedNPC,
                            packTState(0x39, 0xb6, SPARC64ISAState::PStateAM, 6), 0x10);
        assert(vm.step());
        assert(state.getTL() == 0 && state.getPC() == savedNPC);
        assert(state.getNPC() == savedNPC + 4 && state.getPState() == SPARC64ISAState::PStateAM);
        assert(state.getCWP() == 6 && state.getCCR() == 0x39 && state.getASI() == 0xb6);
        std::cout << "AM=1 return: retained 44-bit PC/nPC=0x1234567804/0x1234567808; "
                     "instruction fetch masks to low 32 bits.\n";
    }

    // DONE's TNPC+4 arithmetic wraps at 64 bits and is checked before commit.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeDoneRetry(0)}});
        auto& state = sparcState(sparcPlugin(vm));
        state.setTL(1);
        state.setPState(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG);
        state.saveTrapEntry(1, 0xffffffffffffff00ULL, 0xfffffffffffffffcULL,
                            packTState(0, 0, 0, 1), 0x10);
        assert(vm.step());
        assert(state.getTL() == 0 && state.getPC() == 0xfffffffffffffffcULL);
        assert(state.getNPC() == 0);
        std::cout << "DONE wraparound: TNPC=0xfffffffffffffffc produced nPC=0.\n";
    }

    // TL4 is the last ordinary trap level on IIi. Its DONE return is valid;
    // TL5 is the distinct RED-state boundary handled below.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        prepareVMWithWords(vm, {{0, encodeDoneRetry(0)}});
        auto& state = sparcState(sparcPlugin(vm));
        for (uint8_t level = 1; level < 4; ++level) {
            state.saveTrapEntry(level, 0x80 + level * 8, 0x84 + level * 8,
                                packTState(level, level + 0x80, 0, level), 0x10);
        }
        state.setTL(4);
        state.setPState(SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG);
        const uint64_t deepestFrame = packTState(0xec, 0xa7,
            SPARC64ISAState::PStateAM | SPARC64ISAState::PStateMG, 7);
        state.saveTrapEntry(4, 0x300, 0x304, deepestFrame, 0x10);
        assert(vm.step());
        assert(state.getTL() == 3 && state.getPC() == 0x304 && state.getNPC() == 0x308);
        assert(state.getCWP() == 7 && state.getCCR() == 0xec && state.getASI() == 0xa7);
        assert(state.getPState() == (SPARC64ISAState::PStateAM | SPARC64ISAState::PStateMG));
        assert(state.getTrapStackEntry(3).tpc == 0x98);
        assert(state.getTrapStackEntry(4).tstate == deepestFrame);
        std::cout << "MAXTL ordinary return: TL4->TL3 restored deepest valid frame; TL5 remains RED.\n";
    }

    // The accepted RED entry vector is above this VM's flat memory image. A
    // genuine fetch there cannot be represented by the current memory model;
    // document and assert the bounded unsupported continuation without erasing
    // the TL5 frame or partially returning.
    {
        VirtualMachine vm(64 * 1024, 1, "SPARC64");
        assert(vm.init());
        auto& memory = dynamic_cast<Memory&>(vm.getMemory());
        memory.GetMMU().SetEnabled(false);
        auto& plugin = sparcPlugin(vm);
        auto& state = sparcState(plugin);
        state.setTL(5);
        state.setPState(static_cast<uint16_t>(SPARC64ISAState::PStateRED |
            SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG));
        state.setPCAndNPC(0xfffffffff0000040ULL, 0xfffffffff0000044ULL);
        state.saveTrapEntry(5, 0x100, 0x104, packTState(0xa5, 0x80, 0, 2), 0x34);
        const auto before = plugin.serialize_state();
        assert(!vm.step()); // zero backing data is not claimed as a RED firmware handler
        assert(plugin.serialize_state() == before);
        assert(plugin.lastDiagnostic().find("RED_state continuation requires reset-vector") !=
               std::string::npos);
        assert(state.getTL() == 5 && (state.getPState() & SPARC64ISAState::PStateRED));
    }
    std::cout << "Return boundaries: invalid TSTATE rejected atomically; RED entry retained, "
                 "but no RED-vector memory alias/firmware is modeled.\n";
}

void testSPARC64Phase3(const std::string& directory) {
    testPrivilegedStateReadsAndEncoding();
    testPrivilegedOpcodePriorityAndBoundaries();
    testGuestDoneFixture(directory);
    testCorrectedRetryFixture(directory);
    testUncorrectedRetryFixture(directory);
    testDoneAfterDelaySlotException(directory);
    testRetryAfterDelaySlotException(directory);
    testGuestModifiedReturnContext(directory);
    testNestedGuestTrapReturns(directory);
    testNestedGuestRetryReturn(directory);
    testCWPGlobalBankAndPStateRestoration(directory);
    testReturnContextRejectionAndRedBoundary();
}

void testJmplAliasesDisassembly() {
    Memory memory(64 * 1024, false);
    SPARC64ISAPlugin plugin;
    for (const auto& [word, expected] : std::array<std::pair<uint32_t, const char*>, 5>{
             std::pair{encodeJmpl(0, 1, false, 0), "jmp %g1"},
             std::pair{encodeJmpl(0, 1, true, 8), "jmpl %g1 + 8, %g0"},
             std::pair{encodeJmpl(0, 31, true, 8), "ret"},
             std::pair{encodeJmpl(0, 15, true, 8), "retl"},
             std::pair{encodeJmpl(2, 3, false, 4), "jmpl %g3 + %g4, %g2"}}) {
        writeInstruction(memory, 0, word);
        assert(plugin.disassemble(memory, 0) == expected);
    }
}

void testJmplQualification(const std::string& forwardPath, const std::string& callPath) {
    testJmplAliasesDisassembly();
    testJmplForwardFixture(forwardPath);
    testJmplLeafCallFixture(callPath);
    testJmplNonsequentialAndBackwardTransfers();
    testJmplOperandFormsAliasesAndWindowMapping();
    testPreciseAlignmentTraps();
    testJmplSerializationAndDelaySlotException();
}

#include "sparc64_phase4_tests.inc"
#include "sparc64_phase5_tests.inc"
#include "sparc64_phase6_tests.inc"
#include "sparc64_phase7_tests.inc"
#include "sparc64_phase8_tests.inc"

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--phase8") {
        testSPARC64Phase8(argv[2]);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--phase7") {
        testSPARC64Phase7(argv[2]);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--phase6") {
        testSPARC64Phase6(argv[2]);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--phase5") {
        testSPARC64Phase5(argv[2]);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--phase4") {
        testSPARC64Phase4(argv[2]);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--phase3") {
        testSPARC64Phase3(argv[2]);
        return 0;
    }

    if (argc == 3 && std::string(argv[1]) == "--trap") {
        testGlobalBanks();
        testLegacyStateSerializationCompatibility();
        testSynchronousTrapFixture(argv[2]);
        return 0;
    }

    if (argc == 4 && std::string(argv[1]) == "--jmpl") {
        testJmplQualification(argv[2], argv[3]);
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
