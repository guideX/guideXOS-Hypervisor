#include "SPARC64ISAPlugin.h"

#include "IMemory.h"
#include "ISAPluginRegistry.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace ia64 {
namespace {

constexpr size_t kLegacySerializedSize = 1116;
constexpr size_t kVersion2SerializedSize = 1476;
constexpr size_t kSerializedSize = 1480;
constexpr uint32_t kLegacyStateVersion = 1;
constexpr uint32_t kStateVersion = 3;
constexpr uint16_t kIllegalInstructionTrap = 0x010;
constexpr uint16_t kPrivilegedOpcodeTrap = 0x011;
constexpr uint16_t kMemAddressNotAlignedTrap = 0x034;
constexpr uint16_t kPrivilegedActionTrap = 0x037;
constexpr uint64_t kUltraSparcIiRedStateVector = 0xFFFFFFFFF0000000ULL;
constexpr uint64_t kAddressMask32 = 0xffffffffULL;
constexpr uint64_t kUltraSparcIiVAHoleBegin = 0x0000080000000000ULL;
constexpr uint64_t kUltraSparcIiVAHoleEnd = 0xfffff7ffffffffffULL;
constexpr uint8_t kOpFormat2 = 0;
constexpr uint8_t kOpFormat3 = 2;
constexpr uint8_t kOpLoadStore = 3;
constexpr const char* kBranchNames[16] = {
    "bn", "be", "ble", "bl", "bleu", "bcs", "bneg", "bvs",
    "ba", "bne", "bg", "bge", "bgu", "bcc", "bpos", "bvc"
};
constexpr const char* kRegisterBranchNames[8] = {
    nullptr, "brz", "brlez", "brlz", nullptr, "brnz", "brgz", "brgez"
};
constexpr uint64_t kTStateWritableMask =
    (uint64_t{0xff} << 32) | (uint64_t{0xff} << 24) |
    (uint64_t{0xfff} << 8) | uint64_t{0x7};
constexpr uint64_t kIIiAddressMask = (uint64_t{1} << 44) - 1;

bool validPState(uint16_t pstate) {
    return (pstate & ~SPARC64ISAState::PStateImplementedMask) == 0 &&
           (pstate & SPARC64ISAState::PStateMM) != SPARC64ISAState::PStateMM &&
           !((pstate & SPARC64ISAState::PStateAG) != 0 &&
             (pstate & (SPARC64ISAState::PStateIG | SPARC64ISAState::PStateMG)) != 0) &&
           !((pstate & SPARC64ISAState::PStateIG) != 0 &&
             (pstate & SPARC64ISAState::PStateMG) != 0);
}

bool isIIiAddressInHole(uint64_t address) {
    return address >= kUltraSparcIiVAHoleBegin && address <= kUltraSparcIiVAHoleEnd;
}

uint64_t canonicalIIiAddress(uint64_t address) {
    const uint64_t low44 = address & kIIiAddressMask;
    return (low44 & (uint64_t{1} << 43)) != 0
        ? (low44 | ~kIIiAddressMask)
        : low44;
}

const char* privilegedRegisterName(uint8_t selector) {
    switch (selector) {
        case 0: return "%tpc";
        case 1: return "%tnpc";
        case 2: return "%tstate";
        case 3: return "%tt";
        case 4: return "%tick";
        case 5: return "%tba";
        case 6: return "%pstate";
        case 7: return "%tl";
        case 8: return "%pil";
        case 9: return "%cwp";
        case 10: return "%cansave";
        case 11: return "%canrestore";
        case 12: return "%cleanwin";
        case 13: return "%otherwin";
        case 14: return "%wstate";
        case 15: return "%fq";
        case 31: return "%ver";
        default: return nullptr;
    }
}

void writeU32BE(uint8_t* buffer, size_t& offset, uint32_t value) {
    buffer[offset++] = static_cast<uint8_t>(value >> 24);
    buffer[offset++] = static_cast<uint8_t>(value >> 16);
    buffer[offset++] = static_cast<uint8_t>(value >> 8);
    buffer[offset++] = static_cast<uint8_t>(value);
}

void writeU16BE(uint8_t* buffer, size_t& offset, uint16_t value) {
    buffer[offset++] = static_cast<uint8_t>(value >> 8);
    buffer[offset++] = static_cast<uint8_t>(value);
}

void writeU64BE(uint8_t* buffer, size_t& offset, uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buffer[offset++] = static_cast<uint8_t>(value >> shift);
    }
}

uint32_t readU32BE(const uint8_t* buffer, size_t& offset) {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value = (value << 8) | buffer[offset++];
    }
    return value;
}

uint16_t readU16BE(const uint8_t* buffer, size_t& offset) {
    const uint16_t high = buffer[offset++];
    const uint16_t low = buffer[offset++];
    return static_cast<uint16_t>((high << 8) | low);
}

uint64_t readU64BE(const uint8_t* buffer, size_t& offset) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | buffer[offset++];
    }
    return value;
}

std::string registerName(uint8_t reg) {
    if (reg < 8) return "%g" + std::to_string(reg);
    if (reg < 16) return "%o" + std::to_string(reg - 8);
    if (reg < 24) return "%l" + std::to_string(reg - 16);
    return "%i" + std::to_string(reg - 24);
}

bool isIntegerLoad(uint8_t op3) {
    switch (op3) {
        case 0x00: case 0x01: case 0x02: case 0x08:
        case 0x09: case 0x0a: case 0x0b:
            return true;
        default:
            return false;
    }
}

bool isIntegerStore(uint8_t op3) {
    return op3 == 0x04 || op3 == 0x05 || op3 == 0x06 || op3 == 0x0e;
}

bool isAlternateIntegerLoad(uint8_t op3) {
    return op3 == 0x10 || op3 == 0x11 || op3 == 0x12 ||
           op3 == 0x18 || op3 == 0x19 || op3 == 0x1a || op3 == 0x1b;
}

bool isAlternateIntegerStore(uint8_t op3) {
    return op3 == 0x14 || op3 == 0x15 || op3 == 0x16 || op3 == 0x1e;
}

bool isAtomicMemoryOp(uint8_t op3) {
    return op3 == 0x0d || op3 == 0x0f || op3 == 0x1d || op3 == 0x1f ||
           op3 == 0x3c || op3 == 0x3e;
}

bool isAlternateASIAtomic(uint8_t op3) {
    return op3 == 0x1d || op3 == 0x1f || op3 == 0x3c || op3 == 0x3e;
}

unsigned alternateIntegerMemoryWidth(uint8_t op3) {
    switch (op3) {
        case 0x11: case 0x19: case 0x15: return 1;
        case 0x12: case 0x1a: case 0x16: return 2;
        case 0x10: case 0x18: case 0x14: return 4;
        case 0x1b: case 0x1e: return 8;
        default: return 0;
    }
}

bool isSupportedPrimaryASI(uint8_t asi) {
    return asi == 0x80 || asi == 0x88;
}

bool isLittleEndianASI(uint8_t asi) {
    return asi == 0x88;
}

const char* alternateMemoryMnemonic(uint8_t op3) {
    switch (op3) {
        case 0x10: return "lduwa";
        case 0x11: return "lduba";
        case 0x12: return "lduha";
        case 0x13: return "ldda";
        case 0x14: return "stwa";
        case 0x15: return "stba";
        case 0x16: return "stha";
        case 0x17: return "stda";
        case 0x18: return "ldswa";
        case 0x19: return "ldsba";
        case 0x1a: return "ldsha";
        case 0x1b: return "ldxa";
        case 0x1e: return "stxa";
        default: return nullptr;
    }
}

const char* atomicMnemonic(uint8_t op3) {
    switch (op3) {
        case 0x0d: return "ldstub";
        case 0x0f: return "swap";
        case 0x1d: return "ldstuba";
        case 0x1f: return "swapa";
        case 0x3c: return "casa";
        case 0x3e: return "casxa";
        default: return nullptr;
    }
}

bool supportedASIPrivilege(uint8_t asi, uint16_t pstate) {
    return (asi & 0x80U) != 0 || (pstate & SPARC64ISAState::PStatePriv) != 0;
}

unsigned integerMemoryWidth(uint8_t op3) {
    switch (op3) {
        case 0x01: case 0x09: case 0x05: return 1;
        case 0x02: case 0x0a: case 0x06: return 2;
        case 0x00: case 0x08: case 0x04: return 4;
        case 0x0b: case 0x0e: return 8;
        default: return 0;
    }
}

uint64_t signExtendMemoryValue(uint64_t value, unsigned width) {
    const unsigned bits = width * 8;
    const uint64_t sign = uint64_t{1} << (bits - 1);
    const uint64_t mask = bits == 64 ? UINT64_MAX : ((uint64_t{1} << bits) - 1);
    value &= mask;
    return (value & sign) != 0 ? (value | ~mask) : value;
}

uint64_t decodeIntegerMemoryValue(const uint8_t* bytes, unsigned width, bool littleEndian) {
    uint64_t value = 0;
    if (littleEndian) {
        for (unsigned i = 0; i < width; ++i) {
            value |= static_cast<uint64_t>(bytes[i]) << (8 * i);
        }
    } else {
        for (unsigned i = 0; i < width; ++i) {
            value = (value << 8) | bytes[i];
        }
    }
    return value;
}

void encodeIntegerMemoryValue(uint64_t value, uint8_t* bytes, unsigned width,
                              bool littleEndian) {
    for (unsigned i = 0; i < width; ++i) {
        const unsigned shift = littleEndian ? 8 * i : 8 * (width - i - 1);
        bytes[i] = static_cast<uint8_t>(value >> shift);
    }
}

int64_t signExtend13Local(uint16_t value) {
    const uint16_t immediate = static_cast<uint16_t>(value & 0x1fffU);
    return (immediate & 0x1000U) != 0
        ? static_cast<int64_t>(immediate) - 0x2000
        : static_cast<int64_t>(immediate);
}

// Sign extension and scaling are performed in unsigned arithmetic so that
// negative displacements and address wraparound have defined host behavior.
uint64_t branchDisplacement(uint32_t word, unsigned bits) {
    const uint64_t sign = uint64_t{1} << (bits - 1);
    const uint64_t field = word & ((uint64_t{1} << bits) - 1);
    return ((field ^ sign) - sign) << 2;
}

uint64_t registerBranchDisplacement(uint32_t word) {
    const uint64_t field = ((word >> 20) & 3U) << 14 | (word & 0x3fffU);
    return ((field ^ uint64_t{0x8000}) - uint64_t{0x8000}) << 2;
}

bool registerCondition(unsigned condition, uint64_t value) {
    const bool negative = (value & (uint64_t{1} << 63)) != 0;
    switch (condition) {
        case 1: return value == 0;
        case 2: return negative || value == 0;
        case 3: return negative;
        case 5: return value != 0;
        case 6: return !negative && value != 0;
        case 7: return !negative;
        default: return false;
    }
}

uint8_t integerFlags(uint64_t a, uint64_t b, uint64_t result,
                     unsigned width, bool subtract, bool logical) {
    const uint64_t mask = width == 32 ? uint64_t{0xffffffff} : UINT64_MAX;
    const uint64_t sign = uint64_t{1} << (width - 1);
    a &= mask;
    b &= mask;
    result &= mask;
    const bool negative = (result & sign) != 0;
    const bool zero = result == 0;
    const bool overflow = !logical && (subtract
        ? ((a ^ b) & (a ^ result) & sign) != 0
        : (~(a ^ b) & (a ^ result) & sign) != 0);
    const bool carry = !logical && (subtract ? a < b : result < a);
    return static_cast<uint8_t>((negative << 3) | (zero << 2) |
                                (overflow << 1) | carry);
}

bool integerCondition(uint8_t condition, uint8_t flags) {
    const bool n = (flags & 8) != 0;
    const bool z = (flags & 4) != 0;
    const bool v = (flags & 2) != 0;
    const bool c = (flags & 1) != 0;
    bool base = false;
    switch (condition & 7) {
        case 0: base = false; break;
        case 1: base = z; break;
        case 2: base = z || (n != v); break;
        case 3: base = n != v; break;
        case 4: base = c || z; break;
        case 5: base = c; break;
        case 6: base = n; break;
        case 7: base = v; break;
    }
    return (condition & 8) ? !base : base;
}

std::string instructionText(const uint32_t word, uint8_t op, uint8_t op2, uint8_t op3,
                            uint8_t rd, uint8_t rs1, bool immediate, uint64_t address) {
    std::ostringstream text;
    if (op == 1) {
        text << "call 0x" << std::hex << address + branchDisplacement(word, 30);
        return text.str();
    }
    if (op == kOpFormat2 && (op2 == 1 || op2 == 2)) {
        const unsigned cond = (word >> 25) & 15;
        text << kBranchNames[cond];
        if (word & (1U << 29)) text << ",a";
        if (op2 == 1) {
            const unsigned cc = (word >> 20) & 3;
            text << ((word & (1U << 19)) ? ",pt " : ",pn ");
            text << (cc == 0 ? "%icc" : cc == 2 ? "%xcc" : "%reserved") << ", ";
        } else {
            text << ' ';
        }
        text << "0x" << std::hex << address + branchDisplacement(word, op2 == 1 ? 19 : 22);
        return text.str();
    }
    if (op == kOpFormat2 && op2 == 3) {
        const unsigned cond = (word >> 25) & 7U;
        if ((word & (1U << 28)) || !kRegisterBranchNames[cond]) {
            text << ".word 0x" << std::hex << std::setw(8) << std::setfill('0') << word;
            return text.str();
        }
        text << kRegisterBranchNames[cond];
        if (word & (1U << 29)) text << ",a";
        text << ((word & (1U << 19)) ? ",pt " : ",pn ");
        text << registerName(static_cast<uint8_t>((word >> 14) & 31U))
             << ", 0x" << std::hex << address + registerBranchDisplacement(word);
        return text.str();
    }
    if (op == kOpFormat2 && op2 == 4) {
        const uint32_t imm22 = word & 0x3fffffU;
        if (rd == 0 && imm22 == 0) return "nop";
        text << "sethi 0x" << std::hex << imm22 << ", " << registerName(rd);
        return text.str();
    }

    if (op == kOpFormat2 && op2 == 0) {
        text << "illtrap 0x" << std::hex << (word & 0x3fffffU);
        return text.str();
    }

    if (op == kOpFormat3 || op == kOpLoadStore) {
        if (op == kOpLoadStore) {
            if (const char* mnemonic = alternateMemoryMnemonic(op3); mnemonic != nullptr) {
                const bool store = isAlternateIntegerStore(op3) || op3 == 0x17;
                const uint8_t rs2 = static_cast<uint8_t>(word & 0x1fU);
                text << mnemonic << ' ';
                if (store) text << registerName(rd) << ", ";
                text << '[' << registerName(rs1);
                if (immediate) {
                    const int64_t offset = signExtend13Local(static_cast<uint16_t>(word & 0x1fffU));
                    if (offset > 0) text << " + " << offset;
                    else if (offset < 0) text << " - " << -offset;
                } else if (rs2 != 0) {
                    text << " + " << registerName(rs2);
                }
                text << "] " << (immediate ? "%asi" : "0x");
                if (!immediate) text << std::hex << static_cast<unsigned>((word >> 5) & 0xffU);
                if (!store) text << ", " << registerName(rd);
                return text.str();
            }
            if (const char* mnemonic = atomicMnemonic(op3); mnemonic != nullptr) {
                const bool alternate = isAlternateASIAtomic(op3);
                const bool compareSwap = op3 == 0x3c || op3 == 0x3e;
                const uint8_t rs2 = static_cast<uint8_t>(word & 0x1fU);
                text << mnemonic << " [" << registerName(rs1);
                if (!compareSwap && immediate) {
                    const int64_t offset = signExtend13Local(static_cast<uint16_t>(word & 0x1fffU));
                    if (offset > 0) text << " + " << offset;
                    else if (offset < 0) text << " - " << -offset;
                } else if (!compareSwap && rs2 != 0) {
                    text << " + " << registerName(rs2);
                }
                text << ']';
                if (alternate) {
                    text << ' ' << (immediate ? "%asi" : "0x");
                    if (!immediate) text << std::hex << static_cast<unsigned>((word >> 5) & 0xffU);
                }
                if (op3 == 0x3c || op3 == 0x3e) {
                    text << ", " << registerName(rs2) << ", " << registerName(rd);
                } else {
                    text << ", " << registerName(rd);
                }
                return text.str();
            }
        }
        if (op3 <= 0x0b) {
            const char* mnemonic = nullptr;
            switch (op3) {
                case 0x00: mnemonic = "lduw"; break;
                case 0x01: mnemonic = "ldub"; break;
                case 0x02: mnemonic = "lduh"; break;
                case 0x03: mnemonic = "ldd"; break;
                case 0x04: mnemonic = "stw"; break;
                case 0x05: mnemonic = "stb"; break;
                case 0x06: mnemonic = "sth"; break;
                case 0x07: mnemonic = "std"; break;
                case 0x08: mnemonic = "ldsw"; break;
                case 0x09: mnemonic = "ldsb"; break;
                case 0x0a: mnemonic = "ldsh"; break;
                case 0x0b: mnemonic = "ldx"; break;
            }
            if (mnemonic != nullptr) {
                const uint8_t rs2 = static_cast<uint8_t>(word & 0x1fU);
                text << mnemonic << ' ';
                if (op3 == 0x04 || op3 == 0x05 || op3 == 0x06 || op3 == 0x07) {
                    text << registerName(rd) << ", [" << registerName(rs1);
                } else {
                    text << '[' << registerName(rs1);
                }
                if (immediate) {
                    const int64_t offset = signExtend13Local(static_cast<uint16_t>(word & 0x1fffU));
                    if (offset > 0) text << " + " << offset;
                    else if (offset < 0) text << " - " << -offset;
                } else if (rs2 != 0) {
                    text << " + " << registerName(rs2);
                }
                text << ']';
                if (op3 != 0x04 && op3 != 0x05 && op3 != 0x06 && op3 != 0x07) {
                    text << ", " << registerName(rd);
                }
                return text.str();
            }
        }
        if (op3 == 0x0e) {
            const uint8_t rs2 = static_cast<uint8_t>(word & 0x1fU);
            text << "stx " << registerName(rd) << ", [" << registerName(rs1);
            if (immediate) {
                const int64_t offset = signExtend13Local(static_cast<uint16_t>(word & 0x1fffU));
                if (offset > 0) text << " + " << offset;
                else if (offset < 0) text << " - " << -offset;
            } else if (rs2 != 0) {
                text << " + " << registerName(rs2);
            }
            text << ']';
            return text.str();
        }
        if (op3 == 0x38) {
            const uint8_t rs2 = static_cast<uint8_t>(word & 0x1fU);
            const int64_t simm13 = signExtend13Local(static_cast<uint16_t>(word & 0x1fffU));
            if (rd == 0 && immediate && simm13 == 8 && rs1 == 31) return "ret";
            if (rd == 0 && immediate && simm13 == 8 && rs1 == 15) return "retl";

            std::ostringstream jmpl;
            if (rd == 0 && !immediate) {
                jmpl << "jmp " << registerName(rs1);
                if (rs2 != 0) jmpl << " + " << registerName(rs2);
                return jmpl.str();
            }
            if (rd == 0 && immediate && simm13 == 0) {
                jmpl << "jmp " << registerName(rs1);
                return jmpl.str();
            }

            jmpl << "jmpl " << registerName(rs1) << " + ";
            if (immediate) jmpl << simm13;
            else jmpl << registerName(rs2);
            jmpl << ", " << registerName(rd);
            return jmpl.str();
        }

        if (op3 == 0x2a) {
            text << "rdpr ";
            if (const char* name = privilegedRegisterName(rs1); name != nullptr) {
                text << name;
            } else {
                text << "%reserved" << static_cast<unsigned>(rs1);
            }
            text << ", " << registerName(rd);
            return text.str();
        }

        if (op3 == 0x32) {
            const uint8_t rs2 = static_cast<uint8_t>(word & 0x1fU);
            text << "wrpr " << registerName(rs1) << ", ";
            if (immediate) {
                text << signExtend13Local(static_cast<uint16_t>(word & 0x1fffU));
            } else {
                text << registerName(rs2);
            }
            text << ", ";
            if (const char* name = privilegedRegisterName(rd); name != nullptr) {
                text << name;
            } else {
                text << "%reserved" << static_cast<unsigned>(rd);
            }
            return text.str();
        }

        if (op3 == 0x3e) {
            if (rd == 0) return "done";
            if (rd == 1) return "retry";
            text << ".word 0x" << std::hex << std::setw(8) << std::setfill('0')
                 << word << " (reserved done/retry function " << std::dec
                 << static_cast<unsigned>(rd) << ')';
            return text.str();
        }

        if (op3 == 0x31) {
            if (rd == 0) return "saved";
            if (rd == 1) return "restored";
            text << ".word 0x" << std::hex << std::setw(8) << std::setfill('0') << word;
            return text.str();
        }

        const char* mnemonic = nullptr;
        switch (op3) {
            case 0x00: mnemonic = "add"; break;
            case 0x01: mnemonic = "and"; break;
            case 0x02: mnemonic = "or"; break;
            case 0x03: mnemonic = "xor"; break;
            case 0x04: mnemonic = "sub"; break;
            case 0x10: mnemonic = "addcc"; break;
            case 0x11: mnemonic = "andcc"; break;
            case 0x12: mnemonic = "orcc"; break;
            case 0x13: mnemonic = "xorcc"; break;
            case 0x14: mnemonic = "subcc"; break;
            case 0x3c: mnemonic = "save"; break;
            case 0x3d: mnemonic = "restore"; break;
            case 0x25: mnemonic = "sllx"; break;
            case 0x26: mnemonic = "srlx"; break;
            case 0x27: mnemonic = "srax"; break;
            case 0x09: mnemonic = "mulx"; break;
            default: break;
        }
        if (mnemonic != nullptr) {
            text << mnemonic << ' ' << registerName(rs1) << ", ";
            if (immediate && op3 >= 0x25 && op3 <= 0x27) {
                text << (word & 0x3fU);
            } else if (immediate) {
                const uint16_t operand = static_cast<uint16_t>(word & 0x1fffU);
                text << signExtend13Local(operand);
            } else {
                text << registerName(static_cast<uint8_t>(word & 0x1fU));
            }
            text << ", " << registerName(rd);
            return text.str();
        }
    }

    text << ".word 0x" << std::hex << std::setw(8) << std::setfill('0') << word;
    return text.str();
}

std::unique_ptr<IISA> createSPARC64ISA(void*) {
    return std::make_unique<SPARC64ISAPlugin>();
}

struct SPARC64AutoRegistrar {
    SPARC64AutoRegistrar() {
        ISAPluginRegistry::instance().registerISA("SPARC64", createSPARC64ISA);
    }
} sparc64AutoRegistrar;

} // namespace

SPARC64ISAState::SPARC64ISAState() {
    reset();
}

std::unique_ptr<ISAState> SPARC64ISAState::clone() const {
    return std::make_unique<SPARC64ISAState>(*this);
}

size_t SPARC64ISAState::getStateSize() const {
    return kSerializedSize;
}

void SPARC64ISAState::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) {
        throw std::invalid_argument("SPARC64 state serialize received a null buffer");
    }

    size_t offset = 0;
    buffer[offset++] = 'S';
    buffer[offset++] = '9';
    buffer[offset++] = 'S';
    buffer[offset++] = 'T';
    writeU32BE(buffer, offset, kStateVersion);
    buffer[offset++] = tl_;
    buffer[offset++] = cwp_;
    buffer[offset++] = ccr_;
    buffer[offset++] = asi_;
    writeU16BE(buffer, offset, pstate_);
    writeU16BE(buffer, offset, 0);
    writeU64BE(buffer, offset, tba_);
    writeU64BE(buffer, offset, pc_);
    writeU64BE(buffer, offset, npc_);

    for (const auto& entry : trapStack_) {
        writeU64BE(buffer, offset, entry.tpc);
        writeU64BE(buffer, offset, entry.tnpc);
        writeU64BE(buffer, offset, entry.tstate);
        writeU16BE(buffer, offset, entry.tt);
    }
    for (const auto& bank : globalBanks_) {
        for (uint64_t value : bank) writeU64BE(buffer, offset, value);
    }
    for (const auto& window : locals_) {
        for (uint64_t value : window) writeU64BE(buffer, offset, value);
    }
    for (const auto& window : outs_) {
        for (uint64_t value : window) writeU64BE(buffer, offset, value);
    }
    const uint32_t windows = uint32_t{cansave_} | (uint32_t{canrestore_} << 3) |
        (uint32_t{cleanwin_} << 6) | (uint32_t{otherwin_} << 9) | (uint32_t{wstate_} << 12);
    writeU32BE(buffer, offset, windows);

    if (offset != kSerializedSize) {
        throw std::logic_error("SPARC64 state serializer size mismatch");
    }
}

void SPARC64ISAState::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) {
        throw std::invalid_argument("SPARC64 state deserialize received a null buffer");
    }

    size_t offset = 0;
    if (buffer[offset++] != 'S' || buffer[offset++] != '9' ||
        buffer[offset++] != 'S' || buffer[offset++] != 'T') {
        throw std::invalid_argument("Invalid SPARC64 state signature");
    }
    const uint32_t version = readU32BE(buffer, offset);
    if (version == kLegacyStateVersion) {
        const uint8_t newCwp = buffer[offset++];
        const uint8_t newCcr = buffer[offset++];
        const uint8_t reserved0 = buffer[offset++];
        const uint8_t reserved1 = buffer[offset++];
        if (newCwp >= WindowCount || reserved0 != 0 || reserved1 != 0) {
            throw std::invalid_argument("Invalid legacy SPARC64 state control fields");
        }

        const uint64_t newPC = readU64BE(buffer, offset);
        const uint64_t newNPC = readU64BE(buffer, offset);
        std::array<std::array<uint64_t, 8>, 4> newGlobalBanks{};
        std::array<std::array<uint64_t, 8>, WindowCount> newLocals{};
        std::array<std::array<uint64_t, 8>, WindowCount> newOuts{};
        for (uint64_t& value : newGlobalBanks[0]) value = readU64BE(buffer, offset);
        for (auto& window : newLocals) {
            for (uint64_t& value : window) value = readU64BE(buffer, offset);
        }
        for (auto& window : newOuts) {
            for (uint64_t& value : window) value = readU64BE(buffer, offset);
        }
        if (offset != kLegacySerializedSize || newGlobalBanks[0][0] != 0) {
            throw std::invalid_argument("Invalid legacy SPARC64 serialized register data");
        }

        globalBanks_ = newGlobalBanks;
        locals_ = newLocals;
        outs_ = newOuts;
        trapStack_.fill(SPARC64TrapStackEntry{});
        tba_ = 0;
        tl_ = 0;
        cwp_ = newCwp;
        ccr_ = newCcr;
        asi_ = 0;
        pstate_ = 0;
        cansave_ = 6; canrestore_ = 0; cleanwin_ = 7; otherwin_ = 0; wstate_ = 0;
        pc_ = newPC;
        npc_ = newNPC;
        return;
    }
    if (version != 2 && version != kStateVersion) {
        throw std::invalid_argument("Unsupported SPARC64 state version");
    }

    const uint8_t newTL = buffer[offset++];
    const uint8_t newCwp = buffer[offset++];
    const uint8_t newCcr = buffer[offset++];
    const uint8_t newASI = buffer[offset++];
    const uint16_t newPState = readU16BE(buffer, offset);
    const uint16_t reserved = readU16BE(buffer, offset);
    const uint64_t newTBA = readU64BE(buffer, offset);
    if (newTL > MaxTrapLevel || newCwp >= WindowCount || reserved != 0 ||
        !validPState(newPState) || (newTBA & 0x7fffU) != 0) {
        throw std::invalid_argument("Invalid SPARC64 state control fields");
    }

    const uint64_t newPC = readU64BE(buffer, offset);
    const uint64_t newNPC = readU64BE(buffer, offset);
    std::array<SPARC64TrapStackEntry, TrapStackEntryCount> newTrapStack{};
    for (auto& entry : newTrapStack) {
        entry.tpc = readU64BE(buffer, offset);
        entry.tnpc = readU64BE(buffer, offset);
        entry.tstate = readU64BE(buffer, offset);
        entry.tt = readU16BE(buffer, offset);
        if (entry.tt > 0x1ffU) {
            throw std::invalid_argument("Invalid SPARC64 trap type in serialized state");
        }
    }
    std::array<std::array<uint64_t, 8>, 4> newGlobalBanks{};
    std::array<std::array<uint64_t, 8>, WindowCount> newLocals{};
    std::array<std::array<uint64_t, 8>, WindowCount> newOuts{};
    for (auto& bank : newGlobalBanks) {
        for (uint64_t& value : bank) value = readU64BE(buffer, offset);
    }
    for (auto& window : newLocals) {
        for (uint64_t& value : window) value = readU64BE(buffer, offset);
    }
    for (auto& window : newOuts) {
        for (uint64_t& value : window) value = readU64BE(buffer, offset);
    }
    const uint32_t windows = version == 3 ? readU32BE(buffer, offset) : (6U | (7U << 6));
    const bool invalidZeroGlobal = std::any_of(
        newGlobalBanks.begin(), newGlobalBanks.end(),
        [](const auto& bank) { return bank[0] != 0; });
    if (offset != (version == 3 ? kSerializedSize : kVersion2SerializedSize) ||
        (windows & ~0x3ffffU) != 0 || invalidZeroGlobal ||
        newTrapStack[0].tpc != 0 || newTrapStack[0].tnpc != 0 ||
        newTrapStack[0].tstate != 0 || newTrapStack[0].tt != 0) {
        throw std::invalid_argument("Invalid SPARC64 serialized register data");
    }

    tl_ = newTL;
    cwp_ = newCwp;
    ccr_ = newCcr;
    asi_ = newASI;
    pstate_ = newPState;
    tba_ = newTBA;
    pc_ = newPC;
    npc_ = newNPC;
    trapStack_ = newTrapStack;
    globalBanks_ = newGlobalBanks;
    locals_ = newLocals;
    outs_ = newOuts;
    cansave_ = windows & 7U;
    canrestore_ = (windows >> 3) & 7U;
    cleanwin_ = (windows >> 6) & 7U;
    otherwin_ = (windows >> 9) & 7U;
    wstate_ = (windows >> 12) & 63U;
}

std::string SPARC64ISAState::toString() const {
    std::ostringstream text;
    text << "SPARC V9 state: PC=0x" << std::hex << pc_
         << " nPC=0x" << npc_ << " CWP=" << std::dec << static_cast<unsigned>(cwp_)
         << " CCR=0x" << std::hex << static_cast<unsigned>(ccr_)
         << " TL=" << std::dec << static_cast<unsigned>(tl_)
         << "/" << static_cast<unsigned>(MaxTrapLevel)
         << " PSTATE=0x" << std::hex << pstate_
         << " ASI=0x" << static_cast<unsigned>(asi_)
         << " TBA=0x" << tba_ << '\n';
    for (size_t reg = 0; reg < 32; ++reg) {
        text << "  " << registerName(static_cast<uint8_t>(reg)) << "=0x"
             << std::hex << readRegister(reg) << ((reg % 4 == 3) ? '\n' : ' ');
    }
    return text.str();
}

void SPARC64ISAState::reset() {
    for (auto& bank : globalBanks_) bank.fill(0);
    for (auto& window : locals_) window.fill(0);
    for (auto& window : outs_) window.fill(0);
    trapStack_.fill(SPARC64TrapStackEntry{});
    tba_ = 0;
    cwp_ = 0;
    cansave_ = 6; canrestore_ = 0; cleanwin_ = 7; otherwin_ = 0; wstate_ = 0;
    ccr_ = 0;
    tl_ = 0;
    asi_ = 0;
    pstate_ = 0;
    pc_ = 0;
    npc_ = 4;
}

uint64_t SPARC64ISAState::readRegister(size_t index) const {
    if (index >= 32) throw std::out_of_range("SPARC64 register index out of range");
    if (index == 0) return 0;
    if (index < 8) return readGlobalRegister(activeGlobalBank(), index);
    if (index < 16) return outs_[cwp_][index - 8];
    if (index < 24) return locals_[cwp_][index - 16];

    const size_t previousWindow = (static_cast<size_t>(cwp_) + WindowCount - 1) % WindowCount;
    return outs_[previousWindow][index - 24];
}

void SPARC64ISAState::writeRegister(size_t index, uint64_t value) {
    if (index >= 32) throw std::out_of_range("SPARC64 register index out of range");
    if (index == 0) return;
    if (index < 8) {
        writeGlobalRegister(activeGlobalBank(), index, value);
    } else if (index < 16) {
        outs_[cwp_][index - 8] = value;
    } else if (index < 24) {
        locals_[cwp_][index - 16] = value;
    } else {
        const size_t previousWindow = (static_cast<size_t>(cwp_) + WindowCount - 1) % WindowCount;
        outs_[previousWindow][index - 24] = value;
    }
}

void SPARC64ISAState::setCWP(uint8_t cwp) {
    if (cwp >= WindowCount) throw std::out_of_range("SPARC64 CWP is outside configured window count");
    cwp_ = cwp;
}

void SPARC64ISAState::setTL(uint8_t tl) {
    if (tl > MaxTrapLevel) throw std::out_of_range("SPARC64 TL exceeds the UltraSPARC-IIi MAXTL");
    tl_ = tl;
}

void SPARC64ISAState::setPState(uint16_t pstate) {
    if (!validPState(pstate)) {
        throw std::invalid_argument("SPARC64 PSTATE has reserved bits or a reserved global-bank selection");
    }
    pstate_ = pstate;
}

const SPARC64TrapStackEntry& SPARC64ISAState::getTrapStackEntry(size_t level) const {
    if (level == 0 || level > MaxTrapLevel) {
        throw std::out_of_range("SPARC64 trap-stack level must be in the range 1..MAXTL");
    }
    return trapStack_[level];
}

void SPARC64ISAState::updateTrapStackEntry(uint8_t level,
                                          const SPARC64TrapStackEntry& entry) {
    if (level == 0 || level > MaxTrapLevel || entry.tt > 0x1ffU) {
        throw std::out_of_range("Invalid SPARC64 trap-stack entry update");
    }
    trapStack_[level] = entry;
}

SPARC64ISAState::GlobalBank SPARC64ISAState::activeGlobalBank() const {
    if ((pstate_ & PStateIG) != 0) return GlobalBank::Interrupt;
    if ((pstate_ & PStateMG) != 0) return GlobalBank::MMU;
    if ((pstate_ & PStateAG) != 0) return GlobalBank::Alternate;
    return GlobalBank::Primary;
}

uint64_t SPARC64ISAState::readGlobalRegister(GlobalBank bank, size_t index) const {
    const size_t bankIndex = static_cast<size_t>(bank);
    if (bankIndex >= globalBanks_.size() || index >= 8) {
        throw std::out_of_range("SPARC64 global-register bank or index is out of range");
    }
    return index == 0 ? 0 : globalBanks_[bankIndex][index];
}

void SPARC64ISAState::writeGlobalRegister(GlobalBank bank, size_t index, uint64_t value) {
    const size_t bankIndex = static_cast<size_t>(bank);
    if (bankIndex >= globalBanks_.size() || index >= 8) {
        throw std::out_of_range("SPARC64 global-register bank or index is out of range");
    }
    if (index != 0) globalBanks_[bankIndex][index] = value;
}

void SPARC64ISAState::saveTrapEntry(uint8_t level, uint64_t pc, uint64_t npc,
                                    uint64_t tstate, uint16_t tt) {
    if (level == 0 || level > MaxTrapLevel || tt > 0x1ffU) {
        throw std::out_of_range("Invalid SPARC64 trap-stack entry");
    }
    trapStack_[level] = SPARC64TrapStackEntry{pc, npc, tstate, tt};
}

void SPARC64ISAPlugin::reset() {
    state_.reset();
    decoded_ = DecodedInstruction{};
    lastDiagnostic_.clear();
}

bool SPARC64ISAPlugin::enterSynchronousTrap(uint16_t trapType) {
    const uint8_t oldTL = state_.getTL();
    const uint16_t oldPState = state_.getPState();
    if (trapType > 0x1ffU) {
        lastDiagnostic_ = "SPARC64 trap type exceeds the architectural 9-bit TT field";
        return false;
    }
    if (oldTL >= SPARC64ISAState::MaxTrapLevel) {
        lastDiagnostic_ = "SPARC64 trap at TL=MAXTL enters error_state and requests WDR; this boundary is not modeled";
        return false;
    }
    if ((oldPState & SPARC64ISAState::PStateRED) != 0) {
        lastDiagnostic_ = "SPARC64 trap while already in RED_state is not modeled";
        return false;
    }

    const uint8_t newTL = static_cast<uint8_t>(oldTL + 1U);
    const bool addressMasking = (oldPState & SPARC64ISAState::PStateAM) != 0;
    const uint64_t savedPC = addressMasking ? (state_.getPC() & kAddressMask32) : state_.getPC();
    const uint64_t savedNPC = addressMasking ? (state_.getNPC() & kAddressMask32) : state_.getNPC();
    const uint64_t tstate =
        (static_cast<uint64_t>(state_.getCCR()) << 32) |
        (static_cast<uint64_t>(state_.getASI()) << 24) |
        (static_cast<uint64_t>(oldPState) << 8) |
        static_cast<uint64_t>(state_.getCWP());
    state_.saveTrapEntry(newTL, savedPC, savedNPC, tstate, trapType);
    state_.setTL(newTL);
    const unsigned oldCwp = state_.getCWP();
    if (trapType == 0x024) {
        state_.setCWP(static_cast<uint8_t>((oldCwp + 1) & 7));
    } else if (trapType >= 0x080 && trapType <= 0x0bf) {
        state_.setCWP(static_cast<uint8_t>((oldCwp + state_.getCANSAVE() + 2) & 7));
    } else if (trapType >= 0x0c0 && trapType <= 0x0ff) {
        state_.setCWP(static_cast<uint8_t>((oldCwp + 7) & 7));
    }

    if (oldTL == SPARC64ISAState::MaxTrapLevel - 1U) {
        // UltraSPARC-IIi sends a TL5 trap to RSTVaddr+0x40. PSTATE.TLE is
        // architecturally undefined on this RED_state transition (V9 erratum
        // 65); choosing zero here is the profile's deterministic state value.
        const uint16_t redPState = static_cast<uint16_t>(
            SPARC64ISAState::PStateRED | SPARC64ISAState::PStatePriv |
            SPARC64ISAState::PStateAG |
            ((oldPState & SPARC64ISAState::PStateTLE) != 0
                ? SPARC64ISAState::PStateCLE : 0));
        state_.setPState(redPState);
        state_.setPCAndNPC(kUltraSparcIiRedStateVector + 0x40U,
                           kUltraSparcIiRedStateVector + 0x44U);
        lastDiagnostic_.clear();
        return true;
    }

    uint16_t trapPState = static_cast<uint16_t>(
        (oldPState & SPARC64ISAState::PStateMM) |
        (oldPState & SPARC64ISAState::PStateTLE) |
        SPARC64ISAState::PStatePriv | SPARC64ISAState::PStateAG);
    if ((oldPState & SPARC64ISAState::PStateTLE) != 0) {
        trapPState = static_cast<uint16_t>(trapPState | SPARC64ISAState::PStateCLE);
    }
    state_.setPState(trapPState);

    const uint64_t vector = state_.getTBA() |
        (oldTL != 0 ? (uint64_t{1} << 14) : 0U) |
        (static_cast<uint64_t>(trapType) << 5);
    state_.setPCAndNPC(vector, vector + 4U);
    lastDiagnostic_.clear();
    return true;
}

bool SPARC64ISAPlugin::deliverIllegalInstructionTrap() {
    return enterSynchronousTrap(kIllegalInstructionTrap);
}

bool SPARC64ISAPlugin::deliverPrivilegedOpcodeTrap() {
    return enterSynchronousTrap(kPrivilegedOpcodeTrap);
}

bool SPARC64ISAPlugin::deliverPrivilegedActionTrap() {
    return enterSynchronousTrap(kPrivilegedActionTrap);
}

bool SPARC64ISAPlugin::deliverMemAddressNotAlignedTrap() {
    return enterSynchronousTrap(kMemAddressNotAlignedTrap);
}

ISAExecutionResult SPARC64ISAPlugin::validateDataAddress(uint64_t& address, unsigned width) {
    if ((state_.getPState() & SPARC64ISAState::PStateAM) != 0) {
        address &= kAddressMask32;
    }
    if (width > 1 && (address & (width - 1U)) != 0) {
        return deliverMemAddressNotAlignedTrap()
            ? ISAExecutionResult::TRAP : ISAExecutionResult::EXCEPTION;
    }
    if ((state_.getPState() & SPARC64ISAState::PStateAM) == 0 &&
        (canonicalIIiAddress(address) != address || isIIiAddressInHole(address))) {
        std::ostringstream diagnostic;
        diagnostic << "SPARC64 data address 0x" << std::hex << address
                   << " is outside the supported UltraSPARC-IIi virtual-address ranges";
        lastDiagnostic_ = diagnostic.str();
        return ISAExecutionResult::EXCEPTION;
    }
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult SPARC64ISAPlugin::returnFromTrap(bool done) {
    const uint8_t oldTL = state_.getTL();
    if (oldTL == 0) {
        if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
        return ISAExecutionResult::EXCEPTION;
    }

    const bool redState = (state_.getPState() & SPARC64ISAState::PStateRED) != 0;
    if ((oldTL == SPARC64ISAState::MaxTrapLevel) != redState) {
        lastDiagnostic_ = "DONE/RETRY at an inconsistent MAXTL/RED_state boundary is unsupported";
        return ISAExecutionResult::EXCEPTION;
    }

    // Copy the current frame before any live state changes. Trap-stack entries
    // remain stored after return; their later architectural accessibility is
    // determined by TL and is not promised by V9.
    const SPARC64TrapStackEntry entry = state_.getTrapStackEntry(oldTL);
    if ((entry.tstate & ~kTStateWritableMask) != 0) {
        lastDiagnostic_ = "DONE/RETRY rejected a TSTATE with reserved or unsupported fields";
        return ISAExecutionResult::EXCEPTION;
    }

    const uint8_t restoredCWP = static_cast<uint8_t>(entry.tstate & 0x7U);
    const uint16_t restoredPState = static_cast<uint16_t>((entry.tstate >> 8) & 0xfffU);
    if (restoredCWP >= SPARC64ISAState::WindowCount ||
        !validPState(restoredPState) ||
        (restoredPState & SPARC64ISAState::PStateRED) != 0) {
        lastDiagnostic_ = "DONE/RETRY rejected an invalid or unsupported saved PSTATE/CWP";
        return ISAExecutionResult::EXCEPTION;
    }

    const uint64_t returnPC = done ? entry.tnpc : entry.tpc;
    const uint64_t returnNPC = done ? entry.tnpc + uint64_t{4} : entry.tnpc;
    const bool addressMasking = (restoredPState & SPARC64ISAState::PStateAM) != 0;
    const auto addressSupported = [addressMasking](uint64_t address) {
        return (address & 0x3U) == 0 && canonicalIIiAddress(address) == address &&
               (addressMasking || !isIIiAddressInHole(address));
    };
    if (!addressSupported(returnPC) || !addressSupported(returnNPC)) {
        lastDiagnostic_ = "DONE/RETRY rejected a misaligned or unsupported saved PC/nPC";
        return ISAExecutionResult::EXCEPTION;
    }

    const uint8_t restoredCCR = static_cast<uint8_t>((entry.tstate >> 32) & 0xffU);
    const uint8_t restoredASI = static_cast<uint8_t>((entry.tstate >> 24) & 0xffU);

    // All fields have been validated. Commit only architectural trap-return
    // state: handler GPR writes and all register-window contents remain live.
    state_.setCCR(restoredCCR);
    state_.setASI(restoredASI);
    state_.setPState(restoredPState);
    state_.setCWP(restoredCWP);
    state_.setPCAndNPC(returnPC, returnNPC);
    state_.setTL(static_cast<uint8_t>(oldTL - 1U));
    lastDiagnostic_.clear();
    return ISAExecutionResult::CONTINUE;
}

ISADecodeResult SPARC64ISAPlugin::decode(IMemory& memory) {
    return decodeAt(memory, state_.getPC());
}

size_t SPARC64ISAPlugin::getInstructionLength(IMemory&, uint64_t) {
    return 4;
}

ISADecodeResult SPARC64ISAPlugin::decodeAt(IMemory& memory, uint64_t address) {
    ISADecodeResult result;
    result.instructionAddress = address;
    result.instructionLength = 4;
    if ((address & 0x3U) != 0) {
        lastDiagnostic_ = "Misaligned SPARC64 PC is rejected as externally initialized VM state; "
                          "JMPL/RETURN mem_address_not_aligned trap delivery is not implemented";
        result.disassembly = "<misaligned instruction address>";
        return result;
    }

    const bool addressMasking = (state_.getPState() & SPARC64ISAState::PStateAM) != 0;
    const uint64_t fetchAddress = addressMasking ? (address & kAddressMask32) : address;
    if (!addressMasking && fetchAddress >= kUltraSparcIiVAHoleBegin &&
        fetchAddress <= kUltraSparcIiVAHoleEnd) {
        lastDiagnostic_ = "UltraSPARC-IIi instruction address is in the unsupported 44-bit VA hole";
        result.disassembly = "<instruction virtual address out of range>";
        return result;
    }

    uint8_t bytes[4]{};
    try {
        memory.Read(fetchAddress, bytes, sizeof(bytes));
    } catch (const std::exception& error) {
        if ((state_.getPState() & SPARC64ISAState::PStateRED) != 0) {
            lastDiagnostic_ = std::string("RED_state continuation requires reset-vector memory "
                                          "support that this VM does not provide: ") + error.what();
        } else {
            lastDiagnostic_ = std::string("SPARC64 instruction fetch failed: ") + error.what();
        }
        result.disassembly = "<instruction fetch unavailable>";
        return result;
    }
    decoded_.word = (static_cast<uint32_t>(bytes[0]) << 24) |
                    (static_cast<uint32_t>(bytes[1]) << 16) |
                    (static_cast<uint32_t>(bytes[2]) << 8) |
                    static_cast<uint32_t>(bytes[3]);
    decoded_.op = static_cast<uint8_t>((decoded_.word >> 30) & 0x03U);
    decoded_.op2 = static_cast<uint8_t>((decoded_.word >> 22) & 0x07U);
    decoded_.op3 = static_cast<uint8_t>((decoded_.word >> 19) & 0x3fU);
    decoded_.rd = static_cast<uint8_t>((decoded_.word >> 25) & 0x1fU);
    decoded_.rs1 = static_cast<uint8_t>((decoded_.word >> 14) & 0x1fU);
    decoded_.rs2 = static_cast<uint8_t>(decoded_.word & 0x1fU);
    decoded_.immediate = ((decoded_.word >> 13) & 1U) != 0;

    result.internalData = &decoded_;

    bool defined = true;
    if (decoded_.op == kOpFormat2) {
        defined = decoded_.op2 != 7;
    } else if (decoded_.op == kOpFormat3) {
        // V9 Erratum 77 permits implementations to ignore nonzero reserved
        // instruction fields. This profile chooses that defined alternative
        // for JMPL's register-form bits 12:5 instead of trapping on them.
        // RDPR and DONE/RETRY have reserved bits in their encodings. V9 Erratum
        // 77 permits ignoring those fields; this profile consistently chooses
        // that defined option. WRPR consumes the normal Format 3 operands.
        defined = decoded_.op3 == 0x38 || decoded_.op3 == 0x2a ||
                  decoded_.op3 == 0x32 || decoded_.op3 == 0x3e || decoded_.op3 == 0x31 ||
                  isDefinedArithmeticOp3(decoded_.op3);
        if (defined && decoded_.op3 <= 0x0e &&
            !decoded_.immediate && (decoded_.word & 0x1fe0U) != 0) {
            defined = false;
        }
        if (defined && (decoded_.op3 == 0x03 || decoded_.op3 == 0x07) &&
            (decoded_.rd & 1U) != 0) {
            defined = false;
        }
        if (defined && decoded_.op3 >= 0x25 && decoded_.op3 <= 0x27 && decoded_.immediate) {
            const bool extended = ((decoded_.word >> 12) & 1U) != 0;
            const bool reservedShiftBitsClear = (decoded_.word & 0x0fc0U) == 0;
            defined = extended ? reservedShiftBitsClear : ((decoded_.word & 0x1fe0U) == 0);
        }
    } else if (decoded_.op == kOpLoadStore) {
        defined = isDefinedMemoryOp3(decoded_.op3);
        if (defined && decoded_.op3 <= 0x0e && !decoded_.immediate &&
            (decoded_.word & 0x1fe0U) != 0) {
            defined = false;
        }
        if (defined && decoded_.op3 == 0x0f && !decoded_.immediate &&
            (decoded_.word & 0x1fe0U) != 0) {
            defined = false;
        }
        if (defined && (decoded_.op3 == 0x3c || decoded_.op3 == 0x3e) &&
            decoded_.immediate && (decoded_.word & 0x1fe0U) != 0) {
            defined = false;
        }
        if (defined && (decoded_.op3 == 0x03 || decoded_.op3 == 0x07) &&
            (decoded_.rd & 1U) != 0) {
            defined = false;
        }
        if (defined && (decoded_.op3 == 0x13 || decoded_.op3 == 0x17) &&
            (decoded_.rd & 1U) != 0) {
            defined = false;
        }
    }

    result.valid = defined;
    result.disassembly = instructionText(decoded_.word, decoded_.op, decoded_.op2,
                                         decoded_.op3, decoded_.rd, decoded_.rs1,
                                         decoded_.immediate, address);
    if (!defined) {
        std::ostringstream text;
        text << "Reserved or illegal SPARC V9 encoding 0x" << std::hex << std::setw(8)
             << std::setfill('0') << decoded_.word << " at PC 0x" << address;
        lastDiagnostic_ = text.str();
        result.disassembly += " (reserved)";
    } else {
        lastDiagnostic_.clear();
    }
    return result;
}

ISAExecutionResult SPARC64ISAPlugin::execute(IMemory& memory, const ISADecodeResult& decodeResult) {
    if (!decodeResult.valid || decodeResult.internalData != &decoded_ ||
        decodeResult.instructionAddress != state_.getPC()) {
        lastDiagnostic_ = "Stale or invalid SPARC64 decoded instruction";
        return ISAExecutionResult::EXCEPTION;
    }

    const uint32_t word = decoded_.word;
    if (decoded_.op == kOpLoadStore &&
        (isIntegerLoad(decoded_.op3) || isIntegerStore(decoded_.op3))) {
        const bool load = isIntegerLoad(decoded_.op3);
        const unsigned width = integerMemoryWidth(decoded_.op3);
        const uint64_t base = state_.readRegister(decoded_.rs1);
        const uint64_t index = decoded_.immediate
            ? static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)))
            : state_.readRegister(decoded_.rs2);
        uint64_t address = base + index;
        if ((state_.getPState() & SPARC64ISAState::PStateAM) != 0) {
            address &= kAddressMask32;
        }

        if (width > 1 && (address & (width - 1U)) != 0) {
            if (deliverMemAddressNotAlignedTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }
        if ((state_.getPState() & SPARC64ISAState::PStateAM) == 0 &&
            (canonicalIIiAddress(address) != address || isIIiAddressInHole(address))) {
            std::ostringstream diagnostic;
            diagnostic << "SPARC64 data address 0x" << std::hex << address
                       << " is outside the supported UltraSPARC-IIi virtual-address ranges";
            lastDiagnostic_ = diagnostic.str();
            return ISAExecutionResult::EXCEPTION;
        }

        // At TL0, implicit data accesses use PSTATE.CLE. Trap handlers use
        // PSTATE.TLE; instruction fetch remains big-endian at every TL.
        const uint16_t endianBit = state_.getTL() == 0
            ? SPARC64ISAState::PStateCLE : SPARC64ISAState::PStateTLE;
        const bool littleEndian = (state_.getPState() & endianBit) != 0;
        uint8_t bytes[8]{};
        try {
            if (load) {
                memory.Read(address, bytes, width);
                uint64_t value = decodeIntegerMemoryValue(bytes, width, littleEndian);
                if (decoded_.op3 == 0x08 || decoded_.op3 == 0x09 || decoded_.op3 == 0x0a) {
                    value = signExtendMemoryValue(value, width);
                }
                state_.writeRegister(decoded_.rd, value);
            } else {
                // Capture rd before the access, including when it aliases rs1/rs2.
                const uint64_t source = state_.readRegister(decoded_.rd);
                encodeIntegerMemoryValue(source, bytes, width, littleEndian);
                memory.Write(address, bytes, width);
            }
        } catch (const std::exception& error) {
            std::ostringstream diagnostic;
            diagnostic << "SPARC64 data access failed at 0x" << std::hex << address
                       << " (" << width << " bytes): " << error.what();
            lastDiagnostic_ = diagnostic.str();
            return ISAExecutionResult::EXCEPTION;
        }

        const uint64_t nextPC = state_.getNPC();
        state_.setPCAndNPC(nextPC, nextPC + 4U);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.op == kOpLoadStore &&
        (isAlternateIntegerLoad(decoded_.op3) || isAlternateIntegerStore(decoded_.op3))) {
        const bool load = isAlternateIntegerLoad(decoded_.op3);
        const unsigned width = alternateIntegerMemoryWidth(decoded_.op3);
        const uint8_t asi = decoded_.immediate
            ? state_.getASI() : static_cast<uint8_t>((word >> 5) & 0xffU);
        if (!supportedASIPrivilege(asi, state_.getPState())) {
            if (deliverPrivilegedActionTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }

        const uint64_t base = state_.readRegister(decoded_.rs1);
        const uint64_t offset = decoded_.immediate
            ? static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)))
            : state_.readRegister(decoded_.rs2);
        uint64_t address = base + offset;
        const ISAExecutionResult addressResult = validateDataAddress(address, width);
        if (addressResult != ISAExecutionResult::CONTINUE) return addressResult;
        if (!isSupportedPrimaryASI(asi)) {
            std::ostringstream diagnostic;
            diagnostic << "Unsupported SPARC V9 ASI 0x" << std::hex
                       << static_cast<unsigned>(asi)
                       << " for alternate integer access; only primary 0x80 and primary-little 0x88 are modeled";
            lastDiagnostic_ = diagnostic.str();
            return ISAExecutionResult::EXCEPTION;
        }

        uint8_t bytes[8]{};
        const bool littleEndian = isLittleEndianASI(asi);
        try {
            if (load) {
                memory.Read(address, bytes, width);
                uint64_t value = decodeIntegerMemoryValue(bytes, width, littleEndian);
                if (decoded_.op3 == 0x18 || decoded_.op3 == 0x19 || decoded_.op3 == 0x1a) {
                    value = signExtendMemoryValue(value, width);
                }
                state_.writeRegister(decoded_.rd, value);
            } else {
                const uint64_t source = state_.readRegister(decoded_.rd);
                encodeIntegerMemoryValue(source, bytes, width, littleEndian);
                memory.Write(address, bytes, width);
            }
        } catch (const std::exception& error) {
            std::ostringstream diagnostic;
            diagnostic << "SPARC64 alternate-space data access failed at 0x" << std::hex
                       << address << " (ASI 0x" << static_cast<unsigned>(asi) << ", "
                       << std::dec << width << " bytes): " << error.what();
            lastDiagnostic_ = diagnostic.str();
            return ISAExecutionResult::EXCEPTION;
        }
        const uint64_t nextPC = state_.getNPC();
        state_.setPCAndNPC(nextPC, nextPC + 4U);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.op == kOpLoadStore && isAtomicMemoryOp(decoded_.op3)) {
        const uint8_t op3 = decoded_.op3;
        const bool compareSwap = op3 == 0x3c || op3 == 0x3e;
        const bool loadStoreByte = op3 == 0x0d || op3 == 0x1d;
        const unsigned width = compareSwap ? (op3 == 0x3e ? 8U : 4U)
                                           : (loadStoreByte ? 1U : 4U);
        const bool alternate = isAlternateASIAtomic(op3);
        const uint8_t asi = alternate
            ? (decoded_.immediate ? state_.getASI()
                                  : static_cast<uint8_t>((word >> 5) & 0xffU))
            : 0;
        if (alternate && !supportedASIPrivilege(asi, state_.getPState())) {
            if (deliverPrivilegedActionTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }

        // CASA/CASXA have no displacement: rs1 is the complete address.
        // SWAP and LDSTUB use the ordinary register/immediate address form.
        uint64_t address = state_.readRegister(decoded_.rs1);
        if (!compareSwap) {
            const uint64_t offset = decoded_.immediate
                ? static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)))
                : state_.readRegister(decoded_.rs2);
            address += offset;
        }
        const ISAExecutionResult addressResult = validateDataAddress(address, width);
        if (addressResult != ISAExecutionResult::CONTINUE) return addressResult;
        if (alternate && !isSupportedPrimaryASI(asi)) {
            std::ostringstream diagnostic;
            diagnostic << "Unsupported SPARC V9 ASI 0x" << std::hex
                       << static_cast<unsigned>(asi)
                       << " for atomic access; only primary 0x80 and primary-little 0x88 are modeled";
            lastDiagnostic_ = diagnostic.str();
            return ISAExecutionResult::EXCEPTION;
        }

        const uint16_t endianBit = state_.getTL() == 0
            ? SPARC64ISAState::PStateCLE : SPARC64ISAState::PStateTLE;
        const bool littleEndian = alternate
            ? isLittleEndianASI(asi) : ((state_.getPState() & endianBit) != 0);
        uint64_t observed = 0;
        try {
            if (compareSwap) {
                // Capture expected and replacement before rd receives the old value.
                const uint64_t expected = state_.readRegister(decoded_.rs2);
                const uint64_t replacement = state_.readRegister(decoded_.rd);
                observed = memory.AtomicCompareExchange(address, width, expected,
                                                        replacement, littleEndian);
            } else {
                const uint64_t replacement = loadStoreByte
                    ? 0xffULL : state_.readRegister(decoded_.rd);
                observed = memory.AtomicExchange(address, width, replacement, littleEndian);
            }
        } catch (const std::exception& error) {
            std::ostringstream diagnostic;
            diagnostic << "SPARC64 atomic access failed at 0x" << std::hex << address;
            if (alternate) diagnostic << " (ASI 0x" << static_cast<unsigned>(asi) << ')';
            diagnostic << ": " << error.what();
            lastDiagnostic_ = diagnostic.str();
            return ISAExecutionResult::EXCEPTION;
        }
        state_.writeRegister(decoded_.rd, observed);
        const uint64_t nextPC = state_.getNPC();
        state_.setPCAndNPC(nextPC, nextPC + 4U);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.op == kOpFormat2 && decoded_.op2 == 3) {
        const unsigned cond = (word >> 25) & 7U;
        // V9 A.3 reserves rcond 0/4. The official errata specifies bit 28 = 0.
        if ((word & (1U << 28)) || !kRegisterBranchNames[cond]) {
            if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }
        const bool taken = registerCondition(cond, state_.readRegister(decoded_.rs1));
        const bool annul = (word & (1U << 29)) != 0;
        const uint64_t target = state_.getPC() + registerBranchDisplacement(word);
        const uint64_t npc = state_.getNPC();
        if (annul && !taken) state_.setPCAndNPC(npc + 4, npc + 8);
        else state_.setPCAndNPC(npc, taken ? target : npc + 4);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.op == 1) {
        const uint64_t pc = state_.getPC();
        const uint64_t npc = state_.getNPC();
        const uint64_t link = (state_.getPState() & SPARC64ISAState::PStateAM)
            ? (pc & kAddressMask32) : pc;
        state_.writeRegister(15, link);
        state_.setPCAndNPC(npc, pc + branchDisplacement(word, 30));
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.op == kOpFormat2 && (decoded_.op2 == 1 || decoded_.op2 == 2)) {
        const bool predicted = decoded_.op2 == 1;
        const uint8_t cc = predicted ? static_cast<uint8_t>((word >> 20) & 3) : 0;
        if (cc != 0 && cc != 2) {
            if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }
        const uint8_t cond = static_cast<uint8_t>((word >> 25) & 15);
        const bool annul = (word & (1U << 29)) != 0;
        const uint8_t flags = cc == 2 ? state_.getCCR() >> 4 : state_.getCCR() & 15;
        const bool taken = integerCondition(cond, flags);
        const uint64_t pc = state_.getPC();
        const uint64_t npc = state_.getNPC();
        const uint64_t target = pc + branchDisplacement(word, predicted ? 19 : 22);
        // V9 Table 13 uses the incoming nPC even for a nonsequential pair.
        // Skipped instructions are never fetched or dispatched by this VM.
        if (annul && cond == 8) {
            state_.setPCAndNPC(target, target + 4);
        } else if (annul && !taken) {
            state_.setPCAndNPC(npc + 4, npc + 8);
        } else {
            state_.setPCAndNPC(npc, taken ? target : npc + 4);
        }
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.op == kOpFormat2 && decoded_.op2 == 0) {
        if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
        return ISAExecutionResult::EXCEPTION;
    }

    if (decoded_.op == kOpFormat3 &&
        (decoded_.op3 == 0x2a || decoded_.op3 == 0x32 || decoded_.op3 == 0x3e || decoded_.op3 == 0x31)) {
        if ((state_.getPState() & SPARC64ISAState::PStatePriv) == 0) {
            if (deliverPrivilegedOpcodeTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }

        if (decoded_.op3 == 0x31) {
            if (decoded_.rd > 1) {
                if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
                return ISAExecutionResult::EXCEPTION;
            }
            const unsigned cs = state_.getCANSAVE(), cr = state_.getCANRESTORE();
            const unsigned ow = state_.getOTHERWIN();
            // IIi implements three bits, including implicit updates. Software
            // is responsible for maintaining consistent window accounting.
            if (decoded_.rd == 0) {
                state_.setCANSAVE(cs + 1);
                if (ow) state_.setOTHERWIN(ow - 1);
                else state_.setCANRESTORE(cr - 1);
            } else {
                state_.setCANRESTORE(cr + 1);
                if (state_.getCLEANWIN() < 7) state_.setCLEANWIN(state_.getCLEANWIN() + 1);
                if (ow) state_.setOTHERWIN(ow - 1);
                else state_.setCANSAVE(cs - 1);
            }
            const uint64_t next = state_.getNPC();
            state_.setPCAndNPC(next, next + 4);
            lastDiagnostic_.clear();
            return ISAExecutionResult::CONTINUE;
        }

        if (decoded_.op3 == 0x3e) {
            if (decoded_.rd > 1) {
                if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
                return ISAExecutionResult::EXCEPTION;
            }
            return returnFromTrap(decoded_.rd == 0);
        }

        const bool rdpr = decoded_.op3 == 0x2a;
        const uint8_t selector = rdpr ? decoded_.rs1 : decoded_.rd;
        if ((rdpr && selector >= 16 && selector <= 30) ||
            (!rdpr && selector >= 15)) {
            if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }

        if (selector <= 3 && state_.getTL() == 0) {
            if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }

        if (rdpr) {
            uint64_t value = 0;
            switch (selector) {
                case 0: value = state_.getTrapStackEntry(state_.getTL()).tpc; break;
                case 1: value = state_.getTrapStackEntry(state_.getTL()).tnpc; break;
                case 2:
                    value = state_.getTrapStackEntry(state_.getTL()).tstate &
                            kTStateWritableMask;
                    break;
                case 3: value = state_.getTrapStackEntry(state_.getTL()).tt; break;
                case 6: value = state_.getPState(); break;
                case 7: value = state_.getTL(); break;
                case 9: value = state_.getCWP(); break;
                case 10: value = state_.getCANSAVE(); break;
                case 11: value = state_.getCANRESTORE(); break;
                case 12: value = state_.getCLEANWIN(); break;
                case 13: value = state_.getOTHERWIN(); break;
                case 14: value = state_.getWSTATE(); break;
                default:
                    lastDiagnostic_ = "Valid RDPR selector is not implemented by this profile";
                    return ISAExecutionResult::EXCEPTION;
            }
            state_.writeRegister(decoded_.rd, value);
            const uint64_t nextPC = state_.getNPC();
            state_.setPCAndNPC(nextPC, nextPC + 4U);
            lastDiagnostic_.clear();
            return ISAExecutionResult::CONTINUE;
        }

        const uint64_t source1 = state_.readRegister(decoded_.rs1);
        const uint64_t source2 = decoded_.immediate
            ? static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)))
            : state_.readRegister(decoded_.rs2);
        const uint64_t value = source1 ^ source2;
        if (selector >= 9 && selector <= 14) {
            switch (selector) {
                case 9: state_.setCWP(static_cast<uint8_t>(value & 7)); break;
                case 10: state_.setCANSAVE(value); break;
                case 11: state_.setCANRESTORE(value); break;
                case 12: state_.setCLEANWIN(value); break;
                case 13: state_.setOTHERWIN(value); break;
                case 14: state_.setWSTATE(value); break;
            }
            const uint64_t next = state_.getNPC();
            state_.setPCAndNPC(next, next + 4);
            lastDiagnostic_.clear();
            return ISAExecutionResult::CONTINUE;
        }
        SPARC64TrapStackEntry entry = state_.getTrapStackEntry(state_.getTL());
        switch (selector) {
            case 0:
                entry.tpc = canonicalIIiAddress(value) & ~uint64_t{0x3};
                break;
            case 1:
                entry.tnpc = canonicalIIiAddress(value) & ~uint64_t{0x3};
                break;
            case 2:
                // TSTATE exposes the complete IIi CCR/ASI/PSTATE/CWP fields;
                // reserved bits and unsupported CWP bits read as zero.
                entry.tstate = value & kTStateWritableMask;
                break;
            default:
                lastDiagnostic_ = "Valid WRPR selector is not implemented by this profile";
                return ISAExecutionResult::EXCEPTION;
        }
        state_.updateTrapStackEntry(state_.getTL(), entry);
        const uint64_t nextPC = state_.getNPC();
        state_.setPCAndNPC(nextPC, nextPC + 4U);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }

    if (decoded_.op == kOpFormat3 && decoded_.op3 == 0x38) {
        // Read both operands before writing rd: SPARC register aliases are
        // legal, and the target always uses the instruction's original values.
        const uint64_t source1 = state_.readRegister(decoded_.rs1);
        const uint64_t source2 = decoded_.immediate
            ? static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)))
            : state_.readRegister(decoded_.rs2);
        const uint64_t target = source1 + source2; // unsigned wraparound is architectural

        if ((target & 0x3U) != 0) {
            if (deliverMemAddressNotAlignedTrap()) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }

        const bool addressMasking = (state_.getPState() & SPARC64ISAState::PStateAM) != 0;
        if (!addressMasking && target >= kUltraSparcIiVAHoleBegin &&
            target <= kUltraSparcIiVAHoleEnd) {
            lastDiagnostic_ = "JMPL target is in the UltraSPARC-IIi 44-bit VA hole; "
                              "instruction-access fault delivery is not implemented";
            return ISAExecutionResult::EXCEPTION;
        }

        const uint64_t originalPC = state_.getPC();
        const uint64_t originalNPC = state_.getNPC();
        const uint64_t linkValue = addressMasking ? (originalPC & kAddressMask32) : originalPC;
        state_.writeRegister(decoded_.rd, linkValue);
        // The architectural PC/nPC pair itself represents the delay slot and
        // pending target. AM masks instruction accesses; UltraSPARC-IIi stores
        // the low 32 bits of the PC as the link value above.
        state_.setPCAndNPC(originalNPC, target);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }

    if (decoded_.op == kOpFormat3 && (decoded_.op3 == 0x3c || decoded_.op3 == 0x3d)) {
        const bool save = decoded_.op3 == 0x3c;
        const unsigned cs = state_.getCANSAVE(), cr = state_.getCANRESTORE();
        const unsigned ow = state_.getOTHERWIN(), clean = state_.getCLEANWIN();
        if (cs + cr + ow != 6 || clean < cr) {
            lastDiagnostic_ = "SPARC64 SAVE/RESTORE requires consistent window accounting";
            return ISAExecutionResult::EXCEPTION;
        }
        uint16_t trap = 0;
        if ((save && cs == 0) || (!save && cr == 0)) {
            const unsigned selector = ow ? (state_.getWSTATE() >> 3) : (state_.getWSTATE() & 7);
            trap = static_cast<uint16_t>((save ? 0x80 : 0xc0) | (ow ? 0x20 : 0) | (selector << 2));
        } else if (save && clean == cr) {
            trap = 0x24;
        }
        if (trap) {
            if (enterSynchronousTrap(trap)) return ISAExecutionResult::TRAP;
            return ISAExecutionResult::EXCEPTION;
        }
        const uint64_t a = state_.readRegister(decoded_.rs1);
        const uint64_t b = decoded_.immediate
            ? static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)))
            : state_.readRegister(decoded_.rs2);
        state_.setCWP(static_cast<uint8_t>((state_.getCWP() + (save ? 1 : 7)) & 7));
        state_.setCANSAVE(save ? cs - 1 : cs + 1);
        state_.setCANRESTORE(save ? cr + 1 : cr - 1);
        state_.writeRegister(decoded_.rd, a + b);
        const uint64_t next = state_.getNPC();
        state_.setPCAndNPC(next, next + 4);
        lastDiagnostic_.clear();
        return ISAExecutionResult::CONTINUE;
    }

    uint64_t resultValue = 0;
    bool implemented = false;
    if (decoded_.op == kOpFormat2 && decoded_.op2 == 4) {
        const uint64_t imm22 = word & 0x3fffffU;
        resultValue = (imm22 << 10) & 0xffffffffULL;
        state_.writeRegister(decoded_.rd, resultValue);
        implemented = true;
    } else if (decoded_.op == kOpFormat3) {
        const uint64_t lhs = state_.readRegister(decoded_.rs1);
        uint64_t rhs = 0;
        const bool isShift = decoded_.op3 >= 0x25 && decoded_.op3 <= 0x27;
        uint32_t shiftCount = 0;
        if (isShift) {
            const bool xBit = ((word >> 12) & 1U) != 0;
            if (!decoded_.immediate || !xBit) {
                lastDiagnostic_ = "Valid SPARC V9 shift encoding is not implemented by this profile";
                return ISAExecutionResult::EXCEPTION;
            }
            shiftCount = word & 0x3fU;
            rhs = shiftCount;
        } else if (decoded_.immediate) {
            rhs = static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)));
        } else {
            rhs = state_.readRegister(decoded_.rs2);
        }

        switch (decoded_.op3) {
            case 0x00: case 0x10: resultValue = lhs + rhs; implemented = true; break;
            case 0x01: case 0x11: resultValue = lhs & rhs; implemented = true; break;
            case 0x02: case 0x12: resultValue = lhs | rhs; implemented = true; break;
            case 0x03: case 0x13: resultValue = lhs ^ rhs; implemented = true; break;
            case 0x04: case 0x14: resultValue = lhs - rhs; implemented = true; break;
            case 0x25: resultValue = lhs << shiftCount; implemented = true; break;
            case 0x26: resultValue = lhs >> shiftCount; implemented = true; break;
            case 0x27:
                if (shiftCount == 0 || (lhs & (uint64_t{1} << 63)) == 0) {
                    resultValue = lhs >> shiftCount;
                } else {
                    resultValue = (lhs >> shiftCount) | (~uint64_t{0} << (64U - shiftCount));
                }
                implemented = true;
                break;
            default: break;
        }
        if (implemented && decoded_.op3 >= 0x10 && decoded_.op3 <= 0x14) {
            const bool subtract = decoded_.op3 == 0x14;
            const bool logical = decoded_.op3 >= 0x11 && decoded_.op3 <= 0x13;
            const uint8_t icc = integerFlags(lhs, rhs, resultValue, 32, subtract, logical);
            const uint8_t xcc = integerFlags(lhs, rhs, resultValue, 64, subtract, logical);
            state_.setCCR(static_cast<uint8_t>((xcc << 4) | icc));
        }
        if (implemented) state_.writeRegister(decoded_.rd, resultValue);
    }

    if (!implemented) {
        std::ostringstream text;
        text << "Valid SPARC V9 instruction is unsupported by this profile: 0x"
             << std::hex << std::setw(8) << std::setfill('0') << word;
        lastDiagnostic_ = text.str();
        return ISAExecutionResult::EXCEPTION;
    }

    const uint64_t nextPC = state_.getNPC();
    state_.setPCAndNPC(nextPC, nextPC + 4U);
    lastDiagnostic_.clear();
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult SPARC64ISAPlugin::step(IMemory& memory) {
    const ISADecodeResult decoded = decode(memory);
    if (!decoded.valid) {
        if (decoded.internalData == &decoded_ &&
            decoded.instructionAddress == state_.getPC()) {
            if (deliverIllegalInstructionTrap()) return ISAExecutionResult::TRAP;
        }
        return ISAExecutionResult::EXCEPTION;
    }
    return execute(memory, decoded);
}

void SPARC64ISAPlugin::setState(const ISAState& state) {
    const auto* sparcState = dynamic_cast<const SPARC64ISAState*>(&state);
    if (sparcState == nullptr) throw std::invalid_argument("State is not SPARC64 state");
    state_ = *sparcState;
}

std::vector<uint8_t> SPARC64ISAPlugin::serialize_state() const {
    std::vector<uint8_t> bytes(state_.getStateSize());
    state_.serialize(bytes.data());
    return bytes;
}

bool SPARC64ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (data.size() < 8) return false;
    const size_t expected = data[4] == 0 && data[5] == 0 && data[6] == 0
        ? (data[7] == 1 ? kLegacySerializedSize : data[7] == 2 ? kVersion2SerializedSize :
           data[7] == 3 ? kSerializedSize : 0) : 0;
    if (data.size() != expected) return false;
    try {
        SPARC64ISAState restored;
        restored.deserialize(data.data());
        state_ = restored;
        lastDiagnostic_.clear();
        return true;
    } catch (const std::exception& error) {
        lastDiagnostic_ = std::string("Invalid SPARC64 serialized state: ") + error.what();
        return false;
    }
}

std::string SPARC64ISAPlugin::dumpState() const {
    return state_.toString();
}

std::string SPARC64ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    const ISADecodeResult result = decodeAt(memory, address);
    return result.disassembly;
}

bool SPARC64ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "integer-basic" || feature == "register-window-mapping" ||
           feature == "pc-npc" || feature == "big-endian-fetch" ||
           feature == "state-serialization";
}

bool SPARC64ISAPlugin::readGeneralRegister(size_t index, uint64_t& value) const {
    if (index >= 32) return false;
    value = state_.readRegister(index);
    return true;
}

bool SPARC64ISAPlugin::writeGeneralRegister(size_t index, uint64_t value) {
    if (index >= 32) return false;
    state_.writeRegister(index, value);
    return true;
}

bool SPARC64ISAPlugin::isDefinedArithmeticOp3(uint8_t op3) {
    switch (op3) {
        case 0x19: // Reserved by the V9 op3 map.
        case 0x1d:
        case 0x29:
        case 0x33:
        case 0x3f:
            return false;
        default:
            return true;
    }
}

bool SPARC64ISAPlugin::isDefinedMemoryOp3(uint8_t op3) {
    switch (op3) {
        case 0x0c:
        case 0x1c:
        case 0x28:
        case 0x29:
        case 0x2a:
        case 0x2b:
        case 0x2c:
        case 0x2e:
        case 0x2f:
        case 0x31:
        case 0x35:
        case 0x38:
        case 0x39:
        case 0x3a:
        case 0x3b:
        case 0x3f:
            return false;
        default:
            return true;
    }
}

int64_t SPARC64ISAPlugin::signExtend13(uint16_t value) {
    const uint16_t immediate = static_cast<uint16_t>(value & 0x1fffU);
    if ((immediate & 0x1000U) != 0) {
        return static_cast<int64_t>(immediate) - 0x2000;
    }
    return static_cast<int64_t>(immediate);
}

} // namespace ia64
