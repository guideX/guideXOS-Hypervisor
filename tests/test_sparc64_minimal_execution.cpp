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

} // namespace

int main(int argc, char** argv) {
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
    const auto firstRun = runFixture(bytes, "vm-a");
    const auto secondRun = runFixture(bytes, "vm-b");
    assert(firstRun == secondRun);
    testReservedAndUnsupportedEncodings();
    std::cout << "SPARC64 qualification passed: " << std::dec << kExpectedWords.size()
              << " instructions, two independent VMs, window mapping, serialization "
                 "and invalid/unsupported diagnostics.\n";
    return 0;
}
