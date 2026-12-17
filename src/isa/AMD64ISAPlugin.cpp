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

AMD64Operand regOperand(unsigned reg, unsigned width, bool high = false) {
    AMD64Operand operand;
    operand.reg = static_cast<uint8_t>(reg);
    operand.width = static_cast<uint8_t>(width);
    operand.highByte = high;
    return operand;
}

AMD64Operand immediateOperand(uint64_t value, unsigned width) {
    AMD64Operand operand;
    operand.kind = AMD64Operand::Kind::Immediate;
    operand.width = static_cast<uint8_t>(width);
    operand.immediate = value;
    return operand;
}

uint64_t effectiveAddress(const AMD64MemoryOperand& memory, const AMD64State& state,
                          uint64_t nextRip) {
    // Unsigned arithmetic implements the architectural modulo-2^64 sum.
    uint64_t address = memory.ripRelative ? nextRip : 0;
    if (memory.base) address += state.getRegister(*memory.base);
    if (memory.index) address += state.getRegister(*memory.index) * memory.scale;
    return address + static_cast<uint64_t>(memory.displacement);
}

std::string operandName(const AMD64Operand& operand) {
    if (operand.kind == AMD64Operand::Kind::Register)
        return registerName(operand.reg, operand.width, operand.highByte);
    if (operand.kind == AMD64Operand::Kind::Immediate) return formatImmediate(operand.immediate);
    const auto& m = operand.memory;
    std::string name = "[";
    if (m.ripRelative) name += "rip";
    if (m.base) name += registerName(*m.base, 64);
    if (m.index) {
        if (name.size() > 1) name += "+";
        name += registerName(*m.index, 64) + "*" + std::to_string(m.scale);
    }
    if (m.displacement != 0 || name.size() == 1) {
        if (m.displacement < 0) name += "-" + formatImmediate(0ULL - static_cast<uint64_t>(m.displacement));
        else {
            if (name.size() > 1) name += "+";
            name += formatImmediate(static_cast<uint64_t>(m.displacement));
        }
    }
    return name + "]";
}

bool canonical48(uint64_t address) {
    return address <= 0x00007FFFFFFFFFFFULL || address >= 0xFFFF800000000000ULL;
}

void validateLinearRange(uint64_t address, size_t size) {
    if (size == 0 || address > std::numeric_limits<uint64_t>::max() - (size - 1) ||
        !canonical48(address) || !canonical48(address + size - 1))
        throw std::out_of_range("noncanonical or overflowing AMD64 linear address range");
}

uint64_t readOperand(const AMD64Operand& operand, const AMD64State& state,
                     IMemory& memory, uint64_t nextRip) {
    if (operand.kind == AMD64Operand::Kind::Immediate) return operand.immediate;
    if (operand.kind == AMD64Operand::Kind::Register)
        return state.readRegister(operand.reg, operand.width, operand.highByte);
    const uint64_t address = effectiveAddress(operand.memory, state, nextRip);
    const size_t size = operand.width / 8;
    validateLinearRange(address, size);
    uint8_t bytes[8]{};
    memory.Read(address, bytes, size);
    uint64_t value = 0;
    for (size_t i = 0; i < size; ++i) value |= static_cast<uint64_t>(bytes[i]) << (8 * i);
    return value;
}

void writeOperand(const AMD64Operand& operand, AMD64State& state, IMemory& memory,
                  uint64_t nextRip, uint64_t value) {
    if (operand.kind == AMD64Operand::Kind::Register) {
        state.writeRegister(operand.reg, operand.width, value, operand.highByte);
        return;
    }
    if (operand.kind != AMD64Operand::Kind::Memory) throw std::logic_error("invalid AMD64 destination");
    const uint64_t address = effectiveAddress(operand.memory, state, nextRip);
    const size_t size = operand.width / 8;
    validateLinearRange(address, size);
    uint8_t bytes[8]{};
    for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * i));
    memory.Write(address, bytes, size);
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
    lastDiagnostic_ = "AMD64 state reset in explicitly configured 64-bit context";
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
    output << "AMD64 controlled long-mode integer state\n" << state_.toString()
           << "\nLast execution diagnostic: " << lastDiagnostic_ << '\n';
    return output.str();
}

bool AMD64ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "amd64-64bit-register-state" ||
           feature == "amd64-1-integer-subset" || feature == "amd64-2-memory-operands";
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
    bool lengthExceeded = false;

    const auto fail = [&](const std::string& why) {
        const std::string reason = lengthExceeded ? "instruction exceeds the architectural 15-byte limit" : why;
        lastDiagnostic_ = "internal stop at " + formatImmediate(address) + ": " + reason +
                          " (no architectural exception delivery performed)";
        result.valid = false;
        result.instructionLength = instruction.length;
        result.disassembly = "<unsupported: " + reason + ">";
        result.internalData = nullptr;
        return result;
    };
    const auto readByte = [&](uint8_t& value) -> bool {
        if (instruction.length >= 15) { lengthExceeded = true; return false; }
        const uint64_t offset = instruction.length;
        if (address > std::numeric_limits<uint64_t>::max() - offset || !canonical48(address + offset)) return false;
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
        if (byte == 0x67) return fail("address-size override is unsupported");
        if (byte == 0xF0 || byte == 0xF2 || byte == 0xF3 ||
            byte == 0x26 || byte == 0x2E || byte == 0x36 || byte == 0x3E ||
            byte == 0x64 || byte == 0x65)
            return fail("LOCK, REP and segment prefixes are unsupported");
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
        uint64_t immediate = 0;
        if (!readImmediate(immediateBytes, immediate)) {
            return fail("truncated MOV immediate or instruction fetch failed");
        }
        instruction.operation = AMD64DecodedInstruction::Operation::MOV;
        instruction.width = static_cast<uint8_t>(width);
        const bool high = immediateByteMove && !rexPresent && encodedReg >= 4;
        instruction.destination = regOperand(high ? reg - 4 : reg, width, high);
        instruction.source = immediateOperand(immediate, width);
        instruction.disassembly = "mov " + operandName(instruction.destination) + ", " + operandName(instruction.source);
        decoded_ = instruction;
        result.valid = true;
        result.instructionLength = instruction.length;
        result.disassembly = instruction.disassembly;
        result.internalData = &*decoded_;
        return result;
    }

    const bool byteMove = opcode == 0x88 || opcode == 0x8A;
    const bool wordMove = opcode == 0x89 || opcode == 0x8B;
    const bool immediateStore = opcode == 0xC6 || opcode == 0xC7;
    const bool lea = opcode == 0x8D;
    const bool arithmetic = opcode == 0x01 || opcode == 0x03 || opcode == 0x29 || opcode == 0x2B ||
                            opcode == 0x31 || opcode == 0x33 || opcode == 0x39 || opcode == 0x3B;
    if (!byteMove && !wordMove && !immediateStore && !lea && !arithmetic)
        return fail("unsupported opcode " + formatImmediate(opcode));

    uint8_t modrm = 0;
    if (!readByte(modrm)) return fail("truncated ModR/M byte or instruction fetch failed");
    const unsigned mod = modrm >> 6;
    const unsigned regField = (modrm >> 3) & 7U;
    const unsigned rmField = modrm & 7U;
    if (lea && mod == 3) return fail("LEA requires a memory addressing operand");
    if (immediateStore && regField != 0) return fail("unsupported MOV immediate opcode extension");
    const unsigned width = (byteMove || opcode == 0xC6) ? 8U :
        ((rexPresent && (rex & 8U)) ? 64U : (operandOverride ? 16U : 32U));
    if ((arithmetic || lea) && width == 16)
        return fail("16-bit arithmetic and LEA are outside the supported subset");
    const unsigned regCode = regField + ((rexPresent && (rex & 4U)) ? 8U : 0U);
    const unsigned rmCode = rmField + ((rexPresent && (rex & 1U)) ? 8U : 0U);
    const bool regHigh = width == 8 && !rexPresent && regField >= 4;
    AMD64Operand reg = regOperand(regHigh ? regCode - 4 : regCode, width, regHigh);
    AMD64Operand rm;
    if (mod == 3) {
        const bool high = width == 8 && !rexPresent && rmField >= 4;
        rm = regOperand(high ? rmCode - 4 : rmCode, width, high);
    } else {
        rm.kind = AMD64Operand::Kind::Memory;
        rm.width = static_cast<uint8_t>(width);
        auto& m = rm.memory;
        bool disp32 = mod == 2;
        if (rmField == 4) {
            uint8_t sib = 0;
            if (!readByte(sib)) return fail("truncated SIB byte or instruction fetch failed");
            m.scale = static_cast<uint8_t>(1U << (sib >> 6));
            const unsigned index = (sib >> 3) & 7U;
            const unsigned base = sib & 7U;
            if (index != 4 || (rexPresent && (rex & 2U)))
                m.index = static_cast<uint8_t>(index + ((rexPresent && (rex & 2U)) ? 8U : 0U));
            if (mod == 0 && base == 5) disp32 = true;
            else m.base = static_cast<uint8_t>(base + ((rexPresent && (rex & 1U)) ? 8U : 0U));
        } else if (mod == 0 && rmField == 5) {
            m.ripRelative = true;
            disp32 = true;
        } else {
            m.base = static_cast<uint8_t>(rmCode);
        }
        if (mod == 1 || disp32) {
            uint64_t raw = 0;
            const unsigned bits = mod == 1 ? 8U : 32U;
            if (!readImmediate(bits / 8, raw)) return fail("truncated displacement or instruction fetch failed");
            m.displacement = (raw & (1ULL << (bits - 1)))
                ? static_cast<int64_t>(raw) - static_cast<int64_t>(1ULL << bits)
                : static_cast<int64_t>(raw);
        }
    }

    const char* mnemonic = "";
    if (immediateStore) {
        uint64_t value = 0;
        const unsigned bytes = width == 64 ? 4 : width / 8;
        if (!readImmediate(bytes, value)) return fail("truncated MOV immediate or instruction fetch failed");
        if (width == 64 && (value & 0x80000000ULL)) value |= 0xFFFFFFFF00000000ULL;
        instruction.operation = AMD64DecodedInstruction::Operation::MOV;
        instruction.destination = rm;
        instruction.source = immediateOperand(value, width);
        mnemonic = "mov";
    } else if (lea) {
        instruction.operation = AMD64DecodedInstruction::Operation::LEA;
        instruction.destination = reg;
        instruction.source = rm;
        mnemonic = "lea";
    } else {
        const bool rmDestination = opcode == 0x88 || opcode == 0x89 || opcode == 0x01 ||
            opcode == 0x29 || opcode == 0x31 || opcode == 0x39;
        instruction.destination = rmDestination ? rm : reg;
        instruction.source = rmDestination ? reg : rm;
        if (byteMove || wordMove) {
            instruction.operation = AMD64DecodedInstruction::Operation::MOV;
            mnemonic = "mov";
        } else if (opcode == 0x01 || opcode == 0x03) {
            instruction.operation = AMD64DecodedInstruction::Operation::ADD; mnemonic = "add";
        } else if (opcode == 0x29 || opcode == 0x2B) {
            instruction.operation = AMD64DecodedInstruction::Operation::SUB; mnemonic = "sub";
        } else if (opcode == 0x31 || opcode == 0x33) {
            instruction.operation = AMD64DecodedInstruction::Operation::XOR; mnemonic = "xor";
        } else {
            instruction.operation = AMD64DecodedInstruction::Operation::CMP; mnemonic = "cmp";
        }
    }
    instruction.width = static_cast<uint8_t>(width);
    instruction.disassembly = std::string(mnemonic) + " " + operandName(instruction.destination) +
                              ", " + operandName(instruction.source);
    decoded_ = instruction;
    result.valid = true;
    result.instructionLength = instruction.length;
    result.disassembly = instruction.disassembly;
    result.internalData = &*decoded_;
    return result;
}

ISAExecutionResult AMD64ISAPlugin::execute(IMemory& memory,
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
    const uint64_t nextRip = oldRIP + instruction.length;
    try {
        if (instruction.operation == AMD64DecodedInstruction::Operation::LEA) {
            const uint64_t value = effectiveAddress(instruction.source.memory, state_, nextRip);
            writeOperand(instruction.destination, state_, memory, nextRip, value);
        } else if (instruction.operation == AMD64DecodedInstruction::Operation::MOV) {
            const uint64_t value = readOperand(instruction.source, state_, memory, nextRip);
            writeOperand(instruction.destination, state_, memory, nextRip, value);
        } else if (instruction.operation != AMD64DecodedInstruction::Operation::NOP) {
            const uint64_t lhs = readOperand(instruction.destination, state_, memory, nextRip);
            const uint64_t rhs = readOperand(instruction.source, state_, memory, nextRip);
            const uint64_t mask = widthMask(instruction.width);
            uint64_t result = 0;
            switch (instruction.operation) {
                case AMD64DecodedInstruction::Operation::ADD: result = (lhs + rhs) & mask; break;
                case AMD64DecodedInstruction::Operation::SUB:
                case AMD64DecodedInstruction::Operation::CMP: result = (lhs - rhs) & mask; break;
                case AMD64DecodedInstruction::Operation::XOR: result = (lhs ^ rhs) & mask; break;
                default: break;
            }
            // The checked ordinary-RAM write completes before flags are changed.
            if (instruction.operation != AMD64DecodedInstruction::Operation::CMP)
                writeOperand(instruction.destination, state_, memory, nextRip, result);
            updateArithmeticFlags(state_, instruction.operation, instruction.width, lhs, rhs, result);
        }
    } catch (const std::exception& error) {
        lastDiagnostic_ = "internal stop at " + formatImmediate(oldRIP) +
            ": memory access failed: " + error.what() + " (no architectural exception delivery performed)";
        return ISAExecutionResult::EXCEPTION;
    }
    state_.setRIP(nextRip);
    lastDiagnostic_ = "executed at " + formatImmediate(oldRIP) + ": " + instruction.disassembly;
    return ISAExecutionResult::CONTINUE;
}

std::unique_ptr<IISA> createAMD64ISA() {
    return std::make_unique<AMD64ISAPlugin>();
}

} // namespace ia64
