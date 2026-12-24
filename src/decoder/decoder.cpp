#include "decoder.h"
#include "decoder.h"
#include "ia64_decoders.h"
#include "ia64_formats.h"
#include "ia64_opcodes.h"
#include "cpu_state.h"
#include "IA64AddressTranslation.h"
#include "ia64_instruction_fault.h"
#include "memory.h"
#include <sstream>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <cstring>
#include <array>
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <bit>
#include <limits>

namespace ia64 {

const char* DescribeIA64Template(TemplateType templateType) {
    switch (templateType) {
        case TemplateType::MII: return "MII";
        case TemplateType::MII_STOP: return "MII;";
        case TemplateType::MI_I: return "MI;I";
        case TemplateType::MI_I_STOP: return "MI;I;";
        case TemplateType::MLX: return "MLX";
        case TemplateType::MLX_STOP: return "MLX_STOP";
        case TemplateType::MMI: return "MMI";
        case TemplateType::MMI_STOP: return "MMI;";
        case TemplateType::M_MI: return "M;MI";
        case TemplateType::M_MI_STOP: return "M;MI;";
        case TemplateType::MFI: return "MFI";
        case TemplateType::MFI_STOP: return "MFI;";
        case TemplateType::MMF: return "MMF";
        case TemplateType::MMF_STOP: return "MMF_STOP";
        case TemplateType::MIB: return "MIB";
        case TemplateType::MIB_STOP: return "MIB;";
        case TemplateType::MBB: return "MBB";
        case TemplateType::MBB_STOP: return "MBB_STOP";
        case TemplateType::BBB: return "BBB";
        case TemplateType::BBB_STOP: return "BBB_STOP";
        case TemplateType::MMB: return "MMB";
        case TemplateType::MMB_STOP: return "MMB_STOP";
        case TemplateType::MFB: return "MFB";
        case TemplateType::MFB_STOP: return "MFB_STOP";
        case TemplateType::INVALID:
        default:
            return "INVALID";
    }
}

const char* DescribeIA64SlotType(UnitType unitType) {
    switch (unitType) {
        case UnitType::M_UNIT: return "M";
        case UnitType::I_UNIT: return "I";
        case UnitType::F_UNIT: return "F";
        case UnitType::B_UNIT: return "B";
        case UnitType::L_UNIT: return "L";
        case UnitType::X_UNIT: return "X";
        case UnitType::INVALID:
        default:
            return "?";
    }
}

const char* DescribeIA64DecoderFamily(UnitType unitType, uint8_t majorOpcode) {
    switch (unitType) {
        case UnitType::M_UNIT:
            return (majorOpcode <= 0x7) ? "M-type" : "A-type";
        case UnitType::I_UNIT:
            return (majorOpcode <= 0x7) ? "I-type" : "A-type";
        case UnitType::F_UNIT:
            return "F-type";
        case UnitType::B_UNIT:
            return "B-type";
        case UnitType::L_UNIT:
            return "L-unit";
        case UnitType::X_UNIT:
            return "X-type";
        case UnitType::INVALID:
        default:
            return "unknown";
    }
}

uint8_t ExtractIA64MajorOpcode(uint64_t slotBits) {
    return static_cast<uint8_t>((slotBits >> 37) & 0x0F);
}

std::string FormatIA64UnknownSlot(uint64_t bundleIP,
                                  size_t slotIndex,
                                  TemplateType templateType,
                                  UnitType unitType,
                                  uint64_t rawBits,
                                  bool fallbackPath) {
    const uint64_t raw41 = rawBits & 0x1FFFFFFFFFFULL;
    const uint8_t major = ExtractIA64MajorOpcode(raw41);
    const uint8_t x3 = static_cast<uint8_t>((raw41 >> 33) & 0x7);
    const uint8_t x6 = static_cast<uint8_t>((raw41 >> 27) & 0x3F);

    std::ostringstream oss;
    oss << "UNKNOWN IA64 SLOT: IP=0x" << std::hex << bundleIP
        << ", slot=" << std::dec << slotIndex
        << ", template=0x" << std::hex << static_cast<unsigned>(static_cast<uint8_t>(templateType))
        << "(" << DescribeIA64Template(templateType) << ")"
        << ", slotType=" << DescribeIA64SlotType(unitType)
        << ", raw41=0x" << raw41
        << ", major=0x" << static_cast<unsigned>(major)
        << ", x3=0x" << static_cast<unsigned>(x3)
        << ", x6=0x" << static_cast<unsigned>(x6)
        << ", path=" << (fallbackPath ? "fallback" : "normal")
        << ", decoder=" << DescribeIA64DecoderFamily(unitType, major);
    return oss.str();
}

// InstructionEx implementation
InstructionEx::InstructionEx() 
    : type_(InstructionType::NOP)
    , unit_(UnitType::I_UNIT)
    , rawBits_(0)
    , predicate_(0)
    , predicate2_(0)
    , dst_(0)
    , src1_(0)
    , src2_(0)
    , src3_(0)
    , immediate_(0)
    , hasImmediate_(false)
    , branchTarget_(0)
    , hasBranchTarget_(false)
    , compareCompleter_(CompareCompleter::NORMAL)
    , lfetchFault_(false)
    , lfetchExclusive_(false)
    , lfetchHint_(0)
    , registerUpdate_(false)
{}

InstructionEx::InstructionEx(InstructionType type, UnitType unit)
    : type_(type)
    , unit_(unit)
    , rawBits_(0)
    , predicate_(0)
    , predicate2_(0)
    , dst_(0)
    , src1_(0)
    , src2_(0)
    , src3_(0)
    , immediate_(0)
    , hasImmediate_(false)
    , branchTarget_(0)
    , hasBranchTarget_(false)
    , compareCompleter_(CompareCompleter::NORMAL)
    , lfetchFault_(false)
    , lfetchExclusive_(false)
    , lfetchHint_(0)
    , registerUpdate_(false)
{}

namespace {

bool suppressVerboseRseDiagnostics() {
    static const bool suppressed = std::getenv("GUIDEXOS_SUPPRESS_VERBOSE_TRACE") != nullptr;
    return suppressed;
}

uint64_t architecturalInstructionPointer(const CPUState& cpu) {
    constexpr uint64_t kPsrInstructionTranslation = 1ULL << 36;
    constexpr uint64_t kIa64KernelPhysicalBase = 0x04000000ULL;
    constexpr uint64_t kIa64KernelVirtualBase = 0xA000000100000000ULL;
    constexpr uint64_t kIa64KernelVirtualSpan = 0x01000000ULL;

    const uint64_t ip = cpu.GetIP();
    if ((cpu.GetPSR() & kPsrInstructionTranslation) != 0 &&
        ip >= kIa64KernelPhysicalBase &&
        ip - kIa64KernelPhysicalBase < kIa64KernelVirtualSpan) {
        return kIa64KernelVirtualBase + (ip - kIa64KernelPhysicalBase);
    }
    return ip;
}

const IA64AddressTranslator& replayAddressTranslator() {
    static const IA64AddressTranslator translator;
    return translator;
}

uint64_t translateIa64KernelDataAddress(CPUState& cpu,
                                        const IMemory& memory,
                                        uint64_t address,
                                        MemoryAccessType accessType,
                                        bool forceVirtualTranslation = false) {
    return replayAddressTranslator()
        .TranslateDataAddress(cpu, memory, address, accessType,
                              forceVirtualTranslation)
        .physicalAddress;
}

// This profile supports unaligned ordinary references within a 4 KiB page
// when ac is clear. Semaphore references always require natural alignment.
void checkIa64Alignment(const CPUState& cpu, uint64_t address, size_t size,
                        bool write, bool semaphore = false) {
    if (size <= 1 || (address & (size - 1)) == 0) return;
    if (semaphore || (cpu.GetPSR() & (1ULL << 3)) ||
        (address & 0xFFFULL) + size > 0x1000ULL)
        throw IA64InstructionFault(IA64InstructionFaultKind::UnalignedData, address, write);
}

void readIa64Data(CPUState& cpu,
                  const IMemory& memory,
                  uint64_t address,
                  uint8_t* destination,
                  size_t size) {
    checkIa64Alignment(cpu, address, size, false);
    replayAddressTranslator().ReadData(cpu, memory, address, destination, size);
}

void writeIa64Data(CPUState& cpu,
                   IMemory& memory,
                   uint64_t address,
                   const uint8_t* source,
                   size_t size) {
    checkIa64Alignment(cpu, address, size, true);
    replayAddressTranslator().WriteData(cpu, memory, address, source, size);
}

bool isRseRnatSlot(uint64_t address) {
    return ((address >> 3) & 0x3FULL) == 0x3FULL;
}

uint64_t advanceRsePointer(uint64_t address, int64_t registerCount) {
    if (registerCount == 0) return address;
    int64_t slot = static_cast<int64_t>((address >> 3) & 0x3FULL) + registerCount;
    int64_t collectionWords = 0;
    if (registerCount < 0) slot -= 0x3E;
    if (slot < 0) {
        while (slot <= -0x3F) {
            --collectionWords;
            slot += 0x3F;
        }
    } else {
        while (slot >= 0x3F) {
            ++collectionWords;
            slot -= 0x3F;
        }
    }
    return address + static_cast<uint64_t>(registerCount + collectionWords) * 8ULL;
}

uint64_t rseBackingRegisterCount(uint64_t begin, uint64_t end) {
    if (end < begin || ((begin | end) & 0x7ULL) != 0) {
        throw std::runtime_error("IA-64 RSE backing-store range is invalid");
    }
    uint64_t count = 0;
    for (uint64_t address = begin; address < end; address += 8) {
        if (!isRseRnatSlot(address) && ++count > NUM_STACKED_GENERAL_REGISTERS) {
            return count;
        }
        if (address > UINT64_MAX - 8) {
            throw std::runtime_error("IA-64 RSE backing-store range wraps");
        }
    }
    return count;
}

uint64_t rseCollectionAddress(uint64_t registerAddress) {
    return (registerAddress & ~0x1FFULL) | 0x1F8ULL;
}

bool rseBigEndian(const CPUState& cpu) {
    return (cpu.GetRSC() & (1ULL << 4)) != 0;
}

uint64_t readRseBackingWord(CPUState& cpu, const IMemory& memory, uint64_t address) {
    uint8_t bytes[8] = {};
    readIa64Data(cpu, memory, address, bytes, sizeof(bytes));
    uint64_t value = 0;
    if (rseBigEndian(cpu)) {
        for (uint8_t byte : bytes) value = (value << 8) | byte;
    } else {
        for (size_t i = 0; i < sizeof(bytes); ++i) {
            value |= static_cast<uint64_t>(bytes[i]) << (i * 8);
        }
    }
    return value;
}

void writeRseBackingWord(CPUState& cpu, IMemory& memory, uint64_t address,
                         uint64_t value) {
    uint8_t bytes[8] = {};
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        const size_t shiftIndex = rseBigEndian(cpu) ? (sizeof(bytes) - 1 - i) : i;
        bytes[i] = static_cast<uint8_t>(value >> (shiftIndex * 8));
    }
    writeIa64Data(cpu, memory, address, bytes, sizeof(bytes));
}

void invalidateStackedRegistersOutsideFrame(CPUState& cpu) {
    const size_t currentFrameSize = cpu.GetSOF();
    const size_t bof = cpu.GetRSEBOF();
    for (size_t offset = 0; offset < NUM_STACKED_GENERAL_REGISTERS; ++offset) {
        const size_t physical = (bof + offset) % NUM_STACKED_GENERAL_REGISTERS;
        if (offset < currentFrameSize) {
            cpu.SetRSEPhysicalPartition(physical, RSERegisterPartition::CURRENT);
            continue;
        }
        cpu.SetGRPhysical(NUM_STATIC_GR + physical, 0);
        cpu.SetGRNaTPhysical(NUM_STATIC_GR + physical, false);
        cpu.SetRSEPhysicalPartition(physical, RSERegisterPartition::INVALID);
    }
}

void spillRseRegisters(CPUState& cpu, IMemory& memory, uint64_t registerCount) {
    if (registerCount == 0) return;

    const uint64_t begin = cpu.GetBSPSTORE();
    const uint64_t bsp = cpu.GetBSP();
    const uint64_t dirtyCount = rseBackingRegisterCount(begin, bsp);
    if (dirtyCount > NUM_STACKED_GENERAL_REGISTERS || registerCount > dirtyCount) {
        throw std::runtime_error("IA-64 mandatory RSE spill exceeds the dirty partition");
    }

    uint64_t address = begin;
    const uint64_t end = advanceRsePointer(begin, static_cast<int64_t>(registerCount));
    uint64_t rnat = cpu.GetRNAT();
    uint64_t transferred = 0;
    size_t storeReg = cpu.GetRSEStoreReg();

    while (address < end) {
        if (isRseRnatSlot(address)) {
            writeRseBackingWord(cpu, memory, address, rnat & ~(1ULL << 63));
            address += 8;
            cpu.SetBSPSTORE(address);
            rnat = 0;
            cpu.SetRNAT(rnat);
            continue;
        }

        const size_t physical = (storeReg + transferred) %
                                NUM_STACKED_GENERAL_REGISTERS;
        if (cpu.GetRSEPhysicalPartition(physical) != RSERegisterPartition::DIRTY) {
            throw std::runtime_error(
                "IA-64 mandatory RSE spill encountered a non-dirty physical register");
        }

        const size_t physicalRegister = NUM_STATIC_GR + physical;
        const uint64_t natMask = 1ULL << ((address >> 3) & 0x3FULL);
        if (cpu.GetGRNaTPhysical(physicalRegister)) rnat |= natMask;
        else rnat &= ~natMask;
        writeRseBackingWord(cpu, memory, address,
                            cpu.GetGRPhysical(physicalRegister));

        cpu.SetRSEPhysicalPartition(physical, RSERegisterPartition::CLEAN);
        ++transferred;
        address += 8;
        cpu.SetBSPSTORE(address);
        cpu.SetRSEStoreRegForCheckpoint(
            static_cast<uint8_t>((storeReg + transferred) %
                                 NUM_STACKED_GENERAL_REGISTERS));
        cpu.SetRNAT(rnat);
    }

    if (transferred != registerCount) {
        throw std::runtime_error("IA-64 mandatory RSE spill transferred an incomplete range");
    }
}

void continueIncompleteRseReturnFill(CPUState& cpu, IMemory& memory) {
    const uint64_t bsp = cpu.GetBSP();
    const uint64_t end = cpu.GetBSPSTORE();
    uint64_t address = cpu.GetRSELoadPointer();
    if (end <= bsp) return;
    if (address < bsp || address > end) {
        throw std::runtime_error("IA-64 incomplete return fill has an invalid load frontier");
    }

    const uint64_t liveRnatRegion = end & ~0x1FFULL;
    size_t loadReg = cpu.GetRSELoadReg();
    while (address < end) {
        if (isRseRnatSlot(address)) {
            (void)readRseBackingWord(cpu, memory, address);
            address += 8;
            cpu.SetRSELoadPointer(address);
            continue;
        }

        const uint64_t region = address & ~0x1FFULL;
        uint64_t rnat = 0;
        if (region == liveRnatRegion) {
            rnat = cpu.GetRNAT();
        } else {
            const uint64_t collectionAddress = rseCollectionAddress(address);
            if (collectionAddress >= end) {
                throw std::runtime_error(
                    "IA-64 return fill requires an RNAT collection beyond BSPSTORE");
            }
            rnat = readRseBackingWord(cpu, memory, collectionAddress);
        }

        const uint64_t value = readRseBackingWord(cpu, memory, address);
        const size_t physical = loadReg % NUM_STACKED_GENERAL_REGISTERS;
        const size_t physicalRegister = NUM_STATIC_GR + physical;
        cpu.SetGRPhysical(physicalRegister, value);
        cpu.SetGRNaTPhysical(physicalRegister,
                             (rnat & (1ULL << ((address >> 3) & 0x3FULL))) != 0);
        cpu.SetRSEPhysicalPartition(physical, RSERegisterPartition::CLEAN);
        ++loadReg;
        address += 8;
        cpu.SetRSELoadRegForCheckpoint(static_cast<uint8_t>(
            loadReg % NUM_STACKED_GENERAL_REGISTERS));
        cpu.SetRSELoadPointer(address);
    }

    const uint8_t targetBof = cpu.GetRSEBOF();
    const uint64_t targetBsp = cpu.GetBSP();
    const uint64_t targetRegion = targetBsp & ~0x1FFULL;
    if (targetRegion != liveRnatRegion) {
        cpu.SetRNAT(readRseBackingWord(cpu, memory,
                                      rseCollectionAddress(targetBsp)));
    }
    for (size_t offset = 0; offset < cpu.GetSOF(); ++offset) {
        const size_t physical = (static_cast<size_t>(targetBof) + offset) %
                                NUM_STACKED_GENERAL_REGISTERS;
        cpu.SetRSEPhysicalPartition(physical, RSERegisterPartition::CURRENT);
    }
    cpu.SetBSPSTORE(targetBsp);
    cpu.SetRSELoadPointer(targetBsp);
    cpu.SetRSEStoreRegForCheckpoint(targetBof);
    cpu.SetRSELoadRegForCheckpoint(targetBof);
}

void restoreRseReturnFrame(CPUState& cpu, IMemory& memory) {
    const uint64_t callerCfm = cpu.GetPFS();
    const uint8_t callerSof = static_cast<uint8_t>(callerCfm & 0x7FULL);
    const uint8_t callerSol = static_cast<uint8_t>((callerCfm >> 7) & 0x7FULL);
    if (callerSol > callerSof || callerSof > NUM_STACKED_GENERAL_REGISTERS) {
        throw std::runtime_error("IA-64 br.ret encountered an invalid PFS.SOL");
    }
    const uint8_t returnedFromBof = cpu.GetRSEBOF();
    const uint8_t returnedFromSof = cpu.GetSOF();
    const uint64_t returnBsp = advanceRsePointer(
        cpu.GetBSP(), -static_cast<int64_t>(callerSol));
    const uint64_t oldBspstore = cpu.GetBSPSTORE();
    const uint8_t returnBof = static_cast<uint8_t>(
        (static_cast<size_t>(cpu.GetRSEBOF()) +
         NUM_STACKED_GENERAL_REGISTERS - callerSol) %
        NUM_STACKED_GENERAL_REGISTERS);

    const uint8_t returnedToBof = static_cast<uint8_t>(
        (static_cast<size_t>(returnedFromBof) +
         NUM_STACKED_GENERAL_REGISTERS - callerSol) %
        NUM_STACKED_GENERAL_REGISTERS);
    std::array<bool, NUM_STACKED_GENERAL_REGISTERS> returnedToFrame{};
    for (size_t offset = 0; offset < callerSof; ++offset) {
        returnedToFrame[(static_cast<size_t>(returnedToBof) + offset) %
                        NUM_STACKED_GENERAL_REGISTERS] = true;
    }
    const auto discardReturnedFromFrame = [&]() {
        for (size_t offset = 0; offset < returnedFromSof; ++offset) {
            const size_t physical = (static_cast<size_t>(returnedFromBof) + offset) %
                                    NUM_STACKED_GENERAL_REGISTERS;
            if (returnedToFrame[physical]) continue;
            cpu.SetGRPhysical(NUM_STATIC_GR + physical, 0);
            cpu.SetGRNaTPhysical(NUM_STATIC_GR + physical, false);
            cpu.SetRSEPhysicalPartition(physical, RSERegisterPartition::INVALID);
        }
    };

    // Commit the target frame before mandatory loads. If a load faults, the
    // architecture exposes an incomplete current frame with BSPSTORE above
    // BSP; the RSE load pointer records exactly which transfer remains.
    const uint64_t oldCfm = cpu.GetCFM();
    const uint64_t oldBsp = cpu.GetBSP();
    const uint64_t oldLoadPointer = cpu.GetRSELoadPointer();
    const uint8_t oldBof = cpu.GetRSEBOF();
    const uint8_t oldLoadReg = cpu.GetRSELoadReg();
    cpu.RewindBSPForReturn();
    if (returnBsp < oldBspstore) {
        cpu.SetRSELoadPointer(returnBsp);
        cpu.SetRSELoadRegForCheckpoint(returnBof);
        try {
            continueIncompleteRseReturnFill(cpu, memory);
        } catch (const IA64TranslationFault&) {
            discardReturnedFromFrame();
            throw;
        } catch (...) {
            // Only a typed guest translation fault becomes an architectural
            // interruption. Keep host memory and emulator failures on their
            // established error path and do not commit br.ret's frame move.
            cpu.SetCFM(oldCfm);
            cpu.SetBSP(oldBsp);
            cpu.SetRSEBOFForCheckpoint(oldBof);
            cpu.SetRSELoadPointer(oldLoadPointer);
            cpu.SetRSELoadRegForCheckpoint(oldLoadReg);
            throw;
        }
    }
    discardReturnedFromFrame();
}

}

void ResumeIncompleteRseReturnFrame(CPUState& cpu, IMemory& memory) {
    continueIncompleteRseReturnFill(cpu, memory);
}

void InstructionEx::SetOperands(uint8_t dst, uint8_t src1, uint8_t src2) {
    dst_ = dst;
    src1_ = src1;
    src2_ = src2;
}

void InstructionEx::SetOperands4(uint8_t dst, uint8_t src1, uint8_t src2, uint8_t src3) {
    dst_ = dst;
    src1_ = src1;
    src2_ = src2;
    src3_ = src3;
}

void InstructionEx::SetImmediate(uint64_t imm) {
    immediate_ = imm;
    hasImmediate_ = true;
}

void InstructionEx::SetBranchTarget(uint64_t target) {
    branchTarget_ = target;
    hasBranchTarget_ = true;
}

// Helper function to check if predicate is true
static bool CheckPredicate(const CPUState& cpu, uint8_t predReg) {
    if (predReg == 0) {
        return true;  // PR0 is always true
    }
    return cpu.GetPR(predReg);
}

// Helper for sign extension
static int64_t SignExtend(uint64_t value, int bits) {
    uint64_t sign_bit = 1ULL << (bits - 1);
    if (value & sign_bit) {
        uint64_t mask = ~((1ULL << bits) - 1);
        return static_cast<int64_t>(value | mask);
    }
    return static_cast<int64_t>(value);
}

static uint64_t DecodeMovPrRotImmediate(uint64_t slotBits) {
    // I24: mov pr.rot = imm44. The 28-bit encoded immediate is split across
    // the I-format payload and sign-extended before the low 16 bits are restored.
    const uint64_t imm27 = (slotBits >> 6) & 0x7FFFFFFULL;
    const uint64_t sign = (slotBits >> 36) & 0x1ULL;
    const uint64_t imm28 = imm27 | (sign << 27);
    return static_cast<uint64_t>(SignExtend(imm28, 28)) << 16;
}

struct UInt128Parts {
    uint64_t lo;
    uint64_t hi;
};

static UInt128Parts MultiplyUnsigned64(uint64_t left, uint64_t right) {
    const uint64_t leftLo = left & 0xFFFFFFFFULL;
    const uint64_t leftHi = left >> 32;
    const uint64_t rightLo = right & 0xFFFFFFFFULL;
    const uint64_t rightHi = right >> 32;
    const uint64_t p0 = leftLo * rightLo;
    const uint64_t p1 = leftLo * rightHi;
    const uint64_t p2 = leftHi * rightLo;
    const uint64_t p3 = leftHi * rightHi;

    UInt128Parts result{p0, p3};
    const uint64_t middle = (p0 >> 32) + (p1 & 0xFFFFFFFFULL) +
                            (p2 & 0xFFFFFFFFULL);
    result.lo = (p0 & 0xFFFFFFFFULL) | (middle << 32);
    result.hi += (p1 >> 32) + (p2 >> 32) + (middle >> 32);
    return result;
}

static UInt128Parts MultiplySigned64(uint64_t left, uint64_t right) {
    UInt128Parts result = MultiplyUnsigned64(left, right);
    if ((left >> 63) != 0) {
        result.hi -= right;
    }
    if ((right >> 63) != 0) {
        result.hi -= left;
    }
    return result;
}

static UInt128Parts AddUInt128(UInt128Parts left, uint64_t right) {
    const uint64_t oldLo = left.lo;
    left.lo += right;
    if (left.lo < oldLo) {
        ++left.hi;
    }
    return left;
}

static uint64_t ReadLittleEndian64(const uint8_t* bytes) {
    uint64_t value = 0;
    for (size_t i = 0; i < sizeof(value); ++i) {
        value |= static_cast<uint64_t>(bytes[i]) << (i * 8);
    }
    return value;
}

static void WriteLittleEndian64(uint8_t* bytes, uint64_t value) {
    for (size_t i = 0; i < sizeof(value); ++i) {
        bytes[i] = static_cast<uint8_t>(value >> (i * 8));
    }
}

static bool IsNatVal(const uint8_t* bytes) {
    const uint64_t significand = ReadLittleEndian64(bytes);
    const uint64_t signAndExponent = ReadLittleEndian64(bytes + 8);
    return significand == 0 &&
           (signAndExponent & 0x3FFFFULL) == 0x1FFFEULL;
}

static void WriteNatVal(uint8_t* bytes) {
    std::memset(bytes, 0, 16);
    WriteLittleEndian64(bytes + 8, 0x1FFFEULL);
}

// F1 arithmetic works on the IA-64 register format rather than the host
// floating-point format.  A small fixed-width integer is sufficient here:
// the exact product is at most 128 bits and the addend can be aligned with it
// for every result that can affect a 64-bit register-format significand.
struct WideInteger {
    static constexpr size_t kLimbCount = 12;
    std::array<uint32_t, kLimbCount> limbs{};

    bool IsZero() const {
        for (uint32_t limb : limbs) {
            if (limb != 0) {
                return false;
            }
        }
        return true;
    }

    int BitLength() const {
        for (size_t i = kLimbCount; i-- > 0;) {
            const uint32_t limb = limbs[i];
            if (limb == 0) {
                continue;
            }
            int bits = 0;
            uint32_t value = limb;
            while (value != 0) {
                value >>= 1;
                ++bits;
            }
            return static_cast<int>(i * 32 + bits);
        }
        return 0;
    }

    uint64_t Low64() const {
        return static_cast<uint64_t>(limbs[0]) |
               (static_cast<uint64_t>(limbs[1]) << 32);
    }

    bool TestBit(size_t bit) const {
        const size_t limb = bit / 32;
        return limb < kLimbCount && ((limbs[limb] >> (bit % 32)) & 1U) != 0;
    }

    bool AnyBelow(size_t bitCount) const {
        const size_t fullLimbs = bitCount / 32;
        for (size_t i = 0; i < std::min(fullLimbs, kLimbCount); ++i) {
            if (limbs[i] != 0) {
                return true;
            }
        }
        if (fullLimbs < kLimbCount && (bitCount % 32) != 0) {
            const uint32_t mask = (1U << (bitCount % 32)) - 1U;
            return (limbs[fullLimbs] & mask) != 0;
        }
        return false;
    }

    WideInteger ShiftLeft(size_t bits) const {
        WideInteger result;
        if (bits >= kLimbCount * 32) {
            return result;
        }
        const size_t limbShift = bits / 32;
        const size_t bitShift = bits % 32;
        for (size_t i = 0; i + limbShift < kLimbCount; ++i) {
            result.limbs[i + limbShift] |= limbs[i] << bitShift;
            if (bitShift != 0 && i + limbShift + 1 < kLimbCount) {
                result.limbs[i + limbShift + 1] |= limbs[i] >> (32 - bitShift);
            }
        }
        return result;
    }

    WideInteger ShiftRight(size_t bits) const {
        WideInteger result;
        if (bits >= kLimbCount * 32) {
            return result;
        }
        const size_t limbShift = bits / 32;
        const size_t bitShift = bits % 32;
        for (size_t i = 0; i + limbShift < kLimbCount; ++i) {
            const size_t source = i + limbShift;
            result.limbs[i] |= limbs[source] >> bitShift;
            if (bitShift != 0 && source + 1 < kLimbCount) {
                result.limbs[i] |= limbs[source + 1] << (32 - bitShift);
            }
        }
        return result;
    }

    static WideInteger FromU64(uint64_t value) {
        WideInteger result;
        result.limbs[0] = static_cast<uint32_t>(value);
        result.limbs[1] = static_cast<uint32_t>(value >> 32);
        return result;
    }

    static WideInteger FromUInt128(const UInt128Parts& value) {
        WideInteger result;
        result.limbs[0] = static_cast<uint32_t>(value.lo);
        result.limbs[1] = static_cast<uint32_t>(value.lo >> 32);
        result.limbs[2] = static_cast<uint32_t>(value.hi);
        result.limbs[3] = static_cast<uint32_t>(value.hi >> 32);
        return result;
    }

    static WideInteger Add(const WideInteger& left, const WideInteger& right) {
        WideInteger result;
        uint64_t carry = 0;
        for (size_t i = 0; i < kLimbCount; ++i) {
            const uint64_t sum = static_cast<uint64_t>(left.limbs[i]) +
                                 right.limbs[i] + carry;
            result.limbs[i] = static_cast<uint32_t>(sum);
            carry = sum >> 32;
        }
        return result;
    }

    // The caller must provide left >= right.
    static WideInteger Subtract(const WideInteger& left, const WideInteger& right) {
        WideInteger result;
        uint64_t borrow = 0;
        for (size_t i = 0; i < kLimbCount; ++i) {
            const uint64_t subtrahend = static_cast<uint64_t>(right.limbs[i]) + borrow;
            result.limbs[i] = static_cast<uint32_t>(
                static_cast<uint64_t>(left.limbs[i]) - subtrahend);
            borrow = static_cast<uint64_t>(left.limbs[i]) < subtrahend ? 1 : 0;
        }
        return result;
    }

    static int Compare(const WideInteger& left, const WideInteger& right) {
        for (size_t i = kLimbCount; i-- > 0;) {
            if (left.limbs[i] != right.limbs[i]) {
                return left.limbs[i] < right.limbs[i] ? -1 : 1;
            }
        }
        return 0;
    }
};

struct SignedWideInteger {
    bool negative = false;
    WideInteger magnitude;
};

static SignedWideInteger AddSignedWide(const SignedWideInteger& left,
                                       const SignedWideInteger& right) {
    SignedWideInteger result;
    if (left.negative == right.negative) {
        result.negative = left.negative;
        result.magnitude = WideInteger::Add(left.magnitude, right.magnitude);
        return result;
    }

    const int comparison = WideInteger::Compare(left.magnitude, right.magnitude);
    if (comparison == 0) {
        return result;
    }
    if (comparison > 0) {
        result.negative = left.negative;
        result.magnitude = WideInteger::Subtract(left.magnitude, right.magnitude);
    } else {
        result.negative = right.negative;
        result.magnitude = WideInteger::Subtract(right.magnitude, left.magnitude);
    }
    return result;
}

struct IA64FloatingValue {
    uint64_t significand = 0;
    uint32_t exponent = 0;
    bool negative = false;
    bool natVal = false;
};

static IA64FloatingValue ReadIA64FloatingValue(const uint8_t* bytes) {
    const uint64_t signAndExponent = ReadLittleEndian64(bytes + 8);
    IA64FloatingValue value;
    value.significand = ReadLittleEndian64(bytes);
    value.exponent = static_cast<uint32_t>(signAndExponent & 0x1FFFFULL);
    value.negative = (signAndExponent & (1ULL << 17)) != 0;
    value.natVal = IsNatVal(bytes);
    return value;
}

enum class IA64FloatingClass {
    Zero,
    Finite,
    PositiveInfinity,
    NegativeInfinity,
    NaN,
    Unsupported,
    PseudoZero,
};

static IA64FloatingClass ClassifyIA64FloatingValue(const IA64FloatingValue& value) {
    if (value.natVal) {
        // NaTVal is handled before classification by the approximation
        // instructions and is not an IEEE value.
        return IA64FloatingClass::Unsupported;
    }
    if (value.exponent == 0x1FFFFU) {
        if (value.significand == 0x8000000000000000ULL) {
            return value.negative ? IA64FloatingClass::NegativeInfinity
                                   : IA64FloatingClass::PositiveInfinity;
        }
        return value.significand & 0x8000000000000000ULL
            ? IA64FloatingClass::NaN
            : IA64FloatingClass::Unsupported;
    }
    if (value.significand == 0) {
        return value.exponent == 0 ? IA64FloatingClass::Zero
                                   : IA64FloatingClass::PseudoZero;
    }
    return IA64FloatingClass::Finite;
}

static bool IsIA64Finite(IA64FloatingClass value) {
    return value == IA64FloatingClass::Finite;
}

static bool IsIA64ZeroLike(IA64FloatingClass value) {
    return value == IA64FloatingClass::Zero ||
           value == IA64FloatingClass::PseudoZero;
}

static bool IsIA64NaNLike(IA64FloatingClass value) {
    return value == IA64FloatingClass::NaN ||
           value == IA64FloatingClass::Unsupported;
}

static long double IA64ToLongDouble(const IA64FloatingValue& value) {
    if (value.significand == 0) {
        return value.negative ? -0.0L : 0.0L;
    }

    // The register format uses an explicit integer bit and a bias of 65535.
    // Exponent zero has the double-extended denormal scale from Volume 1,
    // rather than the normal biased-exponent formula.
    const int exponent = value.exponent == 0
        ? -16382 - 63
        : static_cast<int>(value.exponent) - 65535 - 63;
    const long double magnitude = std::ldexp(
        static_cast<long double>(value.significand), exponent);
    return value.negative ? -magnitude : magnitude;
}

static void WriteIA64Zero(uint8_t* bytes, bool negative) {
    std::memset(bytes, 0, 16);
    WriteLittleEndian64(bytes + 8, negative ? (1ULL << 17) : 0);
}

static void WriteIA64Infinity(uint8_t* bytes, bool negative) {
    std::memset(bytes, 0, 16);
    WriteLittleEndian64(bytes, 0x8000000000000000ULL);
    WriteLittleEndian64(bytes + 8, 0x1FFFFULL | (negative ? (1ULL << 17) : 0));
}

static void WriteIA64NaN(uint8_t* bytes) {
    std::memset(bytes, 0, 16);
    // Canonical quiet NaN: exponent all ones and significand 1.10...0.
    WriteLittleEndian64(bytes, 0xC000000000000000ULL);
    WriteLittleEndian64(bytes + 8, 0x1FFFFULL);
}

static void WriteIA64Approximation(uint8_t* bytes,
                                   long double value,
                                   bool negative) {
    if (value == 0.0L) {
        WriteIA64Zero(bytes, negative);
        return;
    }
    if (!std::isfinite(value)) {
        WriteIA64Infinity(bytes, negative);
        return;
    }

    const long double magnitude = std::fabs(value);
    int exponent = 0;
    const long double fraction = std::frexp(magnitude, &exponent);
    const long double scaled = std::ldexp(fraction, 64);
    const long double highPart = std::floor(scaled / 4294967296.0L);
    uint64_t high = static_cast<uint64_t>(highPart);
    uint64_t low = static_cast<uint64_t>(std::floor(
        scaled - highPart * 4294967296.0L + 0.5L));
    if (low == 0x100000000ULL) {
        low = 0;
        ++high;
    }

    int64_t biasedExponent = static_cast<int64_t>(65535) + exponent - 1;
    if (high >= 0x100000000ULL) {
        // Rounding 1.111... upward produces 1.000... at the next exponent.
        high = 0x80000000ULL;
        low = 0;
        ++biasedExponent;
    }

    if (biasedExponent >= 0x1FFFF) {
        WriteIA64Infinity(bytes, negative);
        return;
    }
    if (biasedExponent <= 0) {
        // This path is outside the normal Debian/Gentoo operands. Preserve a
        // finite result without manufacturing an unsupported encoding.
        WriteIA64Zero(bytes, negative);
        return;
    }

    std::memset(bytes, 0, 16);
    WriteLittleEndian64(bytes, (high << 32) | low);
    WriteLittleEndian64(bytes + 8,
                        static_cast<uint64_t>(biasedExponent) |
                        (negative ? (1ULL << 17) : 0));
}

static void ExecuteReciprocalApproximation(CPUState& cpu,
                                            InstructionType type,
                                            uint64_t rawBits,
                                            uint8_t destination,
                                            uint8_t source1,
                                            uint8_t source2,
                                            uint8_t predicate2) {
    // sf selects the architectural FPSR status bank. guideXOS currently has
    // no floating-point exception/status implementation, so the numerical
    // result is independent of this field; retaining it in rawBits keeps the
    // decode/disassembly and future FPSR integration correct.
    (void)rawBits;

    uint8_t source1Bytes[16] = {};
    uint8_t source2Bytes[16] = {};
    uint8_t resultBytes[16] = {};
    cpu.GetFR(source1, source1Bytes);
    const IA64FloatingValue first = ReadIA64FloatingValue(source1Bytes);

    if (type == InstructionType::FRSQRTA) {
        if (first.natVal) {
            WriteNatVal(resultBytes);
            cpu.SetFR(destination, resultBytes);
            cpu.SetPR(predicate2, false);
            return;
        }

        const IA64FloatingClass classification = ClassifyIA64FloatingValue(first);
        if (IsIA64ZeroLike(classification)) {
            WriteIA64Infinity(resultBytes, first.negative);
            cpu.SetPR(predicate2, false);
        } else if (classification == IA64FloatingClass::PositiveInfinity) {
            WriteIA64Zero(resultBytes, false);
            cpu.SetPR(predicate2, false);
        } else if (IsIA64Finite(classification) && !first.negative) {
            const long double input = IA64ToLongDouble(first);
            WriteIA64Approximation(resultBytes, 1.0L / std::sqrt(input), false);
            cpu.SetPR(predicate2, true);
        } else {
            WriteIA64NaN(resultBytes);
            cpu.SetPR(predicate2, false);
        }
        cpu.SetFR(destination, resultBytes);
        return;
    }

    cpu.GetFR(source2, source2Bytes);
    const IA64FloatingValue second = ReadIA64FloatingValue(source2Bytes);
    if (first.natVal || second.natVal) {
        WriteNatVal(resultBytes);
        cpu.SetFR(destination, resultBytes);
        cpu.SetPR(predicate2, false);
        return;
    }

    const IA64FloatingClass numeratorClass = ClassifyIA64FloatingValue(first);
    const IA64FloatingClass denominatorClass = ClassifyIA64FloatingValue(second);
    const bool numeratorZero = IsIA64ZeroLike(numeratorClass);
    const bool denominatorZero = IsIA64ZeroLike(denominatorClass);
    const bool numeratorFinite = IsIA64Finite(numeratorClass);
    const bool denominatorFinite = IsIA64Finite(denominatorClass);
    const bool numeratorInfinity = numeratorClass == IA64FloatingClass::PositiveInfinity ||
                                   numeratorClass == IA64FloatingClass::NegativeInfinity;
    const bool denominatorInfinity = denominatorClass == IA64FloatingClass::PositiveInfinity ||
                                     denominatorClass == IA64FloatingClass::NegativeInfinity;

    if (IsIA64NaNLike(numeratorClass) || IsIA64NaNLike(denominatorClass) ||
        (numeratorInfinity && denominatorInfinity) ||
        (numeratorZero && denominatorZero)) {
        WriteIA64NaN(resultBytes);
        cpu.SetPR(predicate2, false);
    } else if (numeratorInfinity || denominatorZero) {
        WriteIA64Infinity(resultBytes, first.negative != second.negative);
        cpu.SetPR(predicate2, false);
    } else if (denominatorInfinity || numeratorZero) {
        WriteIA64Zero(resultBytes, first.negative != second.negative);
        cpu.SetPR(predicate2, false);
    } else if (numeratorFinite && denominatorFinite) {
        WriteIA64Approximation(resultBytes,
                               1.0L / std::fabs(IA64ToLongDouble(second)),
                               second.negative);
        cpu.SetPR(predicate2, true);
    } else {
        WriteIA64NaN(resultBytes);
        cpu.SetPR(predicate2, false);
    }
    cpu.SetFR(destination, resultBytes);
}

static void ExecuteUnsignedFixedTruncate(CPUState& cpu,
                                          uint8_t destination,
                                          uint8_t source) {
    uint8_t sourceBytes[16] = {};
    uint8_t resultBytes[16] = {};
    cpu.GetFR(source, sourceBytes);
    const IA64FloatingValue value = ReadIA64FloatingValue(sourceBytes);

    if (value.natVal) {
        WriteNatVal(resultBytes);
        cpu.SetFR(destination, resultBytes);
        return;
    }

    // The ELILO helper converts a positive, finite quotient into IA-64's
    // integer format before feeding it to XMA.L.  For a normal register-format
    // value, changing the exponent from E to the integer-format exponent
    // 0x1003E is an exact power-of-two shift of the significand.
    if (value.negative ||
        !IsIA64Finite(ClassifyIA64FloatingValue(value))) {
        cpu.SetFR(destination, sourceBytes);
        return;
    }

    constexpr int64_t kIntegerExponent = 0x1003E;
    const int64_t shift = static_cast<int64_t>(value.exponent) -
                          kIntegerExponent;
    uint64_t integerValue = 0;
    if (shift >= 64) {
        integerValue = 0;
    } else if (shift >= 0) {
        integerValue = value.significand << static_cast<unsigned>(shift);
    } else if (shift > -64) {
        integerValue = value.significand >> static_cast<unsigned>(-shift);
    }

    WriteLittleEndian64(resultBytes, integerValue);
    WriteLittleEndian64(resultBytes + 8, kIntegerExponent);
    cpu.SetFR(destination, resultBytes);
}

static void ExecuteSignedFixedTruncate(CPUState& cpu,
                                        uint8_t destination,
                                        uint8_t source) {
    uint8_t sourceBytes[16] = {};
    uint8_t resultBytes[16] = {};
    cpu.GetFR(source, sourceBytes);
    const IA64FloatingValue value = ReadIA64FloatingValue(sourceBytes);

    if (value.natVal) {
        WriteNatVal(resultBytes);
        cpu.SetFR(destination, resultBytes);
        return;
    }

    // fcvt.fx.trunc converts a finite floating-point value to a signed
    // integer in IA-64 integer format: the two's-complement integer lives in
    // the significand field with the integer-format exponent 0x1003e and the
    // sign field clear.  The ELILO __modsi3/__divsi3 helpers feed the result
    // straight into xma.l, which reads the significand as a signed 64-bit
    // value, so the sign must be folded into the two's complement.
    constexpr int64_t kIntegerExponent = 0x1003E;
    if (value.significand == 0) {
        WriteLittleEndian64(resultBytes, 0);
        WriteLittleEndian64(resultBytes + 8, kIntegerExponent);
        cpu.SetFR(destination, resultBytes);
        return;
    }

    const int64_t shift = static_cast<int64_t>(value.exponent) -
                          kIntegerExponent;
    uint64_t integerValue = 0;
    if (shift >= 64) {
        integerValue = 0;
    } else if (shift >= 0) {
        integerValue = value.significand << static_cast<unsigned>(shift);
    } else if (shift > -64) {
        integerValue = value.significand >> static_cast<unsigned>(-shift);
    }
    if (value.negative) {
        integerValue = ~integerValue + 1ULL;
    }

    WriteLittleEndian64(resultBytes, integerValue);
    WriteLittleEndian64(resultBytes + 8, kIntegerExponent);
    cpu.SetFR(destination, resultBytes);
}

static uint64_t FloatingStatusControls(const CPUState& cpu, uint64_t rawBits) {
    // FPSR has six trap bits followed by four 13-bit status fields.
    const unsigned sf = static_cast<unsigned>((rawBits >> 34) & 3);
    return (cpu.GetAR(40) >> (6 + 13 * sf)) & 0x7f;
}

static unsigned FusedArithmeticPrecisionBits(const CPUState& cpu, uint64_t rawBits) {
    const uint8_t major = static_cast<uint8_t>((rawBits >> 37) & 0x0F);
    const bool fixedSingle = ((rawBits >> 36) & 1ULL) != 0;
    if (fixedSingle) return 24;
    if (major == 0x9 || major == 0xB || major == 0xD) return 53;

    // Unqualified arithmetic uses the selected status field's dynamic pc.
    // Encoding 01 is reserved. Use the widest modeled precision for it.
    switch ((FloatingStatusControls(cpu, rawBits) >> 2) & 3) {
        case 0: return 24;
        case 2: return 53;
        default: return 64;
    }
}

static bool ShouldRoundUp(const WideInteger& magnitude,
                          size_t shift,
                          uint64_t retained,
                          bool negative,
                          uint8_t roundingControl) {
    if (shift == 0) {
        return false;
    }
    const bool discarded = magnitude.AnyBelow(shift);
    switch (roundingControl & 0x03) {
        case 1: // round toward zero
            return false;
        case 2: // round toward +infinity
            return !negative && discarded;
        case 3: // round toward -infinity
            return negative && discarded;
        case 0: // round to nearest, ties to even
        default:
            if (!magnitude.TestBit(shift - 1)) {
                return false;
            }
            return magnitude.AnyBelow(shift - 1) || ((retained & 1ULL) != 0);
    }
}

static void WriteRoundedIA64Value(uint8_t* bytes,
                                  const SignedWideInteger& exact,
                                  int64_t exponentBase,
                                  unsigned precisionBits,
                                  uint8_t roundingControl) {
    if (exact.magnitude.IsZero()) {
        std::memset(bytes, 0, 16);
        return;
    }

    const int originalBitLength = exact.magnitude.BitLength();
    const size_t shift = originalBitLength > static_cast<int>(precisionBits)
        ? static_cast<size_t>(originalBitLength - static_cast<int>(precisionBits))
        : 0;
    uint64_t retained = exact.magnitude.ShiftRight(shift).Low64();
    if (ShouldRoundUp(exact.magnitude, shift, retained, exact.negative, roundingControl)) {
        ++retained;
    }

    int64_t resultBitLength = originalBitLength;
    if (precisionBits < 64 && retained == (1ULL << precisionBits)) {
        retained >>= 1;
        ++resultBitLength;
    }
    if (originalBitLength < static_cast<int>(precisionBits)) {
        retained <<= static_cast<unsigned>(precisionBits - originalBitLength);
    }
    const uint64_t significand = precisionBits == 64
        ? retained
        : (retained << (64 - precisionBits));
    int64_t exponent = static_cast<int64_t>(0x1003E) + exponentBase +
                       resultBitLength - 64;
    exponent = std::max<int64_t>(0, std::min<int64_t>(0x1FFFF, exponent));

    std::memset(bytes, 0, 16);
    WriteLittleEndian64(bytes, significand);
    WriteLittleEndian64(bytes + 8,
                        static_cast<uint64_t>(exponent) |
                        (exact.negative ? (1ULL << 17) : 0));
}

static void ExecuteFusedArithmetic(CPUState& cpu,
                                   InstructionType type,
                                   uint64_t rawBits,
                                   uint8_t destination,
                                   uint8_t multiplicand,
                                   uint8_t multiplier,
                                   uint8_t addend) {
    uint8_t multiplicandBytes[16] = {};
    uint8_t multiplierBytes[16] = {};
    uint8_t addendBytes[16] = {};
    cpu.GetFR(multiplicand, multiplicandBytes);
    cpu.GetFR(multiplier, multiplierBytes);
    if (addend != 0) {
        cpu.GetFR(addend, addendBytes);
    }

    const IA64FloatingValue left = ReadIA64FloatingValue(multiplicandBytes);
    const IA64FloatingValue right = ReadIA64FloatingValue(multiplierBytes);
    const IA64FloatingValue addendValue = ReadIA64FloatingValue(addendBytes);
    uint8_t resultBytes[16] = {};
    if (left.natVal || right.natVal || (addend != 0 && addendValue.natVal)) {
        WriteNatVal(resultBytes);
        cpu.SetFR(destination, resultBytes);
        return;
    }

    constexpr int64_t kIntegerExponent = 0x1003E;
    const int64_t productExponent =
        static_cast<int64_t>(left.exponent) - kIntegerExponent +
        static_cast<int64_t>(right.exponent) - kIntegerExponent;
    const int64_t addendExponent = addend == 0
        ? productExponent
        : static_cast<int64_t>(addendValue.exponent) - kIntegerExponent;
    const bool productNegative = (left.negative != right.negative) ==
                                 (type != InstructionType::FNMA);
    const bool addendNegative = addend != 0 &&
                                (addendValue.negative != (type == InstructionType::FMS));

    SignedWideInteger exactProduct;
    exactProduct.negative = productNegative;
    exactProduct.magnitude = WideInteger::FromUInt128(
        MultiplyUnsigned64(left.significand, right.significand));
    SignedWideInteger exact = exactProduct;
    if (addend != 0) {
        if (exactProduct.magnitude.IsZero()) {
            exact.negative = addendNegative;
            exact.magnitude = WideInteger::FromU64(addendValue.significand);
            WriteRoundedIA64Value(resultBytes,
                                  exact,
                                  addendExponent,
                                  FusedArithmeticPrecisionBits(cpu, rawBits),
                                  static_cast<uint8_t>((FloatingStatusControls(cpu, rawBits) >> 4) & 3));
            cpu.SetFR(destination, resultBytes);
            return;
        }
        if (addendValue.significand == 0) {
            WriteRoundedIA64Value(resultBytes,
                                  exactProduct,
                                  productExponent,
                                  FusedArithmeticPrecisionBits(cpu, rawBits),
                                  static_cast<uint8_t>((FloatingStatusControls(cpu, rawBits) >> 4) & 3));
            cpu.SetFR(destination, resultBytes);
            return;
        }
        // An exponent separation larger than the working width cannot affect
        // the rounded 64-bit result and cannot produce cancellation.
        if (std::llabs(productExponent - addendExponent) <= 256) {
            const int64_t commonExponent = std::min(productExponent, addendExponent);
            exactProduct.magnitude = exactProduct.magnitude.ShiftLeft(
                static_cast<size_t>(productExponent - commonExponent));
            SignedWideInteger exactAddend;
            exactAddend.negative = addendNegative;
            exactAddend.magnitude = WideInteger::FromU64(addendValue.significand).ShiftLeft(
                static_cast<size_t>(addendExponent - commonExponent));
            exact = AddSignedWide(exactProduct, exactAddend);
            WriteRoundedIA64Value(resultBytes,
                                  exact,
                                  commonExponent,
                                  FusedArithmeticPrecisionBits(cpu, rawBits),
                                  static_cast<uint8_t>((FloatingStatusControls(cpu, rawBits) >> 4) & 3));
            cpu.SetFR(destination, resultBytes);
            return;
        }
        if (productExponent < addendExponent) {
            exact = exactProduct;
        } else {
            exact.negative = addendNegative;
            exact.magnitude = WideInteger::FromU64(addendValue.significand);
        }
    }

    WriteRoundedIA64Value(resultBytes,
                          exact,
                          addend == 0 || productExponent <= addendExponent
                              ? productExponent : addendExponent,
                          FusedArithmeticPrecisionBits(cpu, rawBits),
                          static_cast<uint8_t>((FloatingStatusControls(cpu, rawBits) >> 4) & 3));
    cpu.SetFR(destination, resultBytes);
}

static void ExecuteAddp4(CPUState& cpu,
                         uint8_t destination,
                         uint64_t firstOperand,
                         bool firstOperandNat,
                         uint64_t baseOperand,
                         bool baseOperandNat) {
    const uint64_t low32 = (firstOperand + baseOperand) & 0xFFFFFFFFULL;
    const uint64_t regionBits = ((baseOperand >> 30) & 0x3ULL) << 61;
    cpu.SetGR(destination, low32 | regionBits);
    cpu.SetGRNaT(destination, firstOperandNat || baseOperandNat);
}

static bool IsCompareInstruction(InstructionType type) {
    switch (type) {
        case InstructionType::CMP_EQ:
        case InstructionType::CMP_NE:
        case InstructionType::CMP_LT:
        case InstructionType::CMP_LE:
        case InstructionType::CMP_GT:
        case InstructionType::CMP_GE:
        case InstructionType::CMP_LTU:
        case InstructionType::CMP_LEU:
        case InstructionType::CMP_GTU:
        case InstructionType::CMP_GEU:
        case InstructionType::CMP4_EQ:
        case InstructionType::CMP4_NE:
        case InstructionType::CMP4_LT:
        case InstructionType::CMP4_LE:
        case InstructionType::CMP4_GT:
        case InstructionType::CMP4_GE:
        case InstructionType::CMP4_LTU:
        case InstructionType::CMP4_LEU:
        case InstructionType::CMP4_GTU:
        case InstructionType::CMP4_GEU:
            return true;
        default:
            return false;
    }
}

static const char* CompareCompleterSuffix(CompareCompleter completer) {
    switch (completer) {
        case CompareCompleter::UNC: return ".unc";
        case CompareCompleter::AND: return ".and";
        case CompareCompleter::OR: return ".or";
        case CompareCompleter::OR_ANDCM: return ".or.andcm";
        case CompareCompleter::NORMAL:
        default:
            return "";
    }
}

void InstructionEx::Execute(CPUState& cpu, IMemory& memory, bool ignorePredicate) const {
    // Check qualifying predicate
    const bool isCountedLoopBranch =
        type_ == InstructionType::BR_CLOOP ||
        type_ == InstructionType::BR_CTOP ||
        type_ == InstructionType::BR_CEXIT;
    if (!ignorePredicate && !isCountedLoopBranch && !CheckPredicate(cpu, predicate_)) {
        ApplyNullification(cpu);
        // Predicate is false, instruction is nullified
        return;
    }

    auto writeComparePredicates = [&](bool result) {
        switch (compareCompleter_) {
            case CompareCompleter::NORMAL:
            case CompareCompleter::UNC:
                cpu.SetPR(dst_, result);
                cpu.SetPR(src3_, !result);
                break;
            case CompareCompleter::AND:
                if (!result) {
                    cpu.SetPR(dst_, false);
                    cpu.SetPR(src3_, false);
                }
                break;
            case CompareCompleter::OR:
                if (result) {
                    cpu.SetPR(dst_, true);
                    cpu.SetPR(src3_, true);
                }
                break;
            case CompareCompleter::OR_ANDCM:
                if (result) {
                    cpu.SetPR(dst_, true);
                    cpu.SetPR(src3_, false);
                }
                break;
        }
    };
    
    switch (type_) {
        case InstructionType::NOP:
        case InstructionType::X_HINT:
            // Nothing to do
            break;
            
        // ===== MOVE OPERATIONS =====
        
        case InstructionType::MOV_GR:
            // mov rDst = rSrc1
            cpu.SetGR(dst_, cpu.GetGR(src1_));
            break;

        case InstructionType::MOV_FROM_BR:
            // mov rDst = bSrc1
            cpu.SetGR(dst_, cpu.GetBR(src1_));
            break;

        case InstructionType::MOV_TO_BR:
            // mov bDst = rSrc1
            cpu.SetBR(dst_, cpu.GetGR(src1_));
            break;

        case InstructionType::MOV_FROM_AR:
            // mov rDst = arSrc1.  ar.pfs is a separate application register;
            // it is not an alias for the current frame marker.
            cpu.SetGR(dst_, cpu.GetAR(src1_));
            break;

        case InstructionType::MOV_FROM_PSR_UM:
            if (dst_ == 0)
                throw IA64InstructionFault(IA64InstructionFaultKind::IllegalOperation);
            cpu.SetGR(dst_, cpu.GetPSR() & 0x3FULL);
            cpu.SetGRNaT(dst_, false);
            break;

        case InstructionType::MOV_TO_PSR_UM:
        case InstructionType::SUM:
        case InstructionType::RUM:
            {
                constexpr uint64_t userFields = 0x3EULL; // PSR{5:1}; bit 0 is reserved.
                constexpr uint64_t protectedUp = 1ULL << 2;
                constexpr uint64_t secureMonitor = 1ULL << 20;
                const uint64_t psr = cpu.GetPSR();
                uint64_t value = immediate_;
                if (type_ == InstructionType::MOV_TO_PSR_UM) {
                    if (cpu.GetGRNaT(src1_))
                        throw IA64InstructionFault(IA64InstructionFaultKind::RegisterNaTConsumption);
                    value = cpu.GetGR(src1_);
                }
                if ((value & ~userFields) != 0)
                    throw IA64InstructionFault(IA64InstructionFaultKind::ReservedRegisterField);
                uint64_t writable = userFields;
                if (psr & secureMonitor) writable &= ~protectedUp;
                uint64_t next = psr;
                if (type_ == InstructionType::MOV_TO_PSR_UM)
                    next = (psr & ~writable) | (value & writable);
                else if (type_ == InstructionType::SUM)
                    next = psr | (value & writable);
                else
                    next = psr & ~(value & writable);
                // Execution is synchronous. The new mask is visible to the
                // next instruction group without an additional srlz.
                cpu.SetPSR(next);
            }
            break;

        case InstructionType::MOV_FROM_PSR:
            // mov rDst = psr reads only PSR{36:35} and PSR{31:0}; all
            // other PSR bits, including the restart instruction field, read 0.
            cpu.SetGR(dst_, cpu.GetPSR() &
                       (0xFFFFFFFFULL | (0x3ULL << 35)));
            break;

        case InstructionType::MOV_TO_PSR:
            // mov psr.l = rSrc1.  IA-64 copies only GR[src1]{31:0}; the
            // upper PSR bits are unaffected by this form.
            cpu.SetPSR((cpu.GetPSR() & ~0xFFFFFFFFULL) |
                       (cpu.GetGR(src1_) & 0xFFFFFFFFULL));
            break;

        case InstructionType::MOV_FROM_CPUID:
            // mov rDst = cpuid[rSrc1].  CPUID is selected by GR[rSrc1]{7:0}
            // and is read-only to the guest.
            cpu.SetGR(dst_, cpu.GetCPUID(cpu.GetGR(src1_) & 0xFFULL));
            break;

        case InstructionType::MOV_TO_AR:
            // mov arDst = rSrc1 or mov.i arDst = imm8.
            // ar.pfs is written independently of the current frame marker.
            {
                const uint64_t value = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                if (dst_ == 18) {
                    // A BSPSTORE write repositions the RSE store/load pointers
                    // while preserving the dirty register partition, which in
                    // turn determines the architectural value of BSP.
                    cpu.WriteBSPSTORE(value);
                } else {
                    cpu.SetAR(dst_, value);
                }
            }
            break;

        case InstructionType::MOV_FROM_RR:
            // mov rDst = rr[rSrc1]; the region-register index is GR bits
            // 63:61, not the low byte used by other indirect register files.
            cpu.SetGR(dst_, cpu.GetRR((cpu.GetGR(src1_) >> 61) & 0x7ULL));
            break;

        case InstructionType::MOV_TO_RR:
            // mov rr[rDst] = rSrc1; the destination selector is likewise
            // taken from GR bits 63:61.
            cpu.SetRR((cpu.GetGR(dst_) >> 61) & 0x7ULL, cpu.GetGR(src1_));
            break;

        case InstructionType::MOV_FROM_CR:
            // mov rDst = cr[rSrc1]; cr3 is the indirect control-register
            // selector.  The control-register privilege checks are outside
            // this emulator's current architectural privilege model.
            cpu.SetGR(dst_, cpu.GetCR(src1_));
            break;

        case InstructionType::MOV_TO_CR:
            // mov cr[rDst] = rSrc1.
            cpu.SetCR(dst_, cpu.GetGR(src1_));
            break;

        case InstructionType::MOV_TO_PMC:
            // Performance monitor configuration/counter writes are not
            // modelled; the kernel only needs them to retire.
            break;

        case InstructionType::MOV_FROM_PMC:
            // Reads of unmodelled performance monitor registers return zero.
            cpu.SetGR(dst_, 0);
            break;

        case InstructionType::ITR_I:
        case InstructionType::ITR_D:
            {
                const uint64_t virtualAddress = cpu.GetCR(20);
                const uint64_t regionIndex = (virtualAddress >> 61) & 0x7ULL;
                const uint64_t regionValue = cpu.GetRR(regionIndex);
                const uint64_t selector = cpu.GetGR(dst_) & 0xFFULL;
                const uint64_t physicalAddress = cpu.GetGR(src1_);
                const uint64_t itir = cpu.GetCR(21);
                if (type_ == InstructionType::ITR_I) {
                    cpu.SetITR(selector, physicalAddress, virtualAddress,
                               itir, regionValue);
                } else {
                    cpu.SetDTR(selector, physicalAddress, virtualAddress,
                               itir, regionValue);
                }
            }
            break;

        case InstructionType::ITC_I:
        case InstructionType::ITC_D:
            {
                const uint64_t virtualAddress = cpu.GetCR(20);
                const uint64_t regionIndex = (virtualAddress >> 61) & 0x7ULL;
                const uint64_t regionValue = cpu.GetRR(regionIndex);
                const uint64_t tte = cpu.GetGR(src1_);
                const uint64_t itir = cpu.GetCR(21);
                if (type_ == InstructionType::ITC_I) {
                    cpu.InsertITLB(tte, virtualAddress, itir, regionValue);
                } else {
                    cpu.InsertDTLB(tte, virtualAddress, itir, regionValue);
                }
            }
            break;

        case InstructionType::THASH:
            cpu.SetGR(dst_, ComputeIA64ShortVhptAddress(cpu, cpu.GetGR(src1_)));
            break;

        case InstructionType::PTC_L:
            {
                const uint64_t virtualAddress = cpu.GetGR(src1_);
                const unsigned pageShift =
                    static_cast<unsigned>((cpu.GetGR(src2_) >> 2) & 0x3FULL);
                const uint64_t rid =
                    (cpu.GetRR((virtualAddress >> 61) & 0x7ULL) >> 8) & 0xFFFFFFULL;
                cpu.PurgeITLB(virtualAddress, pageShift, rid);
                cpu.PurgeDTLB(virtualAddress, pageShift, rid);
            }
            break;

        case InstructionType::GETF_SIG:
            {
                uint8_t fr[16] = {};
                uint64_t significand = 0;
                cpu.GetFR(src1_, fr);
                for (int i = 0; i < 8; ++i) {
                    significand |= static_cast<uint64_t>(fr[i]) << (i * 8);
                }
                cpu.SetGR(dst_, significand);
            }
            break;

        case InstructionType::GETF_EXP:
            {
                // IA-64 GETF.EXP exposes the architectural FR sign and
                // exponent fields directly.  Keep the result in the GR's
                // low 18 bits and transfer the deferred-exception token
                // independently through the GR NaT bit.
                uint8_t fr[16] = {};
                cpu.GetFR(src1_, fr);
                const uint64_t signAndExponent = ReadLittleEndian64(fr + 8);
                const uint64_t exponent = signAndExponent & 0x1FFFFULL;
                const uint64_t sign = (signAndExponent >> 17) & 1ULL;
                cpu.SetGR(dst_, exponent | (sign << 17));
                cpu.SetGRNaT(dst_, IsNatVal(fr));
            }
            break;

        case InstructionType::SETF_SIG:
            {
                uint8_t fr[16] = {};
                if (cpu.GetGRNaT(src1_)) {
                    WriteNatVal(fr);
                } else {
                    WriteLittleEndian64(fr, cpu.GetGR(src1_));
                    WriteLittleEndian64(fr + 8, 0x1003EULL);
                }
                cpu.SetFR(dst_, fr);
            }
            break;

        case InstructionType::FCVT_FXU:
            {
                const uint8_t conversionOpcode =
                    static_cast<uint8_t>((rawBits_ >> 27) & 0x3F);
                if (type_ == InstructionType::FCVT_FXU &&
                    conversionOpcode == 0x1B) {
                    ExecuteUnsignedFixedTruncate(cpu, dst_, src1_);
                    break;
                }

                uint8_t fr[16] = {};
                cpu.GetFR(src1_, fr);
                cpu.SetFR(dst_, fr);
            }
            break;

        case InstructionType::FCVT_FX:
            ExecuteSignedFixedTruncate(cpu, dst_, src1_);
            break;

        case InstructionType::FMA:
        case InstructionType::FMS:
        case InstructionType::FNMA:
            ExecuteFusedArithmetic(cpu, type_, rawBits_, dst_, src1_, src2_, src3_);
            break;

        case InstructionType::FRCPA:
        case InstructionType::FRSQRTA:
            ExecuteReciprocalApproximation(cpu, type_, rawBits_, dst_, src1_, src2_, predicate2_);
            break;

        case InstructionType::XMA:
        case InstructionType::XMA_H:
        case InstructionType::XMA_HU:
            {
                uint8_t fr2[16] = {};
                uint8_t fr3[16] = {};
                uint8_t fr4[16] = {};
                uint8_t resultFR[16] = {};
                cpu.GetFR(src3_, fr2); // xma operand f2 is the addend.
                cpu.GetFR(src1_, fr3);
                cpu.GetFR(src2_, fr4);

                if (IsNatVal(fr2) || IsNatVal(fr3) || IsNatVal(fr4)) {
                    WriteNatVal(resultFR);
                    cpu.SetFR(dst_, resultFR);
                    break;
                }

                const uint64_t addend = ReadLittleEndian64(fr2);
                const uint64_t left = ReadLittleEndian64(fr3);
                const uint64_t right = ReadLittleEndian64(fr4);
                const bool high = type_ != InstructionType::XMA;
                const bool unsignedHigh = type_ == InstructionType::XMA_HU;
                UInt128Parts product = unsignedHigh
                    ? MultiplyUnsigned64(left, right)
                    : MultiplySigned64(left, right);
                product = AddUInt128(product, addend);
                WriteLittleEndian64(resultFR, high ? product.hi : product.lo);
                WriteLittleEndian64(resultFR + 8, 0x1003EULL);
                cpu.SetFR(dst_, resultFR);
            }
            break;

        case InstructionType::MOV_FROM_PR:
            {
                uint64_t value = 1;
                for (uint8_t i = 1; i < 64; ++i) {
                    if (cpu.GetPRUnrotated(i)) {
                        value |= (1ULL << i);
                    }
                }
                cpu.SetGR(dst_, value);
            }
            break;

        case InstructionType::MOV_FROM_IP:
            cpu.SetGR(dst_, architecturalInstructionPointer(cpu));
            break;

        case InstructionType::MOV_TO_PR:
            {
                const uint64_t value = cpu.GetGR(src1_);
                const uint64_t mask = hasImmediate_ ? immediate_ : ~0ULL;
                for (uint8_t i = 1; i < 64; ++i) {
                    if ((mask >> i) & 0x1ULL) {
                        cpu.SetPRUnrotated(i, ((value >> i) & 0x1ULL) != 0);
                    }
                }
            }
            break;

        case InstructionType::MOV_TO_PR_ROT:
            {
                const uint64_t value = immediate_;
                for (uint8_t i = 16; i < 64; ++i) {
                    cpu.SetPRUnrotated(i, ((value >> i) & 0x1ULL) != 0);
                }
            }
            break;

        case InstructionType::MOV_IMM:
            // mov rDst = immediate
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_);
            }
            break;
            
        case InstructionType::MOVL:
            // movl rDst = immediate64
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_);
            }
            break;
            
        // ===== ARITHMETIC OPERATIONS =====
            
        case InstructionType::ADD:
            // add rDst = rSrc1, rSrc2
            cpu.SetGR(dst_, cpu.GetGR(src1_) + cpu.GetGR(src2_));
            break;

        case InstructionType::ADD_P1:
            // IA-64 three-input addition: add rDst = rSrc1, rSrc2, 1.
            cpu.SetGR(dst_, cpu.GetGR(src1_) + cpu.GetGR(src2_) + 1);
            break;
            
        case InstructionType::ADD_IMM:
            // add rDst = rSrc1, imm14
            if (hasImmediate_) {
                cpu.SetGR(dst_, cpu.GetGR(src1_) + immediate_);
            }
            break;

        case InstructionType::ADDL:
            // addl rDst = imm22, rSrc1
            if (hasImmediate_) {
                cpu.SetGR(dst_, cpu.GetGR(src1_) + immediate_);
            }
            break;
            
        case InstructionType::SUB:
            // sub rDst = rSrc1, rSrc2
            cpu.SetGR(dst_, cpu.GetGR(src1_) - cpu.GetGR(src2_));
            break;

        case InstructionType::SUB_M1:
            // IA-64 three-input subtraction: sub rDst = rSrc1, rSrc2, 1.
            cpu.SetGR(dst_, cpu.GetGR(src1_) - cpu.GetGR(src2_) - 1);
            break;
            
        case InstructionType::SUB_IMM:
            // IA-64 A3: sub rDst = imm8, rSrc2
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_ - cpu.GetGR(src2_));
            }
            break;
            
        case InstructionType::ADDP4:
            // Register form: addp4 rDst = rSrc1, rSrc2.
            // Immediate form: addp4 rDst = imm14, rSrc1.
            if (hasImmediate_) {
                ExecuteAddp4(cpu, dst_, immediate_, false,
                             cpu.GetGR(src1_), cpu.GetGRNaT(src1_));
            } else {
                ExecuteAddp4(cpu, dst_, cpu.GetGR(src1_), cpu.GetGRNaT(src1_),
                             cpu.GetGR(src2_), cpu.GetGRNaT(src2_));
            }
            break;
            
        // ===== BITWISE OPERATIONS =====
            
        case InstructionType::AND:
            // and rDst = rSrc1, rSrc2
            cpu.SetGR(dst_, cpu.GetGR(src1_) & cpu.GetGR(src2_));
            break;
            
        case InstructionType::AND_IMM:
            // A3: and rDst = imm, rSrc2
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_ & cpu.GetGR(src2_));
            }
            break;
            
        case InstructionType::OR:
            // or rDst = rSrc1, rSrc2
            cpu.SetGR(dst_, cpu.GetGR(src1_) | cpu.GetGR(src2_));
            break;
            
        case InstructionType::OR_IMM:
            // A3: or rDst = imm, rSrc2
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_ | cpu.GetGR(src2_));
            }
            break;
            
        case InstructionType::XOR:
            // xor rDst = rSrc1, rSrc2
            cpu.SetGR(dst_, cpu.GetGR(src1_) ^ cpu.GetGR(src2_));
            break;
            
        case InstructionType::XOR_IMM:
            // A3: xor rDst = imm, rSrc2
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_ ^ cpu.GetGR(src2_));
            }
            break;
            
        case InstructionType::ANDCM:
            // andcm rDst = rSrc1, rSrc2 (AND complement)
            cpu.SetGR(dst_, cpu.GetGR(src1_) & ~cpu.GetGR(src2_));
            break;
            
        case InstructionType::ANDCM_IMM:
            // A3: andcm rDst = imm, rSrc2
            if (hasImmediate_) {
                cpu.SetGR(dst_, immediate_ & ~cpu.GetGR(src2_));
            }
            break;
            
        // ===== SHIFT OPERATIONS =====
            
        case InstructionType::SHL:
            // shl rDst = rSrc1, rSrc2
            {
                // The variable count is an unsigned GR value. Counts above
                // 63 produce zero; they do not wrap modulo the register width.
                // Snapshot both values and NaT bits before writing the target,
                // since the destination may alias either source.
                const uint64_t source = cpu.GetGR(src1_);
                const bool sourceNaT = cpu.GetGRNaT(src1_);
                const uint64_t count = hasImmediate_
                    ? immediate_
                    : cpu.GetGR(src2_);
                const bool countNaT =
                    !hasImmediate_ && cpu.GetGRNaT(src2_);
                const uint64_t result = count > 63 ? 0 : source << count;
                cpu.SetGR(dst_, result);
                cpu.SetGRNaT(dst_, sourceNaT || countNaT);
            }
            break;
            
        case InstructionType::SHR:
            // Register counts above 63 produce zero, including a count of 64.
            {
                const uint64_t source = cpu.GetGR(src1_);
                const uint64_t count = hasImmediate_ ? immediate_ : cpu.GetGR(src2_);
                const bool nat = cpu.GetGRNaT(src1_) ||
                    (!hasImmediate_ && cpu.GetGRNaT(src2_));
                cpu.SetGR(dst_, count > 63 ? 0 : source >> count);
                cpu.SetGRNaT(dst_, nat);
            }
            break;
            
        case InstructionType::SHRA:
            // shra rDst = rSrc1, rSrc2 (arithmetic right shift)
            {
                const int64_t val = static_cast<int64_t>(cpu.GetGR(src1_));
                const uint64_t count = hasImmediate_ ? immediate_ : cpu.GetGR(src2_);
                const bool nat = cpu.GetGRNaT(src1_) ||
                    (!hasImmediate_ && cpu.GetGRNaT(src2_));
                const int shift = count > 63 ? 63 : static_cast<int>(count);
                cpu.SetGR(dst_, static_cast<uint64_t>(val >> shift));
                cpu.SetGRNaT(dst_, nat);
            }
            break;

        case InstructionType::POPCNT:
            // popcnt rDst = rSrc1: count all one bits in the 64-bit source.
            cpu.SetGR(dst_, static_cast<uint64_t>(std::popcount(cpu.GetGR(src1_))));
            break;

        case InstructionType::MUX2:
            {
                // Each two-bit selector names a 16-bit source element.
                const uint64_t source = cpu.GetGR(src1_);
                const bool nat = cpu.GetGRNaT(src1_);
                uint64_t result = 0;
                for (unsigned lane = 0; lane < 4; ++lane) {
                    const unsigned index = (immediate_ >> (2 * lane)) & 3;
                    result |= ((source >> (16 * index)) & 0xffffULL) << (16 * lane);
                }
                cpu.SetGR(dst_, result);
                cpu.SetGRNaT(dst_, nat);
            }
            break;

        case InstructionType::MUX1:
            {
                // mux1 rDst = rSrc1, mux: permute the eight source bytes.  The
                // selector is encoded in bits 20:23: 0=@brcst, 8=@mix, 9=@shuf,
                // 10=@alt, 11=@rev.  Byte 0 is the least-significant byte.
                const uint64_t source = cpu.GetGR(src1_);
                uint8_t bytes[8];
                for (int i = 0; i < 8; ++i) {
                    bytes[i] = static_cast<uint8_t>((source >> (8 * i)) & 0xFF);
                }
                static const uint8_t kRev[8]  = {7, 6, 5, 4, 3, 2, 1, 0};
                static const uint8_t kMix[8]  = {0, 4, 2, 6, 1, 5, 3, 7};
                static const uint8_t kShuf[8] = {0, 4, 1, 5, 2, 6, 3, 7};
                static const uint8_t kAlt[8]  = {0, 2, 4, 6, 1, 3, 5, 7};
                const uint8_t* table = nullptr;
                switch (static_cast<uint8_t>(immediate_ & 0xF)) {
                    case 0x8: table = kMix; break;
                    case 0x9: table = kShuf; break;
                    case 0xA: table = kAlt; break;
                    case 0xB: table = kRev; break;
                    default: break;  // @brcst (and reserved): broadcast byte 0
                }
                uint64_t result = 0;
                if (table == nullptr) {
                    const uint8_t broadcast = bytes[0];
                    for (int i = 0; i < 8; ++i) {
                        result |= static_cast<uint64_t>(broadcast) << (8 * i);
                    }
                } else {
                    for (int i = 0; i < 8; ++i) {
                        result |= static_cast<uint64_t>(bytes[table[i]]) << (8 * i);
                    }
                }
                cpu.SetGR(dst_, result);
                cpu.SetGRNaT(dst_, cpu.GetGRNaT(src1_));
            }
            break;

        case InstructionType::CZX1_R:
            {
                const uint64_t source = cpu.GetGR(src1_);
                uint64_t index = 8;
                for (uint64_t byteIndex = 0; byteIndex < 8; ++byteIndex) {
                    if (((source >> (byteIndex * 8)) & 0xFF) == 0) {
                        index = byteIndex;
                        break;
                    }
                }
                cpu.SetGR(dst_, index);
                cpu.SetGRNaT(dst_, cpu.GetGRNaT(src1_));
            }
            break;

        case InstructionType::SHRP:
            // shrp rDst = rSrc1, rSrc2, count: low 64 bits of (rSrc1:rSrc2) >> count.
            if (hasImmediate_) {
                const uint8_t count = static_cast<uint8_t>(immediate_ & 0x3F);
                const uint64_t low = cpu.GetGR(src2_);
                const uint64_t high = cpu.GetGR(src1_);
                const uint64_t value = count == 0
                    ? low
                    : ((low >> count) | (high << (64 - count)));
                cpu.SetGR(dst_, value);
                cpu.SetGRNaT(dst_, cpu.GetGRNaT(src1_) || cpu.GetGRNaT(src2_));
            }
            break;
            
        case InstructionType::SHLADD:
            // shladd rDst = rSrc1, count, rSrc2
            if (hasImmediate_) {
                uint64_t shifted = cpu.GetGR(src1_) << (immediate_ & 0x3F);
                cpu.SetGR(dst_, shifted + cpu.GetGR(src2_));
            }
            break;
            
        // ===== EXTRACT/DEPOSIT OPERATIONS =====
            
        case InstructionType::EXTR:
            // extr rDst = rSrc1, pos, len
            if (hasImmediate_) {
                uint8_t pos = static_cast<uint8_t>(immediate_ & 0x3F);
                uint8_t len = static_cast<uint8_t>(((immediate_ >> 6) & 0x3F) + 1);
                uint64_t mask = (len >= 64) ? ~0ULL : ((1ULL << len) - 1);
                uint64_t extracted = (cpu.GetGR(src1_) >> pos) & mask;
                cpu.SetGR(dst_, extracted);
            }
            break;
            
        case InstructionType::DEP:
            // dep rDst = rSrc1, rSrc2, pos, len
            if (hasImmediate_) {
                uint8_t pos = static_cast<uint8_t>(immediate_ & 0x3F);
                uint8_t len = static_cast<uint8_t>(((immediate_ >> 6) & 0x3F) + 1);
                uint64_t fieldMask = (len >= 64) ? ~0ULL : ((1ULL << len) - 1);
                uint64_t mask = fieldMask << pos;
                bool immediateSource = ((immediate_ >> 12) & 0x1) != 0;
                // DEP always merges its inserted field into the encoded base
                // register.  Register r0 is a valid base (and reads as zero);
                // do not use it as a sentinel for the old destination value.
                uint64_t dest_val = cpu.GetGR(src2_);
                uint64_t src_val = immediateSource
                    ? ((((immediate_ >> 13) & 0x1) != 0) ? ~0ULL : 0ULL)
                    : cpu.GetGR(src1_);
                uint64_t new_val = (dest_val & ~mask) | ((src_val << pos) & mask);
                cpu.SetGR(dst_, new_val);
            }
            break;

        case InstructionType::DEP_Z:
            // dep.z rDst = rSrc1, pos, len  (zero base)
            if (hasImmediate_) {
                uint8_t pos = static_cast<uint8_t>(immediate_ & 0x3F);
                uint8_t len = static_cast<uint8_t>(((immediate_ >> 6) & 0x3F) + 1);
                uint64_t fieldMask = (len >= 64) ? ~0ULL : ((1ULL << len) - 1);
                uint64_t mask = fieldMask << pos;
                cpu.SetGR(dst_, (cpu.GetGR(src1_) << pos) & mask);
            }
            break;
            
        case InstructionType::ZXT1:
            cpu.SetGR(dst_, cpu.GetGR(src1_) & 0xFF);
            break;
            
        case InstructionType::ZXT2:
            cpu.SetGR(dst_, cpu.GetGR(src1_) & 0xFFFF);
            break;
            
        case InstructionType::ZXT4:
            cpu.SetGR(dst_, cpu.GetGR(src1_) & 0xFFFFFFFF);
            break;
            
        case InstructionType::SXT1:
            cpu.SetGR(dst_, static_cast<uint64_t>(SignExtend(cpu.GetGR(src1_) & 0xFF, 8)));
            break;
            
        case InstructionType::SXT2:
            cpu.SetGR(dst_, static_cast<uint64_t>(SignExtend(cpu.GetGR(src1_) & 0xFFFF, 16)));
            break;
            
        case InstructionType::SXT4:
            cpu.SetGR(dst_, static_cast<uint64_t>(SignExtend(cpu.GetGR(src1_) & 0xFFFFFFFF, 32)));
            break;

        // ===== TEST OPERATIONS =====

        case InstructionType::TBIT_Z:
        case InstructionType::TBIT_NZ:
            if (hasImmediate_) {
                const uint8_t bit = static_cast<uint8_t>((cpu.GetGR(src1_) >> (immediate_ & 0x3F)) & 0x1);
                const bool condition = (type_ == InstructionType::TBIT_Z) ? (bit == 0) : (bit != 0);
                if (compareCompleter_ == CompareCompleter::OR_ANDCM) {
                    writeComparePredicates(condition);
                } else {
                    cpu.SetPR(dst_, condition);
                    cpu.SetPR(src3_, !condition);
                }
            }
            break;

        case InstructionType::TNAT_Z:
        case InstructionType::TNAT_NZ:
            {
                const bool nat = cpu.GetGRNaT(src1_);
                const bool condition = (type_ == InstructionType::TNAT_Z) ? !nat : nat;
                if (compareCompleter_ == CompareCompleter::NORMAL ||
                    compareCompleter_ == CompareCompleter::UNC) {
                    cpu.SetPR(dst_, condition);
                    cpu.SetPR(src3_, !condition);
                } else {
                    writeComparePredicates(condition);
                }
            }
            break;
            
        // ===== COMPARE OPERATIONS (64-bit) =====
            
        case InstructionType::CMP_EQ:
            {
                uint64_t lhs = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                uint64_t rhs = cpu.GetGR(src2_);
                writeComparePredicates(lhs == rhs);
            }
            break;
            
        case InstructionType::CMP_NE:
            {
                uint64_t lhs = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                uint64_t rhs = cpu.GetGR(src2_);
                writeComparePredicates(lhs != rhs);
            }
            break;
            
        case InstructionType::CMP_LT:
            {
                int64_t lhs = hasImmediate_ ? static_cast<int64_t>(immediate_) : static_cast<int64_t>(cpu.GetGR(src1_));
                int64_t rhs = static_cast<int64_t>(cpu.GetGR(src2_));
                writeComparePredicates(lhs < rhs);
            }
            break;
            
        case InstructionType::CMP_LE:
            {
                int64_t lhs = hasImmediate_ ? static_cast<int64_t>(immediate_) : static_cast<int64_t>(cpu.GetGR(src1_));
                int64_t rhs = static_cast<int64_t>(cpu.GetGR(src2_));
                writeComparePredicates(lhs <= rhs);
            }
            break;
            
        case InstructionType::CMP_GT:
            {
                int64_t lhs = hasImmediate_ ? static_cast<int64_t>(immediate_) : static_cast<int64_t>(cpu.GetGR(src1_));
                int64_t rhs = static_cast<int64_t>(cpu.GetGR(src2_));
                writeComparePredicates(lhs > rhs);
            }
            break;
            
        case InstructionType::CMP_GE:
            {
                int64_t lhs = hasImmediate_ ? static_cast<int64_t>(immediate_) : static_cast<int64_t>(cpu.GetGR(src1_));
                int64_t rhs = static_cast<int64_t>(cpu.GetGR(src2_));
                writeComparePredicates(lhs >= rhs);
            }
            break;
            
        case InstructionType::CMP_LTU:
            {
                uint64_t lhs = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                uint64_t rhs = cpu.GetGR(src2_);
                writeComparePredicates(lhs < rhs);
            }
            break;
            
        case InstructionType::CMP_LEU:
            {
                uint64_t lhs = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                uint64_t rhs = cpu.GetGR(src2_);
                writeComparePredicates(lhs <= rhs);
            }
            break;
            
        case InstructionType::CMP_GTU:
            {
                uint64_t lhs = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                uint64_t rhs = cpu.GetGR(src2_);
                writeComparePredicates(lhs > rhs);
            }
            break;
            
        case InstructionType::CMP_GEU:
            {
                uint64_t lhs = hasImmediate_ ? immediate_ : cpu.GetGR(src1_);
                uint64_t rhs = cpu.GetGR(src2_);
                writeComparePredicates(lhs >= rhs);
            }
            break;
            
        // ===== COMPARE OPERATIONS (32-bit) =====
            
        case InstructionType::CMP4_EQ:
            {
                uint32_t val1 = static_cast<uint32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                uint32_t val2 = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 == val2);
            }
            break;
            
        case InstructionType::CMP4_NE:
            {
                uint32_t val1 = static_cast<uint32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                uint32_t val2 = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 != val2);
            }
            break;
            
        case InstructionType::CMP4_LT:
            {
                int32_t val1 = static_cast<int32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                int32_t val2 = static_cast<int32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 < val2);
            }
            break;
            
        case InstructionType::CMP4_LE:
            {
                int32_t val1 = static_cast<int32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                int32_t val2 = static_cast<int32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 <= val2);
            }
            break;
            
        case InstructionType::CMP4_GT:
            {
                int32_t val1 = static_cast<int32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                int32_t val2 = static_cast<int32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 > val2);
            }
            break;
            
        case InstructionType::CMP4_GE:
            {
                int32_t val1 = static_cast<int32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                int32_t val2 = static_cast<int32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 >= val2);
            }
            break;
            
        case InstructionType::CMP4_LTU:
            {
                uint32_t val1 = static_cast<uint32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                uint32_t val2 = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 < val2);
            }
            break;
            
        case InstructionType::CMP4_LEU:
            {
                uint32_t val1 = static_cast<uint32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                uint32_t val2 = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 <= val2);
            }
            break;
            
        case InstructionType::CMP4_GTU:
            {
                uint32_t val1 = static_cast<uint32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                uint32_t val2 = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 > val2);
            }
            break;
            
        case InstructionType::CMP4_GEU:
            {
                uint32_t val1 = static_cast<uint32_t>(hasImmediate_ ? immediate_ : cpu.GetGR(src1_));
                uint32_t val2 = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeComparePredicates(val1 >= val2);
            }
            break;
            
        // ===== MEMORY OPERATIONS =====
            
        case InstructionType::LD1:
        case InstructionType::LD1_S:
            {
                const uint64_t baseAddress = cpu.GetGR(src1_);
                uint8_t value = 0;
                readIa64Data(cpu, memory, baseAddress, &value, sizeof(value));
                cpu.SetGR(dst_, static_cast<uint64_t>(value));
                if (hasImmediate_) {
                    cpu.SetGR(src1_, baseAddress + static_cast<int64_t>(immediate_));
                } else if (src2_ != 0) {
                    cpu.SetGR(src1_, baseAddress + cpu.GetGR(src2_));
                }
            }
            break;
            
        case InstructionType::LD2:
        case InstructionType::LD2_S:
            {
                const uint64_t baseAddress = cpu.GetGR(src1_);
                uint16_t value = 0;
                readIa64Data(cpu, memory, baseAddress,
                             reinterpret_cast<uint8_t*>(&value), sizeof(value));
                cpu.SetGR(dst_, static_cast<uint64_t>(value));
                if (hasImmediate_) {
                    cpu.SetGR(src1_, baseAddress + static_cast<int64_t>(immediate_));
                } else if (src2_ != 0) {
                    cpu.SetGR(src1_, baseAddress + cpu.GetGR(src2_));
                }
            }
            break;
            
        case InstructionType::LD4:
        case InstructionType::LD4_S:
            {
                const uint64_t baseAddress = cpu.GetGR(src1_);
                uint32_t value = 0;
                readIa64Data(cpu, memory, baseAddress,
                             reinterpret_cast<uint8_t*>(&value), sizeof(value));
                cpu.SetGR(dst_, static_cast<uint64_t>(value));
                if (hasImmediate_) {
                    cpu.SetGR(src1_, baseAddress + static_cast<int64_t>(immediate_));
                } else if (src2_ != 0) {
                    cpu.SetGR(src1_, baseAddress + cpu.GetGR(src2_));
                }
            }
            break;
            
        case InstructionType::LD8:
        case InstructionType::LD8_S:
            {
                const uint64_t baseAddress = cpu.GetGR(src1_);
                uint64_t value = 0;
                readIa64Data(cpu, memory, baseAddress,
                             reinterpret_cast<uint8_t*>(&value), sizeof(value));
                cpu.SetGR(dst_, value);
                if (hasImmediate_) {
                    cpu.SetGR(src1_, baseAddress + static_cast<int64_t>(immediate_));
                } else if (src2_ != 0) {
                    cpu.SetGR(src1_, baseAddress + cpu.GetGR(src2_));
                }
            }
            break;

        case InstructionType::LFETCH:
            // lfetch has no destination register and a non-faulting form is
            // deliberately not a guest-memory read.  It is a cache hint, so
            // an address outside the flat replay's RAM must not stop Linux.
            if (lfetchFault_) {
                const uint64_t address = cpu.GetGR(src1_);
                uint8_t ignored = 0;
                readIa64Data(cpu, memory, address, &ignored, sizeof(ignored));
            }
            if (registerUpdate_) {
                const uint64_t baseAddress = cpu.GetGR(src1_);
                const uint64_t increment = hasImmediate_
                    ? immediate_
                    : cpu.GetGR(src2_);
                cpu.SetGR(src1_, baseAddress + increment);
            }
            break;

        case InstructionType::CMPXCHG4_ACQ:
        case InstructionType::CMPXCHG4_REL:
            {
                const uint64_t address = cpu.GetGR(src1_);
                checkIa64Alignment(cpu, address, 4, false, true);

                uint32_t oldValue = 0;
                readIa64Data(cpu, memory, address,
                             reinterpret_cast<uint8_t*>(&oldValue), sizeof(oldValue));
                if (oldValue == static_cast<uint32_t>(cpu.GetAR(32))) {
                    const uint32_t newValue = static_cast<uint32_t>(cpu.GetGR(src2_));
                    writeIa64Data(cpu, memory, address,
                                  reinterpret_cast<const uint8_t*>(&newValue), sizeof(newValue));
                }
                cpu.SetGR(dst_, static_cast<uint64_t>(oldValue));
                cpu.SetGRNaT(dst_, false);
            }
            break;

        case InstructionType::CMPXCHG8_ACQ:
        case InstructionType::CMPXCHG8_REL:
            {
                const uint64_t address = cpu.GetGR(src1_);
                checkIa64Alignment(cpu, address, 8, false, true);

                uint64_t oldValue = 0;
                readIa64Data(cpu, memory, address,
                             reinterpret_cast<uint8_t*>(&oldValue), sizeof(oldValue));
                if (oldValue == cpu.GetAR(32)) {
                    const uint64_t newValue = cpu.GetGR(src2_);
                    writeIa64Data(cpu, memory, address,
                                  reinterpret_cast<const uint8_t*>(&newValue), sizeof(newValue));
                }
                cpu.SetGR(dst_, oldValue);
                cpu.SetGRNaT(dst_, false);
            }
            break;

        case InstructionType::XCHG4:
            {
                // xchg4: r1 = [r3]; [r3] = r2, unconditionally.
                const uint64_t address = cpu.GetGR(src1_);
                checkIa64Alignment(cpu, address, 4, false, true);

                uint32_t oldValue = 0;
                readIa64Data(cpu, memory, address,
                             reinterpret_cast<uint8_t*>(&oldValue), sizeof(oldValue));
                const uint32_t newValue = static_cast<uint32_t>(cpu.GetGR(src2_));
                writeIa64Data(cpu, memory, address,
                              reinterpret_cast<const uint8_t*>(&newValue), sizeof(newValue));
                cpu.SetGR(dst_, static_cast<uint64_t>(oldValue));
                cpu.SetGRNaT(dst_, false);
            }
            break;

        case InstructionType::XCHG8:
            {
                // xchg8: atomically return the old 64-bit memory value in r1
                // and replace it with r2 at the address held in r3.
                const uint64_t address = cpu.GetGR(src1_);
                checkIa64Alignment(cpu, address, 8, false, true);

                uint64_t oldValue = 0;
                readIa64Data(cpu, memory, address,
                             reinterpret_cast<uint8_t*>(&oldValue), sizeof(oldValue));
                const uint64_t newValue = cpu.GetGR(src2_);
                writeIa64Data(cpu, memory, address,
                              reinterpret_cast<const uint8_t*>(&newValue), sizeof(newValue));
                cpu.SetGR(dst_, oldValue);
                cpu.SetGRNaT(dst_, false);
            }
            break;

        case InstructionType::FETCHADD4_ACQ:
        case InstructionType::FETCHADD4_REL:
            {
                const uint64_t address = cpu.GetGR(src1_);
                checkIa64Alignment(cpu, address, 4, false, true);

                uint32_t oldValue = 0;
                readIa64Data(cpu, memory, address,
                             reinterpret_cast<uint8_t*>(&oldValue), sizeof(oldValue));
                const uint32_t newValue =
                    oldValue + static_cast<uint32_t>(immediate_);
                writeIa64Data(cpu, memory, address,
                              reinterpret_cast<const uint8_t*>(&newValue), sizeof(newValue));
                cpu.SetGR(dst_, static_cast<uint64_t>(oldValue));
                cpu.SetGRNaT(dst_, false);
            }
            break;

        case InstructionType::FETCHADD8_ACQ:
        case InstructionType::FETCHADD8_REL:
            {
                const uint64_t address = cpu.GetGR(src1_);
                checkIa64Alignment(cpu, address, 8, false, true);

                uint64_t oldValue = 0;
                readIa64Data(cpu, memory, address,
                             reinterpret_cast<uint8_t*>(&oldValue), sizeof(oldValue));
                const uint64_t newValue = oldValue + immediate_;
                writeIa64Data(cpu, memory, address,
                              reinterpret_cast<const uint8_t*>(&newValue), sizeof(newValue));
                cpu.SetGR(dst_, oldValue);
                cpu.SetGRNaT(dst_, false);
            }
            break;
            
        case InstructionType::ST1:
            {
                const uint64_t baseAddress = cpu.GetGR(dst_);
                uint8_t value = static_cast<uint8_t>(cpu.GetGR(src1_));
                writeIa64Data(cpu, memory, baseAddress, &value, sizeof(value));
                if (hasImmediate_) {
                    cpu.SetGR(dst_, baseAddress + static_cast<int64_t>(immediate_));
                }
            }
            break;
            
        case InstructionType::ST2:
            {
                const uint64_t baseAddress = cpu.GetGR(dst_);
                uint16_t value = static_cast<uint16_t>(cpu.GetGR(src1_));
                writeIa64Data(cpu, memory, baseAddress,
                              reinterpret_cast<const uint8_t*>(&value), sizeof(value));
                if (hasImmediate_) {
                    cpu.SetGR(dst_, baseAddress + static_cast<int64_t>(immediate_));
                }
            }
            break;
            
        case InstructionType::ST4:
            {
                const uint64_t baseAddress = cpu.GetGR(dst_);
                uint32_t value = static_cast<uint32_t>(cpu.GetGR(src1_));
                writeIa64Data(cpu, memory, baseAddress,
                              reinterpret_cast<const uint8_t*>(&value), sizeof(value));
                if (hasImmediate_) {
                    cpu.SetGR(dst_, baseAddress + static_cast<int64_t>(immediate_));
                }
            }
            break;
            
        case InstructionType::ST8:
            {
                const uint64_t baseAddress = cpu.GetGR(dst_);
                uint64_t value = cpu.GetGR(src1_);
                // st8.rel is a release store. The emulator's instruction
                // boundary model is synchronous and single-threaded, so the
                // prior guest stores have completed before this device write
                // is dispatched; no host-memory fence is needed here.
                writeIa64Data(cpu, memory, baseAddress,
                              reinterpret_cast<const uint8_t*>(&value), sizeof(value));
                if (hasImmediate_) {
                    cpu.SetGR(dst_, baseAddress + static_cast<int64_t>(immediate_));
                }
            }
            break;

        case InstructionType::LDF_FILL:
            {
                const uint64_t baseAddress = cpu.GetGR(src1_);
                uint8_t floatingRegister[16] = {};
                readIa64Data(cpu, memory, baseAddress,
                             floatingRegister, sizeof(floatingRegister));
                cpu.SetFR(dst_, floatingRegister);
                if (hasImmediate_) {
                    cpu.SetGR(src1_, baseAddress + static_cast<int64_t>(immediate_));
                } else if (src2_ != 0) {
                    // M8 register post-increment: f1 = [r3], r2.
                    cpu.SetGR(src1_, baseAddress + cpu.GetGR(src2_));
                }
            }
            break;

        case InstructionType::STF8:
            {
                const uint64_t baseAddress = cpu.GetGR(dst_);
                uint8_t floatingRegister[16] = {};
                cpu.GetFR(src1_, floatingRegister);
                if (IsNatVal(floatingRegister)) {
                    throw std::runtime_error("IA-64 Register NaT Consumption fault on stf8");
                }

                // stf8 is the IA-64 integer-format floating store: it writes
                // the register's 64-bit significand, without FP conversion.
                writeIa64Data(cpu, memory, baseAddress, floatingRegister, 8);
                if (hasImmediate_) {
                    cpu.SetGR(dst_, baseAddress + static_cast<int64_t>(immediate_));
                }
            }
            break;

        case InstructionType::STF_SPILL:
            {
                const uint64_t baseAddress = cpu.GetGR(dst_);
                uint8_t floatingRegister[16] = {};
                cpu.GetFR(src1_, floatingRegister);

                // stf.spill is a register-format transfer. Copy the complete
                // architectural FR image verbatim: this preserves NaTVal and
                // every format bit without IEEE conversion. Commit the
                // post-increment only after the memory operation succeeds.
                writeIa64Data(cpu, memory, baseAddress,
                              floatingRegister, sizeof(floatingRegister));
                if (hasImmediate_) {
                    cpu.SetGR(dst_, baseAddress + static_cast<int64_t>(immediate_));
                }
            }
            break;

        case InstructionType::CHK_A_NC:
        case InstructionType::CHK_A_CLR:
            // The ISA plugin handles the recovery branch for the zero-entry ALAT.
            break;

        case InstructionType::FLUSHRS:
            {
                const uint64_t bspstore = cpu.GetBSPSTORE();
                const uint64_t bsp = cpu.GetBSP();
                if (bsp < bspstore) {
                    throw std::runtime_error("IA-64 flushrs encountered an incomplete RSE frame");
                }
                const uint64_t dirtyRegisterCount =
                    rseBackingRegisterCount(bspstore, bsp);
                if (dirtyRegisterCount > NUM_STACKED_GENERAL_REGISTERS) {
                    throw std::runtime_error("IA-64 flushrs dirty partition exceeds the physical register stack");
                }

                uint64_t address = bspstore;
                uint64_t rnat = cpu.GetRNAT();
                size_t registerIndex = 0;
                const size_t storeReg = cpu.GetRSEStoreReg();
                while (address < bsp) {
                    if (isRseRnatSlot(address)) {
                        // RNAT collection slots are part of the address
                        // distance, but do not consume a stacked GR.
                        writeRseBackingWord(cpu, memory, address, rnat);
                        address += 8;
                        cpu.SetBSPSTORE(address);
                        rnat = 0;
                        cpu.SetRNAT(rnat);
                        continue;
                    }

                    if (registerIndex >= dirtyRegisterCount) {
                        throw std::runtime_error("IA-64 flushrs register partition does not match BSP pointers");
                    }
                    const size_t physical =
                        (storeReg + registerIndex) %
                        NUM_STACKED_GENERAL_REGISTERS;
                    const size_t physicalRegister = NUM_STATIC_GR + physical;
                    const uint64_t value = cpu.GetGRPhysical(physicalRegister);
                    const uint64_t natMask = 1ULL << ((address >> 3) & 0x3FULL);
                    if (cpu.GetGRNaTPhysical(physicalRegister)) rnat |= natMask;
                    else rnat &= ~natMask;

                    // Commit one mandatory transfer at a time. If the guest
                    // translation or RAM access faults, BSPSTORE remains at
                    // the first transfer that did not complete.
                    writeRseBackingWord(cpu, memory, address, value);
                    cpu.SetRSEPhysicalPartition(physical,
                                                RSERegisterPartition::CLEAN);
                    address += 8;
                    cpu.SetBSPSTORE(address);
                    ++registerIndex;
                    cpu.SetRSEStoreRegForCheckpoint(static_cast<uint8_t>(
                        (storeReg + registerIndex) %
                        NUM_STACKED_GENERAL_REGISTERS));
                    cpu.SetRNAT(rnat);
                }

                if (registerIndex != dirtyRegisterCount) {
                    throw std::runtime_error("IA-64 flushrs did not transfer the full dirty partition");
                }
                cpu.SetBSPSTORE(bsp);
                cpu.SetRNAT(rnat);
                cpu.SetRSELoadPointer(bsp);
                cpu.SetRSEStoreRegForCheckpoint(cpu.GetRSEBOF());
                cpu.SetRSELoadRegForCheckpoint(cpu.GetRSEBOF());
            }
            break;

        case InstructionType::LOADRS:
            {
                const uint64_t rsc = cpu.GetRSC();
                const uint64_t requestedBytes = ((rsc >> 16) & 0x3FFFULL) & ~0x7ULL;
                if ((rsc & 0x3ULL) != 0) {
                    throw std::runtime_error("IA-64 loadrs requires enforced-lazy RSC mode");
                }
                if (cpu.GetSOF() != 0 && requestedBytes != 0) {
                    throw std::runtime_error("IA-64 loadrs requires CFM.SOF=0 for a nonzero load range");
                }

                const uint64_t bsp = cpu.GetBSP();
                if (requestedBytes > bsp) {
                    throw std::runtime_error("IA-64 loadrs tear-point underflows the backing-store address");
                }
                const uint64_t tearPoint = bsp - requestedBytes;
                if (requestedBytes == 0) {
                    invalidateStackedRegistersOutsideFrame(cpu);
                    cpu.SetBSPSTORE(bsp);
                    cpu.SetRSELoadPointer(bsp);
                    cpu.SetRSEStoreRegForCheckpoint(cpu.GetRSEBOF());
                    cpu.SetRSELoadRegForCheckpoint(cpu.GetRSEBOF());
                    // AR.RNAT is architecturally undefined after loadrs.
                    cpu.SetRNAT(0);
                    break;
                }

                const uint64_t registerCount =
                    rseBackingRegisterCount(tearPoint, bsp);
                if (registerCount > NUM_STACKED_GENERAL_REGISTERS) {
                    throw std::runtime_error("IA-64 loadrs range exceeds the physical register stack");
                }

                const size_t loadStart =
                    (static_cast<size_t>(cpu.GetRSELoadReg()) +
                     NUM_STACKED_GENERAL_REGISTERS -
                     (registerCount % NUM_STACKED_GENERAL_REGISTERS)) %
                    NUM_STACKED_GENERAL_REGISTERS;
                const bool needsMemoryLoads = tearPoint < cpu.GetRSELoadPointer();
                if (needsMemoryLoads) {
                    // Entries outside the preserved current frame cannot
                    // retain values from the context that most recently used
                    // this physical register file.
                    invalidateStackedRegistersOutsideFrame(cpu);
                } else {
                    for (size_t offset = 0; offset < NUM_STACKED_GENERAL_REGISTERS; ++offset) {
                        bool inLoadRange = false;
                        for (size_t i = 0; i < registerCount; ++i) {
                            if ((loadStart + i) % NUM_STACKED_GENERAL_REGISTERS == offset) {
                                inLoadRange = true;
                                break;
                            }
                        }
                        if (!inLoadRange) {
                            const size_t physical = offset;
                            cpu.SetGRPhysical(NUM_STATIC_GR + physical, 0);
                            cpu.SetGRNaTPhysical(NUM_STATIC_GR + physical, false);
                            cpu.SetRSEPhysicalPartition(physical,
                                                       RSERegisterPartition::INVALID);
                        }
                    }
                }

                if (needsMemoryLoads) {
                    uint64_t address = tearPoint;
                    uint64_t natCollection = 0;
                    uint64_t natCollectionRegion = UINT64_MAX;
                    size_t registerIndex = 0;
                    while (address < bsp) {
                        if (isRseRnatSlot(address)) {
                            natCollection = readRseBackingWord(cpu, memory, address);
                            natCollectionRegion = address & ~0x1FFULL;
                            address += 8;
                            continue;
                        }

                        const uint64_t region = address & ~0x1FFULL;
                        if (natCollectionRegion != region) {
                            const uint64_t rnatAddress = rseCollectionAddress(address);
                            if (rnatAddress >= tearPoint && rnatAddress < bsp) {
                                // The collection word may be later in this load
                                // range than the first register that consumes it.
                                natCollection = readRseBackingWord(cpu, memory,
                                                                  rnatAddress);
                            } else if (region == (cpu.GetBSPSTORE() & ~0x1FFULL)) {
                                natCollection = cpu.GetRNAT();
                            } else {
                                natCollection = readRseBackingWord(cpu, memory, rnatAddress);
                            }
                            natCollectionRegion = region;
                        }

                        const uint64_t value = readRseBackingWord(cpu, memory, address);
                        if (registerIndex >= registerCount) {
                            throw std::runtime_error("IA-64 loadrs register range does not match RSC.loadrs");
                        }
                        const size_t physical = (loadStart + registerIndex) %
                                                NUM_STACKED_GENERAL_REGISTERS;
                        const size_t physicalRegister = NUM_STATIC_GR + physical;
                        cpu.SetGRPhysical(physicalRegister, value);
                        const uint64_t natMask = 1ULL << ((address >> 3) & 0x3FULL);
                        cpu.SetGRNaTPhysical(physicalRegister,
                                             (natCollection & natMask) != 0);
                        cpu.SetRSEPhysicalPartition(physical,
                                                    RSERegisterPartition::DIRTY);
                        ++registerIndex;
                        address += 8;
                    }

                    if (registerIndex != registerCount) {
                        throw std::runtime_error("IA-64 loadrs did not restore the requested register range");
                    }
                } else {
                    // The tear-point has not moved past the existing load
                    // boundary, so these entries are already resident. Keep
                    // their physical values and only update their partition.
                    for (size_t i = 0; i < registerCount; ++i) {
                        const size_t physical = (loadStart + i) %
                                                NUM_STACKED_GENERAL_REGISTERS;
                        cpu.SetRSEPhysicalPartition(physical,
                                                   RSERegisterPartition::DIRTY);
                    }
                }
                cpu.SetBSPSTORE(tearPoint);
                cpu.SetRSELoadPointer(tearPoint);
                cpu.SetRSEStoreRegForCheckpoint(loadStart);
                cpu.SetRSELoadRegForCheckpoint(cpu.GetRSEBOF());
                // The ISA leaves AR.RNAT undefined here; values restored by
                // this transfer already carry their per-register NaT bits.
                cpu.SetRNAT(0);
            }
            break;

        case InstructionType::INVALA:
            // invala invalidates the ALAT, not the register stack.  guideXOS
            // currently has no ALAT entry store (advanced-load checks are
            // modeled as satisfied), so there is no separate architectural
            // value to clear here.  In particular, preserve RSC, BSP,
            // BSPSTORE, RNAT, CFM, and the stacked-register/NaT state: those
            // are changed by RSE operations and frame restoration, not by
            // invala itself.
            break;

        case InstructionType::FC:
        case InstructionType::FC_I:
            // IA-64 fc/fc.i invalidates the cache line containing GR[r3], writing
            // back a dirty line first.  guideXOS currently has one coherent
            // backing-memory view and no emulated data/instruction caches or
            // write buffers, so the cache hierarchy operation has no data
            // mutation to perform.  Still validate the effective address
            // through the existing MMU model: at CPL 0 the architecture skips
            // access-right checks, while higher CPLs use one-byte read rights.
            if (const auto* concreteMemory = dynamic_cast<const Memory*>(&memory)) {
                const uint64_t address = cpu.GetGR(src1_);
                const uint64_t translatedAddress =
                    translateIa64KernelDataAddress(cpu, memory, address,
                                                   MemoryAccessType::READ);
                concreteMemory->GetMMU().TranslateAddress(translatedAddress);
                const uint64_t cpl = (cpu.GetPSR() >> 32) & 0x3;
                if (cpl != 0) {
                    concreteMemory->GetMMU().CheckPermissionOrThrow(
                        translatedAddress, MemoryAccessType::READ);
                }
            }
            break;

        case InstructionType::TPA:
            // TPA reports the physical address selected by the same IA-64
            // region/TR/VHPT path used by data references.
            cpu.SetGR(dst_, translateIa64KernelDataAddress(
                                cpu, memory, cpu.GetGR(src1_),
                                MemoryAccessType::READ, true));
            cpu.SetGRNaT(dst_, false);
            break;

        case InstructionType::SYNC_I:
        case InstructionType::SRLZ_I:
        case InstructionType::SRLZ_D:
        case InstructionType::MF:
        case InstructionType::MF_A:
            // sync.i/srlz.i order the cache-coherency and instruction-stream
            // effects; mf/mf.a order data references and external acceptance.
            // This CPU executes each memory operation synchronously against a
            // single coherent backing store, so these ordering points need no
            // additional host-side state transition.
            break;

        case InstructionType::SSM:
            // ssm sets the selected bits in the PSR system mask (bits 0:23)
            // while preserving the rest of PSR.  The privilege and reserved
            // field checks are outside this minimal architectural state model;
            // the bit transition itself is required by the Linux entry path.
            {
                constexpr uint64_t kPsrSystemMask = 0xFFFFFFULL;
                const uint64_t psr = cpu.GetPSR();
                const uint64_t setMask = immediate_ & kPsrSystemMask;
                cpu.SetPSR((psr & ~kPsrSystemMask) |
                           ((psr & kPsrSystemMask) | setMask));
            }
            break;

        case InstructionType::RSM:
            // rsm clears the selected bits in the PSR system mask (bits 0:23)
            // while preserving the rest of PSR.  The privilege and reserved
            // field checks are outside this minimal architectural state model;
            // the bit transition itself is required by the Linux entry path.
            {
                constexpr uint64_t kPsrSystemMask = 0xFFFFFFULL;
                const uint64_t psr = cpu.GetPSR();
                const uint64_t clearMask = immediate_ & kPsrSystemMask;
                cpu.SetPSR((psr & ~kPsrSystemMask) |
                           ((psr & kPsrSystemMask) & ~clearMask));
            }
            break;

        case InstructionType::RFI:
            // rfi restores the processor status and bundle address saved by
            // the interruption machinery.  The IA-64 plugin maps the restored
            // virtual IP into this emulator's flat guest address space before
            // fetching the target bundle.
            {
            constexpr uint64_t kIfsValid = 1ULL << 63;
            constexpr uint64_t kFrameMarkerMask = 0x3FFFFFFFFFULL;
            const uint64_t ifs = cpu.GetCR(23);
            if ((ifs & kIfsValid) != 0) {
                const uint64_t restoredCfm = ifs & kFrameMarkerMask;
                const uint8_t restoredSof = static_cast<uint8_t>(restoredCfm & 0x7FULL);
                if (restoredSof > NUM_STACKED_GENERAL_REGISTERS) {
                    throw std::runtime_error("IA-64 rfi encountered an invalid CR.IFS frame");
                }
                const uint8_t restoredBof = static_cast<uint8_t>(
                    (static_cast<size_t>(cpu.GetRSEBOF()) +
                     NUM_STACKED_GENERAL_REGISTERS - restoredSof) %
                    NUM_STACKED_GENERAL_REGISTERS);
                const uint64_t bspstore = cpu.GetBSPSTORE();
                cpu.SetRSEBOFForCheckpoint(restoredBof);
                const uint64_t restoredBsp = advanceRsePointer(
                    cpu.GetBSP(), -static_cast<int64_t>(restoredSof));
                cpu.SetBSP(restoredBsp);
                cpu.SetCFM(restoredCfm);
                if (restoredBsp < bspstore) {
                    // Cover can move the interrupted frame into the backing
                    // store while the handler runs. Restart the deferred RSE
                    // return fill at the interrupted frame, rather than using
                    // a load frontier the handler may have changed.
                    // IA64ISAPlugin::step resumes this fill before executing
                    // the restored IP.
                    cpu.SetRSELoadPointer(restoredBsp);
                    cpu.SetRSELoadRegForCheckpoint(restoredBof);
                } else {
                    for (size_t offset = 0; offset < restoredSof; ++offset) {
                        cpu.SetRSEPhysicalPartition(
                            (static_cast<size_t>(restoredBof) + offset) %
                                NUM_STACKED_GENERAL_REGISTERS,
                            RSERegisterPartition::CURRENT);
                    }
                }
                cpu.SetCR(23, ifs & ~kIfsValid);
            }
            cpu.SetPSR(cpu.GetCR(16));
            cpu.SetIP(cpu.GetCR(19) & ~0xFULL);
            }
            break;

        case InstructionType::BSW:
            // bsw.0/bsw.1 selects the static GR16-GR31 bank through PSR.bn.
            cpu.SetPSR((cpu.GetPSR() & ~IA64_PSR_BN_MASK) |
                       ((immediate_ & 1ULL) != 0 ? IA64_PSR_BN_MASK : 0));
            break;

        case InstructionType::COVER:
            // cover allocates a zero-size stack frame: sof/sol/sor and all
            // three RRB fields are cleared.  When interruption collection is
            // disabled, the old CFM is also latched into CR.IFS with IFS.v=1.
            {
                constexpr uint64_t kPsrInterruptionCollection = 1ULL << 13;
                constexpr uint64_t kFrameMarkerMask = 0x3FFFFFFFFFULL;
                constexpr uint64_t kIfsValid = 1ULL << 63;
                const uint64_t cfm = cpu.GetCFM();
                if ((cpu.GetPSR() & kPsrInterruptionCollection) == 0) {
                    cpu.SetCR(23, (cfm & kFrameMarkerMask) | kIfsValid);
                }
                const uint8_t sof = cpu.GetSOF();
                const uint8_t oldBof = cpu.GetRSEBOF();
                for (size_t offset = 0; offset < sof; ++offset) {
                    const size_t physical = (static_cast<size_t>(oldBof) + offset) %
                                            NUM_STACKED_GENERAL_REGISTERS;
                    if (cpu.GetRSEPhysicalPartition(physical) !=
                        RSERegisterPartition::INVALID) {
                        cpu.SetRSEPhysicalPartition(physical,
                                                    RSERegisterPartition::DIRTY);
                    }
                }
                cpu.SetRSEBOFForCheckpoint(static_cast<uint8_t>(
                    (static_cast<size_t>(oldBof) + sof) %
                    NUM_STACKED_GENERAL_REGISTERS));
                cpu.SetBSP(advanceRsePointer(cpu.GetBSP(), static_cast<int64_t>(sof)));
                cpu.SetCFM(cfm & ~kFrameMarkerMask);
            }
            break;

        case InstructionType::CLRRB:
            // clrrrb clears all RRB fields; clrrrb.pr clears only RRB.pr.
            {
                constexpr uint64_t kRrbGrMask = 0x7FULL << 18;
                constexpr uint64_t kRrbFrMask = 0x7FULL << 25;
                constexpr uint64_t kRrbPrMask = 0x3FULL << 32;
                uint64_t cfm = cpu.GetCFM();
                if (immediate_ != 0) {
                    cfm &= ~kRrbPrMask;
                } else {
                    cfm &= ~(kRrbGrMask | kRrbFrMask | kRrbPrMask);
                }
                cpu.SetCFM(cfm);
            }
            break;

        // ===== BRANCH OPERATIONS =====
            
        case InstructionType::BR_COND:
        case InstructionType::BR_CALL:
            // br.call saves return address
            if (type_ == InstructionType::BR_CALL) {
                cpu.SetBR(dst_, architecturalInstructionPointer(cpu) + 16);
                cpu.AdvanceBSPForCall();
            }
            break;
            
        case InstructionType::BR_RET:
            restoreRseReturnFrame(cpu, memory);
            break;

        case InstructionType::BRP:
            // brp only supplies branch prediction information.  The
            // architecture gives it no functional machine-state effect.
            break;

        case InstructionType::BR_CLOOP:
            if (cpu.GetAR(65) != 0) {
                cpu.SetAR(65, cpu.GetAR(65) - 1);
            }
            break;

        case InstructionType::BR_CTOP:
            cpu.ExecuteBrCTop();
            break;

        case InstructionType::BR_CEXIT:
            cpu.ExecuteBrCExit();
            break;
            
        // ===== REGISTER STACK OPERATIONS =====
            
        case InstructionType::ALLOC:
            // alloc rDst = ar.pfs, sof, sol, sor
            if (hasImmediate_) {
                const uint8_t sof = static_cast<uint8_t>(immediate_ & 0x7F);
                const uint8_t sol = static_cast<uint8_t>((immediate_ >> 7) & 0x7F);
                const uint8_t sor = static_cast<uint8_t>((immediate_ >> 14) & 0xF);
                // The architectural constraint is 0 <= sol <= sof and
                // 0 <= sor <= sof with sof within the 96-entry register
                // stack.  sor is a four-bit field (0..15); rejecting sor > 4
                // mis-decoded valid frames such as __copy_user's
                // "alloc r31=ar.pfs,51,51,6" as illegal.
                if (sol > sof || sof > 96 || sor > sof) {
                    throw std::out_of_range("ALLOC frame size invalid");
                }

                const uint64_t old_cfm = cpu.GetCFM();
                const uint64_t old_pfs = cpu.GetAR(64);

                // In enforced-lazy mode, alloc is the point at which the RSE
                // must make room for a frame that does not fit alongside the
                // resident caller state. Spill only the oldest dirty entries
                // needed to make the new frame fit; clean entries are already
                // recoverable from backing-store memory and may be reused.
                const uint64_t dirtyCount = rseBackingRegisterCount(
                    cpu.GetBSPSTORE(), cpu.GetBSP());
                if (dirtyCount > NUM_STACKED_GENERAL_REGISTERS) {
                    throw std::runtime_error(
                        "IA-64 alloc encountered a dirty partition larger than the physical register stack");
                }
                const uint64_t requiredSpill =
                    dirtyCount + sof > NUM_STACKED_GENERAL_REGISTERS
                        ? dirtyCount + sof - NUM_STACKED_GENERAL_REGISTERS
                        : 0;
                spillRseRegisters(cpu, memory, requiredSpill);

                // Newly exposed frame entries have undefined architectural
                // contents. Clear the emulator's physical slot so a prior
                // context's value cannot leak into the new frame. Registers
                // in the old frame prefix, including call inputs, remain live.
                const size_t bof = cpu.GetRSEBOF();
                const uint8_t oldSof = cpu.GetSOF();
                for (size_t offset = sof; offset < oldSof; ++offset) {
                    const size_t physical = (bof + offset) %
                                            NUM_STACKED_GENERAL_REGISTERS;
                    cpu.SetGRPhysical(NUM_STATIC_GR + physical, 0);
                    cpu.SetGRNaTPhysical(NUM_STATIC_GR + physical, false);
                    cpu.SetRSEPhysicalPartition(physical,
                                                RSERegisterPartition::INVALID);
                }
                for (size_t offset = oldSof; offset < sof; ++offset) {
                    const size_t physical = (bof + offset) %
                                            NUM_STACKED_GENERAL_REGISTERS;
                    // A physical DIRTY label outside the pointer-defined
                    // dirty range can be left by an explicit backing-store
                    // context switch. Only the BSPSTORE..BSP range names
                    // architectural caller state that must be spilled; all
                    // other entries beyond the old current frame are stale.
                    cpu.SetGRPhysical(NUM_STATIC_GR + physical, 0);
                    cpu.SetGRNaTPhysical(NUM_STATIC_GR + physical, false);
                    cpu.SetRSEPhysicalPartition(physical,
                                                RSERegisterPartition::CURRENT);
                }

                // alloc copies AR.PFS to its destination and updates only
                // CFM; AR.PFS itself is unchanged by the instruction.
                cpu.SetGR(dst_, old_pfs);
                cpu.SetCFM(sof | (static_cast<uint64_t>(sol) << 7) |
                           (static_cast<uint64_t>(sor) << 14));
                if (!suppressVerboseRseDiagnostics()) {
                    std::cout << "[IA64-RSE] alloc ip=0x" << std::hex << cpu.GetIP()
                              << " dst=r" << std::dec << static_cast<int>(dst_)
                              << " oldCFM=0x" << std::hex << old_cfm
                              << " oldPFS=0x" << old_pfs
                              << " sof=" << std::dec << static_cast<unsigned>(sof)
                              << " sol=" << static_cast<unsigned>(sol)
                              << " sor=" << static_cast<unsigned>(sor)
                              << " newCFM=0x" << std::hex << cpu.GetCFM()
                              << std::dec << std::endl;
                }
            }
            break;
        
        case InstructionType::BREAK:
            break;
            
        default:
            break;
    }
}

void InstructionEx::ApplyNullification(CPUState& cpu) const {
    if (compareCompleter_ == CompareCompleter::UNC && IsCompareInstruction(type_)) {
        cpu.SetPR(dst_, false);
        cpu.SetPR(src3_, false);
    }
    if (type_ == InstructionType::FRCPA || type_ == InstructionType::FRSQRTA) {
        cpu.SetPR(predicate2_, false);
    }
}

std::string InstructionEx::GetDisassembly() const {
    std::ostringstream oss;
    auto compareMnemonic = [](InstructionType type) -> const char* {
        switch (type) {
            case InstructionType::CMP_EQ: return "cmp.eq";
            case InstructionType::CMP_NE: return "cmp.ne";
            case InstructionType::CMP_LT: return "cmp.lt";
            case InstructionType::CMP_LE: return "cmp.le";
            case InstructionType::CMP_GT: return "cmp.gt";
            case InstructionType::CMP_GE: return "cmp.ge";
            case InstructionType::CMP_LTU: return "cmp.ltu";
            case InstructionType::CMP_LEU: return "cmp.leu";
            case InstructionType::CMP_GTU: return "cmp.gtu";
            case InstructionType::CMP_GEU: return "cmp.geu";
            case InstructionType::CMP4_EQ: return "cmp4.eq";
            case InstructionType::CMP4_NE: return "cmp4.ne";
            case InstructionType::CMP4_LT: return "cmp4.lt";
            case InstructionType::CMP4_LE: return "cmp4.le";
            case InstructionType::CMP4_GT: return "cmp4.gt";
            case InstructionType::CMP4_GE: return "cmp4.ge";
            case InstructionType::CMP4_LTU: return "cmp4.ltu";
            case InstructionType::CMP4_LEU: return "cmp4.leu";
            case InstructionType::CMP4_GTU: return "cmp4.gtu";
            case InstructionType::CMP4_GEU: return "cmp4.geu";
            default: return "cmp";
        }
    };
    auto compareUsesSignedImmediate = [](InstructionType type) -> bool {
        switch (type) {
            case InstructionType::CMP_LT:
            case InstructionType::CMP_LE:
            case InstructionType::CMP_GT:
            case InstructionType::CMP_GE:
            case InstructionType::CMP4_LT:
            case InstructionType::CMP4_LE:
            case InstructionType::CMP4_GT:
            case InstructionType::CMP4_GE:
                return true;
            default:
                return false;
        }
    };
    auto renderCompare = [&](const char* mnemonic, bool signedImmediate) {
        oss << mnemonic << CompareCompleterSuffix(compareCompleter_)
            << " p" << static_cast<int>(dst_) << ", p" << static_cast<int>(src3_)
            << " = ";
        if (hasImmediate_) {
            if (signedImmediate) {
                oss << static_cast<int64_t>(immediate_);
            } else {
                oss << immediate_;
            }
        } else {
            oss << "r" << static_cast<int>(src1_);
        }
        oss << ", r" << static_cast<int>(src2_);
    };
    
    switch (type_) {
        case InstructionType::NOP:
            oss << (unit_ == UnitType::X_UNIT ? "nop.x" : "nop");
            break;

        case InstructionType::X_HINT:
            oss << "hint.x";
            break;
            
        case InstructionType::MOV_GR:
            oss << "mov r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_FROM_BR:
            oss << "mov r" << static_cast<int>(dst_) << " = b" << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_TO_BR:
            oss << "mov b" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_FROM_AR:
            oss << "mov r" << static_cast<int>(dst_) << " = ar.";
            if (src1_ == 64) {
                oss << "pfs";
            } else if (src1_ == 65) {
                oss << "lc";
            } else if (src1_ == 44) {
                oss << "itc";
            } else {
                oss << static_cast<int>(src1_);
            }
            break;

        case InstructionType::MOV_FROM_PSR_UM:
            oss << "mov r" << static_cast<int>(dst_) << " = psr.um";
            break;

        case InstructionType::MOV_TO_PSR_UM:
            oss << "mov psr.um = r" << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_FROM_PSR:
            oss << "mov r" << static_cast<int>(dst_) << " = psr";
            break;

        case InstructionType::MOV_TO_PSR:
            oss << "mov psr.l = r" << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_FROM_CPUID:
            oss << "mov r" << static_cast<int>(dst_) << " = cpuid[r"
                << static_cast<int>(src1_) << "]";
            break;

        case InstructionType::MOV_TO_AR:
            oss << (hasImmediate_ ? (unit_ == UnitType::M_UNIT ? "mov.m ar." : "mov.i ar.")
                                  : "mov ar.");
            if (dst_ == 64) {
                oss << "pfs";
            } else if (dst_ == 65) {
                oss << "lc";
            } else if (dst_ == 16) {
                oss << "rsc";
            } else {
                oss << static_cast<int>(dst_);
            }
            if (hasImmediate_) {
                oss << " = " << static_cast<int64_t>(immediate_);
            } else {
                oss << " = r" << static_cast<int>(src1_);
            }
            break;

        case InstructionType::MOV_FROM_RR:
            oss << "mov r" << static_cast<int>(dst_) << " = rr[r"
                << static_cast<int>(src1_) << "]";
            break;

        case InstructionType::MOV_TO_RR:
            oss << "mov rr[r" << static_cast<int>(dst_) << "] = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_FROM_CR:
            oss << "mov r" << static_cast<int>(dst_) << " = cr[r"
                << static_cast<int>(src1_) << "]";
            break;

        case InstructionType::MOV_TO_CR:
            oss << "mov cr[r" << static_cast<int>(dst_) << "] = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_TO_PMC:
            oss << "mov pmc[r" << static_cast<int>(dst_) << "] = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::MOV_FROM_PMC:
            oss << "mov r" << static_cast<int>(dst_) << " = pmc[r"
                << static_cast<int>(src1_) << "]";
            break;

        case InstructionType::ITR_I:
            oss << "itr.i itr[r" << static_cast<int>(dst_) << "] = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::ITR_D:
            oss << "itr.d dtr[r" << static_cast<int>(dst_) << "] = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::ITC_I:
            oss << "itc.i r" << static_cast<int>(src1_);
            break;

        case InstructionType::ITC_D:
            oss << "itc.d r" << static_cast<int>(src1_);
            break;

        case InstructionType::THASH:
            oss << "thash r" << static_cast<int>(dst_) << " = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::PTC_L:
            oss << "ptc.l r" << static_cast<int>(src1_) << ", r"
                << static_cast<int>(src2_);
            break;

        case InstructionType::RFI:
            oss << "rfi";
            break;

        case InstructionType::BSW:
            oss << "bsw." << ((immediate_ & 1ULL) != 0 ? 1 : 0);
            break;

        case InstructionType::COVER:
            oss << "cover";
            break;

        case InstructionType::CLRRB:
            oss << (immediate_ != 0 ? "clrrrb.pr" : "clrrrb");
            break;

        case InstructionType::MOV_FROM_PR:
            oss << "mov r" << static_cast<int>(dst_) << " = pr";
            break;

        case InstructionType::MOV_FROM_IP:
            oss << "mov r" << static_cast<int>(dst_) << " = ip";
            break;

        case InstructionType::MOV_TO_PR:
            oss << "mov pr = r" << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", 0x" << std::hex << immediate_ << std::dec;
            }
            break;

        case InstructionType::MOV_TO_PR_ROT:
            oss << "mov pr.rot = 0x" << std::hex << immediate_ << std::dec;
            break;

        case InstructionType::GETF_SIG:
            oss << "getf.sig r" << static_cast<int>(dst_) << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::GETF_EXP:
            oss << "getf.exp r" << static_cast<int>(dst_) << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::SETF_SIG:
            oss << "setf.sig f" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::FMA:
        case InstructionType::FMS:
        case InstructionType::FNMA:
            {
                const uint8_t major = static_cast<uint8_t>((rawBits_ >> 37) & 0x0F);
                const bool fixedSingle = ((rawBits_ >> 36) & 1ULL) != 0;
                const char* mnemonic = type_ == InstructionType::FMA
                    ? "fma" : (type_ == InstructionType::FMS ? "fms" : "fnma");
                oss << mnemonic;
                if (fixedSingle && (major == 0x8 || major == 0xA || major == 0xC)) {
                    oss << ".s";
                } else if (!fixedSingle && (major == 0x9 || major == 0xB || major == 0xD)) {
                    oss << ".d";
                }
                oss << ".s" << static_cast<int>((rawBits_ >> 34) & 0x03)
                    << " f" << static_cast<int>(dst_) << " = f"
                    << static_cast<int>(src1_) << ", f"
                    << static_cast<int>(src2_) << ", f"
                    << static_cast<int>(src3_);
            }
            break;

        case InstructionType::FRCPA:
            oss << "frcpa.s" << static_cast<int>((rawBits_ >> 34) & 0x03)
                << " f" << static_cast<int>(dst_)
                << ", p" << static_cast<int>(predicate2_)
                << " = f" << static_cast<int>(src1_)
                << ", f" << static_cast<int>(src2_);
            break;

        case InstructionType::FRSQRTA:
            oss << "frsqrta.s" << static_cast<int>((rawBits_ >> 34) & 0x03)
                << " f" << static_cast<int>(dst_)
                << ", p" << static_cast<int>(predicate2_)
                << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::FCVT_FX:
            oss << "fcvt.fx";
            if (((rawBits_ >> 27) & 0x3F) == 0x1A) {
                oss << ".trunc";
            }
            if (rawBits_ != 0) {
                oss << ".s" << static_cast<int>((rawBits_ >> 34) & 0x03);
            }
            oss << " f" << static_cast<int>(dst_) << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::FCVT_FXU:
            oss << "fcvt.fxu";
            if (((rawBits_ >> 27) & 0x3F) == 0x1B) {
                oss << ".trunc";
            }
            if (rawBits_ != 0) {
                oss << ".s" << static_cast<int>((rawBits_ >> 34) & 0x03);
            }
            oss << " f" << static_cast<int>(dst_) << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::FCVT_XF:
            oss << "fcvt.xf f" << static_cast<int>(dst_) << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::FCVT_XUF:
            oss << "fcvt.xuf f" << static_cast<int>(dst_) << " = f" << static_cast<int>(src1_);
            break;

        case InstructionType::XMA:
            oss << "xma.l f" << static_cast<int>(dst_) << " = f"
                << static_cast<int>(src1_) << ", f" << static_cast<int>(src2_)
                << ", f" << static_cast<int>(src3_);
            break;

        case InstructionType::XMA_H:
            oss << "xma.h f" << static_cast<int>(dst_) << " = f"
                << static_cast<int>(src1_) << ", f" << static_cast<int>(src2_)
                << ", f" << static_cast<int>(src3_);
            break;

        case InstructionType::XMA_HU:
            oss << "xma.hu f" << static_cast<int>(dst_) << " = f"
                << static_cast<int>(src1_) << ", f" << static_cast<int>(src2_)
                << ", f" << static_cast<int>(src3_);
            break;
            
        case InstructionType::MOV_IMM:
            oss << "mov r" << static_cast<int>(dst_) << " = 0x" 
                << std::hex << immediate_ << std::dec;
            break;
            
        case InstructionType::ADD:
            oss << "add r" << static_cast<int>(dst_) << " = r" 
                << static_cast<int>(src1_) << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::ADD_P1:
            oss << "add r" << static_cast<int>(dst_) << " = r"
                << static_cast<int>(src1_) << ", r" << static_cast<int>(src2_)
                << ", 1";
            break;
            
        case InstructionType::SUB:
            oss << "sub r" << static_cast<int>(dst_) << " = r" 
                << static_cast<int>(src1_) << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::SUB_M1:
            oss << "sub r" << static_cast<int>(dst_) << " = r"
                << static_cast<int>(src1_) << ", r" << static_cast<int>(src2_)
                << ", 1";
            break;
            
        case InstructionType::ADD_IMM:
            oss << "add r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_) 
                << ", " << static_cast<int64_t>(immediate_);
            break;

        case InstructionType::ADDL:
            oss << "addl r" << static_cast<int>(dst_) << " = ";
            if (static_cast<int64_t>(immediate_) < 0) {
                oss << static_cast<int64_t>(immediate_);
            } else {
                oss << "0x" << std::hex << immediate_ << std::dec;
            }
            oss << ", r" << static_cast<int>(src1_);
            break;

        case InstructionType::ADDP4:
            oss << "addp4 r" << static_cast<int>(dst_) << " = ";
            if (hasImmediate_) {
                oss << static_cast<int64_t>(immediate_) << ", r"
                    << static_cast<int>(src1_);
            } else {
                oss << "r" << static_cast<int>(src1_) << ", r"
                    << static_cast<int>(src2_);
            }
            break;
            
        case InstructionType::SUB_IMM:
            oss << "sub r" << static_cast<int>(dst_) << " = "
                << static_cast<int64_t>(immediate_) << ", r"
                << static_cast<int>(src2_);
            break;
            
        case InstructionType::MOVL:
            oss << "movl r" << static_cast<int>(dst_) << " = 0x" << std::hex << immediate_ << std::dec;
            break;
            
        case InstructionType::AND:
            oss << "and r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_) 
                << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::AND_IMM:
            oss << "and r" << static_cast<int>(dst_) << " = "
                << static_cast<int64_t>(immediate_) << ", r"
                << static_cast<int>(src2_);
            break;
            
        case InstructionType::OR:
            oss << "or r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_) 
                << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::OR_IMM:
            oss << "or r" << static_cast<int>(dst_) << " = "
                << static_cast<int64_t>(immediate_) << ", r"
                << static_cast<int>(src2_);
            break;
            
        case InstructionType::XOR:
            oss << "xor r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_) 
                << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::XOR_IMM:
            oss << "xor r" << static_cast<int>(dst_) << " = "
                << static_cast<int64_t>(immediate_) << ", r"
                << static_cast<int>(src2_);
            break;

        case InstructionType::ANDCM:
            oss << "andcm r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_)
                << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::ANDCM_IMM:
            oss << "andcm r" << static_cast<int>(dst_) << " = "
                << static_cast<int64_t>(immediate_) << ", r"
                << static_cast<int>(src2_);
            break;
            
        case InstructionType::SHL:
            oss << "shl r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_)
                << ", ";
            if (hasImmediate_) {
                oss << static_cast<int64_t>(immediate_);
            } else {
                oss << "r" << static_cast<int>(src2_);
            }
            break;
            
        case InstructionType::SHR:
            oss << "shr r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_) 
                << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::POPCNT:
            oss << "popcnt r" << static_cast<int>(dst_) << " = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::MUX2:
            oss << "mux2 r" << static_cast<int>(dst_) << " = r"
                << static_cast<int>(src1_) << ", 0x" << std::hex
                << (immediate_ & 0xff) << std::dec;
            break;

        case InstructionType::MUX1:
            {
                const char* muxName = "?";
                switch (static_cast<uint8_t>(immediate_ & 0xF)) {
                    case 0x0: muxName = "@brcst"; break;
                    case 0x8: muxName = "@mix"; break;
                    case 0x9: muxName = "@shuf"; break;
                    case 0xA: muxName = "@alt"; break;
                    case 0xB: muxName = "@rev"; break;
                    default: break;
                }
                oss << "mux1 r" << static_cast<int>(dst_) << " = r"
                    << static_cast<int>(src1_) << ", " << muxName;
            }
            break;

        case InstructionType::CZX1_R:
            oss << "czx1.r r" << static_cast<int>(dst_) << " = r"
                << static_cast<int>(src1_);
            break;

        case InstructionType::SHRP:
            oss << "shrp r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_)
                << ", r" << static_cast<int>(src2_)
                << ", " << static_cast<int64_t>(immediate_);
            break;

        case InstructionType::SHLADD:
            oss << "shladd r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_)
                << ", " << static_cast<int64_t>(immediate_)
                << ", r" << static_cast<int>(src2_);
            break;

        case InstructionType::EXTR:
            if (hasImmediate_) {
                uint8_t pos = static_cast<uint8_t>(immediate_ & 0x3F);
                uint8_t len = static_cast<uint8_t>(((immediate_ >> 6) & 0x3F) + 1);
                oss << "extr r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_)
                    << ", " << static_cast<int>(pos) << ", " << static_cast<int>(len);
            } else {
                oss << "extr r" << static_cast<int>(dst_);
            }
            break;

        case InstructionType::DEP:
            if (hasImmediate_) {
                uint8_t pos = static_cast<uint8_t>(immediate_ & 0x3F);
                uint8_t len = static_cast<uint8_t>(((immediate_ >> 6) & 0x3F) + 1);
                bool immediateSource = ((immediate_ >> 12) & 0x1) != 0;
                oss << "dep r" << static_cast<int>(dst_) << " = ";
                if (immediateSource) {
                    oss << static_cast<int>((immediate_ >> 13) & 0x1);
                } else {
                    oss << "r" << static_cast<int>(src1_);
                }
                oss << ", r" << static_cast<int>(src2_);
                oss << ", " << static_cast<int>(pos) << ", " << static_cast<int>(len);
            } else {
                oss << "dep r" << static_cast<int>(dst_);
            }
            break;

        case InstructionType::DEP_Z:
            if (hasImmediate_) {
                uint8_t pos = static_cast<uint8_t>(immediate_ & 0x3F);
                uint8_t len = static_cast<uint8_t>(((immediate_ >> 6) & 0x3F) + 1);
                oss << "dep.z r" << static_cast<int>(dst_) << " = r"
                    << static_cast<int>(src1_) << ", "
                    << static_cast<int>(pos) << ", " << static_cast<int>(len);
            } else {
                oss << "dep.z r" << static_cast<int>(dst_);
            }
            break;

        case InstructionType::ZXT1:
            oss << "zxt1 r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::ZXT2:
            oss << "zxt2 r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::ZXT4:
            oss << "zxt4 r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::SXT1:
            oss << "sxt1 r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::SXT2:
            oss << "sxt2 r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::SXT4:
            oss << "sxt4 r" << static_cast<int>(dst_) << " = r" << static_cast<int>(src1_);
            break;
            
        case InstructionType::CMP_EQ:
        case InstructionType::CMP_NE:
        case InstructionType::CMP_LT:
        case InstructionType::CMP_LE:
        case InstructionType::CMP_GT:
        case InstructionType::CMP_GE:
        case InstructionType::CMP_LTU:
        case InstructionType::CMP_LEU:
        case InstructionType::CMP_GTU:
        case InstructionType::CMP_GEU:
        case InstructionType::CMP4_EQ:
        case InstructionType::CMP4_NE:
        case InstructionType::CMP4_LT:
        case InstructionType::CMP4_LE:
        case InstructionType::CMP4_GT:
        case InstructionType::CMP4_GE:
        case InstructionType::CMP4_LTU:
        case InstructionType::CMP4_LEU:
        case InstructionType::CMP4_GTU:
        case InstructionType::CMP4_GEU:
            renderCompare(compareMnemonic(type_), compareUsesSignedImmediate(type_));
            break;

        case InstructionType::TBIT_Z:
            oss << "tbit.z" << CompareCompleterSuffix(compareCompleter_)
                << " p" << static_cast<int>(dst_) << ", p" << static_cast<int>(src3_)
                << " = r" << static_cast<int>(src1_) << ", " << static_cast<int>(immediate_ & 0x3F);
            break;

        case InstructionType::TBIT_NZ:
            oss << "tbit.nz" << CompareCompleterSuffix(compareCompleter_)
                << " p" << static_cast<int>(dst_) << ", p" << static_cast<int>(src3_)
                << " = r" << static_cast<int>(src1_) << ", " << static_cast<int>(immediate_ & 0x3F);
            break;

        case InstructionType::TNAT_Z:
            oss << "tnat.z" << CompareCompleterSuffix(compareCompleter_)
                << " p" << static_cast<int>(dst_) << ", p" << static_cast<int>(src3_)
                << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::TNAT_NZ:
            oss << "tnat.nz" << CompareCompleterSuffix(compareCompleter_)
                << " p" << static_cast<int>(dst_) << ", p" << static_cast<int>(src3_)
                << " = r" << static_cast<int>(src1_);
            break;
            
        case InstructionType::LD1:
        case InstructionType::LD1_S:
            oss << "ld1 r" << static_cast<int>(dst_) << " = [r" << static_cast<int>(src1_) << "]";
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            } else if (src2_ != 0) {
                oss << ", r" << static_cast<int>(src2_);
            }
            break;
            
        case InstructionType::LD2:
        case InstructionType::LD2_S:
            oss << "ld2 r" << static_cast<int>(dst_) << " = [r" << static_cast<int>(src1_) << "]";
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            } else if (src2_ != 0) {
                oss << ", r" << static_cast<int>(src2_);
            }
            break;
            
        case InstructionType::LD4:
        case InstructionType::LD4_S:
            oss << "ld4 r" << static_cast<int>(dst_) << " = [r" << static_cast<int>(src1_) << "]";
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            } else if (src2_ != 0) {
                oss << ", r" << static_cast<int>(src2_);
            }
            break;
            
        case InstructionType::LD8:
        case InstructionType::LD8_S:
            oss << "ld8 r" << static_cast<int>(dst_) << " = [r" << static_cast<int>(src1_) << "]";
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            } else if (src2_ != 0) {
                oss << ", r" << static_cast<int>(src2_);
            }
            break;

        case InstructionType::LFETCH:
            oss << "lfetch";
            if (lfetchFault_) {
                oss << ".fault";
            }
            if (lfetchExclusive_) {
                oss << ".excl";
            }
            if (lfetchHint_ == 1) {
                oss << ".nt1";
            } else if (lfetchHint_ == 2) {
                oss << ".nt2";
            } else if (lfetchHint_ == 3) {
                oss << ".nta";
            }
            oss << " [r" << static_cast<int>(src1_) << "]";
            if (registerUpdate_) {
                oss << ", r" << static_cast<int>(src2_);
            }
            break;

        case InstructionType::CMPXCHG4_ACQ:
            oss << "cmpxchg4.acq r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], r"
                << static_cast<int>(src2_) << ", ar.ccv";
            break;

        case InstructionType::CMPXCHG4_REL:
            oss << "cmpxchg4.rel r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], r"
                << static_cast<int>(src2_) << ", ar.ccv";
            break;

        case InstructionType::CMPXCHG8_ACQ:
            oss << "cmpxchg8.acq r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], r"
                << static_cast<int>(src2_) << ", ar.ccv";
            break;

        case InstructionType::CMPXCHG8_REL:
            oss << "cmpxchg8.rel r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], r"
                << static_cast<int>(src2_) << ", ar.ccv";
            break;

        case InstructionType::XCHG4:
            oss << "xchg4 r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], r"
                << static_cast<int>(src2_);
            break;

        case InstructionType::XCHG8:
            oss << "xchg8 r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], r"
                << static_cast<int>(src2_);
            break;

        case InstructionType::FETCHADD4_ACQ:
            oss << "fetchadd4.acq r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], "
                << static_cast<int64_t>(immediate_);
            break;

        case InstructionType::FETCHADD4_REL:
            oss << "fetchadd4.rel r" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "], "
                << static_cast<int64_t>(immediate_);
            break;

        case InstructionType::FETCHADD8_ACQ:
        case InstructionType::FETCHADD8_REL:
            oss << (type_ == InstructionType::FETCHADD8_ACQ ? "fetchadd8.acq r" : "fetchadd8.rel r")
                << static_cast<int>(dst_) << " = [r" << static_cast<int>(src1_) << "], "
                << static_cast<int64_t>(immediate_);
            break;

        case InstructionType::CHK_A_NC:
            oss << "chk.a.nc r" << static_cast<int>(dst_);
            if (hasBranchTarget_) {
                oss << ", 0x" << std::hex << branchTarget_ << std::dec;
            }
            break;

        case InstructionType::CHK_A_CLR:
            oss << "chk.a.clr r" << static_cast<int>(dst_);
            if (hasBranchTarget_) {
                oss << ", 0x" << std::hex << branchTarget_ << std::dec;
            }
            break;

        case InstructionType::FLUSHRS:
            oss << "flushrs";
            break;

        case InstructionType::LOADRS:
            oss << "loadrs";
            break;

        case InstructionType::INVALA:
            oss << "invala";
            break;

        case InstructionType::FC_I:
            oss << "fc.i r" << static_cast<int>(src1_);
            break;

        case InstructionType::FC:
            oss << "fc r" << static_cast<int>(src1_);
            break;

        case InstructionType::TPA:
            oss << "tpa r" << static_cast<int>(dst_)
                << " = r" << static_cast<int>(src1_);
            break;

        case InstructionType::SYNC_I:
            oss << "sync.i";
            break;

        case InstructionType::SRLZ_I:
            oss << "srlz.i";
            break;

        case InstructionType::SRLZ_D:
            oss << "srlz.d";
            break;

        case InstructionType::MF:
            oss << "mf";
            break;

        case InstructionType::MF_A:
            oss << "mf.a";
            break;

        case InstructionType::SUM:
            oss << "sum 0x" << std::hex << immediate_ << std::dec;
            break;

        case InstructionType::RUM:
            oss << "rum 0x" << std::hex << immediate_ << std::dec;
            break;

        case InstructionType::SSM:
            oss << "ssm 0x" << std::hex << immediate_ << std::dec;
            break;

        case InstructionType::RSM:
            oss << "rsm 0x" << std::hex << immediate_ << std::dec;
            break;
            
        case InstructionType::ST1:
            oss << "st1 [r" << static_cast<int>(dst_) << "] = r" << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            }
            break;
            
        case InstructionType::ST2:
            oss << "st2 [r" << static_cast<int>(dst_) << "] = r" << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            }
            break;
            
        case InstructionType::ST4:
            oss << "st4 [r" << static_cast<int>(dst_) << "] = r" << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            }
            break;
            
        case InstructionType::ST8:
            oss << "st8 [r" << static_cast<int>(dst_) << "] = r" << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            }
            break;

        case InstructionType::LDF_FILL:
            oss << "ldf.fill f" << static_cast<int>(dst_)
                << " = [r" << static_cast<int>(src1_) << "]";
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            } else if (src2_ != 0) {
                oss << ", r" << static_cast<int>(src2_);
            }
            break;

        case InstructionType::STF8:
            oss << "stf8 [r" << static_cast<int>(dst_) << "] = f"
                << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            }
            break;

        case InstructionType::STF_SPILL:
            oss << "stf.spill [r" << static_cast<int>(dst_) << "] = f"
                << static_cast<int>(src1_);
            if (hasImmediate_) {
                oss << ", " << static_cast<int64_t>(immediate_);
            }
            break;
            
        case InstructionType::BR_COND:
            if (hasBranchTarget_) {
                oss << "br.cond 0x" << std::hex << branchTarget_ << std::dec;
            } else {
                oss << "br.cond b" << static_cast<int>(src1_);
            }
            break;
            
        case InstructionType::BR_CALL:
            oss << "br.call b" << static_cast<int>(dst_);
            if (hasBranchTarget_) {
                oss << " = 0x" << std::hex << branchTarget_ << std::dec;
            } else {
                oss << " = b" << static_cast<int>(src1_);
            }
            break;
            
        case InstructionType::BR_RET:
            oss << "br.ret b" << static_cast<int>(src1_);
            break;

        case InstructionType::BRP:
            {
                static constexpr const char* kBranchPredictionHints[] = {
                    "sptk", "loop", "dptk", "exit"
                };
                const uint8_t whb = static_cast<uint8_t>((rawBits_ >> 3) & 0x3);
                const bool imp = ((rawBits_ >> 35) & 0x1) != 0;
                oss << "brp." << kBranchPredictionHints[whb];
                if (imp) {
                    oss << ".imp";
                }
            }
            break;

        case InstructionType::BR_CLOOP:
            if (hasBranchTarget_) {
                oss << "br.cloop 0x" << std::hex << branchTarget_ << std::dec;
            } else {
                oss << "br.cloop";
            }
            break;

        case InstructionType::BR_CTOP:
            oss << "br.ctop";
            if (hasBranchTarget_) {
                oss << " 0x" << std::hex << branchTarget_ << std::dec;
            }
            break;

        case InstructionType::BR_CEXIT:
            oss << "br.cexit";
            if (hasBranchTarget_) {
                oss << " 0x" << std::hex << branchTarget_ << std::dec;
            }
            break;
            
        case InstructionType::ALLOC:
            if (hasImmediate_) {
                uint8_t sof = static_cast<uint8_t>(immediate_ & 0x7F);
                uint8_t sol = static_cast<uint8_t>((immediate_ >> 7) & 0x7F);
                uint8_t sor = static_cast<uint8_t>((immediate_ >> 14) & 0xF);
                oss << "alloc r" << static_cast<int>(dst_) << " = ar.pfs, " 
                    << static_cast<int>(sof) << ", " << static_cast<int>(sol) 
                    << ", " << static_cast<int>(sor);
            } else {
                oss << "alloc r" << static_cast<int>(dst_);
            }
            break;
        
        case InstructionType::BREAK:
            oss << "break 0x" << std::hex << immediate_ << std::dec;
            break;
            
            
        default:
            oss << "unknown (0x" << std::hex << rawBits_ << std::dec << ")";
            break;
    }
    
    return oss.str();
}

// InstructionDecoder implementation
InstructionDecoder::InstructionDecoder() {
}

// New simplified decoder API
InstructionBundle InstructionDecoder::DecodeBundleNew(const uint8_t* bundleData) const {
    InstructionBundle bundle;
    
    // Extract template field (bits 0-4)
    // Endian-safe: read first byte and mask lower 5 bits
    bundle.template_field = bundleData[0] & 0x1F;
    
    // Extract slot 0 (bits 5-45): 41 bits starting at bit 5
    // NOTE: For little-endian host (Windows), bytes are already in correct order
    // For portability to big-endian systems, add byte-swapping here
    uint64_t slot0_raw = ExtractSlot(bundleData, 0);
    bundle.slot0 = DecodeInstructionSimple(slot0_raw);
    
    // Extract slot 1 (bits 46-86): 41 bits starting at bit 46
    uint64_t slot1_raw = ExtractSlot(bundleData, 1);
    bundle.slot1 = DecodeInstructionSimple(slot1_raw);
    
    // Extract slot 2 (bits 87-127): 41 bits starting at bit 87
    uint64_t slot2_raw = ExtractSlot(bundleData, 2);
    bundle.slot2 = DecodeInstructionSimple(slot2_raw);
    
    return bundle;
}

// Simplified instruction decoder (placeholder)
// TODO: Implement real IA-64 instruction format decoding
// Real IA-64 has multiple instruction formats:
// - A-type: Integer ALU (add, sub, and, or, etc.)
// - I-type: Non-ALU integer (shifts, multimedia)
// - M-type: Memory operations (load, store)
// - F-type: Floating-point
// - B-type: Branch
// - L+X: Long immediate (uses 2 slots)
// Each format has different field layouts for opcode, predicate, registers
Instruction InstructionDecoder::DecodeInstructionSimple(uint64_t rawBits) const {
    Instruction insn;
    
    // Placeholder decoding:
    // Bit layout (simplified, not actual IA-64 format):
    // [40:37] = opcode (4 bits)
    // [36:31] = predicate (6 bits)
    // [30:0]  = operands (split into two fields)
    
    // NOTE: Real IA-64 instruction formats are far more complex:
    // - Predicate is typically in bits [0:5]
    // - Major opcode position varies by instruction format
    // - Register fields are 7 bits each (128 registers)
    // - Immediate fields have format-specific encoding
    
    // Extract fields (placeholder logic)
    insn.opcode = static_cast<uint8_t>((rawBits >> 37) & 0x0F);  // Top 4 bits
    insn.predicate = static_cast<uint8_t>((rawBits >> 31) & 0x3F);  // Next 6 bits
    insn.operand1 = (rawBits >> 16) & 0x7FFF;  // Bits 16-30 (15 bits)
    insn.operand2 = rawBits & 0xFFFF;  // Bits 0-15 (16 bits)
    
    // TODO: Implement proper instruction format detection:
    // 1. Identify instruction format (A, I, M, F, B, L, X)
    // 2. Extract opcode based on format
    // 3. Extract predicate (usually bits 0-5)
    // 4. Extract source/dest registers (7 bits each)
    // 5. Extract immediates (format-specific)
    // 6. Handle special cases (nop, break, hints)
    
    return insn;
}

// Legacy decoder API
Bundle InstructionDecoder::DecodeBundle(const uint8_t* bundleData) const {
    return DecodeBundleAt(bundleData, 0);
}

Bundle InstructionDecoder::DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const {
    Bundle bundle;
    
    // Extract template (first 5 bits)
    bundle.templateType = ExtractTemplate(bundleData);
    const uint8_t templateId = static_cast<uint8_t>(bundle.templateType);
    const auto* templateInfo = opcodes::getTemplateInfo(templateId);
    if (templateInfo) {
        bundle.stopAfterSlot[0] = templateInfo->stop_after_0;
        bundle.stopAfterSlot[1] = templateInfo->stop_after_1;
        bundle.stopAfterSlot[2] = templateInfo->stop_after_2;
        bundle.hasStop = templateInfo->stop_after_0 || templateInfo->stop_after_1 || templateInfo->stop_after_2;
    } else {
        bundle.hasStop = false;
    }

    if (IsMLXTemplate(static_cast<uint8_t>(bundle.templateType))) {
        const uint64_t slot0Bits = ExtractSlot(bundleData, 0);
        const uint64_t slot1Bits = ExtractSlot(bundleData, 1);
        const uint64_t slot2Bits = ExtractSlot(bundleData, 2);

        bundle.instructions.push_back(DecodeInstruction(slot0Bits, UnitType::M_UNIT));

        formats::LFormat lfmt;
        formats::XFormat xfmt;
        InstructionEx movl;
        if (decoder::LXDecoder::decodeL(slot1Bits, lfmt) &&
            decoder::LXDecoder::decodeX(slot2Bits, xfmt) &&
            decoder::LXDecoder::combineMOVL(lfmt, xfmt, movl)) {
            movl.SetRawBits(slot2Bits);
            bundle.instructions.push_back(movl);
        } else {
            bundle.instructions.push_back(DecodeInstruction(slot1Bits, UnitType::L_UNIT));
            bundle.instructions.push_back(DecodeInstruction(slot2Bits, UnitType::X_UNIT));
        }

        return bundle;
    }
    
    // Get unit types for this template
    auto units = GetUnitsForTemplate(bundle.templateType);
    
    // Extract and decode each instruction slot
    for (size_t i = 0; i < units.size(); ++i) {
        uint64_t slotBits = ExtractSlot(bundleData, i);
        InstructionEx insn = DecodeSlot(slotBits, units[i], bundleIP);
        bundle.instructions.push_back(insn);
    }
    
    return bundle;
}

InstructionEx InstructionDecoder::DecodeInstruction(uint64_t rawBits, UnitType unit) const {
    // Use the comprehensive DecodeSlot function with IP=0 (not needed for non-branch instructions)
    InstructionEx result = DecodeSlot(rawBits, unit, 0);
    
    // Ensure raw bits are preserved
    result.SetRawBits(rawBits);
    
    return result;
}

TemplateType InstructionDecoder::ExtractTemplate(const uint8_t* bundleData) const {
    // Template is the first 5 bits of the bundle
    uint8_t templateBits = bundleData[0] & 0x1F;
    return static_cast<TemplateType>(templateBits);
}

uint64_t InstructionDecoder::ExtractSlot(const uint8_t* bundleData, size_t slotIndex) const {
    // Each slot is 41 bits
    // Slot 0: bits 5-45
    // Slot 1: bits 46-86
    // Slot 2: bits 87-127
    
    // Convert byte array to 128-bit value (stored in two uint64_t)
    // NOTE: Assumes little-endian host (Windows)
    // For big-endian hosts, bytes would need to be swapped
    uint64_t low = 0, high = 0;
    for (int i = 0; i < 8; ++i) {
        low |= static_cast<uint64_t>(bundleData[i]) << (i * 8);
        high |= static_cast<uint64_t>(bundleData[i + 8]) << (i * 8);
    }
    
    // Extract the appropriate 41-bit slot
    // Mask: 0x1FFFFFFFFFF (41 bits set)
    uint64_t slotBits = 0;
    
    switch (slotIndex) {
        case 0:  // Bits 5-45 (41 bits)
            slotBits = (low >> 5) & 0x1FFFFFFFFFFULL;
            break;
        case 1:  // Bits 46-86 (41 bits, spans both low and high)
            slotBits = (low >> 46) | ((high & 0x7FFFFFF) << 18);
            slotBits &= 0x1FFFFFFFFFFULL;
            break;
        case 2:  // Bits 87-127 (41 bits)
            slotBits = (high >> 23) & 0x1FFFFFFFFFFULL;
            break;
    }
    
    return slotBits;
}

std::vector<UnitType> InstructionDecoder::GetUnitsForTemplate(TemplateType tmpl) const {
    // Return execution units for each template type
    // Most templates have 3 slots, MLX/MFI have 2-3
    
    switch (tmpl) {
        case TemplateType::MII:
        case TemplateType::MII_STOP:
            return { UnitType::M_UNIT, UnitType::I_UNIT, UnitType::I_UNIT };
            
        case TemplateType::MI_I:
        case TemplateType::MI_I_STOP:
            return { UnitType::M_UNIT, UnitType::I_UNIT, UnitType::I_UNIT };
            
        case TemplateType::MLX:
        case TemplateType::MLX_STOP:
            return { UnitType::M_UNIT, UnitType::L_UNIT, UnitType::X_UNIT };
            
        case TemplateType::MMI:
        case TemplateType::MMI_STOP:
        case TemplateType::M_MI:
        case TemplateType::M_MI_STOP:
            return { UnitType::M_UNIT, UnitType::M_UNIT, UnitType::I_UNIT };
            
        case TemplateType::MFI:
        case TemplateType::MFI_STOP:
            return { UnitType::M_UNIT, UnitType::F_UNIT, UnitType::I_UNIT };
            
        case TemplateType::MMF:
        case TemplateType::MMF_STOP:
            return { UnitType::M_UNIT, UnitType::M_UNIT, UnitType::F_UNIT };
            
        case TemplateType::MIB:
        case TemplateType::MIB_STOP:
            return { UnitType::M_UNIT, UnitType::I_UNIT, UnitType::B_UNIT };
            
        case TemplateType::MBB:
        case TemplateType::MBB_STOP:
            return { UnitType::M_UNIT, UnitType::B_UNIT, UnitType::B_UNIT };
            
        case TemplateType::BBB:
        case TemplateType::BBB_STOP:
            return { UnitType::B_UNIT, UnitType::B_UNIT, UnitType::B_UNIT };
            
        case TemplateType::MMB:
        case TemplateType::MMB_STOP:
            return { UnitType::M_UNIT, UnitType::M_UNIT, UnitType::B_UNIT };
            
        case TemplateType::MFB:
        case TemplateType::MFB_STOP:
            return { UnitType::M_UNIT, UnitType::F_UNIT, UnitType::B_UNIT };
            
        default:
            // Unknown template, return 3 invalid units
            return { UnitType::INVALID, UnitType::INVALID, UnitType::INVALID };
    }
}

InstructionEx InstructionDecoder::DecodeNop(uint64_t rawBits) const {
    InstructionEx insn(InstructionType::NOP, UnitType::I_UNIT);
    return insn;
}

InstructionEx InstructionDecoder::DecodeMov(uint64_t rawBits, UnitType unit) const {
    // Simplified MOV decoding
    InstructionEx insn(InstructionType::MOV_GR, unit);
    
    // Extract operands (this is highly simplified)
    uint8_t dst = (rawBits >> 6) & 0x7F;
    uint8_t src1 = (rawBits >> 13) & 0x7F;
    
    insn.SetOperands(dst, src1);
    return insn;
}

// ============================================================================
// NEW: Binary Instruction Decoder Integration
// ============================================================================

#include "ia64_formats.h"
#include "ia64_opcodes.h"
#include "ia64_decoders.h"

uint8_t InstructionDecoder::ExtractMajorOpcode(uint64_t slotBits) const {
    // Major opcode is in bits [37:40] (4 bits)
    return static_cast<uint8_t>((slotBits >> 37) & 0x0F);
}

bool InstructionDecoder::IsMLXTemplate(uint8_t template_field) const {
    return (template_field == 0x04 || template_field == 0x05);
}

InstructionEx InstructionDecoder::DecodeSlot(uint64_t slotBits, UnitType unitType, uint64_t ip) const {
    InstructionEx result;
    
    // Extract major opcode
    uint8_t major = ExtractMajorOpcode(slotBits);
    const uint8_t x3 = static_cast<uint8_t>((slotBits >> 33) & 0x7);
    const uint8_t x6 = static_cast<uint8_t>((slotBits >> 27) & 0x3F);

    auto decodeAlloc = [&]() -> bool {
        // IA-64 alloc uses M34: major opcode 1 with x3=6.
        if (!(major == 0x1 && x3 == 0x6)) {
            return false;
        }

        const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
        const uint8_t sof = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
        const uint8_t sol = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
        const uint8_t sor = static_cast<uint8_t>((slotBits >> 27) & 0x0F);
        result = InstructionEx(InstructionType::ALLOC, unitType);
        result.SetOperands(r1, 0, 0);
        result.SetImmediate(sof | (static_cast<uint64_t>(sol) << 7) |
                            (static_cast<uint64_t>(sor) << 14));
        result.SetRawBits(slotBits);
        return true;
    };
    
    // Route to appropriate decoder based on unit type and major opcode
    switch (unitType) {
        case UnitType::M_UNIT:
            if (decodeAlloc()) {
                return result;
            }

            // M15 mov.m ar3=imm8 uses the M0 x4=8, x2=2 encoding.  The
            // immediate is split across bits 13:19 and bit 36; recognize it
            // before the ordinary M0 nop/system forms.
            if (major == 0x0 && x3 == 0x0 &&
                ((slotBits >> 27) & 0x0F) == 0x8 &&
                ((slotBits >> 31) & 0x03) == 0x2) {
                const uint8_t ar3 = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
                const uint8_t immLow7 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                const uint8_t immSign = static_cast<uint8_t>((slotBits >> 36) & 0x1);
                const uint8_t imm8 = static_cast<uint8_t>(immLow7 | (immSign << 7));
                result = InstructionEx(InstructionType::MOV_TO_AR, UnitType::M_UNIT);
                result.SetOperands(ar3, 0, 0);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetImmediate(static_cast<uint64_t>(static_cast<int64_t>(
                    SignExtend(imm8, 8))));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && x6 == 0x01) {
                result = InstructionEx(InstructionType::NOP, UnitType::M_UNIT);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && (x6 == 0x2A || x6 == 0x32)) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint8_t r2 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                const uint8_t ar3 = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
                result = InstructionEx(x6 == 0x2A ? InstructionType::MOV_TO_AR
                                                   : InstructionType::MOV_FROM_AR,
                                       UnitType::M_UNIT);
                if (x6 == 0x2A) {
                    result.SetOperands(ar3, r2, 0);
                } else {
                    result.SetOperands(r1, ar3, 0);
                }
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && (x3 == 0x4 || x3 == 0x5)) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint32_t imm20b = static_cast<uint32_t>((slotBits >> 13) & 0xFFFFF);
                const uint32_t sign = static_cast<uint32_t>((slotBits >> 36) & 0x1);
                const uint32_t imm21 = (sign << 20) | imm20b;
                const int64_t offset = SignExtend(imm21, 21) * 16;
                result = InstructionEx(x3 == 0x4 ? InstructionType::CHK_A_NC
                                                 : InstructionType::CHK_A_CLR,
                                       UnitType::M_UNIT);
                result.SetOperands(r1, 0, 0);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetBranchTarget(static_cast<uint64_t>(static_cast<int64_t>(ip) + offset));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x1 && x3 == 0x0 && (x6 == 0x2A || x6 == 0x22)) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint8_t r2 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                const uint8_t ar3 = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
                result = InstructionEx(x6 == 0x2A ? InstructionType::MOV_TO_AR
                                                   : InstructionType::MOV_FROM_AR,
                                       UnitType::M_UNIT);
                if (x6 == 0x2A) {
                    result.SetOperands(ar3, r2, 0);
                } else {
                    result.SetOperands(r1, ar3, 0);
                }
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            // M-unit can execute M-type (memory) or A-type (ALU) instructions
            // Major opcodes for M-type: 0x4-0x7 (primary), also 0x0-0x3 for some forms
            if (major >= 0x0 && major <= 0x7) {
                // M-type: Load/Store operations
                formats::MFormat mfmt;
                if (decoder::MTypeDecoder::decode(slotBits, mfmt)) {
                    if (decoder::MTypeDecoder::toInstruction(mfmt, result)) {
                        result.SetRawBits(slotBits);
                        return result;
                    }
                }
            }
            // Try A-type for M-unit ALU operations
            // Major opcodes: 0x8-0xF can appear in M-unit
            if (major >= 0x8 && major <= 0xF) {
                formats::AFormat afmt;
                if (decoder::ATypeDecoder::decode(slotBits, afmt)) {
                    if (decoder::ATypeDecoder::toInstruction(afmt, result)) {
                        result.SetRawBits(slotBits);
                        return result;
                    }
                }
            }
            break;
            
        case UnitType::I_UNIT:
            if (decodeAlloc()) {
                return result;
            }

            // I19 break.i shares major/x3 with nop.i, but uses x6=0.  Decode
            // it before the I18 nop/hint family so its split imm21 field and
            // qualifying predicate reach the architectural break-fault path.
            if (major == 0x0 && x3 == 0x0 && x6 == 0x00) {
                const uint64_t immediate =
                    ((slotBits >> 6) & 0xFFFFFULL) |
                    (((slotBits >> 36) & 0x1ULL) << 20);
                result = InstructionEx(InstructionType::BREAK, UnitType::I_UNIT);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetImmediate(immediate);
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && x6 == 0x01) {
                result = InstructionEx(InstructionType::NOP, UnitType::I_UNIT);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x2 && x3 == 0x0 && x6 == 0x00 &&
                ((slotBits >> 6) & 0x1FFFFF) == 0) {
                result = InstructionEx(InstructionType::NOP, UnitType::I_UNIT);
                result.SetRawBits(slotBits);
                return result;
            }

            // I23: mov pr = r2, mask17.  Binutils encodes this family with
            // major=0 and x3=3; x6 is not a fixed sub-opcode because the
            // dispersed mask immediate occupies those bits.  Requiring a
            // particular x6 value only recognizes one coincidental mask.
            if (major == 0x0 && x3 == 0x3) {
                const uint8_t mask7a = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint8_t r2 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                const uint16_t mask8c = static_cast<uint16_t>((slotBits >> 24) & 0xFF);
                const uint16_t sign = static_cast<uint16_t>((slotBits >> 36) & 0x1);
                const uint16_t imm16 = static_cast<uint16_t>(mask7a | (mask8c << 7) | (sign << 15));
                const uint64_t mask17 = static_cast<uint64_t>(static_cast<int64_t>(SignExtend(static_cast<uint64_t>(imm16) << 1, 17)));

                result = InstructionEx(InstructionType::MOV_TO_PR, UnitType::I_UNIT);
                result.SetOperands(0, r2, 0);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetImmediate(mask17);
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x2 && x6 == 0x00) {
                result = InstructionEx(InstructionType::MOV_TO_PR_ROT, UnitType::I_UNIT);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetImmediate(DecodeMovPrRotImmediate(slotBits));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && x6 == 0x31) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint8_t b2 = static_cast<uint8_t>((slotBits >> 13) & 0x7);
                result = InstructionEx(InstructionType::MOV_FROM_BR, UnitType::I_UNIT);
                result.SetOperands(r1, b2, 0);
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && x6 == 0x30) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                result = InstructionEx(InstructionType::MOV_FROM_IP, UnitType::I_UNIT);
                result.SetOperands(r1, 0, 0);
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && x6 == 0x33) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                result = InstructionEx(InstructionType::MOV_FROM_PR, UnitType::I_UNIT);
                result.SetOperands(r1, 0, 0);
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x7 && x6 == 0x00) {
                const uint8_t b1 = static_cast<uint8_t>((slotBits >> 6) & 0x7);
                const uint8_t r2 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                result = InstructionEx(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
                result.SetOperands(b1, r2, 0);
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && x6 == 0x0A) {
                // mov.i ar3 = imm8: IMM8 is split between slot bits 13-19
                // and bit 36, and is a signed two's-complement immediate.
                const uint8_t ar3 = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
                const uint8_t immLow7 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                const uint8_t immSign = static_cast<uint8_t>((slotBits >> 36) & 0x1);
                const uint8_t imm8 = static_cast<uint8_t>(immLow7 | (immSign << 7));

                result = InstructionEx(InstructionType::MOV_TO_AR, UnitType::I_UNIT);
                result.SetOperands(ar3, 0, 0);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetImmediate(static_cast<uint64_t>(static_cast<int64_t>(
                    SignExtend(imm8, 8))));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x0 && (x6 == 0x2A || x6 == 0x32)) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint8_t r2 = static_cast<uint8_t>((slotBits >> 13) & 0x7F);
                const uint8_t ar3 = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
                result = InstructionEx(x6 == 0x32 ? InstructionType::MOV_FROM_AR
                                                   : InstructionType::MOV_TO_AR,
                                       UnitType::I_UNIT);
                if (x6 == 0x32) {
                    result.SetOperands(r1, ar3, 0);
                } else {
                    result.SetOperands(ar3, r2, 0);
                }
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            if (major == 0x0 && x3 == 0x2 && x6 == 0x38) {
                const uint8_t r1 = static_cast<uint8_t>((slotBits >> 6) & 0x7F);
                const uint8_t ar3 = static_cast<uint8_t>((slotBits >> 20) & 0x7F);
                result = InstructionEx(InstructionType::MOV_FROM_AR, UnitType::I_UNIT);
                result.SetOperands(r1, ar3, 0);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            // I-unit can execute A-type (ALU) or I-type (non-ALU integer) instructions
            // Try A-type first for ALU operations (major 0x8-0xF)
            if (major >= 0x8 && major <= 0xF) {
                // A-type: Integer ALU operations
                formats::AFormat afmt;
                if (decoder::ATypeDecoder::decode(slotBits, afmt)) {
                    if (decoder::ATypeDecoder::toInstruction(afmt, result)) {
                        result.SetRawBits(slotBits);
                        return result;
                    }
                }
            }
            
            // Try I-type for non-ALU integer operations (major 0x0, 0x5, 0x7, and others)
            if (major >= 0x0 && major <= 0x7) {
                // I-type: Shifts, deposits, extends, ALLOC
                formats::IFormat ifmt;
                if (decoder::ITypeDecoder::decode(slotBits, ifmt)) {
                    if (decoder::ITypeDecoder::toInstruction(ifmt, result)) {
                        result.SetRawBits(slotBits);
                        return result;
                    }
                }
            }
            break;
            
        case UnitType::B_UNIT:
            if (major == 0x2 && x3 == 0x0 && x6 == 0x00 &&
                ((slotBits >> 6) & 0x1FFFFF) == 0) {
                result = InstructionEx(InstructionType::NOP, UnitType::B_UNIT);
                result.SetRawBits(slotBits);
                return result;
            }

            // B7 branch-predict hints are architecturally no-ops.  They are
            // not covered by the functional branch decoder, whose formats
            // are limited to branch control transfers.
            if (major == 0x7) {
                result = InstructionEx(InstructionType::BRP, UnitType::B_UNIT);
                result.SetRawBits(slotBits);
                return result;
            }

            // B-unit executes branch instructions
            // Major opcodes: 0x0, 0x4, 0x5 for various branch types
            if (major >= 0x0 && major <= 0x5) {
                formats::BFormat bfmt;
                if (decoder::BTypeDecoder::decode(slotBits, bfmt, ip)) {
                    if (decoder::BTypeDecoder::toInstruction(bfmt, result)) {
                        result.SetRawBits(slotBits);
                        return result;
                    }
                }
            }
            break;
            
        case UnitType::F_UNIT:
            if (major == 0x0 && x3 == 0x0 && (x6 == 0x00 || x6 == 0x01)) {
                result = InstructionEx(InstructionType::NOP, UnitType::F_UNIT);
                result.SetPredicate(static_cast<uint8_t>(slotBits & 0x3F));
                result.SetRawBits(slotBits);
                return result;
            }

            // F-unit for floating-point operations
            result = decoder::FTypeDecoder::decode(slotBits);
            result.SetRawBits(slotBits);
            return result;
            
        case UnitType::L_UNIT:
            // L-unit is handled specially in DecodeBundle for MOVL
            // Standalone L-unit is rare but could be NOP
            result = InstructionEx(InstructionType::NOP, UnitType::L_UNIT);
            result.SetRawBits(slotBits);
            return result;
            
        case UnitType::X_UNIT:
            // X-unit for extended instructions and MOVL X-portion
            result = decoder::XTypeDecoder::decode(slotBits);
            result.SetRawBits(slotBits);
            return result;
            
        default:
            break;
    }
    
    // If no decoder matched, return UNKNOWN with raw bits preserved
    result = InstructionEx(InstructionType::UNKNOWN, unitType);
    result.SetRawBits(slotBits);
    return result;
}

} // namespace ia64
