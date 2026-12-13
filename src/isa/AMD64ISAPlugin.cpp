#include "AMD64ISAPlugin.h"

#include "IMemory.h"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace ia64 {
namespace {

constexpr uint64_t kReservedRflagsMask = (1ULL << 3) | (1ULL << 5) | (1ULL << 15);
constexpr uint64_t kDefinedRflagsMask = (1ULL << 22) - 1;

uint64_t widthMask(unsigned width) {
    switch (width) {
        case 8: return 0xFFULL;
        case 16: return 0xFFFFULL;
        case 32: return 0xFFFFFFFFULL;
        case 64: return std::numeric_limits<uint64_t>::max();
        default: throw std::invalid_argument("unsupported AMD64 register width");
    }
}

bool evenParity(uint8_t value) {
    value ^= static_cast<uint8_t>(value >> 4);
    value &= 0x0F;
    return ((0x9669U >> value) & 1U) != 0;
}

std::string registerName(unsigned index, unsigned width, bool highByte = false) {
    static constexpr const char* r64[] = {
        "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
        "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    static constexpr const char* r32[] = {
        "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
        "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d"};
    static constexpr const char* r16[] = {
        "ax", "cx", "dx", "bx", "sp", "bp", "si", "di",
        "r8w", "r9w", "r10w", "r11w", "r12w", "r13w", "r14w", "r15w"};
    static constexpr const char* r8[] = {
        "al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil",
        "r8b", "r9b", "r10b", "r11b", "r12b", "r13b", "r14b", "r15b"};
    static constexpr const char* high8[] = {"ah", "ch", "dh", "bh"};
    if (index >= AMD64State::kRegisterCount) return "<invalid-register>";
    if (width == 8 && highByte) {
        return index < 4 ? high8[index] : "<invalid-high-byte>";
    }
    switch (width) {
        case 8: return r8[index];
        case 16: return r16[index];
        case 32: return r32[index];
        case 64: return r64[index];
        default: return "<invalid-width>";
    }
}

std::string formatImmediate(uint64_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::uppercase << value;
    return output.str();
}

void setFlag(uint64_t& flags, uint64_t bit, bool value) {
    if (value) flags |= bit;
    else flags &= ~bit;
}

void updateArithmeticFlags(AMD64State& state,
                           AMD64DecodedInstruction::Operation operation,
                           unsigned width,
                           uint64_t lhs,
                           uint64_t rhs,
                           uint64_t result) {
    const uint64_t mask = widthMask(width);
    const uint64_t sign = 1ULL << (width - 1);
    lhs &= mask;
    rhs &= mask;
    result &= mask;
    uint64_t flags = state.getRFLAGS();

    if (operation == AMD64DecodedInstruction::Operation::XOR) {
        setFlag(flags, 1ULL << 0, false); // CF = 0
        setFlag(flags, 1ULL << 11, false); // OF = 0
        // AF is architecturally undefined for XOR. Preserve it for stable
        // deterministic execution; tests must exclude it from strict oracle checks.
    } else {
        const bool subtraction = operation == AMD64DecodedInstruction::Operation::SUB ||
                                 operation == AMD64DecodedInstruction::Operation::CMP;
        const bool carryOrBorrow = subtraction
            ? lhs < rhs
            : (width == 64 ? result < lhs : (lhs + rhs) > mask);
        const bool auxiliaryCarry = ((lhs ^ rhs ^ result) & 0x10ULL) != 0;
        const bool overflow = subtraction
            ? (((lhs ^ rhs) & (lhs ^ result) & sign) != 0)
            : (((~(lhs ^ rhs)) & (lhs ^ result) & sign) != 0);
        setFlag(flags, 1ULL << 0, carryOrBorrow);
        setFlag(flags, 1ULL << 4, auxiliaryCarry);
        setFlag(flags, 1ULL << 11, overflow);
    }

    setFlag(flags, 1ULL << 2, evenParity(static_cast<uint8_t>(result)));
    setFlag(flags, 1ULL << 6, result == 0);
    setFlag(flags, 1ULL << 7, (result & sign) != 0);
    state.setRFLAGS(flags);
}

uint32_t readLE32(const uint8_t* bytes) {
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) |
           (static_cast<uint32_t>(bytes[3]) << 24);
}

void appendLE32(std::vector<uint8_t>& output, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        output.push_back(static_cast<uint8_t>(value >> (i * 8)));
    }
}

} // namespace

AMD64State::AMD64State() {
    reset();
}

void AMD64State::reset() {
    registers_.fill(0);
    rip_ = 0;
    rflags_ = kRflagsFixedOne;
}

std::unique_ptr<ISAState> AMD64State::clone() const {
    return std::make_unique<AMD64State>(*this);
}

void AMD64State::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) throw std::invalid_argument("AMD64 state buffer is null");
    size_t offset = 0;
    const auto write64 = [&buffer, &offset](uint64_t value) {
        for (unsigned i = 0; i < 8; ++i) {
            buffer[offset++] = static_cast<uint8_t>(value >> (i * 8));
        }
    };
    for (uint64_t value : registers_) write64(value);
    write64(rip_);
    write64(rflags_);
}

void AMD64State::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) throw std::invalid_argument("AMD64 state buffer is null");
    size_t offset = 0;
    const auto read64 = [&buffer, &offset]() {
        uint64_t value = 0;
        for (unsigned i = 0; i < 8; ++i) {
            value |= static_cast<uint64_t>(buffer[offset++]) << (i * 8);
        }
        return value;
    };
    for (uint64_t& value : registers_) value = read64();
    rip_ = read64();
    setRFLAGS(read64());
}

std::string AMD64State::toString() const {
    static constexpr const char* names[] = {
        "RAX", "RCX", "RDX", "RBX", "RSP", "RBP", "RSI", "RDI",
        "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15"};
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (size_t i = 0; i < registers_.size(); ++i) {
        output << names[i] << "=0x" << std::setw(16) << registers_[i];
        if ((i % 4) == 3) output << '\n';
        else output << "  ";
    }
    output << "RIP=0x" << std::setw(16) << rip_
           << " RFLAGS=0x" << std::setw(16) << rflags_;
    return output.str();
}

uint64_t AMD64State::getRegister(size_t index) const {
    if (index >= registers_.size()) throw std::out_of_range("AMD64 register index out of range");
    return registers_[index];
}

void AMD64State::setRegister(size_t index, uint64_t value) {
    if (index >= registers_.size()) throw std::out_of_range("AMD64 register index out of range");
    registers_[index] = value;
}

uint64_t AMD64State::readRegister(size_t index, unsigned width, bool highByte) const {
    const uint64_t value = getRegister(index);
    if (width == 8 && highByte) {
        if (index >= 4) throw std::invalid_argument("legacy high-byte register index is invalid");
        return (value >> 8) & 0xFFULL;
    }
    return value & widthMask(width);
}

void AMD64State::writeRegister(size_t index, unsigned width, uint64_t value, bool highByte) {
    uint64_t& reg = registers_.at(index);
    if (width == 8 && highByte) {
        if (index >= 4) throw std::invalid_argument("legacy high-byte register index is invalid");
        reg = (reg & ~0xFF00ULL) | ((value & 0xFFULL) << 8);
    } else if (width == 8) {
        reg = (reg & ~0xFFULL) | (value & 0xFFULL);
    } else if (width == 16) {
        reg = (reg & ~0xFFFFULL) | (value & 0xFFFFULL);
    } else if (width == 32) {
        reg = value & 0xFFFFFFFFULL;
    } else if (width == 64) {
        reg = value;
    } else {
        throw std::invalid_argument("unsupported AMD64 register width");
    }
}

void AMD64State::setRFLAGS(uint64_t value) {
    rflags_ = (value & kDefinedRflagsMask & ~kReservedRflagsMask) | kRflagsFixedOne;
}

void AMD64ISAPlugin::reset() {
    state_.reset();
    decoded_.reset();
    lastDiagnostic_ = "AMD64-1 state reset in explicitly configured 64-bit context";
}

void AMD64ISAPlugin::setState(const ISAState& state) {
    const auto* amd64 = dynamic_cast<const AMD64State*>(&state);
    if (amd64 == nullptr) throw std::invalid_argument("state is not AMD64State");
    state_ = *amd64;
    decoded_.reset();
    lastDiagnostic_ = "AMD64 architectural state restored";
}

std::vector<uint8_t> AMD64ISAPlugin::serialize_state() const {
    std::vector<uint8_t> bytes(AMD64State::kSerializedSize);
    state_.serialize(bytes.data());
    appendLE32(bytes, static_cast<uint32_t>(lastDiagnostic_.size()));
    bytes.insert(bytes.end(), lastDiagnostic_.begin(), lastDiagnostic_.end());
    return bytes;
}

bool AMD64ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (data.size() < AMD64State::kSerializedSize + 4) return false;
    const uint32_t diagnosticSize = readLE32(data.data() + AMD64State::kSerializedSize);
    const size_t expected = AMD64State::kSerializedSize + 4ULL + diagnosticSize;
    if (diagnosticSize > 4096 || data.size() != expected) return false;
    state_.deserialize(data.data());
    lastDiagnostic_.assign(data.begin() + static_cast<std::ptrdiff_t>(AMD64State::kSerializedSize + 4), data.end());
    decoded_.reset();
    return true;
}

std::string AMD64ISAPlugin::dumpState() const {
    std::ostringstream output;
    output << "AMD64-1 controlled long-mode integer state\n" << state_.toString()
           << "\nLast execution diagnostic: " << lastDiagnostic_ << '\n';
    return output.str();
}

bool AMD64ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "amd64-64bit-register-state" ||
           feature == "amd64-1-integer-subset";
}

ISADecodeResult AMD64ISAPlugin::decode(IMemory& memory) {
    return decodeAt(memory, state_.getRIP());
}

size_t AMD64ISAPlugin::getInstructionLength(IMemory& memory, uint64_t address) {
    const ISADecodeResult result = decodeAt(memory, address);
    return result.valid ? result.instructionLength : 0;
}

std::string AMD64ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    const ISADecodeResult result = decodeAt(memory, address);
    return result.disassembly;
}

ISADecodeResult AMD64ISAPlugin::decodeAt(IMemory& memory, uint64_t address) {
    decoded_.reset();
    lastDiagnostic_.clear();
    ISADecodeResult result;
    result.instructionAddress = address;
    AMD64DecodedInstruction instruction;

    const auto fail = [&](const std::string& why) {
        lastDiagnostic_ = "internal stop at 0x" + formatImmediate(address) + ": " + why +
                          " (no architectural exception delivery performed)";
        result.valid = false;
        result.instructionLength = instruction.length;
        result.disassembly = "<unsupported: " + why + ">";
        result.internalData = nullptr;
        return result;
    };
    const auto readByte = [&](uint8_t& value) -> bool {
        if (instruction.length >= 15) return false;
        const uint64_t offset = instruction.length;
        if (address > std::numeric_limits<uint64_t>::max() - offset) return false;
        try {
            memory.Read(address + offset, &value, 1);
            ++instruction.length;
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };
    const auto readImmediate = [&](unsigned byteCount, uint64_t& value) -> bool {
        value = 0;
        for (unsigned i = 0; i < byteCount; ++i) {
            uint8_t byte = 0;
            if (!readByte(byte)) return false;
            value |= static_cast<uint64_t>(byte) << (i * 8);
        }
        return true;
    };

    bool operandOverride = false;
    bool rexPresent = false;
    uint8_t rex = 0;
    uint8_t opcode = 0;
    while (true) {
        uint8_t byte = 0;
        if (!readByte(byte)) {
            return fail(instruction.length >= 15
                ? "instruction exceeds the architectural 15-byte limit"
                : "instruction fetch failed or instruction is truncated");
        }
        if (byte == 0x66) {
            operandOverride = true;
            rexPresent = false;
            rex = 0;
            continue;
        }
        if (byte >= 0x40 && byte <= 0x4F) {
            rex = byte;
            rexPresent = true;
            continue;
        }
        opcode = byte;
        break;
    }

    if (opcode == 0x90) {
        if (instruction.length != 1) return fail("only canonical one-byte NOP 90 is supported");
        instruction.operation = AMD64DecodedInstruction::Operation::NOP;
        instruction.disassembly = "nop";
        instruction.width = 0;
        decoded_ = instruction;
        result.valid = true;
        result.instructionLength = instruction.length;
        result.disassembly = instruction.disassembly;
        result.internalData = &*decoded_;
        return result;
    }

    const bool immediateByteMove = opcode >= 0xB0 && opcode <= 0xB7;
    const bool immediateMove = opcode >= 0xB8 && opcode <= 0xBF;
    if (immediateByteMove || immediateMove) {
        const unsigned width = immediateByteMove ? 8U :
            ((rexPresent && (rex & 0x08U) != 0) ? 64U : (operandOverride ? 16U : 32U));
        const unsigned encodedReg = opcode & 0x7U;
        const unsigned reg = encodedReg + ((rexPresent && (rex & 0x01U) != 0) ? 8U : 0U);
        const unsigned immediateBytes = width / 8;
        if (!readImmediate(immediateBytes, instruction.immediate)) {
            return fail("truncated MOV immediate or instruction fetch failed");
        }
        instruction.operation = AMD64DecodedInstruction::Operation::MOV;
        instruction.width = static_cast<uint8_t>(width);
        instruction.destination = static_cast<uint8_t>(reg);
        instruction.destinationHighByte = immediateByteMove && !rexPresent && encodedReg >= 4;
        if (instruction.destinationHighByte) instruction.destination -= 4;
        instruction.hasImmediate = true;
        instruction.disassembly = "mov " + registerName(instruction.destination, width,
            instruction.destinationHighByte) + ", " + formatImmediate(instruction.immediate);
        decoded_ = instruction;
        result.valid = true;
        result.instructionLength = instruction.length;
        result.disassembly = instruction.disassembly;
        result.internalData = &*decoded_;
        return result;
    }

    const bool byteMove = opcode == 0x88 || opcode == 0x8A;
    const bool wordMove = opcode == 0x89 || opcode == 0x8B;
    const bool arithmetic = opcode == 0x01 || opcode == 0x03 || opcode == 0x29 || opcode == 0x2B ||
                            opcode == 0x31 || opcode == 0x33 || opcode == 0x39 || opcode == 0x3B;
    if (!byteMove && !wordMove && !arithmetic) return fail("unsupported opcode " + formatImmediate(opcode));

    uint8_t modrm = 0;
    if (!readByte(modrm)) return fail("truncated ModR/M byte or instruction fetch failed");
    const unsigned mod = (modrm >> 6) & 3U;
    if (mod != 3) return fail("memory addressing is outside the AMD64-1 register-direct profile");

    const unsigned regCode = ((modrm >> 3) & 7U) + ((rexPresent && (rex & 0x04U) != 0) ? 8U : 0U);
    const unsigned rmCode = (modrm & 7U) + ((rexPresent && (rex & 0x01U) != 0) ? 8U : 0U);
    const bool regHighByte = byteMove && !rexPresent && ((modrm >> 3) & 7U) >= 4;
    const bool rmHighByte = byteMove && !rexPresent && (modrm & 7U) >= 4;
    const unsigned width = byteMove ? 8U :
        ((rexPresent && (rex & 0x08U) != 0) ? 64U : (operandOverride ? 16U : 32U));

    if (byteMove || wordMove) {
        instruction.operation = AMD64DecodedInstruction::Operation::MOV;
        instruction.width = static_cast<uint8_t>(width);
        if (opcode == 0x88 || opcode == 0x89) {
            instruction.destination = static_cast<uint8_t>(rmHighByte ? rmCode - 4U : rmCode);
            instruction.source = static_cast<uint8_t>(regHighByte ? regCode - 4U : regCode);
            instruction.destinationHighByte = rmHighByte;
            instruction.sourceHighByte = regHighByte;
        } else {
            instruction.destination = static_cast<uint8_t>(regHighByte ? regCode - 4U : regCode);
            instruction.source = static_cast<uint8_t>(rmHighByte ? rmCode - 4U : rmCode);
            instruction.destinationHighByte = regHighByte;
            instruction.sourceHighByte = rmHighByte;
        }
        instruction.disassembly = "mov " + registerName(instruction.destination, width, instruction.destinationHighByte) +
                                  ", " + registerName(instruction.source, width, instruction.sourceHighByte);
    } else {
        if (width == 16) return fail("16-bit arithmetic and comparison are outside the AMD64-1 subset");
        const bool rmDestination = opcode == 0x01 || opcode == 0x29 || opcode == 0x31 || opcode == 0x39;
        if (opcode == 0x01 || opcode == 0x03) instruction.operation = AMD64DecodedInstruction::Operation::ADD;
        else if (opcode == 0x29 || opcode == 0x2B) instruction.operation = AMD64DecodedInstruction::Operation::SUB;
        else if (opcode == 0x31 || opcode == 0x33) instruction.operation = AMD64DecodedInstruction::Operation::XOR;
        else instruction.operation = AMD64DecodedInstruction::Operation::CMP;
        instruction.width = static_cast<uint8_t>(width);
        instruction.destination = static_cast<uint8_t>(rmDestination ? rmCode : regCode);
        instruction.source = static_cast<uint8_t>(rmDestination ? regCode : rmCode);
        const char* mnemonic = instruction.operation == AMD64DecodedInstruction::Operation::ADD ? "add" :
                               instruction.operation == AMD64DecodedInstruction::Operation::SUB ? "sub" :
                               instruction.operation == AMD64DecodedInstruction::Operation::XOR ? "xor" : "cmp";
        instruction.disassembly = std::string(mnemonic) + " " + registerName(instruction.destination, width) +
                                  ", " + registerName(instruction.source, width);
    }

    decoded_ = instruction;
    result.valid = true;
    result.instructionLength = instruction.length;
    result.disassembly = instruction.disassembly;
    result.internalData = &*decoded_;
    return result;
}

ISAExecutionResult AMD64ISAPlugin::execute(IMemory&,
                                           const ISADecodeResult& decodeResult) {
    if (!decodeResult.valid) {
        if (lastDiagnostic_.empty()) lastDiagnostic_ = decodeResult.disassembly;
        return ISAExecutionResult::EXCEPTION;
    }
    if (!decoded_ || decodeResult.internalData != &*decoded_ ||
        decodeResult.instructionAddress != state_.getRIP() ||
        decodeResult.instructionLength != decoded_->length) {
        lastDiagnostic_ = "internal stop: stale or foreign AMD64 decode result (no guest exception delivery)";
        return ISAExecutionResult::EXCEPTION;
    }

    const AMD64DecodedInstruction& instruction = *decoded_;
    const uint64_t oldRIP = state_.getRIP();
    if (instruction.operation == AMD64DecodedInstruction::Operation::MOV) {
        const uint64_t value = instruction.hasImmediate
            ? instruction.immediate
            : state_.readRegister(instruction.source, instruction.width, instruction.sourceHighByte);
        state_.writeRegister(instruction.destination, instruction.width, value, instruction.destinationHighByte);
    } else if (instruction.operation != AMD64DecodedInstruction::Operation::NOP) {
        const uint64_t lhs = state_.readRegister(instruction.destination, instruction.width);
        const uint64_t rhs = state_.readRegister(instruction.source, instruction.width);
        const uint64_t mask = widthMask(instruction.width);
        uint64_t result = 0;
        switch (instruction.operation) {
            case AMD64DecodedInstruction::Operation::ADD: result = (lhs + rhs) & mask; break;
            case AMD64DecodedInstruction::Operation::SUB:
            case AMD64DecodedInstruction::Operation::CMP: result = (lhs - rhs) & mask; break;
            case AMD64DecodedInstruction::Operation::XOR: result = (lhs ^ rhs) & mask; break;
            default: break;
        }
        updateArithmeticFlags(state_, instruction.operation, instruction.width, lhs, rhs, result);
        if (instruction.operation != AMD64DecodedInstruction::Operation::CMP) {
            state_.writeRegister(instruction.destination, instruction.width, result);
        }
    }

    state_.setRIP(oldRIP + instruction.length);
    lastDiagnostic_ = "executed at " + formatImmediate(oldRIP) + ": " + instruction.disassembly;
    return ISAExecutionResult::CONTINUE;
}

std::unique_ptr<IISA> createAMD64ISA() {
    return std::make_unique<AMD64ISAPlugin>();
}

} // namespace ia64
