#include "SparcV8ISAPlugin.h"

#include "ISAPluginRegistry.h"
#include "VirtualMachine.h"
#include "VMSnapshot.h"
#include "VMSnapshotManager.h"
#include "cpu.h"
#include "memory.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;
int checks = 0;

void check(bool condition, const std::string& description) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "[SPARC8-1] FAIL: " << description << '\n';
    }
}

constexpr std::array<uint8_t, 44> kIntegerFixture = {
    0x03, 0x01, 0x23, 0x45,
    0x82, 0x10, 0x66, 0x78,
    0x84, 0x00, 0x7f, 0xff,
    0x86, 0x20, 0x80, 0x01,
    0x88, 0x08, 0x40, 0x02,
    0x8a, 0x11, 0x00, 0x02,
    0x8c, 0x19, 0x40, 0x03,
    0x8e, 0x29, 0x80, 0x01,
    0x90, 0x30, 0x40, 0x02,
    0x92, 0x38, 0x40, 0x02,
    0x01, 0x00, 0x00, 0x00
};

void writeWord(ia64::IMemory& memory, uint32_t address, uint32_t word) {
    const uint8_t bytes[4] = {
        static_cast<uint8_t>(word >> 24),
        static_cast<uint8_t>(word >> 16),
        static_cast<uint8_t>(word >> 8),
        static_cast<uint8_t>(word)
    };
    memory.Write(address, bytes, sizeof(bytes));
}

uint32_t format3(uint8_t rd, uint8_t op3, uint8_t rs1,
                 bool immediate, uint32_t operand2) {
    return 0x80000000U |
        (static_cast<uint32_t>(rd & 0x1fU) << 25) |
        (static_cast<uint32_t>(op3 & 0x3fU) << 19) |
        (static_cast<uint32_t>(rs1 & 0x1fU) << 14) |
        (immediate ? 0x2000U : 0U) |
        (operand2 & (immediate ? 0x1fffU : 0x1fU));
}

uint32_t sethi(uint8_t rd, uint32_t imm22) {
    return (static_cast<uint32_t>(rd & 0x1fU) << 25) |
        (4U << 22) | (imm22 & 0x3fffffU);
}

void testArchitecturalState() {
    sparcv8::CPUState state;
    check(state.windowCount() == 8, "default SPARC V8 configuration has eight windows");
    check(state.pc() == 0 && state.npc() == 4, "reset PC and nPC are deterministic");
    check(state.psr() == 0x80 && state.wim() == 0 && state.tbr() == 0 && state.y() == 0,
          "reset supervisor state and implementation-selected control registers are deterministic");

    state.writeRegister(0, 0xffffffffULL);
    check(state.readRegister(0) == 0, "%g0 reads zero after writes");
    state.writeRegister(1, 0x123456789abcdef0ULL);
    check(state.readRegister(1) == 0x9abcdef0U, "integer register writes are truncated to 32 bits");
    state.writeRegister(1, 0x11223344);
    state.setPSR(0x80U | 5U);
    check(state.readRegister(1) == 0x11223344, "global registers are independent of CWP");
    state.writeRegister(16, 0x1111);
    state.writeRegister(24, 0x2222);
    state.writeRegister(8, 0x3333);
    check(state.readRegister(16) == 0x1111 && state.readRegister(24) == 0x2222,
          "current locals and inputs use distinct backing storage");
    check(state.readRegister(8) == 0x3333, "current outs read through the overlapping window backing");

    // Exercise the circular overlap at every possible CWP: current outs are
    // exactly the inputs visible after decrementing CWP by one.
    for (uint32_t cwp = 0; cwp < state.windowCount(); ++cwp) {
        state.setPSR(0x80U | cwp);
        const uint32_t marker = 0xa5000000U | cwp;
        state.writeRegister(8, marker);
        const uint32_t previous = (cwp + state.windowCount() - 1U) % state.windowCount();
        state.setPSR(0x80U | previous);
        check(state.readRegister(24) == marker,
              "register-window outs overlap next visible inputs for CWP " + std::to_string(cwp));
    }

    bool rejectedWindow = false;
    try {
        (void)sparcv8::CPUState(1);
    } catch (const std::invalid_argument&) {
        rejectedWindow = true;
    }
    check(rejectedWindow, "window counts below the architectural implementation range are rejected");
    bool rejectedCWP = false;
    try {
        state.setPSR(0x80U | 8U);
    } catch (const std::out_of_range&) {
        rejectedCWP = true;
    }
    check(rejectedCWP, "PSR CWP cannot select a nonexistent window");

    state.setPSR(0x80U | 2U);
    state.setPC(0x1020);
    state.setNPC(0x12345678);
    state.setWIM(0x42);
    state.setTBR(0x800);
    state.setY(0xffffffffU);
    const auto serialized = state.serializeBytes();
    check(serialized.size() == state.getStateSize() && serialized.size() == 588,
          "versioned eight-window state includes its pending annul continuation bit");
    sparcv8::CPUState restored;
    check(restored.deserializeBytes(serialized), "versioned state deserializes successfully");
    check(restored.serializeBytes() == serialized,
          "serialization preserves globals, every window, PC/nPC and control registers");
    auto cloned = state.clone();
    check(dynamic_cast<sparcv8::CPUState*>(cloned.get()) != nullptr &&
          cloned->toString() == state.toString(), "state clone is a deep architectural copy");

    auto malformed = serialized;
    malformed[4] = 4;
    check(!restored.deserializeBytes(malformed) && restored.serializeBytes() == serialized,
          "incompatible serialization version is rejected transactionally");
    malformed = serialized;
    malformed.pop_back();
    check(!restored.deserializeBytes(malformed), "truncated architectural state is rejected");
    malformed = serialized;
    malformed[8] = 7;
    check(!restored.deserializeBytes(malformed), "state for a different window count is rejected");
    malformed = serialized;
    malformed[12] = 1;
    check(!restored.deserializeBytes(malformed) && restored.serializeBytes() == serialized,
          "serialized state with a nonzero hardwired g0 is rejected transactionally");
}

void testFixtureExecutionAndDecode() {
    ia64::Memory memory(0x4000, false);
    memory.Write(0x1000, kIntegerFixture.data(), kIntegerFixture.size());
    sparcv8::ISAPlugin plugin;
    plugin.cpuState().setPC(0x1000);
    plugin.cpuState().setNPC(0x1004);

    const ia64::ISADecodeResult first = plugin.decode(memory);
    check(first.valid && first.instructionLength == 4 &&
          first.disassembly.find("sethi") == 0,
          "big-endian fixture fetch decodes its first SETHI instruction");
    check(plugin.getInstructionLength(memory, 0x1000) == 4,
          "fixed-width SPARC V8 instruction length is four bytes");
    check(plugin.disassemble(memory, 0x1004).find("or %g1, 1656, %g1") == 0,
          "selected instruction disassembly names registers and immediate operands");

    ia64::CPU cpu(memory, plugin);
    cpu.setIP(0x1000);
    plugin.cpuState().setNPC(0x1004);
    for (size_t i = 0; i < 11; ++i) {
        check(cpu.step(), "fixture instruction retires through CPU::step at index " + std::to_string(i));
    }
    const std::array<std::pair<size_t, uint32_t>, 9> expected = {{
        {1, 0x048d1678U}, {2, 0x048d1677U}, {3, 0xffffffffU},
        {4, 0x048d1670U}, {5, 0x048d1677U}, {6, 0xfb72e988U},
        {7, 0xfb72e980U}, {8, 0xfffffff8U}, {9, 0xfffffff0U}
    }};
    for (const auto& [index, value] : expected) {
        check(cpu.readGR(index) == value,
              "fixture result for register " + std::to_string(index));
    }
    check(cpu.readGR(0) == 0, "production CPU register interface preserves hardwired g0");
    check(cpu.getIP() == 0x102c && plugin.cpuState().npc() == 0x1030,
          "eleven sequential fixture instructions leave PC=0x102c and nPC=0x1030");
    check(plugin.cpuState().psr() == 0x80 && plugin.cpuState().wim() == 0 &&
          plugin.cpuState().tbr() == 0 && plugin.cpuState().y() == 0,
          "integer operations preserve unrelated privileged state and ICC bits");

    cpu.writeGR(0, 0x87654321);
    cpu.writeGR(10, 0xfeedface12345678ULL);
    check(cpu.readGR(0) == 0 && cpu.readGR(10) == 0x12345678U,
          "generic CPU register writes use SPARC register rules and width");
}

void testIntegerOperationMatrix() {
    ia64::Memory memory(0x1000, false);
    sparcv8::ISAPlugin plugin;
    ia64::CPU cpu(memory, plugin);
    const std::array<std::pair<uint8_t, const char*>, 8> operations = {{
        {0x00, "add"}, {0x04, "sub"}, {0x01, "and"}, {0x02, "or"},
        {0x03, "xor"}, {0x05, "andn"}, {0x06, "orn"}, {0x07, "xnor"}
    }};

    for (const auto& [op3, mnemonic] : operations) {
        for (uint8_t reg = 0; reg < 32; ++reg) {
            plugin.reset();
            const uint32_t operand = reg == 0 ? 0U : (0x87654321U ^ reg);
            cpu.writeGR(31, 0x13579bdfU);
            cpu.writeGR(reg, operand);
            plugin.cpuState().setPC(0);
            plugin.cpuState().setNPC(4);
            writeWord(memory, 0, format3(reg, op3, reg, false, reg));
            const ia64::ISADecodeResult decoded = plugin.decode(memory);
            check(decoded.valid && decoded.disassembly.find(mnemonic) == 0,
                  std::string(mnemonic) + " decodes in register form");
            check(cpu.step(), std::string(mnemonic) + " executes with aliased src/destination r" +
                  std::to_string(reg));
            uint32_t result = 0;
            switch (op3) {
            case 0x00: result = operand + operand; break;
            case 0x04: result = 0; break;
            case 0x01: result = operand; break;
            case 0x02: result = operand; break;
            case 0x03: result = 0; break;
            case 0x05: result = 0; break;
            case 0x06: result = 0xffffffffU; break;
            case 0x07: result = 0xffffffffU; break;
            }
            if (reg == 0) result = 0;
            check(cpu.readGR(reg) == result,
                  std::string(mnemonic) + " result is correct for destination r" + std::to_string(reg));
            check(cpu.readGR(0) == 0, "%g0 remains zero through every aliased operation");
            if (reg != 31) {
                check(cpu.readGR(31) == (reg == 31 ? result : 0x13579bdfU),
                      "unrelated register is preserved by " + std::string(mnemonic));
            }
        }
    }

    struct ImmediateCase { uint8_t op3; int32_t immediate; uint32_t lhs; uint32_t expected; };
    const std::array<ImmediateCase, 9> immediateCases = {{
        {0x00, -4096, 0, 0xfffff000U},
        {0x00, 4095, 0xfffff001U, 0},
        {0x04, 1, 0, 0xffffffffU},
        {0x01, -1, 0x12345678U, 0x12345678U},
        {0x02, -4096, 0x12345678U, 0xfffff678U},
        {0x03, 4095, 0, 4095U},
        {0x05, -1, 0x12345678U, 0},
        {0x06, -1, 0x12345678U, 0x12345678U},
        {0x07, 4095, 0, 0xfffff000U}
    }};
    for (const ImmediateCase& item : immediateCases) {
        plugin.reset();
        plugin.cpuState().writeRegister(1, item.lhs);
        plugin.cpuState().setPC(0);
        plugin.cpuState().setNPC(4);
        writeWord(memory, 0, format3(2, item.op3, 1, true,
                                     static_cast<uint32_t>(item.immediate)));
        const auto decoded = plugin.decode(memory);
        check(decoded.valid && decoded.disassembly.find(std::to_string(item.immediate)) != std::string::npos,
              "signed simm13 disassembly preserves immediate " + std::to_string(item.immediate));
        check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
              plugin.cpuState().readRegister(2) == item.expected,
              "signed simm13 execution and 32-bit wraparound for " + std::to_string(item.immediate));
    }

    // SETHI uses its true 22-bit immediate placement and observes g0 as a
    // destination without making that register writable.
    for (uint8_t reg = 0; reg < 32; ++reg) {
        plugin.reset();
        plugin.cpuState().setPC(0);
        plugin.cpuState().setNPC(4);
        writeWord(memory, 0, sethi(reg, 0x2abcdeU));
        check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE,
              "SETHI retires for destination r" + std::to_string(reg));
        check(plugin.cpuState().readRegister(reg) ==
                  (reg == 0 ? 0U : static_cast<uint32_t>(0x2abcdeU << 10)),
              "SETHI placement and destination selection for r" + std::to_string(reg));
    }
}

void testPCNPCFaultsAndIllegalInstructions() {
    ia64::Memory memory(0x1000, false);
    sparcv8::ISAPlugin plugin;
    writeWord(memory, 4, 0x01000000U); // NOP = SETHI 0, %g0
    plugin.cpuState().setPC(4);
    plugin.cpuState().setNPC(12);
    check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
          plugin.cpuState().pc() == 12 && plugin.cpuState().npc() == 16,
          "successful retirement follows nPC and does not increment PC directly");

    writeWord(memory, 0, 0x01000000U);
    plugin.cpuState().setPC(0);
    plugin.cpuState().setNPC(0xfffffffcU);
    check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
          plugin.cpuState().pc() == 0xfffffffcU && plugin.cpuState().npc() == 0,
          "nPC plus four wraps at the 32-bit architectural boundary");

    plugin.cpuState().setPC(1);
    plugin.cpuState().setNPC(0x44);
    check(plugin.step(memory) == ia64::ISAExecutionResult::EXCEPTION &&
          plugin.lastFault() && plugin.lastFault()->kind == sparcv8::ExecutionFaultKind::InstructionAddressMisaligned &&
          plugin.lastFault()->expectedTrapType == 0x07 && plugin.cpuState().pc() == 1 &&
          plugin.cpuState().npc() == 0x44,
          "misaligned fetch reports V8 alignment trap class without retiring");

    plugin.cpuState().setPC(0x1000);
    plugin.cpuState().setNPC(0x1004);
    check(plugin.step(memory) == ia64::ISAExecutionResult::EXCEPTION &&
          plugin.lastFault() && plugin.lastFault()->kind == sparcv8::ExecutionFaultKind::InstructionAccess &&
          plugin.lastFault()->expectedTrapType == 0x01 && plugin.cpuState().pc() == 0x1000 &&
          plugin.cpuState().npc() == 0x1004,
          "out-of-bounds fetch reports instruction access fault without retirement");

    plugin.cpuState().setPC(0);
    plugin.cpuState().setNPC(4);
    writeWord(memory, 0, format3(1, 0x10, 0, false, 0)); // ADDcc, deliberately unsupported
    const auto ccBefore = plugin.cpuState().psr();
    check(plugin.decode(memory).valid && plugin.disassemble(memory, 0).find("addcc") == 0,
          "condition-code variant is decoded and disassembled explicitly");
    check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE && !plugin.lastFault() &&
          plugin.cpuState().pc() == 4 && plugin.cpuState().npc() == 8 &&
          plugin.cpuState().readRegister(1) == 0 &&
          plugin.cpuState().psr() == ((ccBefore & ~0x00f00000U) | (1U << 22)),
          "ADDcc executes, updates ICC, and retires through the existing decode path");

    const std::array<std::pair<uint8_t, const char*>, 4> additionalV8Ops = {{
        {0x24, "mulscc"}, {0x25, "sll"}, {0x26, "srl"}, {0x27, "sra"}
    }};
    for (const auto& [op3, mnemonic] : additionalV8Ops) {
        plugin.cpuState().setPC(0);
        plugin.cpuState().setNPC(4);
        writeWord(memory, 0, format3(1, op3, 0, false, 0));
        const auto decode = plugin.decode(memory);
        check(decode.valid && decode.disassembly.find(mnemonic) == 0,
              std::string(mnemonic) + " uses its SPARC V8 op3 encoding");
        check(plugin.step(memory) == ia64::ISAExecutionResult::EXCEPTION && plugin.lastFault() &&
              plugin.lastFault()->kind == sparcv8::ExecutionFaultKind::UnsupportedInstruction &&
              plugin.cpuState().pc() == 0 && plugin.cpuState().npc() == 4,
              std::string(mnemonic) + " is recognized but reported unsupported without retirement");
    }

    for (uint8_t op3 : {uint8_t{0x09}, uint8_t{0x19}}) {
        plugin.cpuState().setPC(0);
        plugin.cpuState().setNPC(4);
        writeWord(memory, 0, format3(1, op3, 0, false, 0));
        check(!plugin.decode(memory).valid && plugin.lastFault() &&
              plugin.lastFault()->kind == sparcv8::ExecutionFaultKind::IllegalInstruction &&
              plugin.lastFault()->expectedTrapType == 0x02,
              "unallocated SPARC V8 arithmetic op3 is rejected as illegal");
    }

    writeWord(memory, 0, 0x00000000U); // V8 UNIMP
    plugin.cpuState().setPC(0);
    plugin.cpuState().setNPC(4);
    check(!plugin.decode(memory).valid && plugin.lastFault() &&
          plugin.lastFault()->kind == sparcv8::ExecutionFaultKind::IllegalInstruction &&
          plugin.lastFault()->expectedTrapType == 0x02,
          "UNIMP reports the V8 illegal-instruction trap class");

    writeWord(memory, 0, 0x00400000U); // reserved op2=1 (not V9 BPcc)
    check(plugin.step(memory) == ia64::ISAExecutionResult::EXCEPTION && plugin.lastFault() &&
          plugin.lastFault()->kind == sparcv8::ExecutionFaultKind::IllegalInstruction,
          "V9 BPcc encoding is rejected as unimplemented in V8");

}

void testPluginSerializationAndSnapshotDelta() {
    sparcv8::ISAPlugin plugin;
    plugin.cpuState().writeRegister(0, 55);
    plugin.cpuState().writeRegister(8, 0x11223344);
    plugin.cpuState().writeRegister(16, 0x55667788);
    plugin.cpuState().setPSR(0x80U | 3U);
    plugin.cpuState().setPC(0x1000);
    plugin.cpuState().setNPC(0x2000);
    plugin.cpuState().setWIM(0x81);
    plugin.cpuState().setTBR(0x400);
    plugin.cpuState().setY(0xaabbccdd);
    const auto bytes = plugin.serialize_state();
    sparcv8::ISAPlugin restored;
    check(restored.deserialize_state(bytes) && restored.serialize_state() == bytes,
          "IISA state serialization round-trips every architectural field");
    auto truncated = bytes;
    truncated.pop_back();
    check(!restored.deserialize_state(truncated) && restored.serialize_state() == bytes,
          "malformed plugin snapshot is rejected without partial restore");

    ia64::CPUSnapshotRecord parent;
    parent.cpuId = 0;
    parent.isaSerializedState = bytes;
    ia64::CPUSnapshotRecord child = parent;
    child.isaSerializedState[24] ^= 0x80;
    ia64::VMStateSnapshot parentSnapshot;
    ia64::VMStateSnapshot childSnapshot;
    parentSnapshot.cpus.push_back(parent);
    childSnapshot.cpus.push_back(child);
    const ia64::VMStateSnapshotDelta delta =
        ia64::VMSnapshotManager::computeDelta(childSnapshot, parentSnapshot);
    const ia64::VMStateSnapshot reconstructed =
        ia64::VMSnapshotManager::applyDelta(parentSnapshot, delta);
    check(delta.cpuDeltas.size() == 1 && delta.cpuDeltas[0].isaSerializedStateChanged &&
          reconstructed.cpus[0].isaSerializedState == child.isaSerializedState,
          "full and delta VM snapshot records retain plugin-owned state bytes");
}

void testProductionVMAndContinuation() {
    check(ia64::ISAPluginRegistry::instance().isRegistered("SPARC-V8"),
          "SPARC-V8 is registered with the production ISA plugin registry");
    auto plugin = ia64::ISAPluginRegistry::instance().createISA("SPARC-V8");
    check(plugin && plugin->getName() == "SPARC-V8" && plugin->getWordSize() == 32 &&
          !plugin->isLittleEndian(), "registry creates a distinct 32-bit big-endian V8 plugin");

    ia64::VirtualMachine vm(1U << 20, 1, "SPARC-V8");
    vm.getMemory().Write(0x1000, kIntegerFixture.data(), kIntegerFixture.size());
    check(vm.init(), "production VM initializes with the SPARC-V8 architecture selection");
    ia64::CPUContext* context = vm.getCPUContext(0);
    check(context && context->cpu && context->isaPlugin,
          "production VM creates a plugin-backed SPARC CPU");
    if (context == nullptr || context->cpu == nullptr || context->isaPlugin == nullptr) return;

    auto* sparc = dynamic_cast<sparcv8::ISAPlugin*>(context->isaPlugin.get());
    check(sparc != nullptr, "production CPU owns the SPARC V8 architectural state");
    if (sparc == nullptr) return;

    context->cpu->setIP(0x1000);
    sparc->cpuState().setNPC(0x1004);
    for (int i = 0; i < 4; ++i) {
        check(vm.stepCPU(0), "production VM retires fixture prefix instruction " + std::to_string(i));
    }
    check(context->cpu->getState().GetAR(44) == 0,
          "SPARC execution does not advance the legacy IA-64 shadow counter");

    const ia64::CPURuntimeStateSnapshot runtimeCheckpoint = context->cpu->createSnapshot();
    const ia64::VMStateSnapshot vmCheckpoint = vm.captureVMSnapshot();
    for (int i = 4; i < 11; ++i) {
        check(vm.stepCPU(0), "production VM retires fixture suffix instruction " + std::to_string(i));
    }
    const std::vector<uint8_t> uninterrupted = sparc->serialize_state();
    check(sparc->cpuState().readRegister(8) == 0xfffffff8U &&
          sparc->cpuState().pc() == 0x102c && sparc->cpuState().npc() == 0x1030,
          "production VM produces QEMU-qualified final registers and PC/nPC");

    context->cpu->restoreSnapshot(runtimeCheckpoint);
    check(sparc->cpuState().pc() == 0x1010 && sparc->cpuState().npc() == 0x1014,
          "CPU runtime checkpoint restores plugin-owned PC and nPC");
    for (int i = 4; i < 11; ++i) check(vm.stepCPU(0), "runtime checkpoint replay retires suffix");
    check(sparc->serialize_state() == uninterrupted,
          "CPU runtime checkpoint replay matches uninterrupted execution byte for byte");

    check(vm.restoreVMSnapshot(vmCheckpoint), "full VM snapshot restores SPARC plugin state");
    for (int i = 4; i < 11; ++i) check(vm.stepCPU(0), "full VM checkpoint replay retires suffix");
    check(sparc->serialize_state() == uninterrupted,
          "full VM checkpoint continuation matches uninterrupted architectural state");
}

const std::string kWindowFixture = (std::filesystem::path(__FILE__).parent_path() /
                                    "fixtures" / "sparc8_windows.bin").string();
#include "sparc8_window_cases.h"
#include "sparc8_phase3_cases.h"
#include "sparc8_phase4_cases.h"
#include "sparc8_phase5_cases.h"

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--reference-trace") {
            return windowReferenceTrace();
        }
        if (argc == 2 && std::string(argv[1]) == "--phase3-trace") {
            return phase3ReferenceTrace();
        }
        if (argc == 2 && std::string(argv[1]) == "--phase4-trace") {
            return phase4ReferenceTrace();
        }
        if (argc == 2 && std::string(argv[1]) == "--phase5-mixed-trace") {
            return phase5MixedReferenceTrace();
        }
        if (argc == 2 && std::string(argv[1]) == "--phase5-windows-trace") {
            return phase5WindowsReferenceTrace();
        }
        if (argc == 2 && std::string(argv[1]) == "--phase5-recovery-trace") {
            return phase5RecoveryReferenceTrace();
        }
        testArchitecturalState();
        testFixtureExecutionAndDecode();
        testIntegerOperationMatrix();
        testPCNPCFaultsAndIllegalInstructions();
        testPluginSerializationAndSnapshotDelta();
        testProductionVMAndContinuation();
        testWindowExecution();
        testAssembledWindowFixture();
        testWindowTraps();
        testWindowLifecycle();
        testPrivilegedReturnAndMemory();
        testPrivilegedFixture();
        testPrivilegedSnapshots();
        testGuestRecovery();
        testICCSettingInstructions();
        testBiccConditionsAndEncoding();
        testAssembledICCBranchFixture();
        testBiccDelayAndAnnul();
        testPhase4SnapshotContinuation();
        testBiccJMPLRETTAndVMIsolation();
        testProductionBranchRecoveryFixture();
        testPhase5MixedGuestStream();
        testPhase5WindowsMemoryAndPrivilegedStream();
        testPhase5RepeatedGuestWindowRecovery();
        testPhase5WordBoundaryAndFaultClasses();
    } catch (const std::exception& error) {
        ++failures;
        std::cerr << "[SPARC8-1] unexpected exception: " << error.what() << '\n';
    }

    std::cout << "SPARC8-1/2/3/4/5 checks: " << checks << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
