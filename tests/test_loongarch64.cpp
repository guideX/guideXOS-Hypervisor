#include "ISAPluginRegistry.h"
#include "VirtualMachine.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

size_t g_checks = 0;
size_t g_failures = 0;

void check(bool condition, const std::string& description) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << description << '\n';
    }
}

void expectThrow(const std::function<void()>& action, const std::string& description) {
    bool threw = false;
    try {
        action();
    } catch (...) {
        threw = true;
    }
    check(threw, description);
}

std::vector<uint8_t> loadFixture() {
    std::ifstream input(LA64_FIXTURE_BIN_PATH, std::ios::binary);
    if (!input) {
        throw std::runtime_error("could not open independently assembled LA64 fixture");
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>());
}

uint32_t getWord(const std::vector<uint8_t>& bytes, size_t instructionIndex) {
    const size_t offset = instructionIndex * loongarch64::kInstructionSize;
    if (offset + 4 > bytes.size()) {
        throw std::out_of_range("fixture instruction index out of range");
    }
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

void loadOne(ia64::Memory& memory, uint32_t word) {
    const std::array<uint8_t, 4> bytes{{
        static_cast<uint8_t>(word),
        static_cast<uint8_t>(word >> 8),
        static_cast<uint8_t>(word >> 16),
        static_cast<uint8_t>(word >> 24)
    }};
    memory.Clear();
    memory.loadBuffer(0, bytes.data(), bytes.size());
}

uint32_t encodeRRR(uint32_t opcode, uint8_t rd, uint8_t rj, uint8_t rk) {
    return opcode | (static_cast<uint32_t>(rk) << 10) |
           (static_cast<uint32_t>(rj) << 5) | rd;
}

uint32_t encodeImmediate(uint32_t opcode, uint8_t rd, uint8_t rj, int16_t immediate) {
    const uint32_t si12 = static_cast<uint32_t>(static_cast<uint16_t>(immediate)) & 0xfffu;
    return opcode | (si12 << 10) | (static_cast<uint32_t>(rj) << 5) | rd;
}

struct FaultingMemory final : ia64::IMemory {
    void Read(uint64_t, uint8_t*, size_t) const override {
        throw std::runtime_error("injected execute-access denial");
    }
    void Write(uint64_t, const uint8_t*, size_t) override {}
    void loadBuffer(uint64_t, const uint8_t*, size_t) override {}
    void loadBuffer(uint64_t, const std::vector<uint8_t>&) override {}
    size_t GetTotalSize() const override { return 16; }
    void Clear() override {}
    const uint8_t* GetRawData() const override { return nullptr; }
};

loongarch64::ISAPlugin& pluginFrom(ia64::VirtualMachine& vm) {
    auto* cpu = dynamic_cast<ia64::CPU*>(vm.getActiveCPU());
    if (cpu == nullptr) {
        throw std::runtime_error("VM active CPU is not the production CPU adapter");
    }
    auto* plugin = dynamic_cast<loongarch64::ISAPlugin*>(cpu->getISAPlugin());
    if (plugin == nullptr) {
        throw std::runtime_error("VM did not select the registered LA64 plugin");
    }
    return *plugin;
}

void prepareVM(ia64::VirtualMachine& vm, const std::vector<uint8_t>& program) {
    check(vm.init(), "LA64 VirtualMachine initializes through plugin selection");
    check(vm.loadProgram(program.data(), program.size(), 0), "LA64 program loads into shared VM memory");
    vm.setEntryPoint(0);
}

void testStateAndSerialization() {
    loongarch64::CPUState state;
    for (size_t index = 0; index < loongarch64::kGeneralRegisterCount; ++index) {
        check(state.readGR(index) == 0, "initial LA64 register r" + std::to_string(index) + " is zero");
        state.writeGR(index, 0xa500000000000000ULL | index);
        check(state.readGR(index) == (index == 0 ? 0 : (0xa500000000000000ULL | index)),
              "LA64 direct register access preserves the r0 invariant at index " + std::to_string(index));
    }
    expectThrow([&] { (void)state.readGR(32); }, "invalid direct LA64 register read is rejected");
    expectThrow([&] { state.writeGR(32, 1); }, "invalid direct LA64 register write is rejected");

    loongarch64::CPUState isolated;
    check(isolated.readGR(1) == 0, "independent LA64 state does not share registers");
    state.setPC(0x123456789abcdef0ULL);
    state.setStatus(loongarch64::ExecutionStatus::Running);
    state.setRetiredInstructions(17);
    state.writeGR(1, 0x1122334455667788ULL);
    std::vector<uint8_t> bytes = state.serializeVersioned();
    check(bytes.size() == loongarch64::kSerializedStateSize, "state serialization has fixed versioned size");
    check(bytes[0] == 'L' && bytes[1] == 'A' && bytes[2] == '6' && bytes[3] == '4',
          "state serialization carries LA64 format magic");

    loongarch64::CPUState restored;
    check(restored.deserializeVersioned(bytes), "valid LA64 state restores");
    check(restored.getPC() == state.getPC(), "restored LA64 PC matches");
    check(restored.status() == loongarch64::ExecutionStatus::Running, "restored execution status matches");
    check(restored.retiredInstructions() == 17, "restored retirement bookkeeping matches");
    check(restored.readGR(0) == 0, "restoration preserves immutable r0");
    check(restored.readGR(1) == state.readGR(1), "restored GPR payload matches");

    const std::vector<uint8_t> beforeMalformed = restored.serializeVersioned();
    std::vector<uint8_t> malformed = bytes;
    malformed[16] = 0xff;
    check(!restored.deserializeVersioned(malformed), "invalid serialized execution status is rejected");
    check(restored.serializeVersioned() == beforeMalformed, "rejected state restore is transactional");
    malformed = bytes;
    malformed[4] = 0x7f;
    check(!restored.deserializeVersioned(malformed), "unknown serialization version is rejected");
    check(restored.serializeVersioned() == beforeMalformed, "unknown version leaves existing state unchanged");
    malformed = bytes;
    malformed[6] = 0;
    malformed[7] = 0;
    check(!restored.deserializeVersioned(malformed), "malformed serialized payload length is rejected");
    check(restored.serializeVersioned() == beforeMalformed, "invalid payload length leaves existing state unchanged");
    malformed = bytes;
    malformed.pop_back();
    check(!restored.deserializeVersioned(malformed), "truncated serialized state is rejected");
    check(restored.serializeVersioned() == beforeMalformed, "truncated restore leaves existing state unchanged");
    malformed = bytes;
    malformed[0] = 'X';
    check(!restored.deserializeVersioned(malformed), "invalid serialization magic is rejected");
    check(restored.serializeVersioned() == beforeMalformed, "invalid magic leaves existing state unchanged");

    state.reset();
    check(state.getPC() == 0 && state.status() == loongarch64::ExecutionStatus::Ready,
          "explicit emulator reset returns LA64 state to harness defaults");
    for (size_t index = 0; index < loongarch64::kGeneralRegisterCount; ++index) {
        check(state.readGR(index) == 0, "reset clears register r" + std::to_string(index));
    }
    state.setPC(0x80);
    check(state.getPC() == 0x80, "execution entry point is set separately from reset");
}

void testFetchAndDecode(const std::vector<uint8_t>& fixture) {
    constexpr std::array<loongarch64::InstructionId, 15> expectedIds{{
        loongarch64::InstructionId::AddiD, loongarch64::InstructionId::AddiW,
        loongarch64::InstructionId::AddiW, loongarch64::InstructionId::AddiD,
        loongarch64::InstructionId::AddW, loongarch64::InstructionId::AddD,
        loongarch64::InstructionId::SubW, loongarch64::InstructionId::SubD,
        loongarch64::InstructionId::AddiW, loongarch64::InstructionId::AddiW,
        loongarch64::InstructionId::AddiD, loongarch64::InstructionId::AddW,
        loongarch64::InstructionId::AddD, loongarch64::InstructionId::AddiD,
        loongarch64::InstructionId::AddiW
    }};
    check(fixture.size() == expectedIds.size() * 4, "independent assembly fixture has expected fixed-width length");
    for (size_t index = 0; index < expectedIds.size(); ++index) {
        const loongarch64::DecodeResult decoded = loongarch64::decodeInstruction(getWord(fixture, index));
        check(decoded.classification == loongarch64::DecodeClass::Supported,
              "assembled fixture instruction " + std::to_string(index) + " is supported");
        check(decoded.instruction.id == expectedIds[index],
              "assembled fixture instruction identity " + std::to_string(index));
        check(decoded.instruction.length == 4, "LA64 decoder reports fixed four-byte instruction length");
    }

    check(loongarch64::decodeInstruction(getWord(fixture, 12)).instruction.rd == 31,
          "decoder extracts maximum destination register index");
    check(loongarch64::decodeInstruction(getWord(fixture, 12)).instruction.rj == 31,
          "decoder extracts maximum source register index");
    check(loongarch64::decodeInstruction(getWord(fixture, 12)).instruction.rk == 31,
          "decoder extracts maximum third register index");
    check(loongarch64::decodeInstruction(getWord(fixture, 8)).instruction.immediate == 2047,
          "decoder extracts maximum positive signed immediate");
    check(loongarch64::decodeInstruction(getWord(fixture, 9)).instruction.immediate == -2048,
          "decoder sign extends minimum negative signed immediate");
    check(loongarch64::decodeInstruction(getWord(fixture, 2)).instruction.immediate == -2,
          "decoder sign extends small negative immediate");

    const uint32_t sltWord = encodeRRR(0x00120000u, 2, 3, 4);
    check(loongarch64::decodeInstruction(sltWord).classification ==
              loongarch64::DecodeClass::RecognizedUnsupported,
          "known neighboring SLT operation is explicitly unsupported");
    const uint32_t andiWord = encodeImmediate(0x03400000u, 1, 2, -1);
    check(loongarch64::decodeInstruction(andiWord).classification ==
              loongarch64::DecodeClass::RecognizedUnsupported,
          "known neighboring ANDI operation is explicitly unsupported");
    check(loongarch64::decodeInstruction(0xffffffffu).classification ==
              loongarch64::DecodeClass::InvalidOrUnclassified,
          "unclassified encoding is distinguished from recognized operations");

    ia64::Memory edgeMemory(8, false);
    edgeMemory.loadBuffer(4, fixture.data(), 4);
    auto edge = loongarch64::fetchInstruction(edgeMemory, 4);
    check(edge.success && edge.rawWord == getWord(fixture, 0), "aligned fetch succeeds at final complete memory word");
    check(loongarch64::fetchInstruction(edgeMemory, 1).fault->kind ==
              loongarch64::FaultKind::MisalignedInstructionAddress,
          "misaligned instruction address is rejected");
    check(loongarch64::fetchInstruction(edgeMemory, 8).fault->kind ==
              loongarch64::FaultKind::InstructionFetchOutOfBounds,
          "fetch starting at end of memory is rejected");
    check(loongarch64::fetchInstruction(edgeMemory, std::numeric_limits<uint64_t>::max() - 3).fault->kind ==
              loongarch64::FaultKind::InstructionFetchOutOfBounds,
          "aligned high address is rejected without address-range overflow");

    ia64::Memory truncated(6, false);
    const std::array<uint8_t, 2> lastTwo{{0x00, 0x10}};
    truncated.loadBuffer(4, lastTwo.data(), lastTwo.size());
    const auto truncatedFetch = loongarch64::fetchInstruction(truncated, 4);
    check(!truncatedFetch.success && truncatedFetch.fault->kind ==
              loongarch64::FaultKind::InstructionFetchOutOfBounds,
          "truncated instruction bytes at memory boundary are rejected");

    FaultingMemory denied;
    const auto deniedFetch = loongarch64::fetchInstruction(denied, 0);
    check(!deniedFetch.success && deniedFetch.fault->kind ==
              loongarch64::FaultKind::InstructionFetchAccessFailure,
          "memory access denial becomes explicit fetch failure");
    check(deniedFetch.fault->pc == 0, "access failure identifies faulting instruction PC");
}

loongarch64::StepResult executeWord(ia64::Memory& memory,
                                   loongarch64::ISAPlugin& cpu,
                                   uint32_t word) {
    loadOne(memory, word);
    cpu.la64State().setPC(0);
    cpu.la64State().setStatus(loongarch64::ExecutionStatus::Ready);
    cpu.la64State().setRetiredInstructions(0);
    return cpu.stepDetailed(memory);
}

void testArithmetic(const std::vector<uint8_t>& fixture) {
    ia64::Memory memory(64, false);
    loongarch64::ISAPlugin cpu;

    cpu.la64State().writeGR(1, 5);
    cpu.la64State().writeGR(2, 7);
    auto result = executeWord(memory, cpu, getWord(fixture, 4));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(3) == 12,
          "ADD.W executes with explicit expected result");
    check(cpu.getPC() == 4 && cpu.retiredInstructions() == 1, "ADD.W advances PC and retires exactly once");

    cpu.la64State().writeGR(1, 5);
    cpu.la64State().writeGR(2, 7);
    result = executeWord(memory, cpu, getWord(fixture, 5));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(4) == 12,
          "ADD.D executes with explicit expected result");

    result = executeWord(memory, cpu, getWord(fixture, 1));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(2) == 7,
          "ADDI.W executes independently assembled immediate");
    result = executeWord(memory, cpu, getWord(fixture, 0));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(1) == 5,
          "ADDI.D executes independently assembled immediate");

    cpu.la64State().writeGR(1, 5);
    cpu.la64State().writeGR(2, 7);
    result = executeWord(memory, cpu, getWord(fixture, 6));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(7) == 2,
          "SUB.W executes with explicit expected result");
    cpu.la64State().writeGR(1, 5);
    cpu.la64State().writeGR(2, 7);
    result = executeWord(memory, cpu, getWord(fixture, 7));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(5) == 0xfffffffffffffffeULL,
          "SUB.D preserves two's complement wraparound for negative result");

    result = executeWord(memory, cpu, getWord(fixture, 8));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(9) == 2047,
          "ADDI.W handles positive immediate boundary");
    result = executeWord(memory, cpu, getWord(fixture, 9));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(10) == 0xfffffffffffff800ULL,
          "ADDI.W handles negative immediate boundary and sign extends result");
    result = executeWord(memory, cpu, getWord(fixture, 2));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(6) == 0xfffffffffffffffeULL,
          "ADDI.W sign extends a negative result into 64 bits");
    result = executeWord(memory, cpu, getWord(fixture, 3));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(11) == 0xfffffffffffffff6ULL,
          "ADDI.D sign extends negative immediate to 64-bit modulo arithmetic");

    cpu.la64State().writeGR(1, 0x7fffffffULL);
    cpu.la64State().writeGR(2, 1);
    result = executeWord(memory, cpu, encodeRRR(0x00100000u, 3, 1, 2));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(3) == 0xffffffff80000000ULL,
          "ADD.W signed overflow wraps at 32 bits and sign extends without a guest exception");
    cpu.la64State().writeGR(1, 0x80000000ULL);
    cpu.la64State().writeGR(2, 1);
    result = executeWord(memory, cpu, encodeRRR(0x00110000u, 3, 1, 2));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(3) == 0x7fffffffULL,
          "SUB.W underflow wraps at 32 bits and sign extends the result");
    cpu.la64State().writeGR(1, std::numeric_limits<uint64_t>::max());
    cpu.la64State().writeGR(2, 1);
    result = executeWord(memory, cpu, encodeRRR(0x00108000u, 3, 1, 2));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(3) == 0,
          "ADD.D unsigned wraparound is modulo 64 bits");
    cpu.la64State().writeGR(1, 0);
    cpu.la64State().writeGR(2, 1);
    result = executeWord(memory, cpu, encodeRRR(0x00118000u, 3, 1, 2));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(3) == std::numeric_limits<uint64_t>::max(),
          "SUB.D unsigned underflow is modulo 64 bits");

    cpu.la64State().writeGR(12, 0x40000000ULL);
    result = executeWord(memory, cpu, encodeRRR(0x00100000u, 12, 12, 12));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(12) == 0xffffffff80000000ULL,
          "ADD.W supports rd=rj=rk aliasing");
    cpu.la64State().writeGR(13, 0x9000000000000000ULL);
    cpu.la64State().writeGR(14, 1);
    result = executeWord(memory, cpu, encodeRRR(0x00118000u, 13, 13, 14));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(13) == 0x8fffffffffffffffULL,
          "SUB.D supports destination/source aliasing");

    cpu.la64State().writeGR(1, 41);
    result = executeWord(memory, cpu, getWord(fixture, 10));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(0) == 0,
          "destination r0 discards an arithmetic write");
    result = executeWord(memory, cpu, encodeRRR(0x00108000u, 2, 0, 1));
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.la64State().readGR(2) == 41,
          "source r0 contributes architectural zero");
    cpu.la64State().writeGR(20, 0x55aa55aa55aa55aaULL);
    const uint64_t untouched = cpu.la64State().readGR(20);
    result = executeWord(memory, cpu, encodeRRR(0x00108000u, 21, 0, 0));
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.la64State().readGR(20) == untouched,
          "execution changes no unrelated register");
}

uint64_t expectedSignExtend32(uint32_t value) {
    return (value & 0x80000000u) != 0
        ? 0xffffffff00000000ULL | static_cast<uint64_t>(value)
        : static_cast<uint64_t>(value);
}

void testFixedSeedArithmetic() {
    constexpr uint64_t kSeed = 0x4c4136345f563131ULL;
    std::mt19937_64 random(kSeed);
    std::uniform_int_distribution<int> immediateDistribution(-2048, 2047);
    ia64::Memory memory(64, false);
    loongarch64::ISAPlugin cpu;

    for (size_t sample = 0; sample < 64; ++sample) {
        const uint64_t lhs = random();
        const uint64_t rhs = random();
        cpu.la64State().writeGR(1, lhs);
        cpu.la64State().writeGR(2, rhs);

        auto result = executeWord(memory, cpu, encodeRRR(0x00100000u, 3, 1, 2));
        const uint32_t addW = static_cast<uint32_t>(lhs) + static_cast<uint32_t>(rhs);
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  cpu.la64State().readGR(3) == expectedSignExtend32(addW),
              "fixed-seed model differential ADD.W sample " + std::to_string(sample));

        result = executeWord(memory, cpu, encodeRRR(0x00108000u, 3, 1, 2));
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  cpu.la64State().readGR(3) == lhs + rhs,
              "fixed-seed model differential ADD.D sample " + std::to_string(sample));

        result = executeWord(memory, cpu, encodeRRR(0x00110000u, 3, 1, 2));
        const uint32_t subW = static_cast<uint32_t>(lhs) - static_cast<uint32_t>(rhs);
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  cpu.la64State().readGR(3) == expectedSignExtend32(subW),
              "fixed-seed model differential SUB.W sample " + std::to_string(sample));

        result = executeWord(memory, cpu, encodeRRR(0x00118000u, 3, 1, 2));
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  cpu.la64State().readGR(3) == lhs - rhs,
              "fixed-seed model differential SUB.D sample " + std::to_string(sample));

        const int16_t immediate = static_cast<int16_t>(immediateDistribution(random));
        const uint64_t immediate64 = static_cast<uint64_t>(static_cast<int64_t>(immediate));
        result = executeWord(memory, cpu, encodeImmediate(0x02800000u, 3, 1, immediate));
        const uint32_t addiW = static_cast<uint32_t>(lhs) + static_cast<uint32_t>(immediate64);
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  cpu.la64State().readGR(3) == expectedSignExtend32(addiW),
              "fixed-seed model differential ADDI.W sample " + std::to_string(sample));

        result = executeWord(memory, cpu, encodeImmediate(0x02c00000u, 3, 1, immediate));
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  cpu.la64State().readGR(3) == lhs + immediate64,
              "fixed-seed model differential ADDI.D sample " + std::to_string(sample));
    }
}

void testFaultsAndProductionVM(const std::vector<uint8_t>& fixture) {
    check(ia64::ISAPluginRegistry::instance().isRegistered("LA64"),
          "LA64 factory is available through existing architecture registration");
    auto registered = ia64::ISAPluginRegistry::instance().createISA("LA64");
    check(dynamic_cast<loongarch64::ISAPlugin*>(registered.get()) != nullptr,
          "architecture registry constructs the LA64 ISA plugin");
    auto* registeredLA64 = dynamic_cast<loongarch64::ISAPlugin*>(registered.get());
    check(registeredLA64 != nullptr && registeredLA64->getWordSize() == 64 &&
              registeredLA64->isLittleEndian(),
          "registered LA64 profile reports 64-bit little-endian instruction words");
    check(registeredLA64 != nullptr && registeredLA64->hasFeature("la64-arithmetic-subset") &&
              !registeredLA64->hasFeature("floating-point") &&
              !registeredLA64->hasFeature("virtualization"),
          "profile advertises the implemented subset and defers unimplemented features");

    ia64::VirtualMachine firstVM(1024 * 1024, 1, "LA64");
    prepareVM(firstVM, fixture);
    check(firstVM.setActiveCPU(0), "LA64 VM activates selected CPU");
    firstVM.writeGR(0, 0x1234);
    check(firstVM.readGR(0) == 0, "VM supported direct register interface enforces r0");
    firstVM.writeGR(20, 0xabcdef);
    check(firstVM.readGR(20) == 0xabcdef, "VM direct register interface reaches LA64 GPR state");
    firstVM.writeGR(20, 0);
    expectThrow([&] { (void)firstVM.readGR(32); }, "VM rejects out-of-range LA64 GPR reads");
    expectThrow([&] { firstVM.writeGR(32, 1); }, "VM rejects out-of-range LA64 GPR writes");
    check(firstVM.getIP() == 0, "VM exposes explicit LA64 entry PC");

    constexpr size_t kProgramInstructionCount = 15;
    for (size_t index = 0; index < 5; ++index) {
        check(firstVM.step(), "production VirtualMachine::step retires fixture instruction " + std::to_string(index));
    }
    loongarch64::ISAPlugin& firstPlugin = pluginFrom(firstVM);
    const std::vector<uint8_t> halfwayState = firstPlugin.serialize_state();
    check(firstPlugin.retiredInstructions() == 5 && firstPlugin.getPC() == 20,
          "first arithmetic sequence prefix has exact retirement count and PC");

    for (size_t index = 5; index < kProgramInstructionCount; ++index) {
        check(firstVM.step(), "production VirtualMachine::step retires fixture instruction " + std::to_string(index));
    }
    check(firstVM.getCyclesExecuted() == kProgramInstructionCount,
          "VM counts exactly the bounded arithmetic instructions executed");
    check(firstPlugin.retiredInstructions() == kProgramInstructionCount,
          "LA64 architectural retirement bookkeeping matches execution budget");
    check(firstVM.getIP() == fixture.size(), "first program stops at exact final sequential PC");
    constexpr std::array<std::pair<size_t, uint64_t>, 15> expectedRegisters{{
        {0, 0}, {1, 5}, {2, 7}, {3, 12}, {4, 12}, {5, 0xfffffffffffffffeULL},
        {6, 0xfffffffffffffffeULL}, {7, 2}, {8, 24}, {9, 2047},
        {10, 0xfffffffffffff800ULL}, {11, 0xfffffffffffffff6ULL},
        {28, 0xfffffffffffff800ULL}, {30, 2047}, {31, 0}
    }};
    for (const auto& [index, expected] : expectedRegisters) {
        check(firstVM.readGR(index) == expected,
              "first VM final register r" + std::to_string(index) + " matches explicit result");
    }
    check(firstVM.readGR(0) == 0, "first arithmetic program leaves r0 invariant");

    ia64::VirtualMachine replayVM(1024 * 1024, 1, "LA64");
    prepareVM(replayVM, fixture);
    for (size_t index = 0; index < kProgramInstructionCount; ++index) {
        check(replayVM.step(), "independent deterministic replay retires instruction " + std::to_string(index));
    }
    const auto replayBytes = pluginFrom(replayVM).serialize_state();
    check(replayBytes == firstPlugin.serialize_state(), "two independent VM executions have identical final state");
    check(replayVM.getCyclesExecuted() == firstVM.getCyclesExecuted(),
          "two independent VM executions have identical retirement totals");

    ia64::VirtualMachine continuationVM(1024 * 1024, 1, "LA64");
    prepareVM(continuationVM, fixture);
    check(pluginFrom(continuationVM).deserialize_state(halfwayState),
          "serialized LA64 state restores into a second registered VM");
    check(continuationVM.getIP() == 20, "restored VM continues from serialized instruction PC");
    for (size_t index = 5; index < kProgramInstructionCount; ++index) {
        check(continuationVM.step(), "restored VM continuation retires instruction " + std::to_string(index));
    }
    check(pluginFrom(continuationVM).serialize_state() == firstPlugin.serialize_state(),
          "serialization and continuation reproduce the original final state");

    ia64::VirtualMachine unsupportedVM(1024 * 1024, 1, "LA64");
    const uint32_t unsupportedWord = encodeImmediate(0x03400000u, 1, 2, 3); // andi, known but unsupported
    const std::array<uint8_t, 4> unsupportedBytes{{
        static_cast<uint8_t>(unsupportedWord), static_cast<uint8_t>(unsupportedWord >> 8),
        static_cast<uint8_t>(unsupportedWord >> 16), static_cast<uint8_t>(unsupportedWord >> 24)
    }};
    prepareVM(unsupportedVM, std::vector<uint8_t>(unsupportedBytes.begin(), unsupportedBytes.end()));
    check(!unsupportedVM.step(), "unsupported instruction terminates attempted production VM step");
    auto& unsupportedPlugin = pluginFrom(unsupportedVM);
    check(unsupportedVM.getIP() == 0 && unsupportedPlugin.retiredInstructions() == 0 &&
              unsupportedVM.getCyclesExecuted() == 0,
          "unsupported instruction does not advance PC or count as retired");
    check(unsupportedPlugin.lastFault().has_value() &&
              unsupportedPlugin.lastFault()->kind == loongarch64::FaultKind::UnsupportedInstruction &&
              unsupportedPlugin.lastFault()->pc == 0 && unsupportedPlugin.lastFault()->hasRawInstruction &&
              unsupportedPlugin.lastFault()->rawInstruction == unsupportedWord,
          "unsupported instruction fault retains its PC and raw instruction word");

    ia64::VirtualMachine malformedVM(1024 * 1024, 1, "LA64");
    const std::array<uint8_t, 4> invalidBytes{{0xff, 0xff, 0xff, 0xff}};
    prepareVM(malformedVM, std::vector<uint8_t>(invalidBytes.begin(), invalidBytes.end()));
    check(!malformedVM.step(), "unclassified instruction terminates attempted production VM step");
    check(pluginFrom(malformedVM).lastFault()->kind == loongarch64::FaultKind::InvalidInstructionEncoding,
          "unclassified encoding faults distinctly from recognized unsupported instructions");

    ia64::Memory tiny(4, false);
    loongarch64::ISAPlugin fetchCPU;
    fetchCPU.setPC(4);
    const auto before = fetchCPU.la64State().serializeVersioned();
    const auto fetchFault = fetchCPU.stepDetailed(tiny);
    check(fetchFault.disposition == loongarch64::StepDisposition::Fault && fetchCPU.getPC() == 4,
          "failed fetch leaves architectural PC unchanged");
    check(fetchCPU.retiredInstructions() == 0 && fetchCPU.la64State().serializeVersioned()[8] == before[8],
          "failed fetch does not retire or change other architecture state");
    check(fetchCPU.lastFault()->kind == loongarch64::FaultKind::InstructionFetchOutOfBounds &&
              fetchCPU.lastFault()->pc == 4 && !fetchCPU.lastFault()->hasRawInstruction,
          "fetch fault identifies PC and records no unavailable instruction word");

    fetchCPU.reset();
    fetchCPU.setPC(1);
    const auto misaligned = fetchCPU.stepDetailed(tiny);
    check(misaligned.disposition == loongarch64::StepDisposition::Fault && fetchCPU.getPC() == 1,
          "misaligned instruction PC faults without advancement");
    check(fetchCPU.lastFault()->kind == loongarch64::FaultKind::MisalignedInstructionAddress,
          "misalignment is a structured execution fault");
}

} // namespace

int main() {
    try {
        const std::vector<uint8_t> fixture = loadFixture();
        testStateAndSerialization();
        testFetchAndDecode(fixture);
        testArithmetic(fixture);
        testFixedSeedArithmetic();
        testFaultsAndProductionVM(fixture);
    } catch (const std::exception& error) {
        ++g_failures;
        std::cerr << "FATAL: " << error.what() << '\n';
    }
    std::cout << "LA64 qualification checks: " << g_checks
              << ", failures: " << g_failures << '\n';
    return g_failures == 0 ? 0 : 1;
}
