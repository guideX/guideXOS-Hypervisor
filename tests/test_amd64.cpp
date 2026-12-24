#include "AMD64ISAPlugin.h"
#include "VirtualMachine.h"
#include "cpu.h"
#include "memory.h"

#include <array>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

void runAMD64MemoryTests();

#ifndef GUIDE_XOS_HAS_AMD64_NATIVE_REFERENCE
#define GUIDE_XOS_HAS_AMD64_NATIVE_REFERENCE 0
#endif

#ifndef GUIDE_XOS_AMD64_CHECKED_FIXTURE_PATH
#define GUIDE_XOS_AMD64_CHECKED_FIXTURE_PATH ""
#endif

#if GUIDE_XOS_HAS_AMD64_NATIVE_REFERENCE
extern "C" void amd64_reference_run(uint64_t* result);
#endif

namespace {

size_t foundationChecks = 0;

void require(bool condition, const std::string& message) {
    ++foundationChecks;
    if (!condition) throw std::runtime_error(message);
}

void runOne(ia64::AMD64ISAPlugin& cpu, ia64::IMemory& memory,
            const std::string& expectedDisassembly = {}) {
    const uint64_t address = cpu.getPC();
    const size_t reportedLength = cpu.getInstructionLength(memory, address);
    const ia64::ISADecodeResult decoded = cpu.decode(memory);
    require(decoded.valid, "decode failed: " + decoded.disassembly + " / " + cpu.lastDiagnostic());
    require(reportedLength == decoded.instructionLength,
            "instruction length query disagrees with decoded length");
    if (!expectedDisassembly.empty()) {
        require(decoded.disassembly == expectedDisassembly,
                "unexpected disassembly: " + decoded.disassembly);
    }
    require(cpu.execute(memory, decoded) == ia64::ISAExecutionResult::CONTINUE,
            "instruction did not continue: " + cpu.lastDiagnostic());
    require(cpu.getPC() == decoded.instructionAddress + decoded.instructionLength,
            "RIP did not advance by decoded instruction length");
}

void testStateAliasingAndFlags() {
    ia64::AMD64State state;
    require(state.getRFLAGS() == 0x2, "initial RFLAGS must have fixed bit 1 set");
    state.setRegister(0, 0x1122334455667788ULL);
    state.writeRegister(0, 32, 0xAABBCCDD);
    require(state.getRegister(0) == 0xAABBCCDD,
            "32-bit destination write must zero-extend");
    state.setRegister(0, 0x1122334455667788ULL);
    state.writeRegister(0, 16, 0xABCD);
    require(state.getRegister(0) == 0x112233445566ABCDULL,
            "16-bit write must preserve upper bits");
    state.writeRegister(0, 8, 0xEF);
    require(state.getRegister(0) == 0x112233445566ABEFULL,
            "low byte write must preserve other bits");
    state.writeRegister(0, 8, 0x98, true);
    require(state.getRegister(0) == 0x11223344556698EFULL,
            "legacy high byte write must target bits 8..15 only");
    for (size_t index = 1; index < 4; ++index) {
        state.setRegister(index, 0xAABBCCDDEEFF0011ULL + index);
        state.writeRegister(index, 8, 0x80U + index, true);
        require(state.readRegister(index, 8, true) == 0x80U + index &&
                (state.getRegister(index) & 0xFF00ULL) == ((0x80U + index) << 8),
                "legacy CH, DH, or BH alias write/read failed");
    }
    state.writeRegister(15, 64, 0xFEDCBA9876543210ULL);
    require(state.getRegister(15) == 0xFEDCBA9876543210ULL,
            "extended register state must be represented");
    state.setRFLAGS(~0ULL);
    require((state.getRFLAGS() & 0x2) != 0 &&
            (state.getRFLAGS() & ((1ULL << 3) | (1ULL << 5) | (1ULL << 15))) == 0 &&
            (state.getRFLAGS() >> 22) == 0,
            "reserved and fixed RFLAGS bits were not normalized");

    std::array<uint8_t, ia64::AMD64State::kSerializedSize> bytes{};
    state.serialize(bytes.data());
    ia64::AMD64State restored;
    restored.deserialize(bytes.data());
    require(restored.getRegister(0) == state.getRegister(0) &&
            restored.getRegister(15) == state.getRegister(15) &&
            restored.getRFLAGS() == state.getRFLAGS(),
            "AMD64 architectural state serialization round trip failed");
}

void testBoundedFetchAndDecode() {
    {
        ia64::Memory memory(1, false);
        memory.write<uint8_t>(0, 0x90);
        ia64::AMD64ISAPlugin cpu;
        const auto decoded = cpu.decode(memory);
        require(decoded.valid && decoded.instructionLength == 1 && decoded.disassembly == "nop",
                "one-byte NOP must not require 15 readable bytes");
    }
    {
        ia64::Memory memory(1, false);
        memory.write<uint8_t>(0, 0xB8);
        ia64::AMD64ISAPlugin cpu;
        const auto decoded = cpu.decode(memory);
        require(!decoded.valid && decoded.instructionLength == 1 &&
                cpu.lastDiagnostic().find("truncated") != std::string::npos,
                "truncated immediate must report a bounded fetch failure");
    }
    {
        std::vector<uint8_t> prefixes(15, 0x66);
        ia64::Memory memory(16, false);
        memory.loadBuffer(0, prefixes);
        memory.write<uint8_t>(15, 0x90);
        ia64::AMD64ISAPlugin cpu;
        const auto decoded = cpu.decode(memory);
        require(!decoded.valid && decoded.instructionLength == 15 &&
                cpu.lastDiagnostic().find("15-byte limit") != std::string::npos,
                "decoder must stop before reading byte 16");
    }
    {
        const std::vector<uint8_t> memoryBytes = {0x48, 0x8B, 0x00};
        ia64::Memory memory(3, false);
        memory.loadBuffer(0, memoryBytes);
        ia64::AMD64ISAPlugin cpu;
        const auto decoded = cpu.decode(memory);
        require(decoded.valid && cpu.lastDecodedInstruction()->source.kind == ia64::AMD64Operand::Kind::Memory,
                "memory ModR/M form must decode as a memory operand");
    }
    {
        const std::vector<uint8_t> memoryBytes = {0x0F, 0x05}; // SYSCALL remains unsupported.
        ia64::Memory memory(memoryBytes.size(), false);
        memory.loadBuffer(0, memoryBytes);
        ia64::AMD64ISAPlugin cpu;
        const auto decoded = cpu.decode(memory);
        require(!decoded.valid && cpu.lastDiagnostic().find("unsupported opcode") != std::string::npos,
                "unsupported opcode must have an explicit diagnostic");
    }
    {
        const std::vector<uint8_t> memoryBytes = {0x40, 0x41, 0xB0, 0x77};
        ia64::Memory memory(memoryBytes.size(), false);
        memory.loadBuffer(0, memoryBytes);
        ia64::AMD64ISAPlugin cpu;
        runOne(cpu, memory, "mov r8b, 0x77");
        require(cpu.amd64State().getRegister(8) == 0x77,
                "only the effective final REX prefix should extend the byte register");
    }
    {
        const std::vector<uint8_t> memoryBytes = {0x48, 0x66, 0xB8, 0x34, 0x12};
        ia64::Memory memory(memoryBytes.size(), false);
        memory.loadBuffer(0, memoryBytes);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0x1122334455667788ULL);
        runOne(cpu, memory, "mov ax, 0x1234");
        require(cpu.amd64State().getRegister(0) == 0x1122334455661234ULL,
                "a REX prefix before a legacy prefix must have no effect");
    }
}

void testMovFormsAndRexByteRegisters() {
    const std::vector<uint8_t> code = {
        0x48, 0xB8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, // mov rax,imm64
        0x66, 0xB8, 0x34, 0x12,                                     // mov ax,imm16
        0xB4, 0x56,                                                 // mov ah,imm8
        0x40, 0xB4, 0x78,                                           // mov spl,imm8
        0x88, 0xE0,                                                 // mov al,ah
        0x40, 0x88, 0xE0,                                           // mov al,spl
        0x4C, 0x8A, 0xE0,                                           // mov r12b,al
        0x41, 0xB8, 0xEF, 0xCD, 0xAB, 0x89,                         // mov r8d,imm32
        0x66, 0xBB, 0xBC, 0x9A,                                     // mov bx,imm16
        0x66, 0x89, 0xD8                                              // mov ax,bx
    };
    ia64::Memory memory(128, false);
    memory.loadBuffer(0, code);
    ia64::AMD64ISAPlugin cpu;
    runOne(cpu, memory, "mov rax, 0x1122334455667788");
    runOne(cpu, memory, "mov ax, 0x1234");
    require(cpu.amd64State().getRegister(0) == 0x1122334455661234ULL,
            "MOV AX must preserve upper RAX bits");
    runOne(cpu, memory, "mov ah, 0x56");
    require(cpu.amd64State().getRegister(0) == 0x1122334455665634ULL,
            "legacy AH immediate form selected the wrong alias");
    runOne(cpu, memory, "mov spl, 0x78");
    require(cpu.amd64State().getRegister(4) == 0x78,
            "effective REX prefix must select SPL instead of an unavailable high byte");
    runOne(cpu, memory, "mov al, ah");
    require((cpu.amd64State().getRegister(0) & 0xFF) == 0x56,
            "legacy ModR/M byte encoding did not select AH");
    runOne(cpu, memory, "mov al, spl");
    require((cpu.amd64State().getRegister(0) & 0xFF) == 0x78,
            "REX ModR/M byte encoding did not select SPL");
    runOne(cpu, memory, "mov r12b, al");
    require(cpu.amd64State().getRegister(12) == 0x78,
            "REX.R extended byte register decode failed");
    runOne(cpu, memory, "mov r8d, 0x89ABCDEF");
    require(cpu.amd64State().getRegister(8) == 0x89ABCDEF,
            "32-bit extended destination must zero-extend");
    runOne(cpu, memory, "mov bx, 0x9ABC");
    const uint64_t upperRax = cpu.amd64State().getRegister(0) & ~0xFFFFULL;
    runOne(cpu, memory, "mov ax, bx");
    require(cpu.amd64State().getRegister(0) == upperRax + 0x9ABCULL,
            "16-bit register-direct MOV must preserve unaffected upper bits");
}

void testArithmeticFlagsAndCompare() {
    {
        const std::vector<uint8_t> code = {0x48, 0x01, 0xD8}; // add rax,rbx
        ia64::Memory memory(3, false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0xFFFFFFFFFFFFFFFFULL);
        cpu.amd64State().setRegister(3, 1);
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0 &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 0) | (1ULL << 2) | (1ULL << 4) | (1ULL << 6))) ==
                    ((1ULL << 0) | (1ULL << 2) | (1ULL << 4) | (1ULL << 6)) &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 7) | (1ULL << 11))) == 0,
                "64-bit unsigned carry, auxiliary carry, parity and zero flags are incorrect");
    }
    {
        const std::vector<uint8_t> code = {0x48, 0x01, 0xD8};
        ia64::Memory memory(3, false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0x7FFFFFFFFFFFFFFFULL);
        cpu.amd64State().setRegister(3, 1);
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0x8000000000000000ULL &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 11)) != 0 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 7)) != 0 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 0)) == 0,
                "signed positive overflow flags are incorrect");
    }
    {
        const std::vector<uint8_t> code = {0x48, 0x29, 0xD8}; // sub rax,rbx
        ia64::Memory memory(3, false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0);
        cpu.amd64State().setRegister(3, 1);
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0xFFFFFFFFFFFFFFFFULL &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 0)) != 0 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 7)) != 0 &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 6) | (1ULL << 11))) == 0,
                "unsigned borrow and signed subtraction flags are incorrect");
    }
    {
        const std::vector<uint8_t> code = {0x48, 0x39, 0xD8}; // cmp rax,rbx
        ia64::Memory memory(3, false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 5);
        cpu.amd64State().setRegister(3, 5);
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 5 && cpu.amd64State().getRegister(3) == 5 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 6)) != 0 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 0)) == 0,
                "CMP must update flags without modifying either operand");
    }
    {
        const std::vector<uint8_t> code = {0x48, 0x31, 0xC0}; // xor rax,rax
        ia64::Memory memory(3, false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0x1234);
        cpu.amd64State().setRFLAGS(0x2 | (1ULL << 0) | (1ULL << 4) | (1ULL << 11));
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0 &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 0) | (1ULL << 11))) == 0 &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 2) | (1ULL << 6))) == ((1ULL << 2) | (1ULL << 6)) &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 4)) != 0,
                "XOR defined flags are incorrect or its undefined AF handling is not deterministic");
    }
}

void test32BitArithmeticAndOpcodeDirections() {
    {
        const std::vector<uint8_t> code = {
            0xB8, 0xFF, 0xFF, 0xFF, 0xFF, // mov eax,0xffffffff
            0xBB, 0x01, 0x00, 0x00, 0x00, // mov ebx,1
            0x01, 0xD8,                   // add eax,ebx
            0x29, 0xD8,                   // sub eax,ebx
            0x31, 0xD8,                   // xor eax,ebx
            0x39, 0xD8                    // cmp eax,ebx
        };
        ia64::Memory memory(code.size(), false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0xFFFFFFFF00000000ULL);
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0xFFFFFFFFULL,
                "MOV EAX immediate must zero-extend the entire RAX register");
        runOne(cpu, memory);
        runOne(cpu, memory);
        const uint64_t addFlags = cpu.amd64State().getRFLAGS();
        require(cpu.amd64State().getRegister(0) == 0 &&
                (addFlags & ((1ULL << 0) | (1ULL << 2) | (1ULL << 4) | (1ULL << 6))) ==
                    ((1ULL << 0) | (1ULL << 2) | (1ULL << 4) | (1ULL << 6)) &&
                (addFlags & ((1ULL << 7) | (1ULL << 11))) == 0,
                "32-bit ADD carry, parity, auxiliary carry or zero flags are incorrect");
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0xFFFFFFFFULL &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 0) | (1ULL << 2) | (1ULL << 4) | (1ULL << 7))) ==
                    ((1ULL << 0) | (1ULL << 2) | (1ULL << 4) | (1ULL << 7)),
                "32-bit SUB borrow flags are incorrect");
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0xFFFFFFFEULL &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 0) | (1ULL << 11) | (1ULL << 6) | (1ULL << 2))) == 0 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 7)) != 0,
                "32-bit XOR defined flags or zero extension are incorrect");
        runOne(cpu, memory);
        require(cpu.amd64State().getRegister(0) == 0xFFFFFFFEULL &&
                cpu.amd64State().getRegister(3) == 1 &&
                (cpu.amd64State().getRFLAGS() & ((1ULL << 2) | (1ULL << 4) | (1ULL << 6) | (1ULL << 11))) == 0 &&
                (cpu.amd64State().getRFLAGS() & (1ULL << 7)) != 0,
                "32-bit CMP must preserve operands and set result flags");
    }
    {
        const std::vector<uint8_t> code = {
            0x03, 0xC3, // add eax,ebx (reg destination)
            0x2B, 0xC3, // sub eax,ebx (reg destination)
            0x33, 0xC3, // xor eax,ebx (reg destination)
            0x3B, 0xC3  // cmp eax,ebx (reg destination)
        };
        ia64::Memory memory(code.size(), false);
        memory.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 10);
        cpu.amd64State().setRegister(3, 3);
        runOne(cpu, memory, "add eax, ebx");
        require(cpu.amd64State().getRegister(0) == 13, "ADD reg,r/m direction failed");
        runOne(cpu, memory, "sub eax, ebx");
        require(cpu.amd64State().getRegister(0) == 10, "SUB reg,r/m direction failed");
        runOne(cpu, memory, "xor eax, ebx");
        require(cpu.amd64State().getRegister(0) == 9, "XOR reg,r/m direction failed");
        runOne(cpu, memory, "cmp eax, ebx");
        require(cpu.amd64State().getRegister(0) == 9 && cpu.amd64State().getRegister(3) == 3,
                "CMP reg,r/m direction modified an operand");
    }
}

void testProductionVMAndSnapshotContinuation() {
    const std::vector<uint8_t> code = {
        0x48, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F,
        0x49, 0xBB, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x4C, 0x01, 0xD8, // add rax,r11
        0x66, 0xB9, 0x34, 0x12,
        0xB5, 0x56,
        0x41, 0xB8, 0xEF, 0xCD, 0xAB, 0x89,
        0x45, 0x31, 0xED // xor r13d,r13d
    };
    ia64::VirtualMachine vm(64 * 1024, 1, "AMD64");
    require(vm.init(), "AMD64 VM initialization failed");
    require(vm.loadProgram(code.data(), code.size(), 0x1000), "guest code load failed");
    vm.setEntryPoint(0x1000);
    ia64::CPUContext* context = vm.getCPUContext(0);
    require(context != nullptr && context->isaPlugin != nullptr,
            "AMD64 CPU was not created through the architecture plugin path");
    auto* amd64 = dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(amd64 != nullptr, "architecture selection did not create AMD64 implementation");
    require(context->cpu->isUsingISAPlugin(), "production CPU is not using its selected ISA plugin");
    std::ostringstream diagnosticDump;
    std::streambuf* oldOutput = std::cout.rdbuf(diagnosticDump.rdbuf());
    context->cpu->dump();
    std::cout.rdbuf(oldOutput);
    require(diagnosticDump.str().find("AMD64 controlled long-mode integer state") != std::string::npos &&
            diagnosticDump.str().find("RIP=") != std::string::npos &&
            diagnosticDump.str().find("RFLAGS=") != std::string::npos,
            "production CPU diagnostics do not expose AMD64 architectural state");

    for (int i = 0; i < 3; ++i) require(vm.stepCPU(0), "production VM failed before checkpoint");
    const ia64::DebuggerSnapshot checkpoint = vm.createSnapshot();
    require(checkpoint.cpus.size() == 1 &&
            !checkpoint.cpus[0].runtime.pluginState.empty(),
            "runtime snapshot did not serialize AMD64 plugin state");
    const size_t remaining = 4;
    for (size_t i = 0; i < remaining; ++i) {
        if (!vm.stepCPU(0)) {
            throw std::runtime_error("uninterrupted execution failed at " + std::to_string(i) +
                                     ": " + amd64->lastDiagnostic());
        }
    }
    const std::vector<uint8_t> uninterrupted = amd64->serialize_state();
    const uint64_t uninterruptedInstructions = context->instructionsExecuted;
    const uint64_t uninterruptedCycles = vm.getCyclesExecuted();
    const std::string uninterruptedDiagnostic = amd64->lastDiagnostic();

    require(vm.restoreSnapshot(checkpoint), "runtime snapshot restore failed");
    require(vm.run(remaining) == remaining,
            "restored VM did not resume for the requested checkpoint continuation");
    require(amd64->serialize_state() == uninterrupted,
            "checkpoint continuation disagrees with uninterrupted AMD64 state and diagnostic");
    require(context->instructionsExecuted == uninterruptedInstructions &&
            vm.getCyclesExecuted() == uninterruptedCycles,
            "checkpoint continuation counters are not deterministic");
    require(amd64->lastDiagnostic() == uninterruptedDiagnostic,
            "checkpoint continuation diagnostic differs");

    require(amd64->hasFeature("amd64-1-integer-subset") &&
            !amd64->hasFeature("avx") && !amd64->hasFeature("amd-v"),
            "AMD64 plugin advertises unsupported facilities");
}

void testUnsupportedInstructionIsExplicit() {
    const std::vector<uint8_t> code = {0xF4}; // HLT is deliberately outside this phase.
    ia64::Memory memory(1, false);
    memory.loadBuffer(0, code);
    ia64::AMD64ISAPlugin cpu;
    const ia64::ISAExecutionResult result = cpu.step(memory);
    require(result == ia64::ISAExecutionResult::EXCEPTION && cpu.getPC() == 0 &&
            cpu.lastDiagnostic().find("unsupported opcode") != std::string::npos &&
            cpu.lastDiagnostic().find("no architectural exception delivery") != std::string::npos,
            "unsupported guest instruction must stop with an explicit non-delivery diagnostic");
}

void testIndependentNativeReference() {
#if GUIDE_XOS_HAS_AMD64_NATIVE_REFERENCE
    std::ifstream fixture(GUIDE_XOS_AMD64_FIXTURE_PATH, std::ios::binary);
    require(static_cast<bool>(fixture), "assembled AMD64 reference binary could not be opened");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(fixture)),
                                    std::istreambuf_iterator<char>());
    std::ifstream checkedFixture(GUIDE_XOS_AMD64_CHECKED_FIXTURE_PATH, std::ios::binary);
    require(static_cast<bool>(checkedFixture), "checked-in AMD64 fixture binary could not be opened");
    const std::vector<uint8_t> checkedCode((std::istreambuf_iterator<char>(checkedFixture)),
                                           std::istreambuf_iterator<char>());
    require(code == checkedCode,
            "NASM output differs from the checked-in independently disassembled binary");
    require(code.size() > 1 && code.back() == 0xC3,
            "reference fixture must end with RET after the qualified sequence");

    std::array<uint64_t, 17> nativeState{};
    amd64_reference_run(nativeState.data());

    ia64::Memory memory(code.size(), false);
    memory.loadBuffer(0, code);
    ia64::AMD64ISAPlugin emulated;
    size_t executed = 0;
    while (emulated.getPC() < code.size() - 1) {
        runOne(emulated, memory);
        ++executed;
    }
    require(emulated.getPC() == code.size() - 1,
            "emulator did not stop immediately before the native-only RET");
    const auto& state = emulated.amd64State();
    for (size_t index = 0; index < 16; ++index) {
        if (index == 4) continue; // Native stack pointer differs from controlled VM RSP.
        require(state.getRegister(index) == nativeState[index],
                "native AMD64 reference mismatch in register index " + std::to_string(index));
    }
    require((state.getRFLAGS() & ia64::AMD64State::kRflagsStatusMask) ==
            (nativeState[16] & ia64::AMD64State::kRflagsStatusMask),
            "native AMD64 reference mismatch in architecturally defined final status flags");
    require(executed >= 15, "independent fixture did not exercise mixed instruction lengths");
    static constexpr const char* names[] = {
        "RAX", "RCX", "RDX", "RBX", "RSP", "RBP", "RSI", "RDI",
        "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15"};
    std::cout << "  Native reference results:";
    for (size_t index = 0; index < 16; ++index) {
        if (index == 4) continue;
        std::cout << ' ' << names[index] << "=0x" << std::hex << nativeState[index];
    }
    std::cout << " RFLAGS-status=0x" << (nativeState[16] & ia64::AMD64State::kRflagsStatusMask)
              << std::dec << '\n';
    std::cout << "[PASS] independent native reference (" << executed
              << " instructions; RSP/RIP excluded; final status flags compared)\n";
#else
    throw std::runtime_error("NASM native reference fixture unavailable");
#endif
}

} // namespace

void runAMD64ControlTests();
void runAMD64ImmediateTests();
void runAMD64RegisterMemoryTests();
void runAMD64ShiftRotateTests();
void runAMD64DoubleShiftTests();
void runAMD64BitTestModifyTests();

int main() {
    const std::array<std::pair<const char*, void (*)()>, 7> tests = {{
        {"architectural state and aliases", testStateAliasingAndFlags},
        {"bounded fetch and decoding", testBoundedFetchAndDecode},
        {"MOV forms and REX byte aliases", testMovFormsAndRexByteRegisters},
        {"arithmetic flags and CMP", testArithmeticFlagsAndCompare},
        {"32-bit arithmetic and opcode directions", test32BitArithmeticAndOpcodeDirections},
        {"production VM and snapshot continuation", testProductionVMAndSnapshotContinuation},
        {"independent native reference", testIndependentNativeReference}
    }};
    size_t passed = 0;
    for (const auto& test : tests) {
        try {
            test.second();
            ++passed;
            std::cout << "[PASS] " << test.first << '\n';
        } catch (const std::exception& error) {
            std::cerr << "[FAIL] " << test.first << ": " << error.what() << '\n';
            return 1;
        }
    }
    try {
        testUnsupportedInstructionIsExplicit();
        ++passed;
        std::cout << "[PASS] unsupported instruction diagnostic\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] unsupported instruction diagnostic: " << error.what() << '\n';
        return 1;
    }
    std::cout << passed << " AMD64 qualification groups passed, " << foundationChecks << " active checks\n";
    try {
        runAMD64MemoryTests();
        std::cout << "[PASS] AMD64-2 memory qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-2 memory qualification: " << error.what() << '\n';
        return 1;
    }
    try {
        runAMD64ControlTests();
        std::cout << "[PASS] AMD64-3 control qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-3 control qualification: " << error.what() << '\n';
        return 1;
    }
    try {
        runAMD64ImmediateTests();
        std::cout << "[PASS] AMD64-4 immediate qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-4 immediate qualification: " << error.what() << '\n';
        return 1;
    }
    try {
        runAMD64RegisterMemoryTests();
        std::cout << "[PASS] AMD64-5 register and memory integer qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-5 register and memory integer qualification: " << error.what() << '\n';
        return 1;
    }
    try {
        runAMD64ShiftRotateTests();
        std::cout << "[PASS] AMD64-6 shift and rotate qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-6 shift and rotate qualification: " << error.what() << '\n';
        return 1;
    }
    try {
        runAMD64DoubleShiftTests();
        std::cout << "[PASS] AMD64-7 double-precision shift qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-7 double-precision shift qualification: " << error.what() << '\n';
        return 1;
    }
    try {
        runAMD64BitTestModifyTests();
        std::cout << "[PASS] AMD64-8 bit test and modification qualification\n";
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] AMD64-8 bit test and modification qualification: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
