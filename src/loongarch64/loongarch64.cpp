#include "loongarch64.h"
#include "PageFault.h"

#include <array>
#include <bit>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace loongarch64 {
namespace {

constexpr uint16_t kStateVersion = 1;
constexpr uint16_t kStatePayloadSize = 265;
constexpr uint32_t kRegisterRegisterMask = 0xffff8000u;
constexpr uint32_t kImmediateMask = 0xffc00000u;

struct OpcodePattern {
    uint32_t value;
    uint32_t mask;
};

enum class OperandFormat { RRR, RR, FieldW, FieldD, BytepickW, BytepickD, U12, Shift5, Shift6, I20, I12, I16, Shift2 };

struct IntegerOperation {
    uint32_t value;
    uint32_t mask;
    InstructionId id;
    OperandFormat format;
    const char* name;
};

// Opcode patterns match the LA64 decode fields in QEMU 8.2.2.
constexpr std::array<IntegerOperation, 72> kIntegerOperations{{
    {0x00005800u, 0xfffffc00u, InstructionId::ExtWH, OperandFormat::RR, "ext.w.h"},
    {0x00005c00u, 0xfffffc00u, InstructionId::ExtWB, OperandFormat::RR, "ext.w.b"},
    {0x00080000u, 0xfffe0000u, InstructionId::BytepickW, OperandFormat::BytepickW, "bytepick.w"},
    {0x000c0000u, 0xfffc0000u, InstructionId::BytepickD, OperandFormat::BytepickD, "bytepick.d"},
    {0x00001000u, 0xfffffc00u, InstructionId::CloW, OperandFormat::RR, "clo.w"},
    {0x00001400u, 0xfffffc00u, InstructionId::ClzW, OperandFormat::RR, "clz.w"},
    {0x00001800u, 0xfffffc00u, InstructionId::CtoW, OperandFormat::RR, "cto.w"},
    {0x00001c00u, 0xfffffc00u, InstructionId::CtzW, OperandFormat::RR, "ctz.w"},
    {0x00002000u, 0xfffffc00u, InstructionId::CloD, OperandFormat::RR, "clo.d"},
    {0x00002400u, 0xfffffc00u, InstructionId::ClzD, OperandFormat::RR, "clz.d"},
    {0x00002800u, 0xfffffc00u, InstructionId::CtoD, OperandFormat::RR, "cto.d"},
    {0x00002c00u, 0xfffffc00u, InstructionId::CtzD, OperandFormat::RR, "ctz.d"},
    {0x00600000u, 0xffe08000u, InstructionId::BstrinsW, OperandFormat::FieldW, "bstrins.w"},
    {0x00800000u, 0xffc00000u, InstructionId::BstrinsD, OperandFormat::FieldD, "bstrins.d"},
    {0x00608000u, 0xffe08000u, InstructionId::BstrpickW, OperandFormat::FieldW, "bstrpick.w"},
    {0x00c00000u, 0xffc00000u, InstructionId::BstrpickD, OperandFormat::FieldD, "bstrpick.d"},
    {0x001c0000u, 0xffff8000u, InstructionId::MulW, OperandFormat::RRR, "mul.w"},
    {0x001c8000u, 0xffff8000u, InstructionId::MulhW, OperandFormat::RRR, "mulh.w"},
    {0x001d0000u, 0xffff8000u, InstructionId::MulhWU, OperandFormat::RRR, "mulh.wu"},
    {0x001d8000u, 0xffff8000u, InstructionId::MulD, OperandFormat::RRR, "mul.d"},
    {0x001e0000u, 0xffff8000u, InstructionId::MulhD, OperandFormat::RRR, "mulh.d"},
    {0x001e8000u, 0xffff8000u, InstructionId::MulhDU, OperandFormat::RRR, "mulh.du"},
    {0x00200000u, 0xffff8000u, InstructionId::DivW, OperandFormat::RRR, "div.w"},
    {0x00208000u, 0xffff8000u, InstructionId::ModW, OperandFormat::RRR, "mod.w"},
    {0x00210000u, 0xffff8000u, InstructionId::DivWU, OperandFormat::RRR, "div.wu"},
    {0x00218000u, 0xffff8000u, InstructionId::ModWU, OperandFormat::RRR, "mod.wu"},
    {0x00220000u, 0xffff8000u, InstructionId::DivD, OperandFormat::RRR, "div.d"},
    {0x00228000u, 0xffff8000u, InstructionId::ModD, OperandFormat::RRR, "mod.d"},
    {0x00230000u, 0xffff8000u, InstructionId::DivDU, OperandFormat::RRR, "div.du"},
    {0x00238000u, 0xffff8000u, InstructionId::ModDU, OperandFormat::RRR, "mod.du"},
    {0x00120000u, 0xffff8000u, InstructionId::Slt, OperandFormat::RRR, "slt"},
    {0x00128000u, 0xffff8000u, InstructionId::Sltu, OperandFormat::RRR, "sltu"},
    {0x02000000u, 0xffc00000u, InstructionId::Slti, OperandFormat::I12, "slti"},
    {0x02400000u, 0xffc00000u, InstructionId::Sltui, OperandFormat::I12, "sltui"},
    {0x10000000u, 0xfc000000u, InstructionId::Addu16iD, OperandFormat::I16, "addu16i.d"},
    {0x00040000u, 0xfffe0000u, InstructionId::AlslW, OperandFormat::Shift2, "alsl.w"},
    {0x00060000u, 0xfffe0000u, InstructionId::AlslWU, OperandFormat::Shift2, "alsl.wu"},
    {0x002c0000u, 0xfffe0000u, InstructionId::AlslD, OperandFormat::Shift2, "alsl.d"},
    {0x00130000u, 0xffff8000u, InstructionId::MaskEqz, OperandFormat::RRR, "maskeqz"},
    {0x00138000u, 0xffff8000u, InstructionId::MaskNez, OperandFormat::RRR, "masknez"},
    {0x00148000u, 0xffff8000u, InstructionId::And, OperandFormat::RRR, "and"},
    {0x00150000u, 0xffff8000u, InstructionId::Or, OperandFormat::RRR, "or"},
    {0x00158000u, 0xffff8000u, InstructionId::Xor, OperandFormat::RRR, "xor"},
    {0x00140000u, 0xffff8000u, InstructionId::Nor, OperandFormat::RRR, "nor"},
    {0x00168000u, 0xffff8000u, InstructionId::AndN, OperandFormat::RRR, "andn"},
    {0x00160000u, 0xffff8000u, InstructionId::OrN, OperandFormat::RRR, "orn"},
    {0x03400000u, 0xffc00000u, InstructionId::Andi, OperandFormat::U12, "andi"},
    {0x03800000u, 0xffc00000u, InstructionId::Ori, OperandFormat::U12, "ori"},
    {0x03c00000u, 0xffc00000u, InstructionId::Xori, OperandFormat::U12, "xori"},
    {0x00170000u, 0xffff8000u, InstructionId::SllW, OperandFormat::RRR, "sll.w"},
    {0x00178000u, 0xffff8000u, InstructionId::SrlW, OperandFormat::RRR, "srl.w"},
    {0x00180000u, 0xffff8000u, InstructionId::SraW, OperandFormat::RRR, "sra.w"},
    {0x00188000u, 0xffff8000u, InstructionId::SllD, OperandFormat::RRR, "sll.d"},
    {0x00190000u, 0xffff8000u, InstructionId::SrlD, OperandFormat::RRR, "srl.d"},
    {0x00198000u, 0xffff8000u, InstructionId::SraD, OperandFormat::RRR, "sra.d"},
    {0x00408000u, 0xffff8000u, InstructionId::SlliW, OperandFormat::Shift5, "slli.w"},
    {0x00448000u, 0xffff8000u, InstructionId::SrliW, OperandFormat::Shift5, "srli.w"},
    {0x00488000u, 0xffff8000u, InstructionId::SraiW, OperandFormat::Shift5, "srai.w"},
    {0x00410000u, 0xffff0000u, InstructionId::SlliD, OperandFormat::Shift6, "slli.d"},
    {0x00450000u, 0xffff0000u, InstructionId::SrliD, OperandFormat::Shift6, "srli.d"},
    {0x00490000u, 0xffff0000u, InstructionId::SraiD, OperandFormat::Shift6, "srai.d"},
    {0x001b0000u, 0xffff8000u, InstructionId::RotrW, OperandFormat::RRR, "rotr.w"},
    {0x001b8000u, 0xffff8000u, InstructionId::RotrD, OperandFormat::RRR, "rotr.d"},
    {0x004c8000u, 0xffff8000u, InstructionId::RotriW, OperandFormat::Shift5, "rotri.w"},
    {0x004d0000u, 0xffff0000u, InstructionId::RotriD, OperandFormat::Shift6, "rotri.d"},
    {0x14000000u, 0xfe000000u, InstructionId::Lu12iW, OperandFormat::I20, "lu12i.w"},
    {0x16000000u, 0xfe000000u, InstructionId::Lu32iD, OperandFormat::I20, "lu32i.d"},
    {0x03000000u, 0xffc00000u, InstructionId::Lu52iD, OperandFormat::I12, "lu52i.d"},
    {0x18000000u, 0xfe000000u, InstructionId::Pcaddi, OperandFormat::I20, "pcaddi"},
    {0x1c000000u, 0xfe000000u, InstructionId::Pcaddu12i, OperandFormat::I20, "pcaddu12i"},
    {0x1e000000u, 0xfe000000u, InstructionId::Pcaddu18i, OperandFormat::I20, "pcaddu18i"},
    {0x1a000000u, 0xfe000000u, InstructionId::Pcalau12i, OperandFormat::I20, "pcalau12i"}
}};

const IntegerOperation* integerOperation(InstructionId id) {
    for (const auto& operation : kIntegerOperations) {
        if (operation.id == id) return &operation;
    }
    return nullptr;
}

uint64_t arithmeticRight(uint64_t value, unsigned count, unsigned width) {
    const uint64_t mask = width == 64 ? ~uint64_t{0} : (uint64_t{1} << width) - 1;
    value &= mask;
    if (count == 0) return value;
    const uint64_t fill = (value & (uint64_t{1} << (width - 1))) != 0
        ? mask ^ (mask >> count) : 0;
    return (value >> count) | fill;
}

// Patterns are sourced from the GNU LoongArch opcode tables. They are used
// only to classify known neighboring instruction families as unsupported.
constexpr std::array<OpcodePattern, 3> kKnownRegisterOperations{{
    {0x001f0000u, kRegisterRegisterMask}, // mulw.d.w
    {0x001f8000u, kRegisterRegisterMask}, // mulw.d.wu
    {0x00240000u, kRegisterRegisterMask}  // crc.w.b.w
}};

constexpr std::array<OpcodePattern, 1> kKnownImmediateOperations{{
    {0x04000000u, 0xff000000u}     // csrxchg (recognized family, unsupported here)
}};

bool matchesAny(uint32_t word, const auto& patterns) {
    for (const OpcodePattern& pattern : patterns) {
        if ((word & pattern.mask) == pattern.value) {
            return true;
        }
    }
    return false;
}

uint64_t signExtend32(uint32_t value) {
    if ((value & 0x80000000u) != 0) {
        return 0xffffffff00000000ULL | static_cast<uint64_t>(value);
    }
    return static_cast<uint64_t>(value);
}

// Upper half of a 64 x 64 unsigned product using four 32-bit limbs.
// Each intermediate sum fits in 64 bits.
uint64_t multiplyHighUnsigned(uint64_t a, uint64_t b) {
    const uint64_t a0 = static_cast<uint32_t>(a), a1 = a >> 32;
    const uint64_t b0 = static_cast<uint32_t>(b), b1 = b >> 32;
    const uint64_t low = a0 * b0;
    const uint64_t mid = a1 * b0 + (low >> 32);
    const uint64_t cross = a0 * b1 + static_cast<uint32_t>(mid);
    return a1 * b1 + (mid >> 32) + (cross >> 32);
}

// Signed product differs from the unsigned product by these high-half
// corrections modulo 2^64.
uint64_t multiplyHighSigned(uint64_t a, uint64_t b) {
    return multiplyHighUnsigned(a, b) - ((a >> 63) ? b : 0) - ((b >> 63) ? a : 0);
}

// Work in unsigned magnitudes, including the signed minimum. A zero divisor
// produces zero for both operations. MIN / -1 wraps to MIN with remainder zero.
uint64_t divideOrRemainder(uint64_t a, uint64_t b, bool word, bool isSigned, bool remainder) {
    const uint64_t mask = word ? 0xffffffffULL : ~uint64_t{0};
    const uint64_t sign = word ? (uint64_t{1} << 31) : (uint64_t{1} << 63);
    a &= mask; b &= mask;
    if (b == 0) return 0;
    const bool negativeA = isSigned && (a & sign);
    const bool negativeB = isSigned && (b & sign);
    const uint64_t magnitudeA = negativeA ? (0 - a) & mask : a;
    const uint64_t magnitudeB = negativeB ? (0 - b) & mask : b;
    uint64_t result = remainder ? magnitudeA % magnitudeB : magnitudeA / magnitudeB;
    if (remainder ? negativeA : (negativeA != negativeB)) result = (0 - result) & mask;
    return word ? signExtend32(static_cast<uint32_t>(result)) : result;
}

int64_t signExtend12(uint32_t value) {
    const uint16_t immediate = static_cast<uint16_t>(value & 0xfffu);
    return (immediate & 0x800u) != 0
        ? static_cast<int64_t>(immediate) - 4096
        : static_cast<int64_t>(immediate);
}

bool isStore(InstructionId id) {
    return id == InstructionId::StB || id == InstructionId::StH ||
           id == InstructionId::StW || id == InstructionId::StD;
}

size_t memoryWidth(InstructionId id) {
    switch (id) {
    case InstructionId::LdB:
    case InstructionId::LdBU:
    case InstructionId::StB: return 1;
    case InstructionId::LdH:
    case InstructionId::LdHU:
    case InstructionId::StH: return 2;
    case InstructionId::LdW:
    case InstructionId::LdWU:
    case InstructionId::StW: return 4;
    case InstructionId::LdD:
    case InstructionId::StD: return 8;
    default: return 0;
    }
}

uint64_t signExtendLoad(uint64_t value, size_t width) {
    if (width == 8) return value;
    const unsigned bits = static_cast<unsigned>(width * 8);
    const uint64_t signBit = uint64_t{1} << (bits - 1);
    if ((value & signBit) == 0) return value;
    return value | (~uint64_t{0} << bits);
}

int64_t signExtendScaledOffset(uint32_t value, unsigned width) {
    const uint64_t mask = (uint64_t{1} << width) - 1;
    const uint64_t sign = uint64_t{1} << (width - 1);
    const uint64_t immediate = static_cast<uint64_t>(value) & mask;
    int64_t signedImmediate = static_cast<int64_t>(immediate);
    if ((immediate & sign) != 0) {
        signedImmediate -= static_cast<int64_t>(uint64_t{1} << width);
    }
    // Multiply after sign extension instead of shifting a negative value.
    return signedImmediate * static_cast<int64_t>(kInstructionSize);
}

bool signedLessThan(uint64_t lhs, uint64_t rhs) {
    constexpr uint64_t sign = uint64_t{1} << 63;
    return (lhs ^ sign) < (rhs ^ sign);
}

void write16le(uint8_t* out, uint16_t value) {
    out[0] = static_cast<uint8_t>(value);
    out[1] = static_cast<uint8_t>(value >> 8);
}

uint16_t read16le(const uint8_t* in) {
    return static_cast<uint16_t>(in[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(in[1]) << 8);
}

void write64le(uint8_t* out, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) {
        out[i] = static_cast<uint8_t>(value >> (i * 8));
    }
}

uint64_t read64le(const uint8_t* in) {
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) {
        value |= static_cast<uint64_t>(in[i]) << (i * 8);
    }
    return value;
}

std::string formatInstruction(const DecodedInstruction& instruction) {
    std::ostringstream out;
    out << instructionName(instruction.id);
    if (const auto* operation = integerOperation(instruction.id)) {
        out << " r" << static_cast<unsigned>(instruction.rd);
        if (operation->format != OperandFormat::I20) {
            out << ", r" << static_cast<unsigned>(instruction.rj);
        }
        if (operation->format == OperandFormat::RR) {
            return out.str();
        } else if (operation->format == OperandFormat::FieldW || operation->format == OperandFormat::FieldD) {
            out << ", " << static_cast<unsigned>(instruction.msb)
                << ", " << static_cast<unsigned>(instruction.lsb);
        } else if (operation->format == OperandFormat::RRR) {
            out << ", r" << static_cast<unsigned>(instruction.rk);
        } else if (operation->format == OperandFormat::BytepickW ||
                   operation->format == OperandFormat::BytepickD) {
            out << ", r" << static_cast<unsigned>(instruction.rk)
                << ", " << instruction.immediate;
        } else {
            out << ", " << instruction.immediate;
        }
        return out.str();
    }
    switch (instruction.id) {
    case InstructionId::B:
    case InstructionId::BL:
        out << " " << instruction.immediate;
        break;
    case InstructionId::BEQZ:
    case InstructionId::BNEZ:
        out << " r" << static_cast<unsigned>(instruction.rj) << ", " << instruction.immediate;
        break;
    case InstructionId::JIRL:
        out << " r" << static_cast<unsigned>(instruction.rd)
            << ", r" << static_cast<unsigned>(instruction.rj) << ", " << instruction.immediate;
        break;
    case InstructionId::BEQ:
    case InstructionId::BNE:
    case InstructionId::BLT:
    case InstructionId::BGE:
    case InstructionId::BLTU:
    case InstructionId::BGEU:
        out << " r" << static_cast<unsigned>(instruction.rj)
            << ", r" << static_cast<unsigned>(instruction.rd) << ", " << instruction.immediate;
        break;
    case InstructionId::LdB:
    case InstructionId::LdBU:
    case InstructionId::LdH:
    case InstructionId::LdHU:
    case InstructionId::LdW:
    case InstructionId::LdWU:
    case InstructionId::LdD:
    case InstructionId::StB:
    case InstructionId::StH:
    case InstructionId::StW:
    case InstructionId::StD:
        out << " r" << static_cast<unsigned>(instruction.rd)
            << ", r" << static_cast<unsigned>(instruction.rj)
            << ", " << instruction.immediate;
        break;
    default:
        out << " r" << static_cast<unsigned>(instruction.rd)
            << ", r" << static_cast<unsigned>(instruction.rj) << ", ";
        if (instruction.id == InstructionId::AddiW || instruction.id == InstructionId::AddiD) {
            out << instruction.immediate;
        } else {
            out << "r" << static_cast<unsigned>(instruction.rk);
        }
        break;
    }
    return out.str();
}

} // namespace

InstructionFetchResult fetchInstruction(const ia64::IMemory& memory, uint64_t pc) {
    InstructionFetchResult result;
    result.pc = pc;
    auto fail = [&result](FaultKind kind, const std::string& message) {
        ExecutionFault fault;
        fault.kind = kind;
        fault.pc = result.pc;
        fault.message = message;
        result.fault = std::move(fault);
        return result;
    };

    if ((pc & (kInstructionSize - 1)) != 0) {
        return fail(FaultKind::MisalignedInstructionAddress,
                    "LA64 instruction address is not four-byte aligned");
    }

    const uint64_t memorySize = static_cast<uint64_t>(memory.GetTotalSize());
    if (pc > memorySize || memorySize - pc < kInstructionSize) {
        return fail(FaultKind::InstructionFetchOutOfBounds,
                    "LA64 instruction bytes are outside guest memory");
    }

    std::array<uint8_t, kInstructionSize> bytes{};
    try {
        memory.Fetch(pc, bytes.data(), bytes.size());
    } catch (const ia64::PageFault& error) {
        const FaultKind kind = error.getType() == ia64::PageFaultType::PERMISSION_EXEC
            ? FaultKind::InstructionFetchExecutePermissionDenied
            : FaultKind::InstructionFetchAccessFailure;
        return fail(kind, std::string("LA64 instruction fetch failed: ") + error.what());
    } catch (const std::exception& error) {
        return fail(FaultKind::InstructionFetchAccessFailure,
                    std::string("LA64 instruction fetch failed: ") + error.what());
    } catch (...) {
        return fail(FaultKind::InstructionFetchAccessFailure,
                    "LA64 instruction fetch failed with an unknown memory error");
    }

    result.rawWord = static_cast<uint32_t>(bytes[0]) |
                     (static_cast<uint32_t>(bytes[1]) << 8) |
                     (static_cast<uint32_t>(bytes[2]) << 16) |
                     (static_cast<uint32_t>(bytes[3]) << 24);
    result.success = true;
    return result;
}

uint64_t pcRelativeAddress(InstructionId id, uint64_t pc, int64_t signedImmediate20) {
    unsigned scale;
    switch (id) {
    case InstructionId::Pcaddi: scale = 2; break;
    case InstructionId::Pcaddu12i:
    case InstructionId::Pcalau12i: scale = 12; break;
    case InstructionId::Pcaddu18i: scale = 18; break;
    default: throw std::invalid_argument("Not an LA64 PC-relative operation");
    }
    const uint64_t address = pc + (static_cast<uint64_t>(signedImmediate20) << scale);
    return id == InstructionId::Pcalau12i ? address & ~uint64_t{0xfff} : address;
}

DecodeResult decodeInstruction(uint32_t rawWord) {
    DecodedInstruction instruction;
    instruction.rawWord = rawWord;
    instruction.rd = static_cast<uint8_t>(rawWord & 0x1fu);
    instruction.rj = static_cast<uint8_t>((rawWord >> 5) & 0x1fu);
    instruction.rk = static_cast<uint8_t>((rawWord >> 10) & 0x1fu);
    instruction.length = static_cast<uint8_t>(kInstructionSize);

    for (const auto& operation : kIntegerOperations) {
        if ((rawWord & operation.mask) != operation.value) continue;
        instruction.id = operation.id;
        switch (operation.format) {
        case OperandFormat::RRR:
            break;
        case OperandFormat::RR:
            instruction.rk = 0;
            break;
        case OperandFormat::FieldW:
        case OperandFormat::FieldD: {
            const uint32_t mask = operation.format == OperandFormat::FieldW ? 31u : 63u;
            instruction.msb = static_cast<uint8_t>((rawWord >> 16) & mask);
            instruction.lsb = static_cast<uint8_t>((rawWord >> 10) & mask);
            instruction.rk = 0;
            // The manual defines inclusive fields. QEMU rejects reversed bounds.
            if (instruction.lsb > instruction.msb) {
                instruction.id = InstructionId::Invalid;
                return {instruction, DecodeClass::InvalidOrUnclassified};
            }
            break;
        }
        case OperandFormat::BytepickW:
            instruction.immediate = (rawWord >> 15) & 3u;
            break;
        case OperandFormat::BytepickD:
            instruction.immediate = (rawWord >> 15) & 7u;
            break;
        case OperandFormat::U12:
            instruction.immediate = (rawWord >> 10) & 0xfffu;
            instruction.rk = 0;
            break;
        case OperandFormat::Shift5:
        case OperandFormat::Shift6:
            instruction.immediate = (rawWord >> 10) &
                (operation.format == OperandFormat::Shift5 ? 0x1fu : 0x3fu);
            instruction.rk = 0;
            break;
        case OperandFormat::I12:
            instruction.immediate = signExtend12(rawWord >> 10);
            instruction.rk = 0;
            break;
        case OperandFormat::I16: {
            const uint32_t immediate = (rawWord >> 10) & 0xffffu;
            instruction.immediate = static_cast<int64_t>(immediate) -
                ((immediate & 0x8000u) ? 0x10000 : 0);
            instruction.rk = 0;
            break;
        }
        case OperandFormat::Shift2:
            instruction.immediate = ((rawWord >> 15) & 3u) + 1;
            break;
        case OperandFormat::I20: {
            const uint32_t immediate = (rawWord >> 5) & 0xfffffu;
            instruction.immediate = static_cast<int64_t>(immediate) -
                ((immediate & 0x80000u) ? 0x100000 : 0);
            instruction.rj = 0;
            instruction.rk = 0;
            break;
        }
        }
        instruction.classification = DecodeClass::Supported;
        return {instruction, instruction.classification};
    }

    const uint32_t registerOpcode = rawWord & kRegisterRegisterMask;
    switch (registerOpcode) {
    case 0x00100000u: instruction.id = InstructionId::AddW; break;
    case 0x00108000u: instruction.id = InstructionId::AddD; break;
    case 0x00110000u: instruction.id = InstructionId::SubW; break;
    case 0x00118000u: instruction.id = InstructionId::SubD; break;
    default: break;
    }
    if (instruction.id != InstructionId::Invalid) {
        instruction.classification = DecodeClass::Supported;
        return {instruction, instruction.classification};
    }

    const uint32_t immediateOpcode = rawWord & kImmediateMask;
    switch (immediateOpcode) {
    case 0x02800000u: instruction.id = InstructionId::AddiW; break;
    case 0x02c00000u: instruction.id = InstructionId::AddiD; break;
    case 0x28000000u: instruction.id = InstructionId::LdB; break;
    case 0x28400000u: instruction.id = InstructionId::LdH; break;
    case 0x28800000u: instruction.id = InstructionId::LdW; break;
    case 0x28c00000u: instruction.id = InstructionId::LdD; break;
    case 0x29000000u: instruction.id = InstructionId::StB; break;
    case 0x29400000u: instruction.id = InstructionId::StH; break;
    case 0x29800000u: instruction.id = InstructionId::StW; break;
    case 0x29c00000u: instruction.id = InstructionId::StD; break;
    case 0x2a000000u: instruction.id = InstructionId::LdBU; break;
    case 0x2a400000u: instruction.id = InstructionId::LdHU; break;
    case 0x2a800000u: instruction.id = InstructionId::LdWU; break;
    default: break;
    }
    if (instruction.id != InstructionId::Invalid) {
        instruction.immediate = signExtend12(rawWord >> 10);
        instruction.rk = 0;
        instruction.classification = DecodeClass::Supported;
        return {instruction, instruction.classification};
    }

    const uint32_t branchOpcode = rawWord & 0xfc000000u;
    switch (branchOpcode) {
    case 0x4c000000u: instruction.id = InstructionId::JIRL; break;
    case 0x50000000u: instruction.id = InstructionId::B; break;
    case 0x54000000u: instruction.id = InstructionId::BL; break;
    case 0x58000000u: instruction.id = InstructionId::BEQ; break;
    case 0x5c000000u: instruction.id = InstructionId::BNE; break;
    case 0x60000000u: instruction.id = InstructionId::BLT; break;
    case 0x64000000u: instruction.id = InstructionId::BGE; break;
    case 0x68000000u: instruction.id = InstructionId::BLTU; break;
    case 0x6c000000u: instruction.id = InstructionId::BGEU; break;
    case 0x40000000u: instruction.id = InstructionId::BEQZ; break;
    case 0x44000000u: instruction.id = InstructionId::BNEZ; break;
    default: break;
    }
    if (instruction.id != InstructionId::Invalid) {
        if (instruction.id == InstructionId::B || instruction.id == InstructionId::BL) {
            const uint32_t offs26 = ((rawWord & 0x3ffu) << 16) | ((rawWord >> 10) & 0xffffu);
            instruction.immediate = signExtendScaledOffset(offs26, 26);
            instruction.rd = 0;
            instruction.rj = 0;
            instruction.rk = 0;
        } else if (instruction.id == InstructionId::BEQZ ||
                   instruction.id == InstructionId::BNEZ) {
            const uint32_t offs21 = ((rawWord & 0x1fu) << 16) | ((rawWord >> 10) & 0xffffu);
            instruction.immediate = signExtendScaledOffset(offs21, 21);
            instruction.rd = 0;
            instruction.rk = 0;
        } else {
            instruction.immediate = signExtendScaledOffset(rawWord >> 10, 16);
            instruction.rk = 0;
        }
        instruction.classification = DecodeClass::Supported;
        return {instruction, instruction.classification};
    }

    if (matchesAny(rawWord, kKnownRegisterOperations) ||
        matchesAny(rawWord, kKnownImmediateOperations)) {
        instruction.classification = DecodeClass::RecognizedUnsupported;
    }
    return {instruction, instruction.classification};
}

std::string instructionName(InstructionId id) {
    if (const auto* operation = integerOperation(id)) return operation->name;
    switch (id) {
    case InstructionId::AddW: return "add.w";
    case InstructionId::AddD: return "add.d";
    case InstructionId::AddiW: return "addi.w";
    case InstructionId::AddiD: return "addi.d";
    case InstructionId::SubW: return "sub.w";
    case InstructionId::SubD: return "sub.d";
    case InstructionId::B: return "b";
    case InstructionId::BL: return "bl";
    case InstructionId::JIRL: return "jirl";
    case InstructionId::BEQ: return "beq";
    case InstructionId::BNE: return "bne";
    case InstructionId::BLT: return "blt";
    case InstructionId::BGE: return "bge";
    case InstructionId::BLTU: return "bltu";
    case InstructionId::BGEU: return "bgeu";
    case InstructionId::BEQZ: return "beqz";
    case InstructionId::BNEZ: return "bnez";
    case InstructionId::LdB: return "ld.b";
    case InstructionId::LdBU: return "ld.bu";
    case InstructionId::LdH: return "ld.h";
    case InstructionId::LdHU: return "ld.hu";
    case InstructionId::LdW: return "ld.w";
    case InstructionId::LdWU: return "ld.wu";
    case InstructionId::LdD: return "ld.d";
    case InstructionId::StB: return "st.b";
    case InstructionId::StH: return "st.h";
    case InstructionId::StW: return "st.w";
    case InstructionId::StD: return "st.d";
    default: return "invalid";
    }
}

CPUState::CPUState() {
    reset();
}

uint64_t CPUState::readGR(size_t index) const {
    if (index >= kGeneralRegisterCount) {
        throw std::out_of_range("LA64 general register index must be in [0, 31]");
    }
    return index == 0 ? 0 : gpr_[index];
}

void CPUState::writeGR(size_t index, uint64_t value) {
    if (index >= kGeneralRegisterCount) {
        throw std::out_of_range("LA64 general register index must be in [0, 31]");
    }
    if (index != 0) {
        gpr_[index] = value;
    }
}

std::unique_ptr<ia64::ISAState> CPUState::clone() const {
    return std::make_unique<CPUState>(*this);
}

std::vector<uint8_t> CPUState::serializeVersioned() const {
    std::vector<uint8_t> bytes(kSerializedStateSize, 0);
    bytes[0] = 'L';
    bytes[1] = 'A';
    bytes[2] = '6';
    bytes[3] = '4';
    write16le(bytes.data() + 4, kStateVersion);
    write16le(bytes.data() + 6, kStatePayloadSize);
    write64le(bytes.data() + 8, pc_);
    bytes[16] = static_cast<uint8_t>(status_);
    write64le(bytes.data() + 17, retiredInstructions_);
    for (size_t index = 1; index < kGeneralRegisterCount; ++index) {
        write64le(bytes.data() + 25 + (index - 1) * 8, gpr_[index]);
    }
    return bytes;
}

bool CPUState::deserializeVersioned(const std::vector<uint8_t>& bytes) {
    if (bytes.size() != kSerializedStateSize || bytes[0] != 'L' || bytes[1] != 'A' ||
        bytes[2] != '6' || bytes[3] != '4' || read16le(bytes.data() + 4) != kStateVersion ||
        read16le(bytes.data() + 6) != kStatePayloadSize ||
        bytes[16] > static_cast<uint8_t>(ExecutionStatus::Faulted)) {
        return false;
    }

    CPUState restored;
    restored.pc_ = read64le(bytes.data() + 8);
    restored.status_ = static_cast<ExecutionStatus>(bytes[16]);
    restored.retiredInstructions_ = read64le(bytes.data() + 17);
    for (size_t index = 1; index < kGeneralRegisterCount; ++index) {
        restored.gpr_[index] = read64le(bytes.data() + 25 + (index - 1) * 8);
    }
    *this = restored;
    return true;
}

void CPUState::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) {
        throw std::invalid_argument("LA64 serialization buffer cannot be null");
    }
    const std::vector<uint8_t> bytes = serializeVersioned();
    std::memcpy(buffer, bytes.data(), bytes.size());
}

void CPUState::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) {
        throw std::invalid_argument("LA64 deserialization buffer cannot be null");
    }
    std::vector<uint8_t> bytes(buffer, buffer + kSerializedStateSize);
    if (!deserializeVersioned(bytes)) {
        throw std::invalid_argument("Malformed or unsupported LA64 state serialization");
    }
}

std::string CPUState::toString() const {
    std::ostringstream out;
    out << "LA64 state PC=0x" << std::hex << pc_ << " status="
        << static_cast<unsigned>(status_) << std::dec
        << " retired=" << retiredInstructions_;
    for (size_t index = 0; index < kGeneralRegisterCount; ++index) {
        if (readGR(index) != 0) {
            out << "\nr" << index << "=0x" << std::hex << readGR(index) << std::dec;
        }
    }
    return out.str();
}

void CPUState::reset() {
    gpr_.fill(0);
    pc_ = 0;
    status_ = ExecutionStatus::Ready;
    retiredInstructions_ = 0;
}

ISAPlugin::ISAPlugin() = default;

std::string ISAPlugin::getName() const {
    return "LA64";
}

std::string ISAPlugin::getVersion() const {
    return "LoongArch V1.1 application-level LA64 integer, control, and memory subset";
}

void ISAPlugin::reset() {
    state_.reset();
    lastFault_.reset();
    currentInstruction_ = DecodedInstruction{};
    currentInstructionValid_ = false;
}

ia64::ISADecodeResult ISAPlugin::decode(ia64::IMemory& memory) {
    ia64::ISADecodeResult result;
    result.instructionAddress = state_.getPC();
    result.instructionLength = kInstructionSize;
    currentInstructionValid_ = false;
    currentInstruction_ = DecodedInstruction{};

    const InstructionFetchResult fetched = fetchInstruction(memory, state_.getPC());
    if (!fetched.success) {
        faultResult(*fetched.fault);
        result.instructionLength = 0;
        result.disassembly = fetched.fault->message;
        return result;
    }

    const DecodeResult decoded = decodeInstruction(fetched.rawWord);
    currentInstruction_ = decoded.instruction;
    if (decoded.classification != DecodeClass::Supported) {
        ExecutionFault fault;
        fault.kind = decoded.classification == DecodeClass::RecognizedUnsupported
            ? FaultKind::UnsupportedInstruction
            : FaultKind::InvalidInstructionEncoding;
        fault.pc = state_.getPC();
        fault.hasRawInstruction = true;
        fault.rawInstruction = fetched.rawWord;
        fault.message = decoded.classification == DecodeClass::RecognizedUnsupported
            ? "LA64 instruction is recognized but not implemented"
            : "LA64 instruction encoding is invalid or unclassified";
        faultResult(std::move(fault), decoded.instruction);
        result.disassembly = instructionName(decoded.instruction.id);
        return result;
    }

    lastFault_.reset();
    currentInstructionValid_ = true;
    result.valid = true;
    result.disassembly = formatInstruction(currentInstruction_);
    result.internalData = &currentInstruction_;
    return result;
}

size_t ISAPlugin::getInstructionLength(ia64::IMemory& memory, uint64_t address) {
    return fetchInstruction(memory, address).success ? kInstructionSize : 0;
}

ia64::ISAExecutionResult ISAPlugin::execute(
    ia64::IMemory& memory, const ia64::ISADecodeResult& decodeResult) {
    if (!decodeResult.valid || !currentInstructionValid_ ||
        decodeResult.internalData != &currentInstruction_ ||
        decodeResult.instructionAddress != state_.getPC()) {
        ExecutionFault fault;
        fault.kind = FaultKind::StaleDecodeResult;
        fault.pc = state_.getPC();
        fault.message = "LA64 execution received an invalid or stale decode result";
        faultResult(std::move(fault));
        return ia64::ISAExecutionResult::EXCEPTION;
    }

    const uint64_t instructionPC = state_.getPC();
    const uint64_t sequentialPC = instructionPC + kInstructionSize;
    const uint64_t lhs = state_.readGR(currentInstruction_.rj);
    const uint64_t rhs = currentInstruction_.id == InstructionId::AddiW ||
                         currentInstruction_.id == InstructionId::AddiD
        ? static_cast<uint64_t>(currentInstruction_.immediate)
        : state_.readGR(currentInstruction_.rk);
    uint64_t value = 0;
    uint64_t nextPC = sequentialPC;
    bool writeResult = false;
    bool writeLink = false;
    size_t linkRegister = 0;

    auto failDataAccess = [&](bool isWrite, size_t width, uint64_t address,
                              FaultKind kind, const std::string& message) {
        ExecutionFault fault;
        fault.kind = kind;
        fault.pc = instructionPC;
        fault.hasRawInstruction = true;
        fault.rawInstruction = currentInstruction_.rawWord;
        fault.message = message;
        fault.hasEffectiveAddress = true;
        fault.effectiveAddress = address;
        fault.accessWidth = static_cast<uint8_t>(width);
        fault.isWrite = isWrite;
        faultResult(std::move(fault), currentInstruction_);
    };

    enum class Shift { Left, Right, Arithmetic, Rotate };
    auto shift = [&](unsigned width, bool immediate, Shift operation) -> uint64_t {
        const unsigned count = static_cast<unsigned>(immediate
            ? static_cast<uint64_t>(currentInstruction_.immediate) : rhs) & (width - 1);
        if (width == 32) {
            const uint32_t word = static_cast<uint32_t>(lhs);
            uint32_t result = 0;
            switch (operation) {
            case Shift::Left: result = word << count; break;
            case Shift::Right: result = word >> count; break;
            case Shift::Arithmetic: result = static_cast<uint32_t>(arithmeticRight(word, count, 32)); break;
            case Shift::Rotate: result = std::rotr(word, static_cast<int>(count)); break;
            }
            return signExtend32(result);
        }
        switch (operation) {
        case Shift::Left: return lhs << count;
        case Shift::Right: return lhs >> count;
        case Shift::Arithmetic: return arithmeticRight(lhs, count, 64);
        case Shift::Rotate: return std::rotr(lhs, static_cast<int>(count));
        }
        return 0;
    };

    switch (currentInstruction_.id) {
    case InstructionId::ExtWB:
        value = signExtendLoad(lhs & 0xffu, 1);
        writeResult = true;
        break;
    case InstructionId::ExtWH:
        value = signExtendLoad(lhs & 0xffffu, 2);
        writeResult = true;
        break;
    case InstructionId::BytepickW: {
        const unsigned selector = static_cast<unsigned>(currentInstruction_.immediate);
        const unsigned byteShift = 8u * selector;
        const uint32_t second = static_cast<uint32_t>(state_.readGR(currentInstruction_.rk));
        const uint64_t first = static_cast<uint32_t>(lhs);
        const uint32_t picked = selector == 0 ? second
            : (second << byteShift) | static_cast<uint32_t>(first >> (32u - byteShift));
        value = signExtend32(picked);
        writeResult = true;
        break;
    }
    case InstructionId::BytepickD: {
        const unsigned selector = static_cast<unsigned>(currentInstruction_.immediate);
        const uint64_t high = state_.readGR(currentInstruction_.rk);
        value = selector == 0 ? high
            : (high << (8u * selector)) | (lhs >> (64u - 8u * selector));
        writeResult = true;
        break;
    }
    case InstructionId::CloW: value = std::countl_one(static_cast<uint32_t>(lhs)); writeResult = true; break;
    case InstructionId::ClzW: value = std::countl_zero(static_cast<uint32_t>(lhs)); writeResult = true; break;
    case InstructionId::CtoW: value = std::countr_one(static_cast<uint32_t>(lhs)); writeResult = true; break;
    case InstructionId::CtzW: value = std::countr_zero(static_cast<uint32_t>(lhs)); writeResult = true; break;
    case InstructionId::CloD: value = std::countl_one(lhs); writeResult = true; break;
    case InstructionId::ClzD: value = std::countl_zero(lhs); writeResult = true; break;
    case InstructionId::CtoD: value = std::countr_one(lhs); writeResult = true; break;
    case InstructionId::CtzD: value = std::countr_zero(lhs); writeResult = true; break;
    case InstructionId::BstrinsW: case InstructionId::BstrinsD:
    case InstructionId::BstrpickW: case InstructionId::BstrpickD: {
        const auto id = currentInstruction_.id;
        const bool word = id == InstructionId::BstrinsW || id == InstructionId::BstrpickW;
        const bool insert = id == InstructionId::BstrinsW || id == InstructionId::BstrinsD;
        const unsigned low = currentInstruction_.lsb;
        const unsigned width = currentInstruction_.msb - low + 1;
        const uint64_t mask = width == 64 ? ~uint64_t{0} : (uint64_t{1} << width) - 1;
        if (insert) {
            // The destination is an input, including when it aliases rj.
            const uint64_t old = state_.readGR(currentInstruction_.rd);
            const uint64_t fieldMask = mask << low;
            value = (old & ~fieldMask) | ((lhs & mask) << low);
        } else {
            value = (lhs >> low) & mask;
        }
        if (word) value = signExtend32(static_cast<uint32_t>(value));
        writeResult = true;
        break;
    }
    case InstructionId::MulW:
        value = signExtend32(static_cast<uint32_t>(uint64_t{static_cast<uint32_t>(lhs)} * static_cast<uint32_t>(rhs)));
        writeResult = true; break;
    case InstructionId::MulhW: {
        const uint64_t a = signExtend32(static_cast<uint32_t>(lhs));
        const uint64_t b = signExtend32(static_cast<uint32_t>(rhs));
        value = signExtend32(static_cast<uint32_t>((a * b) >> 32));
        writeResult = true; break;
    }
    case InstructionId::MulhWU:
        value = signExtend32(static_cast<uint32_t>((uint64_t{static_cast<uint32_t>(lhs)} * static_cast<uint32_t>(rhs)) >> 32));
        writeResult = true; break;
    case InstructionId::MulD: value = lhs * rhs; writeResult = true; break;
    case InstructionId::MulhD: value = multiplyHighSigned(lhs, rhs); writeResult = true; break;
    case InstructionId::MulhDU: value = multiplyHighUnsigned(lhs, rhs); writeResult = true; break;
    case InstructionId::DivW: case InstructionId::ModW:
    case InstructionId::DivWU: case InstructionId::ModWU:
    case InstructionId::DivD: case InstructionId::ModD:
    case InstructionId::DivDU: case InstructionId::ModDU: {
        const auto id = currentInstruction_.id;
        const bool word = id == InstructionId::DivW || id == InstructionId::ModW ||
                          id == InstructionId::DivWU || id == InstructionId::ModWU;
        const bool signedOp = id == InstructionId::DivW || id == InstructionId::ModW ||
                              id == InstructionId::DivD || id == InstructionId::ModD;
        const bool rem = id == InstructionId::ModW || id == InstructionId::ModWU ||
                         id == InstructionId::ModD || id == InstructionId::ModDU;
        value = divideOrRemainder(lhs, rhs, word, signedOp, rem);
        writeResult = true; break;
    }
    case InstructionId::Slt: value = signedLessThan(lhs, rhs); writeResult = true; break;
    case InstructionId::Sltu: value = lhs < rhs; writeResult = true; break;
    case InstructionId::Slti:
        value = signedLessThan(lhs, static_cast<uint64_t>(currentInstruction_.immediate));
        writeResult = true; break;
    case InstructionId::Sltui:
        value = lhs < static_cast<uint64_t>(currentInstruction_.immediate);
        writeResult = true; break;
    case InstructionId::Addu16iD:
        value = lhs + (static_cast<uint64_t>(currentInstruction_.immediate) << 16);
        writeResult = true; break;
    case InstructionId::AlslW:
    case InstructionId::AlslWU: {
        const unsigned count = static_cast<unsigned>(currentInstruction_.immediate);
        const uint32_t word = (static_cast<uint32_t>(lhs) << count) + static_cast<uint32_t>(rhs);
        value = currentInstruction_.id == InstructionId::AlslW ? signExtend32(word) : word;
        writeResult = true; break;
    }
    case InstructionId::AlslD:
        value = (lhs << static_cast<unsigned>(currentInstruction_.immediate)) + rhs;
        writeResult = true; break;
    case InstructionId::MaskEqz:
        value = rhs == 0 ? 0 : lhs; writeResult = true; break;
    case InstructionId::MaskNez:
        value = rhs != 0 ? 0 : lhs; writeResult = true; break;
    case InstructionId::And: value = lhs & rhs; writeResult = true; break;
    case InstructionId::Or: value = lhs | rhs; writeResult = true; break;
    case InstructionId::Xor: value = lhs ^ rhs; writeResult = true; break;
    case InstructionId::Nor: value = ~(lhs | rhs); writeResult = true; break;
    case InstructionId::AndN: value = lhs & ~rhs; writeResult = true; break;
    case InstructionId::OrN: value = lhs | ~rhs; writeResult = true; break;
    case InstructionId::Andi:
        value = lhs & static_cast<uint64_t>(currentInstruction_.immediate); writeResult = true; break;
    case InstructionId::Ori:
        value = lhs | static_cast<uint64_t>(currentInstruction_.immediate); writeResult = true; break;
    case InstructionId::Xori:
        value = lhs ^ static_cast<uint64_t>(currentInstruction_.immediate); writeResult = true; break;
    case InstructionId::SllW: value = shift(32, false, Shift::Left); writeResult = true; break;
    case InstructionId::SrlW: value = shift(32, false, Shift::Right); writeResult = true; break;
    case InstructionId::SraW: value = shift(32, false, Shift::Arithmetic); writeResult = true; break;
    case InstructionId::SllD: value = shift(64, false, Shift::Left); writeResult = true; break;
    case InstructionId::SrlD: value = shift(64, false, Shift::Right); writeResult = true; break;
    case InstructionId::SraD: value = shift(64, false, Shift::Arithmetic); writeResult = true; break;
    case InstructionId::SlliW: value = shift(32, true, Shift::Left); writeResult = true; break;
    case InstructionId::SrliW: value = shift(32, true, Shift::Right); writeResult = true; break;
    case InstructionId::SraiW: value = shift(32, true, Shift::Arithmetic); writeResult = true; break;
    case InstructionId::SlliD: value = shift(64, true, Shift::Left); writeResult = true; break;
    case InstructionId::SrliD: value = shift(64, true, Shift::Right); writeResult = true; break;
    case InstructionId::SraiD: value = shift(64, true, Shift::Arithmetic); writeResult = true; break;
    case InstructionId::RotrW: value = shift(32, false, Shift::Rotate); writeResult = true; break;
    case InstructionId::RotrD: value = shift(64, false, Shift::Rotate); writeResult = true; break;
    case InstructionId::RotriW: value = shift(32, true, Shift::Rotate); writeResult = true; break;
    case InstructionId::RotriD: value = shift(64, true, Shift::Rotate); writeResult = true; break;
    case InstructionId::Lu12iW:
        value = signExtend32(static_cast<uint32_t>(currentInstruction_.immediate) << 12);
        writeResult = true;
        break;
    case InstructionId::Lu32iD:
        value = (static_cast<uint64_t>(currentInstruction_.immediate) << 32) |
                static_cast<uint32_t>(state_.readGR(currentInstruction_.rd));
        writeResult = true;
        break;
    case InstructionId::Lu52iD:
        value = (static_cast<uint64_t>(currentInstruction_.immediate) << 52) |
                (lhs & 0x000fffffffffffffULL);
        writeResult = true;
        break;
    case InstructionId::Pcaddi:
    case InstructionId::Pcaddu12i:
    case InstructionId::Pcaddu18i:
    case InstructionId::Pcalau12i: {
        value = pcRelativeAddress(currentInstruction_.id, instructionPC, currentInstruction_.immediate);
        writeResult = true;
        break;
    }
    case InstructionId::AddW:
        value = signExtend32(static_cast<uint32_t>(lhs) + static_cast<uint32_t>(rhs));
        writeResult = true;
        break;
    case InstructionId::AddD:
    case InstructionId::AddiD:
        value = lhs + rhs;
        writeResult = true;
        break;
    case InstructionId::AddiW:
        value = signExtend32(static_cast<uint32_t>(lhs) + static_cast<uint32_t>(rhs));
        writeResult = true;
        break;
    case InstructionId::SubW:
        value = signExtend32(static_cast<uint32_t>(lhs) - static_cast<uint32_t>(rhs));
        writeResult = true;
        break;
    case InstructionId::SubD:
        value = lhs - rhs;
        writeResult = true;
        break;
    case InstructionId::B:
        nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BL:
        linkRegister = 1;
        writeLink = true;
        nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::JIRL: {
        // Capture the source before writing rd: rd and rj may alias.
        const uint64_t targetBase = state_.readGR(currentInstruction_.rj);
        linkRegister = currentInstruction_.rd;
        writeLink = true;
        nextPC = targetBase + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    }
    case InstructionId::BEQ:
        if (lhs == state_.readGR(currentInstruction_.rd))
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BNE:
        if (lhs != state_.readGR(currentInstruction_.rd))
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BLT:
        if (signedLessThan(lhs, state_.readGR(currentInstruction_.rd)))
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BGE:
        if (!signedLessThan(lhs, state_.readGR(currentInstruction_.rd)))
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BLTU:
        if (lhs < state_.readGR(currentInstruction_.rd))
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BGEU:
        if (lhs >= state_.readGR(currentInstruction_.rd))
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BEQZ:
        if (lhs == 0)
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::BNEZ:
        if (lhs != 0)
            nextPC = instructionPC + static_cast<uint64_t>(currentInstruction_.immediate);
        break;
    case InstructionId::LdB:
    case InstructionId::LdBU:
    case InstructionId::LdH:
    case InstructionId::LdHU:
    case InstructionId::LdW:
    case InstructionId::LdWU:
    case InstructionId::LdD:
    case InstructionId::StB:
    case InstructionId::StH:
    case InstructionId::StW:
    case InstructionId::StD: {
        const size_t width = memoryWidth(currentInstruction_.id);
        const bool store = isStore(currentInstruction_.id);
        // Unsigned arithmetic gives the architectural modulo-2^64 effective
        // address without host signed-overflow undefined behavior.
        const uint64_t effectiveAddress = lhs +
            static_cast<uint64_t>(currentInstruction_.immediate);
        if (width > 1 && (effectiveAddress & static_cast<uint64_t>(width - 1)) != 0) {
            failDataAccess(store, width, effectiveAddress, FaultKind::MisalignedDataAccess,
                           "LA64 scalar data access is misaligned in the naturally aligned profile");
            return ia64::ISAExecutionResult::EXCEPTION;
        }

        try {
            if (store) {
                // ST encodes its source register in rd. Read it before any
                // other architectural state can change, including rd == rj.
                memory.WriteScalarLE(effectiveAddress, width,
                                     state_.readGR(currentInstruction_.rd));
            } else {
                value = memory.ReadScalarLE(effectiveAddress, width);
                if (currentInstruction_.id == InstructionId::LdB ||
                    currentInstruction_.id == InstructionId::LdH ||
                    currentInstruction_.id == InstructionId::LdW) {
                    value = signExtendLoad(value, width);
                }
                writeResult = true;
            }
        } catch (const ia64::PageFault& error) {
            const FaultKind kind = store
                ? (error.getType() == ia64::PageFaultType::PERMISSION_WRITE
                    ? FaultKind::DataWritePermissionDenied
                    : FaultKind::DataWriteAccessFailure)
                : (error.getType() == ia64::PageFaultType::PERMISSION_READ
                    ? FaultKind::DataReadPermissionDenied
                    : FaultKind::DataReadAccessFailure);
            failDataAccess(store, width, effectiveAddress, kind,
                           std::string("LA64 scalar data access failed: ") + error.what());
            return ia64::ISAExecutionResult::EXCEPTION;
        } catch (const std::exception& error) {
            failDataAccess(store, width, effectiveAddress,
                           store ? FaultKind::DataWriteAccessFailure
                                 : FaultKind::DataReadAccessFailure,
                           std::string("LA64 scalar data access failed: ") + error.what());
            return ia64::ISAExecutionResult::EXCEPTION;
        } catch (...) {
            failDataAccess(store, width, effectiveAddress,
                           store ? FaultKind::DataWriteAccessFailure
                                 : FaultKind::DataReadAccessFailure,
                           "LA64 scalar data access failed with an unknown memory error");
            return ia64::ISAExecutionResult::EXCEPTION;
        }
        break;
    }
    default: {
        ExecutionFault fault;
        fault.kind = FaultKind::InvalidInstructionEncoding;
        fault.pc = state_.getPC();
        fault.hasRawInstruction = true;
        fault.rawInstruction = currentInstruction_.rawWord;
        fault.message = "LA64 execution handler does not implement the decoded operation";
        faultResult(std::move(fault), currentInstruction_);
        return ia64::ISAExecutionResult::EXCEPTION;
    }
    }

    if (writeResult) {
        state_.writeGR(currentInstruction_.rd, value);
    }
    if (writeLink) {
        state_.writeGR(linkRegister, sequentialPC);
    }
    state_.setPC(nextPC);
    state_.setStatus(ExecutionStatus::Running);
    state_.setRetiredInstructions(state_.retiredInstructions() + 1);
    currentInstructionValid_ = false;
    lastFault_.reset();
    return ia64::ISAExecutionResult::CONTINUE;
}

ia64::ISAExecutionResult ISAPlugin::step(ia64::IMemory& memory) {
    const StepResult result = stepDetailed(memory);
    return result.disposition == StepDisposition::Retired
        ? ia64::ISAExecutionResult::CONTINUE
        : ia64::ISAExecutionResult::EXCEPTION;
}

void ISAPlugin::setState(const ia64::ISAState& state) {
    const auto* la64 = dynamic_cast<const CPUState*>(&state);
    if (la64 == nullptr) {
        throw std::invalid_argument("Cannot load a non-LA64 state into the LA64 plugin");
    }
    state_ = *la64;
    lastFault_.reset();
    currentInstructionValid_ = false;
}

std::vector<uint8_t> ISAPlugin::serialize_state() const {
    return state_.serializeVersioned();
}

bool ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (!state_.deserializeVersioned(data)) {
        return false;
    }
    lastFault_.reset();
    currentInstructionValid_ = false;
    return true;
}

std::string ISAPlugin::dumpState() const {
    return state_.toString();
}

bool ISAPlugin::hasFeature(const std::string& feature) const {
    if (feature == "la64" || feature == "la64-arithmetic-subset" ||
        feature == "la64-scalar-memory") {
        return true;
    }
    return false;
}

std::string ISAPlugin::disassemble(ia64::IMemory& memory, uint64_t address) {
    const InstructionFetchResult fetched = fetchInstruction(memory, address);
    if (!fetched.success) {
        return "<fetch fault: " + fetched.fault->message + ">";
    }
    const DecodeResult decoded = decodeInstruction(fetched.rawWord);
    if (decoded.classification == DecodeClass::Supported) {
        return formatInstruction(decoded.instruction);
    }
    std::ostringstream out;
    out << (decoded.classification == DecodeClass::RecognizedUnsupported
                ? "<unsupported> " : "<unclassified> ")
        << "0x" << std::hex << std::setw(8) << std::setfill('0') << fetched.rawWord;
    return out.str();
}

bool ISAPlugin::readGeneralRegister(size_t index, uint64_t& value) const {
    if (index >= kGeneralRegisterCount) {
        return false;
    }
    value = state_.readGR(index);
    return true;
}

bool ISAPlugin::writeGeneralRegister(size_t index, uint64_t value) {
    if (index >= kGeneralRegisterCount) {
        return false;
    }
    state_.writeGR(index, value);
    return true;
}

StepResult ISAPlugin::stepDetailed(ia64::IMemory& memory) {
    if (state_.status() == ExecutionStatus::Faulted) {
        ExecutionFault fault = lastFault_.value_or(ExecutionFault{
            FaultKind::InvalidInstructionEncoding, state_.getPC(), false, 0,
            "LA64 execution is faulted; reset before stepping again"});
        return {StepDisposition::Fault, std::nullopt, std::move(fault)};
    }

    const ia64::ISADecodeResult decoded = decode(memory);
    if (!decoded.valid) {
        const bool hasRaw = lastFault_.has_value() && lastFault_->hasRawInstruction;
        return {StepDisposition::Fault,
                hasRaw ? std::optional<DecodedInstruction>(currentInstruction_) : std::nullopt,
                lastFault_};
    }
    const DecodedInstruction instruction = currentInstruction_;
    if (execute(memory, decoded) != ia64::ISAExecutionResult::CONTINUE) {
        return {StepDisposition::Fault, instruction, lastFault_};
    }
    return {StepDisposition::Retired, instruction, std::nullopt};
}

StepResult ISAPlugin::faultResult(ExecutionFault fault,
                                  std::optional<DecodedInstruction> instruction) {
    state_.setStatus(ExecutionStatus::Faulted);
    currentInstructionValid_ = false;
    lastFault_ = fault;
    return {StepDisposition::Fault, std::move(instruction), std::move(fault)};
}

} // namespace loongarch64
