#include "loongarch64.h"
#include "PageFault.h"

#include <array>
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

// Patterns are sourced from the GNU LoongArch opcode tables. They are used
// only to classify known neighboring instruction families as unsupported.
constexpr std::array<OpcodePattern, 35> kKnownRegisterOperations{{
    {0x00120000u, kRegisterRegisterMask}, // slt
    {0x00128000u, kRegisterRegisterMask}, // sltu
    {0x00130000u, kRegisterRegisterMask}, // maskeqz
    {0x00138000u, kRegisterRegisterMask}, // masknez
    {0x00140000u, kRegisterRegisterMask}, // nor
    {0x00148000u, kRegisterRegisterMask}, // and
    {0x00150000u, kRegisterRegisterMask}, // or
    {0x00158000u, kRegisterRegisterMask}, // xor
    {0x00160000u, kRegisterRegisterMask}, // orn
    {0x00168000u, kRegisterRegisterMask}, // andn
    {0x00170000u, kRegisterRegisterMask}, // sll.w
    {0x00178000u, kRegisterRegisterMask}, // srl.w
    {0x00180000u, kRegisterRegisterMask}, // sra.w
    {0x00188000u, kRegisterRegisterMask}, // sll.d
    {0x00190000u, kRegisterRegisterMask}, // srl.d
    {0x00198000u, kRegisterRegisterMask}, // sra.d
    {0x001b0000u, kRegisterRegisterMask}, // rotr.w
    {0x001b8000u, kRegisterRegisterMask}, // rotr.d
    {0x001c0000u, kRegisterRegisterMask}, // mul.w
    {0x001c8000u, kRegisterRegisterMask}, // mulh.w
    {0x001d0000u, kRegisterRegisterMask}, // mulh.wu
    {0x001d8000u, kRegisterRegisterMask}, // mul.d
    {0x001e0000u, kRegisterRegisterMask}, // mulh.d
    {0x001e8000u, kRegisterRegisterMask}, // mulh.du
    {0x001f0000u, kRegisterRegisterMask}, // mulw.d.w
    {0x001f8000u, kRegisterRegisterMask}, // mulw.d.wu
    {0x00200000u, kRegisterRegisterMask}, // div.w
    {0x00208000u, kRegisterRegisterMask}, // mod.w
    {0x00210000u, kRegisterRegisterMask}, // div.wu
    {0x00218000u, kRegisterRegisterMask}, // mod.wu
    {0x00220000u, kRegisterRegisterMask}, // div.d
    {0x00228000u, kRegisterRegisterMask}, // mod.d
    {0x00230000u, kRegisterRegisterMask}, // div.du
    {0x00238000u, kRegisterRegisterMask}, // mod.du
    {0x00240000u, kRegisterRegisterMask}  // crc.w.b.w
}};

constexpr std::array<OpcodePattern, 7> kKnownImmediateOperations{{
    {0x02000000u, kImmediateMask}, // slti
    {0x02400000u, kImmediateMask}, // sltui
    {0x03000000u, kImmediateMask}, // lu52i.d
    {0x03400000u, kImmediateMask}, // andi
    {0x03800000u, kImmediateMask}, // ori
    {0x03c00000u, kImmediateMask}, // xori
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

DecodeResult decodeInstruction(uint32_t rawWord) {
    DecodedInstruction instruction;
    instruction.rawWord = rawWord;
    instruction.rd = static_cast<uint8_t>(rawWord & 0x1fu);
    instruction.rj = static_cast<uint8_t>((rawWord >> 5) & 0x1fu);
    instruction.rk = static_cast<uint8_t>((rawWord >> 10) & 0x1fu);
    instruction.length = static_cast<uint8_t>(kInstructionSize);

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

    switch (currentInstruction_.id) {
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
