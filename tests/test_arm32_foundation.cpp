#include "ARM32ISAPlugin.h"
#include "ISAPluginRegistry.h"
#include "VirtualMachine.h"
#include "cpu.h"
#include "memory.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

int checks = 0;
int failures = 0;

void check(bool condition, const std::string& description) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "[ARM32] FAIL: " << description << '\n';
    }
}

template <typename Function>
void checkThrows(Function&& function, const std::string& description) {
    bool threw = false;
    try {
        function();
    } catch (...) {
        threw = true;
    }
    check(threw, description);
}

std::vector<uint8_t> loadFixture() {
    std::ifstream input(std::string(GUIDEXOS_ARM32_FIXTURE_DIR) + "/a32_dp_fixture.bin",
                        std::ios::binary);
    if (!input) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>());
}

void writeInstruction(ia64::IMemory& memory, uint64_t address, uint32_t instruction) {
    const uint8_t bytes[] = {
        static_cast<uint8_t>(instruction),
        static_cast<uint8_t>(instruction >> 8),
        static_cast<uint8_t>(instruction >> 16),
        static_cast<uint8_t>(instruction >> 24)
    };
    memory.Write(address, bytes, sizeof(bytes));
}

void seedFixture(ia64::ARM32ISAState& state) {
    state.setPC(0x1000);
    state.writeRegister(1, 0xFFFFFFFFU);
    state.writeRegister(2, 0);
    state.writeRegister(3, 0x7FFFFFFFU);
    state.writeRegister(6, 0x80000000U);
    state.writeRegister(8, 0x456789ABU);
    state.writeRegister(11, 0xF0F0F0F0U);
    state.writeRegister(12, 0x0F0F0F0FU);
    state.writeRegister(13, 0x55005500U);
}

struct ExpectedStep {
    int destination;
    uint32_t value;
    uint32_t nzcv;
    const char* description;
};

const ExpectedStep kExpectedSteps[] = {
    {0, 0x00000000U, 0x40000000U, "MOVS zero"},
    {1, 0x00000000U, 0x60000000U, "ADDS unsigned carry"},
    {2, 0xFFFFFFFFU, 0x80000000U, "SUBS borrow and negative result"},
    {3, 0x80000000U, 0x90000000U, "ADDS signed overflow"},
    {4, 0x00000080U, 0x10000000U, "MOVS immediate preserves overflow flag"},
    {5, 0xFF000000U, 0xB0000000U, "MOVS rotated immediate and shifter carry"},
    {6, 0x00000000U, 0x70000000U, "ADDS aliased source and destination"},
    {4, 0x00000080U, 0x30000000U, "MOVS unrotated immediate preserves set carry"},
    {-1, 0, 0x60000000U, "CMP equal operands"},
    {7, 0x00000011U, 0x60000000U, "MOVEQ condition succeeds"},
    {-1, 0, 0x60000000U, "MOVNE condition fails without data or flag update"},
    {10, 0x000000F0U, 0x20000000U, "ANDS immediate preserves carry"},
    {12, 0x5F0F5F0FU, 0x20000000U, "ORRS register preserves carry"},
    {14, 0x00000000U, 0x60000000U, "EORS aliased registers"},
    {10, 0x000000F1U, 0x60000000U, "ORR immediate"},
    {10, 0x00000001U, 0x60000000U, "EOR immediate"},
    {0, 0x00000000U, 0x60000000U, "MOV register"},
    {2, 0x80000080U, 0x60000000U, "ADD register"},
    {5, 0xFFFFFF80U, 0x60000000U, "SUB register"},
    {-1, 0, 0x60000000U, "CMP final flags"},
    {0, 0x00001058U, 0x60000000U, "ADD reads architectural R15 as instruction address plus eight"}
};

ia64::ARM32ISAPlugin* armPlugin(ia64::VirtualMachine& vm) {
    auto* context = vm.getCPUContext(0);
    if (context == nullptr || context->isaPlugin == nullptr || context->cpu == nullptr) {
        return nullptr;
    }
    return dynamic_cast<ia64::ARM32ISAPlugin*>(context->isaPlugin.get());
}

void runFixtureThroughVM(ia64::VirtualMachine& vm,
                         const std::vector<uint8_t>& fixture,
                         std::vector<uint32_t>* recordedCpsr = nullptr) {
    if (!vm.init()) {
        check(false, "ARM32 VM initializes");
        return;
    }
    ia64::ARM32ISAPlugin* plugin = armPlugin(vm);
    check(plugin != nullptr, "VM owns the registered ARM32 ISA plugin");
    if (plugin == nullptr) return;
    auto& state = static_cast<ia64::ARM32ISAState&>(plugin->getState());
    seedFixture(state);
    vm.getMemory().loadBuffer(0x1000, fixture);

    std::array<uint32_t, 16> expected{};
    expected[1] = 0xFFFFFFFFU;
    expected[3] = 0x7FFFFFFFU;
    expected[6] = 0x80000000U;
    expected[8] = 0x456789ABU;
    expected[11] = 0xF0F0F0F0U;
    expected[12] = 0x0F0F0F0FU;
    expected[13] = 0x55005500U;

    for (size_t i = 0; i < std::size(kExpectedSteps); ++i) {
        check(vm.step(), std::string("production VM step retires ") + kExpectedSteps[i].description);
        if (kExpectedSteps[i].destination >= 0) {
            expected[static_cast<size_t>(kExpectedSteps[i].destination)] = kExpectedSteps[i].value;
        }
        expected[15] = 0x1004U + static_cast<uint32_t>(i * 4);
        check(state.getPC() == expected[15],
              std::string(kExpectedSteps[i].description) + " advances A32 PC by four");
        const uint32_t expectedCpsr = 0x000001D3U | kExpectedSteps[i].nzcv;
        check(state.getCPSR() == expectedCpsr,
              std::string(kExpectedSteps[i].description) + " produces expected CPSR (actual=" +
                  std::to_string(state.getCPSR()) + ", expected=" + std::to_string(expectedCpsr) + ")");
        for (size_t reg = 0; reg < expected.size(); ++reg) {
            check(state.readRegister(reg) == expected[reg],
                  std::string(kExpectedSteps[i].description) + " preserves/updates R" +
                      std::to_string(reg));
        }
        if (recordedCpsr != nullptr) recordedCpsr->push_back(state.getCPSR());
    }
}

void testStateAndSerialization() {
    ia64::ARM32ISAState state;
    check(state.getPC() == 0 && state.getCPSR() == 0x1D3U,
          "reset initializes aligned PC and deterministic SVC/A32 CPSR");
    for (size_t i = 0; i < 15; ++i) {
        check(state.readRegister(i) == 0, "reset clears R" + std::to_string(i));
    }
    state.writeRegister(13, 0x12345678U);
    state.writeRegister(14, 0x89ABCDEFU);
    state.writeRegister(15, 0x1000U);
    check(state.readRegister(13) == 0x12345678U && state.readRegister(14) == 0x89ABCDEFU,
          "SP and LR are stored as independent 32-bit registers");
    check(state.readRegister(15) == 0x1000U,
          "stored R15 is the current instruction address");
    checkThrows([&] { state.writeRegister(16, 0); }, "register index 16 is rejected");
    checkThrows([&] { state.setPC(2); }, "misaligned R15 write is rejected");
    checkThrows([&] { state.setCPSR(0x1F3U); }, "T32 CPSR selection is rejected");
    checkThrows([&] { state.setCPSR(0x14U); }, "invalid processor mode selection is rejected");

    state.writeRegister(0, 0xAABBCCDDU);
    state.setCPSR(0xB00001D3U);
    std::vector<uint8_t> encoded(state.getStateSize());
    state.serialize(encoded.data());
    check(encoded.size() == 224 && encoded[0] == 'G' && encoded[1] == 'X' &&
              encoded[2] == 'A' && encoded[3] == 'R' && encoded[4] == 6 &&
              encoded[6] == 216,
          "state serialization uses the documented GXAR version 6 header");
    ia64::ARM32ISAPlugin restored;
    check(restored.deserialize_state(encoded), "version 6 state deserializes");
    check(restored.serialize_state() == encoded, "state serialization round-trips exactly");
    auto* restoredState = dynamic_cast<ia64::ARM32ISAState*>(&restored.getState());
    check(restoredState != nullptr && restoredState->readRegister(0) == 0xAABBCCDDU &&
              restoredState->readRegister(13) == 0x12345678U &&
              restoredState->readRegister(14) == 0x89ABCDEFU &&
              restoredState->getPC() == 0x1000U && restoredState->getCPSR() == 0xB00001D3U,
          "all registers, R15 and CPSR survive serialization");
    check(restored.deserialize_state(std::vector<uint8_t>(encoded.begin(), encoded.end() - 1)) == false,
          "truncated state is rejected");
    auto badVersion = encoded;
    badVersion[4] = 7;
    check(!restored.deserialize_state(badVersion), "unsupported serialization version is rejected");
    auto badPc = encoded;
    badPc[128] = 2;
    check(!restored.deserialize_state(badPc), "malformed unaligned PC is rejected");
    auto badMode = encoded;
    badMode[132] = 0x14;
    badMode[133] = badMode[134] = badMode[135] = 0;
    check(!restored.deserialize_state(badMode), "serialized unsupported CPSR mode is rejected");
    const auto clone = state.clone();
    std::vector<uint8_t> clonedBytes(clone->getStateSize());
    clone->serialize(clonedBytes.data());
    check(clone->getStateSize() == state.getStateSize() && clonedBytes == encoded,
          "architectural state clone preserves the complete versioned state");
}

void testFetchAndUnsupportedEncodings() {
    ia64::Memory memory(64, false);
    ia64::ARM32ISAPlugin plugin;
    writeInstruction(memory, 0, 0xE3A00001U); // MOV R0,#1
    plugin.setPC(0);
    const auto decoded = plugin.decode(memory);
    check(decoded.valid && decoded.instructionLength == 4 && decoded.instructionAddress == 0,
          "little-endian A32 fetch decodes four-byte MOV");
    check(plugin.disassemble(memory, 0).find("MOV") == 0,
          "independent plugin disassembly reports the supported operation");
    check(plugin.getInstructionLength(memory, 0) == 4,
          "aligned in-bounds A32 instruction has length four");

    const uint32_t unsupported[] = {
        0xE1A00081U, // MOV R0,R1,LSL #1
        0xE1A0F000U, // MOV PC,R0
        0xF3A00001U, // condition field 0xF
        0xE3A11001U  // MOV with nonzero reserved Rn
    };
    for (size_t i = 0; i < std::size(unsupported); ++i) {
        writeInstruction(memory, 4, unsupported[i]);
        plugin.setPC(4);
        const auto rejected = plugin.decode(memory);
        check(!rejected.valid && rejected.disassembly.find("UNSUPPORTED") != std::string::npos,
              "unsupported A32 encoding is explicitly rejected " + std::to_string(i));
        check(plugin.step(memory) == ia64::ISAExecutionResult::EXCEPTION,
              "unsupported encoding returns execution failure, never NOP " + std::to_string(i));
        check(plugin.getPC() == 4, "unsupported encoding does not advance PC " + std::to_string(i));
    }

    check(plugin.getInstructionLength(memory, 2) == 0 &&
              plugin.disassemble(memory, 2).find("misaligned") != std::string::npos,
          "misaligned instruction fetch fails deterministically");
    checkThrows([&] { plugin.setPC(2); }, "production PC setter rejects misaligned A32 address");
    plugin.setPC(64);
    check(!plugin.decode(memory).valid && plugin.getInstructionLength(memory, 64) == 0,
          "out-of-bounds instruction fetch fails deterministically");
    check(plugin.step(memory) == ia64::ISAExecutionResult::EXCEPTION && plugin.getPC() == 64,
          "fetch failure returns exception without synthetic guest vectoring");
}

void testProductionExecutionAndContinuation(const std::vector<uint8_t>& fixture) {
    check(ia64::ISAPluginRegistry::instance().isRegistered("ARM32"),
          "ARM32 is registered in the production ISA registry");
    auto factoryInstance = ia64::ISAPluginRegistry::instance().createISA("ARM32");
    check(factoryInstance != nullptr && factoryInstance->getWordSize() == 32,
          "registry factory creates an independent 32-bit ARM plugin");

    ia64::VirtualMachine uninterrupted(64 * 1024, 1, "ARM32");
    std::vector<uint32_t> cpsrTrace;
    runFixtureThroughVM(uninterrupted, fixture, &cpsrTrace);
    check(cpsrTrace.size() == std::size(kExpectedSteps),
          "all per-instruction architectural results were recorded");
    auto* original = armPlugin(uninterrupted);
    check(original != nullptr, "uninterrupted production CPU remains ARM32");
    if (original == nullptr) return;

    // The midpoint is a retired instruction boundary.  Only architectural
    // state is serialized; the fresh VM continues from the saved A32 PC.
    ia64::VirtualMachine continuationVm(64 * 1024, 1, "ARM32");
    check(continuationVm.init(), "continuation VM initializes");
    continuationVm.getMemory().loadBuffer(0x1000, fixture);
    auto* continuation = armPlugin(continuationVm);
    check(continuation != nullptr, "continuation VM owns ARM32 state");
    if (continuation == nullptr) return;
    seedFixture(static_cast<ia64::ARM32ISAState&>(continuation->getState()));
    for (size_t i = 0; i < 6; ++i) {
        check(continuationVm.step(), "continuation prefix executes through production VM");
    }
    const std::vector<uint8_t> midpoint = continuation->serialize_state();

    ia64::VirtualMachine restoredVm(64 * 1024, 1, "ARM32");
    check(restoredVm.init(), "fresh VM initializes for state restoration");
    restoredVm.getMemory().loadBuffer(0x1000, fixture);
    auto* restored = armPlugin(restoredVm);
    check(restored != nullptr, "fresh VM owns a new ARM32 CPU context");
    if (restored == nullptr) return;

    check(restored->deserialize_state(midpoint), "mid-instruction-boundary state restores into fresh VM");

    constexpr size_t midpointIndex = 6;
    for (size_t i = midpointIndex; i < std::size(kExpectedSteps); ++i) {
        check(continuationVm.step(), "uninterrupted production execution resumes");
        check(restoredVm.step(), "restored production execution resumes");
    }
    const auto& uninterruptedState = static_cast<const ia64::ARM32ISAState&>(continuation->getState());
    const auto& restoredState = static_cast<const ia64::ARM32ISAState&>(restored->getState());
    check(continuation->serialize_state() == restored->serialize_state(),
          "restored and uninterrupted serialized architectural states match");
    check(uninterruptedState.getPC() == 0x1054U && restoredState.getPC() == 0x1054U,
          "both production VMs finish at the same next instruction address");
    for (size_t i = 0; i < 16; ++i) {
        check(uninterruptedState.readRegister(i) == restoredState.readRegister(i),
              "continuation preserves R" + std::to_string(i));
    }
    check(uninterruptedState.getCPSR() == restoredState.getCPSR(),
          "continuation preserves CPSR");
}

} // namespace

int runArm32BankedTests();
int traceArm32BankedFixture();
int traceArm32FoundationFixture();
int runArm32ExceptionTests();
int traceArm32ExceptionFixture(const std::string& name);
int runArm32SystemControlTests();
int traceArm32SystemControl(const std::string& name);
int runArm32MemoryTests();
int traceArm32Memory();
int traceArm32Bic();
int runArm32InterruptTests();
int traceArm32InterruptFixture();
int runArm32MMUTests();

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--interrupts") return runArm32InterruptTests();
    if (argc > 1 && std::string(argv[1]) == "--mmu") return runArm32MMUTests();
    if (argc > 1 && std::string(argv[1]) == "--trace-interrupt") return traceArm32InterruptFixture();
    if (argc > 1 && std::string(argv[1]) == "--memory") return runArm32MemoryTests();
    if (argc > 1 && std::string(argv[1]) == "--trace-memory") return traceArm32Memory();
    if (argc > 1 && std::string(argv[1]) == "--trace-bic") return traceArm32Bic();
    if (argc > 1 && std::string(argv[1]) == "--system-control") return runArm32SystemControlTests();
    if (argc > 2 && std::string(argv[1]) == "--trace-system-control") return traceArm32SystemControl(argv[2]);
    if (argc > 1 && std::string(argv[1]) == "--exceptions") return runArm32ExceptionTests();
    if (argc > 2 && std::string(argv[1]) == "--trace-exception")
        return traceArm32ExceptionFixture(argv[2]);
    if (argc > 1 && std::string(argv[1]) == "--banked") return runArm32BankedTests();
    if (argc > 1 && std::string(argv[1]) == "--trace-foundation") return traceArm32FoundationFixture();
    if (argc > 1 && std::string(argv[1]) == "--trace") return traceArm32BankedFixture();
    std::cout << "ARM32-1 architectural foundation tests\n";
    const std::vector<uint8_t> fixture = loadFixture();
    check(fixture.size() == 84, "independently assembled A32 fixture is 21 instructions / 84 bytes");
    if (fixture.size() != 84) {
        std::cerr << "Fixture missing or wrong size at " << GUIDEXOS_ARM32_FIXTURE_DIR << '\n';
        return 1;
    }
    testStateAndSerialization();
    testFetchAndUnsupportedEncodings();
    testProductionExecutionAndContinuation(fixture);
    std::cout << "ARM32 checks: " << checks << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
