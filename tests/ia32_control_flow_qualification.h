#pragma once

#include "IA32ISAPlugin.h"
#include "memory.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ia32_control_flow_qualification {
using namespace ia64;

inline uint64_t cases = 0;
inline uint64_t checks = 0;

inline void check(bool condition, const std::string& message) {
    ++checks;
    if (!condition) throw std::runtime_error("X86-4: " + message);
}

inline void initialize(IA32ISAPlugin& plugin, uint32_t ip = 0x100,
                       uint32_t esp = 0x3000, uint32_t flags = 0x202) {
    plugin.reset();
    check(plugin.getIA32State().configureFlat32Fixture(ip, esp), "flat32 setup");
    plugin.getIA32State().setEFLAGS(flags);
    for (size_t reg = 0; reg < 8; ++reg)
        plugin.getIA32State().writeGPR32(reg, 0xA0B00000U + static_cast<uint32_t>(reg) * 0x10101U);
    plugin.getIA32State().writeGPR32(4, esp);
}

inline void loadCode(IMemory& memory, uint32_t ip, const std::vector<uint8_t>& code) {
    memory.loadBuffer(ip, code);
}

inline uint16_t read16(const Memory& memory, uint32_t address) {
    return static_cast<uint16_t>(memory.read<uint8_t>(address)) |
           static_cast<uint16_t>(memory.read<uint8_t>(address + 1) << 8U);
}

inline void write16(Memory& memory, uint32_t address, uint16_t value) {
    memory.write<uint8_t>(address, static_cast<uint8_t>(value));
    memory.write<uint8_t>(address + 1, static_cast<uint8_t>(value >> 8U));
}

class SparseMemory final : public IMemory {
public:
    void Read(uint64_t address, uint8_t* dest, size_t size) const override { read(address, dest, size); }
    void Write(uint64_t address, const uint8_t* src, size_t size) override { write(address, src, size); }
    void ReadRam(uint64_t address, uint8_t* dest, size_t size) const override { read(address, dest, size); }
    void WriteRam(uint64_t address, const uint8_t* src, size_t size) override { write(address, src, size); }
    void FetchRam(uint64_t address, uint8_t* dest, size_t size) const override { read(address, dest, size); }
    void loadBuffer(uint64_t address, const uint8_t* src, size_t size) override { write(address, src, size); }
    void loadBuffer(uint64_t address, const std::vector<uint8_t>& bytes) override {
        write(address, bytes.data(), bytes.size());
    }
    size_t GetTotalSize() const override { return std::numeric_limits<size_t>::max(); }
    void Clear() override { bytes_.clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }
private:
    void read(uint64_t address, uint8_t* dest, size_t size) const {
        for (size_t i = 0; i < size; ++i) {
            const auto found = bytes_.find(address + i);
            if (found == bytes_.end()) throw std::out_of_range("sparse test memory read");
            dest[i] = found->second;
        }
    }
    void write(uint64_t address, const uint8_t* src, size_t size) {
        if (size && src == nullptr) throw std::invalid_argument("null sparse test write");
        for (size_t i = 0; i < size; ++i) bytes_[address + i] = src[i];
    }
    std::unordered_map<uint64_t, uint8_t> bytes_;
};

inline bool expectedCondition(unsigned condition, uint32_t flags) {
    const bool cf = (flags & (1U << 0)) != 0;
    const bool pf = (flags & (1U << 2)) != 0;
    const bool zf = (flags & (1U << 6)) != 0;
    const bool sf = (flags & (1U << 7)) != 0;
    const bool of = (flags & (1U << 11)) != 0;
    switch (condition) {
    case 0: return of;
    case 1: return !of;
    case 2: return cf;
    case 3: return !cf;
    case 4: return zf;
    case 5: return !zf;
    case 6: return cf || zf;
    case 7: return !cf && !zf;
    case 8: return sf;
    case 9: return !sf;
    case 10: return pf;
    case 11: return !pf;
    case 12: return sf != of;
    case 13: return sf == of;
    case 14: return zf || sf != of;
    default: return !zf && sf == of;
    }
}

inline void qualifyConditions() {
    Memory memory(0x10000, false);
    IA32ISAPlugin plugin;
    constexpr uint32_t arithmeticMask = (1U << 0) | (1U << 2) | (1U << 6) | (1U << 7) | (1U << 11);
    for (unsigned condition = 0; condition < 16; ++condition) {
        for (unsigned combination = 0; combination < 32; ++combination) {
            uint32_t flags = 0x202;
            if (combination & 1U) flags |= 1U << 0;
            if (combination & 2U) flags |= 1U << 2;
            if (combination & 4U) flags |= 1U << 6;
            if (combination & 8U) flags |= 1U << 7;
            if (combination & 16U) flags |= 1U << 11;
            initialize(plugin, 0x100, 0x3000, flags);
            const std::vector<uint8_t> code{static_cast<uint8_t>(0x70U + condition), 1};
            loadCode(memory, 0x100, code);
            check(plugin.step(memory) == ISAExecutionResult::CONTINUE, "short Jcc execution");
            const uint32_t expectedIp = expectedCondition(condition, flags) ? 0x103 : 0x102;
            check(plugin.getPC() == expectedIp, "short Jcc condition or target");
            check(plugin.getIA32State().getEFLAGS() == flags, "Jcc changed EFLAGS");
            ++cases;
        }
        initialize(plugin, 0x100, 0x3000, 0x8D7);
        std::vector<uint8_t> near{0x0F, static_cast<uint8_t>(0x80U + condition), 1, 0, 0, 0};
        loadCode(memory, 0x100, near);
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE, "near Jcc execution");
        check(plugin.getPC() == (expectedCondition(condition, 0x8D7) ? 0x107U : 0x106U),
              "near Jcc displacement");
        check((plugin.getIA32State().getEFLAGS() & arithmeticMask) == (0x8D7U & arithmeticMask),
              "near Jcc changed condition flags");
        ++cases;
    }
}

inline void qualifyBranchesAndControlTransfers() {
    Memory memory(0x10000, false);
    IA32ISAPlugin plugin;
    for (const auto& item : std::array<std::pair<std::vector<uint8_t>, uint32_t>, 4>{
             std::pair{std::vector<uint8_t>{0xEB, 0x02}, 0x104U},
             std::pair{std::vector<uint8_t>{0xEB, 0xFC}, 0x0FEU},
             std::pair{std::vector<uint8_t>{0xEB, 0x00}, 0x102U},
             std::pair{std::vector<uint8_t>{0xE9, 0xFC, 0xFF, 0xFF, 0xFF}, 0x101U}}) {
        initialize(plugin);
        loadCode(memory, 0x100, item.first);
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE, "relative JMP execution");
        check(plugin.getPC() == item.second, "relative JMP target");
        check(plugin.getIA32State().getEFLAGS() == 0x202, "JMP changed EFLAGS");
        ++cases;
    }
    initialize(plugin);
    loadCode(memory, 0x100, {0x66, 0xEB, 0x02});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x105,
          "operand-size overridden rel8 JMP");
    initialize(plugin);
    loadCode(memory, 0x100, {0x66, 0xE9, 0xFC, 0xFF});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x100,
          "operand-size overridden rel16 JMP");
    initialize(plugin, 0x100, 0x3000, 0x242);
    loadCode(memory, 0x100, {0x66, 0x0F, 0x84, 0x01, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x106,
          "operand-size overridden near Jcc");
    ++cases;
    initialize(plugin);
    plugin.getIA32State().writeGPR32(0, 0x220);
    loadCode(memory, 0x100, {0xFF, 0xE0});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x220,
          "register indirect JMP");
    ++cases;

    initialize(plugin);
    plugin.getIA32State().writeGPR32(5, 0x400);
    plugin.getIA32State().writeGPR32(1, 3);
    memory.write<uint32_t>(0x41C, 0x240);
    loadCode(memory, 0x100, {0xFF, 0x64, 0x8D, 0x10}); // jmp [ebp+ecx*4+10h]
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x240,
          "SIB memory indirect JMP");
    ++cases;

    initialize(plugin);
    loadCode(memory, 0x100, {0xE8, 0x0B, 0, 0, 0});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x110,
          "relative CALL target");
    check(plugin.getIA32State().readGPR32(4) == 0x2FFC && memory.read<uint32_t>(0x2FFC) == 0x105,
          "relative CALL return-address push");
    check(plugin.getIA32State().getEFLAGS() == 0x202, "CALL changed EFLAGS");
    loadCode(memory, 0x110, {0xC3});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x105 &&
          plugin.getIA32State().readGPR32(4) == 0x3000, "RET return address");
    ++cases;

    initialize(plugin);
    plugin.getIA32State().writeGPR32(0, 0x220);
    loadCode(memory, 0x100, {0xFF, 0xD0});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x220 &&
          plugin.getIA32State().readGPR32(4) == 0x2FFC && memory.read<uint32_t>(0x2FFC) == 0x102,
          "register indirect CALL");
    ++cases;

    initialize(plugin, 0x100, 0x200);
    memory.write<uint32_t>(0x200, 0x260);
    loadCode(memory, 0x100, {0xFF, 0x14, 0x24}); // call [esp]
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x260 &&
          plugin.getIA32State().readGPR32(4) == 0x1FC && memory.read<uint32_t>(0x1FC) == 0x103 &&
          memory.read<uint32_t>(0x200) == 0x260, "CALL [ESP] pre-state target resolution");
    ++cases;

    initialize(plugin, 0x100, 0x200);
    memory.write<uint32_t>(0x200, 0x345);
    loadCode(memory, 0x100, {0xC2, 0x08, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x345 &&
          plugin.getIA32State().readGPR32(4) == 0x20C, "RET imm16 stack cleanup");
    ++cases;

    initialize(plugin, 0x100, 0x200);
    plugin.getIA32State().writeGPR32(0, 0x300);
    loadCode(memory, 0x100, {0x66, 0xE8, 0x0A, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x10E &&
          plugin.getIA32State().readGPR32(4) == 0x1FE && read16(memory, 0x1FE) == 0x104,
          "operand-size overridden CALL width");
    ++cases;

    initialize(plugin, 0x100, 0x200, 0x8D7);
    plugin.getIA32State().writeGPR32(0, 0x300);
    loadCode(memory, 0x100, {0xFF, 0xD0});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().getEFLAGS() == 0x8D7, "indirect CALL flag preservation");
    initialize(plugin, 0x100, 0x200);
    plugin.getIA32State().writeGPR32(0, 0x260);
    loadCode(memory, 0x100, {0x66, 0xFF, 0xE0});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x260,
          "16-bit register indirect JMP");
    initialize(plugin, 0x100, 0x200);
    plugin.getIA32State().writeGPR32(0, 0x345);
    loadCode(memory, 0x100, {0x66, 0xFF, 0xD0});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x345 &&
          plugin.getIA32State().readGPR32(4) == 0x1FE && read16(memory, 0x1FE) == 0x103,
          "16-bit register indirect CALL");
    initialize(plugin, 0x100, 0x200);
    write16(memory, 0x400, 0x345);
    loadCode(memory, 0x100, {0x66, 0xFF, 0x15, 0x00, 0x04, 0x00, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x345 &&
          plugin.getIA32State().readGPR32(4) == 0x1FE && read16(memory, 0x1FE) == 0x107,
          "16-bit memory indirect CALL");
    initialize(plugin, 0x100, 0x200);
    write16(memory, 0x200, 0x2345);
    loadCode(memory, 0x100, {0x66, 0xC3});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x2345 &&
          plugin.getIA32State().readGPR32(4) == 0x202, "16-bit RET target and stack increment");
    ++cases;
}

inline void qualifyStackOperations() {
    Memory memory(0x10000, false);
    IA32ISAPlugin plugin;
    constexpr std::array<uint32_t, 4> patterns{0, 1, 0x80000000U, 0xFFFFFFFFU};
    for (uint8_t reg = 0; reg < 8; ++reg) {
        for (uint32_t pattern : patterns) {
            initialize(plugin, 0x100, 0x3000);
            if (reg != 4) plugin.getIA32State().writeGPR32(reg, pattern);
            const uint32_t pushedValue = reg == 4 ? 0x3000U : pattern;
            loadCode(memory, 0x100, {static_cast<uint8_t>(0x50U + reg)});
            check(plugin.step(memory) == ISAExecutionResult::CONTINUE, "PUSH register");
            check(plugin.getIA32State().readGPR32(4) == 0x2FFC && memory.read<uint32_t>(0x2FFC) == pushedValue,
                  "PUSH register source or store");
            const uint8_t popReg = static_cast<uint8_t>(0x58U + reg);
            loadCode(memory, 0x101, {popReg});
            check(plugin.step(memory) == ISAExecutionResult::CONTINUE, "POP register");
            const uint32_t expectedEsp = reg == 4 ? pushedValue : 0x3000;
            check(plugin.getIA32State().readGPR32(4) == expectedEsp, "POP register or POP ESP semantics");
            if (reg != 4) check(plugin.getIA32State().readGPR32(reg) == pattern, "register push/pop round trip");
            ++cases;
        }
    }
    for (uint8_t reg = 0; reg < 8; ++reg) {
        initialize(plugin, 0x100, 0x3000);
        if (reg == 4) plugin.getIA32State().writeGPR32(reg, 0x3000);
        else plugin.getIA32State().writeGPR32(reg, 0x12340000U | (0x8000U + reg));
        loadCode(memory, 0x100, {0x66, static_cast<uint8_t>(0x50U + reg)});
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
              plugin.getIA32State().readGPR32(4) == 0x2FFE &&
              read16(memory, 0x2FFE) == static_cast<uint16_t>(reg == 4 ? 0x3000 : 0x8000U + reg), "PUSH r16");
        loadCode(memory, 0x102, {0x66, static_cast<uint8_t>(0x58U + reg)});
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getIA32State().readGPR32(4) == 0x3000,
              "POP r16 stack increment");
        if (reg != 4)
            check(plugin.getIA32State().readGPR32(reg) == (0x12340000U | (0x8000U + reg)),
                  "POP r16 preserved upper half");
        ++cases;
    }
    for (uint8_t immediate : {uint8_t{0}, uint8_t{1}, uint8_t{0x7F}, uint8_t{0x80}, uint8_t{0xFF}}) {
        initialize(plugin, 0x100, 0x3000);
        loadCode(memory, 0x100, {0x6A, immediate});
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
              memory.read<uint32_t>(0x2FFC) == static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(immediate))),
              "PUSH sign-extended imm8");
        ++cases;
    }
    for (uint16_t immediate : {uint16_t{0}, uint16_t{1}, uint16_t{0x7F}, uint16_t{0x80}, uint16_t{0xFF}, uint16_t{0x8000}, uint16_t{0xFFFF}}) {
        initialize(plugin, 0x100, 0x3000);
        loadCode(memory, 0x100, {0x66, 0x68, static_cast<uint8_t>(immediate), static_cast<uint8_t>(immediate >> 8)});
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE && read16(memory, 0x2FFE) == immediate,
              "PUSH imm16");
        ++cases;
    }
    initialize(plugin, 0x100, 0x200);
    loadCode(memory, 0x100, {0x54});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && memory.read<uint32_t>(0x1FC) == 0x200,
          "PUSH ESP uses pre-decrement value");

    initialize(plugin, 0x100, 0x200);
    memory.write<uint32_t>(0x1FC, 0xAABBCCDD);
    loadCode(memory, 0x100, {0xFF, 0x74, 0x24, 0xFC}); // push [esp-4], overlap destination
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          memory.read<uint32_t>(0x1FC) == 0xAABBCCDD && plugin.getIA32State().readGPR32(4) == 0x1FC,
          "PUSH memory source overlapping stack destination");

    initialize(plugin, 0x100, 0x200);
    memory.write<uint32_t>(0x200, 0x12345678);
    loadCode(memory, 0x100, {0x8F, 0x04, 0x24}); // pop [esp], destination sees ESP after increment
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0x204 && memory.read<uint32_t>(0x204) == 0x12345678,
          "POP [ESP] post-increment effective address");

    initialize(plugin, 0x100, 0x200);
    memory.write<uint32_t>(0x200, 0x12345678);
    loadCode(memory, 0x100, {0x66, 0x5C});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getIA32State().readGPR32(4) == 0x5678,
          "POP SP combines incremented upper bits and loaded low word");
    ++cases;

    initialize(plugin, 0x100, 0x3000);
    plugin.getIA32State().writeGPR32(3, 0x400);
    plugin.getIA32State().writeGPR32(6, 0x100);
    memory.write<uint32_t>(0x500, 0x76543210);
    loadCode(memory, 0x100, {0x67, 0xFF, 0x30}); // push dword [bx+si], 32-bit stack address
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0x2FFC && memory.read<uint32_t>(0x2FFC) == 0x76543210,
          "address-size override changed stack-address size");
    initialize(plugin, 0x100, 0x3000);
    plugin.getIA32State().writeGPR32(3, 0x400);
    plugin.getIA32State().writeGPR32(6, 0x100);
    write16(memory, 0x500, 0x80FF);
    loadCode(memory, 0x100, {0x66, 0x67, 0xFF, 0x30});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0x2FFE && read16(memory, 0x2FFE) == 0x80FF,
          "16-bit PUSH memory with independent address and stack widths");
    initialize(plugin, 0x100, 0x200);
    write16(memory, 0x200, 0x5678);
    loadCode(memory, 0x100, {0x66, 0x8F, 0x05, 0x00, 0x04, 0x00, 0x00});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0x202 && read16(memory, 0x400) == 0x5678,
          "16-bit POP memory destination");

    initialize(plugin, 0x100, 0x2001);
    loadCode(memory, 0x100, {0x50});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0x1FFD && memory.read<uint32_t>(0x1FFD) != 0,
          "unaligned ordinary RAM stack write");
    loadCode(memory, 0x101, {0x58});
    check(plugin.step(memory) == ISAExecutionResult::CONTINUE && plugin.getIA32State().readGPR32(4) == 0x2001,
          "unaligned ordinary RAM stack read");
    ++cases;
}

inline void qualifyDecodeAndAtomicity() {
    Memory memory(0x5000, false);
    IA32ISAPlugin plugin;
    const auto rejected = [&](const std::vector<uint8_t>& code, IA32DecodeStatus status) {
        memory.Clear();
        const uint32_t ip = status == IA32DecodeStatus::TRUNCATED_INSTRUCTION
            ? static_cast<uint32_t>(0x5000U - code.size()) : 0x100U;
        initialize(plugin, ip);
        loadCode(memory, ip, code);
        const auto before = plugin.serialize_state();
        const auto decoded = plugin.decode(memory);
        check(plugin.getLastDecodeDiagnostic().status == status, "control/stack decode status");
        check(plugin.execute(memory, decoded) == ISAExecutionResult::EXCEPTION, "rejected instruction executed");
        check(plugin.serialize_state() == before, "rejected decode changed CPU state");
        ++cases;
    };
    rejected({0xEB}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0xE9, 1, 2}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0x0F}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0x0F, 0x84, 1, 2}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0xFF}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0xFF, 0x24}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0xFF, 0x24, 0x85}, IA32DecodeStatus::TRUNCATED_INSTRUCTION);
    rejected({0x8F, 0xC8}, IA32DecodeStatus::INVALID_ENCODING);
    rejected({0xFF, 0xF8}, IA32DecodeStatus::INVALID_ENCODING);
    rejected({0xFF, 0xD8}, IA32DecodeStatus::INVALID_ENCODING);
    rejected({0x9A}, IA32DecodeStatus::VALID_UNIMPLEMENTED);
    rejected({0xEA}, IA32DecodeStatus::VALID_UNIMPLEMENTED);
    rejected({0xCA}, IA32DecodeStatus::VALID_UNIMPLEMENTED);
    rejected({0xCB}, IA32DecodeStatus::VALID_UNIMPLEMENTED);
    rejected({0xFF, 0x18}, IA32DecodeStatus::VALID_UNIMPLEMENTED);
    rejected({0xFF, 0x28}, IA32DecodeStatus::VALID_UNIMPLEMENTED);
    rejected({0x2E, 0xEB, 0}, IA32DecodeStatus::UNSUPPORTED_PREFIX);

    // Failed stack and indirect accesses leave CPU state and all ordinary RAM intact.
    memory.Clear();
    initialize(plugin, 0x100, 0);
    loadCode(memory, 0x100, {0x50});
    auto before = plugin.serialize_state();
    std::vector<uint8_t> ramBefore(memory.GetRawData(), memory.GetRawData() + memory.GetTotalSize());
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "PUSH write failure atomicity");
    check(std::equal(ramBefore.begin(), ramBefore.end(), memory.GetRawData()), "PUSH failure changed RAM");
    ++cases;

    memory.Clear();
    initialize(plugin, 0x100, 0x3000);
    loadCode(memory, 0x100, {0xFF, 0x25, 0x00, 0x50, 0, 0});
    before = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "unmapped indirect JMP target read atomicity");
    loadCode(memory, 0x100, {0xFF, 0x15, 0x00, 0x50, 0, 0});
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "unmapped indirect CALL target read atomicity");
    ++cases;

    memory.Clear();
    initialize(plugin, 0x100, 0x5000);
    loadCode(memory, 0x100, {0x58});
    before = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "unmapped stack read atomicity");
    ++cases;

    memory.Clear();
    initialize(plugin, 0x100, 0);
    loadCode(memory, 0x100, {0xE8, 0, 0, 0, 0});
    before = plugin.serialize_state();
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "CALL return-address store failure atomicity");
    ++cases;

    memory.Clear();
    initialize(plugin, 0x100, 0x2FFC);
    memory.write<uint32_t>(0x2FFC, 0x12345678);
    loadCode(memory, 0x100, {0x8F, 0x05, 0x00, 0x50, 0, 0}); // pop [5000h]
    before = plugin.serialize_state();
    const auto popRamBefore = std::vector<uint8_t>(memory.GetRawData(), memory.GetRawData() + memory.GetTotalSize());
    check(plugin.step(memory) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "POP destination write failure atomicity");
    check(std::equal(popRamBefore.begin(), popRamBefore.end(), memory.GetRawData()), "POP failure changed RAM");
    ++cases;

    Memory paged(0x5000, true);
    paged.GetMMU().MapIdentityRange(0, 0x3000, PermissionFlags::READ_WRITE_EXECUTE);
    paged.GetMMU().UnmapPage(0x3000);
    initialize(plugin, 0x100, 0x3002);
    paged.write<uint8_t>(0x2FFE, 0xA5);
    paged.write<uint8_t>(0x2FFF, 0x5A);
    loadCode(paged, 0x100, {0x50});
    before = plugin.serialize_state();
    check(plugin.step(paged) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "cross-page PUSH into unmapped page");
    check(paged.read<uint8_t>(0x2FFE) == 0xA5 && paged.read<uint8_t>(0x2FFF) == 0x5A,
          "cross-page PUSH partially wrote first page");
    ++cases;

    Memory crossingRead(0x5000, true);
    crossingRead.GetMMU().MapIdentityRange(0, 0x3000, PermissionFlags::READ_WRITE_EXECUTE);
    crossingRead.GetMMU().UnmapPage(0x3000);
    initialize(plugin, 0x100, 0x2FFE);
    crossingRead.write<uint32_t>(0x2FFE, 0xA1B2C3D4);
    loadCode(crossingRead, 0x100, {0x58});
    before = plugin.serialize_state();
    check(plugin.step(crossingRead) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "cross-page POP read from unmapped page");
    ++cases;

    Memory readOnly(0x5000, true);
    readOnly.GetMMU().MapIdentityRange(0, 0x3000, PermissionFlags::READ_WRITE_EXECUTE);
    readOnly.GetMMU().SetPagePermissions(0x2000, PermissionFlags::READ);
    initialize(plugin, 0x100, 0x2004);
    loadCode(readOnly, 0x100, {0x50});
    before = plugin.serialize_state();
    check(plugin.step(readOnly) == ISAExecutionResult::EXCEPTION && plugin.serialize_state() == before,
          "PUSH to read-only stack page");
    ++cases;
}

inline void qualify() {
    qualifyConditions();
    qualifyBranchesAndControlTransfers();
    qualifyStackOperations();
    qualifyDecodeAndAtomicity();
    // wraparound cases are run separately after sparse-memory stack round trips below
    SparseMemory sparse;
    IA32ISAPlugin plugin;
    initialize(plugin, 0xFFFFFFFEU, 0x3000);
    loadCode(sparse, 0xFFFFFFFEU, {0xEB, 0x00});
    check(plugin.step(sparse) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0,
          "EIP wraps at 32 bits after a branch");
    initialize(plugin, 0x100, 0);
    loadCode(sparse, 0x100, {0x50});
    check(plugin.step(sparse) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0xFFFFFFFCU, "ESP wraps downward at 32 bits");
    std::array<uint8_t, 4> stack{};
    sparse.ReadRam(0xFFFFFFFCU, stack.data(), stack.size());
    check(stack[0] == 0 && stack[1] == 0 && stack[2] == 0xB0 && stack[3] == 0xA0,
          "wrapped PUSH little-endian store");
    loadCode(sparse, 0x101, {0x5B}); // pop ebx; ESP wraps upward to zero
    check(plugin.step(sparse) == ISAExecutionResult::CONTINUE &&
          plugin.getIA32State().readGPR32(4) == 0 && plugin.getIA32State().readGPR32(3) == 0xA0B00000,
          "ESP wraps upward at 32 bits");
    ++cases;

    initialize(plugin, 0x100, 0);
    loadCode(sparse, 0x100, {0xE8, 0x0B, 0, 0, 0});
    loadCode(sparse, 0x110, {0xC3});
    check(plugin.step(sparse) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x110 &&
          plugin.getIA32State().readGPR32(4) == 0xFFFFFFFCU, "CALL stack-pointer wrap");
    check(plugin.step(sparse) == ISAExecutionResult::CONTINUE && plugin.getPC() == 0x105 &&
          plugin.getIA32State().readGPR32(4) == 0, "RET stack-pointer wrap");
    ++cases;
}

} // namespace ia32_control_flow_qualification
