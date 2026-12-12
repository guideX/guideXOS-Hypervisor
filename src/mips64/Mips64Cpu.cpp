// guideXOS Hypervisor — MIPS64r2 CPU core (Phases MIPS64-1 + MIPS64-2 + MIPS64-3).
//
// Real fetch/decode/execute with MIPS64 Release 2 semantics, bounded CP0,
// genuine exception entry/return, trapping arithmetic, portable HI/LO
// multiply/divide, REGIMM/BLEZ/BGTZ/branch-likely control flow and explicit
// little/big-endian handling. See docs/MIPS64_PHASE1_FOUNDATION.md and
// docs/MIPS64_PHASE2_CP0_EXCEPTIONS.md for the design notes.

#include "mips64/Mips64Cpu.h"

#include "IMemory.h"
#include "memory.h"

#include <bit>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <sstream>

namespace mips64 {
namespace {

// -- primary opcodes ----------------------------------------------------------
constexpr uint8_t kOpSpecial = 0x00;
constexpr uint8_t kOpSpecial2 = 0x1C;
constexpr uint8_t kOpSpecial3 = 0x1F;
constexpr uint8_t kOpRegimm = 0x01;
constexpr uint8_t kOpJ = 0x02;
constexpr uint8_t kOpJal = 0x03;
constexpr uint8_t kOpBeq = 0x04;
constexpr uint8_t kOpBne = 0x05;
constexpr uint8_t kOpBlez = 0x06;
constexpr uint8_t kOpBgtz = 0x07;
constexpr uint8_t kOpAddi = 0x08;
constexpr uint8_t kOpAddiu = 0x09;
constexpr uint8_t kOpSlti = 0x0A;
constexpr uint8_t kOpSltiu = 0x0B;
constexpr uint8_t kOpAndi = 0x0C;
constexpr uint8_t kOpOri = 0x0D;
constexpr uint8_t kOpXori = 0x0E;
constexpr uint8_t kOpLui = 0x0F;
constexpr uint8_t kOpCop0 = 0x10;
constexpr uint8_t kOpBlezl = 0x16;
constexpr uint8_t kOpBgtzl = 0x17;
constexpr uint8_t kOpDaddi = 0x18;
constexpr uint8_t kOpDaddiu = 0x19;
constexpr uint8_t kOpLb = 0x20;
constexpr uint8_t kOpLh = 0x21;
constexpr uint8_t kOpLw = 0x23;
constexpr uint8_t kOpLbu = 0x24;
constexpr uint8_t kOpLhu = 0x25;
constexpr uint8_t kOpLwu = 0x27;
constexpr uint8_t kOpSb = 0x28;
constexpr uint8_t kOpSh = 0x29;
constexpr uint8_t kOpSw = 0x2B;
constexpr uint8_t kOpLl = 0x30;
constexpr uint8_t kOpLwc2 = 0x32;
constexpr uint8_t kOpLld = 0x34;
constexpr uint8_t kOpSc = 0x38;
constexpr uint8_t kOpScd = 0x3C;
constexpr uint8_t kOpLd = 0x37;
constexpr uint8_t kOpSd = 0x3F;

// The modeled Malta CPU profile uses Config.K0=3: cached noncoherent KSEG0.
// KSEG1 remains uncached (CCA=2). The physical-map reservation monitor
// supplies the guest-visible ordering/invalidation behavior for this profile.
constexpr uint8_t kMaltaKseg0CacheAttribute = kMips64Kseg0CacheAttribute;

bool supportsMips64LlScCacheAttribute(uint8_t cca) {
    // Release 2 defines LL/SC behavior for cached access types. The VM has no
    // cache arrays; its backing-store monitor models the supported operation.
    return cca == 3 || cca == 5;
}

// -- SPECIAL funct field -------------------------------------------------------
constexpr uint8_t kFnSll = 0x00;
constexpr uint8_t kFnSllv = 0x04;
constexpr uint8_t kFnDsllv = 0x14;
constexpr uint8_t kFnDsrlv = 0x16;
constexpr uint8_t kFnSrl = 0x02;
constexpr uint8_t kFnSra = 0x03;
constexpr uint8_t kFnJr = 0x08;
constexpr uint8_t kFnJalr = 0x09;
constexpr uint8_t kFnMovn = 0x0B;
constexpr uint8_t kFnSyscall = 0x0C;
constexpr uint8_t kFnBreak = 0x0D;
constexpr uint8_t kFnSync = 0x0F;
constexpr uint8_t kFnTne = 0x36;
constexpr uint8_t kFnMfhi = 0x10;
constexpr uint8_t kFnMthi = 0x11;
constexpr uint8_t kFnMflo = 0x12;
constexpr uint8_t kFnMtlo = 0x13;
constexpr uint8_t kFnMult = 0x18;
constexpr uint8_t kFnMultu = 0x19;
constexpr uint8_t kFnDiv = 0x1A;
constexpr uint8_t kFnDivu = 0x1B;
constexpr uint8_t kFnDmult = 0x1C;
constexpr uint8_t kFnDmultu = 0x1D;
constexpr uint8_t kFnDdiv = 0x1E;
constexpr uint8_t kFnDdivu = 0x1F;
constexpr uint8_t kFnAdd = 0x20;
constexpr uint8_t kFnAddu = 0x21;
constexpr uint8_t kFnSub = 0x22;
constexpr uint8_t kFnSubu = 0x23;
constexpr uint8_t kFnAnd = 0x24;
constexpr uint8_t kFnOr = 0x25;
constexpr uint8_t kFnXor = 0x26;
constexpr uint8_t kFnNor = 0x27;
constexpr uint8_t kFnSlt = 0x2A;
constexpr uint8_t kFnSltu = 0x2B;
constexpr uint8_t kFnDadd = 0x2C;
constexpr uint8_t kFnDaddu = 0x2D;
constexpr uint8_t kFnDsub = 0x2E;
constexpr uint8_t kFnDsubu = 0x2F;
constexpr uint8_t kFnDsll = 0x38;
constexpr uint8_t kFnDsrl = 0x3A;
constexpr uint8_t kFnDsra = 0x3B;
constexpr uint8_t kFnDsll32 = 0x3C;
constexpr uint8_t kFnDsrl32 = 0x3E;
constexpr uint8_t kFnDsra32 = 0x3F;
constexpr uint8_t kFnDext = 0x03;
constexpr uint8_t kFnDextm = 0x01;
constexpr uint8_t kFnExt = 0x00;
constexpr uint8_t kFnDinsu = 0x06;
constexpr uint8_t kFnDins = 0x07;
constexpr uint8_t kFnDclz = 0x24;

// SPECIAL2 functions allocated by the pre-Release-6 MIPS64/MIPS32
// instruction set. Only DCLZ is implemented here; the others stay typed as
// valid but unsupported instead of being confused with reserved encodings.
bool isKnownSpecial2Function(uint8_t funct) {
    switch (funct) {
        case 0x00: // MADD
        case 0x01: // MADDU
        case 0x02: // MUL
        case 0x04: // MSUB
        case 0x05: // MSUBU
        case 0x20: // CLZ
        case 0x21: // CLO
        case 0x24: // DCLZ
        case 0x25: // DCLO
        case 0x3F: // SDBBP
            return true;
        default:
            return false;
    }
}

// -- REGIMM rt field ------------------------------------------------------------
constexpr uint8_t kRiBltz = 0x00;
constexpr uint8_t kRiBgez = 0x01;
constexpr uint8_t kRiBltzl = 0x02;
constexpr uint8_t kRiBgezl = 0x03;
constexpr uint8_t kRiBltzal = 0x10;
constexpr uint8_t kRiBgezal = 0x11;
constexpr uint8_t kRiBltzall = 0x12;
constexpr uint8_t kRiBgezall = 0x13;
constexpr uint8_t kRiBposge32 = 0x1C;
constexpr uint8_t kRiBposge32l = 0x1D;

// -- COP0 rs field ---------------------------------------------------------------
constexpr uint8_t kC0Mfc0 = 0x00;
constexpr uint8_t kC0Dmfc0 = 0x01;
constexpr uint8_t kC0Mtc0 = 0x04;
constexpr uint8_t kC0Dmtc0 = 0x05;
constexpr uint8_t kC0Mfmc0 = 0x0B;
constexpr uint8_t kC0Func = 0x10;
constexpr uint8_t kC0FnEret = 0x18;
// -- COP0 TLB function field (CO=1 class, MIPS64r2) -------------------------------
constexpr uint8_t kC0FnTlbr = 0x01;
constexpr uint8_t kC0FnTlbwi = 0x02;
constexpr uint8_t kC0FnTlbwr = 0x06;
constexpr uint8_t kC0FnTlbp = 0x08;

// SPECIAL funct values that are genuinely reserved in MIPS64r2.
// All other unimplemented funct values are allocated encodings outside
// the implemented subset (reported as unsupported, not reserved).
bool isReservedSpecialFunct(uint8_t funct) {
    switch (funct) {
        case 0x05:
        case 0x0E:
        case 0x15:
        case 0x1C:
        case 0x1D:
        case 0x1E:
        case 0x1F:
        case 0x28:
        case 0x29:
        case 0x39:
        case 0x3D:
            return true;
        default:
            return false;
    }
}

// Primary opcode 0x1D (JALX/MIPS16e) is unallocated in MIPS64r2 when no
// MIPS16e ASE is present; this core has no ASEs, so it is reserved.
bool isReservedPrimaryOpcode(uint8_t op) { return op == 0x1D; }

// MIPS64r2 SPECIAL3 functions allocated by Volume I's Release 2 encoding
// table. They are recognized as valid but remain unsupported unless handled
// explicitly by the decoder below. Keep this list narrow so an unrelated
// SPECIAL3 function cannot become an accidentally accepted instruction.
bool isKnownSpecial3Function(uint8_t funct) {
    switch (funct) {
        case 0x00: // EXT
        case 0x01: // DEXTM
        case 0x02: // DEXTU
        case 0x03: // DEXT
        case 0x04: // INS
        case 0x05: // DINSM
        case 0x06: // DINSU
        case 0x07: // DINS
        case 0x19: // LWLE
        case 0x1A: // LWRE
        case 0x1B: // CACHEE
        case 0x1C: // SBE
        case 0x1D: // SHE
        case 0x1E: // SCE
        case 0x1F: // SWE
        case 0x20: // BSHFL
        case 0x21: // SWLE
        case 0x22: // SWRE
        case 0x23: // PREFE
        case 0x24: // DBSHFL
        case 0x25: // CACHE
        case 0x26: // SC
        case 0x27: // SCD
        case 0x28: // LBUE
        case 0x29: // LHUE
        case 0x2C: // LBE
        case 0x2D: // LHE
        case 0x2E: // LLE
        case 0x2F: // LWE
        case 0x35: // PREF
        case 0x36: // LL
        case 0x37: // LLD
        case 0x3B: // RDHWR
            return true;
        default:
            return false;
    }
}

// -- sign-extension helpers (all via unsigned arithmetic; no UB) ---------------
uint64_t signExtend8(uint8_t value) {
    return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int8_t>(value)));
}

uint64_t signExtend16(uint16_t value) {
    return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int16_t>(value)));
}

uint64_t signExtend32(uint32_t value) {
    return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(value)));
}

uint32_t low32(uint64_t value) { return static_cast<uint32_t>(value & 0xFFFFFFFFULL); }

uint64_t assembleBytes(const uint8_t* bytes, std::size_t count, bool littleEndian) {
    uint64_t value = 0;
    if (littleEndian) {
        for (std::size_t i = 0; i < count; ++i) {
            value |= static_cast<uint64_t>(bytes[i]) << (8 * i);
        }
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            value = (value << 8) | static_cast<uint64_t>(bytes[i]);
        }
    }
    return value;
}

void disassembleBytes(uint64_t value, uint8_t* bytes, std::size_t count, bool littleEndian) {
    if (littleEndian) {
        for (std::size_t i = 0; i < count; ++i) {
            bytes[i] = static_cast<uint8_t>((value >> (8 * i)) & 0xFFU);
        }
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            bytes[count - 1 - i] = static_cast<uint8_t>((value >> (8 * i)) & 0xFFU);
        }
    }
}

std::string hex64(uint64_t value) {
    char buffer[19];
    std::snprintf(buffer, sizeof(buffer), "0x%016llX",
                  static_cast<unsigned long long>(value));
    return std::string(buffer);
}

}  // namespace

// ============================================================================
// Pure decode
// ============================================================================

Mips64Decoded decodeInstruction(uint32_t word) {
    Mips64Decoded decoded;
    decoded.raw = word;

    const uint8_t op = static_cast<uint8_t>((word >> 26) & 0x3F);
    decoded.rs = static_cast<uint8_t>((word >> 21) & 0x1F);
    decoded.rt = static_cast<uint8_t>((word >> 16) & 0x1F);
    decoded.rd = static_cast<uint8_t>((word >> 11) & 0x1F);
    decoded.sa = static_cast<uint8_t>((word >> 6) & 0x1F);
    decoded.stype = decoded.sa;
    decoded.sel = static_cast<uint8_t>(word & 0x7U);
    decoded.code = static_cast<uint16_t>((word >> 6) & 0x3FFU);
    decoded.imm = static_cast<uint16_t>(word & 0xFFFF);
    decoded.index = word & 0x03FFFFFFU;

    const auto fail = [&](Mips64Op op, Mips64Fault fault, const std::string& message) {
        decoded.op = op;
        decoded.valid = false;
        decoded.fault = fault;
        decoded.error = message;
        return decoded;
    };

    switch (op) {
        case kOpSpecial: {
            const uint8_t funct = static_cast<uint8_t>(word & 0x3F);
            Mips64Op mapped = Mips64Op::Invalid;
            switch (funct) {
                case kFnSll:
                    // EHB is the architecturally named SLL $zero,$zero,3
                    // encoding. Keep all other SLL encodings unchanged.
                    mapped = word == 0x000000C0U ? Mips64Op::Ehb : Mips64Op::Sll;
                    break;
                case kFnSllv:
                    if (decoded.sa != 0) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SPECIAL shift amount for SLLV");
                    }
                    mapped = Mips64Op::Sllv;
                    break;
                case kFnDsllv:
                    if (decoded.sa != 0) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SPECIAL shift amount for DSLLV");
                    }
                    mapped = Mips64Op::Dsllv;
                    break;
                case kFnDsrlv:
                    // Release 2 uses sa=1 for DROTRV. Keep that legal rotate
                    // encoding distinct and unsupported; only other nonzero
                    // sa values are reserved.
                    if (decoded.sa == 0) {
                        mapped = Mips64Op::Dsrlv;
                    } else if (decoded.sa == 1) {
                        return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                    "valid DROTRV encoding outside the implemented subset");
                    } else {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SPECIAL shift/rotate sa encoding");
                    }
                    break;
                case kFnSrl: mapped = Mips64Op::Srl; break;
                case kFnSra: mapped = Mips64Op::Sra; break;
                case kFnJr:
                    if (decoded.rt != 0 || decoded.rd != 0 ||
                        (decoded.sa != 0 && decoded.sa != 16)) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved JR hint/register encoding");
                    }
                    mapped = decoded.sa == 16 ? Mips64Op::JrHb : Mips64Op::Jr;
                    break;
                case kFnJalr:
                    if (decoded.rt != 0 || (decoded.sa != 0 && decoded.sa != 16)) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved JALR hint/register encoding");
                    }
                    mapped = decoded.sa == 16 ? Mips64Op::JalrHb : Mips64Op::Jalr;
                    break;
                case kFnMovn:
                    if (decoded.sa != 0) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved MOVN shift amount must be zero");
                    }
                    mapped = Mips64Op::Movn;
                    break;
                case kFnSyscall: mapped = Mips64Op::Syscall; break;
                case kFnBreak: mapped = Mips64Op::Break; break;
                case kFnSync:
                    // SYNC fixes rs, rt, and rd to zero. Bits 10:6 are the
                    // stype field, which MIPS64r2 reserves for future variants.
                    if (decoded.rs != 0 || decoded.rt != 0 || decoded.rd != 0) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SYNC register fields must be zero");
                    }
                    if (decoded.stype != 0) {
                        // Keep this recognized as the SYNC family, but do not
                        // guess the semantics of a future synchronization type.
                        return fail(Mips64Op::Sync, Mips64Fault::UnsupportedInstruction,
                                    "SYNC stype is reserved for a future architectural extension");
                    }
                    mapped = Mips64Op::Sync;
                    break;
                case kFnTne: mapped = Mips64Op::Tne; break;
                case kFnMfhi: mapped = Mips64Op::Mfhi; break;
                case kFnMthi: mapped = Mips64Op::Mthi; break;
                case kFnMflo: mapped = Mips64Op::Mflo; break;
                case kFnMtlo: mapped = Mips64Op::Mtlo; break;
                case kFnMult: mapped = Mips64Op::Mult; break;
                case kFnMultu: mapped = Mips64Op::Multu; break;
                case kFnDiv: mapped = Mips64Op::Div; break;
                case kFnDivu: mapped = Mips64Op::Divu; break;
                case kFnDmult: mapped = Mips64Op::Dmult; break;
                case kFnDmultu: mapped = Mips64Op::Dmultu; break;
                case kFnDdiv: mapped = Mips64Op::Ddiv; break;
                case kFnDdivu: mapped = Mips64Op::Ddivu; break;
                case kFnAdd: mapped = Mips64Op::Add; break;
                case kFnAddu: mapped = Mips64Op::Addu; break;
                case kFnSub: mapped = Mips64Op::Sub; break;
                case kFnSubu: mapped = Mips64Op::Subu; break;
                case kFnAnd: mapped = Mips64Op::And; break;
                case kFnOr: mapped = Mips64Op::Or; break;
                case kFnXor: mapped = Mips64Op::Xor; break;
                case kFnNor: mapped = Mips64Op::Nor; break;
                case kFnSlt: mapped = Mips64Op::Slt; break;
                case kFnSltu: mapped = Mips64Op::Sltu; break;
                case kFnDadd: mapped = Mips64Op::Dadd; break;
                case kFnDaddu: mapped = Mips64Op::DaddU; break;
                case kFnDsub: mapped = Mips64Op::Dsub; break;
                case kFnDsubu: mapped = Mips64Op::Dsubu; break;
                case kFnDsll: mapped = Mips64Op::Dsll; break;
                case kFnDsrl: mapped = Mips64Op::Dsrl; break;
                case kFnDsra: mapped = Mips64Op::Dsra; break;
                case kFnDsll32:
                    // DSLL32 uses the canonical SPECIAL rs=0 encoding.
                    if (decoded.rs != 0) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SPECIAL rs encoding for DSLL32");
                    }
                    mapped = Mips64Op::Dsll32;
                    break;
                case kFnDsra32:
                    // DSRA32 has the canonical SPECIAL rs=0 encoding.
                    if (decoded.rs != 0) {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SPECIAL rs encoding for DSRA32");
                    }
                    mapped = Mips64Op::Dsra32;
                    break;
                case kFnDsrl32:
                    // MIPS64r2 overloads SPECIAL/0x3E: rs=0 is DSRL32,
                    // rs=1 is DROTR32, and rs[4:1] must be zero.
                    if (decoded.rs == 0) {
                        mapped = Mips64Op::Dsrl32;
                    } else if (decoded.rs == 1) {
                        return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                    "valid DROTR32 encoding outside the implemented subset");
                    } else {
                        return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                    "reserved SPECIAL shift/rotate rs encoding");
                    }
                    break;
                default: break;
            }
            if (mapped != Mips64Op::Invalid) {
                decoded.op = mapped;
                decoded.valid = true;
                return decoded;
            }
            if (isReservedSpecialFunct(funct)) {
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "reserved SPECIAL funct encoding");
            }
            return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                        "valid MIPS64 SPECIAL encoding outside the implemented subset");
        }
        case kOpSpecial2: {
            const uint8_t funct = static_cast<uint8_t>(word & 0x3FU);
            if (funct == kFnDclz) {
                if (decoded.sa != 0) {
                    return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                "reserved DCLZ shift amount must be zero");
                }
                if (decoded.rt != decoded.rd) {
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "UNPREDICTABLE DCLZ fields: rt=" +
                                    std::to_string(decoded.rt) + " rd=" +
                                    std::to_string(decoded.rd) + " (must match)");
                }
                decoded.op = Mips64Op::Dclz;
                decoded.valid = true;
                return decoded;
            }
            if (isKnownSpecial2Function(funct)) {
                return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                            "valid MIPS64 SPECIAL2 instruction outside the implemented subset");
            }
            return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                        "reserved SPECIAL2 function encoding");
        }
        case kOpSpecial3: {
            const uint8_t funct = static_cast<uint8_t>(word & 0x3FU);
            if (funct == kFnDinsu) {
                // DINSU encodes MSB-32 in RD and LSB-32 in SA. Its defined
                // field is entirely in bits 32..63; LSB-32 > MSB-32 is
                // architecturally UNPREDICTABLE, so reject it without RI.
                if (decoded.sa > decoded.rd) {
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "UNPREDICTABLE DINSU field (lsbminus32 exceeds msbminus32)");
                }
                decoded.op = Mips64Op::Dinsu;
                decoded.valid = true;
                return decoded;
            }
            if (funct == 0x05) {
                return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                            "valid DINSM encoding outside the implemented subset");
            }
            if (funct == kFnDins) {
                // DINS stores msb in RD and lsb (position) in SA. Reversed
                // fields are architecturally UNPREDICTABLE; reject before any
                // unsigned width calculation or execution.
                if (decoded.sa > decoded.rd) {
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "UNPREDICTABLE DINS field (lsb exceeds msb)");
                }
                decoded.op = Mips64Op::Dins;
                decoded.valid = true;
                return decoded;
            }
            if (funct == kFnExt) {
                // EXT stores size-1 in MSBD (rd) and the source position in
                // LSB (sa). Out-of-range fields are UNPREDICTABLE, so retain
                // the typed unsupported-stop policy without RI exception entry.
                const unsigned pos = decoded.sa;
                const unsigned size = static_cast<unsigned>(decoded.rd) + 1U;
                if (pos + size > 32U) {
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "UNPREDICTABLE EXT field (position + size exceeds 32)");
                }
                decoded.op = Mips64Op::Ext;
                decoded.valid = true;
                return decoded;
            }
            if (funct == kFnDextm) {
                // DEXTM stores msbd-32 in bits 15:11; the architectural
                // field width is encoded value + 33. Values crossing bit 63
                // are UNPREDICTABLE, so stop as unsupported without RI entry.
                const unsigned pos = decoded.sa;
                const unsigned size = static_cast<unsigned>(decoded.rd) + 33U;
                if (pos + size > 64U) {
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "UNPREDICTABLE DEXTM field (position + size exceeds 64)");
                }
                decoded.op = Mips64Op::Dextm;
                decoded.valid = true;
                return decoded;
            }
            if (funct == kFnDext) {
                // In this format bits 15:11 are MSBD and bits 10:6 are LSB.
                // The generic rd/sa fields already contain those values;
                // DEXT's architectural destination is RT. All five-bit
                // encodings satisfy pos < 32, size in 1..32 and pos+size<=63.
                decoded.op = Mips64Op::Dext;
                decoded.valid = true;
                return decoded;
            }
            if (isKnownSpecial3Function(funct)) {
                return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                            "valid MIPS64r2 SPECIAL3 instruction outside the implemented subset");
            }
            return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                        "reserved SPECIAL3 function encoding");
        }
        case kOpRegimm: {
            Mips64Op mapped = Mips64Op::Invalid;
            switch (decoded.rt) {
                case kRiBltz: mapped = Mips64Op::Bltz; break;
                case kRiBgez: mapped = Mips64Op::Bgez; break;
                case kRiBltzl: mapped = Mips64Op::Bltzl; break;
                case kRiBgezl: mapped = Mips64Op::Bgezl; break;
                case kRiBltzal: mapped = Mips64Op::Bltzal; break;
                case kRiBgezal: mapped = Mips64Op::Bgezal; break;
                case kRiBltzall: mapped = Mips64Op::Bltzall; break;
                case kRiBgezall: mapped = Mips64Op::Bgezall; break;
                case kRiBposge32:
                case kRiBposge32l:
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "valid MIPS64 REGIMM encoding outside the implemented subset");
                default: break;
            }
            if (mapped != Mips64Op::Invalid) {
                decoded.op = mapped;
                decoded.valid = true;
                return decoded;
            }
            return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                        "reserved REGIMM rt encoding");
        }
        case kOpCop0: {
            if (decoded.rs == kC0Mfmc0) {
                // MIPS64 Release 2 DI/EI use MFMC0, rd=Status, sa=0,
                // reserved bits [4:0]=0, and bit 5 to select the operation.
                // rt is the freely selected destination register.
                if (decoded.rd == kCp0RegStatus && decoded.sa == 0 &&
                    (word & 0x1FU) == 0) {
                    decoded.op = ((word >> 5) & 1U) == 0
                        ? Mips64Op::Di : Mips64Op::Ei;
                    decoded.valid = true;
                    return decoded;
                }
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "reserved MFMC0 encoding");
            }
            // MFC0/DMFC0/MTC0/DMTC0: bits 10:3 must be zero; sel in bits 2:0.
            if (decoded.rs == kC0Mfc0 || decoded.rs == kC0Dmfc0 ||
                decoded.rs == kC0Mtc0 || decoded.rs == kC0Dmtc0) {
                if (((word >> 3) & 0xFFU) != 0) {
                    return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                "COP0 move with nonzero reserved bits");
                }
                decoded.op = (decoded.rs == kC0Mfc0)    ? Mips64Op::Mfc0
                             : (decoded.rs == kC0Dmfc0) ? Mips64Op::Dmfc0
                             : (decoded.rs == kC0Mtc0)  ? Mips64Op::Mtc0
                                                       : Mips64Op::Dmtc0;
                decoded.valid = true;
                return decoded;
            }
            if (decoded.rs == kC0Func) {
                const uint8_t funct = static_cast<uint8_t>(word & 0x3F);
                // ERET = 0x42000018 exactly: COP0/CO class, funct 0x18 with
                // rt, rd and sa (bits 10:6) zero. Note bits 5:3 are part of
                // the funct field itself and must NOT be masked here.
                if (funct == kC0FnEret && decoded.rt == 0 && decoded.rd == 0 &&
                    decoded.sa == 0) {
                    decoded.op = Mips64Op::Eret;
                    decoded.valid = true;
                    return decoded;
                }
                // TLB management: exact encodings TLBR/TLBWI/TLBWR/TLBP with
                // rt, rd and sa zero (0x42000001/02/06/08). Malformed
                // variants are reserved; other CO functions are valid but
                // unimplemented (e.g. WAIT, DERET).
                Mips64Op tlbOp = Mips64Op::Invalid;
                switch (funct) {
                    case kC0FnTlbr: tlbOp = Mips64Op::Tlbr; break;
                    case kC0FnTlbwi: tlbOp = Mips64Op::Tlbwi; break;
                    case kC0FnTlbwr: tlbOp = Mips64Op::Tlbwr; break;
                    case kC0FnTlbp: tlbOp = Mips64Op::Tlbp; break;
                    default: break;
                }
                if (tlbOp != Mips64Op::Invalid) {
                    if (decoded.rt == 0 && decoded.rd == 0 && decoded.sa == 0) {
                        decoded.op = tlbOp;
                        decoded.valid = true;
                        return decoded;
                    }
                    return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                "malformed TLB instruction encoding");
                }
                if (funct == kC0FnEret) {
                    return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                                "malformed ERET encoding");
                }
                // DERET (0x1F) and WAIT (0x20) are valid MIPS64r2 COP0
                // functions outside the implemented subset; every other
                // unclaimed CO funct is a reserved encoding (-> RI entry).
                if (funct == 0x1FU || funct == 0x20U) {
                    return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                                "valid MIPS64 COP0 function outside the implemented subset");
                }
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "reserved COP0 function encoding");
            }
            return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                        "reserved COP0 rs encoding");
        }
        case kOpJ: decoded.op = Mips64Op::J; break;
        case kOpJal: decoded.op = Mips64Op::Jal; break;
        case kOpBeq: decoded.op = Mips64Op::Beq; break;
        case kOpBne: decoded.op = Mips64Op::Bne; break;
        case kOpBlez:
            if (decoded.rt != 0) {
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "BLEZ with nonzero rt field");
            }
            decoded.op = Mips64Op::Blez;
            break;
        case kOpBgtz:
            if (decoded.rt != 0) {
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "BGTZ with nonzero rt field");
            }
            decoded.op = Mips64Op::Bgtz;
            break;
        case kOpBlezl:
            if (decoded.rt != 0) {
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "BLEZL with nonzero rt field");
            }
            decoded.op = Mips64Op::Blezl;
            break;
        case kOpBgtzl:
            if (decoded.rt != 0) {
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "BGTZL with nonzero rt field");
            }
            decoded.op = Mips64Op::Bgtzl;
            break;
        case kOpAddi: decoded.op = Mips64Op::Addi; break;
        case kOpAddiu: decoded.op = Mips64Op::Addiu; break;
        case kOpSlti: decoded.op = Mips64Op::Slti; break;
        case kOpSltiu: decoded.op = Mips64Op::Sltiu; break;
        case kOpAndi: decoded.op = Mips64Op::Andi; break;
        case kOpOri: decoded.op = Mips64Op::Ori; break;
        case kOpXori: decoded.op = Mips64Op::Xori; break;
        case kOpLui: decoded.op = Mips64Op::Lui; break;
        case kOpDaddi: decoded.op = Mips64Op::Daddi; break;
        case kOpDaddiu: decoded.op = Mips64Op::Daddiu; break;
        case kOpLb: decoded.op = Mips64Op::Lb; break;
        case kOpLh: decoded.op = Mips64Op::Lh; break;
        case kOpLw: decoded.op = Mips64Op::Lw; break;
        case kOpLbu: decoded.op = Mips64Op::Lbu; break;
        case kOpLhu: decoded.op = Mips64Op::Lhu; break;
        case kOpLwu: decoded.op = Mips64Op::Lwu; break;
        case kOpSb: decoded.op = Mips64Op::Sb; break;
        case kOpSh: decoded.op = Mips64Op::Sh; break;
        case kOpSw: decoded.op = Mips64Op::Sw; break;
        case kOpLl: decoded.op = Mips64Op::Ll; break;
        case kOpLwc2:
            return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                        "LWC2 requires unsupported COP2 load support");
        case kOpLld: decoded.op = Mips64Op::Lld; break;
        case kOpLd: decoded.op = Mips64Op::Ld; break;
        case kOpSc: decoded.op = Mips64Op::Sc; break;
        case kOpScd: decoded.op = Mips64Op::Scd; break;
        case kOpSd: decoded.op = Mips64Op::Sd; break;
        default:
            if (isReservedPrimaryOpcode(op)) {
                return fail(Mips64Op::Invalid, Mips64Fault::ReservedInstruction,
                            "reserved primary opcode encoding");
            }
            return fail(Mips64Op::Invalid, Mips64Fault::UnsupportedInstruction,
                        "valid MIPS64 opcode outside the implemented subset");
    }

    decoded.valid = true;
    return decoded;
}

// ============================================================================
// CPU core
// ============================================================================

Mips64Cpu::Mips64Cpu(Mips64Endianness endianness) : endianness_(endianness) { reset(); }

void Mips64Cpu::configureEndianness(Mips64Endianness endianness) {
    endianness_ = endianness;
    reset();
}

bool Mips64Cpu::faultEntersException(Mips64Fault fault) {
    switch (fault) {
        // Synchronous exceptions taken through enterException(): the guest
        // continues at the architectural vector.
        case Mips64Fault::MisalignedFetch:
        case Mips64Fault::MemoryFaultFetch:
        case Mips64Fault::ReservedInstruction:
        case Mips64Fault::MisalignedLoad:
        case Mips64Fault::MisalignedStore:
        case Mips64Fault::MemoryFaultLoad:
        case Mips64Fault::MemoryFaultStore:
        case Mips64Fault::SyscallTrap:
        case Mips64Fault::BreakTrap:
        case Mips64Fault::TrapException:
        case Mips64Fault::OverflowTrap:
        case Mips64Fault::PrivilegeViolation:
        case Mips64Fault::AddressErrorFetch:
        case Mips64Fault::AddressErrorLoad:
        case Mips64Fault::AddressErrorStore:
        case Mips64Fault::TlbRefillFetch:
        case Mips64Fault::TlbRefillLoad:
        case Mips64Fault::TlbRefillStore:
        case Mips64Fault::TlbInvalidFetch:
        case Mips64Fault::TlbInvalidLoad:
        case Mips64Fault::TlbInvalidStore:
        case Mips64Fault::TlbModified:
            return true;
        // Unsupported or invalid-for-this-core conditions fail without any
        // exception entry and must be treated as emulator errors.
        case Mips64Fault::None:
        case Mips64Fault::UnsupportedInstruction:
        case Mips64Fault::BranchInDelaySlot:
        case Mips64Fault::MisalignedBranchTarget:
        case Mips64Fault::Cp0Violation:
        default:
            return false;
    }
}

void Mips64Cpu::reset() {
    gpr_.fill(0);
    pc_ = kResetPc;
    hi_ = 0;
    lo_ = 0;
    delayArmed_ = false;
    delayTarget_ = 0;
    delayBranch_ = 0;
    status_ = kStatusReset;
    cause_ = 0;
    hardwareInterruptLines_ = 0;
    epc_ = 0;
    errorEpc_ = 0;
    badVAddr_ = 0;
    ebase_ = kEBaseReset;
    count_ = 0;
    compare_ = 0;
    // MIPS64-3 TLB state: deterministic power-on state with every entry
    // invalid (a real JTLB powers up without valid mappings).
    index_ = 0;
    random_ = kTlbEntries - 1;
    entryHi_ = 0;
    entryLo0_ = 0;
    entryLo1_ = 0;
    pageMask_ = 0;
    wired_ = 0;
    context_ = 0;
    xcontext_ = 0;
    tlb_.fill(Mips64TlbEntry{});
    reservation_ = Mips64ReservationState{};
    clearFault();
}

void Mips64Cpu::setHardwareInterruptLine(unsigned line, bool asserted) noexcept {
    if (line >= 6) return;
    const uint8_t mask = static_cast<uint8_t>(1U << line);
    if (asserted) hardwareInterruptLines_ |= mask;
    else hardwareInterruptLines_ &= static_cast<uint8_t>(~mask);
}

bool Mips64Cpu::hardwareInterruptLine(unsigned line) const noexcept {
    return line < 6 && (hardwareInterruptLines_ & static_cast<uint8_t>(1U << line)) != 0;
}

uint64_t Mips64Cpu::hardwareInterruptCauseBits() const noexcept {
    uint64_t bits = 0;
    for (unsigned line = 0; line < 6; ++line) {
        if (hardwareInterruptLine(line)) bits |= uint64_t{1} << (10 + line);
    }
    return bits;
}

uint64_t Mips64Cpu::readGpr(unsigned index) const {
    if (index >= kNumGpr) {
        return 0;
    }
    if (index == kZeroReg) {
        return 0;
    }
    return gpr_[index];
}

bool Mips64Cpu::writeGpr(unsigned index, uint64_t value) {
    if (index >= kNumGpr) {
        return false;
    }
    if (index == kZeroReg) {
        return true;  // writes to $zero are silently discarded
    }
    gpr_[index] = value;
    return true;
}

uint64_t Mips64Cpu::exceptionVectorFor(bool bev, uint64_t ebase, uint64_t offset) {
    if (bev) {
        return kVectorBootBase + offset;
    }
    const uint32_t base =
        static_cast<uint32_t>((ebase & kEBaseWritableMask) | (offset & 0xFFFU));
    return signExtend32(base);
}

uint64_t Mips64Cpu::exceptionVector() const {
    return exceptionVectorFor((status_ & kStatusBitBev) != 0, ebase_,
                              kVectorOffsetGeneral);
}

namespace {

struct SegmentRange {
    uint64_t first;
    uint64_t last;
    Mips64Segment segment;
};

Mips64Segment classifySegment(uint64_t va) {
    // Architectural ranges are intentionally explicit: addresses in the
    // gaps between the SEGBITS-limited extended segments remain invalid.
    static constexpr SegmentRange ranges[] = {
        {0x0000000000000000ULL, kKusegEnd, Mips64Segment::CompatibilityUseg},
        {kXusegBase, kXusegEnd, Mips64Segment::ExtendedUseg},
        {kXssegBase, kXssegEnd, Mips64Segment::ExtendedSseg},
        {0x8000000000000000ULL, 0xBFFFFFFFFFFFFFFFULL, Mips64Segment::Xkphys},
        {kXksegBase, kXksegEnd, Mips64Segment::ExtendedKseg},
        {kCKSeg0Base, kCKSeg0End, Mips64Segment::Ckseg0},
        {kCKSeg1Base, kCKSeg1End, Mips64Segment::Ckseg1},
        {kCKSsegBase, kCKSsegEnd, Mips64Segment::Cksseg},
        {kCKSeg3Base, kCKSeg3End, Mips64Segment::Ckseg3},
    };
    for (const SegmentRange& range : ranges) {
        if (va >= range.first && va <= range.last) {
            return range.segment;
        }
    }
    return Mips64Segment::Invalid;
}

bool segmentUsesXtlb(Mips64Segment segment, uint64_t status) {
    switch (segment) {
        case Mips64Segment::CompatibilityUseg:
        case Mips64Segment::ExtendedUseg:
            return (status & kStatusBitUx) != 0;
        case Mips64Segment::ExtendedSseg:
            return (status & kStatusBitSx) != 0;
        case Mips64Segment::ExtendedKseg:
            return (status & kStatusBitKx) != 0;
        case Mips64Segment::Cksseg:
        case Mips64Segment::Ckseg3:
            // The compatibility-segment refill rule is selected by KX in
            // PRA Table 4-2 even though the compatibility segment itself is
            // enabled independently of KX.
            return (status & kStatusBitKx) != 0;
        default:
            return false;
    }
}

Mips64Probe addressError(Mips64Access access, Mips64Segment segment) {
    Mips64Probe result;
    result.segment = segment;
    if (access == Mips64Access::Fetch) {
        result.fault = Mips64Fault::AddressErrorFetch;
        result.code = Mips64ExcCode::AdEL;
    } else if (access == Mips64Access::Store) {
        result.fault = Mips64Fault::AddressErrorStore;
        result.code = Mips64ExcCode::AdES;
    } else {
        result.fault = Mips64Fault::AddressErrorLoad;
        result.code = Mips64ExcCode::AdEL;
    }
    return result;
}

}  // namespace

uint64_t Mips64Cpu::refillVector(uint64_t faultVa) const {
    const uint64_t offset = segmentUsesXtlb(classifySegment(faultVa), status_)
                                ? kVectorOffsetXtlb
                                : kVectorOffsetRefill;
    return exceptionVectorFor((status_ & kStatusBitBev) != 0, ebase_, offset);
}

void Mips64Cpu::setFault(Mips64Fault fault, const std::string& message) {
    fault_ = fault;
    lastError_ = message;
}

void Mips64Cpu::clearFault() {
    fault_ = Mips64Fault::None;
    lastError_.clear();
}

void Mips64Cpu::enterException(Mips64ExcCode code, Mips64Fault fault,
                               const std::string& message, uint64_t faultPc,
                               bool inDelaySlot, uint64_t branchPc, uint64_t vector) {
    // Cause.ExcCode and Cause.BD are updated on every exception entry,
    // including nested entries taken while Status.EXL is already set.
    cause_ = (cause_ & ~kCauseExcCodeMask) |
             ((static_cast<uint64_t>(code) << kCauseExcCodeShift) & kCauseExcCodeMask);
    if (inDelaySlot) {
        cause_ |= kCauseBitBd;
    } else {
        cause_ &= ~kCauseBitBd;
    }
    // EPC captures the restart address only for the outermost exception;
    // a nested entry (EXL already set) must not clobber the outer EPC.
    const bool nested = (status_ & kStatusBitExl) != 0;
    if (!nested) {
        epc_ = inDelaySlot ? branchPc : faultPc;
        status_ |= kStatusBitExl;
    }
    // Any pending delay-slot transfer is cancelled: execution resumes in
    // the handler, and ERET returns to EPC.
    delayArmed_ = false;
    delayTarget_ = 0;
    delayBranch_ = 0;
    pc_ = vector;
    setFault(fault, message);
}

void Mips64Cpu::raiseException(Mips64ExcCode code, Mips64Fault fault,
                               const std::string& message, uint64_t faultPc,
                               bool inDelaySlot, uint64_t branchPc,
                               bool hasBadVAddr, uint64_t badVAddrValue) {
    if (hasBadVAddr) {
        badVAddr_ = badVAddrValue;
    }
    enterException(code, fault, message, faultPc, inDelaySlot, branchPc,
                   exceptionVector());
}

void Mips64Cpu::raiseTlbException(Mips64ExcCode code, Mips64Fault fault,
                                  const std::string& message, uint64_t faultPc,
                                  bool inDelaySlot, uint64_t branchPc,
                                  uint64_t faultVa, bool isRefill) {
    // TLB Refill/Invalid/Modified update BadVAddr, Context.BadVPN2,
    // XContext.R/BadVPN2 and EntryHi.VPN2 (ASID preserved) on every entry,
    // including nested entries.
    badVAddr_ = faultVa;
    context_ = (context_ & static_cast<uint32_t>(kContextWritableMask)) |
               (static_cast<uint32_t>((faultVa >> 23) & 0x1FFU) << 23);
    const uint64_t r = (faultVa >> 62) & 0x3ULL;
    const uint64_t badVpn2 = (faultVa & kEntryHiVpn2Mask) >> 13;
    xcontext_ = (xcontext_ & kXContextPteBaseMask) | (r << 31) |
                (badVpn2 << 4);
    entryHi_ = (entryHi_ & kEntryHiAsidMask) |
               (faultVa & (kEntryHiRegionMask | kEntryHiVpn2Mask));
    const bool exlBefore = (status_ & kStatusBitExl) != 0;
    const uint64_t vector =
        (isRefill && !exlBefore) ? refillVector(faultVa) : exceptionVector();
    enterException(code, fault, message, faultPc, inDelaySlot, branchPc, vector);
}

void Mips64Cpu::raiseProbe(const Mips64Probe& probe, uint64_t faultPc,
                           bool inDelaySlot, uint64_t branchPc, uint64_t faultVa) {
    if (probe.isRefill) {
        raiseTlbException(probe.code, probe.fault, "TLB refill: no matching entry",
                          faultPc, inDelaySlot, branchPc, faultVa, true);
        return;
    }
    switch (probe.fault) {
        case Mips64Fault::TlbInvalidFetch:
        case Mips64Fault::TlbInvalidLoad:
        case Mips64Fault::TlbInvalidStore:
            raiseTlbException(probe.code, probe.fault, "TLB invalid: matching entry not valid",
                              faultPc, inDelaySlot, branchPc, faultVa, false);
            return;
        case Mips64Fault::TlbModified:
            raiseTlbException(probe.code, probe.fault,
                              "TLB modified: store to valid non-dirty mapping",
                              faultPc, inDelaySlot, branchPc, faultVa, false);
            return;
        default:
            break;
    }
    const bool isStore = probe.fault == Mips64Fault::AddressErrorStore;
    raiseException(probe.code, probe.fault, "address error: illegal virtual address access",
                   faultPc, inDelaySlot, branchPc, true, faultVa);
    (void)isStore;
}

bool Mips64Cpu::requireKernel(uint64_t address, bool inDelaySlot, uint64_t branchPc,
                              const char* what) {
    if (isKernelMode()) {
        return true;
    }
    std::string message = std::string("privileged operation in supervisor/user mode: ") + what;
    raiseException(Mips64ExcCode::RI, Mips64Fault::PrivilegeViolation, message,
                   address, inDelaySlot, branchPc, false, 0);
    return false;
}

bool Mips64Cpu::readCp0(unsigned rd, unsigned sel, uint64_t& out) const {
    if (rd == kCp0RegSRSCtl && sel == kCp0SelSRSCtl) {
        // HSS=0 reports only the ordinary GPR set. This CPU has no shadow
        // bank state, so every implemented SRSCtl field reads as zero.
        out = kMips64SrscTlNoShadowBanks;
        return true;
    }
    if (rd == kCp0RegPRId && sel == kCp0SelPRId) {
        // PRId is immutable CPU-model identity and is deliberately not part
        // of the serialized mutable architectural state.
        out = kMips64CpuPrId;
        return true;
    }
    if (rd == kCp0RegConfig && sel == kCp0SelConfig0) {
        // Config0 is a 32-bit, read-only capability report derived from the
        // configured CPU profile. Config0.M is backed by Config1 below.
        out = mips64Config0(endianness_);
        return true;
    }
    if (rd == kCp0RegConfig && sel == kCp0SelConfig1) {
        out = mips64Config1();
        return true;
    }
    if (rd == kCp0RegConfig && sel == kCp0SelConfig2) {
        out = mips64Config2();
        return true;
    }
    if (rd == kCp0RegIndex && sel == kCp0SelIndex) {
        out = index_ & kIndexWritableMask;
        return true;
    }
    if (rd == kCp0RegRandom && sel == kCp0SelRandom) {
        out = random_;
        return true;
    }
    if (rd == kCp0RegEntryLo0 && sel == kCp0SelEntryLo0) {
        out = entryLo0_;
        return true;
    }
    if (rd == kCp0RegEntryLo1 && sel == kCp0SelEntryLo1) {
        out = entryLo1_;
        return true;
    }
    if (rd == kCp0RegContext && sel == kCp0SelContext) {
        out = context_;
        return true;
    }
    if (rd == kCp0RegPageMask && sel == kCp0SelPageMask) {
        out = pageMask_;
        return true;
    }
    if (rd == kCp0RegWired && sel == kCp0SelWired) {
        out = wired_;
        return true;
    }
    if (rd == kCp0RegEntryHi && sel == kCp0SelEntryHi) {
        out = entryHi_;
        return true;
    }
    if (rd == kCp0RegXContext && sel == kCp0SelXContext) {
        out = xcontext_;
        return true;
    }
    if (rd == kCp0RegStatus && sel == kCp0SelStatus) {
        out = status_ & kStatusWritableMask;
        return true;
    }
    if (rd == kCp0RegCause && sel == kCp0SelCause) {
        out = (cause_ | hardwareInterruptCauseBits()) & kCauseImplementedMask;
        return true;
    }
    if (rd == kCp0RegEpc && sel == kCp0SelEpc) {
        out = epc_;
        return true;
    }
    if (rd == kCp0RegErrorEpc && sel == kCp0SelErrorEpc) {
        out = errorEpc_;
        return true;
    }
    if (rd == kCp0RegBadVAddr && sel == kCp0SelBadVAddr) {
        out = badVAddr_;
        return true;
    }
    if (rd == kCp0RegEBase && sel == kCp0SelEBase) {
        out = ebase_ & kEBaseWritableMask;
        return true;
    }
    if (rd == kCp0RegCount && sel == kCp0SelCount) {
        out = count_ & 0xFFFFFFFFULL;
        return true;
    }
    if (rd == kCp0RegCompare && sel == kCp0SelCompare) {
        out = compare_ & 0xFFFFFFFFULL;
        return true;
    }
    return false;
}

bool Mips64Cpu::writeCp0(unsigned rd, unsigned sel, uint64_t value) {
    if (rd == kCp0RegSRSCtl && sel == kCp0SelSRSCtl) {
        // With HSS=0 only zero is architecturally defined for CSS, PSS, and
        // ESS; EICSS and reserved fields are also zero. Accept the legal
        // no-op write and deterministically reject writes that request an
        // unimplemented shadow set. No shadow state is serialized.
        return value == kMips64SrscTlNoShadowBanks;
    }
    if (rd == kCp0RegIndex && sel == kCp0SelIndex) {
        index_ = value & kIndexWritableMask;
        return true;
    }
    if (rd == kCp0RegRandom && sel == kCp0SelRandom) {
        // Random is read-only; writes are accepted and ignored.
        return true;
    }
    if (rd == kCp0RegEntryLo0 && sel == kCp0SelEntryLo0) {
        entryLo0_ = static_cast<uint32_t>(value & kEntryLoWritableMask);
        return true;
    }
    if (rd == kCp0RegEntryLo1 && sel == kCp0SelEntryLo1) {
        entryLo1_ = static_cast<uint32_t>(value & kEntryLoWritableMask);
        return true;
    }
    if (rd == kCp0RegContext && sel == kCp0SelContext) {
        // Only the PTEBase field (bits 22:4) is software-writable;
        // BadVPN2 (bits 31:23) is written by hardware on TLB exceptions.
        context_ = (context_ & ~static_cast<uint32_t>(kContextWritableMask)) |
                   (static_cast<uint32_t>(value) &
                    static_cast<uint32_t>(kContextWritableMask));
        return true;
    }
    if (rd == kCp0RegPageMask && sel == kCp0SelPageMask) {
        pageMask_ = static_cast<uint32_t>(value & kPageMaskWritableMask);
        return true;
    }
    if (rd == kCp0RegWired && sel == kCp0SelWired) {
        uint64_t wired = value & 0x1FULL;
        if (wired > kTlbMaxWired) {
            wired = kTlbMaxWired;  // deterministic clamp
        }
        wired_ = wired;
        // Keep Random inside [Wired, N): deterministic re-seed when the
        // range moved above the current Random value.
        if (random_ < wired_ && wired_ < kTlbEntries) {
            random_ = kTlbEntries - 1;
        }
        return true;
    }
    if (rd == kCp0RegEntryHi && sel == kCp0SelEntryHi) {
        entryHi_ = value & kEntryHiWritableMask;
        return true;
    }
    if (rd == kCp0RegXContext && sel == kCp0SelXContext) {
        // Only the PTEBase field (bits 63:33 for SEGBITS=40) is writable.
        xcontext_ = (xcontext_ & ~kXContextPteBaseMask) | (value & kXContextPteBaseMask);
        return true;
    }
    if (rd == kCp0RegStatus && sel == kCp0SelStatus) {
        status_ = (status_ & ~kStatusWritableMask) | (value & kStatusWritableMask);
        return true;
    }
    if (rd == kCp0RegCause && sel == kCp0SelCause) {
        // Only IP[1:0], DC and IV are software-writable; TI, IP7, BD and
        // ExcCode remain under core control and are preserved here.
        cause_ = (cause_ & ~kCauseSoftwareWritableMask) |
                 (value & kCauseSoftwareWritableMask);
        return true;
    }
    if (rd == kCp0RegEpc && sel == kCp0SelEpc) {
        epc_ = value;
        return true;
    }
    if (rd == kCp0RegErrorEpc && sel == kCp0SelErrorEpc) {
        errorEpc_ = value;
        return true;
    }
    if (rd == kCp0RegBadVAddr && sel == kCp0SelBadVAddr) {
        badVAddr_ = value;
        return true;
    }
    if (rd == kCp0RegEBase && sel == kCp0SelEBase) {
        ebase_ = value & kEBaseWritableMask;
        return true;
    }
    if (rd == kCp0RegCount && sel == kCp0SelCount) {
        count_ = value & 0xFFFFFFFFULL;
        return true;
    }
    if (rd == kCp0RegCompare && sel == kCp0SelCompare) {
        compare_ = value & 0xFFFFFFFFULL;
        // Writing Compare acknowledges/clears the timer interrupt.
        cause_ &= ~(kCauseBitTi | kCauseIp7Bit);
        return true;
    }
    return false;
}

bool Mips64Cpu::tlbMatch(const Mips64TlbEntry& entry, uint64_t vpn2,
                         uint8_t asid) const {
    if (entry.badMask) {
        return false;  // unsupported PageMask: deterministic never-match
    }
    if (!entry.g && entry.asid != asid) {
        return false;
    }
    return ((entry.vpn2 ^ vpn2) & ~static_cast<uint64_t>(entry.mask)) == 0;
}

int Mips64Cpu::tlbProbe(uint64_t vpn2, uint8_t asid) const {
    // Multiple matching entries are architecturally UNPREDICTABLE (TLB
    // shutdown); this core deterministically reports the lowest index.
    for (unsigned i = 0; i < kTlbEntries; ++i) {
        if (tlbMatch(tlb_[i], vpn2, asid)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Mips64Cpu::tlbEntry(unsigned index, Mips64TlbEntry& out) const {
    if (index >= kTlbEntries) {
        return false;
    }
    out = tlb_[index];
    return true;
}

Mips64Probe Mips64Cpu::probeAddress(uint64_t va, Mips64Access access) const {
    const Mips64Segment segment = classifySegment(va);
    if (segment == Mips64Segment::Invalid) {
        return addressError(access, segment);
    }
    const bool kernel = isKernelMode();
    const bool supervisor = isSupervisorMode();
    bool allowed = false;
    switch (segment) {
        case Mips64Segment::CompatibilityUseg:
        case Mips64Segment::ExtendedUseg:
            allowed = true;
            break;
        case Mips64Segment::ExtendedSseg:
        case Mips64Segment::Cksseg:
            allowed = supervisor || kernel;
            break;
        case Mips64Segment::ExtendedKseg:
        case Mips64Segment::Xkphys:
        case Mips64Segment::Ckseg0:
        case Mips64Segment::Ckseg1:
        case Mips64Segment::Ckseg3:
            allowed = kernel;
            break;
        case Mips64Segment::Invalid:
            break;
    }
    if (!allowed) {
        return addressError(access, segment);
    }

    const uint64_t requiredEnable =
        segment == Mips64Segment::ExtendedUseg ? kStatusBitUx :
        segment == Mips64Segment::ExtendedSseg ? kStatusBitSx :
        (segment == Mips64Segment::ExtendedKseg || segment == Mips64Segment::Xkphys)
            ? kStatusBitKx : 0ULL;
    if (requiredEnable != 0 && (status_ & requiredEnable) == 0) {
        return addressError(access, segment);
    }

    Mips64Probe result;
    result.segment = segment;
    result.useXtlbVector = segmentUsesXtlb(segment, status_);

    // With ERL set, the compatibility kuseg window is unmapped and uncached.
    // This is the recovery mapping defined by PRA 4.8.
    if (segment == Mips64Segment::CompatibilityUseg && statusErl()) {
        result.ok = true;
        result.phys = va;
        result.cacheAttribute = 2;
        return result;
    }

    if (segment == Mips64Segment::Ckseg0 || segment == Mips64Segment::Ckseg1) {
        result.ok = true;
        result.phys = va & kDirectMapMask;
        result.cacheAttribute = segment == Mips64Segment::Ckseg1
            ? 2 : kMaltaKseg0CacheAttribute;
        return result;
    }

    if (segment == Mips64Segment::Xkphys) {
        const uint64_t cca = (va >> 59) & 0x7ULL;
        const uint64_t reservedMask = ((1ULL << 59) - 1ULL) & ~kPhysicalAddressMask;
        // Encodings 2 (uncached) and 3 (cacheable) are mandatory. This
        // implementation does not provide the optional historical encodings.
        if ((va & reservedMask) != 0 || (cca != 2 && cca != 3)) {
            return addressError(access, segment);
        }
        result.ok = true;
        result.phys = va & kPhysicalAddressMask;
        result.cacheAttribute = static_cast<uint8_t>(cca);
        return result;
    }

    // The low compatibility kuseg remains mapped with UX=0. With ERL=1 it
    // returned above through the unmapped compatibility recovery window.
    // Extended kuseg and xsseg/xkseg accesses require their respective enable.
    const uint64_t vpn2 = (va >> 13) & kTlbVpn2Mask;
    const uint8_t asid = static_cast<uint8_t>(entryHi_ & kEntryHiAsidMask);
    const int hit = tlbProbe(vpn2, asid);
    if (hit < 0) {
        result.isRefill = true;
        if (access == Mips64Access::Fetch) {
            result.fault = Mips64Fault::TlbRefillFetch;
            result.code = Mips64ExcCode::TLBL;
        } else if (access == Mips64Access::Store) {
            result.fault = Mips64Fault::TlbRefillStore;
            result.code = Mips64ExcCode::TLBS;
        } else {
            result.fault = Mips64Fault::TlbRefillLoad;
            result.code = Mips64ExcCode::TLBL;
        }
        return result;
    }
    const Mips64TlbEntry& entry = tlb_[static_cast<unsigned>(hit)];
    const uint64_t pageSize = 4096ULL * (static_cast<uint64_t>(entry.mask) + 1ULL);
    const bool odd = (va & pageSize) != 0;
    const bool valid = odd ? entry.v1 : entry.v0;
    const bool dirty = odd ? entry.d1 : entry.d0;
    if (!valid) {
        result.ok = false;
        result.isRefill = false;
        result.code = access == Mips64Access::Store ? Mips64ExcCode::TLBS
                                                    : Mips64ExcCode::TLBL;
        if (access == Mips64Access::Fetch) {
            result.fault = Mips64Fault::TlbInvalidFetch;
        } else if (access == Mips64Access::Store) {
            result.fault = Mips64Fault::TlbInvalidStore;
        } else {
            result.fault = Mips64Fault::TlbInvalidLoad;
        }
        return result;
    }
    if (access == Mips64Access::Store && !dirty) {
        result.isRefill = false;
        result.code = Mips64ExcCode::Mod;
        result.fault = Mips64Fault::TlbModified;
        return result;
    }
    // PFN low bits covered by the PageMask are ignored (deterministic).
    const uint32_t pfn = odd ? entry.pfn1 : entry.pfn0;
    const uint32_t pfnEffective =
        pfn & (~static_cast<uint32_t>(entry.mask) & kEntryLoPfnMask);
    const uint64_t offset = va & (pageSize - 1ULL);
    result.ok = true;
    result.phys = (static_cast<uint64_t>(pfnEffective) << 12) | offset;
    result.cacheAttribute = odd ? entry.c1 : entry.c0;
    return result;
}

void Mips64Cpu::multiplyU64(uint64_t a, uint64_t b, uint64_t& hi, uint64_t& lo) {
    // Four 32x32 -> 64 partial products combined with wraparound unsigned
    // arithmetic only, so this is portable (no __int128) and has no UB.
    const uint64_t a0 = a & 0xFFFFFFFFULL;
    const uint64_t a1 = a >> 32;
    const uint64_t b0 = b & 0xFFFFFFFFULL;
    const uint64_t b1 = b >> 32;
    const uint64_t p0 = a0 * b0;
    const uint64_t p1 = a0 * b1;
    const uint64_t p2 = a1 * b0;
    const uint64_t p3 = a1 * b1;
    const uint64_t mid = (p0 >> 32) + (p1 & 0xFFFFFFFFULL) + (p2 & 0xFFFFFFFFULL);
    lo = (p0 & 0xFFFFFFFFULL) | (mid << 32);
    hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
}

namespace {

// Raw physical-memory read with explicit error capture (no CPU state change).
bool readPhysical(ia64::IMemory& memory, uint64_t phys, uint8_t* dest, std::size_t size,
                  std::string& error) {
    try {
        memory.Read(phys, dest, size);
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    } catch (...) {
        error = "unknown error";
        return false;
    }
    return true;
}

bool writePhysical(ia64::IMemory& memory, uint64_t phys, const uint8_t* src,
                   std::size_t size, std::string& error) {
    try {
        memory.Write(phys, src, size);
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    } catch (...) {
        error = "unknown error";
        return false;
    }
    return true;
}

}  // namespace

bool Mips64Cpu::fetchWord(ia64::IMemory& memory, uint64_t address, uint32_t& out) {
    // Side-effect-free fetch for decode/disassembly paths: translates the
    // virtual address but records failures without entering exceptions.
    if ((address & 0x3ULL) != 0) {
        setFault(Mips64Fault::MisalignedFetch, "instruction fetch from misaligned address");
        return false;
    }
    const Mips64Probe probe = probeAddress(address, Mips64Access::Fetch);
    if (!probe.ok) {
        setFault(probe.fault, "instruction fetch address translation failed");
        return false;
    }
    uint8_t bytes[kInstructionSize] = {0, 0, 0, 0};
    std::string error;
    if (!readPhysical(memory, probe.phys, bytes, kInstructionSize, error)) {
        setFault(Mips64Fault::MemoryFaultFetch,
                 std::string("instruction fetch rejected by memory: ") + error);
        return false;
    }
    out = static_cast<uint32_t>(assembleBytes(bytes, kInstructionSize, isLittleEndian()));
    return true;
}

Mips64Decoded Mips64Cpu::decodeAt(ia64::IMemory& memory, uint64_t address) {
    clearFault();
    uint32_t word = 0;
    if (!fetchWord(memory, address, word)) {
        Mips64Decoded decoded;
        decoded.raw = 0;
        decoded.valid = false;
        decoded.fault = fault_;
        decoded.error = lastError_;
        return decoded;
    }
    Mips64Decoded decoded = decodeInstruction(word);
    if (!decoded.valid) {
        setFault(decoded.fault, decoded.error);
    }
    return decoded;
}

Mips64StepResult Mips64Cpu::executeDecoded(ia64::IMemory& memory,
                                           const Mips64Decoded& decoded,
                                           uint64_t address) {
    clearFault();
    if (!decoded.valid) {
        const Mips64Fault fault =
            decoded.fault == Mips64Fault::None ? Mips64Fault::ReservedInstruction : decoded.fault;
        std::string message = decoded.error.empty() ? "invalid instruction encoding" : decoded.error;
        if (fault == Mips64Fault::ReservedInstruction) {
            // Genuine reserved encodings raise the RI exception.
            const bool inDelay = delayArmed_;
            const uint64_t branchPc = delayBranch_;
            raiseException(Mips64ExcCode::RI, fault, message, address, inDelay, branchPc,
                           false, 0);
            return Mips64StepResult::Fault;
        }
        // Valid-but-unimplemented encodings fail explicitly with no
        // exception entry; they are never treated as NOPs.
        setFault(fault, message);
        return Mips64StepResult::Fault;
    }

    const bool wasDelaySlot = delayArmed_;
    const uint64_t branchPc = delayBranch_;
    const bool isControlFlow =
        decoded.op == Mips64Op::Beq || decoded.op == Mips64Op::Bne ||
        decoded.op == Mips64Op::J || decoded.op == Mips64Op::Jal ||
        decoded.op == Mips64Op::Jr || decoded.op == Mips64Op::Jalr ||
        decoded.op == Mips64Op::JrHb || decoded.op == Mips64Op::JalrHb ||
        decoded.op == Mips64Op::Bltz || decoded.op == Mips64Op::Bgez ||
        decoded.op == Mips64Op::Bltzal || decoded.op == Mips64Op::Bgezal ||
        decoded.op == Mips64Op::Bltzl || decoded.op == Mips64Op::Bgezl ||
        decoded.op == Mips64Op::Bltzall || decoded.op == Mips64Op::Bgezall ||
        decoded.op == Mips64Op::Blez || decoded.op == Mips64Op::Bgtz ||
        decoded.op == Mips64Op::Blezl || decoded.op == Mips64Op::Bgtzl ||
        decoded.op == Mips64Op::Eret;

    if (isControlFlow) {
        return executeBranch(memory, decoded, address);
    }
    (void)memory;

    // Helper: raise a synchronous exception for the current instruction,
    // attributing EPC/BD to the delay slot when appropriate.
    const auto trap = [&](Mips64ExcCode code, Mips64Fault fault, const std::string& message,
                          bool hasBadVAddr = false, uint64_t badVAddrValue = 0) {
        raiseException(code, fault, message, address, wasDelaySlot, branchPc,
                       hasBadVAddr, badVAddrValue);
        return Mips64StepResult::Fault;
    };

    // Non-branch instruction: retire it, then resolve any pending delay slot.
    switch (decoded.op) {
        case Mips64Op::Lui:
            writeGpr(decoded.rt, signExtend32(static_cast<uint32_t>(decoded.imm) << 16));
            break;
        case Mips64Op::Ori:
            writeGpr(decoded.rt, readGpr(decoded.rs) | static_cast<uint64_t>(decoded.imm));
            break;
        case Mips64Op::Andi:
            writeGpr(decoded.rt, readGpr(decoded.rs) & static_cast<uint64_t>(decoded.imm));
            break;
        case Mips64Op::Xori:
            writeGpr(decoded.rt, readGpr(decoded.rs) ^ static_cast<uint64_t>(decoded.imm));
            break;
        case Mips64Op::Addiu: {
            // 32-bit word result, sign-extended (modular arithmetic, no trap).
            const uint32_t addend = static_cast<uint32_t>(
                static_cast<int32_t>(static_cast<int16_t>(decoded.imm)));
            writeGpr(decoded.rt, signExtend32(low32(readGpr(decoded.rs)) + addend));
            break;
        }
        case Mips64Op::Daddiu:
            // 64-bit doubleword result (modular arithmetic, no trap).
            writeGpr(decoded.rt, readGpr(decoded.rs) + signExtend16(decoded.imm));
            break;
        case Mips64Op::Slti: {
            // SLTI sign-extends its immediate, then compares the complete
            // source and immediate as signed 64-bit values. Read the source
            // before writing so rs == rt is well-defined.
            const uint64_t sourceBits = readGpr(decoded.rs);
            const int64_t source = std::bit_cast<int64_t>(sourceBits);
            const int64_t immediate = static_cast<int64_t>(
                static_cast<int16_t>(decoded.imm));
            writeGpr(decoded.rt, source < immediate ? 1ULL : 0ULL);
            break;
        }
        case Mips64Op::Sltiu: {
            // SLTIU sign-extends its 16-bit immediate, then compares both
            // full-width operands as unsigned 64-bit values. Read first so
            // rs == rt is well-defined; writeGpr preserves $zero behavior.
            const uint64_t source = readGpr(decoded.rs);
            const uint64_t immediate = signExtend16(decoded.imm);
            writeGpr(decoded.rt, source < immediate ? 1ULL : 0ULL);
            break;
        }
        case Mips64Op::Movn: {
            // MOVN tests the complete condition GPR and, only when nonzero,
            // copies the complete source GPR. Capture both operands before
            // writing so every source/condition/destination alias uses the
            // original pre-instruction state. The false path performs no write.
            const uint64_t source = readGpr(decoded.rs);
            const uint64_t condition = readGpr(decoded.rt);
            if (condition != 0) writeGpr(decoded.rd, source);
            break;
        }
        case Mips64Op::Dclz: {
            // DCLZ scans all 64 source bits, including bit 63. Read before
            // writing so the authentic rs == rd form uses the old value.
            const uint64_t source = readGpr(decoded.rs);
            unsigned count = 0;
            for (int bit = 63; bit >= 0; --bit) {
                if ((source & (uint64_t{1} << static_cast<unsigned>(bit))) != 0) break;
                ++count;
            }
            writeGpr(decoded.rd, static_cast<uint64_t>(count));
            break;
        }
        case Mips64Op::Addu:
            writeGpr(decoded.rd,
                     signExtend32(low32(readGpr(decoded.rs)) + low32(readGpr(decoded.rt))));
            break;
        case Mips64Op::DaddU:
            writeGpr(decoded.rd, readGpr(decoded.rs) + readGpr(decoded.rt));
            break;
        case Mips64Op::Subu:
            writeGpr(decoded.rd,
                     signExtend32(low32(readGpr(decoded.rs)) - low32(readGpr(decoded.rt))));
            break;
        case Mips64Op::Dsubu:
            writeGpr(decoded.rd, readGpr(decoded.rs) - readGpr(decoded.rt));
            break;
        case Mips64Op::Add: {
            // Trapping 32-bit add: computed in 64 bits so overflow is exact.
            const int64_t lhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rs))));
            const int64_t rhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rt))));
            const int64_t sum = lhs + rhs;
            if (sum != static_cast<int64_t>(static_cast<int32_t>(sum))) {
                return trap(Mips64ExcCode::Ov, Mips64Fault::OverflowTrap,
                            "ADD signed overflow");
            }
            writeGpr(decoded.rd, signExtend32(static_cast<uint32_t>(sum)));
            break;
        }
        case Mips64Op::Addi: {
            const int64_t lhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rs))));
            const int64_t rhs = static_cast<int64_t>(static_cast<int16_t>(decoded.imm));
            const int64_t sum = lhs + rhs;
            if (sum != static_cast<int64_t>(static_cast<int32_t>(sum))) {
                return trap(Mips64ExcCode::Ov, Mips64Fault::OverflowTrap,
                            "ADDI signed overflow");
            }
            writeGpr(decoded.rt, signExtend32(static_cast<uint32_t>(sum)));
            break;
        }
        case Mips64Op::Sub: {
            const int64_t lhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rs))));
            const int64_t rhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rt))));
            const int64_t diff = lhs - rhs;
            if (diff != static_cast<int64_t>(static_cast<int32_t>(diff))) {
                return trap(Mips64ExcCode::Ov, Mips64Fault::OverflowTrap,
                            "SUB signed overflow");
            }
            writeGpr(decoded.rd, signExtend32(static_cast<uint32_t>(diff)));
            break;
        }
        case Mips64Op::Dadd: {
            // Trapping 64-bit add via wraparound unsigned arithmetic.
            const uint64_t lhs = readGpr(decoded.rs);
            const uint64_t rhs = readGpr(decoded.rt);
            const uint64_t sum = lhs + rhs;
            const bool lhsNeg = (lhs >> 63) != 0;
            const bool rhsNeg = (rhs >> 63) != 0;
            const bool sumNeg = (sum >> 63) != 0;
            if ((lhsNeg == rhsNeg) && (sumNeg != lhsNeg)) {
                return trap(Mips64ExcCode::Ov, Mips64Fault::OverflowTrap,
                            "DADD signed overflow");
            }
            writeGpr(decoded.rd, sum);
            break;
        }
        case Mips64Op::Daddi: {
            const uint64_t lhs = readGpr(decoded.rs);
            const uint64_t rhs = signExtend16(decoded.imm);
            const uint64_t sum = lhs + rhs;
            const bool lhsNeg = (lhs >> 63) != 0;
            const bool rhsNeg = (rhs >> 63) != 0;
            const bool sumNeg = (sum >> 63) != 0;
            if ((lhsNeg == rhsNeg) && (sumNeg != lhsNeg)) {
                return trap(Mips64ExcCode::Ov, Mips64Fault::OverflowTrap,
                            "DADDI signed overflow");
            }
            writeGpr(decoded.rt, sum);
            break;
        }
        case Mips64Op::Dsub: {
            const uint64_t lhs = readGpr(decoded.rs);
            const uint64_t rhs = readGpr(decoded.rt);
            const uint64_t diff = lhs - rhs;
            const bool lhsNeg = (lhs >> 63) != 0;
            const bool rhsNeg = (rhs >> 63) != 0;
            const bool diffNeg = (diff >> 63) != 0;
            if ((lhsNeg != rhsNeg) && (diffNeg != lhsNeg)) {
                return trap(Mips64ExcCode::Ov, Mips64Fault::OverflowTrap,
                            "DSUB signed overflow");
            }
            writeGpr(decoded.rd, diff);
            break;
        }
        case Mips64Op::And:
            writeGpr(decoded.rd, readGpr(decoded.rs) & readGpr(decoded.rt));
            break;
        case Mips64Op::Or:
            writeGpr(decoded.rd, readGpr(decoded.rs) | readGpr(decoded.rt));
            break;
        case Mips64Op::Xor:
            writeGpr(decoded.rd, readGpr(decoded.rs) ^ readGpr(decoded.rt));
            break;
        case Mips64Op::Nor:
            writeGpr(decoded.rd, ~(readGpr(decoded.rs) | readGpr(decoded.rt)));
            break;
        case Mips64Op::Slt: {
            // Word comparison: operands treated as signed 32-bit values.
            const int32_t lhs = static_cast<int32_t>(low32(readGpr(decoded.rs)));
            const int32_t rhs = static_cast<int32_t>(low32(readGpr(decoded.rt)));
            writeGpr(decoded.rd, lhs < rhs ? 1ULL : 0ULL);
            break;
        }
        case Mips64Op::Sltu: {
            const uint32_t lhs = low32(readGpr(decoded.rs));
            const uint32_t rhs = low32(readGpr(decoded.rt));
            writeGpr(decoded.rd, lhs < rhs ? 1ULL : 0ULL);
            break;
        }
        case Mips64Op::Sll:
            // sa is 5 bits by construction, so the shift is always defined.
            writeGpr(decoded.rd, signExtend32(low32(readGpr(decoded.rt)) << decoded.sa));
            break;
        case Mips64Op::Sllv: {
            // SLLV is a word operation even on MIPS64: use only the low
            // 32-bit source and low five shift-count bits, then sign-extend.
            // Read both operands before writing rd so all register aliases work.
            const uint32_t value = low32(readGpr(decoded.rt));
            const unsigned shift = static_cast<unsigned>(readGpr(decoded.rs) & 0x1FULL);
            const uint32_t wordResult = static_cast<uint32_t>(value << shift);
            writeGpr(decoded.rd, signExtend32(wordResult));
            break;
        }
        case Mips64Op::Dsllv: {
            // DSLLV shifts the complete doubleword by GPR[rs][5:0]. Read
            // both sources before writing rd so rs/rd and rt/rd aliases are
            // handled using their pre-instruction values.
            const uint64_t source = readGpr(decoded.rt);
            const uint64_t shiftRegister = readGpr(decoded.rs);
            const unsigned shift = static_cast<unsigned>(shiftRegister & 0x3FULL);
            writeGpr(decoded.rd, source << shift);
            break;
        }
        case Mips64Op::Dsrlv: {
            // DSRLV performs an unsigned logical shift of the full doubleword.
            // Read both operands before rd so every register alias uses the
            // pre-instruction values; mask GPR[rs] to the architectural 6 bits.
            const uint64_t source = readGpr(decoded.rt);
            const uint64_t shiftRegister = readGpr(decoded.rs);
            const unsigned shift = static_cast<unsigned>(shiftRegister & 0x3FULL);
            writeGpr(decoded.rd, source >> shift);
            break;
        }
        case Mips64Op::Srl:
            writeGpr(decoded.rd, signExtend32(low32(readGpr(decoded.rt)) >> decoded.sa));
            break;
        case Mips64Op::Sra: {
            // C++20 defines signed right shift of negatives as arithmetic.
            const int32_t value = static_cast<int32_t>(low32(readGpr(decoded.rt)));
            writeGpr(decoded.rd, signExtend32(static_cast<uint32_t>(value >> decoded.sa)));
            break;
        }
        case Mips64Op::Dsll:
            writeGpr(decoded.rd, readGpr(decoded.rt) << decoded.sa);
            break;
        case Mips64Op::Dsrl:
            writeGpr(decoded.rd, readGpr(decoded.rt) >> decoded.sa);
            break;
        case Mips64Op::Dsrl32: {
            // sa is five bits, making the architectural 32..63-bit shift
            // defined for uint64_t. Read before write to preserve rd == rt.
            const uint64_t source = readGpr(decoded.rt);
            const unsigned shift = static_cast<unsigned>(decoded.sa) + 32U;
            writeGpr(decoded.rd, source >> shift);
            break;
        }
        case Mips64Op::Dsll32: {
            // The five-bit sa field is supplemented by 32, producing a
            // defined unsigned uint64_t shift in the architectural range 32..63.
            // Read the complete source before writing rd for aliasing.
            const uint64_t source = readGpr(decoded.rt);
            const unsigned shift = static_cast<unsigned>(decoded.sa) + 32U;
            writeGpr(decoded.rd, source << shift);
            break;
        }
        case Mips64Op::Dsra32: {
            // Use unsigned operations so sign extension is portable and the
            // complete 64-bit source is retained. The encoded five-bit sa
            // produces a valid shift in the range 32..63.
            const uint64_t source = readGpr(decoded.rt);
            const unsigned shift = static_cast<unsigned>(decoded.sa) + 32U;
            uint64_t result = source >> shift;
            if ((source & (uint64_t{1} << 63)) != 0) {
                result |= UINT64_MAX << (64U - shift);
            }
            writeGpr(decoded.rd, result);
            break;
        }
        case Mips64Op::Dext: {
            // DEXT reads a full 64-bit source, extracts [pos + size - 1:pos],
            // and writes a right-justified zero-extended result to RT. The
            // five-bit MSBD field guarantees size is 1..32, so this mask shift
            // is always defined. Read RS before writing RT for aliasing.
            const uint64_t source = readGpr(decoded.rs);
            const unsigned pos = decoded.sa;
            const unsigned size = static_cast<unsigned>(decoded.rd) + 1U;
            const uint64_t mask = (uint64_t{1} << size) - 1U;
            const uint64_t result = (source >> pos) & mask;
            writeGpr(decoded.rt, result);
            break;
        }
        case Mips64Op::Dinsu: {
            // DINSU inserts the low `size` bits of RS into RT at positions
            // pos..msb and preserves every other destination bit. These
            // encoded fields guarantee size <= 32 and pos >= 32, but validate
            // before unsigned subtraction or shifting in case a caller passes
            // a manually constructed decoded instruction.
            const unsigned lsbMinus32 = decoded.sa;
            const unsigned msbMinus32 = decoded.rd;
            if (lsbMinus32 > msbMinus32) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE DINSU field (lsbminus32 exceeds msbminus32)");
                return Mips64StepResult::Fault;
            }
            const unsigned pos = lsbMinus32 + 32U;
            const unsigned msb = msbMinus32 + 32U;
            const unsigned size = msb - pos + 1U;
            if (pos < 32U || pos >= 64U || size == 0U || size > 32U ||
                pos + size > 64U) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE DINSU field range");
                return Mips64StepResult::Fault;
            }
            const uint64_t source = readGpr(decoded.rs);
            const uint64_t originalDestination = readGpr(decoded.rt);
            const uint64_t lowMask = (uint64_t{1} << size) - 1ULL;
            const uint64_t fieldMask = lowMask << pos;
            const uint64_t inserted = (source & lowMask) << pos;
            writeGpr(decoded.rt, (originalDestination & ~fieldMask) | inserted);
            break;
        }
        case Mips64Op::Dins: {
            // DINS inserts the low `size` bits of RS into RT at positions
            // pos..msb while preserving every other destination bit. Validate
            // manually constructed decoded instructions before subtraction.
            const unsigned pos = decoded.sa;
            const unsigned msb = decoded.rd;
            if (pos >= 32U || msb >= 32U || msb < pos) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE DINS field (position/msb outside bits 0..31)");
                return Mips64StepResult::Fault;
            }
            const unsigned size = msb - pos + 1U;
            if (size == 0U || size > 32U || pos + size > 32U) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE DINS field range");
                return Mips64StepResult::Fault;
            }
            const uint64_t source = readGpr(decoded.rs);
            const uint64_t originalDestination = readGpr(decoded.rt);
            const uint64_t lowMask = (uint64_t{1} << size) - 1ULL;
            const uint64_t fieldMask = lowMask << pos;
            const uint64_t inserted = (source & lowMask) << pos;
            writeGpr(decoded.rt, (originalDestination & ~fieldMask) | inserted);
            break;
        }
        case Mips64Op::Ext: {
            const uint64_t originalSource = readGpr(decoded.rs);
            const uint32_t source = static_cast<uint32_t>(originalSource);
            const unsigned pos = decoded.sa;
            const unsigned size = static_cast<unsigned>(decoded.rd) + 1U;
            if (pos + size > 32U) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE EXT field (position + size exceeds 32)");
                return Mips64StepResult::Fault;
            }
            if (originalSource != signExtend32(source)) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE EXT source is not a sign-extended 32-bit word");
                return Mips64StepResult::Fault;
            }
            const uint32_t mask = size == 32U
                ? UINT32_MAX
                : ((uint32_t{1} << size) - 1U);
            const uint32_t result = (source >> pos) & mask;
            writeGpr(decoded.rt, signExtend32(result));
            break;
        }
        case Mips64Op::Dextm: {
            const unsigned pos = decoded.sa;
            const unsigned size = static_cast<unsigned>(decoded.rd) + 33U;
            if (pos >= 32U || size < 33U || size > 64U || pos + size > 64U) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "UNPREDICTABLE DEXTM field (position + size exceeds 64)");
                return Mips64StepResult::Fault;
            }
            const uint64_t source = readGpr(decoded.rs);
            const uint64_t mask = size == 64U
                ? UINT64_MAX
                : ((uint64_t{1} << size) - 1U);
            const uint64_t result = (source >> pos) & mask;
            writeGpr(decoded.rt, result);
            break;
        }
        case Mips64Op::Dsra: {
            const int64_t value = static_cast<int64_t>(readGpr(decoded.rt));
            writeGpr(decoded.rd, static_cast<uint64_t>(value >> decoded.sa));
            break;
        }
        case Mips64Op::Ehb:
            // The in-order interpreter serializes architectural state at
            // every instruction boundary, so EHB has no deferred work.
            break;
        case Mips64Op::Sync:
            if (decoded.stype != 0) {
                setFault(Mips64Fault::UnsupportedInstruction,
                         "SYNC stype is reserved for a future architectural extension");
                return Mips64StepResult::Fault;
            }
            // stype 0 orders all synchronizable memory transactions. The
            // supported interpreter completes each load/store inline before
            // retiring it; the VM schedules one CPU instruction at a time,
            // and no guest write queue or deferred RAM transaction exists to
            // drain here. This named architectural barrier is therefore
            // already satisfied by the memory-execution contract below.
            break;
        case Mips64Op::Mult: {
            const int64_t lhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rs))));
            const int64_t rhs = static_cast<int64_t>(static_cast<int32_t>(low32(readGpr(decoded.rt))));
            const uint64_t product = static_cast<uint64_t>(lhs * rhs);
            lo_ = signExtend32(low32(product));
            hi_ = signExtend32(static_cast<uint32_t>(product >> 32));
            break;
        }
        case Mips64Op::Multu: {
            const uint64_t product = static_cast<uint64_t>(low32(readGpr(decoded.rs))) *
                                     static_cast<uint64_t>(low32(readGpr(decoded.rt)));
            lo_ = static_cast<uint64_t>(low32(product));
            hi_ = static_cast<uint64_t>(static_cast<uint32_t>(product >> 32));
            break;
        }
        case Mips64Op::Dmult: {
            const uint64_t lhs = readGpr(decoded.rs);
            const uint64_t rhs = readGpr(decoded.rt);
            uint64_t hi = 0, lo = 0;
            multiplyU64(lhs, rhs, hi, lo);
            // Convert the unsigned 128-bit product to the signed product:
            // subtract 2^64 * rhs when lhs is negative and 2^64 * lhs
            // when rhs is negative (all wraparound, no UB).
            if ((lhs >> 63) != 0) {
                hi -= rhs;
            }
            if ((rhs >> 63) != 0) {
                hi -= lhs;
            }
            lo_ = lo;
            hi_ = hi;
            break;
        }
        case Mips64Op::Dmultu: {
            uint64_t hi = 0, lo = 0;
            multiplyU64(readGpr(decoded.rs), readGpr(decoded.rt), hi, lo);
            lo_ = lo;
            hi_ = hi;
            break;
        }
        case Mips64Op::Div: {
            // Architecturally UNPREDICTABLE cases (divisor zero, INT32_MIN/-1)
            // use the deterministic emulator results documented in the
            // phase-2 notes; no host UB is possible.
            const int32_t lhs = static_cast<int32_t>(low32(readGpr(decoded.rs)));
            const int32_t rhs = static_cast<int32_t>(low32(readGpr(decoded.rt)));
            if (rhs == 0) {
                lo_ = signExtend32(lhs < 0 ? 1U : 0xFFFFFFFFU);
                hi_ = signExtend32(static_cast<uint32_t>(lhs));
                break;
            }
            if (lhs == INT32_MIN && rhs == -1) {
                lo_ = signExtend32(0x80000000U);
                hi_ = 0;
                break;
            }
            lo_ = signExtend32(static_cast<uint32_t>(lhs / rhs));
            hi_ = signExtend32(static_cast<uint32_t>(lhs % rhs));
            break;
        }
        case Mips64Op::Divu: {
            const uint32_t lhs = low32(readGpr(decoded.rs));
            const uint32_t rhs = low32(readGpr(decoded.rt));
            if (rhs == 0) {
                lo_ = 0xFFFFFFFFULL;
                hi_ = static_cast<uint64_t>(lhs);
                break;
            }
            lo_ = static_cast<uint64_t>(lhs / rhs);
            hi_ = static_cast<uint64_t>(lhs % rhs);
            break;
        }
        case Mips64Op::Ddiv: {
            const int64_t lhs = static_cast<int64_t>(readGpr(decoded.rs));
            const int64_t rhs = static_cast<int64_t>(readGpr(decoded.rt));
            if (rhs == 0) {
                lo_ = lhs < 0 ? 1ULL : 0xFFFFFFFFFFFFFFFFULL;
                hi_ = static_cast<uint64_t>(lhs);
                break;
            }
            if (lhs == INT64_MIN && rhs == -1) {
                lo_ = 0x8000000000000000ULL;
                hi_ = 0;
                break;
            }
            lo_ = static_cast<uint64_t>(lhs / rhs);
            hi_ = static_cast<uint64_t>(lhs % rhs);
            break;
        }
        case Mips64Op::Ddivu: {
            const uint64_t lhs = readGpr(decoded.rs);
            const uint64_t rhs = readGpr(decoded.rt);
            if (rhs == 0) {
                lo_ = 0xFFFFFFFFFFFFFFFFULL;
                hi_ = lhs;
                break;
            }
            lo_ = lhs / rhs;
            hi_ = lhs % rhs;
            break;
        }
        case Mips64Op::Mfhi:
            writeGpr(decoded.rd, hi_);
            break;
        case Mips64Op::Mflo:
            writeGpr(decoded.rd, lo_);
            break;
        case Mips64Op::Mthi:
            hi_ = readGpr(decoded.rs);
            break;
        case Mips64Op::Mtlo:
            lo_ = readGpr(decoded.rs);
            break;
        case Mips64Op::Di:
        case Mips64Op::Ei: {
            if (!requireKernel(address, wasDelaySlot, branchPc,
                               decoded.op == Mips64Op::Di ? "DI" : "EI")) {
                return Mips64StepResult::Fault;
            }
            // DI/EI are atomic Status operations. Return the prior 32-bit
            // Status sign-extended before changing IE, and preserve every
            // other implemented Status bit without using MTC0's mask path.
            const uint64_t previousStatus = status_;
            writeGpr(decoded.rt, signExtend32(low32(previousStatus)));
            status_ = (previousStatus & ~kStatusBitIe) |
                (decoded.op == Mips64Op::Ei ? kStatusBitIe : 0ULL);
            break;
        }
        case Mips64Op::Mfc0: {
            if (!requireKernel(address, wasDelaySlot, branchPc, "MFC0")) {
                return Mips64StepResult::Fault;
            }
            uint64_t value = 0;
            if (!readCp0(decoded.rd, decoded.sel, value)) {
                setFault(Mips64Fault::Cp0Violation, "MFC0 to unsupported CP0 register/selector");
                return Mips64StepResult::Fault;
            }
            // 32-bit transfer: low word sign-extended into the GPR.
            writeGpr(decoded.rt, signExtend32(low32(value)));
            break;
        }
        case Mips64Op::Dmfc0: {
            if (!requireKernel(address, wasDelaySlot, branchPc, "DMFC0")) {
                return Mips64StepResult::Fault;
            }
            uint64_t value = 0;
            if (!readCp0(decoded.rd, decoded.sel, value)) {
                setFault(Mips64Fault::Cp0Violation, "DMFC0 to unsupported CP0 register/selector");
                return Mips64StepResult::Fault;
            }
            writeGpr(decoded.rt, value);
            break;
        }
        case Mips64Op::Mtc0: {
            if (!requireKernel(address, wasDelaySlot, branchPc, "MTC0")) {
                return Mips64StepResult::Fault;
            }
            // 32-bit transfer: low word of the GPR, sign-extended, then
            // per-register writable masks applied.
            if (!writeCp0(decoded.rd, decoded.sel, signExtend32(low32(readGpr(decoded.rt))))) {
                setFault(Mips64Fault::Cp0Violation, "MTC0 to unsupported CP0 register/selector");
                return Mips64StepResult::Fault;
            }
            break;
        }
        case Mips64Op::Dmtc0: {
            if (!requireKernel(address, wasDelaySlot, branchPc, "DMTC0")) {
                return Mips64StepResult::Fault;
            }
            if (!writeCp0(decoded.rd, decoded.sel, readGpr(decoded.rt))) {
                setFault(Mips64Fault::Cp0Violation, "DMTC0 to unsupported CP0 register/selector");
                return Mips64StepResult::Fault;
            }
            break;
        }
        case Mips64Op::Syscall:
            return trap(Mips64ExcCode::Sys, Mips64Fault::SyscallTrap,
                        "SYSCALL exception");
        case Mips64Op::Break:
            return trap(Mips64ExcCode::Bp, Mips64Fault::BreakTrap,
                        "BREAK exception");
        case Mips64Op::Tne:
            if (readGpr(decoded.rs) != readGpr(decoded.rt)) {
                return trap(Mips64ExcCode::Trap, Mips64Fault::TrapException,
                            "TNE conditional Trap");
            }
            break;
        case Mips64Op::Tlbp:
        case Mips64Op::Tlbr:
        case Mips64Op::Tlbwi:
        case Mips64Op::Tlbwr:
            return executeTlb(decoded, address, wasDelaySlot, branchPc);
        case Mips64Op::Lb:
        case Mips64Op::Lbu:
        case Mips64Op::Lh:
        case Mips64Op::Lhu:
        case Mips64Op::Lw:
        case Mips64Op::Lwu:
        case Mips64Op::Ll:
        case Mips64Op::Ld:
        case Mips64Op::Lld:
        case Mips64Op::Sb:
        case Mips64Op::Sh:
        case Mips64Op::Sw:
        case Mips64Op::Sc:
        case Mips64Op::Sd:
        case Mips64Op::Scd:
            if (executeMemory(memory, decoded, address, wasDelaySlot, branchPc) !=
                Mips64StepResult::Continue) {
                return Mips64StepResult::Fault;
            }
            break;
        default:
            setFault(Mips64Fault::UnsupportedInstruction,
                     "decoded operation has no executor");
            return Mips64StepResult::Fault;
    }

    if (wasDelaySlot) {
        pc_ = delayTarget_;
        delayArmed_ = false;
        delayTarget_ = 0;
        delayBranch_ = 0;
    } else {
        pc_ = address + kInstructionSize;
    }
    return Mips64StepResult::Continue;
}

Mips64StepResult Mips64Cpu::executeMemory(ia64::IMemory& memory,
                                          const Mips64Decoded& decoded,
                                          uint64_t address,
                                          bool inDelaySlot,
                                          uint64_t branchPc) {
    const uint64_t base = readGpr(decoded.rs);
    const uint64_t originalEffective = base + signExtend16(decoded.imm);

    const bool isLinked = decoded.op == Mips64Op::Ll || decoded.op == Mips64Op::Lld;
    const bool isConditionalStore = decoded.op == Mips64Op::Sc || decoded.op == Mips64Op::Scd;
    const Mips64ReservationState priorReservation = reservation_;
    // An LL replaces the CPU's previous reservation, and an SC consumes it
    // even when alignment, translation, or the physical transaction faults.
    if (isLinked || isConditionalStore) reservation_ = Mips64ReservationState{};

    std::size_t accessSize = 0;
    bool isLoad = true;
    bool signExtend = false;
    switch (decoded.op) {
        case Mips64Op::Lb: accessSize = 1; signExtend = true; break;
        case Mips64Op::Lbu: accessSize = 1; break;
        case Mips64Op::Lh: accessSize = 2; signExtend = true; break;
        case Mips64Op::Lhu: accessSize = 2; break;
        case Mips64Op::Lw: accessSize = 4; signExtend = true; break;
        case Mips64Op::Lwu: accessSize = 4; break;
        case Mips64Op::Ll: accessSize = 4; signExtend = true; break;
        case Mips64Op::Ld: accessSize = 8; break;
        case Mips64Op::Lld: accessSize = 8; break;
        case Mips64Op::Sb: accessSize = 1; isLoad = false; break;
        case Mips64Op::Sh: accessSize = 2; isLoad = false; break;
        case Mips64Op::Sw: accessSize = 4; isLoad = false; break;
        case Mips64Op::Sc: accessSize = 4; isLoad = false; break;
        case Mips64Op::Sd: accessSize = 8; isLoad = false; break;
        case Mips64Op::Scd: accessSize = 8; isLoad = false; break;
        default:
            setFault(Mips64Fault::UnsupportedInstruction, "not a memory operation");
            return Mips64StepResult::Fault;
    }

    // MIPS64r2 PRA 4.10 preserves 32-bit user data-pointer arithmetic when
    // UX=0. Normalize only load/store effective addresses; instruction fetch
    // continues to validate the original full PC without this transformation.
    const bool userCompatDataAddress = isUserMode() && (status_ & kStatusBitUx) == 0;
    const uint64_t effective = userCompatDataAddress
                                   ? signExtend32(static_cast<uint32_t>(originalEffective))
                                   : originalEffective;

    if (accessSize > 1 && (effective % accessSize) != 0) {
        if (isLoad) {
            raiseException(Mips64ExcCode::AdEL, Mips64Fault::MisalignedLoad,
                           "data access violates natural alignment", address,
                           inDelaySlot, branchPc, true, effective);
        } else {
            raiseException(Mips64ExcCode::AdES, Mips64Fault::MisalignedStore,
                           "data access violates natural alignment", address,
                           inDelaySlot, branchPc, true, effective);
        }
        return Mips64StepResult::Fault;
    }

    // Virtual-to-physical translation (privilege, segment, TLB). Failures
    // enter their architectural exceptions here.
    const Mips64Probe probe =
        probeAddress(effective, isLoad ? Mips64Access::Load : Mips64Access::Store);
    if (!probe.ok) {
        raiseProbe(probe, address, inDelaySlot, branchPc, effective);
        return Mips64StepResult::Fault;
    }

    if (isLinked && !supportsMips64LlScCacheAttribute(probe.cacheAttribute)) {
        raiseException(Mips64ExcCode::DBE, Mips64Fault::MemoryFaultLoad,
                       "linked-load target uses an unsupported noncached memory access type",
                       address, inDelaySlot, branchPc, false, 0);
        return Mips64StepResult::Fault;
    }

    if (isLoad) {
        uint8_t bytes[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        std::string error;
        ia64::Mips64ReservationToken token;
        bool linked = false;
        if (isLinked) {
            auto* physicalMemory = dynamic_cast<ia64::Memory*>(&memory);
            ia64::PhysicalAddressMap* physicalMap =
                physicalMemory ? physicalMemory->GetPhysicalAddressMap() : nullptr;
            try {
                if (!physicalMap) throw std::runtime_error("linked load requires an enabled physical RAM map");
                physicalMap->ReadLinked(probe.phys, bytes, accessSize, token);
                linked = true;
            } catch (const std::exception& ex) {
                error = ex.what();
            }
        } else if (!readPhysical(memory, probe.phys, bytes, accessSize, error)) {
            // The exception path below is shared with linked loads.
        }
        if (!isLinked && !error.empty()) {
            raiseException(Mips64ExcCode::DBE, Mips64Fault::MemoryFaultLoad,
                           std::string("load rejected by memory: ") + error, address,
                           inDelaySlot, branchPc, false, 0);
            return Mips64StepResult::Fault;
        }
        if (isLinked && !linked) {
            raiseException(Mips64ExcCode::DBE, Mips64Fault::MemoryFaultLoad,
                           std::string("linked load rejected by memory: ") + error, address,
                           inDelaySlot, branchPc, false, 0);
            return Mips64StepResult::Fault;
        }
        const uint64_t raw = assembleBytes(bytes, accessSize, isLittleEndian());
        uint64_t result = raw;
        if (signExtend) {
            if (accessSize == 1) {
                result = signExtend8(static_cast<uint8_t>(raw));
            } else if (accessSize == 2) {
                result = signExtend16(static_cast<uint16_t>(raw));
            } else {
                result = signExtend32(static_cast<uint32_t>(raw));
            }
        }
        writeGpr(decoded.rt, result);
        if (isLinked) {
            reservation_.valid = true;
            reservation_.size = static_cast<uint8_t>(accessSize);
            reservation_.cacheAttribute = probe.cacheAttribute;
            reservation_.virtualAddress = effective;
            reservation_.physicalAddress = probe.phys;
            reservation_.backingId = token.backingId;
            reservation_.granuleOffset = token.granuleOffset;
            reservation_.generation = token.generation;
        }
        return Mips64StepResult::Continue;
    }

    if (isConditionalStore) {
        auto* physicalMemory = dynamic_cast<ia64::Memory*>(&memory);
        ia64::PhysicalAddressMap* physicalMap =
            physicalMemory ? physicalMemory->GetPhysicalAddressMap() : nullptr;
        if (!physicalMap) {
            raiseException(Mips64ExcCode::DBE, Mips64Fault::MemoryFaultStore,
                           "conditional store requires an enabled physical RAM map", address,
                           inDelaySlot, branchPc, false, 0);
            return Mips64StepResult::Fault;
        }
        uint8_t bytes[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        const uint64_t source = readGpr(decoded.rt);
        disassembleBytes(source, bytes, accessSize, isLittleEndian());
        ia64::Mips64ReservationToken token;
        token.backingId = priorReservation.backingId;
        token.granuleOffset = priorReservation.granuleOffset;
        token.generation = priorReservation.generation;
        token.accessSize = priorReservation.size;
        try {
            const bool matches = priorReservation.valid && priorReservation.size == accessSize &&
                priorReservation.virtualAddress == effective &&
                priorReservation.physicalAddress == probe.phys &&
                priorReservation.cacheAttribute == probe.cacheAttribute &&
                supportsMips64LlScCacheAttribute(probe.cacheAttribute);
            if (!matches) token = ia64::Mips64ReservationToken{};
            const ia64::Mips64ConditionalStoreResult result =
                physicalMap->StoreConditional(probe.phys, bytes, accessSize, token);
            writeGpr(decoded.rt, result == ia64::Mips64ConditionalStoreResult::Stored ? 1 : 0);
        } catch (const std::exception& ex) {
            raiseException(Mips64ExcCode::DBE, Mips64Fault::MemoryFaultStore,
                           std::string("conditional store rejected by memory: ") + ex.what(),
                           address, inDelaySlot, branchPc, false, 0);
            return Mips64StepResult::Fault;
        }
        return Mips64StepResult::Continue;
    }

    uint8_t bytes[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    disassembleBytes(readGpr(decoded.rt), bytes, accessSize, isLittleEndian());
    std::string writeError;
    if (!writePhysical(memory, probe.phys, bytes, accessSize, writeError)) {
        raiseException(Mips64ExcCode::DBE, Mips64Fault::MemoryFaultStore,
                       std::string("store rejected by memory: ") + writeError, address,
                       inDelaySlot, branchPc, false, 0);
        return Mips64StepResult::Fault;
    }
    return Mips64StepResult::Continue;
}

Mips64StepResult Mips64Cpu::executeTlb(const Mips64Decoded& decoded,
                                       uint64_t address,
                                       bool inDelaySlot,
                                       uint64_t branchPc) {
    if (!requireKernel(address, inDelaySlot, branchPc, opName(decoded.op))) {
        return Mips64StepResult::Fault;
    }
    // Retire helper: TLB instructions never arm a delay slot; when executed
    // in a delay slot they retire into the pending transfer target.
    // (A control-flow instruction in a delay slot is rejected before this
    // point; TLB ops are data-plane instructions.)
    const auto retire = [&]() {
        clearFault();
        if (inDelaySlot) {
            pc_ = delayTarget_;
            delayArmed_ = false;
            delayTarget_ = 0;
            delayBranch_ = 0;
        } else {
            pc_ = address + kInstructionSize;
        }
        return Mips64StepResult::Continue;
    };
    const auto storeEntry = [&](unsigned idx) {
        Mips64TlbEntry entry;
        entry.vpn2 = entryHi_ >> 13;
        entry.asid = static_cast<uint8_t>(entryHi_ & kEntryHiAsidMask);
        entry.mask = static_cast<uint16_t>((pageMask_ >> kPageMaskShift) & 0xFFFU);
        entry.badMask = !isSupportedPageMask(entry.mask);
        entry.pfn0 = (entryLo0_ >> kEntryLoPfnShift) & kEntryLoPfnMask;
        entry.c0 = static_cast<uint8_t>((entryLo0_ >> kEntryLoCShift) & 0x7U);
        entry.d0 = (entryLo0_ & kEntryLoDBit) != 0;
        entry.v0 = (entryLo0_ & kEntryLoVBit) != 0;
        const bool g0 = (entryLo0_ & kEntryLoGBit) != 0;
        entry.pfn1 = (entryLo1_ >> kEntryLoPfnShift) & kEntryLoPfnMask;
        entry.c1 = static_cast<uint8_t>((entryLo1_ >> kEntryLoCShift) & 0x7U);
        entry.d1 = (entryLo1_ & kEntryLoDBit) != 0;
        entry.v1 = (entryLo1_ & kEntryLoVBit) != 0;
        const bool g1 = (entryLo1_ & kEntryLoGBit) != 0;
        // The TLB entry is global only when both EntryLo G bits are set;
        // TLBR reports the entry G bit in both EntryLo images.
        entry.g = g0 && g1;
        tlb_[idx] = entry;
    };
    switch (decoded.op) {
        case Mips64Op::Tlbp: {
            const uint64_t vpn2 = entryHi_ >> 13;
            const uint8_t asid = static_cast<uint8_t>(entryHi_ & kEntryHiAsidMask);
            const int hit = tlbProbe(vpn2, asid);
            if (hit >= 0) {
                index_ = static_cast<uint64_t>(hit);  // P cleared
            } else {
                index_ |= kIndexPBit;  // P set, index field preserved
            }
            return retire();
        }
        case Mips64Op::Tlbr: {
            // Probe-failed (P set) or out-of-range Index: deterministic
            // no-op, no exception, no CP0 change.
            if ((index_ & kIndexPBit) != 0) {
                return retire();
            }
            const unsigned idx = static_cast<unsigned>(index_ & kIndexFieldMask);
            if (idx >= kTlbEntries) {
                return retire();
            }
            const Mips64TlbEntry& entry = tlb_[idx];
            entryHi_ = (entry.vpn2 << 13) | entry.asid;
            pageMask_ = static_cast<uint32_t>(entry.mask) << kPageMaskShift;
            const uint32_t g = entry.g ? kEntryLoGBit : 0U;
            entryLo0_ = ((entry.pfn0 & kEntryLoPfnMask) << kEntryLoPfnShift) |
                        (static_cast<uint32_t>(entry.c0) << kEntryLoCShift) |
                        (entry.d0 ? kEntryLoDBit : 0U) | (entry.v0 ? kEntryLoVBit : 0U) | g;
            entryLo1_ = ((entry.pfn1 & kEntryLoPfnMask) << kEntryLoPfnShift) |
                        (static_cast<uint32_t>(entry.c1) << kEntryLoCShift) |
                        (entry.d1 ? kEntryLoDBit : 0U) | (entry.v1 ? kEntryLoVBit : 0U) | g;
            return retire();
        }
        case Mips64Op::Tlbwi: {
            if ((index_ & kIndexPBit) != 0) {
                return retire();
            }
            const unsigned idx = static_cast<unsigned>(index_ & kIndexFieldMask);
            if (idx >= kTlbEntries) {
                return retire();
            }
            storeEntry(idx);
            return retire();
        }
        case Mips64Op::Tlbwr: {
            const unsigned idx =
                static_cast<unsigned>(random_ % kTlbEntries);  // invariant: < N
            storeEntry(idx);
            // Deterministic Random advance within [Wired, N).
            if (random_ <= wired_ || random_ >= kTlbEntries) {
                random_ = kTlbEntries - 1;
            } else {
                --random_;
            }
            return retire();
        }
        default:
            setFault(Mips64Fault::UnsupportedInstruction, "not a TLB operation");
            return Mips64StepResult::Fault;
    }
}

Mips64StepResult Mips64Cpu::executeBranch(ia64::IMemory& memory,
                                          const Mips64Decoded& decoded,
                                          uint64_t address) {
    (void)memory;
    if (delayArmed_) {
        // MIPS64r2 leaves branch-in-delay-slot behavior UNPREDICTABLE for
        // this subset; reject explicitly rather than improvising.
        setFault(Mips64Fault::BranchInDelaySlot,
                 "control-flow instruction inside a branch delay slot is not supported");
        return Mips64StepResult::Fault;
    }

    // ERET transfers control immediately and never has a delay slot.
    // Reaching here means no delay slot is armed, so BD attribution is moot.
    if (decoded.op == Mips64Op::Eret) {
        if (!requireKernel(address, false, 0, "ERET")) {
            return Mips64StepResult::Fault;
        }
        reservation_ = Mips64ReservationState{};
        if ((status_ & kStatusBitErl) != 0) {
            pc_ = errorEpc_;
            status_ &= ~kStatusBitErl;
        } else {
            pc_ = epc_;
            status_ &= ~kStatusBitExl;
        }
        return Mips64StepResult::Continue;
    }

    bool taken = true;
    uint64_t target = address + kInstructionSize;
    bool writesLink = false;
    bool branchLikely = false;

    switch (decoded.op) {
        case Mips64Op::Beq:
        case Mips64Op::Bne: {
            taken = (decoded.op == Mips64Op::Beq) ? (readGpr(decoded.rs) == readGpr(decoded.rt))
                                                  : (readGpr(decoded.rs) != readGpr(decoded.rt));
            // Offset is relative to the delay-slot address (PC+4).
            const int64_t offset = static_cast<int64_t>(static_cast<int16_t>(decoded.imm));
            const uint64_t byteOffset = static_cast<uint64_t>(offset * 4);
            target = address + kInstructionSize + byteOffset;
            break;
        }
        case Mips64Op::Bltz:
        case Mips64Op::Bgez:
        case Mips64Op::Bltzal:
        case Mips64Op::Bgezal:
        case Mips64Op::Bltzl:
        case Mips64Op::Bgezl:
        case Mips64Op::Bltzall:
        case Mips64Op::Bgezall: {
            const int64_t value = static_cast<int64_t>(readGpr(decoded.rs));
            const bool negative = value < 0;
            switch (decoded.op) {
                case Mips64Op::Bltz:
                case Mips64Op::Bltzl:
                case Mips64Op::Bltzal:
                case Mips64Op::Bltzall:
                    taken = negative;
                    break;
                default:
                    taken = !negative;
                    break;
            }
            branchLikely = decoded.op == Mips64Op::Bltzl || decoded.op == Mips64Op::Bgezl ||
                           decoded.op == Mips64Op::Bltzall || decoded.op == Mips64Op::Bgezall;
            writesLink = decoded.op == Mips64Op::Bltzal || decoded.op == Mips64Op::Bgezal ||
                         decoded.op == Mips64Op::Bltzall || decoded.op == Mips64Op::Bgezall;
            const int64_t offset = static_cast<int64_t>(static_cast<int16_t>(decoded.imm));
            target = address + kInstructionSize + static_cast<uint64_t>(offset * 4);
            break;
        }
        case Mips64Op::Blez:
        case Mips64Op::Blezl:
        case Mips64Op::Bgtz:
        case Mips64Op::Bgtzl: {
            const int64_t value = static_cast<int64_t>(readGpr(decoded.rs));
            if (decoded.op == Mips64Op::Blez || decoded.op == Mips64Op::Blezl) {
                taken = value <= 0;
            } else {
                taken = value > 0;
            }
            branchLikely = decoded.op == Mips64Op::Blezl || decoded.op == Mips64Op::Bgtzl;
            const int64_t offset = static_cast<int64_t>(static_cast<int16_t>(decoded.imm));
            target = address + kInstructionSize + static_cast<uint64_t>(offset * 4);
            break;
        }
        case Mips64Op::J:
            // MIPS64 pseudo-direct jumps preserve PC+4[63:28]. The 26-bit
            // instruction index supplies the low 28 target bits.
            target = ((address + kInstructionSize) & 0xFFFFFFFFF0000000ULL) |
                     (static_cast<uint64_t>(decoded.index) << 2);
            break;
        case Mips64Op::Jal:
            target = ((address + kInstructionSize) & 0xFFFFFFFFF0000000ULL) |
                     (static_cast<uint64_t>(decoded.index) << 2);
            writesLink = true;
            break;
        case Mips64Op::Jr:
        case Mips64Op::JrHb:
            target = readGpr(decoded.rs);
            break;
        case Mips64Op::Jalr:
        case Mips64Op::JalrHb:
            target = readGpr(decoded.rs);
            writesLink = true;
            break;
        default:
            setFault(Mips64Fault::UnsupportedInstruction, "not a branch operation");
            return Mips64StepResult::Fault;
    }

    if ((decoded.op == Mips64Op::Jr || decoded.op == Mips64Op::Jalr ||
         decoded.op == Mips64Op::JrHb || decoded.op == Mips64Op::JalrHb) &&
        (target & 0x3ULL) != 0) {
        setFault(Mips64Fault::MisalignedBranchTarget,
                 "JR/JALR target is not word-aligned");
        return Mips64StepResult::Fault;
    }

    if (writesLink) {
        // Return address is the instruction after the delay slot (PC+8),
        // written even when a conditional link-branch is not taken.
        // REGIMM link branches always target $ra; JALR targets rd.
        const unsigned linkReg =
            (decoded.op == Mips64Op::Jalr || decoded.op == Mips64Op::JalrHb)
                ? decoded.rd : kReturnAddrReg;
        writeGpr(linkReg, address + 2 * kInstructionSize);
    }

    if (branchLikely && !taken) {
        // Branch-likely with a false condition annuls the delay slot:
        // execution continues at PC+8 with no slot retired.
        delayArmed_ = false;
        delayTarget_ = 0;
        delayBranch_ = 0;
        pc_ = address + 2 * kInstructionSize;
        return Mips64StepResult::Continue;
    }

    // Taken and not-taken branches alike execute the delay slot: arm the
    // pending transfer and advance into the delay slot.
    delayArmed_ = true;
    delayTarget_ = taken ? target : address + 2 * kInstructionSize;
    delayBranch_ = address;
    pc_ = address + kInstructionSize;
    return Mips64StepResult::Continue;
}

Mips64StepResult Mips64Cpu::step(ia64::IMemory& memory) {
    // Deterministic virtual-cycle clock: one Count increment per step call,
    // unless Cause.DC disables counting. Count is a 32-bit register and wraps.
    //
    // Count/Compare is an edge event: the timer request latches (TI and IP7)
    // only on the increment that makes Count equal Compare. It is not
    // re-latched on later steps, so a Compare write that acknowledges the
    // request stays acknowledged until Count next reaches Compare.
    if ((cause_ & kCauseBitDc) == 0) {
        count_ = (count_ + 1) & 0xFFFFFFFFULL;
        if (static_cast<uint32_t>(count_) == static_cast<uint32_t>(compare_)) {
            cause_ |= (kCauseBitTi | kCauseIp7Bit);
        }
    }
    clearFault();
    // Asynchronous interrupt delivery at instruction boundary.
    const uint64_t pending = (cause_ | hardwareInterruptCauseBits()) & kCauseIpMask;
    const bool ie = (status_ & kStatusBitIe) != 0;
    const bool exl = (status_ & kStatusBitExl) != 0;
    const bool erl = (status_ & kStatusBitErl) != 0;
    bool deliver = false;
    if (ie && !exl && !erl) {
        deliver = (pending & status_ & kStatusImMask) != 0;
    }
    if (deliver) {
        const uint64_t address = pc_;
        const bool inDelay = delayArmed_;
        const uint64_t branchPc = delayBranch_;
        const uint64_t vector = (cause_ & kCauseBitIv) != 0
            ? exceptionVectorFor((status_ & kStatusBitBev) != 0, ebase_, 0x200)
            : exceptionVector();
        enterException(Mips64ExcCode::Int, Mips64Fault::None, "interrupt", address,
                       inDelay, branchPc, vector);
        // Count already incremented above.
        return Mips64StepResult::Interrupt;
    }
    const uint64_t address = pc_;
    const bool inDelay = delayArmed_;
    const uint64_t branchPc = delayBranch_;
    // -- fetch: alignment, then virtual-to-physical translation, then the
    // -- physical read. Each failure class enters its own exception. -------
    if ((address & 0x3ULL) != 0) {
        raiseException(Mips64ExcCode::AdEL, Mips64Fault::MisalignedFetch,
                       "instruction fetch from misaligned address", address,
                       inDelay, branchPc, true, address);
        return Mips64StepResult::Fault;
    }
    const Mips64Probe probe = probeAddress(address, Mips64Access::Fetch);
    if (!probe.ok) {
        raiseProbe(probe, address, inDelay, branchPc, address);
        return Mips64StepResult::Fault;
    }
    uint8_t bytes[kInstructionSize] = {0, 0, 0, 0};
    std::string error;
    if (!readPhysical(memory, probe.phys, bytes, kInstructionSize, error)) {
        raiseException(Mips64ExcCode::IBE, Mips64Fault::MemoryFaultFetch,
                       std::string("instruction fetch rejected by memory: ") + error,
                       address, inDelay, branchPc, false, 0);
        return Mips64StepResult::Fault;
    }
    Mips64Decoded decoded = decodeInstruction(
        static_cast<uint32_t>(assembleBytes(bytes, kInstructionSize, isLittleEndian())));
    if (!decoded.valid) {
        if (decoded.fault == Mips64Fault::ReservedInstruction) {
            raiseException(Mips64ExcCode::RI, decoded.fault, decoded.error, address,
                           inDelay, branchPc, false, 0);
            return Mips64StepResult::Fault;
        }
        setFault(decoded.fault == Mips64Fault::None ? Mips64Fault::ReservedInstruction
                                                    : decoded.fault,
                 decoded.error.empty() ? "invalid instruction encoding" : decoded.error);
        return Mips64StepResult::Fault;
    }
    return executeDecoded(memory, decoded, address);
}

std::string Mips64Cpu::disassemble(const Mips64Decoded& decoded) const {
    char buffer[128];
    const char* name = opName(decoded.op);
    if (!decoded.valid) {
        if (decoded.op == Mips64Op::Sync) {
            std::snprintf(buffer, sizeof(buffer), "sync %u",
                          static_cast<unsigned>(decoded.stype));
            return std::string(buffer);
        }
        std::snprintf(buffer, sizeof(buffer), "<invalid: %s>",
                      decoded.error.empty() ? "unknown" : decoded.error.c_str());
        return std::string(buffer);
    }
    switch (decoded.op) {
        case Mips64Op::Lui:
        case Mips64Op::Ori:
        case Mips64Op::Andi:
        case Mips64Op::Xori:
        case Mips64Op::Addiu:
        case Mips64Op::Addi:
        case Mips64Op::Daddiu:
        case Mips64Op::Daddi:
        case Mips64Op::Lb:
        case Mips64Op::Lbu:
        case Mips64Op::Lh:
        case Mips64Op::Lhu:
        case Mips64Op::Lw:
        case Mips64Op::Lwu:
        case Mips64Op::Ll:
        case Mips64Op::Ld:
        case Mips64Op::Lld:
        case Mips64Op::Sb:
        case Mips64Op::Sh:
        case Mips64Op::Sw:
        case Mips64Op::Sc:
        case Mips64Op::Sd:
        case Mips64Op::Scd:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, %d($%u)", name, decoded.rt,
                          static_cast<int>(static_cast<int16_t>(decoded.imm)), decoded.rs);
            break;
        case Mips64Op::Slti:
        case Mips64Op::Sltiu:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %d", name,
                          decoded.rt, decoded.rs,
                          static_cast<int>(static_cast<int16_t>(decoded.imm)));
            break;
        case Mips64Op::Addu:
        case Mips64Op::Add:
        case Mips64Op::DaddU:
        case Mips64Op::Dadd:
        case Mips64Op::Subu:
        case Mips64Op::Sub:
        case Mips64Op::Dsubu:
        case Mips64Op::Dsub:
        case Mips64Op::And:
        case Mips64Op::Or:
        case Mips64Op::Xor:
        case Mips64Op::Nor:
        case Mips64Op::Slt:
        case Mips64Op::Sltu:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, $%u", name, decoded.rd,
                          decoded.rs, decoded.rt);
            break;
        case Mips64Op::Movn:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, $%u", name,
                          decoded.rd, decoded.rs, decoded.rt);
            break;
        case Mips64Op::Dclz:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u", name,
                          decoded.rd, decoded.rs);
            break;
        case Mips64Op::Mult:
        case Mips64Op::Multu:
        case Mips64Op::Div:
        case Mips64Op::Divu:
        case Mips64Op::Dmult:
        case Mips64Op::Dmultu:
        case Mips64Op::Ddiv:
        case Mips64Op::Ddivu:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u", name, decoded.rs,
                          decoded.rt);
            break;
        case Mips64Op::Mfhi:
        case Mips64Op::Mflo:
            std::snprintf(buffer, sizeof(buffer), "%s $%u", name, decoded.rd);
            break;
        case Mips64Op::Mthi:
        case Mips64Op::Mtlo:
            std::snprintf(buffer, sizeof(buffer), "%s $%u", name, decoded.rs);
            break;
        case Mips64Op::Sllv:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, $%u", name,
                          decoded.rd, decoded.rt, decoded.rs);
            break;
        case Mips64Op::Dsllv:
        case Mips64Op::Dsrlv:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, $%u", name,
                          decoded.rd, decoded.rt, decoded.rs);
            break;
        case Mips64Op::Dext:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u, %u", name,
                          decoded.rt, decoded.rs, decoded.sa,
                          static_cast<unsigned>(decoded.rd) + 1U);
            break;
        case Mips64Op::Ext:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u, %u", name,
                          decoded.rt, decoded.rs, decoded.sa,
                          static_cast<unsigned>(decoded.rd) + 1U);
            break;
        case Mips64Op::Dextm:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u, %u", name,
                          decoded.rt, decoded.rs, decoded.sa,
                          static_cast<unsigned>(decoded.rd) + 33U);
            break;
        case Mips64Op::Dinsu:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u, %u", name,
                          decoded.rt, decoded.rs,
                          static_cast<unsigned>(decoded.sa) + 32U,
                          static_cast<unsigned>(decoded.rd) - decoded.sa + 1U);
            break;
        case Mips64Op::Dins:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u, %u", name,
                          decoded.rt, decoded.rs, decoded.sa,
                          static_cast<unsigned>(decoded.rd) - decoded.sa + 1U);
            break;
        case Mips64Op::Sll:
        case Mips64Op::Srl:
        case Mips64Op::Sra:
        case Mips64Op::Dsll:
        case Mips64Op::Dsrl:
        case Mips64Op::Dsra:
        case Mips64Op::Dsll32:
        case Mips64Op::Dsrl32:
        case Mips64Op::Dsra32:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u", name, decoded.rd,
                          decoded.rt, decoded.sa);
            break;
        case Mips64Op::Beq:
        case Mips64Op::Bne:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %d", name, decoded.rs,
                          decoded.rt, static_cast<int>(static_cast<int16_t>(decoded.imm)));
            break;
        case Mips64Op::Bltz:
        case Mips64Op::Bgez:
        case Mips64Op::Bltzl:
        case Mips64Op::Bgezl:
        case Mips64Op::Bltzal:
        case Mips64Op::Bgezal:
        case Mips64Op::Bltzall:
        case Mips64Op::Bgezall:
        case Mips64Op::Blez:
        case Mips64Op::Bgtz:
        case Mips64Op::Blezl:
        case Mips64Op::Bgtzl:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, %d", name, decoded.rs,
                          static_cast<int>(static_cast<int16_t>(decoded.imm)));
            break;
        case Mips64Op::Mfc0:
        case Mips64Op::Mtc0:
        case Mips64Op::Dmfc0:
        case Mips64Op::Dmtc0:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, %u", name, decoded.rt,
                          decoded.rd, decoded.sel);
            break;
        case Mips64Op::Di:
        case Mips64Op::Ei:
            std::snprintf(buffer, sizeof(buffer), "%s $%u", name, decoded.rt);
            break;
        case Mips64Op::J:
        case Mips64Op::Jal:
            std::snprintf(buffer, sizeof(buffer), "%s 0x%X", name, decoded.index << 2);
            break;
        case Mips64Op::Jr:
        case Mips64Op::JrHb:
            std::snprintf(buffer, sizeof(buffer), "%s $%u", name, decoded.rs);
            break;
        case Mips64Op::Jalr:
        case Mips64Op::JalrHb:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u", name, decoded.rd, decoded.rs);
            break;
        case Mips64Op::Eret:
        case Mips64Op::Syscall:
        case Mips64Op::Break:
        case Mips64Op::Tlbp:
        case Mips64Op::Tlbr:
        case Mips64Op::Tlbwi:
        case Mips64Op::Tlbwr:
        case Mips64Op::Ehb:
        case Mips64Op::Sync:
            std::snprintf(buffer, sizeof(buffer), "%s", name);
            break;
        case Mips64Op::Tne:
            std::snprintf(buffer, sizeof(buffer), "%s $%u, $%u, 0x%x", name,
                          decoded.rs, decoded.rt, decoded.code);
            break;
        default:
            std::snprintf(buffer, sizeof(buffer), "%s", name);
            break;
    }
    return std::string(buffer);
}

std::vector<uint8_t> Mips64Cpu::serialize() const {
    std::vector<uint8_t> blob(kSerializedSize, 0);
    blob[0] = 'M';
    blob[1] = 'P';
    blob[2] = '6';
    blob[3] = '2';
    blob[4] = kSerializationVersion;  // v6: appends the CPU-local LL reservation
    blob[5] = static_cast<uint8_t>(endianness_);
    // bytes 6..7 reserved (zero)

    auto store64 = [&](std::size_t offset, uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            blob[offset + static_cast<std::size_t>(i)] =
                static_cast<uint8_t>((value >> (8 * i)) & 0xFFU);
        }
    };
    for (unsigned i = 0; i < kNumGpr; ++i) {
        store64(8 + static_cast<std::size_t>(i) * 8, gpr_[i]);
    }
    store64(8 + 32 * 8, pc_);
    store64(8 + 32 * 8 + 8, hi_);
    store64(8 + 32 * 8 + 16, lo_);
    blob[8 + 32 * 8 + 24] = delayArmed_ ? 1 : 0;
    store64(8 + 32 * 8 + 25, delayTarget_);
    store64(8 + 32 * 8 + 33, delayBranch_);
    const uint32_t fault = static_cast<uint32_t>(fault_);
    const std::size_t faultOffset = 8 + 32 * 8 + 41;
    for (int i = 0; i < 4; ++i) {
        blob[faultOffset + static_cast<std::size_t>(i)] =
            static_cast<uint8_t>((fault >> (8 * i)) & 0xFFU);
    }
    const std::size_t cp0Offset = faultOffset + 4;
    store64(cp0Offset, status_);
    store64(cp0Offset + 8, cause_);
    store64(cp0Offset + 16, epc_);
    store64(cp0Offset + 24, errorEpc_);
    store64(cp0Offset + 32, badVAddr_);
    store64(cp0Offset + 40, ebase_);
    store64(cp0Offset + 48, count_);
    store64(cp0Offset + 56, compare_);
    // MIPS64-3 TLB management registers (offset 373, 9 x u64).
    const std::size_t tlbOffset = cp0Offset + 64;
    store64(tlbOffset, index_);
    store64(tlbOffset + 8, random_);
    store64(tlbOffset + 16, entryHi_);
    store64(tlbOffset + 24, entryLo0_);
    store64(tlbOffset + 32, entryLo1_);
    store64(tlbOffset + 40, pageMask_);
    store64(tlbOffset + 48, wired_);
    store64(tlbOffset + 56, context_);
    store64(tlbOffset + 64, xcontext_);
    // TLB entries (offset 445, 16 x 32 bytes).
    std::size_t entryOffset = tlbOffset + 72;
    for (unsigned i = 0; i < kTlbEntries; ++i) {
        const Mips64TlbEntry& entry = tlb_[i];
        store64(entryOffset, entry.vpn2);
        for (int b = 0; b < 4; ++b) {
            blob[entryOffset + 8 + static_cast<std::size_t>(b)] =
                static_cast<uint8_t>((entry.pfn0 >> (8 * b)) & 0xFFU);
            blob[entryOffset + 12 + static_cast<std::size_t>(b)] =
                static_cast<uint8_t>((entry.pfn1 >> (8 * b)) & 0xFFU);
        }
        blob[entryOffset + 16] = static_cast<uint8_t>(entry.mask & 0xFFU);
        blob[entryOffset + 17] = static_cast<uint8_t>((entry.mask >> 8) & 0xFFU);
        blob[entryOffset + 18] = entry.asid;
        blob[entryOffset + 19] = entry.c0;
        blob[entryOffset + 20] = entry.c1;
        uint8_t flags = 0;
        if (entry.v0) flags |= 0x01U;
        if (entry.d0) flags |= 0x02U;
        if (entry.v1) flags |= 0x04U;
        if (entry.d1) flags |= 0x08U;
        if (entry.g) flags |= 0x10U;
        if (entry.badMask) flags |= 0x20U;
        blob[entryOffset + 21] = flags;
        // bytes 22..31 reserved (zero)
        entryOffset += 32;
    }
    const std::size_t reservationOffset = kSerializedSizeV5;
    blob[reservationOffset] = reservation_.valid ? 1 : 0;
    blob[reservationOffset + 1] = reservation_.size;
    blob[reservationOffset + 2] = reservation_.cacheAttribute;
    // reservationOffset + 3 is reserved and remains zero.
    store64(reservationOffset + 4, reservation_.virtualAddress);
    store64(reservationOffset + 12, reservation_.physicalAddress);
    store64(reservationOffset + 20, reservation_.backingId);
    store64(reservationOffset + 28, reservation_.granuleOffset);
    store64(reservationOffset + 36, reservation_.generation);
    return blob;
}

bool Mips64Cpu::deserialize(const uint8_t* data, std::size_t size) {
    // Staged validation: every field is checked before any live state is
    // touched, so invalid or truncated blobs leave the CPU untouched.
    if (data == nullptr || size < 8) {
        return false;
    }
    if (data[0] != 'M' || data[1] != 'P' || data[2] != '6' || data[3] != '2') {
        return false;
    }
    // v1 ('MP61') and v2 blobs are rejected by size and version. v3/v4 share
    // this byte layout but carry the legacy full-width VPN2 and pre-MIPS64-5
    // XContext interpretation. Canonical legacy state is normalized below.
    const uint8_t version = data[4];
    if (version != kSerializationVersion && version != kSerializationVersionV5 &&
        version != kSerializationVersionV4 &&
        version != kSerializationVersionV3) {
        return false;
    }
    if ((version == kSerializationVersion && size != kSerializedSize) ||
        (version != kSerializationVersion && size != kSerializedSizeV5)) {
        return false;
    }
    if (data[6] != 0 || data[7] != 0) {
        return false;  // reserved header bytes must remain zero
    }
    if (data[5] != static_cast<uint8_t>(Mips64Endianness::Little) &&
        data[5] != static_cast<uint8_t>(Mips64Endianness::Big)) {
        return false;
    }

    auto load64 = [&](std::size_t offset) {
        uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            value |= static_cast<uint64_t>(data[offset + static_cast<std::size_t>(i)])
                     << (8 * i);
        }
        return value;
    };
    Mips64ReservationState reservation;
    if (version == kSerializationVersion) {
        constexpr std::size_t reservationOffset = kSerializedSizeV5;
        if (data[reservationOffset] > 1 || data[reservationOffset + 3] != 0) {
            return false;
        }
        reservation.valid = data[reservationOffset] != 0;
        reservation.size = data[reservationOffset + 1];
        reservation.cacheAttribute = data[reservationOffset + 2];
        reservation.virtualAddress = load64(reservationOffset + 4);
        reservation.physicalAddress = load64(reservationOffset + 12);
        reservation.backingId = load64(reservationOffset + 20);
        reservation.granuleOffset = load64(reservationOffset + 28);
        reservation.generation = load64(reservationOffset + 36);
        if (reservation.valid) {
            const bool supportedSize = reservation.size == 4 || reservation.size == 8;
            const uint64_t reservationSize = supportedSize ? reservation.size : 1;
            if (!supportedSize || !supportsMips64LlScCacheAttribute(reservation.cacheAttribute) ||
                (reservation.virtualAddress & (reservationSize - 1)) != 0 ||
                reservation.physicalAddress >=
                    ia64::kPhysicalAddressLimit - (reservationSize - 1) ||
                (reservation.physicalAddress & (reservationSize - 1)) != 0 ||
                reservation.backingId == 0 ||
                (reservation.granuleOffset & 15U) != 0 ||
                reservation.generation == std::numeric_limits<uint64_t>::max()) {
                return false;
            }
        } else if (reservation.size != 0 || reservation.cacheAttribute != 0 ||
                   reservation.virtualAddress != 0 || reservation.physicalAddress != 0 ||
                   reservation.backingId != 0 || reservation.granuleOffset != 0 ||
                   reservation.generation != 0) {
            return false;
        }
    }
    std::array<uint64_t, kNumGpr> gpr{};
    for (unsigned i = 0; i < kNumGpr; ++i) {
        gpr[i] = load64(8 + static_cast<std::size_t>(i) * 8);
    }
    gpr[kZeroReg] = 0;  // $zero is hardwired even across snapshots
    const uint64_t pc = load64(8 + 32 * 8);
    const uint64_t hi = load64(8 + 32 * 8 + 8);
    const uint64_t lo = load64(8 + 32 * 8 + 16);
    const bool delayArmed = data[8 + 32 * 8 + 24] == 1;
    if (data[8 + 32 * 8 + 24] > 1) {
        return false;
    }
    const uint64_t delayTarget = load64(8 + 32 * 8 + 25);
    const uint64_t delayBranch = load64(8 + 32 * 8 + 33);
    const std::size_t faultOffset = 8 + 32 * 8 + 41;
    uint32_t fault = 0;
    for (int i = 0; i < 4; ++i) {
        fault |= static_cast<uint32_t>(data[faultOffset + static_cast<std::size_t>(i)])
                 << (8 * i);
    }
    if (fault > static_cast<uint32_t>(Mips64Fault::TlbModified)) {
        return false;
    }
    const std::size_t cp0Offset = faultOffset + 4;
    const uint64_t status = load64(cp0Offset);
    const uint64_t cause = load64(cp0Offset + 8);
    const uint64_t epc = load64(cp0Offset + 16);
    const uint64_t errorEpc = load64(cp0Offset + 24);
    const uint64_t badVAddr = load64(cp0Offset + 32);
    const uint64_t ebase = load64(cp0Offset + 40);
    const uint64_t count = load64(cp0Offset + 48);
    const uint64_t compare = load64(cp0Offset + 56);
    // TLB management registers.
    const std::size_t tlbOffset = cp0Offset + 64;
    const uint64_t index = load64(tlbOffset);
    const uint64_t random = load64(tlbOffset + 8);
    uint64_t entryHi = load64(tlbOffset + 16);
    const uint64_t entryLo0 = load64(tlbOffset + 24);
    const uint64_t entryLo1 = load64(tlbOffset + 32);
    const uint64_t pageMask = load64(tlbOffset + 40);
    const uint64_t wired = load64(tlbOffset + 48);
    const uint64_t context = load64(tlbOffset + 56);
    uint64_t xcontext = load64(tlbOffset + 64);
    // Interrupt state (MIPS64-4 / 4R1). Cause bits must lie in the implemented
    // set. A v3 blob that sets IV (bit 23) or DC (bit 27) was written with the
    // MIPS64-4 bit assignment and cannot be interpreted unambiguously.
    if ((cause & ~kCauseImplementedMask) != 0 ||
        (cause & kCauseIpExternalSerializedMask) != 0) {
        return false;
    }
    if (version == kSerializationVersionV3 && (cause & (kCauseBitIv | kCauseBitDc)) != 0) {
        return false;
    }
    if ((status & ~kStatusWritableMask) != 0) {
        return false;
    }
    if ((ebase & ~kEBaseWritableMask) != 0) {
        return false;
    }
    if ((count >> 32) != 0 || (compare >> 32) != 0) {
        return false;  // Count/Compare are 32-bit registers
    }
    if (!delayArmed && (delayTarget != 0 || delayBranch != 0)) {
        return false;  // delay fields are only meaningful while armed
    }
    if ((index & ~kIndexWritableMask) != 0) {
        return false;
    }
    if (random >= kTlbEntries) {
        return false;
    }
    if (version < kSerializationVersionV5) {
        constexpr uint64_t legacyEntryHiVpnMask = 0xFFFFFFFFFFFFE000ULL;
        constexpr uint64_t legacyEntryHiWritableMask = legacyEntryHiVpnMask |
                                                       kEntryHiAsidMask;
        constexpr uint64_t legacyFillMask = 0x3FFFFF0000000000ULL;  // old EntryHi[61:40]
        if ((entryHi & ~legacyEntryHiWritableMask) != 0) {
            return false;
        }
        const uint64_t region = (entryHi & kEntryHiRegionMask) >> 62;
        const uint64_t fill = entryHi & legacyFillMask;
        const uint64_t canonicalFill = region == 3 ? legacyFillMask : 0ULL;
        if (fill != canonicalFill) {
            return false;
        }
        entryHi = (entryHi & kEntryHiAsidMask) |
                  (entryHi & (kEntryHiRegionMask | kEntryHiVpn2Mask));
    } else if ((entryHi & ~kEntryHiWritableMask) != 0) {
        return false;
    }
    if ((entryLo0 & ~kEntryLoWritableMask) != 0 || (entryLo1 & ~kEntryLoWritableMask) != 0) {
        return false;
    }
    if ((pageMask & ~kPageMaskWritableMask) != 0) {
        return false;
    }
    if (wired > kTlbMaxWired) {
        return false;
    }
    if ((context >> 32) != 0 || (context & 0xFULL) != 0) {
        return false;
    }
    if (version < kSerializationVersionV5) {
        constexpr uint64_t legacyXContextPteBaseMask = 0x000FFFFC00000000ULL;
        constexpr uint64_t legacyXContextDataMask = 0x00000003FFFFE000ULL;
        if ((xcontext & ~(legacyXContextPteBaseMask | legacyXContextDataMask)) != 0) {
            return false;
        }
        const uint64_t oldRegion = (xcontext >> 31) & 0x7ULL;
        if (oldRegion != 0 && oldRegion != 7) {
            return false;  // only old compatibility useg/kernel VPNs were producible
        }
        const uint64_t oldBadVpn2 = (xcontext >> 13) & 0x3FFFFULL;
        const uint64_t extendedBadVpn2 =
            (oldRegion == 7 ? (0x1FFULL << 18) : 0ULL) | oldBadVpn2;
        xcontext = (xcontext & legacyXContextPteBaseMask) |
                   ((oldRegion >> 1) << 31) | (extendedBadVpn2 << 4);
    } else if ((xcontext & 0xFULL) != 0) {
        return false;
    }
    // TLB entries.
    std::array<Mips64TlbEntry, kTlbEntries> tlb{};
    std::size_t entryOffset = tlbOffset + 72;
    for (unsigned i = 0; i < kTlbEntries; ++i) {
        Mips64TlbEntry entry;
        entry.vpn2 = load64(entryOffset);
        if (version < kSerializationVersionV5) {
            constexpr uint64_t legacyTlbVpnMask = 0x0007FFFFFFFFFFFFULL;
            constexpr uint64_t legacyFillMask = 0x0001FFFFF8000000ULL; // old vpn2[48:27]
            constexpr uint64_t vpn2LowMask = (1ULL << (kMips64SegBits - 13)) - 1ULL;
            if ((entry.vpn2 & ~legacyTlbVpnMask) != 0) {
                return false;
            }
            const uint64_t region = (entry.vpn2 >> 49) & 0x3ULL;
            const uint64_t fill = entry.vpn2 & legacyFillMask;
            const uint64_t canonicalFill = region == 3 ? legacyFillMask : 0ULL;
            if (fill != canonicalFill) {
                return false;
            }
            entry.vpn2 = (region << 49) | (entry.vpn2 & vpn2LowMask);
        } else if ((entry.vpn2 & ~kTlbVpn2Mask) != 0) {
            return false;
        }
        uint32_t pfn0 = 0, pfn1 = 0;
        for (int b = 0; b < 4; ++b) {
            pfn0 |= static_cast<uint32_t>(data[entryOffset + 8 + static_cast<std::size_t>(b)])
                    << (8 * b);
            pfn1 |= static_cast<uint32_t>(data[entryOffset + 12 + static_cast<std::size_t>(b)])
                    << (8 * b);
        }
        if ((pfn0 & ~kEntryLoPfnMask) != 0 || (pfn1 & ~kEntryLoPfnMask) != 0) {
            return false;
        }
        entry.pfn0 = pfn0;
        entry.pfn1 = pfn1;
        entry.mask = static_cast<uint16_t>(data[entryOffset + 16]) |
                     (static_cast<uint16_t>(data[entryOffset + 17]) << 8);
        if ((entry.mask & ~0xFFFU) != 0) {
            return false;
        }
        entry.asid = data[entryOffset + 18];
        entry.c0 = data[entryOffset + 19];
        entry.c1 = data[entryOffset + 20];
        if (entry.c0 > 7 || entry.c1 > 7) {
            return false;
        }
        const uint8_t flags = data[entryOffset + 21];
        if ((flags & ~0x3FU) != 0) {
            return false;
        }
        entry.v0 = (flags & 0x01U) != 0;
        entry.d0 = (flags & 0x02U) != 0;
        entry.v1 = (flags & 0x04U) != 0;
        entry.d1 = (flags & 0x08U) != 0;
        entry.g = (flags & 0x10U) != 0;
        entry.badMask = (flags & 0x20U) != 0;
        if (entry.badMask != !isSupportedPageMask(entry.mask)) {
            return false;  // flag must agree with the stored mask
        }
        for (int b = 22; b < 32; ++b) {
            if (data[entryOffset + static_cast<std::size_t>(b)] != 0) {
                return false;
            }
        }
        tlb[i] = entry;
        entryOffset += 32;
    }
    // All checks passed: commit.
    gpr_ = gpr;
    pc_ = pc;
    hi_ = hi;
    lo_ = lo;
    delayArmed_ = delayArmed;
    delayTarget_ = delayTarget;
    delayBranch_ = delayBranch;
    fault_ = static_cast<Mips64Fault>(fault);
    status_ = status;
    cause_ = cause;
    epc_ = epc;
    errorEpc_ = errorEpc;
    badVAddr_ = badVAddr;
    ebase_ = ebase;
    count_ = count;
    compare_ = compare;
    index_ = index;
    random_ = random;
    entryHi_ = entryHi;
    entryLo0_ = static_cast<uint32_t>(entryLo0);
    entryLo1_ = static_cast<uint32_t>(entryLo1);
    pageMask_ = static_cast<uint32_t>(pageMask);
    wired_ = wired;
    context_ = static_cast<uint32_t>(context);
    xcontext_ = xcontext;
    tlb_ = tlb;
    reservation_ = reservation;
    // Endianness is part of the snapshot so round trips preserve config.
    endianness_ = static_cast<Mips64Endianness>(data[5]);
    lastError_.clear();
    return true;
}

void Mips64Cpu::SwapArchitecturalState(Mips64Cpu& other) noexcept {
    using std::swap;
    gpr_.swap(other.gpr_);
    swap(pc_, other.pc_);
    swap(hi_, other.hi_);
    swap(lo_, other.lo_);
    swap(delayArmed_, other.delayArmed_);
    swap(delayTarget_, other.delayTarget_);
    swap(delayBranch_, other.delayBranch_);
    swap(status_, other.status_);
    swap(cause_, other.cause_);
    swap(epc_, other.epc_);
    swap(errorEpc_, other.errorEpc_);
    swap(badVAddr_, other.badVAddr_);
    swap(ebase_, other.ebase_);
    swap(count_, other.count_);
    swap(compare_, other.compare_);
    swap(index_, other.index_);
    swap(random_, other.random_);
    swap(entryHi_, other.entryHi_);
    swap(entryLo0_, other.entryLo0_);
    swap(entryLo1_, other.entryLo1_);
    swap(pageMask_, other.pageMask_);
    swap(wired_, other.wired_);
    swap(context_, other.context_);
    swap(xcontext_, other.xcontext_);
    tlb_.swap(other.tlb_);
    swap(reservation_, other.reservation_);
    swap(fault_, other.fault_);
    lastError_.swap(other.lastError_);
    swap(endianness_, other.endianness_);
}

std::string Mips64Cpu::toString() const {
    std::ostringstream out;
    out << "MIPS64r2 CPU (" << (isLittleEndian() ? "little" : "big") << "-endian)\n";
    out << "  PC: " << hex64(pc_) << "  HI: " << hex64(hi_) << "  LO: " << hex64(lo_)
        << "\n";
    out << "  delayArmed: " << (delayArmed_ ? "yes" : "no");
    if (delayArmed_) {
        out << "  delayTarget: " << hex64(delayTarget_)
            << "  delayBranch: " << hex64(delayBranch_);
    }
    out << "\n";
    out << "  CP0 Status: " << hex64(status_) << "  Cause: " << hex64(cause_)
        << "  EPC: " << hex64(epc_) << "\n";
    out << "  CP0 ErrorEPC: " << hex64(errorEpc_) << "  BadVAddr: " << hex64(badVAddr_)
        << "  EBase: " << hex64(ebase_) << "\n";
    out << "  CP0 Index: " << hex64(index_) << "  Random: " << hex64(random_)
        << "  Wired: " << hex64(wired_) << "\n";
    out << "  CP0 EntryHi: " << hex64(entryHi_) << "  PageMask: " << hex64(pageMask_)
        << "\n";
    out << "  CP0 EntryLo0: " << hex64(entryLo0_) << "  EntryLo1: " << hex64(entryLo1_)
        << "\n";
    out << "  CP0 Context: " << hex64(context_) << "  XContext: " << hex64(xcontext_)
        << "\n";
    out << "  CP0 Count: " << hex64(count_) << "  Compare: " << hex64(compare_)
        << "  vector: " << hex64(exceptionVector()) << "\n";
    out << "  fault: " << faultName(fault_);
    if (!lastError_.empty()) {
        out << " (" << lastError_ << ")";
    }
    out << "\n";
    static const char* kNames[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
                                     "t0",   "t1", "t2", "t3", "t4", "t5", "t6", "t7",
                                     "s0",   "s1", "s2", "s3", "s4", "s5", "s6", "s7",
                                     "t8",   "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
    for (unsigned i = 0; i < kNumGpr; ++i) {
        char line[96];
        std::snprintf(line, sizeof(line), "  $%-4s (%2u): %s\n", kNames[i], i,
                      hex64(readGpr(i)).c_str());
        out << line;
    }
    return out.str();
}

const char* Mips64Cpu::faultName(Mips64Fault fault) {
    switch (fault) {
        case Mips64Fault::None: return "None";
        case Mips64Fault::MisalignedFetch: return "MisalignedFetch";
        case Mips64Fault::MemoryFaultFetch: return "MemoryFaultFetch";
        case Mips64Fault::ReservedInstruction: return "ReservedInstruction";
        case Mips64Fault::UnsupportedInstruction: return "UnsupportedInstruction";
        case Mips64Fault::MisalignedLoad: return "MisalignedLoad";
        case Mips64Fault::MisalignedStore: return "MisalignedStore";
        case Mips64Fault::MemoryFaultLoad: return "MemoryFaultLoad";
        case Mips64Fault::MemoryFaultStore: return "MemoryFaultStore";
        case Mips64Fault::BranchInDelaySlot: return "BranchInDelaySlot";
        case Mips64Fault::MisalignedBranchTarget: return "MisalignedBranchTarget";
        case Mips64Fault::Cp0Violation: return "Cp0Violation";
        case Mips64Fault::SyscallTrap: return "SyscallTrap";
        case Mips64Fault::BreakTrap: return "BreakTrap";
        case Mips64Fault::TrapException: return "TrapException";
        case Mips64Fault::OverflowTrap: return "OverflowTrap";
        case Mips64Fault::PrivilegeViolation: return "PrivilegeViolation";
        case Mips64Fault::AddressErrorFetch: return "AddressErrorFetch";
        case Mips64Fault::AddressErrorLoad: return "AddressErrorLoad";
        case Mips64Fault::AddressErrorStore: return "AddressErrorStore";
        case Mips64Fault::TlbRefillFetch: return "TlbRefillFetch";
        case Mips64Fault::TlbRefillLoad: return "TlbRefillLoad";
        case Mips64Fault::TlbRefillStore: return "TlbRefillStore";
        case Mips64Fault::TlbInvalidFetch: return "TlbInvalidFetch";
        case Mips64Fault::TlbInvalidLoad: return "TlbInvalidLoad";
        case Mips64Fault::TlbInvalidStore: return "TlbInvalidStore";
        case Mips64Fault::TlbModified: return "TlbModified";
        default: return "Unknown";
    }
}

const char* Mips64Cpu::opName(Mips64Op op) {
    switch (op) {
        case Mips64Op::Lui: return "lui";
        case Mips64Op::Ori: return "ori";
        case Mips64Op::Andi: return "andi";
        case Mips64Op::Xori: return "xori";
        case Mips64Op::Addiu: return "addiu";
        case Mips64Op::Addi: return "addi";
        case Mips64Op::Daddiu: return "daddiu";
        case Mips64Op::Daddi: return "daddi";
        case Mips64Op::Addu: return "addu";
        case Mips64Op::Add: return "add";
        case Mips64Op::DaddU: return "daddu";
        case Mips64Op::Dadd: return "dadd";
        case Mips64Op::Subu: return "subu";
        case Mips64Op::Sub: return "sub";
        case Mips64Op::Dsubu: return "dsubu";
        case Mips64Op::Dsub: return "dsub";
        case Mips64Op::And: return "and";
        case Mips64Op::Or: return "or";
        case Mips64Op::Xor: return "xor";
        case Mips64Op::Nor: return "nor";
        case Mips64Op::Slt: return "slt";
        case Mips64Op::Sltu: return "sltu";
        case Mips64Op::Slti: return "slti";
        case Mips64Op::Sltiu: return "sltiu";
        case Mips64Op::Sll: return "sll";
        case Mips64Op::Srl: return "srl";
        case Mips64Op::Sra: return "sra";
        case Mips64Op::Dsll: return "dsll";
        case Mips64Op::Dsrl: return "dsrl";
        case Mips64Op::Dsra: return "dsra";
        case Mips64Op::Mult: return "mult";
        case Mips64Op::Multu: return "multu";
        case Mips64Op::Div: return "div";
        case Mips64Op::Divu: return "divu";
        case Mips64Op::Dmult: return "dmult";
        case Mips64Op::Dmultu: return "dmultu";
        case Mips64Op::Ddiv: return "ddiv";
        case Mips64Op::Ddivu: return "ddivu";
        case Mips64Op::Mfhi: return "mfhi";
        case Mips64Op::Mflo: return "mflo";
        case Mips64Op::Mthi: return "mthi";
        case Mips64Op::Mtlo: return "mtlo";
        case Mips64Op::Lb: return "lb";
        case Mips64Op::Lbu: return "lbu";
        case Mips64Op::Lh: return "lh";
        case Mips64Op::Lhu: return "lhu";
        case Mips64Op::Lw: return "lw";
        case Mips64Op::Lwu: return "lwu";
        case Mips64Op::Ll: return "ll";
        case Mips64Op::Ld: return "ld";
        case Mips64Op::Lld: return "lld";
        case Mips64Op::Sb: return "sb";
        case Mips64Op::Sh: return "sh";
        case Mips64Op::Sw: return "sw";
        case Mips64Op::Sc: return "sc";
        case Mips64Op::Sd: return "sd";
        case Mips64Op::Scd: return "scd";
        case Mips64Op::Beq: return "beq";
        case Mips64Op::Bne: return "bne";
        case Mips64Op::Bltz: return "bltz";
        case Mips64Op::Bgez: return "bgez";
        case Mips64Op::Bltzal: return "bltzal";
        case Mips64Op::Bgezal: return "bgezal";
        case Mips64Op::Bltzl: return "bltzl";
        case Mips64Op::Bgezl: return "bgezl";
        case Mips64Op::Bltzall: return "bltzall";
        case Mips64Op::Bgezall: return "bgezall";
        case Mips64Op::Blez: return "blez";
        case Mips64Op::Bgtz: return "bgtz";
        case Mips64Op::Blezl: return "blezl";
        case Mips64Op::Bgtzl: return "bgtzl";
        case Mips64Op::J: return "j";
        case Mips64Op::Jal: return "jal";
        case Mips64Op::Jr: return "jr";
        case Mips64Op::Jalr: return "jalr";
        case Mips64Op::JrHb: return "jr.hb";
        case Mips64Op::JalrHb: return "jalr.hb";
        case Mips64Op::Mfc0: return "mfc0";
        case Mips64Op::Mtc0: return "mtc0";
        case Mips64Op::Dmfc0: return "dmfc0";
        case Mips64Op::Dmtc0: return "dmtc0";
        case Mips64Op::Di: return "di";
        case Mips64Op::Ei: return "ei";
        case Mips64Op::Ehb: return "ehb";
        case Mips64Op::Eret: return "eret";
        case Mips64Op::Syscall: return "syscall";
        case Mips64Op::Break: return "break";
        case Mips64Op::Tne: return "tne";
        case Mips64Op::Tlbp: return "tlbp";
        case Mips64Op::Tlbr: return "tlbr";
        case Mips64Op::Tlbwi: return "tlbwi";
        case Mips64Op::Tlbwr: return "tlbwr";
        case Mips64Op::Dsrl32: return "dsrl32";
        case Mips64Op::Sllv: return "sllv";
        case Mips64Op::Dext: return "dext";
        case Mips64Op::Ext: return "ext";
        case Mips64Op::Dextm: return "dextm";
        case Mips64Op::Dinsu: return "dinsu";
        case Mips64Op::Dins: return "dins";
        case Mips64Op::Movn: return "movn";
        case Mips64Op::Dclz: return "dclz";
        case Mips64Op::Sync: return "sync";
        case Mips64Op::Dsllv: return "dsllv";
        case Mips64Op::Dsrlv: return "dsrlv";
        case Mips64Op::Dsll32: return "dsll32";
        case Mips64Op::Dsra32: return "dsra32";
        default: return "invalid";
    }
}

}  // namespace mips64
