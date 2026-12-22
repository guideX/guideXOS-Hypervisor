#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <array>
#include "IDecoder.h"

// Forward declare format structures and decoders
namespace ia64 {
class CPUState;
class IMemory;

// Complete a fault-interrupted mandatory RSE fill before the target
// instruction is allowed to execute. The progress frontier is kept in the
// already serialized RSE load pointer.
void ResumeIncompleteRseReturnFrame(CPUState& cpu, IMemory& memory);

namespace formats {
    struct AFormat;
    struct IFormat;
    struct MFormat;
    struct BFormat;
    struct LFormat;
    struct XFormat;
}

namespace decoder {
    class ATypeDecoder;
    class ITypeDecoder;
    class MTypeDecoder;
    class BTypeDecoder;
    class LXDecoder;
    class MOVLBuilder;
}
}

namespace ia64 {

// Forward declarations
class CPUState;
class IMemory;
class Memory;
using MemorySystem = Memory; // Alias for backward compatibility

// IA-64 instruction template types
// Template determines which execution units the 3 slots can use
enum class TemplateType : uint8_t {
    MII = 0x00,  // M-unit, I-unit, I-unit
    MII_STOP = 0x01,
    MI_I = 0x02,
    MI_I_STOP = 0x03,
    MLX = 0x04,  // M-unit, L-unit, X-unit (for 64-bit immediates)
    MLX_STOP = 0x05,
    // ... many more template types
    MMI = 0x08,
    MMI_STOP = 0x09,
    M_MI = 0x0A,
    M_MI_STOP = 0x0B,
    MFI = 0x0C,
    MFI_STOP = 0x0D,
    MMF = 0x0E,
    MMF_STOP = 0x0F,
    MIB = 0x10,  // M-unit, I-unit, B-unit (branch)
    MIB_STOP = 0x11,
    MBB = 0x12,
    MBB_STOP = 0x13,
    BBB = 0x16,  // Three branches
    BBB_STOP = 0x17,
    MMB = 0x18,
    MMB_STOP = 0x19,
    MFB = 0x1C,
    MFB_STOP = 0x1D,
    INVALID = 0xFF
};

// Execution unit types
enum class UnitType {
    M_UNIT,  // Memory/ALU
    I_UNIT,  // Integer ALU
    F_UNIT,  // Floating-point
    B_UNIT,  // Branch
    L_UNIT,  // Long immediate
    X_UNIT,  // Extended immediate
    INVALID
};

// Instruction opcode types (expanded for bare-metal execution)
enum class InstructionType {
    NOP,
    
    // Move operations
    MOV_GR,     // Move between general registers
    MOV_FROM_BR,// Move from branch register to general register
    MOV_TO_BR,  // Move from general register to branch register
    MOV_FROM_AR,// Move from application register to general register
    MOV_FROM_PSR,// Move from processor status register to general register
    MOV_TO_PSR, // Move the low 32 bits of a general register to PSR.l
    MOV_FROM_CPUID, // Move from processor identification register to GR
    MOV_TO_PMC, // Move from general register to a performance monitor register
    MOV_FROM_PMC, // Move from a performance monitor register to general register
    MOV_TO_AR,  // Move from general register to application register
    MOV_FROM_RR,// Move from region register to general register
    MOV_TO_RR,  // Move from general register to region register
    MOV_FROM_CR,// Move from control register to general register
    MOV_TO_CR,  // Move from general register to control register
    ITR_I,      // Insert instruction translation register
    ITR_D,      // Insert data translation register
    ITC_I,      // Insert instruction translation-cache entry
    ITC_D,      // Insert data translation-cache entry
    THASH,      // Compute short-format VHPT address
    PTC_L,      // Purge a local translation-cache entry
    MOV_FROM_PR,// Move predicate registers to general register
    MOV_FROM_IP,// Move instruction pointer to general register
    MOV_TO_PR,      // Move general register to predicate registers
    MOV_TO_PR_ROT,  // Move immediate to rotating predicate registers
    MOV_IMM,    // Move immediate to register
    MOVL,       // Move 64-bit immediate (L+X slots)
    GETF_SIG,   // Move floating-point significand to general register
    GETF_EXP,   // Move floating-point sign/exponent to general register
    SETF_SIG,   // Move general-register value to floating-point significand
    
    // Arithmetic operations (A-type)
    ADD,
    ADD_P1,     // Three-input addition: r1 = r2 + r3 + 1
    ADD_IMM,    // Add immediate (14-bit)
    ADDL,       // Add dispersed signed immediate (22-bit, A5)
    SUB,
    SUB_M1,     // Three-input subtraction: r1 = r2 - r3 - 1
    SUB_IMM,
    ADDP4,      // Add pointer (32-bit)
    
    // Bitwise operations (A-type)
    AND,
    AND_IMM,
    OR,
    OR_IMM,
    XOR,
    XOR_IMM,
    ANDCM,      // AND complement
    ANDCM_IMM,
    
    // Shift operations (I-type)
    SHL,        // Shift left
    SHR,        // Shift right logical
    SHRA,       // Shift right arithmetic
    SHRP,       // Shift right pair
    SHLADD,     // Shift left and add
    POPCNT,     // Population count
    MUX1,       // Byte permutation / broadcast (I21)
    CZX1_R,     // Compute index of first zero byte from least significant side
    
    // Extract/Deposit (I-type)
    EXTR,       // Extract bits
    DEP,        // Deposit bits
    DEP_Z,      // Deposit bits with a zero base (dep.z)
    ZXT1,       // Zero extend 1 byte
    ZXT2,       // Zero extend 2 bytes
    ZXT4,       // Zero extend 4 bytes
    SXT1,       // Sign extend 1 byte
    SXT2,       // Sign extend 2 bytes
    SXT4,       // Sign extend 4 bytes
    
    // Compare operations (A-type)
    CMP_EQ,     // Compare equal
    CMP_NE,     // Compare not equal
    CMP_LT,     // Compare less than (signed)
    CMP_LE,     // Compare less or equal (signed)
    CMP_GT,     // Compare greater than (signed)
    CMP_GE,     // Compare greater or equal (signed)
    CMP_LTU,    // Compare less than (unsigned)
    CMP_LEU,    // Compare less or equal (unsigned)
    CMP_GTU,    // Compare greater than (unsigned)
    CMP_GEU,    // Compare greater or equal (unsigned)
    CMP4_EQ,    // Compare 32-bit equal
    CMP4_NE,
    CMP4_LT,
    CMP4_LE,
    CMP4_GT,
    CMP4_GE,
    CMP4_LTU,
    CMP4_LEU,
    CMP4_GTU,
    CMP4_GEU,
    
    // Memory operations (M-type)
    LD1,        // Load 1 byte
    LD2,        // Load 2 bytes
    LD4,        // Load 4 bytes
    LD8,        // Load 8 bytes
    CMPXCHG4_ACQ, // Compare-and-exchange 4 bytes with acquire semantics
    CMPXCHG8_ACQ, // Compare-and-exchange 8 bytes with acquire semantics
    CMPXCHG4_REL, // Compare-and-exchange 4 bytes with release semantics
    CMPXCHG8_REL, // Compare-and-exchange 8 bytes with release semantics
    XCHG4,      // Atomic exchange 4 bytes
    XCHG8,      // Atomic exchange 8 bytes
    FETCHADD4_ACQ, // Fetch-and-add 4 bytes with acquire semantics
    FETCHADD4_REL, // Fetch-and-add 4 bytes with release semantics
    ST1,        // Store 1 byte
    ST2,        // Store 2 bytes
    ST4,        // Store 4 bytes
    ST8,        // Store 8 bytes
    LD1_S,      // Load 1 byte speculative
    LD2_S,      // Load 2 byte speculative
    LD4_S,      // Load 4 byte speculative
    LD8_S,      // Load 8 byte speculative
    LFETCH,     // Line prefetch (no destination register)
    CHK_A_NC,   // Advanced load check, no clear
    CHK_A_CLR,  // Advanced load check, clear ALAT entry
    INVALA,     // Invalidate all ALAT entries
    FC,         // Flush/invalidate one data-cache line
    TPA,        // Translate virtual address to physical address
    SYNC_I,     // Synchronize prior cache flushes with instruction fetch
    SRLZ_I,     // Serialize the instruction stream
    SRLZ_D,     // Serialize prior data accesses
    MF,         // Order prior and subsequent data-memory accesses
    MF_A,       // Wait for prior data-memory accesses to be accepted
    SSM,        // Set selected PSR system-mask bits
    RSM,        // Reset selected PSR system-mask bits
    RFI,        // Return from interruption
    FLUSHRS,    // Flush dirty register-stack state to the backing store
    LOADRS,     // Load/invalidate register-stack state from the backing store
    
    // Branch operations (B-type)
    BR_COND,    // Conditional branch
    BR_CALL,    // Branch and link (call)
    BR_RET,     // Return from call
    BR_IA,      // Branch to IA-32 mode
    BR_CLOOP,   // Counted loop branch
    BR_CTOP,    // Counted top-of-loop branch
    BR_CEXIT,   // Counted exit branch
    BR_WTOP,    // While top-of-loop branch
    BR_WEXIT,   // While exit branch
    BRP,        // Branch prediction hint (architectural no-op)
    
    // Register stack (I-type)
    ALLOC,      // Allocate register stack frame

    // Test operations (I-type)
    TBIT_Z,     // Test bit, set p1 if bit is zero, p2 if one
    TBIT_NZ,    // Test bit, set p1 if bit is one, p2 if zero (alias for tbit.z with swapped predicates)
    TNAT_Z,     // Test NaT bit, set p1 if NaT is zero, p2 if one
    TNAT_NZ,    // Test NaT bit, set p1 if NaT is one, p2 if zero
    
    // Floating-point operations (F-type)
    FMA,        // Fused multiply-add
    FMS,        // Fused multiply-subtract
    FNMA,       // Fused negative multiply-add
    XMA,        // xma.l fixed-point multiply-add
    XMA_H,      // xma.h fixed-point multiply-add
    XMA_HU,     // xma.hu unsigned high fixed-point multiply-add
    FSELECT,    // Floating-point select
    FCMP,       // Floating-point compare
    FCLASS,     // Floating-point classify
    FRCPA,      // Floating-point reciprocal approximation
    FRSQRTA,    // Floating-point reciprocal square root approximation
    FPRCPA,     // Floating-point parallel reciprocal approximation
    FPRSQRTA,   // Floating-point parallel reciprocal square root approximation
    FMIN,       // Floating-point minimum
    FMAX,       // Floating-point maximum
    FAMIN,      // Floating-point absolute minimum
    FAMAX,      // Floating-point absolute maximum
    FMERGE,     // Floating-point merge
    FABS,       // Floating-point absolute value
    FNEG,       // Floating-point negate
    FNEGABS,    // Floating-point negate absolute
    FPABS,      // Floating-point parallel absolute value
    FPNEG,      // Floating-point parallel negate
    FCVT_FX,    // Convert floating-point to fixed-point
    FCVT_FXU,   // Convert floating-point to unsigned fixed-point
    FCVT_XF,    // Convert fixed-point to floating-point
    FCVT_XUF,   // Convert unsigned fixed-point to floating-point
    FPCVT_FX,   // Parallel convert floating-point to fixed-point
    FPCVT_FXU,  // Parallel convert floating-point to unsigned fixed-point
    FPCVT_XF,   // Parallel convert fixed-point to floating-point

    // M-unit floating-point spill/fill and immediate-update stores
    LDF_FILL,   // Load the complete floating-point register format (16 bytes)
    STF8,       // Store the floating-point significand as 8 bytes
    STF_SPILL,  // Store the complete floating-point register format (16 bytes)

    // System (special)
    BREAK,      // Break instruction (used for syscalls)

    // Static register bank switch (B-type)
    BSW,        // Switch PSR.bn to the encoded bank

    // B8/B0 special forms.  These share the B-type slot but are not branch
    // control transfers and must not be decoded as IP-relative branches.
    COVER,      // Cover the current register-stack frame and reset the RRB
    CLRRB,      // Clear the rotating-register base (clrrb / clrrb.pr)

    UNKNOWN,

    // The X-unit performance hint is architecturally distinct from nop.x,
    // even though this emulator models its execution as a no-op.
    X_HINT,
    FETCHADD8_ACQ,
    FETCHADD8_REL,
    FC_I,       // Make the instruction cache coherent with data memory
    MUX2,       // 16-bit element selection (I4)
    SUM, RUM, MOV_FROM_PSR_UM, MOV_TO_PSR_UM
};

enum class CompareCompleter : uint8_t {
    NORMAL,
    UNC,
    AND,
    OR,
    OR_ANDCM
};

const char* DescribeIA64Template(TemplateType templateType);
const char* DescribeIA64SlotType(UnitType unitType);
const char* DescribeIA64DecoderFamily(UnitType unitType, uint8_t majorOpcode);
uint8_t ExtractIA64MajorOpcode(uint64_t slotBits);
std::string FormatIA64UnknownSlot(uint64_t bundleIP,
                                  size_t slotIndex,
                                  TemplateType templateType,
                                  UnitType unitType,
                                  uint64_t rawBits,
                                  bool fallbackPath);

// Simplified instruction structure per user requirements
// NOTE: This is a simplified representation for initial implementation.
// Real IA-64 instructions are 41 bits with complex encoding formats.
// TODO: Implement full IA-64 EPIC instruction format parsing when needed.
struct Instruction {
    uint8_t opcode;      // Simplified opcode (real IA-64 has variable-width opcodes)
    uint8_t predicate;   // Predicate register (0-63)
    uint64_t operand1;   // First operand (register/immediate)
    uint64_t operand2;   // Second operand (register/immediate)
    
    Instruction() : opcode(0), predicate(0), operand1(0), operand2(0) {}
    Instruction(uint8_t op, uint8_t pred, uint64_t op1, uint64_t op2)
        : opcode(op), predicate(pred), operand1(op1), operand2(op2) {}
};

// Legacy instruction class for backward compatibility with existing code
class InstructionEx {
public:
    InstructionEx();
    InstructionEx(InstructionType type, UnitType unit);
    
    // Execute this instruction
    void Execute(CPUState& cpu, IMemory& memory, bool ignorePredicate = false) const;
    // Apply architectural predicate-output effects when this instruction is nullified.
    void ApplyNullification(CPUState& cpu) const;
    
    // Get disassembly string
    std::string GetDisassembly() const;
    
    // Instruction properties
    InstructionType GetType() const { return type_; }
    UnitType GetUnit() const { return unit_; }
    uint64_t GetRawBits() const { return rawBits_; }
    
    // Operands (simplified - real IA-64 has complex encoding)
    void SetOperands(uint8_t dst, uint8_t src1, uint8_t src2 = 0);
    void SetOperands4(uint8_t dst, uint8_t src1, uint8_t src2, uint8_t src3);
    void SetPredicate(uint8_t pred) { predicate_ = pred; }
    void SetPredicate2(uint8_t pred) { predicate2_ = pred; }
    void SetImmediate(uint64_t imm);
    void SetBranchTarget(uint64_t target);
    void SetType(InstructionType type) { type_ = type; }
    void SetRawBits(uint64_t bits) { rawBits_ = bits; }
    void SetCompareCompleter(CompareCompleter completer) { compareCompleter_ = completer; }
    void SetLfetchProperties(bool faulting, bool exclusive, uint8_t hint) {
        lfetchFault_ = faulting;
        lfetchExclusive_ = exclusive;
        lfetchHint_ = hint;
    }
    void SetRegisterUpdate(bool enabled) { registerUpdate_ = enabled; }
    
    // Accessors for execution
    uint8_t GetPredicate() const { return predicate_; }
    uint8_t GetPredicate2() const { return predicate2_; }
    uint8_t GetDst() const { return dst_; }
    uint8_t GetSrc1() const { return src1_; }
    uint8_t GetSrc2() const { return src2_; }
    uint8_t GetSrc3() const { return src3_; }
    uint64_t GetImmediate() const { return immediate_; }
    bool HasImmediate() const { return hasImmediate_; }
    uint64_t GetBranchTarget() const { return branchTarget_; }
    bool HasBranchTarget() const { return hasBranchTarget_; }
    CompareCompleter GetCompareCompleter() const { return compareCompleter_; }
    bool IsLfetchFaulting() const { return lfetchFault_; }
    bool IsLfetchExclusive() const { return lfetchExclusive_; }
    bool HasRegisterUpdate() const { return registerUpdate_; }
    
    
private:
    InstructionType type_;
    UnitType unit_;
    uint64_t rawBits_;      // Raw 41-bit instruction
    
    // Simplified operand storage
    uint8_t predicate_;     // Qualifying predicate (qp)
    uint8_t predicate2_;    // Secondary predicate destination (for F5/F6/F7)
    uint8_t dst_;
    uint8_t src1_;
    uint8_t src2_;
    uint8_t src3_;
    uint64_t immediate_;
    bool hasImmediate_;
    uint64_t branchTarget_;
    bool hasBranchTarget_;
    CompareCompleter compareCompleter_;
    bool lfetchFault_;
    bool lfetchExclusive_;
    uint8_t lfetchHint_;
    bool registerUpdate_;
};

// IA-64 Instruction Bundle (128-bit container)
// Layout: [template:5][slot0:41][slot1:41][slot2:41] = 128 bits
// NOTE: This is a simplified representation. Real IA-64 bundles require:
// - Proper handling of dispersed immediate forms (slot 1+2 combined)
// - MLX template handling (L+X slots form 64-bit immediate)
// - Stop bits and group boundaries encoded by the five-bit template field
// TODO: Implement full EPIC parallel execution semantics
struct InstructionBundle {
    uint8_t template_field;    // 5-bit template (stored in uint8_t)
    Instruction slot0;         // First 41-bit instruction
    Instruction slot1;         // Second 41-bit instruction
    Instruction slot2;         // Third 41-bit instruction
    
    InstructionBundle() : template_field(0) {}
};

// Legacy bundle structure for backward compatibility
struct Bundle {
    TemplateType templateType;
    std::vector<InstructionEx> instructions;  // Typically 3 instructions
    bool hasStop;  // Stop bit in template
    std::array<bool, 3> stopAfterSlot;  // Stop bits after slots 0, 1, and 2
    
    Bundle() : templateType(TemplateType::INVALID), hasStop(false), stopAfterSlot{{false, false, false}} {}
};

// Instruction decoder for IA-64 bundles
class InstructionDecoder : public IDecoder {
public:
    InstructionDecoder();
    ~InstructionDecoder() = default;
    
    // IDecoder interface implementation
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override;
    Bundle DecodeBundle(const uint8_t* bundleData) const override;
    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override;
    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override;
    
    // New: Decode a single slot with binary format decoders
    InstructionEx DecodeSlot(uint64_t slotBits, UnitType unitType, uint64_t ip) const;
    
private:
    // Helper to extract the IA-64 five-bit template field (bits 0-4)
    TemplateType ExtractTemplate(const uint8_t* bundleData) const;
    
    // Helper to extract 41-bit instruction slots
    // Slot 0: bits 5-45, Slot 1: bits 46-86, Slot 2: bits 87-127
    uint64_t ExtractSlot(const uint8_t* bundleData, size_t slotIndex) const;
    
    // Decode a 41-bit instruction into simplified Instruction struct
    // NOTE: This is a placeholder. Real IA-64 decoding requires:
    // - Major opcode extraction (bits vary by instruction format)
    // - Format-specific field parsing (A, I, M, B, F, X formats)
    // - Predicate register extraction
    // - Source/destination register extraction
    // TODO: Implement per IA-64 instruction format specifications
    Instruction DecodeInstructionSimple(uint64_t rawBits) const;
    
    // Get unit types for a given template
    std::vector<UnitType> GetUnitsForTemplate(TemplateType tmpl) const;
    
    // Decode specific instruction types
    InstructionEx DecodeNop(uint64_t rawBits) const;
    InstructionEx DecodeMov(uint64_t rawBits, UnitType unit) const;
    
    // Helper to extract major opcode from 41-bit instruction
    uint8_t ExtractMajorOpcode(uint64_t slotBits) const;
    
    // Helper to check if template is MLX (for MOVL)
    bool IsMLXTemplate(uint8_t template_field) const;
};

} // namespace ia64
