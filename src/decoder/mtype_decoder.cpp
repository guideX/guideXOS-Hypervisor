#include "ia64_decoders.h"
#include "ia64_formats.h"
#include "ia64_decoders.h"
#include "decoder.h"
#include <iostream>

namespace ia64 {
namespace decoder {

/**
 * M-Type Instruction Decoder
 * 
 * Handles memory operations:
 * - Load operations (LD1/2/4/8/16)
 * - Store operations (ST1/2/4/8/16)
 * - Semaphore operations (CMPXCHG, XCHG)
 * - Fetch-and-add operations
 * - Speculative loads
 * - Memory ordering hints
 * 
 * Major opcodes: 4, 5, 6, 7
 */

// Forward declarations of helper functions
static bool setAccessSize(uint8_t x6, formats::MFormat& result);
static void decodeLoad(uint8_t x6, uint8_t m, formats::MFormat& result);
static void decodeStore(uint8_t x6, uint8_t m, formats::MFormat& result);
static bool decodeAlloc(uint64_t raw_instruction, formats::MFormat& result);

// MTypeDecoder::decode implementation
bool MTypeDecoder::decode(uint64_t raw_instruction, formats::MFormat& result) {
        // Extract common fields
        result.qp = formats::extractBits(raw_instruction, 0, 6);
        result.r1 = formats::extractBits(raw_instruction, 6, 7);
        result.r2 = formats::extractBits(raw_instruction, 13, 7);
        result.r3 = formats::extractBits(raw_instruction, 20, 7);  // Address/increment register
        
        // Extract major opcode (bits 37-40)
        uint8_t major = formats::extractBits(raw_instruction, 37, 4);
        uint8_t x3 = formats::extractBits(raw_instruction, 33, 3);
        
        // Extract extended opcode fields
        uint8_t m = formats::extractBits(raw_instruction, 36, 1);   // Memory ordering
        uint8_t x = formats::extractBits(raw_instruction, 27, 1);   // Extended form
        uint8_t x6 = formats::extractBits(raw_instruction, 30, 6);  // Extended opcode
        uint8_t x4 = formats::extractBits(raw_instruction, 27, 4);  // M0 x4 field
        uint8_t x2 = formats::extractBits(raw_instruction, 31, 2);  // M0 x2 field
        uint8_t hint = formats::extractBits(raw_instruction, 28, 2); // Locality hint
        
        // Build full opcode
        result.opcode = (major << 4) | (x6 & 0xF);
        result.m = m;
        result.x = x6;
        result.hint = hint;
        
        const uint8_t x6row = x6 >> 2;

        // M37 break.m: x4/x2/x3 are fixed zero, while imm20a and i carry
        // the 21-bit break immediate. This must be recognized before the
        // default M-unit fallback, which otherwise treats the encoding as a
        // NOP and lets execution fall through the architectural fault.
        if (major == 0x0 && x3 == 0x0 && x4 == 0x0 && x2 == 0x0) {
            result.operation = formats::MFormat::MemOp::BREAK;
            result.imm24 = static_cast<uint32_t>(
                formats::extractBits(raw_instruction, 6, 20) |
                (static_cast<uint64_t>(formats::extractBits(raw_instruction, 36, 1)) << 20));
            return true;
        }

        // M28 fc is encoded with the architectural x6 field in bits 27:32.
        // Its operand is r3 (bits 20:26); the r1/r2 fields are unused by this
        // form.  Keep this exact match ahead of the major-1 alloc decoder so
        // the live ELILO encoding 0x2182000000 is not mistaken for unknown.
        const uint8_t m28_x6 = formats::extractBits(raw_instruction, 27, 6);

        // M15 indirect region-register moves share major opcode 1 with
        // alloc.  The architecture selects the region register from GR[r3]
        // bits 63:61; x6=0x00 is the to-form and x6=0x10 is the from-form.
        // Recognize these before the alloc fallback so Linux's first kernel
        // entry bundle is not reported as an unknown M-unit instruction.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x00) {
            result.operation = formats::MFormat::MemOp::MOV_TO_RR;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x10) {
            result.operation = formats::MFormat::MemOp::MOV_FROM_RR;
            return true;
        }

        // M32/M33 indirect control-register moves use the same cr3 selector
        // field.  x6=0x2c is the to-form and x6=0x24 is the from-form.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x2c) {
            result.operation = formats::MFormat::MemOp::MOV_TO_CR;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x24) {
            result.operation = formats::MFormat::MemOp::MOV_FROM_CR;
            return true;
        }

        // M35/M36 user-mask moves are distinct from the privileged PSR forms.
        if (major == 0x1 && x3 == 0x0 && m == 0 &&
            (m28_x6 == 0x21 || m28_x6 == 0x29)) {
            result.operation = m28_x6 == 0x21 ? formats::MFormat::MemOp::MOV_FROM_PSR_UM
                                              : formats::MFormat::MemOp::MOV_TO_PSR_UM;
            return true;
        }

        // M15 moves the processor status register to a general register.
        // Binutils identifies x6=0x25 as "mov r1=psr"; this is distinct
        // from the indirect application/control-register move forms above.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x25) {
            result.operation = formats::MFormat::MemOp::MOV_FROM_PSR;
            return true;
        }

        // M35 moves a general-register value to PSR.l.  The architectural
        // x6 field for the to-form is 0x2d; its source operand is r2.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x2d) {
            result.operation = formats::MFormat::MemOp::MOV_TO_PSR;
            return true;
        }

        // M15 indirect processor-identification-register read.  CPUID is an
        // unprivileged from-form move; the selector is the low eight bits of
        // GR[r3].
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x17) {
            result.operation = formats::MFormat::MemOp::MOV_FROM_CPUID;
            return true;
        }

        // M35/M36 performance-monitor register moves.  x6=0x04/0x05 are the
        // PMC/PMD to-form and x6=0x14/0x15 the from-form.  The virtual
        // machine does not model performance counters; Linux only needs the
        // writes to retire and the reads to return a stable value.
        if (major == 0x1 && x3 == 0x0 && m == 0 &&
            (m28_x6 == 0x04 || m28_x6 == 0x05)) {
            result.operation = formats::MFormat::MemOp::MOV_TO_PMC;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 &&
            (m28_x6 == 0x14 || m28_x6 == 0x15)) {
            result.operation = formats::MFormat::MemOp::MOV_FROM_PMC;
            return true;
        }

        // M42 inserts an instruction or data translation register.  The
        // retained Binutils table assigns x6=0x0f to itr.i and x6=0x0e to
        // itr.d; both use r3 as the low-byte TR selector and r2 as the
        // physical-address operand.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x0f) {
            result.operation = formats::MFormat::MemOp::ITR_I;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x0e) {
            result.operation = formats::MFormat::MemOp::ITR_D;
            return true;
        }

        // ITC inserts a translation-cache entry using the current CR.IFA and
        // CR.ITIR values.  It differs from ITR by its x6 value and has no TR
        // selector operand.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x2f) {
            result.operation = formats::MFormat::MemOp::ITC_I;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x2e) {
            result.operation = formats::MFormat::MemOp::ITC_D;
            return true;
        }

        if (major == 0x1 && x3 == 0x0 && m == 1 && m28_x6 == 0x30) {
            result.operation = formats::MFormat::MemOp::FC_I;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x30) {
            result.operation = formats::MFormat::MemOp::FC;
            return true;
        }

        // M46 translates a virtual address to its physical address.  The
        // retained Binutils table encodes tpa as major=1, x3=0, x6=0x1e.
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x1e) {
            result.operation = formats::MFormat::MemOp::TPA;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x1a) {
            result.operation = formats::MFormat::MemOp::THASH;
            return true;
        }
        if (major == 0x1 && x3 == 0x0 && m == 0 && m28_x6 == 0x09) {
            result.operation = formats::MFormat::MemOp::PTC_L;
            return true;
        }

        // M24 cache/instruction-stream ordering forms.  The architectural
        // x6 field is 0x22/0x23 for mf/mf.a, 0x33 for sync.i, and
        // 0x31 for srlz.i.
        if (major == 0x0 && x3 == 0x0 && m == 0 && m28_x6 == 0x22) {
            result.operation = formats::MFormat::MemOp::MF;
            return true;
        }
        if (major == 0x0 && x3 == 0x0 && m == 0 && m28_x6 == 0x23) {
            result.operation = formats::MFormat::MemOp::MF_A;
            return true;
        }
        if (major == 0x0 && x3 == 0x0 && m == 0 && m28_x6 == 0x33) {
            result.operation = formats::MFormat::MemOp::SYNC_I;
            return true;
        }
        if (major == 0x0 && x3 == 0x0 && m == 0 && m28_x6 == 0x31) {
            result.operation = formats::MFormat::MemOp::SRLZ_I;
            return true;
        }
        if (major == 0x0 && x3 == 0x0 && m == 0 &&
            x4 == 0x0 && x2 == 0x3) {
            result.operation = formats::MFormat::MemOp::SRLZ_D;
            return true;
        }

        // M44 user-mask operations share the dispersed immediate with
        // ssm/rsm. Preserve all 24 bits for the execution-time field check.
        if (major == 0x0 && x3 == 0x0 && (x4 == 0x4 || x4 == 0x5)) {
            result.imm24 = static_cast<uint32_t>(
                formats::extractBits(raw_instruction, 6, 21) |
                (static_cast<uint64_t>(formats::extractBits(raw_instruction, 31, 2)) << 21) |
                (static_cast<uint64_t>(formats::extractBits(raw_instruction, 36, 1)) << 23));
            result.operation = x4 == 0x4 ? formats::MFormat::MemOp::SUM
                                       : formats::MFormat::MemOp::RUM;
            result.has_imm = true;
            return true;
        }

        // M44 system-mask operations.  IMMU24 is dispersed across bits 6:26,
        // 31:32, and 36.  x4=0x6 is ssm and x4=0x7 is rsm.
        if (major == 0x0 && x3 == 0x0 && (x4 == 0x6 || x4 == 0x7)) {
            const uint64_t imm24 =
                formats::extractBits(raw_instruction, 6, 21) |
                (static_cast<uint64_t>(formats::extractBits(raw_instruction, 31, 2)) << 21) |
                (static_cast<uint64_t>(formats::extractBits(raw_instruction, 36, 1)) << 23);
            result.operation = x4 == 0x6
                ? formats::MFormat::MemOp::SSM
                : formats::MFormat::MemOp::RSM;
            result.has_imm = true;
            result.imm24 = static_cast<uint32_t>(imm24);
            return true;
        }

        // M0 invala is the predicatable complete-form ALAT invalidation.
        // Binutils describes its fixed encoding as x3=0, x4=0, x2=1, and
        // major=0.  The operand fields are unused by the complete form.
        if (major == 0x0 && x3 == 0x0 && m == 0 &&
            x4 == 0x0 && x2 == 0x1) {
            result.operation = formats::MFormat::MemOp::INVALA;
            return true;
        }

        // M0 flushrs is an unpredicated RSE control instruction.  Binutils
        // describes its fixed encoding as x3=0, x4=0xc, x2=0, and major=0.
        // The adjacent x4=0xa encoding is loadrs; do not classify either
        // instruction as a load merely because it shares the M0 major opcode.
        if (major == 0x0 && x3 == 0x0 && m == 0 &&
            x4 == 0x0c && x2 == 0x0 && result.qp == 0) {
            result.operation = formats::MFormat::MemOp::FLUSHRS;
            return true;
        }

        // M25 loadrs is the adjacent no-predicate M0 form with x4=0xa and
        // x2=0.  Keep it distinct from flushrs (x4=0xc).
        if (major == 0x0 && x3 == 0x0 && m == 0 &&
            x4 == 0x0a && x2 == 0x0 && result.qp == 0) {
            result.operation = formats::MFormat::MemOp::LOADRS;
            return true;
        }

        // Decode based on major opcode and the M-unit table row. Major opcode 4
        // contains normal loads and stores; major opcode 5 contains the same
        // split for immediate-update forms.
        switch (major) {
            case 0x1:
                if (decodeAlloc(raw_instruction, result)) {
                    return true;
                }
                return false;

            case 0x4:
                if (x == 1 && m == 0 && (x6 == 0x1C || x6 == 0x1D)) {
                    result.operation = formats::MFormat::MemOp::GETF;
                    result.getf_exponent = x6 == 0x1D;
                    return true;
                }

                // M16 cmpxchg uses x6=0x02/0x03 for acquire and
                // x6=0x06/0x07 for release, with the low x6 bit selecting
                // four- or eight-byte width. Its operands are r1=[r3]
                // compare result, r2 store value, and AR.CCV.
                if (x == 1 && m == 0 &&
                    (x6 == 0x02 || x6 == 0x03 ||
                     x6 == 0x06 || x6 == 0x07)) {
                    result.operation = formats::MFormat::MemOp::EXCHANGE;
                    result.release = x6 == 0x06 || x6 == 0x07;
                    result.size = (x6 & 0x01)
                        ? formats::MFormat::Size::SIZE_8
                        : formats::MFormat::Size::SIZE_4;
                    return true;
                }

                // M16 xchg1/2/4/8 use x6a = 0x08..0x0b.  The 1- and 2-byte
                // forms remain unsupported; preserve the 4- and 8-byte forms.
                if (x == 1 && m == 0 && (x6 == 0x08 || x6 == 0x09 ||
                                         x6 == 0x0A || x6 == 0x0B)) {
                    result.operation = formats::MFormat::MemOp::XCHG;
                    switch (x6) {
                        case 0x08: result.size = formats::MFormat::Size::SIZE_1; break;
                        case 0x09: result.size = formats::MFormat::Size::SIZE_2; break;
                        case 0x0A: result.size = formats::MFormat::Size::SIZE_4; break;
                        default:   result.size = formats::MFormat::Size::SIZE_8; break;
                    }
                    return true;
                }

                // M17/M18 fetchadd use the same major opcode as ordinary
                // loads/stores.  The retained Binutils table identifies the
                // acquire form as x6=0x12 and the release form as x6=0x16.
                // M17 INC3 is split into i2b at bits 13:14 and sign at bit
                // 15.  Its architectural values are {-16,-8,-4,-1,1,4,8,16};
                // bit 36 is the M ordering field, not the immediate sign.
                if (x == 1 && m == 0 && (x6 == 0x12 || x6 == 0x13 ||
                                         x6 == 0x16 || x6 == 0x17)) {
                    const uint8_t i2b = formats::extractBits(raw_instruction, 13, 2);
                    const bool negative =
                        formats::extractBits(raw_instruction, 15, 1) != 0;
                    const int32_t magnitude =
                        i2b == 3 ? 1 : (1 << (4 - i2b));
                    result.operation = formats::MFormat::MemOp::FETCHADD;
                    result.size = (x6 & 1) ? formats::MFormat::Size::SIZE_8
                                           : formats::MFormat::Size::SIZE_4;
                    result.has_imm = true;
                    result.release = (x6 & 4) != 0;
                    result.imm9 = static_cast<int16_t>(
                        negative ? -magnitude : magnitude);
                    return true;
                }

                if (x == 0 && m == 0 && x6row <= 0xA) {
                    decodeLoad(x6, m, result);
                    return true;
                }

                if (x == 0 && m == 0 && x6row >= 0xC && x6row <= 0xE) {
                    decodeStore(x6, m, result);
                    result.r1 = result.r2; // M4 store source lives in bits 13-19.
                    return true;
                }

                if (x == 0 && m == 1 && x6row <= 0xA) {
                    decodeLoad(x6, m, result);
                    result.reg_update = true; // M2: base register is updated by r2.
                    return true;
                }

                return false;

            case 0x5:
                if (x6row <= 0xA) {
                    decodeLoad(x6, m, result);
                    result.has_imm = true;

                    const uint16_t imm7b = formats::extractBits(raw_instruction, 13, 7);
                    const uint16_t i = formats::extractBits(raw_instruction, 27, 1);
                    const uint16_t s = formats::extractBits(raw_instruction, 36, 1);
                    result.imm9 = static_cast<int16_t>(formats::signExtend((s << 8) | (i << 7) | imm7b, 9));
                    return true;
                }

                if (x6row >= 0xC && x6row <= 0xE) {
                    decodeStore(x6, m, result);
                    result.has_imm = true;
                    result.r1 = result.r2; // M5 store source lives in bits 13-19.

                    const uint16_t imm7a = formats::extractBits(raw_instruction, 6, 7);
                    const uint16_t i = formats::extractBits(raw_instruction, 27, 1);
                    const uint16_t s = formats::extractBits(raw_instruction, 36, 1);
                    result.imm9 = static_cast<int16_t>(formats::signExtend((s << 8) | (i << 7) | imm7a, 9));
                    return true;
                }

                return false;

            case 0x6:   // Floating-point loads and Set FR
                // Line prefetch encodings share this major opcode with
                // floating-point loads.  x6=0x2c..0x2f are lfetch, where
                // the low two bits select normal/exclusive and
                // non-faulting/faulting forms.  They have no GR destination.
                if (m == 0 && x6 >= 0x2c && x6 <= 0x2f) {
                    result.operation = formats::MFormat::MemOp::LFETCH;
                    result.lfetch_fault = (x6 & 0x2) != 0;
                    result.lfetch_exclusive = (x6 & 0x1) != 0;
                    result.reg_update = (x == 1);
                    return true;
                }
                if (x == 1 && m == 0 && x6 == 0x1C) {
                    result.operation = formats::MFormat::MemOp::SETF;
                    return true;
                }
                // M6 ldf.fill (x6=0x1b) and M9 stf.spill (x6=0x3b) share
                // major opcode 6 with the floating-point loads.  They move
                // the 16-byte FP spill/fill format between memory and FR,
                // never GR: decoding them as integer LD8 both skips the
                // spill store and clobbers the same-numbered GR on fill.
                // The authentic Linux interrupt epilogue saves f10/f11 with
                // the M9 form and restores f11 with the M6 form, so both
                // must be recognized here.
                if (m == 0 && x6 == 0x1B) {
                    result.operation = formats::MFormat::MemOp::LDF_FILL;
                    result.size = formats::MFormat::Size::SIZE_16;
                    result.has_imm = false;
                    result.reg_update = (x == 1);  // M8: f1 = [r3], r2
                    return true;
                }
                // M9 stf8 stores the 64-bit floating significand without
                // conversion or base update. Its major opcode is shared with
                // floating loads, so recognize it before the load fallback.
                if (m == 0 && x == 0 && x6 == 0x31) {
                    result.operation = formats::MFormat::MemOp::STF8;
                    result.size = formats::MFormat::Size::SIZE_8;
                    result.r1 = result.r2;
                    result.has_imm = false;
                    return true;
                }
                if (m == 0 && x == 0 && x6 == 0x3B) {
                    result.operation = formats::MFormat::MemOp::STF_SPILL;
                    result.size = formats::MFormat::Size::SIZE_16;
                    result.r1 = result.r2; // f2 is encoded in bits 13:19.
                    result.has_imm = false;
                    return true;
                }
                decodeLoad(x6, m, result);
                return true;

            case 0x7:   // M10 floating-point memory operations with immediate update
                // The post-increment line-prefetch forms are M10 (major 7)
                // with x6a = 0x2c..0x2f.  They prefetch [r3],imm9b and update
                // r3 by the signed immediate.
                if (x6 >= 0x2C && x6 <= 0x2F) {
                    result.operation = formats::MFormat::MemOp::LFETCH;
                    result.lfetch_fault = (x6 & 0x2) != 0;
                    result.lfetch_exclusive = (x6 & 0x1) != 0;
                    result.reg_update = true;
                    result.has_imm = true;
                    const uint16_t imm7b = formats::extractBits(raw_instruction, 13, 7);
                    const uint16_t i = formats::extractBits(raw_instruction, 27, 1);
                    const uint16_t s = formats::extractBits(raw_instruction, 36, 1);
                    const uint16_t encoded = (s << 8) | (i << 7) | imm7b;
                    result.imm9 = static_cast<int16_t>(formats::signExtend(encoded, 9));
                    return true;
                }

                // M10 ldf.fill uses imm9b in bits 13:19, with the floating
                // destination in bits 6:12.  It transfers the full 16-byte
                // register format without conversion.
                if (x6 == 0x1B) {
                    result.operation = formats::MFormat::MemOp::LDF_FILL;
                    result.size = formats::MFormat::Size::SIZE_16;
                    result.has_imm = true;
                    const uint16_t imm7b = formats::extractBits(raw_instruction, 13, 7);
                    const uint16_t i = formats::extractBits(raw_instruction, 27, 1);
                    const uint16_t s = formats::extractBits(raw_instruction, 36, 1);
                    const uint16_t encoded = (s << 8) | (i << 7) | imm7b;
                    result.imm9 = static_cast<int16_t>(formats::signExtend(encoded, 9));
                    return true;
                }

                // M10 uses the same x6=0x3b subopcode as M5 st8.spill, but
                // major opcode 7 selects the floating-point store family.
                // x6=0x31 is stf8 (the significand-only 8-byte form), while
                // x6=0x3b is stf.spill (the opaque 16-byte register format).
                // Do not pass other M10 floating stores through decodeStore:
                // that helper interprets x6's low bits as an integer width
                // and would silently turn them into integer stores.
                if (x6 != 0x31 && x6 != 0x3B) {
                    return false;
                }

                result.operation = x6 == 0x3B
                    ? formats::MFormat::MemOp::STF_SPILL
                    : formats::MFormat::MemOp::STF8;
                result.size = x6 == 0x3B
                    ? formats::MFormat::Size::SIZE_16
                    : formats::MFormat::Size::SIZE_8;
                result.r1 = result.r2; // f2 is encoded in bits 13:19.
                result.has_imm = true;
                {
                    const uint16_t imm7a = formats::extractBits(raw_instruction, 6, 7);
                    const uint16_t i = formats::extractBits(raw_instruction, 27, 1);
                    const uint16_t s = formats::extractBits(raw_instruction, 36, 1);
                    const uint16_t encoded = (s << 8) | (i << 7) | imm7a;
                    result.imm9 = static_cast<int16_t>(formats::signExtend(encoded, 9));
                }
                return true;
                
            default:
                return false;
        }
    }
    
// MTypeDecoder::toInstruction implementation
bool MTypeDecoder::toInstruction(const formats::MFormat& fmt, InstructionEx& instr) {
        instr.SetPredicate(fmt.qp);
        
        // Determine instruction type based on operation and size
        InstructionType type;
        
        if (fmt.operation == formats::MFormat::MemOp::LOAD) {
            // Determine load type based on size
            switch (fmt.size) {
                case formats::MFormat::Size::SIZE_1:
                    type = fmt.speculative ? InstructionType::LD1_S : InstructionType::LD1;
                    break;
                case formats::MFormat::Size::SIZE_2:
                    type = fmt.speculative ? InstructionType::LD2_S : InstructionType::LD2;
                    break;
                case formats::MFormat::Size::SIZE_4:
                    type = fmt.speculative ? InstructionType::LD4_S : InstructionType::LD4;
                    break;
                case formats::MFormat::Size::SIZE_8:
                    type = fmt.speculative ? InstructionType::LD8_S : InstructionType::LD8;
                    break;
                default:
                    return false;
            }
            
            instr = InstructionEx(type, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, fmt.reg_update ? fmt.r2 : 0);  // r1 = [r3]
            
            if (fmt.has_imm) {
                instr.SetImmediate(fmt.imm9);
            }
            
            return true;
            
        } else if (fmt.operation == formats::MFormat::MemOp::STORE) {
            // Determine store type based on size
            switch (fmt.size) {
                case formats::MFormat::Size::SIZE_1:
                    type = InstructionType::ST1;
                    break;
                case formats::MFormat::Size::SIZE_2:
                    type = InstructionType::ST2;
                    break;
                case formats::MFormat::Size::SIZE_4:
                    type = InstructionType::ST4;
                    break;
                case formats::MFormat::Size::SIZE_8:
                    type = InstructionType::ST8;
                    break;
                default:
                    return false;
            }
            
            instr = InstructionEx(type, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r1, 0);  // [r3] = r1
            
            if (fmt.has_imm) {
                instr.SetImmediate(fmt.imm9);
            }
            
            return true;
        } else if (fmt.operation == formats::MFormat::MemOp::LDF_FILL) {
            if (fmt.size != formats::MFormat::Size::SIZE_16) {
                return false;
            }

            instr = InstructionEx(InstructionType::LDF_FILL, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            // M10 carries an immediate post-increment; M8 carries a register
            // post-increment in r2; M6 carries neither.
            instr.SetOperands(fmt.r1, fmt.r3,
                              fmt.reg_update ? fmt.r2 : 0); // f1 = [r3]
            if (fmt.has_imm) {
                instr.SetImmediate(fmt.imm9);
            }
            if (fmt.reg_update) {
                instr.SetRegisterUpdate(true);
            }
            return true;
        } else if (fmt.operation == formats::MFormat::MemOp::STF8 ||
                   fmt.operation == formats::MFormat::MemOp::STF_SPILL) {
            const bool spill = fmt.operation == formats::MFormat::MemOp::STF_SPILL;
            if ((spill && fmt.size != formats::MFormat::Size::SIZE_16) ||
                (!spill && fmt.size != formats::MFormat::Size::SIZE_8)) {
                return false;
            }

            instr = InstructionEx(spill ? InstructionType::STF_SPILL
                                        : InstructionType::STF8,
                                  UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r2, 0); // [r3] = f2
            // M10 carries an immediate post-increment; M9 carries none.
            if (fmt.has_imm) {
                instr.SetImmediate(fmt.imm9);
            }
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::FETCHADD) {
            if ((fmt.size != formats::MFormat::Size::SIZE_4 &&
                 fmt.size != formats::MFormat::Size::SIZE_8) || !fmt.has_imm) {
                return false;
            }
            const bool eight = fmt.size == formats::MFormat::Size::SIZE_8;
            const auto type = eight
                ? (fmt.release ? InstructionType::FETCHADD8_REL : InstructionType::FETCHADD8_ACQ)
                : (fmt.release ? InstructionType::FETCHADD4_REL : InstructionType::FETCHADD4_ACQ);
            instr = InstructionEx(type, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // r1 = [r3], inc3
            instr.SetImmediate(fmt.imm9);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::LFETCH) {
            instr = InstructionEx(InstructionType::LFETCH, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r3, fmt.reg_update ? fmt.r2 : 0);
            if (fmt.has_imm) {
                instr.SetImmediate(static_cast<uint64_t>(fmt.imm9));
            }
            instr.SetLfetchProperties(fmt.lfetch_fault,
                                      fmt.lfetch_exclusive,
                                      fmt.hint);
            instr.SetRegisterUpdate(fmt.reg_update);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::EXCHANGE) {
            const bool eightByte = fmt.size == formats::MFormat::Size::SIZE_8;
            if (fmt.size == formats::MFormat::Size::SIZE_4) {
                instr = InstructionEx(fmt.release ? InstructionType::CMPXCHG4_REL
                                                  : InstructionType::CMPXCHG4_ACQ,
                                     UnitType::M_UNIT);
            } else if (eightByte) {
                instr = InstructionEx(fmt.release ? InstructionType::CMPXCHG8_REL
                                                  : InstructionType::CMPXCHG8_ACQ,
                                     UnitType::M_UNIT);
            } else {
                return false;
            }
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, fmt.r2);  // r1=[r3], r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::XCHG) {
            if (fmt.size == formats::MFormat::Size::SIZE_4) {
                instr = InstructionEx(InstructionType::XCHG4, UnitType::M_UNIT);
            } else if (fmt.size == formats::MFormat::Size::SIZE_8) {
                instr = InstructionEx(InstructionType::XCHG8, UnitType::M_UNIT);
            } else {
                return false;
            }
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, fmt.r2);  // r1=[r3], r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::GETF) {
            instr = InstructionEx(fmt.getf_exponent ? InstructionType::GETF_EXP
                                                     : InstructionType::GETF_SIG,
                                  UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r2, 0);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::SETF) {
            instr = InstructionEx(InstructionType::SETF_SIG, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r2, 0);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::INVALA) {
            instr = InstructionEx(InstructionType::INVALA, UnitType::M_UNIT);
            // Unlike flushrs, the complete invala form is predicatable.
            instr.SetPredicate(fmt.qp);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::FC_I) {
            instr = InstructionEx(InstructionType::FC_I, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r3, 0);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::FC) {
            instr = InstructionEx(InstructionType::FC, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r3, 0);  // fc r3
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::TPA) {
            instr = InstructionEx(InstructionType::TPA, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // tpa r1 = r3
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::SYNC_I) {
            instr = InstructionEx(InstructionType::SYNC_I, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::SRLZ_I) {
            instr = InstructionEx(InstructionType::SRLZ_I, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::SRLZ_D) {
            instr = InstructionEx(InstructionType::SRLZ_D, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            return true;
        } else if (fmt.operation == formats::MFormat::MemOp::MF) {
            instr = InstructionEx(InstructionType::MF, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            return true;
        } else if (fmt.operation == formats::MFormat::MemOp::MF_A) {
            instr = InstructionEx(InstructionType::MF_A, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::SUM ||
                 fmt.operation == formats::MFormat::MemOp::RUM) {
            instr = InstructionEx(fmt.operation == formats::MFormat::MemOp::SUM
                ? InstructionType::SUM : InstructionType::RUM, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetImmediate(fmt.imm24);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_FROM_PSR_UM ||
                 fmt.operation == formats::MFormat::MemOp::MOV_TO_PSR_UM) {
            const bool from = fmt.operation == formats::MFormat::MemOp::MOV_FROM_PSR_UM;
            instr = InstructionEx(from ? InstructionType::MOV_FROM_PSR_UM
                                       : InstructionType::MOV_TO_PSR_UM, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(from ? fmt.r1 : 0, from ? 0 : fmt.r2, 0);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::SSM) {
            instr = InstructionEx(InstructionType::SSM, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetImmediate(fmt.imm24);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::RSM) {
            instr = InstructionEx(InstructionType::RSM, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetImmediate(fmt.imm24);
            return true;
        } else if (fmt.operation == formats::MFormat::MemOp::BREAK) {
            instr = InstructionEx(InstructionType::BREAK, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetImmediate(fmt.imm24);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_FROM_RR) {
            instr = InstructionEx(InstructionType::MOV_FROM_RR, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // mov r1 = rr[r3]
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_TO_RR) {
            instr = InstructionEx(InstructionType::MOV_TO_RR, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r2, 0);  // mov rr[r3] = r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_FROM_CR) {
            instr = InstructionEx(InstructionType::MOV_FROM_CR, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // mov r1 = cr3
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_FROM_PSR) {
            instr = InstructionEx(InstructionType::MOV_FROM_PSR, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, 0, 0);  // mov r1 = psr
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_TO_PSR) {
            instr = InstructionEx(InstructionType::MOV_TO_PSR, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r2, 0);  // mov psr.l = r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_FROM_CPUID) {
            instr = InstructionEx(InstructionType::MOV_FROM_CPUID, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // mov r1 = cpuid[r3]
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_TO_CR) {
            instr = InstructionEx(InstructionType::MOV_TO_CR, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r2, 0);  // mov cr3 = r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_TO_PMC) {
            instr = InstructionEx(InstructionType::MOV_TO_PMC, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r2, 0);  // mov pmc[r3] = r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::MOV_FROM_PMC) {
            instr = InstructionEx(InstructionType::MOV_FROM_PMC, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // mov r1 = pmc[r3]
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::ITR_I) {
            instr = InstructionEx(InstructionType::ITR_I, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r2, 0);  // itr.i itr[r3] = r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::ITR_D) {
            instr = InstructionEx(InstructionType::ITR_D, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r3, fmt.r2, 0);  // itr.d dtr[r3] = r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::ITC_I) {
            instr = InstructionEx(InstructionType::ITC_I, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r2, 0);  // itc.i r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::ITC_D) {
            instr = InstructionEx(InstructionType::ITC_D, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r2, 0);  // itc.d r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::THASH) {
            instr = InstructionEx(InstructionType::THASH, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(fmt.r1, fmt.r3, 0);  // thash r1 = r3
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::PTC_L) {
            instr = InstructionEx(InstructionType::PTC_L, UnitType::M_UNIT);
            instr.SetPredicate(fmt.qp);
            instr.SetOperands(0, fmt.r3, fmt.r2);  // ptc.l r3, r2
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::FLUSHRS) {
            instr = InstructionEx(InstructionType::FLUSHRS, UnitType::M_UNIT);
            instr.SetPredicate(0);
            return true;
        }
        else if (fmt.operation == formats::MFormat::MemOp::LOADRS) {
            instr = InstructionEx(InstructionType::LOADRS, UnitType::M_UNIT);
            instr.SetPredicate(0);
            return true;
        }
        
        return false;
    }
// Helper function implementations
static bool setAccessSize(uint8_t x6, formats::MFormat& result) {
        uint8_t size_code = x6 & 0x3;
        switch (size_code) {
            case 0x0:
                result.size = formats::MFormat::Size::SIZE_1;
                break;
            case 0x1:
                result.size = formats::MFormat::Size::SIZE_2;
                break;
            case 0x2:
                result.size = formats::MFormat::Size::SIZE_4;
                break;
            case 0x3:
                result.size = formats::MFormat::Size::SIZE_8;
                break;
            default:
                return false;
        }

        return true;
    }

static void decodeLoad(uint8_t x6, uint8_t m, formats::MFormat& result) {
        result.operation = formats::MFormat::MemOp::LOAD;
        setAccessSize(x6, result);

        // Check for speculative load (hint bits)
        result.speculative = ((x6 & 0x10) != 0);
        result.advanced = ((x6 & 0x20) != 0);
        
        // Check for memory ordering
        result.acquire = (m == 1);
    }

static void decodeStore(uint8_t x6, uint8_t m, formats::MFormat& result) {
        result.operation = formats::MFormat::MemOp::STORE;
        setAccessSize(x6, result);
        
        // Check for memory ordering
        result.release = (m == 1);
    }

static bool decodeAlloc(uint64_t raw_instruction, formats::MFormat& result) {
        const uint8_t x3 = static_cast<uint8_t>(formats::extractBits(raw_instruction, 33, 3));
        if (x3 != 0x6) {
            return false;
        }

        result.operation = formats::MFormat::MemOp::ALLOC;
        result.r1 = static_cast<uint8_t>(formats::extractBits(raw_instruction, 6, 7));
        const uint8_t sof = static_cast<uint8_t>(formats::extractBits(raw_instruction, 13, 7));
        const uint8_t sol = static_cast<uint8_t>(formats::extractBits(raw_instruction, 20, 7));
        const uint8_t sor = static_cast<uint8_t>(formats::extractBits(raw_instruction, 27, 4));
        result.has_imm = true;
        result.imm9 = static_cast<int16_t>(sof | (static_cast<uint16_t>(sol) << 7) | (static_cast<uint16_t>(sor) << 14));
        return true;
    }
    
} // namespace decoder
} // namespace ia64

