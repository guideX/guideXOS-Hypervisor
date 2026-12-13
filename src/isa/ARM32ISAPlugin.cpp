#include "ARM32ISAPlugin.h"
#include "IMemory.h"

#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace ia64 {
namespace {

constexpr uint8_t kConditionEQ = 0x0;
constexpr uint8_t kConditionNE = 0x1;
constexpr uint8_t kConditionCS = 0x2;
constexpr uint8_t kConditionCC = 0x3;
constexpr uint8_t kConditionMI = 0x4;
constexpr uint8_t kConditionPL = 0x5;
constexpr uint8_t kConditionVS = 0x6;
constexpr uint8_t kConditionVC = 0x7;
constexpr uint8_t kConditionHI = 0x8;
constexpr uint8_t kConditionLS = 0x9;
constexpr uint8_t kConditionGE = 0xA;
constexpr uint8_t kConditionLT = 0xB;
constexpr uint8_t kConditionGT = 0xC;
constexpr uint8_t kConditionLE = 0xD;
constexpr uint8_t kConditionAL = 0xE;

uint32_t readLE32(const uint8_t* bytes) {
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) |
           (static_cast<uint32_t>(bytes[3]) << 24);
}

void writeLE32(uint8_t* bytes, uint32_t value) {
    bytes[0] = static_cast<uint8_t>(value);
    bytes[1] = static_cast<uint8_t>(value >> 8);
    bytes[2] = static_cast<uint8_t>(value >> 16);
    bytes[3] = static_cast<uint8_t>(value >> 24);
}

} // namespace

ARM32ISAState::ARM32ISAState() {
    reset();
}

void ARM32ISAState::reset() {
    registers_.fill(0);
    // Deterministic ARMv7-A reset profile: A32, little-endian, SVC mode,
    // asynchronous abort and IRQ/FIQ masks set.  No banked mode state exists.
    cpsr_ = 0x000001D3U;
}

bool ARM32ISAState::validCPSR(uint32_t value) {
    // ARM32-1 implements A32 only and has no mode banking.  Keep the profile
    // in SVC mode and reject T32 or a request to select unimplemented banks.
    return (value & kCpsrT) == 0 && (value & kCpsrModeMask) == kModeSupervisor;
}

uint32_t ARM32ISAState::readRegister(size_t index) const {
    if (index >= kRegisterCount) {
        throw std::out_of_range("ARM32 register index out of range");
    }
    return registers_[index];
}

void ARM32ISAState::writeRegister(size_t index, uint32_t value) {
    if (index >= kRegisterCount) {
        throw std::out_of_range("ARM32 register index out of range");
    }
    if (index == 15) {
        setPC(value);
        return;
    }
    registers_[index] = value;
}

void ARM32ISAState::setPC(uint32_t value) {
    if ((value & 3U) != 0) {
        throw std::invalid_argument("A32 PC must be four-byte aligned");
    }
    registers_[15] = value;
}

void ARM32ISAState::setCPSR(uint32_t value) {
    if (!validCPSR(value)) {
        throw std::invalid_argument("ARM32-1 CPSR must remain in A32 SVC mode");
    }
    cpsr_ = value;
}

std::unique_ptr<ISAState> ARM32ISAState::clone() const {
    return std::make_unique<ARM32ISAState>(*this);
}

void ARM32ISAState::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) {
        throw std::invalid_argument("ARM32 serialization buffer is null");
    }
    buffer[0] = 'G'; buffer[1] = 'X'; buffer[2] = 'A'; buffer[3] = 'R';
    buffer[4] = 1; buffer[5] = 0; // version 1
    buffer[6] = 68; buffer[7] = 0; // payload size in bytes
    for (size_t i = 0; i < registers_.size(); ++i) {
        writeLE32(buffer + 8 + i * 4, registers_[i]);
    }
    writeLE32(buffer + 72, cpsr_);
}

void ARM32ISAState::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) {
        throw std::invalid_argument("ARM32 serialization buffer is null");
    }
    if (buffer[0] != 'G' || buffer[1] != 'X' || buffer[2] != 'A' || buffer[3] != 'R' ||
        buffer[4] != 1 || buffer[5] != 0 || buffer[6] != 68 || buffer[7] != 0) {
        throw std::invalid_argument("Unsupported ARM32 architectural state format");
    }
    std::array<uint32_t, kRegisterCount> restored{};
    for (size_t i = 0; i < restored.size(); ++i) {
        restored[i] = readLE32(buffer + 8 + i * 4);
    }
    const uint32_t restoredCpsr = readLE32(buffer + 72);
    if ((restored[15] & 3U) != 0 || !validCPSR(restoredCpsr)) {
        throw std::invalid_argument("ARM32 state violates the A32 SVC profile");
    }
    registers_ = restored;
    cpsr_ = restoredCpsr;
}

std::string ARM32ISAState::toString() const {
    std::ostringstream out;
    out << "ARM32 A32 state PC=0x" << std::hex << std::setw(8) << std::setfill('0')
        << registers_[15] << " CPSR=0x" << std::setw(8) << cpsr_;
    for (size_t i = 0; i < 15; ++i) {
        out << "\nR" << std::dec << i << "=0x" << std::hex << std::setw(8)
            << registers_[i];
    }
    return out.str();
}

ARM32ISAPlugin::ARM32ISAPlugin() = default;

std::string ARM32ISAPlugin::getName() const { return "ARM32"; }
std::string ARM32ISAPlugin::getVersion() const { return "ARMv7-A A32 subset 1"; }

void ARM32ISAPlugin::reset() {
    state_.reset();
    decoded_ = DecodedInstruction{};
    decodedValid_ = false;
}

void ARM32ISAPlugin::setState(const ISAState& state) {
    const auto* armState = dynamic_cast<const ARM32ISAState*>(&state);
    if (armState == nullptr) {
        throw std::invalid_argument("Cannot assign non-ARM32 state to ARM32 plugin");
    }
    state_ = *armState;
    decodedValid_ = false;
}

void ARM32ISAPlugin::setPC(uint64_t pc) {
    if (pc > UINT32_MAX) {
        throw std::out_of_range("ARM32 PC exceeds 32-bit address space");
    }
    state_.setPC(static_cast<uint32_t>(pc));
    decodedValid_ = false;
}

std::vector<uint8_t> ARM32ISAPlugin::serialize_state() const {
    std::vector<uint8_t> result(state_.getStateSize());
    state_.serialize(result.data());
    return result;
}

bool ARM32ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (data.size() != state_.getStateSize()) {
        return false;
    }
    ARM32ISAState restored;
    try {
        restored.deserialize(data.data());
    } catch (const std::exception&) {
        return false;
    }
    state_ = restored;
    decodedValid_ = false;
    return true;
}

std::string ARM32ISAPlugin::dumpState() const { return state_.toString(); }

bool ARM32ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "A32" || feature == "ARM32-1" ||
           feature == "ARMv7-A-data-processing-subset";
}

uint32_t ARM32ISAPlugin::rotateRight(uint32_t value, unsigned amount) {
    amount &= 31U;
    return amount == 0 ? value : (value >> amount) | (value << (32U - amount));
}

ARM32ISAPlugin::FetchResult ARM32ISAPlugin::fetchInstruction(IMemory& memory,
                                                              uint64_t address) {
    FetchResult result;
    if (address > UINT32_MAX) {
        result.error = "instruction address exceeds ARM32 address space";
        return result;
    }
    if ((address & 3U) != 0) {
        result.error = "misaligned A32 instruction address";
        return result;
    }
    const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
    if (address > totalSize || totalSize - address < 4) {
        result.error = "A32 instruction fetch is outside guest memory";
        return result;
    }
    uint8_t bytes[4]{};
    try {
        memory.Read(address, bytes, sizeof(bytes));
    } catch (const std::exception& error) {
        result.error = std::string("A32 instruction fetch failed: ") + error.what();
        return result;
    } catch (...) {
        result.error = "A32 instruction fetch failed";
        return result;
    }
    result.ok = true;
    result.word = readLE32(bytes);
    return result;
}

bool ARM32ISAPlugin::decodeInstruction(uint32_t raw, uint32_t address,
                                       DecodedInstruction& decoded,
                                       std::string& error) {
    const uint8_t condition = static_cast<uint8_t>(raw >> 28);
    if (condition == 0xFU) {
        error = "condition 0xF is unsupported in ARM32-1";
        return false;
    }
    if (((raw >> 26) & 3U) != 0) {
        error = "instruction is outside A32 data-processing class";
        return false;
    }

    const uint8_t opcode = static_cast<uint8_t>((raw >> 21) & 0xFU);
    Operation operation;
    switch (opcode) {
        case 0xD: operation = Operation::MOV; break;
        case 0x4: operation = Operation::ADD; break;
        case 0x2: operation = Operation::SUB; break;
        case 0xA: operation = Operation::CMP; break;
        case 0x0: operation = Operation::AND; break;
        case 0xC: operation = Operation::ORR; break;
        case 0x1: operation = Operation::EOR; break;
        default:
            error = "unsupported A32 data-processing opcode";
            return false;
    }

    const bool immediateOperand = ((raw >> 25) & 1U) != 0;
    const bool setFlags = ((raw >> 20) & 1U) != 0;
    const uint8_t rn = static_cast<uint8_t>((raw >> 16) & 0xFU);
    const uint8_t rd = static_cast<uint8_t>((raw >> 12) & 0xFU);
    const uint8_t rm = static_cast<uint8_t>(raw & 0xFU);
    if (rd == 15) {
        error = "writes to R15 require branch or exception-return semantics";
        return false;
    }
    if (operation == Operation::MOV && rn != 0) {
        error = "MOV requires the reserved Rn field to be zero";
        return false;
    }
    if (operation == Operation::CMP && (!setFlags || rd != 0)) {
        error = "CMP requires S=1 and the reserved Rd field to be zero";
        return false;
    }

    decoded = DecodedInstruction{};
    decoded.raw = raw;
    decoded.address = address;
    decoded.operation = operation;
    decoded.condition = condition;
    decoded.rn = rn;
    decoded.rd = rd;
    decoded.rm = rm;
    decoded.immediateOperand = immediateOperand;
    decoded.setFlags = operation == Operation::CMP || setFlags;

    if (immediateOperand) {
        const uint32_t imm8 = raw & 0xFFU;
        const unsigned rotation = ((raw >> 8) & 0xFU) * 2U;
        decoded.immediate = rotateRight(imm8, rotation);
        decoded.immediateCarryValid = rotation != 0;
        decoded.immediateCarry = (decoded.immediate & 0x80000000U) != 0;
    } else {
        // ARM32-1 supports only an unshifted Rm.  This explicitly excludes
        // all barrel-shifter and register-specified shift encodings.
        if ((raw & 0xFF0U) != 0) {
            error = "only unshifted register operands are supported";
            return false;
        }
    }
    return true;
}

const char* ARM32ISAPlugin::operationName(Operation operation) {
    switch (operation) {
        case Operation::MOV: return "MOV";
        case Operation::ADD: return "ADD";
        case Operation::SUB: return "SUB";
        case Operation::CMP: return "CMP";
        case Operation::AND: return "AND";
        case Operation::ORR: return "ORR";
        case Operation::EOR: return "EOR";
    }
    return "?";
}

std::string ARM32ISAPlugin::formatDisassembly(const DecodedInstruction& decoded) {
    static const char* conditions[] = {
        "EQ", "NE", "CS", "CC", "MI", "PL", "VS", "VC",
        "HI", "LS", "GE", "LT", "GT", "LE", "", "NV"
    };
    std::ostringstream out;
    out << operationName(decoded.operation) << conditions[decoded.condition];
    if (decoded.operation != Operation::CMP && decoded.setFlags) out << 'S';
    out << " R" << static_cast<unsigned>(decoded.rd);
    if (decoded.operation != Operation::MOV) {
        out << ", R" << static_cast<unsigned>(decoded.rn);
    }
    if (decoded.immediateOperand) {
        out << ", #0x" << std::hex << decoded.immediate;
    } else {
        out << ", R" << std::dec << static_cast<unsigned>(decoded.rm);
    }
    return out.str();
}

ISADecodeResult ARM32ISAPlugin::decode(IMemory& memory) {
    decodedValid_ = false;
    ISADecodeResult result;
    const uint32_t address = state_.getPC();
    result.instructionAddress = address;
    result.instructionLength = 4;
    const FetchResult fetched = fetchInstruction(memory, address);
    if (!fetched.ok) {
        result.disassembly = "FETCH ERROR: " + fetched.error;
        return result;
    }
    std::string error;
    if (!decodeInstruction(fetched.word, address, decoded_, error)) {
        std::ostringstream out;
        out << "UNSUPPORTED 0x" << std::hex << std::setw(8) << std::setfill('0')
            << fetched.word << ": " << error;
        result.disassembly = out.str();
        return result;
    }
    decodedValid_ = true;
    result.valid = true;
    result.internalData = &decoded_;
    result.disassembly = formatDisassembly(decoded_);
    return result;
}

size_t ARM32ISAPlugin::getInstructionLength(IMemory& memory, uint64_t address) {
    return fetchInstruction(memory, address).ok ? 4 : 0;
}

bool ARM32ISAPlugin::conditionPassed(uint8_t condition, const ARM32ISAState& state) {
    const bool n = state.flagN();
    const bool z = state.flagZ();
    const bool c = state.flagC();
    const bool v = state.flagV();
    switch (condition) {
        case kConditionEQ: return z;
        case kConditionNE: return !z;
        case kConditionCS: return c;
        case kConditionCC: return !c;
        case kConditionMI: return n;
        case kConditionPL: return !n;
        case kConditionVS: return v;
        case kConditionVC: return !v;
        case kConditionHI: return c && !z;
        case kConditionLS: return !c || z;
        case kConditionGE: return n == v;
        case kConditionLT: return n != v;
        case kConditionGT: return !z && n == v;
        case kConditionLE: return z || n != v;
        case kConditionAL: return true;
        default: return false;
    }
}

uint32_t ARM32ISAPlugin::readOperandRegister(const ARM32ISAState& state,
                                             uint8_t index,
                                             uint32_t instructionAddress) {
    return index == 15 ? instructionAddress + 8U : state.readRegister(index);
}

void ARM32ISAPlugin::updateNZ(uint32_t result) {
    uint32_t cpsr = state_.getCPSR() & ~(ARM32ISAState::kCpsrN | ARM32ISAState::kCpsrZ);
    if ((result & 0x80000000U) != 0) cpsr |= ARM32ISAState::kCpsrN;
    if (result == 0) cpsr |= ARM32ISAState::kCpsrZ;
    state_.setCPSR(cpsr);
}

void ARM32ISAPlugin::updateArithmeticFlags(uint32_t left, uint32_t right,
                                            uint32_t result, bool subtraction,
                                            bool carry) {
    uint32_t cpsr = state_.getCPSR() & ~(ARM32ISAState::kCpsrN |
                                          ARM32ISAState::kCpsrZ |
                                          ARM32ISAState::kCpsrC |
                                          ARM32ISAState::kCpsrV);
    if ((result & 0x80000000U) != 0) cpsr |= ARM32ISAState::kCpsrN;
    if (result == 0) cpsr |= ARM32ISAState::kCpsrZ;
    if (carry) cpsr |= ARM32ISAState::kCpsrC;
    const bool overflow = subtraction
        ? (((left ^ right) & (left ^ result) & 0x80000000U) != 0)
        : (((~(left ^ right)) & (left ^ result) & 0x80000000U) != 0);
    if (overflow) cpsr |= ARM32ISAState::kCpsrV;
    state_.setCPSR(cpsr);
}

void ARM32ISAPlugin::advancePC(uint32_t instructionAddress) {
    state_.setPC(instructionAddress + 4U);
}

ISAExecutionResult ARM32ISAPlugin::execute(IMemory&, const ISADecodeResult& decodeResult) {
    if (!decodeResult.valid || decodeResult.internalData != &decoded_ || !decodedValid_ ||
        decodeResult.instructionLength != 4 || decodeResult.instructionAddress != state_.getPC() ||
        decoded_.address != state_.getPC()) {
        return ISAExecutionResult::EXCEPTION;
    }
    decodedValid_ = false;
    if (!conditionPassed(decoded_.condition, state_)) {
        advancePC(decoded_.address);
        return ISAExecutionResult::CONTINUE;
    }

    const uint32_t left = decoded_.operation == Operation::MOV ? 0 :
        readOperandRegister(state_, decoded_.rn, decoded_.address);
    const uint32_t right = decoded_.immediateOperand ? decoded_.immediate :
        readOperandRegister(state_, decoded_.rm, decoded_.address);
    uint32_t result = 0;
    bool arithmetic = false;
    bool subtraction = false;
    bool carry = false;
    switch (decoded_.operation) {
        case Operation::MOV: result = right; break;
        case Operation::ADD:
            arithmetic = true;
            result = left + right;
            carry = (static_cast<uint64_t>(left) + right) > UINT32_MAX;
            break;
        case Operation::SUB:
        case Operation::CMP:
            arithmetic = true;
            subtraction = true;
            result = left - right;
            carry = left >= right; // ARM C means no borrow for subtraction.
            break;
        case Operation::AND: result = left & right; break;
        case Operation::ORR: result = left | right; break;
        case Operation::EOR: result = left ^ right; break;
    }

    if (decoded_.operation != Operation::CMP) {
        state_.writeRegister(decoded_.rd, result);
    }
    if (decoded_.setFlags) {
        if (arithmetic) {
            updateArithmeticFlags(left, right, result, subtraction, carry);
        } else {
            updateNZ(result);
            if (decoded_.immediateCarryValid) {
                uint32_t cpsr = state_.getCPSR() & ~ARM32ISAState::kCpsrC;
                if (decoded_.immediateCarry) cpsr |= ARM32ISAState::kCpsrC;
                state_.setCPSR(cpsr);
            }
        }
    }
    advancePC(decoded_.address);
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult ARM32ISAPlugin::step(IMemory& memory) {
    const ISADecodeResult decoded = decode(memory);
    if (!decoded.valid) return ISAExecutionResult::EXCEPTION;
    return execute(memory, decoded);
}

std::string ARM32ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    const FetchResult fetched = fetchInstruction(memory, address);
    if (!fetched.ok) return "<" + fetched.error + ">";
    DecodedInstruction decoded;
    std::string error;
    if (!decodeInstruction(fetched.word, static_cast<uint32_t>(address), decoded, error)) {
        return "<UNSUPPORTED: " + error + ">";
    }
    return formatDisassembly(decoded);
}

} // namespace ia64
