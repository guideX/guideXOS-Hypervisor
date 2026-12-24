#include "IA32ISAPlugin.h"
#include "ia32_arithmetic_qualification.h"
#include "ia32_control_flow_qualification.h"
#include "ia32_real_mode_qualification.h"
#include "ia32_memory_qualification.h"
#include "ISAPluginRegistry.h"
#include "VirtualMachine.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef GUIDEXOS_IA32_FIXTURE_BINARY
#error GUIDEXOS_IA32_FIXTURE_BINARY must name the NASM fixture
#endif
#ifndef GUIDEXOS_IA32_REFERENCE_TRACE
#error GUIDEXOS_IA32_REFERENCE_TRACE must name the Unicorn reference trace
#endif
#ifndef GUIDEXOS_IA32_PHASE4_BINARY
#error GUIDEXOS_IA32_PHASE4_BINARY must name the X86-4 NASM fixture
#endif
#ifndef GUIDEXOS_IA32_PHASE4_TRACE
#error GUIDEXOS_IA32_PHASE4_TRACE must name the X86-4 Unicorn trace
#endif
#ifndef GUIDEXOS_IA32_PHASE4_SYMBOLS
#error GUIDEXOS_IA32_PHASE4_SYMBOLS must name the X86-4 checkpoint symbols
#endif
#ifndef GUIDEXOS_IA32_PHASE5_BINARY
#error GUIDEXOS_IA32_PHASE5_BINARY must name the X86-5 reset fixture
#endif
#ifndef GUIDEXOS_IA32_PHASE5_TRACE
#error GUIDEXOS_IA32_PHASE5_TRACE must name the X86-5 Unicorn trace
#endif

namespace {

using namespace ia64;

constexpr uint32_t kFixtureBase = 0x1000;
constexpr uint32_t kInitialStack = 0x90000;
constexpr uint32_t kInitialFlags = 0x202;
constexpr uint32_t kDirectTestIP = 0x100;
constexpr size_t kGuestMemorySize = 1024 * 1024;
constexpr std::array<uint32_t, 8> kInitialGPRs = {
    0xA0B0C000, 0xA1B1C101, 0xA2B2C202, 0xA3B3C303,
    0xA4B4C404, 0xA5B5C505, 0xA6B6C606, 0xA7B7C707};

struct ReferenceStep {
    uint64_t index = 0;
    uint32_t ip = 0;
    uint32_t nextIP = 0;
    uint32_t flags = 0;
    uint32_t flagMask = IA32ISAState::kEflagsAllowedMask;
    std::array<uint32_t, 8> gpr{};
};

struct ControlFlowReferenceStep {
    uint64_t index = 0;
    uint32_t ip = 0;
    uint32_t nextIP = 0;
    uint32_t flags = 0;
    std::array<uint32_t, 8> gpr{};
    uint32_t ramCrc32 = 0;
};

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<uint8_t> readBinary(const char* path) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), std::string("cannot open fixture: ") + path);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>());
}

std::vector<ReferenceStep> readReferenceTrace(const char* path, bool masked = false) {
    std::ifstream input(path);
    require(input.good(), std::string("cannot open reference trace: ") + path);
    std::string line;
    require(static_cast<bool>(std::getline(input, line)), "reference trace is empty");
    std::vector<ReferenceStep> trace;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        std::istringstream row(line);
        std::array<std::string, 13> columns{};
        for (size_t i = 0; i < (masked ? 13U : 12U); ++i) {
            require(static_cast<bool>(row >> columns[i]), "reference trace row is truncated");
        }
        ReferenceStep step;
        step.index = std::stoull(columns[0], nullptr, 10);
        step.ip = static_cast<uint32_t>(std::stoull(columns[1], nullptr, 0));
        step.nextIP = static_cast<uint32_t>(std::stoull(columns[2], nullptr, 0));
        step.flags = static_cast<uint32_t>(std::stoull(columns[3], nullptr, 0));
        if (masked) step.flagMask = static_cast<uint32_t>(std::stoull(columns[4], nullptr, 0));
        for (size_t index = 0; index < step.gpr.size(); ++index) {
            step.gpr[index] = static_cast<uint32_t>(std::stoull(columns[(masked ? 5 : 4) + index], nullptr, 0));
        }
        trace.push_back(step);
    }
    return trace;
}

std::vector<ControlFlowReferenceStep> readControlFlowTrace(const char* path) {
    std::ifstream input(path);
    require(input.good(), std::string("cannot open X86-4 Unicorn trace: ") + path);
    std::string line;
    require(static_cast<bool>(std::getline(input, line)), "X86-4 trace is empty");
    std::vector<ControlFlowReferenceStep> trace;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        std::istringstream row(line);
        std::array<std::string, 13> columns{};
        for (std::string& column : columns)
            require(static_cast<bool>(row >> column), "X86-4 trace row is truncated");
        ControlFlowReferenceStep step;
        step.index = std::stoull(columns[0], nullptr, 0);
        step.ip = static_cast<uint32_t>(std::stoull(columns[1], nullptr, 0));
        step.nextIP = static_cast<uint32_t>(std::stoull(columns[2], nullptr, 0));
        step.flags = static_cast<uint32_t>(std::stoull(columns[3], nullptr, 0));
        for (size_t reg = 0; reg < step.gpr.size(); ++reg)
            step.gpr[reg] = static_cast<uint32_t>(std::stoull(columns[4 + reg], nullptr, 0));
        step.ramCrc32 = static_cast<uint32_t>(std::stoull(columns[12], nullptr, 0));
        trace.push_back(step);
    }
    return trace;
}

std::map<std::string, uint32_t> readControlFlowSymbols(const char* path) {
    std::ifstream input(path);
    require(input.good(), std::string("cannot open X86-4 checkpoint symbols: ") + path);
    std::string line;
    std::getline(input, line);
    std::map<std::string, uint32_t> symbols;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::string name, address;
        if (row >> name >> address)
            symbols[name] = static_cast<uint32_t>(std::stoull(address, nullptr, 0));
    }
    return symbols;
}

uint32_t crc32(const uint8_t* data, size_t size) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> result{};
        for (uint32_t index = 0; index < result.size(); ++index) {
            uint32_t value = index;
            for (unsigned bit = 0; bit < 8; ++bit)
                value = (value >> 1) ^ ((value & 1U) ? 0xEDB88320U : 0U);
            result[index] = value;
        }
        return result;
    }();
    uint32_t value = 0xFFFFFFFFU;
    for (size_t index = 0; index < size; ++index)
        value = (value >> 8) ^ table[(value ^ data[index]) & 0xFFU];
    return ~value;
}

void initializeDirectPlugin(IA32ISAPlugin& plugin,
                            const std::array<uint32_t, 8>& registers = kInitialGPRs) {
    plugin.reset();
    require(plugin.getIA32State().configureFlat32Fixture(kDirectTestIP, 0x3000),
            "could not configure direct flat32 fixture");
    plugin.getIA32State().setEFLAGS(0x003F7FD7U);
    for (size_t index = 0; index < registers.size(); ++index) {
        plugin.getIA32State().writeGPR32(index, registers[index]);
    }
}

void verifyDirectResult(IA32ISAPlugin& plugin,
                        IMemory& memory,
                        const std::vector<uint8_t>& code,
                        const std::array<uint32_t, 8>& expected) {
    memory.loadBuffer(kDirectTestIP, code);
    require(plugin.getInstructionLength(memory, kDirectTestIP) == code.size(),
            "instruction length disagrees with the encoded register form");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE,
            "supported register instruction did not execute");
    require(plugin.getPC() == kDirectTestIP + code.size(),
            "register instruction advanced EIP by the wrong length");
    require(plugin.getIA32State().getEFLAGS() == 0x003F7FD7U,
            "MOV changed EFLAGS");
    for (size_t index = 0; index < expected.size(); ++index) {
        require(plugin.getIA32State().readGPR32(index) == expected[index],
                "register result or alias preservation mismatch");
    }
}

void writeByteModel(std::array<uint32_t, 8>& registers, uint8_t encoding, uint8_t value) {
    const size_t index = encoding & 3U;
    const unsigned shift = encoding < 4 ? 0U : 8U;
    const uint32_t mask = 0xFFU << shift;
    registers[index] = (registers[index] & ~mask) | (static_cast<uint32_t>(value) << shift);
}

void testEveryRegisterDirectCombination() {
    Memory memory(0x4000, false);
    IA32ISAPlugin plugin;

    for (uint8_t opcode : {uint8_t{0x89}, uint8_t{0x8B}}) {
        for (uint8_t reg = 0; reg < 8; ++reg) {
            for (uint8_t rm = 0; rm < 8; ++rm) {
                initializeDirectPlugin(plugin);
                const uint8_t modrm = static_cast<uint8_t>(0xC0U | (reg << 3U) | rm);
                const std::vector<uint8_t> code{opcode, modrm};
                auto expected = kInitialGPRs;
                if (opcode == 0x89) expected[rm] = kInitialGPRs[reg];
                else expected[reg] = kInitialGPRs[rm];
                verifyDirectResult(plugin, memory, code, expected);
            }
        }
    }

    for (uint8_t opcode : {uint8_t{0x88}, uint8_t{0x8A}}) {
        for (uint8_t reg = 0; reg < 8; ++reg) {
            for (uint8_t rm = 0; rm < 8; ++rm) {
                initializeDirectPlugin(plugin);
                const uint8_t modrm = static_cast<uint8_t>(0xC0U | (reg << 3U) | rm);
                const std::vector<uint8_t> code{opcode, modrm};
                auto expected = kInitialGPRs;
                if (opcode == 0x88) {
                    writeByteModel(expected, rm, plugin.getIA32State().readGPR8(reg));
                } else {
                    writeByteModel(expected, reg, plugin.getIA32State().readGPR8(rm));
                }
                verifyDirectResult(plugin, memory, code, expected);
            }
        }
    }

    for (uint8_t opcode : {uint8_t{0x89}, uint8_t{0x8B}}) {
        for (uint8_t reg = 0; reg < 8; ++reg) {
            for (uint8_t rm = 0; rm < 8; ++rm) {
                initializeDirectPlugin(plugin);
                const uint8_t modrm = static_cast<uint8_t>(0xC0U | (reg << 3U) | rm);
                const std::vector<uint8_t> code{0x66, opcode, modrm};
                auto expected = kInitialGPRs;
                const uint8_t destination = opcode == 0x89 ? rm : reg;
                const uint8_t source = opcode == 0x89 ? reg : rm;
                expected[destination] = (expected[destination] & 0xFFFF0000U) |
                                        (kInitialGPRs[source] & 0xFFFFU);
                verifyDirectResult(plugin, memory, code, expected);
            }
        }
    }
}

void testImmediateAndAliasForms() {
    Memory memory(0x4000, false);
    IA32ISAPlugin plugin;
    constexpr std::array<uint8_t, 8> byteValues = {0x00, 0x01, 0x7F, 0x80,
                                                   0xFF, 0x55, 0xAA, 0x34};
    for (uint8_t encoding = 0; encoding < 8; ++encoding) {
        initializeDirectPlugin(plugin);
        const std::vector<uint8_t> code{static_cast<uint8_t>(0xB0U + encoding),
                                        byteValues[encoding]};
        auto expected = kInitialGPRs;
        writeByteModel(expected, encoding, byteValues[encoding]);
        verifyDirectResult(plugin, memory, code, expected);
    }

    constexpr std::array<uint32_t, 3> dwordValues = {0, 0x80000000U, 0xFFFFFFFFU};
    for (uint8_t reg = 0; reg < 8; ++reg) {
        for (uint32_t value : dwordValues) {
            initializeDirectPlugin(plugin);
            std::vector<uint8_t> code{static_cast<uint8_t>(0xB8U + reg),
                                      static_cast<uint8_t>(value),
                                      static_cast<uint8_t>(value >> 8),
                                      static_cast<uint8_t>(value >> 16),
                                      static_cast<uint8_t>(value >> 24)};
            auto expected = kInitialGPRs;
            expected[reg] = value;
            verifyDirectResult(plugin, memory, code, expected);
        }
    }

    constexpr std::array<uint16_t, 3> wordValues = {0, 0x8000U, 0xFFFFU};
    for (uint8_t reg = 0; reg < 8; ++reg) {
        for (uint16_t value : wordValues) {
            initializeDirectPlugin(plugin);
            const std::vector<uint8_t> code{0x66, static_cast<uint8_t>(0xB8U + reg),
                                            static_cast<uint8_t>(value),
                                            static_cast<uint8_t>(value >> 8)};
            auto expected = kInitialGPRs;
            expected[reg] = (expected[reg] & 0xFFFF0000U) | value;
            verifyDirectResult(plugin, memory, code, expected);
        }
    }

    // Overlap-sensitive moves are evaluated from the old source before writeback.
    for (const std::vector<uint8_t>& code : {
             std::vector<uint8_t>{0x89, 0xC0},             // mov eax,eax
             std::vector<uint8_t>{0x88, 0xE4},             // mov ah,ah
             std::vector<uint8_t>{0x8A, 0xC4},             // mov al,ah
             std::vector<uint8_t>{0x88, 0xC4},             // mov ah,al
             std::vector<uint8_t>{0x66, 0x89, 0xC0}}) {   // mov ax,ax
        initializeDirectPlugin(plugin);
        auto expected = kInitialGPRs;
        if (code[0] == 0x8A) writeByteModel(expected, 0, plugin.getIA32State().readGPR8(4));
        if (code[0] == 0x88 && code[1] == 0xC4) {
            writeByteModel(expected, 4, plugin.getIA32State().readGPR8(0));
        }
        verifyDirectResult(plugin, memory, code, expected);
    }
}

void checkDecodeFailure(IA32ISAPlugin& plugin,
                        Memory& memory,
                        uint32_t ip,
                        const std::vector<uint8_t>& code,
                        IA32DecodeStatus expectedStatus,
                        bool expectedDecodeValid,
                        size_t expectedLength = 0) {
    memory.Clear();
    initializeDirectPlugin(plugin);
    plugin.getIA32State().setEIP(ip);
    if (!code.empty()) memory.loadBuffer(ip, code);
    const std::vector<uint8_t> before = plugin.serialize_state();
    const ISADecodeResult decoded = plugin.decode(memory);
    const IA32DecodeDiagnostic diagnostic = plugin.getLastDecodeDiagnostic();
    require(diagnostic.status == expectedStatus, "decoder returned the wrong failure class");
    require(diagnostic.length == expectedLength, "decoder reported the wrong failure length");
    require(decoded.valid == expectedDecodeValid, "decoder validity classification mismatch");
    require(plugin.serialize_state() == before, "decode failure mutated architectural state");
    require(plugin.execute(memory, decoded) == ISAExecutionResult::EXCEPTION,
            "unsupported or failed decode was allowed to execute");
    require(plugin.serialize_state() == before, "failed execution mutated architectural state");
}

void testDecoderFailureClassification() {
    Memory memory(0x1000, false);
    IA32ISAPlugin plugin;

    checkDecodeFailure(plugin, memory, 0x0FFD, {0xB8, 0x34, 0x12},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 3);
    checkDecodeFailure(plugin, memory, 0x0FFD, {0x66, 0xB8, 0x34},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 3);
    checkDecodeFailure(plugin, memory, 0x0FFF, {0xB0},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 1);
    checkDecodeFailure(plugin, memory, 0x0FFF, {0x89},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 1);
    checkDecodeFailure(plugin, memory, 0x0FFE, {0x89, 0x04},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 2);
    checkDecodeFailure(plugin, memory, 0x0FFE, {0x89, 0x45},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0x3E, 0x90},
                       IA32DecodeStatus::UNSUPPORTED_PREFIX, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xF0, 0x90},
                       IA32DecodeStatus::INVALID_ENCODING, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0x62},
                       IA32DecodeStatus::UNSUPPORTED_OPCODE, false, 0);
    checkDecodeFailure(plugin, memory, 0x0FFF, {0xFF},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 1);
    checkDecodeFailure(plugin, memory, 0x0FFE, {0x83, 0xC0},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 2);
    checkDecodeFailure(plugin, memory, 0x0FFD, {0x81, 0xC0, 0x12},
                       IA32DecodeStatus::TRUNCATED_INSTRUCTION, false, 3);
    checkDecodeFailure(plugin, memory, 0x0100, {0x8D, 0xC0},
                       IA32DecodeStatus::INVALID_ENCODING, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xF6, 0xC8},
                       IA32DecodeStatus::INVALID_ENCODING, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xF6, 0xE0},
                       IA32DecodeStatus::VALID_UNIMPLEMENTED, true, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xFE, 0xD0},
                       IA32DecodeStatus::INVALID_ENCODING, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xFF, 0x18},
                       IA32DecodeStatus::VALID_UNIMPLEMENTED, true, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xFF, 0xD8},
                       IA32DecodeStatus::INVALID_ENCODING, false, 2);
    checkDecodeFailure(plugin, memory, 0x0100, {0xF0, 0x01, 0xC0},
                       IA32DecodeStatus::INVALID_ENCODING, false, 3);
    checkDecodeFailure(plugin, memory, 0x0100, {0xF0, 0x01, 0x00},
                       IA32DecodeStatus::UNSUPPORTED_PREFIX, false, 3);
    checkDecodeFailure(plugin, memory, 0x0100, {0xF4},
                       IA32DecodeStatus::VALID_UNIMPLEMENTED, true, 0);

    std::vector<uint8_t> fifteenPrefixes(15, 0x66);
    checkDecodeFailure(plugin, memory, 0x0100, fifteenPrefixes,
                       IA32DecodeStatus::INSTRUCTION_TOO_LONG, false, 15);
    checkDecodeFailure(plugin, memory, 0x1000, {}, IA32DecodeStatus::FETCH_FAULT, false, 0);

    memory.Clear();
    initializeDirectPlugin(plugin);
    plugin.getIA32State().setEIP(0x0100);
    plugin.getIA32State().segment(IA32Segment::CS).effectiveLimit = 0x0100;
    memory.loadBuffer(0x0100, std::vector<uint8_t>{0xB8, 1, 2, 3, 4});
    const std::vector<uint8_t> before = plugin.serialize_state();
    const ISADecodeResult limited = plugin.decode(memory);
    require(!limited.valid && plugin.getLastDecodeDiagnostic().status == IA32DecodeStatus::SEGMENT_LIMIT,
            "CS limit crossing was not classified");
    require(plugin.serialize_state() == before, "segment-limit failure mutated state");
}

void testSerializationAndContinuation(const std::vector<uint8_t>& fixture) {
    Memory memory(0x4000, false);
    IA32ISAPlugin source;
    initializeDirectPlugin(source);
    source.getIA32State().writeGPR32(4, kInitialStack);
    source.getIA32State().setEIP(kFixtureBase);
    source.getIA32State().segment(IA32Segment::CS).base = 0;
    source.getIA32State().segment(IA32Segment::CS).effectiveLimit = 0xFFFFFFFFU;
    const std::vector<uint8_t> stateBytes = source.serialize_state();
    require(stateBytes.size() == IA32ISAState::kSerializedSize, "IA-32 state size drifted");
    require(stateBytes[0] == 'G' && stateBytes[1] == 'X' &&
            stateBytes[2] == '3' && stateBytes[3] == '2', "IA-32 state magic mismatch");
    IA32ISAPlugin restored;
    require(restored.deserialize_state(stateBytes), "valid IA-32 state failed to restore");
    require(restored.serialize_state() == stateBytes, "IA-32 state round-trip changed bytes");
    require(!restored.deserialize_state(std::vector<uint8_t>(stateBytes.begin(), stateBytes.end() - 1)),
            "truncated IA-32 state was accepted");
    require(restored.serialize_state() == stateBytes, "rejected restore changed existing state");

    std::vector<uint8_t> badVersion = stateBytes;
    badVersion[4] = 0xFF;
    require(!restored.deserialize_state(badVersion), "unknown IA-32 state version was accepted");
    require(restored.serialize_state() == stateBytes, "unknown-version restore mutated state");

    std::vector<uint8_t> badSegment = stateBytes;
    badSegment[80] ^= 1; // SS selector in the fixed little-endian state record.
    require(!restored.deserialize_state(badSegment), "inconsistent flat fixture segment was accepted");
    require(restored.serialize_state() == stateBytes, "invalid-segment restore mutated state");

    // Exercise the plugin decoder after restoring, using identical code bytes.
    memory.loadBuffer(kFixtureBase, fixture);
    const ISADecodeResult decoded = restored.decode(memory);
    require(decoded.valid && restored.getLastDecodeDiagnostic().status == IA32DecodeStatus::OK,
            "restored architectural state did not resume decoding");
}

void compareVMState(VirtualMachine& vm,
                    IA32ISAPlugin& plugin,
                    const ReferenceStep& expected,
                    bool takeStep) {
    if (takeStep) {
        require(vm.getIP(0) == expected.ip, "VM EIP before instruction differs from Unicorn trace");
        require(vm.step(), "production VirtualMachine stopped before fixture boundary");
    } else {
        require(vm.getIP(0) == expected.nextIP,
                "VM EIP after instruction differs from Unicorn trace");
    }
    require(vm.getIP(0) == expected.nextIP, "VM EIP after instruction differs from Unicorn trace");
    require(((plugin.getIA32State().getEFLAGS() ^ expected.flags) & expected.flagMask) == 0,
            "VM EFLAGS differs from Unicorn trace");
    for (size_t index = 0; index < expected.gpr.size(); ++index) {
        require(plugin.getIA32State().readGPR32(index) == expected.gpr[index],
                "VM GPR differs from Unicorn trace");
        require(vm.getCPUContext(0)->cpu->readGR(index) == expected.gpr[index],
                "CPU register interface did not expose IA-32 state");
    }
}

void prepareVM(VirtualMachine& vm,
               const std::vector<uint8_t>& fixture,
               bool configureState) {
    require(vm.init(), "production VirtualMachine failed to initialize");
    require(vm.loadProgram(fixture.data(), fixture.size(), kFixtureBase),
            "VirtualMachine did not load NASM machine code");
    auto* context = vm.getCPUContext(0);
    require(context != nullptr && context->isaPlugin != nullptr && context->cpu != nullptr,
            "VirtualMachine did not create a registered ISA CPU");
    auto* plugin = dynamic_cast<IA32ISAPlugin*>(context->isaPlugin.get());
    require(plugin != nullptr, "ISA registry did not construct the IA-32 plugin");
    if (configureState) {
        require(plugin->getIA32State().configureFlat32Fixture(kFixtureBase, kInitialStack),
                "could not initialize the documented flat32 fixture");
        plugin->getIA32State().setEFLAGS(kInitialFlags);
        vm.setEntryPoint(kFixtureBase);
    }
}

void compareControlFlowStep(VirtualMachine& vm,
                            IA32ISAPlugin& plugin,
                            const ControlFlowReferenceStep& expected,
                            bool takeStep) {
    if (takeStep) {
        require(vm.getIP(0) == expected.ip, "X86-4 production instruction boundary differs from Unicorn");
        if (!vm.step()) {
            const IA32DecodeDiagnostic diagnostic = plugin.getLastDecodeDiagnostic();
            std::ostringstream message;
            message << "X86-4 production VM stopped at 0x" << std::hex << expected.ip
                    << " status=" << static_cast<unsigned>(diagnostic.status)
                    << " length=" << diagnostic.length << " message=" << diagnostic.message;
            throw std::runtime_error(message.str());
        }
    }
    require(vm.getIP(0) == expected.nextIP, "X86-4 EIP differs from Unicorn");
    require(((plugin.getIA32State().getEFLAGS() ^ expected.flags) &
             IA32ISAState::kEflagsAllowedMask) == 0, "X86-4 EFLAGS differs from Unicorn");
    for (size_t reg = 0; reg < expected.gpr.size(); ++reg) {
        require(plugin.getIA32State().readGPR32(reg) == expected.gpr[reg],
                "X86-4 GPR differs from Unicorn");
        require(vm.getCPUContext(0)->cpu->readGR(reg) == expected.gpr[reg],
                "X86-4 shared CPU register view differs from plugin state");
    }
    const IMemory& memory = vm.getMemory();
    require(crc32(memory.GetRawData(), memory.GetTotalSize()) == expected.ramCrc32,
            "X86-4 guest RAM differs from Unicorn at an instruction boundary");
}

void continueControlFlowCheckpoint(const std::vector<uint8_t>& fixture,
                                   const std::vector<ControlFlowReferenceStep>& trace,
                                   size_t checkpointIndex,
                                   VirtualMachine& source,
                                   IA32ISAPlugin& sourcePlugin,
                                   uint64_t& comparedBoundaries) {
    const std::vector<uint8_t> state = sourcePlugin.serialize_state();
    VirtualMachine resumed(kGuestMemorySize, 1, "IA-32");
    prepareVM(resumed, fixture, false);
    resumed.getMemory().loadBuffer(0, source.getMemory().GetRawData(), source.getMemory().GetTotalSize());
    auto* plugin = dynamic_cast<IA32ISAPlugin*>(resumed.getCPUContext(0)->isaPlugin.get());
    require(plugin != nullptr && plugin->deserialize_state(state), "X86-4 checkpoint state restore failed");
    require(plugin->serialize_state() == state, "X86-4 checkpoint bytes changed during restore");
    for (size_t index = checkpointIndex; index < trace.size(); ++index) {
        require(trace[index].index == index, "X86-4 reference step index changed");
        compareControlFlowStep(resumed, *plugin, trace[index], true);
        ++comparedBoundaries;
    }
}

void testX86Phase4ProductionFixture() {
    const std::vector<uint8_t> fixture = readBinary(GUIDEXOS_IA32_PHASE4_BINARY);
    const std::vector<ControlFlowReferenceStep> trace = readControlFlowTrace(GUIDEXOS_IA32_PHASE4_TRACE);
    const std::map<std::string, uint32_t> symbols = readControlFlowSymbols(GUIDEXOS_IA32_PHASE4_SYMBOLS);
    require(fixture.size() == 0x8026 && trace.size() == 509,
            "X86-4 fixture binary or retired instruction count changed");
    require(symbols.at("program_end") == trace.back().nextIP,
            "X86-4 reference did not stop at the program_end label");

    VirtualMachine first(kGuestMemorySize, 1, "IA-32");
    VirtualMachine second(kGuestMemorySize, 1, "IA-32");
    prepareVM(first, fixture, true);
    prepareVM(second, fixture, true);
    auto* firstPlugin = dynamic_cast<IA32ISAPlugin*>(first.getCPUContext(0)->isaPlugin.get());
    auto* secondPlugin = dynamic_cast<IA32ISAPlugin*>(second.getCPUContext(0)->isaPlugin.get());
    require(firstPlugin != nullptr && secondPlugin != nullptr, "X86-4 production ISA registration failed");
    require(firstPlugin->getVersion() == "X86-5" &&
            firstPlugin->hasFeature("x86-4-control-flow-stack") &&
            firstPlugin->hasFeature("x86-5-real-address-reset"),
            "registered production plugin does not advertise X86-5");

    const std::array<const char*, 11> checkpointNames = {
        "cp_before_taken_jcc", "cp_before_not_taken_jcc", "cp_before_call", "cp_after_call",
        "cp_nested_frame", "cp_before_ret", "cp_before_push", "cp_before_pop",
        "cp_after_stack_write", "cp_before_indirect_memory_call", "cp_before_ret_imm"};
    std::set<uint32_t> requiredCheckpoints;
    for (const char* name : checkpointNames) requiredCheckpoints.insert(symbols.at(name));
    std::set<uint32_t> visitedCheckpoints;
    uint64_t continuationBoundaries = 0;
    uint64_t continuationSteps = 0;
    uint64_t comparedBoundaries = 0;

    for (size_t index = 0; index < trace.size(); ++index) {
        const auto& expected = trace[index];
        require(expected.index == index, "X86-4 trace step numbering is not contiguous");
        if (requiredCheckpoints.count(expected.ip)) {
            visitedCheckpoints.insert(expected.ip);
            continueControlFlowCheckpoint(fixture, trace, index, first, *firstPlugin,
                                          continuationSteps);
            ++continuationBoundaries;
        }
        compareControlFlowStep(first, *firstPlugin, expected, true);
        compareControlFlowStep(second, *secondPlugin, expected, true);
        require(firstPlugin->serialize_state() == secondPlugin->serialize_state(),
                "independent X86-4 production VMs diverged");
        ++comparedBoundaries;
    }
    require(visitedCheckpoints == requiredCheckpoints, "one or more requested X86-4 checkpoints were not reached");
    require(first.getIP(0) == symbols.at("program_end") && second.getIP(0) == first.getIP(0),
            "X86-4 production VM did not stop at its external instruction boundary");
    require(firstPlugin->getIA32State().readGPR32(4) == kInitialStack,
            "X86-4 workload did not restore ESP after nested calls and stack cleanup");
    const IMemory& memory = first.getMemory();
    require(memory.read<uint32_t>(0x9000) == 5050, "sum(1..100) workload signature is not 5050");
    require(memory.read<uint32_t>(0x9004) == 5053, "nested framed call signature is wrong");
    require(memory.read<uint32_t>(0x9008) == 0xFFFFFF80U, "imm8 PUSH sign-extension signature is wrong");
    require(memory.read<uint8_t>(0x900C) == 0xFF && memory.read<uint8_t>(0x900D) == 0x80,
            "16-bit immediate PUSH signature is wrong");
    require(memory.read<uint32_t>(0x900E) == 1 && memory.read<uint32_t>(0x9012) == 1,
            "signed and unsigned comparison signatures are wrong");
    require(memory.read<uint32_t>(0x9016) == 0xB16B00B5U &&
            memory.read<uint32_t>(0x901A) == 0xC0DEC0DEU,
            "indirect CALL memory signatures are wrong");
    require(memory.read<uint32_t>(0x901E) == 0x33, "RET imm16 cleanup workload signature is wrong");
    std::cout << "IA-32 X86-4 fixture instructions=" << trace.size()
              << " two_vm_boundaries=" << 2 * comparedBoundaries
              << " checkpoint_continuations=" << continuationBoundaries
              << " continuation_steps=" << continuationSteps << "\n";
}

void testProductionVMFixture(const std::vector<uint8_t>& fixture,
                             const std::vector<ReferenceStep>& trace) {
    require(ISAPluginRegistry::instance().isRegistered("IA-32"),
            "IA-32 ISA was not registered");
    require(!fixture.empty() && trace.size() == 37,
            "independent fixture or expected instruction count changed");

    VirtualMachine vm(kGuestMemorySize, 1, "IA-32");
    prepareVM(vm, fixture, true);
    auto* primary = dynamic_cast<IA32ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
    require(primary != nullptr, "primary VM lost IA-32 plugin type");

    constexpr size_t checkpointAfter = 18;
    std::unique_ptr<VirtualMachine> resumed;
    IA32ISAPlugin* resumedPlugin = nullptr;
    for (size_t index = 0; index < checkpointAfter; ++index) {
        require(trace[index].index == index, "reference trace step index mismatch");
        require(vm.getIP(0) == trace[index].ip, "VM instruction start differs from reference");
        require(vm.step(), "VM failed during pre-checkpoint fixture execution");
        compareVMState(vm, *primary, trace[index], false);
    }

    const std::vector<uint8_t> checkpoint = primary->serialize_state();
    resumed = std::make_unique<VirtualMachine>(kGuestMemorySize, 1, "IA-32");
    prepareVM(*resumed, fixture, false);
    resumedPlugin = dynamic_cast<IA32ISAPlugin*>(resumed->getCPUContext(0)->isaPlugin.get());
    require(resumedPlugin != nullptr && resumedPlugin->deserialize_state(checkpoint),
            "second production VM rejected serialized architectural checkpoint");
    require(resumedPlugin->serialize_state() == checkpoint,
            "restored VM checkpoint is not byte-for-byte deterministic");

    for (size_t index = checkpointAfter; index < trace.size(); ++index) {
        require(trace[index].index == index, "reference trace step index mismatch");
        compareVMState(vm, *primary, trace[index], true);
        compareVMState(*resumed, *resumedPlugin, trace[index], true);
    }

    require(vm.getIP(0) == kFixtureBase + fixture.size(),
            "VM did not stop exactly at the externally controlled fixture boundary");
    require(resumed->getIP(0) == vm.getIP(0), "restored VM continuation ended at a different EIP");
    require(resumedPlugin->serialize_state() == primary->serialize_state(),
            "resumed VM architectural state diverged from the uninterrupted VM");
}

void testArithmeticVMFixtures() {
    bool cfBeforeAdc = false, cfBeforeSbb = false, differentSignOverflow = false;
    bool multipleFlags = false, distinctHighBytes = false;
    size_t retired = 0, continuations = 0;
    std::ofstream productionTrace;
    if (const char* path = std::getenv("GUIDEXOS_IA32_TRACE_OUTPUT")) {
        productionTrace.open(path, std::ios::binary);
        require(productionTrace.good(), "cannot open production trace output");
        productionTrace << "fixture\tstep\tip\tnext_ip\teflags\tmask\tEAX\tECX\tEDX\tEBX\tESP\tEBP\tESI\tEDI\n";
    }
    for (unsigned fixtureNumber = 1; fixtureNumber <= 7; ++fixtureNumber) {
        const std::string stem = std::string(GUIDEXOS_IA32_PHASE2_DIR) + "/x86_phase2_" +
                                 std::to_string(fixtureNumber);
        const auto code = readBinary((stem + ".bin").c_str());
        const auto trace = readReferenceTrace((stem + ".tsv").c_str(), true);
        require(!code.empty() && !trace.empty(), "empty arithmetic fixture");
        VirtualMachine first(kGuestMemorySize, 1, "IA-32");
        VirtualMachine second(kGuestMemorySize, 1, "IA-32");
        VirtualMachine resumed(kGuestMemorySize, 1, "IA-32");
        prepareVM(first, code, true);
        prepareVM(second, code, true);
        prepareVM(resumed, code, false);
        const auto pluginOf = [](VirtualMachine& vm) {
            auto* plugin = dynamic_cast<IA32ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
            require(plugin != nullptr, "arithmetic fixture lost IA-32 plugin");
            return plugin;
        };
        auto* a = pluginOf(first);
        auto* b = pluginOf(second);
        auto* c = pluginOf(resumed);
        std::vector<std::vector<uint8_t>> checkpoints;
        for (size_t index = 0; index < trace.size(); ++index) {
            const auto& step = trace[index];
            require(step.index == index && first.getIP(0) == step.ip, "arithmetic trace index or EIP");
            const auto& state = a->getIA32State();
            const uint32_t flags = state.getEFLAGS();
            const uint8_t opcode = code[step.ip - kFixtureBase];
            size_t offset = step.ip - kFixtureBase;
            if (opcode == 0x66) ++offset;
            const uint8_t op = code[offset];
            const bool group = op == 0x80 || op == 0x81 || op == 0x83;
            const unsigned extension = group ? (code[offset + 1] >> 3) & 7U : 8U;
            if (flags & 1U) {
                cfBeforeAdc |= (op >= 0x10 && op <= 0x15) || extension == 2;
                cfBeforeSbb |= (op >= 0x18 && op <= 0x1D) || extension == 3;
            }
            differentSignOverflow |= ((flags >> 7) & 1U) != ((flags >> 11) & 1U);
            const uint32_t arithmeticFlags = flags & 0x8D5U;
            multipleFlags |= arithmeticFlags != 0 && (arithmeticFlags & (arithmeticFlags - 1)) != 0;
            std::array<unsigned, 4> high{};
            for (unsigned j = 0; j < 4; ++j) high[j] = state.readGPR8(static_cast<uint8_t>(j + 4));
            bool unique = true;
            for (unsigned j = 0; j < 4; ++j) for (unsigned k = j + 1; k < 4; ++k)
                unique &= high[j] != high[k];
            distinctHighBytes |= unique;
            checkpoints.push_back(a->serialize_state());
            compareVMState(first, *a, step, true);
            compareVMState(second, *b, step, true);
            require(a->serialize_state() == b->serialize_state(), "independent VM state diverged");
            if (productionTrace.is_open()) {
                const auto& after = a->getIA32State();
                productionTrace << std::dec << fixtureNumber << '\t' << index << std::hex
                    << "\t0x" << step.ip << "\t0x" << after.getEIP()
                    << "\t0x" << after.getEFLAGS() << "\t0x" << step.flagMask;
                for (uint32_t reg : after.generalRegisters()) productionTrace << "\t0x" << reg;
                productionTrace << '\n';
            }
            ++retired;
        }
        require(first.getIP(0) == kFixtureBase + code.size(), "arithmetic fixture boundary");
        const auto finalState = a->serialize_state();
        for (size_t index = 0; index < checkpoints.size(); ++index) {
            require(c->deserialize_state(checkpoints[index]), "arithmetic checkpoint rejected");
            require(c->serialize_state() == checkpoints[index], "checkpoint round-trip mismatch");
            for (size_t next = index; next < trace.size(); ++next)
                compareVMState(resumed, *c, trace[next], true);
            require(c->serialize_state() == finalState, "checkpoint continuation diverged");
            ++continuations;
        }
    }
    std::cout << "Checkpoint coverage ADC_CF=" << cfBeforeAdc << " SBB_CF=" << cfBeforeSbb
              << " SF_OF=" << differentSignOverflow << " multiple=" << multipleFlags
              << " high_bytes=" << distinctHighBytes << "\n";
    require(cfBeforeAdc && cfBeforeSbb && differentSignOverflow && multipleFlags && distinctHighBytes,
            "required checkpoint boundaries were not exercised");
    if (productionTrace.is_open()) {
        productionTrace.close();
        require(!productionTrace.fail(), "cannot write production trace");
    }
    std::cout << "IA-32 phase 2 fixtures=7 reference steps=" << retired
              << " checkpoint continuations=" << continuations << "\n";
}

} // namespace

int main() {
    try {
        const std::vector<uint8_t> fixture = readBinary(GUIDEXOS_IA32_FIXTURE_BINARY);
        const std::vector<ReferenceStep> trace = readReferenceTrace(GUIDEXOS_IA32_REFERENCE_TRACE);
        testEveryRegisterDirectCombination();
        testImmediateAndAliasForms();
        testDecoderFailureClassification();
        testSerializationAndContinuation(fixture);
        testProductionVMFixture(fixture, trace);
        ia32_qualification::qualifyArithmetic();
        testArithmeticVMFixtures();
        ia32_memory_qualification::qualify(GUIDEXOS_IA32_PHASE2_DIR);
        testX86Phase4ProductionFixture();
        ia32_control_flow_qualification::qualify();
        ia32_real_mode_qualification::qualify(GUIDEXOS_IA32_PHASE5_BINARY,
                                              GUIDEXOS_IA32_PHASE5_TRACE);
        std::cout << "IA-32 arithmetic cases=" << ia32_qualification::cases
                  << " checks=" << ia32_qualification::checks << " seed=0x86A2C0DE\n";
        std::cout << "IA-32 control-flow cases=" << ia32_control_flow_qualification::cases
                  << " checks=" << ia32_control_flow_qualification::checks << "\n";
        std::cout << "IA-32 X86-1 through X86-5 state, decode, semantics and VM qualification passed\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "IA-32 X86-1 through X86-5 qualification failed: " << exception.what() << "\n";
        return 1;
    }
}
