#pragma once

#include "IA32ISAPlugin.h"
#include "ISAPluginRegistry.h"
#include "VirtualMachine.h"
#include "memory.h"
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ia32_real_mode_qualification {
using namespace ia64;

inline uint64_t cases = 0;
inline uint64_t assertions = 0;
constexpr uint32_t kCode = 0x1000;
constexpr uint32_t kMemorySize = 0x100000;
constexpr std::array<uint16_t, IA32ISAState::kSegmentCount> kSelectors = {
    0x0600, 0x0000, 0x0200, 0x0300, 0x0400, 0x0500};
constexpr std::array<uint32_t, IA32ISAState::kSegmentCount> kBases = {
    0x6000, 0x0000, 0x2000, 0x3000, 0x4000, 0x5000};
constexpr std::array<IA32Segment, IA32ISAState::kSegmentCount> kSegments = {
    IA32Segment::ES, IA32Segment::CS, IA32Segment::SS,
    IA32Segment::DS, IA32Segment::FS, IA32Segment::GS};
constexpr std::array<uint8_t, IA32ISAState::kSegmentCount> kSegmentPrefixes = {
    0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65};

inline void check(bool condition, const std::string& message) {
    ++assertions;
    if (!condition) throw std::runtime_error(message);
}

inline std::vector<uint8_t> readBytes(const char* path) {
    std::ifstream input(path, std::ios::binary);
    check(input.good(), std::string("cannot read fixture ") + path);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

inline uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t value = 0xFFFFFFFFU;
    for (size_t index = 0; index < size; ++index) {
        value ^= data[index];
        for (unsigned bit = 0; bit < 8; ++bit)
            value = (value >> 1) ^ ((value & 1U) ? 0xEDB88320U : 0U);
    }
    return ~value;
}

struct ReferenceStep {
    uint32_t ip = 0;
    uint32_t nextIP = 0;
    uint32_t flags = 0;
    std::array<uint32_t, 8> gpr{};
    uint32_t ramCrc = 0;
};

inline std::vector<ReferenceStep> readReference(const char* path) {
    std::ifstream input(path);
    check(input.good(), std::string("cannot read Unicorn trace ") + path);
    std::string line;
    check(static_cast<bool>(std::getline(input, line)), "Unicorn trace header missing");
    std::vector<ReferenceStep> result;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        std::istringstream row(line);
        uint64_t step = 0;
        ReferenceStep item;
        std::string value;
        check(static_cast<bool>(row >> step), "Unicorn trace step missing");
        const auto readHex = [&]() {
            check(static_cast<bool>(row >> value), "Unicorn trace row is truncated");
            return static_cast<uint32_t>(std::stoull(value, nullptr, 0));
        };
        item.ip = readHex();
        item.nextIP = readHex();
        item.flags = readHex();
        for (uint32_t& reg : item.gpr) reg = readHex();
        item.ramCrc = readHex();
        result.push_back(item);
    }
    return result;
}

inline void initialize(IA32ISAPlugin& plugin, uint16_t sp = 0x0100) {
    check(plugin.getIA32State().configureRealAddressFixture(kCode, sp, kSelectors),
          "could not configure real-address fixture");
}

inline void loadCode(Memory& memory, const std::vector<uint8_t>& code) {
    memory.Clear();
    memory.loadBuffer(kCode, code);
}

inline uint16_t read16(const Memory& memory, uint64_t address) {
    uint8_t bytes[2]{};
    memory.ReadRam(address, bytes, sizeof(bytes));
    return static_cast<uint16_t>(bytes[0] | (uint16_t(bytes[1]) << 8));
}

inline void write16(Memory& memory, uint64_t address, uint16_t value) {
    const uint8_t bytes[2] = {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8)};
    memory.WriteRam(address, bytes, sizeof(bytes));
}

inline void compareReferenceFixture(const std::vector<uint8_t>& code,
                                    const std::vector<ReferenceStep>& reference) {
    check(code.size() == 11 && reference.size() == 4,
          "reset fixture byte count or Unicorn retirement count changed");
    Memory memory(kMemorySize, false);
    IA32ISAPlugin plugin;
    check(plugin.getIA32State().configureRealAddressFixture(kCode, 0),
          "could not configure Unicorn-matched segment state");
    loadCode(memory, code);
    for (size_t index = 0; index < reference.size(); ++index) {
        const ReferenceStep& expected = reference[index];
        check(plugin.getPC() == expected.ip, "real-address fixture start IP differs from Unicorn");
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE,
              "real-address fixture instruction failed");
        check(plugin.getPC() == expected.nextIP, "real-address fixture next IP differs from Unicorn");
        check(plugin.getIA32State().getEFLAGS() == expected.flags,
              "real-address fixture EFLAGS differs from Unicorn");
        for (size_t reg = 0; reg < expected.gpr.size(); ++reg) {
            const uint32_t actual = plugin.getIA32State().readGPR32(reg);
            if (actual != expected.gpr[reg]) {
                std::ostringstream message;
                message << "real-address fixture GPR differs from Unicorn at step "
                        << index << " register " << reg << ": actual=0x" << std::hex
                        << actual << " expected=0x" << expected.gpr[reg];
                check(false, message.str());
            }
            check(true, "real-address fixture GPR matches Unicorn");
        }
        check(crc32(memory.GetRawData(), memory.GetTotalSize()) == expected.ramCrc,
              "real-address fixture RAM differs from Unicorn");
        ++cases;
    }
}

inline void verifyResetVM(const std::vector<uint8_t>& code) {
    check(ISAPluginRegistry::instance().isRegistered("IA-32"),
          "IA-32 plugin is not registered");
    check(code.size() == 11, "reset fixture does not fit before the reset IP wraps");
    VirtualMachine first(kMemorySize, 1, "IA-32");
    VirtualMachine second(kMemorySize, 1, "IA-32");
    check(first.init() && second.init(), "reset VMs failed to initialize");

    const auto prepare = [&](VirtualMachine& vm) {
        auto* context = vm.getCPUContext(0);
        check(context && context->isaPlugin, "registered IA-32 VM context is missing");
        auto* plugin = dynamic_cast<IA32ISAPlugin*>(context->isaPlugin.get());
        check(plugin != nullptr, "registered VM constructed the wrong ISA plugin");
        auto& memory = dynamic_cast<Memory&>(vm.getMemory());
        memory.GetMMU().MapPage(0xFFFFF000ULL, 0,
                                PermissionFlags::READ_WRITE_EXECUTE);
        memory.loadBuffer(0xFF0, code);
        plugin->resetToIntelFamily06();
        vm.setEntryPoint(0xFFF0);
        check(plugin->getIA32State().getCR0() == 0x60000010U,
              "family-06 reset CR0 mismatch");
        check(plugin->getIA32State().getEFLAGS() == 2,
              "family-06 reset EFLAGS mismatch");
        check(plugin->getIA32State().getEIP() == 0xFFF0U,
              "family-06 reset EIP mismatch");
        check(plugin->getIA32State().readGPR32(2) == 0x00000611U,
              "family-06 reset EDX processor signature mismatch");
        const IA32SegmentState& cs = plugin->getIA32State().segment(IA32Segment::CS);
        check(cs.selector == 0xF000 && cs.base == 0xFFFF0000U &&
              cs.effectiveLimit == 0xFFFFU && cs.attributes == 0,
              "family-06 reset CS hidden state mismatch");
        for (IA32Segment segment : {IA32Segment::ES, IA32Segment::SS,
                                    IA32Segment::DS, IA32Segment::FS,
                                    IA32Segment::GS}) {
            const IA32SegmentState& state = plugin->getIA32State().segment(segment);
            check(state.selector == 0 && state.base == 0 && state.effectiveLimit == 0xFFFFU,
                  "family-06 reset data segment state mismatch");
        }
        uint8_t firstBytes[3]{};
        memory.FetchRam(0xFFFFFFF0ULL, firstBytes, sizeof(firstBytes));
        check(firstBytes[0] == 0xB8 && firstBytes[1] == 0x34 && firstBytes[2] == 0x12,
              "reset entry fetch bytes mismatch");
        check(plugin->getInstructionLength(memory, 0xFFF0) == 3,
              "reset entry instruction length mismatch");
        return plugin;
    };

    IA32ISAPlugin* a = prepare(first);
    IA32ISAPlugin* b = prepare(second);
    check(a->serialize_state() == b->serialize_state(),
          "independent reset checkpoints do not match before the first instruction");
    auto& firstMemory = dynamic_cast<Memory&>(first.getMemory());
    auto& secondMemory = dynamic_cast<Memory&>(second.getMemory());
    check(b->deserialize_state(a->serialize_state()),
          "reset-entry CPU checkpoint did not restore in the second VM");
    secondMemory.RestoreSnapshot(firstMemory.CreateSnapshot());
    const std::array<uint16_t, 4> expectedIPs = {0xFFF3, 0xFFF6, 0xFFF9, 0xFFFB};
    for (size_t index = 0; index < expectedIPs.size(); ++index) {
        check(first.step() && second.step(), "production reset VM step failed");
        check(first.getIP(0) == expectedIPs[index] && second.getIP(0) == expectedIPs[index],
              "production reset VM IP boundary mismatch");
        check(a->serialize_state() == b->serialize_state(),
              "independent reset VMs diverged architecturally");
        check(read16(dynamic_cast<Memory&>(first.getMemory()), 0x12) ==
              read16(dynamic_cast<Memory&>(second.getMemory()), 0x12),
              "independent reset VMs diverged in RAM");
        if (index == 0) {
            check(b->deserialize_state(a->serialize_state()),
                  "post-reset-instruction checkpoint did not restore in the second VM");
            secondMemory.RestoreSnapshot(firstMemory.CreateSnapshot());
        }
        ++cases;
    }
    check(a->getIA32State().readGPR16(0) == 0x1234 &&
          a->getIA32State().readGPR16(3) == 0x0010 &&
          a->getIA32State().readGPR16(6) == 0x0002,
          "reset-entry instruction sequence did not retire expected MOVs");
    check(read16(dynamic_cast<Memory&>(first.getMemory()), 0x12) == 0x1234,
          "reset-entry DS:BX+SI store failed");
}

inline void verifyStateAndSerialization() {
    IA32ISAPlugin plugin;
    plugin.resetToIntelFamily06();
    const auto initial = plugin.serialize_state();
    check(initial.size() == IA32ISAState::kSerializedSize &&
          IA32ISAState::kSerializationVersion == 1,
          "IA-32 state codec changed incompatibly");
    check(plugin.getIA32State().getExecutionProfile() == IA32ExecutionProfile::REAL_ADDRESS,
          "reset did not select real-address profile explicitly");
    check(plugin.getIA32State().readGPR32(2) == 0x00000611U,
          "reset did not select the documented family-06 processor signature");
    plugin.resetToIntelFamily06();
    check(plugin.serialize_state() == initial, "architectural reset is not repeatable");

    IA32ISAPlugin restored;
    check(restored.deserialize_state(initial), "real-address reset state did not restore");
    check(restored.serialize_state() == initial, "real-address state encoding is not deterministic");
    const auto before = restored.serialize_state();
    IA32ISAState invalid = restored.getIA32State();
    invalid.segment(IA32Segment::DS).effectiveLimit = 0x10000U;
    std::vector<uint8_t> malformed(invalid.getStateSize());
    invalid.serialize(malformed.data());
    check(!restored.deserialize_state(malformed), "invalid restored segment limit was accepted");
    check(restored.serialize_state() == before, "malformed restore partially changed CPU state");
    invalid = restored.getIA32State();
    invalid.setEIP(0x10000U);
    malformed.assign(invalid.getStateSize(), 0);
    invalid.serialize(malformed.data());
    check(!restored.deserialize_state(malformed), "out-of-range real-address EIP was accepted");
    check(restored.serialize_state() == before, "invalid EIP restore partially changed CPU state");
    ++cases;
}

inline void verifyVMWorkloads() {
    const std::vector<uint8_t> code = {
        0xBB, 0x10, 0x00,             // mov bx, 0x10
        0xBE, 0x02, 0x00,             // mov si, 2
        0xBD, 0x20, 0x00,             // mov bp, 0x20
        0x8B, 0x00,                   // mov ax, [bx+si] (DS)
        0x8B, 0x42, 0x00,             // mov ax, [bp+si] (SS)
        0x26, 0x8B, 0x00,             // ES override
        0x2E, 0x8B, 0x00,             // CS override
        0x36, 0x8B, 0x00,             // SS override
        0x3E, 0x8B, 0x00,             // DS override
        0x64, 0x8B, 0x00,             // FS override
        0x65, 0x8B, 0x00,             // GS override
        0x66, 0x8B, 0x07,             // 32-bit operand, 16-bit address
        0x67, 0x8B, 0x05, 0x34, 0x12, 0x00, 0x00, // 16-bit operand, 32-bit address
        0x66, 0x67, 0x8B, 0x04, 0x25, 0x45, 0x23, 0x00, 0x00};
    VirtualMachine first(kMemorySize, 1, "IA-32");
    VirtualMachine second(kMemorySize, 1, "IA-32");
    check(first.init() && second.init(), "real-address workload VMs failed to initialize");
    const auto prepare = [&](VirtualMachine& vm) {
        auto* context = vm.getCPUContext(0);
        auto* plugin = context ? dynamic_cast<IA32ISAPlugin*>(context->isaPlugin.get()) : nullptr;
        check(plugin != nullptr, "real-address workload VM lost IA-32 plugin");
        auto& memory = dynamic_cast<Memory&>(vm.getMemory());
        check(plugin->getIA32State().configureRealAddressFixture(kCode, 0x0100, kSelectors),
              "real-address workload profile setup failed");
        check(vm.loadProgram(code.data(), code.size(), kCode),
              "production VM rejected real-address fixture bytes");
        plugin->getIA32State().writeGPR16(5, 0x20);
        write16(memory, kBases[0] + 0x12, 0x1111);
        write16(memory, kBases[1] + 0x12, 0x2222);
        write16(memory, kBases[2] + 0x12, 0x3333);
        write16(memory, kBases[2] + 0x22, 0x5678);
        write16(memory, kBases[3] + 0x12, 0x4444);
        write16(memory, kBases[4] + 0x12, 0x5555);
        write16(memory, kBases[5] + 0x12, 0x6666);
        memory.write<uint32_t>(kBases[3] + 0x10, 0x89ABCDEFU);
        write16(memory, kBases[3] + 0x1234, 0xBEEF);
        memory.write<uint32_t>(kBases[3] + 0x2345, 0x0BADF00DU);
        vm.setEntryPoint(kCode);
        return plugin;
    };
    IA32ISAPlugin* a = prepare(first);
    IA32ISAPlugin* b = prepare(second);
    auto& firstMemory = dynamic_cast<Memory&>(first.getMemory());
    auto& secondMemory = dynamic_cast<Memory&>(second.getMemory());
    const auto restoreMirror = [&](const char* message) {
        check(b->deserialize_state(a->serialize_state()), message);
        secondMemory.RestoreSnapshot(firstMemory.CreateSnapshot());
        check(a->serialize_state() == b->serialize_state() &&
              firstMemory.CreateSnapshot().data == secondMemory.CreateSnapshot().data,
              "restored workload VM checkpoint diverged");
    };
    const std::array<uint32_t, 12> boundaries = {
        0x1003, 0x1006, 0x1009, 0x100B, 0x100E, 0x1011,
        0x1014, 0x1017, 0x101A, 0x101D, 0x1020, 0x1023};
    const std::array<uint16_t, 8> expectedAX = {
        0x89AB, 0x5678, 0x1111, 0x2222, 0x3333, 0x89AB, 0x5555, 0x6666};
    for (size_t index = 0; index < boundaries.size(); ++index) {
        const bool firstStep = first.step();
        const bool secondStep = second.step();
        if (!firstStep || !secondStep) {
            const auto diagnostic = a->getLastDecodeDiagnostic();
            std::ostringstream message;
            message << "production real-address VM step failed at " << index
                    << " stepA=" << firstStep << " stepB=" << secondStep
                    << " status=" << static_cast<unsigned>(diagnostic.status)
                    << " diagnostic=" << diagnostic.message << " disassembly="
                    << a->disassemble(dynamic_cast<Memory&>(first.getMemory()), first.getIP(0));
            check(false, message.str());
        }
        check(true, "production real-address VM step passed");
        check(first.getIP(0) == boundaries[index] && second.getIP(0) == boundaries[index],
              "production real-address VM instruction boundary mismatch");
        if (index >= 3 && index <= 10) {
            const uint32_t expected = expectedAX[index - 3];
            const uint32_t actual = a->getIA32State().readGPR16(0);
            if (actual != expected || b->getIA32State().readGPR16(0) != expected) {
                std::ostringstream message;
                message << "production VM segment default or override mismatch at step "
                        << index << ": actual=0x" << std::hex << actual
                        << " expected=0x" << expected;
                check(false, message.str());
            }
            check(true, "production VM segment default or override matched");
        }
        check(a->serialize_state() == b->serialize_state(),
              "independent real-address workload VMs diverged");
        if (index == 3)
            restoreMirror("16-bit address calculation checkpoint did not restore");
        if (index == 5)
            restoreMirror("segment-override checkpoint did not restore");
        ++cases;
    }
    check(a->getIA32State().readGPR32(0) == 0x89ABCDEFU,
          "production VM 32-bit operand override failed");
    restoreMirror("32-bit operand override checkpoint did not restore");
    const bool addressStepA = first.step();
    const bool addressStepB = second.step();
    if (!addressStepA || !addressStepB || a->getIA32State().readGPR16(0) != 0xBEEF) {
        const auto diagnostic = a->getLastDecodeDiagnostic();
        std::ostringstream message;
        message << "production VM 32-bit address override failed: stepA=" << addressStepA
                << " stepB=" << addressStepB << " AX=0x" << std::hex
                << a->getIA32State().readGPR16(0) << " status="
                << static_cast<unsigned>(diagnostic.status) << " diagnostic=" << diagnostic.message;
        check(false, message.str());
    }
    check(true, "production VM 32-bit address override passed");
    restoreMirror("32-bit address override checkpoint did not restore");
    const bool combinedStepA = first.step();
    const bool combinedStepB = second.step();
    check(combinedStepA && combinedStepB &&
          a->getIA32State().readGPR32(0) == 0x0BADF00DU,
          "production VM combined 32-bit overrides failed");
    check(first.getIP(0) == kCode + code.size() &&
          a->serialize_state() == b->serialize_state(),
          "production VM real-address workload did not stop at its boundary");

    VirtualMachine failing(kMemorySize, 1, "IA-32");
    check(failing.init(), "segment-limit failure VM failed to initialize");
    auto* failingPlugin = dynamic_cast<IA32ISAPlugin*>(
        failing.getCPUContext(0)->isaPlugin.get());
    check(failingPlugin != nullptr, "segment-limit VM lost IA-32 plugin");
    check(failingPlugin->getIA32State().configureRealAddressFixture(kCode, 0x0100, kSelectors),
          "segment-limit VM profile setup failed");
    failingPlugin->getIA32State().writeGPR16(3, 0x20);
    failingPlugin->getIA32State().segment(IA32Segment::DS).effectiveLimit = 0x10;
    const std::vector<uint8_t> failingCode{0x8B, 0x07};
    check(failing.loadProgram(failingCode.data(), failingCode.size(), kCode),
          "segment-limit VM rejected fixture bytes");
    const auto cpuBefore = failingPlugin->serialize_state();
    const auto ramBefore = dynamic_cast<Memory&>(failing.getMemory()).CreateSnapshot().data;
    check(!failing.step() &&
          failingPlugin->getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT,
          "production VM did not surface segment-limit failure");
    check(failingPlugin->serialize_state() == cpuBefore &&
          dynamic_cast<Memory&>(failing.getMemory()).CreateSnapshot().data == ramBefore,
          "production VM segment-limit failure changed CPU state or RAM");
    ++cases;
}

inline void verifyVMControlFlow() {
    const std::vector<uint8_t> code = {
        0x74, 0x03,             // jz call_site
        0xB8, 0x11, 0x11,       // skipped mov ax, 0x1111
        0xE8, 0x02, 0x00,       // call subroutine
        0x90, 0x90,             // return boundary and stop boundary
        0xB8, 0x78, 0x56,       // subroutine: mov ax, 0x5678
        0xC3};                  // ret
    VirtualMachine first(kMemorySize, 1, "IA-32");
    VirtualMachine second(kMemorySize, 1, "IA-32");
    check(first.init() && second.init(), "real-address control-flow VMs failed to initialize");
    const auto prepare = [&](VirtualMachine& vm) {
        auto* context = vm.getCPUContext(0);
        auto* plugin = context ? dynamic_cast<IA32ISAPlugin*>(context->isaPlugin.get()) : nullptr;
        check(plugin != nullptr, "real-address control-flow VM lost IA-32 plugin");
        check(plugin->getIA32State().configureRealAddressFixture(kCode, 0x0100, kSelectors),
              "real-address control-flow state setup failed");
        plugin->getIA32State().setEFLAGS(0x42U);
        check(vm.loadProgram(code.data(), code.size(), kCode),
              "production VM rejected real-address control-flow bytes");
        vm.setEntryPoint(kCode);
        return plugin;
    };
    IA32ISAPlugin* a = prepare(first);
    IA32ISAPlugin* b = prepare(second);
    auto& firstMemory = dynamic_cast<Memory&>(first.getMemory());
    auto& secondMemory = dynamic_cast<Memory&>(second.getMemory());
    const auto mirrorCheckpoint = [&](const char* message) {
        check(b->deserialize_state(a->serialize_state()), message);
        secondMemory.RestoreSnapshot(firstMemory.CreateSnapshot());
    };
    const std::array<uint16_t, 5> boundaries = {0x1005, 0x100A, 0x100D, 0x1008, 0x1009};
    for (size_t index = 0; index < boundaries.size(); ++index) {
        check(first.step() && second.step(), "production real-address control-flow step failed");
        check(first.getIP(0) == boundaries[index] && second.getIP(0) == boundaries[index],
              "production real-address control-flow boundary mismatch");
        check(a->serialize_state() == b->serialize_state() &&
              firstMemory.CreateSnapshot().data == secondMemory.CreateSnapshot().data,
              "production real-address control-flow VMs diverged");
        if (index == 0)
            mirrorCheckpoint("taken-branch checkpoint did not restore in the second VM");
        if (index == 1) {
            check(a->getIA32State().readGPR16(4) == 0x00FE &&
                  read16(firstMemory, kBases[2] + 0x00FE) == 0x1008,
                  "production CALL did not push a 16-bit return offset through SS");
            mirrorCheckpoint("SS stack checkpoint after CALL did not restore");
        }
        if (index == 3)
            check(a->getIA32State().readGPR16(4) == 0x0100,
                  "production RET did not restore the 16-bit SP");
        ++cases;
    }
    check(a->getIA32State().readGPR16(0) == 0x5678,
          "production real-address subroutine did not update AX");
}

inline void verifySegmentDefaultsAndOverrides() {
    Memory memory(kMemorySize, false);
    IA32ISAPlugin plugin;
    const uint16_t axValue = 0x1234;

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x0010);
    plugin.getIA32State().writeGPR16(6, 0x0002);
    plugin.getIA32State().writeGPR16(0, axValue);
    loadCode(memory, {0x89, 0x00}); // mov [bx+si], ax -> DS
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE,
          "DS default store failed");
    check(read16(memory, kBases[3] + 0x12) == axValue,
          "BX+SI default did not select DS");
    ++cases;

    initialize(plugin);
    plugin.getIA32State().writeGPR16(5, 0x0020);
    plugin.getIA32State().writeGPR16(6, 0x0002);
    loadCode(memory, {0x8B, 0x42, 0x00}); // mov ax, [bp+si+0] -> SS
    write16(memory, kBases[2] + 0x22, 0x5678);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0x5678,
          "BP+SI default did not select SS");
    ++cases;

    initialize(plugin);
    plugin.getIA32State().writeGPR32(4, 0x10);
    loadCode(memory, {0x67, 0x8B, 0x04, 0x24}); // 32-bit EA [ESP], word operand.
    write16(memory, kBases[2] + 0x10, 0xA55A);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0xA55A,
          "ESP-based 32-bit effective address did not default to SS");
    ++cases;

    for (size_t index = 0; index < kSegments.size(); ++index) {
        initialize(plugin);
        plugin.getIA32State().writeGPR16(3, 0x10);
        plugin.getIA32State().writeGPR16(6, 2);
        const uint16_t expected = static_cast<uint16_t>(0x8100U + index);
        loadCode(memory, {kSegmentPrefixes[index], 0x8B, 0x00});
        write16(memory, kBases[index] + 0x12, expected);
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
              plugin.getIA32State().readGPR16(0) == expected,
              "segment override did not select the requested hidden base");
        ++cases;
    }

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x10);
    plugin.getIA32State().writeGPR16(6, 2);
    loadCode(memory, {0x64, 0x8D, 0x00}); // FS override is ignored by LEA.
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0x12,
          "LEA incorrectly added the segment base");
    ++cases;
}

inline void verifyAddressSizes() {
    Memory memory(kMemorySize, false);
    IA32ISAPlugin plugin;
    constexpr std::array<int, 8> bases = {3, 3, 5, 5, 6, 7, 5, 3};
    constexpr std::array<int, 8> indexes = {6, 7, 6, 7, -1, -1, -1, -1};
    for (unsigned mod = 0; mod < 3; ++mod) {
        for (unsigned rm = 0; rm < 8; ++rm) {
            const unsigned displacementBytes = mod == 1 ? 1 : mod == 2 ? 2 :
                (rm == 6 ? 2 : 0);
            const uint32_t displacement = mod == 1 ? 0xFEU :
                (mod == 2 ? 0xFFFDU : (rm == 6 ? 0x1234U : 0U));
            const int64_t signedDisplacement = mod == 1 ? -2 :
                (mod == 2 ? -3 : static_cast<int64_t>(displacement));
            std::vector<uint8_t> code{0x8D, static_cast<uint8_t>((mod << 6) | rm)};
            for (unsigned byte = 0; byte < displacementBytes; ++byte)
                code.push_back(static_cast<uint8_t>(displacement >> (8U * byte)));
            initialize(plugin);
            std::array<uint32_t, 8> regs = {
                0xAABBCCDDU, 0x01020304U, 0x11121314U, 0x0003U,
                0x0004U, 0x0020U, 0x0006U, 0x0007U};
            for (size_t reg = 0; reg < regs.size(); ++reg)
                plugin.getIA32State().writeGPR32(reg, regs[reg]);
            loadCode(memory, code);
            const bool direct = mod == 0 && rm == 6;
            uint64_t expected = direct ? static_cast<uint16_t>(displacement)
                                       : static_cast<uint64_t>(signedDisplacement);
            if (!direct && bases[rm] >= 0) expected += regs[bases[rm]];
            if (!direct && indexes[rm] >= 0) expected += regs[indexes[rm]];
            expected &= 0xFFFFU;
            check(plugin.step(memory) == ISAExecutionResult::CONTINUE,
                  "16-bit effective-address form failed");
            check(plugin.getIA32State().readGPR16(0) == expected &&
                  plugin.getIA32State().readGPR32(0) == ((regs[0] & 0xFFFF0000U) | expected),
                  "16-bit effective-address oracle mismatch");
            ++cases;
        }
    }

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0xFFFF);
    plugin.getIA32State().writeGPR16(6, 1);
    loadCode(memory, {0x8D, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0,
          "16-bit effective offset did not wrap at 0xFFFF");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x0020);
    loadCode(memory, {0x66, 0x8B, 0x07}); // 32-bit operand, 16-bit [BX].
    memory.write<uint32_t>(kBases[3] + 0x20, 0x89ABCDEFU);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(0) == 0x89ABCDEFU,
          "operand override changed the default 16-bit address size");

    initialize(plugin);
    loadCode(memory, {0x67, 0x8B, 0x05, 0x34, 0x12, 0x00, 0x00});
    write16(memory, kBases[3] + 0x1234, 0xBEEF);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0xBEEF,
          "address override changed the default 16-bit operand size");

    initialize(plugin);
    loadCode(memory, {0x66, 0x67, 0x8B, 0x04, 0x25, 0x34, 0x12, 0x00, 0x00});
    memory.write<uint32_t>(kBases[3] + 0x1234, 0x0BADF00DU);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(0) == 0x0BADF00DU,
          "combined 32-bit operand/address overrides failed");
    ++cases;

    uint32_t seed = 0x86A5C0DEU;
    auto random = [&]() {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return seed;
    };
    for (unsigned sample = 0; sample < 1024; ++sample) {
        std::array<uint32_t, 8> regs{};
        for (uint32_t& value : regs) value = random();
        const uint8_t sib = static_cast<uint8_t>(random());
        const unsigned mod = 1U + (random() & 1U);
        const uint8_t dispBytes = static_cast<uint8_t>(mod == 1 ? 1 : 4);
        const uint32_t rawDisp = random();
        const int64_t displacement = mod == 1
            ? static_cast<int8_t>(rawDisp & 0xFFU) : static_cast<int32_t>(rawDisp);
        std::vector<uint8_t> code{0x66, 0x67, 0x8D,
            static_cast<uint8_t>((mod << 6) | 4U), sib};
        for (unsigned byte = 0; byte < dispBytes; ++byte)
            code.push_back(static_cast<uint8_t>(rawDisp >> (8U * byte)));
        initialize(plugin);
        for (size_t reg = 0; reg < regs.size(); ++reg)
            plugin.getIA32State().writeGPR32(reg, regs[reg]);
        loadCode(memory, code);
        const unsigned base = sib & 7U;
        const unsigned index = (sib >> 3) & 7U;
        const unsigned scale = 1U << (sib >> 6);
        uint32_t expected = static_cast<uint32_t>(displacement);
        if (!(mod == 0 && base == 5)) expected += regs[base];
        if (index != 4) expected += regs[index] * scale;
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
              plugin.getIA32State().readGPR32(0) == expected,
              "seeded 32-bit ModR/M and SIB address mismatch");
        ++cases;
    }
    check(seed != 0x86A5C0DEU, "deterministic address generator did not advance");
}

inline void verifyFailuresAndPrefixes() {
    Memory memory(kMemorySize, true);
    IA32ISAPlugin plugin;
    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x20);
    plugin.getIA32State().segment(IA32Segment::DS).effectiveLimit = 0x20;
    loadCode(memory, {0x8A, 0x07});
    memory.write<uint8_t>(kBases[3] + 0x20, 0x5A);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR8(0) == 0x5A,
          "byte access at the segment limit was rejected");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x20);
    plugin.getIA32State().segment(IA32Segment::DS).effectiveLimit = 0x20;
    loadCode(memory, {0x8B, 0x07});
    auto beforeState = plugin.serialize_state();
    auto beforeRam = memory.CreateSnapshot().data;
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT,
          "operand crossing the segment limit was not rejected accurately");
    check(plugin.serialize_state() == beforeState && memory.CreateSnapshot().data == beforeRam,
          "segment-limit failure changed CPU state or RAM");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0xFFFF);
    plugin.getIA32State().writeGPR16(6, 1);
    plugin.getIA32State().segment(IA32Segment::DS).effectiveLimit = 0xFFFF;
    loadCode(memory, {0x8A, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE,
          "wrapped 16-bit effective offset was not calculated independently");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0xFFFF);
    loadCode(memory, {0x8B, 0x07});
    beforeState = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT &&
          plugin.serialize_state() == beforeState,
          "multi-byte operand at 0xFFFF wrapped past the segment limit");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x10);
    plugin.getIA32State().segment(IA32Segment::DS).base = 0xFFFFFFF0U;
    loadCode(memory, {0x8A, 0x07});
    beforeState = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT &&
          plugin.serialize_state() == beforeState,
          "linear-address overflow was wrapped or committed");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x10);
    plugin.getIA32State().segment(IA32Segment::DS).valid = false;
    loadCode(memory, {0x8B, 0x07});
    beforeState = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::INVALID_SEGMENT_STATE &&
          plugin.serialize_state() == beforeState,
          "invalid segment state did not fail before access");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x10);
    loadCode(memory, {0x8B, 0x07});
    memory.GetMMU().SetPagePermissions(kBases[3], PermissionFlags::READ);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE,
          "read through a read-only data mapping failed");
    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x10);
    loadCode(memory, {0x89, 0x07});
    memory.GetMMU().SetPagePermissions(kBases[3], PermissionFlags::READ);
    beforeState = plugin.serialize_state();
    beforeRam = memory.CreateSnapshot().data;
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::DATA_FAULT,
          "read-only guest mapping failure was not reported");
    check(plugin.serialize_state() == beforeState && memory.CreateSnapshot().data == beforeRam,
          "read-only mapping failure changed CPU state or RAM");

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x10);
    loadCode(memory, {0x8B, 0x07});
    memory.GetMMU().UnmapPage(kBases[3]);
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::DATA_FAULT,
          "unmapped translated address did not fail");

    initialize(plugin);
    plugin.getIA32State().segment(IA32Segment::CS).effectiveLimit = 0x1000;
    loadCode(memory, {0x66});
    beforeState = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT &&
          plugin.serialize_state() == beforeState,
          "instruction fetch crossing CS limit was not rejected");

    for (const std::vector<uint8_t>& truncated : {
            std::vector<uint8_t>{0x26},
            std::vector<uint8_t>{0x8B},
            std::vector<uint8_t>{0x67, 0x8B, 0x04},
            std::vector<uint8_t>{0x67, 0x8B, 0x05, 0x34},
            std::vector<uint8_t>{0xB8, 0x34}}) {
        Memory shortMemory(kCode + truncated.size(), false);
        initialize(plugin);
        shortMemory.loadBuffer(kCode, truncated);
        beforeState = plugin.serialize_state();
        check(plugin.step(shortMemory) == ISAExecutionResult::EXCEPTION &&
              plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::TRUNCATED_INSTRUCTION &&
              plugin.serialize_state() == beforeState,
              "truncated prefix, ModR/M, SIB, displacement or immediate changed state");
        ++cases;
    }

    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x20);
    plugin.getIA32State().segment(IA32Segment::FS).effectiveLimit = 0x10;
    loadCode(memory, {0x64, 0x8A, 0x07});
    beforeState = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT &&
          plugin.serialize_state() == beforeState,
          "segment override did not enforce the selected segment limit");

    initialize(plugin);
    loadCode(memory, {0x26, 0x64, 0x8B, 0x07});
    plugin.getIA32State().writeGPR16(3, 0x10);
    write16(memory, kBases[4] + 0x10, 0xCAFE);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0xCAFE,
          "last segment override did not win");
    initialize(plugin);
    loadCode(memory, {0x66, 0x66, 0x90});
    check(!plugin.decode(memory).valid &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::UNSUPPORTED_PREFIX,
          "repeated operand-size override policy changed unexpectedly");
    initialize(plugin);
    loadCode(memory, {0x67, 0x67, 0x90});
    check(!plugin.decode(memory).valid &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::UNSUPPORTED_PREFIX,
          "repeated address-size override was accepted");
    initialize(plugin);
    std::vector<uint8_t> maximum(13, 0x26);
    maximum.push_back(0x8B);
    maximum.push_back(0x07);
    loadCode(memory, maximum);
    check(plugin.decode(memory).valid && plugin.getLastDecodeDiagnostic().length == 15,
          "valid 15-byte instruction was rejected");
    maximum.insert(maximum.begin(), 0x26);
    loadCode(memory, maximum);
    check(!plugin.decode(memory).valid &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::INSTRUCTION_TOO_LONG,
          "instruction longer than 15 bytes was accepted");
    initialize(plugin);
    loadCode(memory, {0x2E, 0x90});
    check(!plugin.decode(memory).valid &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::UNSUPPORTED_PREFIX,
          "segment prefix on a non-memory instruction was silently ignored");
    ++cases;
}

inline void verifyStackControlAndContinuation() {
    Memory memory(kMemorySize, false);
    IA32ISAPlugin plugin;
    initialize(plugin, 0x0010);
    plugin.getIA32State().writeGPR32(4, 0xABCD0010U);
    plugin.getIA32State().writeGPR16(0, 0xBEEF);
    loadCode(memory, {0x50});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0xABCD000EU &&
          read16(memory, kBases[2] + 0x0E) == 0xBEEF,
          "16-bit PUSH did not use SS:SP while preserving upper ESP");

    initialize(plugin, 0x0010);
    plugin.getIA32State().writeGPR32(4, 0xABCD0010U);
    plugin.getIA32State().writeGPR32(0, 0x89ABCDEFU);
    loadCode(memory, {0x66, 0x50});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0xABCD000CU &&
          memory.read<uint32_t>(kBases[2] + 0x0C) == 0x89ABCDEFU,
          "32-bit operand override changed stack-address size");

    initialize(plugin, 0x0000);
    plugin.getIA32State().writeGPR32(4, 0xABCD0000U);
    plugin.getIA32State().writeGPR16(0, 0xCAFE);
    loadCode(memory, {0x50});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0xABCDFFFEU &&
          read16(memory, kBases[2] + 0xFFFE) == 0xCAFE,
          "16-bit SP did not wrap independently of the stored operand");

    initialize(plugin, 0x0000);
    plugin.getIA32State().segment(IA32Segment::SS).effectiveLimit = 0x0010;
    plugin.getIA32State().writeGPR16(0, 0x1234);
    loadCode(memory, {0x50});
    const auto stackBefore = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
          plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT &&
          plugin.serialize_state() == stackBefore,
          "stack access beyond SS limit was committed");

    initialize(plugin, 0x0100);
    loadCode(memory, {0xE8, 0x03, 0x00, 0x90, 0x90, 0x90,
                      0xB8, 0x78, 0x56, 0xC3});
    const std::vector<uint8_t> beforeCall = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x1006 &&
          plugin.getIA32State().readGPR16(4) == 0x00FE &&
          read16(memory, kBases[2] + 0x00FE) == 0x1003,
          "near CALL did not save the 16-bit return offset through SS");
    const std::vector<uint8_t> afterCall = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR16(0) == 0x5678 && plugin.getPC() == 0x1009,
          "near relative branch target or MOV in call target failed");

    Memory resumedMemory(kMemorySize, false);
    resumedMemory.RestoreSnapshot(memory.CreateSnapshot());
    IA32ISAPlugin resumed;
    check(resumed.deserialize_state(plugin.serialize_state()),
          "post-call architectural checkpoint did not restore");
    check(resumed.serialize_state() == plugin.serialize_state(),
          "post-call checkpoint encoding changed on restore");
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          resumed.step(resumedMemory) == ISAExecutionResult::CONTINUE,
          "RET continuation failed in one execution context");
    check(plugin.serialize_state() == resumed.serialize_state() &&
          memory.CreateSnapshot().data == resumedMemory.CreateSnapshot().data &&
          plugin.getPC() == 0x1003 && plugin.getIA32State().readGPR16(4) == 0x0100,
          "restored RET continuation differs from uninterrupted execution");
    check(beforeCall.size() == afterCall.size(), "checkpoint codec size changed during CALL");

    initialize(plugin);
    plugin.getIA32State().setEFLAGS(0x42U);
    loadCode(memory, {0x74, 0x02, 0x90, 0x90, 0x90});
    const auto beforeBranch = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x1004,
          "taken 16-bit conditional branch target is wrong");
    IA32ISAPlugin branchResume;
    Memory branchMemory(kMemorySize, false);
    branchMemory.RestoreSnapshot(memory.CreateSnapshot());
    check(branchResume.deserialize_state(beforeBranch) &&
          branchResume.step(branchMemory) == ISAExecutionResult::CONTINUE &&
          branchResume.serialize_state() == plugin.serialize_state(),
          "pre-branch checkpoint did not continue deterministically");
    ++cases;
}

inline void verifyA20Ownership() {
    Memory memory(0x200000, false);
    IA32ISAPlugin plugin;
    initialize(plugin);
    plugin.getIA32State().writeGPR16(3, 0x20);
    plugin.getIA32State().segment(IA32Segment::DS).selector = 0xFFFF;
    plugin.getIA32State().segment(IA32Segment::DS).base = 0xFFFF0;
    loadCode(memory, {0x8A, 0x07});
    memory.write<uint8_t>(0x100010, 0xA5);
    memory.write<uint8_t>(0x000010, 0x5A);
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR8(0) == 0xA5,
          "CPU applied an implicit 20-bit A20 wrap");

    check(plugin.getIA32State().configureRealAddressFixture(0xFFFF, 0, kSelectors),
          "could not configure IP-wrap fixture");
    memory.Clear();
    memory.loadBuffer(0xFFFF, std::vector<uint8_t>{0x90});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0,
          "16-bit IP did not wrap at its active code size");
    ++cases;
}

inline void qualify(const char* fixturePath, const char* referencePath) {
    const auto code = readBytes(fixturePath);
    const auto reference = readReference(referencePath);
    verifyStateAndSerialization();
    compareReferenceFixture(code, reference);
    verifyResetVM(code);
    verifyVMWorkloads();
    verifySegmentDefaultsAndOverrides();
    verifyAddressSizes();
    verifyFailuresAndPrefixes();
    verifyStackControlAndContinuation();
    verifyVMControlFlow();
    verifyA20Ownership();
    std::cout << "IA-32 X86-5 real-address cases=" << cases
              << " assertions=" << assertions << " seed=0x86A5C0DE\n";
}

} // namespace ia32_real_mode_qualification
