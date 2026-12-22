#include "ia64_decoders.h"
#include "ia64_formats.h"
#include "ia64_decoders.h"
#include "decoder.h"
#include <iostream>

namespace ia64 {
namespace decoder {

/**
 * I-Type Instruction Decoder
 * 
 * Handles non-ALU integer operations:
 * - Shift operations (variable and immediate)
 * - Deposit/extract operations
 * - Zero/sign extend operations
 * - ALLOC (register stack allocation)
 * - Move to/from application registers
 * - Multimedia operations
 * 
 * Major opcodes: 0, 4, 5, 7
 */

// Forward declarations of helper functions
static bool decodeMixedI(uint64_t raw, uint8_t x, uint8_t x2, uint8_t x3,
                         uint8_t x6, formats::IFormat& result);
static bool decodeTest(uint64_t raw, formats::IFormat& result);
static bool decodeDepositExtract(uint64_t raw, uint8_t x, uint8_t x2, formats::IFormat& result);
static bool decodeShift(uint64_t raw, uint8_t x2, uint8_t x6, formats::IFormat& result);

// ITypeDecoder::decode implementation
bool ITypeDecoder::decode(uint64_t raw_instruction, formats::IFormat& result) {
        // Extract common fields
        result.qp = formats::extractBits(raw_instruction, 0, 6);
        result.r1 = formats::extractBits(raw_instruction, 6, 7);
        result.r2 = formats::extractBits(raw_instruction, 13, 7);
        result.r3 = formats::extractBits(raw_instruction, 20, 7);
        
        // Extract major opcode (bits 37-40)
        uint8_t major = formats::extractBits(raw_instruction, 37, 4);
        
        // Extract extended opcode fields
        uint8_t x = formats::extractBits(raw_instruction, 27, 1);
        uint8_t x2 = formats::extractBits(raw_instruction, 28, 2);
        // Major opcode 5 places its I10/I11 opcode extensions above the
        // immediate fields; using the shift fields here misdecodes extr.u as shrp.
        uint8_t major5_x = static_cast<uint8_t>(formats::extractBits(raw_instruction, 33, 1));
        uint8_t major5_x2 = static_cast<uint8_t>(formats::extractBits(raw_instruction, 34, 2));
        uint8_t x3 = formats::extractBits(raw_instruction, 33, 3);
        uint8_t x6 = formats::extractBits(raw_instruction, 27, 6);
        
        // Build full opcode
        result.opcode = (major << 4) | (x6 & 0xF);
        
        // Decode based on major opcode
        switch (major) {
            case 0x0:   // Mixed I-type operations
                return decodeMixedI(raw_instruction, x, x2, x3, x6, result);
                
            case 0x4: // Register-source DEP uses the I2 major-4 encoding.
                // Binutils names this form Op(4) with operands
                // {R1, R2, R3, CPOS6c, LEN4}.  CPOS6c is the complement of
                // bits 31:36, while LEN4 is bits 27:30 plus one.  Reuse the
                // existing DEP execution path, which expects an architectural
                // position and the encoded length-minus-one in its immediate.
                result.opcode = 0x50; // DEP
                result.pos = static_cast<uint8_t>(
                    0x3F - formats::extractBits(raw_instruction, 31, 6));
                result.len = formats::extractBits(raw_instruction, 27, 4);
                return true;

            case 0x5: { // Deposit/extract operations
                // I7 fixed-count SHL is encoded in the major-5 space as the
                // architectural DEP.Z alias used by IA-64 assemblers.  Its
                // count is the complement-position field (63 - cpos), while
                // the ordinary register fields still name r1 and r2.  This
                // form must be recognized before the major-5 deposit/extract
                // decoder, otherwise authentic ELILO instructions such as
                // "shl r20=r19,32" are misread as EXTR.
                const uint8_t cpos =
                    static_cast<uint8_t>(formats::extractBits(raw_instruction, 20, 6));
                const uint8_t encodedLen =
                    static_cast<uint8_t>(formats::extractBits(raw_instruction, 27, 6));
                const bool major5FixedShlAlias =
                    major5_x == 1 && major5_x2 == 1 &&
                    formats::extractBits(raw_instruction, 26, 1) == 0 &&
                    // The SHL pseudo-op is DEP.Z with len == 64-count;
                    // cpos is 63-count and len is encoded as len-1.
                    encodedLen == cpos;
                if (major5FixedShlAlias) {
                    result.opcode = 0x70; // SHL
                    result.has_imm = true;
                    result.count = static_cast<uint8_t>(0x3F - cpos);
                    return true;
                }
                // dep.z r1=r2,cpos6a,len6 uses the same OpX2XYb(5,1,1,0)
                // encoding as the fixed-count SHL pseudo-op but with
                // LEN6 != CPOS6a.  Without this case the fall-through
                // opcode (0x51) collides with EXTR, which silently turned
                // the kernel's pcpu_setup_first_chunk "dep.z r46=r46,14,18"
                // into an extract of r49 and produced pcpu_unit_size == 0.
                const bool major5DepZForm =
                    major5_x == 1 && major5_x2 == 1 &&
                    formats::extractBits(raw_instruction, 26, 1) == 0 &&
                    encodedLen != cpos;
                if (major5DepZForm) {
                    result.opcode = 0x5E; // DEP.Z
                    result.pos = static_cast<uint8_t>(0x3F - cpos);
                    result.len = encodedLen;  // encoded length minus one
                    return true;
                }
                if (decodeTest(raw_instruction, result)) {
                    return true;
                }
                return decodeDepositExtract(raw_instruction, major5_x, major5_x2, result);
            }
                
            case 0x7:   // Shift operations
                return decodeShift(raw_instruction, x2, x6, result);
                
            default:
                return false;
        }
    }
    
// ITypeDecoder::toInstruction implementation
bool ITypeDecoder::toInstruction(const formats::IFormat& fmt, InstructionEx& instr) {
        instr.SetPredicate(fmt.qp);
        
        uint8_t op = fmt.opcode;
        
        // Shift operations (major 0x7)
        if ((op & 0xF0) == 0x70) {
            switch (op & 0x0F) {
                case 0x0: // SHL
                    instr = InstructionEx(InstructionType::SHL, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    if (fmt.has_imm) {
                        instr.SetOperands(fmt.r1, fmt.r2, 0);
                        instr.SetImmediate(fmt.count);
                    } else {
                        instr.SetOperands(fmt.r1, fmt.r2, fmt.r3);
                    }
                    return true;
                    
                case 0x1: // SHR
                    instr = InstructionEx(InstructionType::SHR, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    if (fmt.has_imm) {
                        instr.SetOperands(fmt.r1, fmt.r2, 0);
                        instr.SetImmediate(fmt.count);
                    } else {
                        // IA-64's variable SHR operands are encoded as
                        // {destination, source, count} = {r1, r3, r2},
                        // unlike SHL's {r1, r2, r3} ordering.
                        instr.SetOperands(fmt.r1, fmt.r3, fmt.r2);
                    }
                    return true;
                    
                case 0x2: // SHRA (arithmetic right shift)
                    instr = InstructionEx(InstructionType::SHRA, UnitType::I_UNIT);
                    if (fmt.has_imm) {
                        instr.SetOperands(fmt.r1, fmt.r2, 0);
                        instr.SetImmediate(fmt.count);
                    } else {
                        instr.SetOperands(fmt.r1, fmt.r2, fmt.r3);
                    }
                    return true;

                case 0x3: // POPCNT
                    instr = InstructionEx(InstructionType::POPCNT, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands(fmt.r1, fmt.r3, 0);
                    return true;

                case 0x5: // MUX2 (I4 halfword selection)
                    instr = InstructionEx(InstructionType::MUX2, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands(fmt.r1, fmt.r2, 0);
                    instr.SetImmediate(fmt.imm);
                    return true;

                case 0x4: // MUX1 (I21 byte permutation / broadcast)
                    instr = InstructionEx(InstructionType::MUX1, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands(fmt.r1, fmt.r2, 0);
                    instr.SetImmediate(fmt.imm);  // mux selector in bits 20:23
                    return true;
            }
        }
        
        // Deposit/extract operations (major 0x5)
        if ((op & 0xF0) == 0x50) {
            switch (op & 0x0F) {
                case 0x6: // SHRP
                    instr = InstructionEx(InstructionType::SHRP, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands(fmt.r1, fmt.r2, fmt.r3);
                    instr.SetImmediate(fmt.count);
                    return true;

                case 0x2: // TBIT.Z
                    instr = InstructionEx(InstructionType::TBIT_Z, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    instr.SetImmediate(fmt.pos);
                    return true;

                case 0x8: // TBIT.Z.UNC
                    instr = InstructionEx(InstructionType::TBIT_Z, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    instr.SetImmediate(fmt.pos);
                    instr.SetCompareCompleter(CompareCompleter::UNC);
                    return true;

                case 0x3: // TBIT.NZ
                    instr = InstructionEx(InstructionType::TBIT_NZ, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    instr.SetImmediate(fmt.pos);
                    return true;

                case 0x4: // TNAT.Z
                    instr = InstructionEx(InstructionType::TNAT_Z, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    return true;

                case 0x5: // TNAT.NZ
                    instr = InstructionEx(InstructionType::TNAT_NZ, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    return true;

                case 0x7: // TNAT.NZ.AND (authentic kernel encoding)
                    instr = InstructionEx(InstructionType::TNAT_NZ, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    instr.SetCompareCompleter(CompareCompleter::AND);
                    return true;

                case 0xD: // TBIT.Z.OR.ANDCM (parallel compare type)
                    instr = InstructionEx(InstructionType::TBIT_Z, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands4(fmt.r1, fmt.r3, 0, fmt.r2);
                    instr.SetCompareCompleter(CompareCompleter::OR_ANDCM);
                    instr.SetImmediate(fmt.pos);
                    return true;

                case 0xE: // DEP.Z (zero base)
                    instr = InstructionEx(InstructionType::DEP_Z, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands(fmt.r1, fmt.r2, 0);
                    instr.SetImmediate((fmt.len << 6) | fmt.pos);
                    return true;

                case 0x0: // DEP
                case 0xF: // DEP immediate merge form
                    instr = InstructionEx(InstructionType::DEP, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    if (fmt.has_imm) {
                        instr.SetOperands(fmt.r1, 0, fmt.r3);
                        // Encode pos/len plus an immediate-source marker and imm1.
                        instr.SetImmediate((fmt.len << 6) | fmt.pos |
                                           (1ULL << 12) | ((fmt.imm & 0x1) << 13));
                    } else {
                        instr.SetOperands(fmt.r1, fmt.r2, fmt.r3);
                        instr.SetImmediate((fmt.len << 6) | fmt.pos);
                    }
                    return true;
                    
                case 0x1: // EXTR
                    instr = InstructionEx(InstructionType::EXTR, UnitType::I_UNIT);
                    instr.SetPredicate(fmt.qp);
                    instr.SetOperands(fmt.r1, fmt.r3, 0);
                    instr.SetImmediate((fmt.len << 6) | fmt.pos);
                    return true;
            }
        }
        
        // Zero/sign extend operations and ALLOC
        switch (op) {
            case 0x10: // ZXT1
                instr = InstructionEx(InstructionType::ZXT1, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x11: // ZXT2
                instr = InstructionEx(InstructionType::ZXT2, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x12: // ZXT4
                instr = InstructionEx(InstructionType::ZXT4, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x14: // SXT1
                instr = InstructionEx(InstructionType::SXT1, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x15: // SXT2
                instr = InstructionEx(InstructionType::SXT2, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x16: // SXT4
                instr = InstructionEx(InstructionType::SXT4, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x1C: // CZX1.R
                instr = InstructionEx(InstructionType::CZX1_R, UnitType::I_UNIT);
                instr.SetPredicate(fmt.qp);
                instr.SetOperands(fmt.r1, fmt.r3, 0);
                return true;

            case 0x0C: // ALLOC
                instr = InstructionEx(InstructionType::ALLOC, UnitType::I_UNIT);
                instr.SetOperands(fmt.r1, 0, 0);
                // Encode SOF, SOL, SOR in immediate
                uint64_t alloc_imm = fmt.sof | (static_cast<uint64_t>(fmt.sol) << 7) |
                                     (static_cast<uint64_t>(fmt.sor) << 14);
                instr.SetImmediate(alloc_imm);
                return true;
        }
        
        return false;
    }
// Helper function implementations
static bool decodeTest(uint64_t raw, formats::IFormat& result) {
        const uint8_t x2a = static_cast<uint8_t>(formats::extractBits(raw, 34, 2));
        if (x2a != 0) {
            return false;
        }

        const bool bit12 = formats::extractBits(raw, 12, 1) != 0;
        const bool bit13 = formats::extractBits(raw, 13, 1) != 0;
        const bool bit19 = formats::extractBits(raw, 19, 1) != 0;
        const bool bit33 = formats::extractBits(raw, 33, 1) != 0;
        const bool bit36 = formats::extractBits(raw, 36, 1) != 0;

        const uint8_t tableIndex =
            static_cast<uint8_t>((bit19 ? 0x10 : 0) |
                                 (bit33 ? 0x08 : 0) |
                                 (bit36 ? 0x04 : 0) |
                                 (bit12 ? 0x02 : 0) |
                                 (bit13 ? 0x01 : 0));

        const bool plainTbitZ = tableIndex == 0x00 || tableIndex == 0x10;
        const bool tbitZUnc = tableIndex == 0x02 || tableIndex == 0x12;
        const bool plainTnatZ = tableIndex == 0x01;

        result.r1 = static_cast<uint8_t>(formats::extractBits(raw, 6, 6));
        result.r2 = static_cast<uint8_t>(formats::extractBits(raw, 27, 6));
        result.r3 = static_cast<uint8_t>(formats::extractBits(raw, 20, 7));
        result.pos = static_cast<uint8_t>(formats::extractBits(raw, 14, 6));
        // The authentic ELILO parallel test instructions use the same
        // table-indexed encoding as the plain forms. Keep unsupported
        // parallel encodings distinguished until their individual relation
        // semantics are implemented.
        result.opcode = (plainTbitZ || tbitZUnc) ? (tbitZUnc ? 0x58 : 0x52) :
                        (plainTnatZ ? 0x54 :
                         (tableIndex == 0x0C ? 0x5D :
                          (tableIndex == 0x07 ? 0x57 : 0x5E)));
        return true;
    }

static bool decodeMixedI(uint64_t raw, uint8_t x, uint8_t x2, uint8_t x3,
                              uint8_t x6, formats::IFormat& result) {
        // Major opcode 0 has many sub-types

        // Check for test bit (tbit) - x3 = 0, x6 = 0x10 (I16 format)
        // tbit.z p1, p2 = r3, pos6
        // tbit.z.unc p1, p2 = r3, pos6 (uncond form)
        if (x3 == 0 && x6 == 0x10) {
            // TBIT - test bit
            result.pos = formats::extractBits(raw, 20, 6);  // bits [20:25] - bit position
            // r1 and r2 are actually p1 and p2 (predicate destinations)
            result.opcode = 0x10;  // Mark as tbit
            return true;
        }

        // Check for test NaT (tnat) - x3 = 0, x6 = 0x11 (I17 format)
        // tnat.z p1, p2 = r3
        // tnat.z.unc p1, p2 = r3
        if (x3 == 0 && x6 == 0x11) {
            // TNAT - test NaT bit
            result.opcode = 0x11;  // Mark as tnat
            return true;
        }

        // Check for zero/sign extend (x3 = 0, x6 = 0x10-0x16)
        if (x3 == 0 && (x6 >= 0x10 && x6 <= 0x16)) {
            // Preserve the full opcode so toInstruction() can distinguish
            // ZXT1/ZXT2/ZXT4 and SXT1/SXT2/SXT4 instead of collapsing to the
            // low nibble.
            result.opcode = x6;
            return true;
        }

        // I29 czx1.r scans bytes from least to most significant and returns
        // the first zero byte's index (or 8 when no byte is zero).
        if (x3 == 0 && x6 == 0x1C) {
            result.opcode = x6;
            return true;
        }

        // Check for ALLOC (x3 = 0, x6 = 0x06)
        if (x3 == 0 && x6 == 0x06) {
            // ALLOC r1 = ar.pfs, sof, sol, sor
            result.sof = formats::extractBits(raw, 13, 7);  // bits [13:19]
            result.sol = formats::extractBits(raw, 20, 7);  // bits [20:26]
            result.sor = formats::extractBits(raw, 27, 4);  // bits [27:30]
            return true;
        }

        // Check for move to/from application registers
        if (x3 == 0 && (x6 == 0x2A || x6 == 0x32)) {
            // MOV to/from AR - simplified handling
            return true;
        }

        return true; // Allow unknown I-type for now
    }
static bool decodeDepositExtract(uint64_t raw, uint8_t x, uint8_t x2, formats::IFormat& result) {
        // Deposit and extract operations
        // DEP: r1[pos:pos+len-1] = r2[0:len-1]
        // EXTR: r1 = r3[pos:pos+len-1]

        if (x2 == 0x3 && x == 0x0) {
            result.count = formats::extractBits(raw, 27, 6);
            result.opcode = 0x56;
            return true;
        }
        
        result.pos = formats::extractBits(raw, 14, 6);   // Position
        result.len = formats::extractBits(raw, 27, 6);   // Encoded length

        if (x2 == 0x1) {
            result.opcode = 0x51;
            return true;
        }
        
        // OpX2X(5,3,1): dep r1 = imm1, r3, cpos6b, len6.
        // CPOS6b is encoded as 63 - pos, and IMM1 is bit 36.  Keep the
        // decoded position in architectural form for execution.
        if (x2 == 0x3 && x == 0x1) {
            result.pos = static_cast<uint8_t>(0x3F - result.pos);
            result.has_imm = true;
            result.imm = formats::extractBits(raw, 36, 1);
            result.opcode = 0x5F;
        }
        
        return true;
    }
static bool decodeShift(uint64_t raw, uint8_t x2, uint8_t x6, formats::IFormat& result) {
        // Shift operations: SHL, SHR, SHRA, and the I21 byte-permutation
        // instruction MUX1.  They share the major-7 opcode space and the
        // dispersed z_a/z_b/v_e/x2a/x2b/x2c fields.
        const uint8_t z_a = static_cast<uint8_t>(formats::extractBits(raw, 36, 1));
        const uint8_t z_b = static_cast<uint8_t>(formats::extractBits(raw, 33, 1));
        const uint8_t v_e = static_cast<uint8_t>(formats::extractBits(raw, 32, 1));
        const uint8_t x2a = static_cast<uint8_t>(formats::extractBits(raw, 34, 2));
        const uint8_t x2b = static_cast<uint8_t>(formats::extractBits(raw, 28, 2));
        const uint8_t x2c = static_cast<uint8_t>(formats::extractBits(raw, 30, 2));

        // I4 MUX2 differs from I3 MUX1 in z_b. The eight selector
        // bits occupy bits 20:27, including bit 27 above the register fields.
        if (z_a == 0 && z_b == 1 && v_e == 0 &&
            x2a == 3 && x2b == 2 && x2c == 2) {
            result.opcode = 0x75;
            result.has_imm = true;
            result.imm = formats::extractBits(raw, 20, 8);
            return true;
        }

        // I21 MUX1 is the byte-permutation / broadcast instruction.  Binutils
        // encodes it as OpZaZbVeX2aX2bX2c(7,0,0,0,3,2,2) with the mux selector
        // in bits 20:23.  This form has x6 == 0x14 and was previously mistaken
        // for the fixed-count SHL below, which silently turned every MUX1
        // (including the kernel's memset @brcst) into a no-op.  Recognize it
        // before the x6 test.
        if (z_a == 0 && z_b == 0 && v_e == 0 &&
            x2a == 3 && x2b == 2 && x2c == 2) {
            result.opcode = 0x74; // MUX1
            result.has_imm = true;
            result.imm = formats::extractBits(raw, 20, 4);  // mux selector
            return true;
        }

        // The fixed-count SHL form is the I7 encoding with x6=0x14.  It is
        // the architectural immediate form of SHL (the manual describes it
        // as a pseudo-op of DEP.Z), and its count is the six-bit field in
        // bits 20:25.  Do not route it through the variable-shift x2 tests:
        // the live Debian ELILO instruction has x2=2 and would otherwise be
        // decoded as an unknown I-unit slot.
        if (x6 == 0x14) {
            result.opcode = 0x70; // SHL
            result.has_imm = true;
            result.count = formats::extractBits(raw, 20, 6);
            return true;
        }

        // I7 variable shifts use the dispersed z_a/z_b/v_e/x2a/x2b/x2c
        // fields.  The exact Gentoo blocker is the variable SHL row from
        // Table 4-20; it does not use the low four bits of x6 as an opcode.


        // IA-64 popcnt is an I-unit OpZaZbVeX2aX2bX2c form.  It uses the
        // register-source fields {r1, r3}; recognize it before the generic
        // shift forms so authentic bitmap scans do not become UNKNOWN slots.
        if (z_a == 0 && z_b == 1 && v_e == 0 &&
            x2a == 1 && x2b == 1 && x2c == 2) {
            result.opcode = 0x73; // POPCNT
            result.has_imm = false;
            return true;
        }

        if (z_a == 1 && z_b == 1 && v_e == 0 &&
            x2a == 0 && x2b == 0 && x2c == 1) {
            result.opcode = 0x70; // SHL, register-count form
            result.has_imm = false;
            return true;
        }

        // IA-64 variable logical SHR uses both X2b encodings present in the
        // Linux image (0 and 2).  Its architectural operand order is
        // {r1, r3, r2}; toInstruction() reverses the two source fields for
        // this opcode.  Without this case the zero-initialized opcode falls
        // through to the wrong shift form, which corrupts authentic ELILO's
        // Huffman table-code calculation and the kernel's early VHPT setup.
        if (z_a == 1 && z_b == 1 && v_e == 0 &&
            x2a == 0 && (x2b == 0 || x2b == 2) && x2c == 0) {
            result.opcode = 0x71; // SHR.U / logical SHR
            result.has_imm = false;
            return true;
        }
        
        // The initial opcode contains the low bits of the raw extension.
        // Do not let an unrecognized form alias the explicit MUX2 opcode.
        if (result.opcode == 0x75) return false;

        // Check for immediate form (count encoded in instruction)
        if (x2 == 0x3) {
            result.has_imm = true;
            result.count = formats::extractBits(raw, 20, 6);  // 6-bit count
        }
        
        return true;
    }
    
} // namespace decoder
} // namespace ia64

