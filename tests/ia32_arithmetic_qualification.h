#pragma once

#include "IA32ISAPlugin.h"
#include "memory.h"
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace ia32_qualification {
using namespace ia64;

enum class Op { Add, Adc, Sub, Sbb, Cmp, And, Or, Xor, Test, Inc, Dec, Neg, Not };
inline constexpr uint32_t arithmeticMask = 0x8D5U;
inline constexpr uint32_t initialFlags = 0x003F7FD7U;
inline uint64_t cases = 0, checks = 0;

inline void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(std::string("IA-32 arithmetic: ") + message +
                                              " at case " + std::to_string(cases));
}

struct Expected { uint32_t value, flags; bool writes; };

// The oracle uses mathematical signed ranges and nibble arithmetic independently
// of the implementation's bitwise overflow and auxiliary-carry formulas.
inline Expected reference(Op op, uint32_t a, uint32_t b, unsigned width, uint32_t old) {
    const int64_t modulus = int64_t{1} << width;
    const int64_t sign = modulus / 2;
    const int64_t mask = modulus - 1;
    const int64_t x = a & mask, y = b & mask;
    const auto signedValue = [&](int64_t n) { return n >= sign ? n - modulus : n; };
    if (op == Op::Not) return {static_cast<uint32_t>((mask - x) & mask), old, true};
    bool writes = op != Op::Cmp && op != Op::Test;
    bool logical = op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Test;
    bool unary = op == Op::Inc || op == Op::Dec;
    bool sub = op == Op::Sub || op == Op::Sbb || op == Op::Cmp || op == Op::Dec || op == Op::Neg;
    int64_t raw = 0, signedRaw = 0, nibble = 0;
    if (logical) {
        if (op == Op::Or) raw = x | y;
        else if (op == Op::Xor) raw = x ^ y;
        else raw = x & y;
    } else {
        int64_t left = op == Op::Neg ? 0 : x;
        int64_t right = op == Op::Neg ? x : unary ? 1 : y;
        int64_t carry = (op == Op::Adc || op == Op::Sbb) ? (old & 1U) : 0;
        raw = sub ? left - right - carry : left + right + carry;
        signedRaw = sub ? signedValue(left) - signedValue(right) - carry
                        : signedValue(left) + signedValue(right) + carry;
        nibble = sub ? (left % 16) - (right % 16) - carry
                     : (left % 16) + (right % 16) + carry;
    }
    const uint32_t value = static_cast<uint32_t>(raw & mask);
    uint32_t flags = 0;
    unsigned ones = 0;
    for (unsigned i = 0; i < 8; ++i) ones += (value >> i) & 1U;
    if (ones % 2 == 0) flags |= 4;
    if (value == 0) flags |= 64;
    if (value >= static_cast<uint32_t>(sign)) flags |= 128;
    if (!logical) {
        if (raw < 0 || raw >= modulus) flags |= 1;
        if (nibble < 0 || nibble >= 16) flags |= 16;
        if (signedRaw < -sign || signedRaw >= sign) flags |= 2048;
    }
    if (unary) flags = (flags & ~1U) | (old & 1U);
    return {value, (old & ~arithmeticMask) | flags, writes};
}

inline uint32_t readAlias(const std::array<uint32_t, 8>& regs, unsigned reg, unsigned width) {
    if (width == 8) return (regs[reg % 4] >> (reg >= 4 ? 8 : 0)) & 255U;
    return width == 16 ? regs[reg] & 65535U : regs[reg];
}
inline void writeAlias(std::array<uint32_t, 8>& regs, unsigned reg, unsigned width, uint32_t value) {
    if (width == 8) {
        unsigned shift = reg >= 4 ? 8 : 0;
        regs[reg % 4] = (regs[reg % 4] & ~(255U << shift)) | ((value & 255U) << shift);
    } else if (width == 16) regs[reg] = (regs[reg] & 0xFFFF0000U) | (value & 65535U);
    else regs[reg] = value;
}

struct Harness {
    Memory memory{0x4000, false};
    IA32ISAPlugin plugin;
    static constexpr uint32_t ip = 0x100;
    Harness() { check(plugin.getIA32State().configureFlat32Fixture(ip, 0x3000), "configure"); }
    void run(Op op, unsigned width, unsigned dst, unsigned src, uint32_t a, uint32_t b,
             uint32_t flags, const std::vector<uint8_t>& code, bool immediate, bool unary) {
        ++cases;
        auto& state = plugin.getIA32State();
        std::array<uint32_t, 8> regs = {0xA1B2C3D4U, 0x12345678U, 0x89ABCDEFU, 0xFEDCBA98U,
                                         0x76543210U, 0x0F1E2D3CU, 0x55AA55AAU, 0xC001D00DU};
        writeAlias(regs, dst, width, a);
        if (!unary && !immediate) writeAlias(regs, src, width, b);
        const uint32_t actualA = readAlias(regs, dst, width);
        const uint32_t actualB = unary ? 0 : immediate ? b : readAlias(regs, src, width);
        const Expected expected = reference(op, actualA, actualB, width, flags);
        for (unsigned i = 0; i < 8; ++i) state.writeGPR32(i, regs[i]);
        if (expected.writes) writeAlias(regs, dst, width, expected.value);
        state.setEIP(ip);
        state.setEFLAGS(flags);
        check(plugin.step(memory) == ISAExecutionResult::CONTINUE, "execution");
        check(state.getEIP() == ip + code.size(), "EIP");
        check(state.getEFLAGS() == expected.flags, "flags");
        for (unsigned i = 0; i < 8; ++i) check(state.readGPR32(i) == regs[i], "register");
    }
    void load(const std::vector<uint8_t>& code) { memory.loadBuffer(ip, code); }
};

inline std::vector<uint8_t> prefix(unsigned width, uint8_t opcode) {
    if (width == 16) return {0x66, opcode};
    return {opcode};
}
inline void appendImmediate(std::vector<uint8_t>& code, uint32_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) code.push_back(static_cast<uint8_t>(value >> (8 * i)));
}
inline constexpr std::array<Op, 9> binaryOps = {Op::Add, Op::Adc, Op::Sub, Op::Sbb, Op::Cmp,
                                                Op::And, Op::Or, Op::Xor, Op::Test};
inline unsigned extension(Op op) {
    switch (op) {
    case Op::Add: return 0; case Op::Or: return 1; case Op::Adc: return 2;
    case Op::Sbb: return 3; case Op::And: return 4; case Op::Sub: return 5;
    case Op::Xor: return 6; case Op::Cmp: return 7; default: return 0;
    }
}
inline std::vector<uint8_t> binaryCode(Op op, unsigned width, unsigned dst, unsigned src, bool reverse) {
    uint8_t opcode = op == Op::Test ? 0x84 : static_cast<uint8_t>(extension(op) * 8 + (reverse ? 2 : 0));
    if (width != 8) ++opcode;
    auto code = prefix(width, opcode);
    unsigned reg = reverse ? dst : src, rm = reverse ? src : dst;
    code.push_back(static_cast<uint8_t>(0xC0 | (reg << 3) | rm));
    return code;
}
inline std::vector<uint8_t> unaryCode(Op op, unsigned width, unsigned dst) {
    const bool incdec = op == Op::Inc || op == Op::Dec;
    auto code = prefix(width, incdec ? (width == 8 ? 0xFE : 0xFF) : (width == 8 ? 0xF6 : 0xF7));
    unsigned ext = incdec ? (op == Op::Dec ? 1 : 0) : (op == Op::Not ? 2 : 3);
    code.push_back(static_cast<uint8_t>(0xC0 | (ext << 3) | dst));
    return code;
}

inline void qualifyArithmetic() {
    Harness h;
    for (Op op : binaryOps) {
        auto code = binaryCode(op, 8, 0, 1, false);
        h.load(code);
        for (uint32_t a = 0; a < 256; ++a) for (uint32_t b = 0; b < 256; ++b) {
            unsigned carries = op == Op::Adc || op == Op::Sbb ? 2 : 1;
            for (unsigned c = 0; c < carries; ++c) {
                uint32_t flags = (((a ^ b) & 2U) ? initialFlags : 0x202U) & ~1U;
                flags |= carries == 2 ? c : ((a ^ b) & 1U);
                h.run(op, 8, 0, 1, a, b, flags, code, false, false);
            }
        }
    }
    for (Op op : {Op::Inc, Op::Dec, Op::Neg, Op::Not}) {
        auto code = unaryCode(op, 8, 4); // AH exercises high-byte alias preservation.
        h.load(code);
        for (uint32_t a = 0; a < 256; ++a) for (unsigned c = 0; c < 2; ++c)
            h.run(op, 8, 4, 0, a, 0, (((a & 1U) ? initialFlags : 0x202U) & ~1U) | c, code, false, true);
    }

    uint32_t seed = 0x86A2C0DEU;
    const auto random = [&]() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; };
    for (unsigned width : {16U, 32U}) {
        uint32_t mask = width == 16 ? 0xFFFFU : 0xFFFFFFFFU;
        uint32_t sign = uint32_t{1} << (width - 1);
        const std::array<uint32_t, 14> bounds = {0, 1, mask, sign - 1, sign, sign + 1,
            15, 16, 17, 0x55AA55AAU & mask, 0xAA55AA55U & mask, mask - 1, 0x7FU, 0x80U};
        for (Op op : binaryOps) {
            auto code = binaryCode(op, width, 0, 1, false);
            h.load(code);
            for (uint32_t a : bounds) for (uint32_t b : bounds) for (unsigned c = 0; c < 2; ++c)
                h.run(op, width, 0, 1, a, b, (initialFlags & ~1U) | c, code, false, false);
            for (unsigned i = 0; i < 1000; ++i) {
                unsigned dst = random() & 7, src = random() & 7;
                bool reverse = op != Op::Test && (random() & 1);
                code = binaryCode(op, width, dst, src, reverse);
                uint32_t a = random(), b = random(), flags = (random() & initialFlags) | 2U;
                h.load(code);
                h.run(op, width, dst, src, a, b, flags, code, false, false);
            }
        }
        for (Op op : {Op::Inc, Op::Dec, Op::Neg, Op::Not}) for (unsigned dst = 0; dst < 8; ++dst) {
            auto code = unaryCode(op, width, dst);
            h.load(code);
            for (uint32_t a : bounds) for (unsigned c = 0; c < 2; ++c)
                h.run(op, width, dst, 0, a, 0, (initialFlags & ~1U) | c, code, false, true);
        }
    }
    // All register encodings and both direction bits, including overlapping byte aliases.
    for (unsigned width : {8U, 16U, 32U}) for (Op op : binaryOps)
        for (unsigned dst = 0; dst < 8; ++dst) for (unsigned src = 0; src < 8; ++src)
            for (unsigned direction = 0; direction < (op == Op::Test ? 1U : 2U); ++direction) {
                auto code = binaryCode(op, width, dst, src, direction != 0);
                h.load(code);
                h.run(op, width, dst, src, 0x80FF7F01U, 0xF00F55AAU, initialFlags,
                      code, false, false);
            }

    for (unsigned width : {8U, 16U, 32U}) for (Op op : binaryOps) {
        for (uint32_t imm : {0U, 1U, 0x7FU, 0x80U, 0xFFU}) {
            // Group 1 80/81/83 and Group 3 TEST, plus accumulator forms.
            for (unsigned form = 0; form < 3; ++form) {
                if (form == 2 && (op == Op::Test || width == 8)) continue;
                uint32_t value = imm;
                std::vector<uint8_t> code;
                if (form == 0) {
                    uint8_t opcode = op == Op::Test ? 0xA8 : static_cast<uint8_t>(extension(op) * 8 + 4);
                    if (width != 8) ++opcode;
                    code = prefix(width, opcode);
                    appendImmediate(code, value, width / 8);
                } else {
                    uint8_t opcode = op == Op::Test ? (width == 8 ? 0xF6 : 0xF7) :
                        form == 2 ? 0x83 : width == 8 ? 0x80 : 0x81;
                    code = prefix(width, opcode);
                    code.push_back(static_cast<uint8_t>(0xC0 | ((op == Op::Test ? 0 : extension(op)) << 3)));
                    if (form == 2 && width != 8) {
                        if (imm >= 0x80) value |= 0xFFFFFF00U;
                        appendImmediate(code, imm, 1);
                    } else appendImmediate(code, value, width / 8);
                }
                h.load(code);
                h.run(op, width, 0, 0, 0x7FFFFFFFU, value, initialFlags, code, true, false);
            }
        }
    }
    for (unsigned width : {16U, 32U}) for (unsigned reg = 0; reg < 8; ++reg)
        for (Op op : {Op::Inc, Op::Dec}) {
            auto code = prefix(width, static_cast<uint8_t>((op == Op::Inc ? 0x40 : 0x48) + reg));
            h.load(code);
            h.run(op, width, reg, 0, 0x7FFFFFFFU, 0, initialFlags, code, false, true);
        }
}
} // namespace ia32_qualification
