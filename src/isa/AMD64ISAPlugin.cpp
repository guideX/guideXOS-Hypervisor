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

bool conditionHolds(uint8_t condition, uint64_t flags) {
    const bool cf = (flags & (1ULL << 0)) != 0;
    const bool pf = (flags & (1ULL << 2)) != 0;
    const bool zf = (flags & (1ULL << 6)) != 0;
    const bool sf = (flags & (1ULL << 7)) != 0;
    const bool of = (flags & (1ULL << 11)) != 0;
    bool value = false;
    switch (condition >> 1) {
        case 0: value = of; break;
        case 1: value = cf; break;
        case 2: value = zf; break;
        case 3: value = cf || zf; break;
        case 4: value = sf; break;
        case 5: value = pf; break;
        case 6: value = sf != of; break;
        case 7: value = zf || (sf != of); break;
        default: throw std::logic_error("invalid AMD64 condition");
    }
    return (condition & 1U) ? !value : value;
}

void validateTarget(uint64_t target) {
    if (!canonical48(target)) throw std::out_of_range("noncanonical AMD64 control-transfer target");
}

AMD64Operand stackTop() {
    AMD64Operand operand;
    operand.kind = AMD64Operand::Kind::Memory;
    operand.width = 64;
    operand.memory.base = 4;
    return operand;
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
                           unsigned width, uint64_t lhs, uint64_t rhs,
                           uint64_t result, bool carryIn) {
    using Op = AMD64DecodedInstruction::Operation;
    const uint64_t mask = widthMask(width);
    const uint64_t sign = 1ULL << (width - 1);
    lhs &= mask;
    rhs &= mask;
    result &= mask;
    uint64_t flags = state.getRFLAGS();
    const bool logical = operation == Op::OR || operation == Op::AND || operation == Op::XOR ||
                         operation == Op::TEST;
    if (logical) {
        setFlag(flags, 1ULL << 0, false);
        setFlag(flags, 1ULL << 11, false);
        // AF is undefined for logical operations. Preserve its previous value.
    } else {
        const bool subtraction = operation == Op::SUB || operation == Op::SBB || operation == Op::CMP;
        const bool carryOrBorrow = subtraction
            ? (lhs < rhs || (carryIn && lhs == rhs))
            : (result < lhs || (carryIn && result == lhs));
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
    return feature == "amd64-8-bit-test-modify" || feature == "amd64-5-register-memory-integer" || feature == "amd64-4-immediate-integer" || feature == "amd64-3-control-flow-stack" || feature == "amd64-64bit-register-state" ||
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

    std::string rmError;
    const auto decodeRm = [&](uint8_t modrm, unsigned width, AMD64Operand& rm) -> bool {
        const unsigned mod = modrm >> 6;
        const unsigned rmField = modrm & 7U;
        const unsigned rmCode = rmField + ((rexPresent && (rex & 1U)) ? 8U : 0U);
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
                if (!readByte(sib)) { rmError = "truncated SIB byte or instruction fetch failed"; return false; }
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
                if (!readImmediate(bits / 8, raw)) { rmError = "truncated displacement or instruction fetch failed"; return false; }
                m.displacement = (raw & (1ULL << (bits - 1)))
                    ? static_cast<int64_t>(raw) - static_cast<int64_t>(1ULL << bits)
                    : static_cast<int64_t>(raw);
            }
        }

        return true;
    };

    if (opcode == 0xD0 || opcode == 0xD1 || opcode == 0xD2 ||
        opcode == 0xD3 || opcode == 0xC0 || opcode == 0xC1) {
        using Op = AMD64DecodedInstruction::Operation;
        static constexpr Op ops[] = {Op::ROL, Op::ROR, Op::RCL, Op::RCR,
                                      Op::SHL, Op::SHR, Op::SHL, Op::SAR};
        static constexpr const char* names[] = {"rol", "ror", "rcl", "rcr",
                                                 "shl", "shr", "", "sar"};
        uint8_t modrm = 0;
        if (!readByte(modrm)) return fail("truncated shift ModR/M byte or instruction fetch failed");
        const unsigned group = (modrm >> 3) & 7U;
        if (group == 6) return fail("undocumented shift opcode extension /6 is unsupported");
        const unsigned width = (opcode & 1U) == 0 ? 8U :
            (rexPresent && (rex & 8U)) ? 64U : operandOverride ? 16U : 32U;
        if (!decodeRm(modrm, width, instruction.destination)) return fail(rmError);
        if (opcode == 0xC0 || opcode == 0xC1) {
            uint64_t count = 0;
            if (!readImmediate(1, count)) return fail("truncated shift immediate or instruction fetch failed");
            instruction.source = immediateOperand(count, 8);
        } else if (opcode == 0xD2 || opcode == 0xD3) {
            instruction.source = regOperand(1, 8);
        } else {
            instruction.source = immediateOperand(1, 8);
        }
        instruction.operation = ops[group];
        instruction.width = static_cast<uint8_t>(width);
        instruction.disassembly = std::string(names[group]) + " " + operandName(instruction.destination) +
                                  ", " + operandName(instruction.source);
        decoded_ = instruction;
        result.valid = true;
        result.instructionLength = instruction.length;
        result.disassembly = instruction.disassembly;
        result.internalData = &*decoded_;
        return result;
    }

    // Shared opcode groups are dispatched by their ModR/M extension.
    if (opcode == 0xFE || opcode == 0xFF || opcode == 0xF6 || opcode == 0xF7) {
        using Op = AMD64DecodedInstruction::Operation;
        uint8_t modrm = 0;
        if (!readByte(modrm)) return fail("truncated ModR/M byte or instruction fetch failed");
        const unsigned group = (modrm >> 3) & 7U;
        const bool incDec = (opcode == 0xFE || opcode == 0xFF) && group <= 1;
        const bool negNot = (opcode == 0xF6 || opcode == 0xF7) && (group == 2 || group == 3);
        const bool control = opcode == 0xFF && (group == 2 || group == 4 || group == 6);
        if (!incDec && !negNot && !control) return fail("unsupported integer or stack/control opcode extension");
        if (control && operandOverride) return fail("16-bit or operand-size-prefixed stack/control form is unsupported");
        const unsigned width = control ? 64U : (opcode == 0xFE || opcode == 0xF6) ? 8U :
            (rexPresent && (rex & 8U)) ? 64U : operandOverride ? 16U : 32U;
        AMD64Operand operand;
        if (!decodeRm(modrm, width, operand)) return fail(rmError);
        const char* mnemonic;
        if (control) {
            instruction.operation = group == 2 ? Op::CALL : group == 4 ? Op::JMP : Op::PUSH;
            instruction.source = operand;
            mnemonic = group == 2 ? "call" : group == 4 ? "jmp" : "push";
        } else {
            instruction.operation = incDec ? (group == 0 ? Op::INC : Op::DEC) :
                                              (group == 2 ? Op::NOT : Op::NEG);
            instruction.destination = operand;
            mnemonic = incDec ? (group == 0 ? "inc" : "dec") : (group == 2 ? "not" : "neg");
        }
        instruction.width = static_cast<uint8_t>(width);
        instruction.disassembly = std::string(mnemonic) + " " + operandName(operand);
        decoded_ = instruction;
        result.valid = true;
        result.instructionLength = instruction.length;
        result.disassembly = instruction.disassembly;
        result.internalData = &*decoded_;
        return result;
    }

    // Double-precision shifts use ModR/M.reg as the source and a separate count.
    uint8_t secondOpcode = 0;
    if (opcode == 0x0F) {
        if (!readByte(secondOpcode)) return fail("truncated two-byte opcode or instruction fetch failed");
        if (secondOpcode == 0xA3 || secondOpcode == 0xAB ||
            secondOpcode == 0xB3 || secondOpcode == 0xBB || secondOpcode == 0xBA) {
            using Op = AMD64DecodedInstruction::Operation;
            uint8_t modrm = 0;
            if (!readByte(modrm)) return fail("truncated bit-test ModR/M byte or instruction fetch failed");
            const unsigned group = (modrm >> 3) & 7U;
            const bool immediate = secondOpcode == 0xBA;
            if (immediate && group < 4)
                return fail("unsupported 0F BA opcode extension (only /4 through /7 are defined)");
            const unsigned width = (rexPresent && (rex & 8U)) ? 64U : operandOverride ? 16U : 32U;
            if (!decodeRm(modrm, width, instruction.destination)) return fail(rmError);
            if (immediate) {
                uint64_t bitOffset = 0;
                if (!readImmediate(1, bitOffset))
                    return fail("truncated bit-test immediate or instruction fetch failed");
                instruction.source = immediateOperand(bitOffset, 8);
                instruction.operation = group == 4 ? Op::BT : group == 5 ? Op::BTS :
                                        group == 6 ? Op::BTR : Op::BTC;
            } else {
                const unsigned reg = ((modrm >> 3) & 7U) + ((rexPresent && (rex & 4U)) ? 8U : 0U);
                instruction.source = regOperand(reg, width);
                instruction.operation = secondOpcode == 0xA3 ? Op::BT :
                                        secondOpcode == 0xAB ? Op::BTS :
                                        secondOpcode == 0xB3 ? Op::BTR : Op::BTC;
            }
            instruction.width = static_cast<uint8_t>(width);
            static constexpr const char* names[] = {"bt", "bts", "btr", "btc"};
            const unsigned opIndex = instruction.operation == Op::BT ? 0U :
                                     instruction.operation == Op::BTS ? 1U :
                                     instruction.operation == Op::BTR ? 2U : 3U;
            instruction.disassembly = std::string(names[opIndex]) + " " +
                operandName(instruction.destination) + ", " + operandName(instruction.source);
            decoded_ = instruction;
            result.valid = true;
            result.instructionLength = instruction.length;
            result.disassembly = instruction.disassembly;
            result.internalData = &*decoded_;
            return result;
        }
        if (secondOpcode == 0xA4 || secondOpcode == 0xA5 ||
            secondOpcode == 0xAC || secondOpcode == 0xAD) {
            using Op = AMD64DecodedInstruction::Operation;
            const unsigned width = (rexPresent && (rex & 8U)) ? 64U : operandOverride ? 16U : 32U;
            uint8_t modrm = 0;
            if (!readByte(modrm)) return fail("truncated double-shift ModR/M byte or instruction fetch failed");
            if (!decodeRm(modrm, width, instruction.destination)) return fail(rmError);
            const unsigned reg = ((modrm >> 3) & 7U) + ((rexPresent && (rex & 4U)) ? 8U : 0U);
            instruction.source = regOperand(reg, width);
            if ((secondOpcode & 1U) == 0) {
                uint64_t count = 0;
                if (!readImmediate(1, count)) return fail("truncated double-shift immediate or instruction fetch failed");
                instruction.count = immediateOperand(count, 8);
            } else {
                instruction.count = regOperand(1, 8);
            }
            const bool left = secondOpcode == 0xA4 || secondOpcode == 0xA5;
            instruction.operation = left ? Op::SHLD : Op::SHRD;
            instruction.width = static_cast<uint8_t>(width);
            instruction.disassembly = std::string(left ? "shld " : "shrd ") +
                operandName(instruction.destination) + ", " + operandName(instruction.source) +
                ", " + operandName(instruction.count);
            decoded_ = instruction;
            result.valid = true;
            result.instructionLength = instruction.length;
            result.disassembly = instruction.disassembly;
            result.internalData = &*decoded_;
            return result;
        }
    }

    // Stack and near control transfers use the 64-bit default operand size.
    // The 66 form is deliberately outside this profile, including when REX.W is present.
    const bool shortJcc = opcode >= 0x70 && opcode <= 0x7F;
    const bool registerPushPop = opcode >= 0x50 && opcode <= 0x5F;
    const bool stackOrTransfer = registerPushPop || opcode == 0x68 || opcode == 0x6A ||
        opcode == 0x8F || opcode == 0xE8 || opcode == 0xE9 ||
        opcode == 0xEB || opcode == 0x0F || shortJcc || opcode == 0xC2 || opcode == 0xC3;
    if (stackOrTransfer) {
        if (operandOverride) return fail("16-bit or operand-size-prefixed stack/control form is unsupported");
        using Op = AMD64DecodedInstruction::Operation;
        const auto finish = [&](const std::string& text) {
            instruction.width = 64;
            instruction.disassembly = text;
            decoded_ = instruction;
            result.valid = true;
            result.instructionLength = instruction.length;
            result.disassembly = instruction.disassembly;
            result.internalData = &*decoded_;
            return result;
        };
        const auto signedImmediate = [&](unsigned bits, uint64_t& value) {
            if (!readImmediate(bits / 8, value)) return false;
            if (value & (1ULL << (bits - 1))) value |= ~0ULL << bits;
            return true;
        };
        static constexpr const char* conditions[] = {
            "jo", "jno", "jb", "jae", "je", "jne", "jbe", "ja",
            "js", "jns", "jp", "jnp", "jl", "jge", "jle", "jg"};
        if (registerPushPop) {
            const bool pop = opcode >= 0x58;
            const unsigned reg = (opcode & 7U) + ((rexPresent && (rex & 1U)) ? 8U : 0U);
            instruction.operation = pop ? Op::POP : Op::PUSH;
            AMD64Operand operand = regOperand(reg, 64);
            if (pop) instruction.destination = operand;
            else instruction.source = operand;
            return finish(std::string(pop ? "pop " : "push ") + operandName(operand));
        }
        if (opcode == 0x68 || opcode == 0x6A) {
            uint64_t value = 0;
            if (!signedImmediate(opcode == 0x68 ? 32 : 8, value))
                return fail("truncated PUSH immediate or instruction fetch failed");
            instruction.operation = Op::PUSH;
            instruction.source = immediateOperand(value, 64);
            return finish("push " + operandName(instruction.source));
        }
        if (opcode == 0x8F) {
            uint8_t modrm = 0;
            if (!readByte(modrm)) return fail("truncated ModR/M byte or instruction fetch failed");
            const unsigned group = (modrm >> 3) & 7U;
            if (group != 0)
                return fail("unsupported stack/control opcode extension");
            AMD64Operand operand;
            if (!decodeRm(modrm, 64, operand)) return fail(rmError);
            instruction.operation = Op::POP;
            instruction.destination = operand;
            return finish("pop " + operandName(operand));
        }
        if (opcode == 0xC2 || opcode == 0xC3) {
            uint64_t adjustment = 0;
            if (opcode == 0xC2 && !readImmediate(2, adjustment))
                return fail("truncated RET immediate or instruction fetch failed");
            instruction.operation = Op::RET;
            instruction.source = immediateOperand(adjustment, 16);
            return finish(opcode == 0xC2 ? "ret " + operandName(instruction.source) : "ret");
        }
        bool conditional = shortJcc;
        if (opcode == 0x0F) {
            if (secondOpcode < 0x80 || secondOpcode > 0x8F) return fail("unsupported opcode in two-byte map");
            conditional = true;
            instruction.condition = secondOpcode & 15U;
        } else if (shortJcc) {
            instruction.condition = opcode & 15U;
        }
        const unsigned bits = (shortJcc || opcode == 0xEB) ? 8 : 32;
        uint64_t displacement = 0;
        if (!signedImmediate(bits, displacement))
            return fail("truncated relative displacement or instruction fetch failed");
        const uint64_t target = address + instruction.length + displacement;
        instruction.operation = conditional ? Op::JCC : opcode == 0xE8 ? Op::CALL : Op::JMP;
        instruction.source = immediateOperand(target, 64);
        const std::string mnemonic = conditional ? conditions[instruction.condition] :
                                     opcode == 0xE8 ? "call" : "jmp";
        return finish(mnemonic + " " + operandName(instruction.source));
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

    // Group 1 and accumulator-immediate forms share the same operation order.
    using Op = AMD64DecodedInstruction::Operation;
    static constexpr Op groupOps[] = {Op::ADD, Op::OR, Op::ADC, Op::SBB,
                                      Op::AND, Op::SUB, Op::XOR, Op::CMP};
    static constexpr const char* groupNames[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
    const bool groupImmediate = opcode == 0x80 || opcode == 0x81 || opcode == 0x83;
    const bool accumulatorImmediate = opcode <= 0x3D && ((opcode & 7U) == 4 || (opcode & 7U) == 5);
    if (groupImmediate || accumulatorImmediate) {
        const bool byte = opcode == 0x80 || (accumulatorImmediate && (opcode & 7U) == 4);
        const unsigned width = byte ? 8U : (rexPresent && (rex & 8U)) ? 64U : operandOverride ? 16U : 32U;
        unsigned group = 0;
        if (groupImmediate) {
            uint8_t modrm = 0;
            if (!readByte(modrm)) return fail("truncated ModR/M byte or instruction fetch failed");
            group = (modrm >> 3) & 7U;
            if (!decodeRm(modrm, width, instruction.destination)) return fail(rmError);
        } else {
            group = opcode >> 3;
            instruction.destination = regOperand(0, width);
        }
        const unsigned immediateBits = opcode == 0x83 ? 8U : width == 64 ? 32U : width;
        uint64_t value = 0;
        if (!readImmediate(immediateBits / 8, value)) return fail("truncated arithmetic immediate or instruction fetch failed");
        if ((opcode == 0x83 || width == 64) && (value & (1ULL << (immediateBits - 1))))
            value |= ~0ULL << immediateBits;
        instruction.operation = groupOps[group];
        instruction.width = static_cast<uint8_t>(width);
        instruction.source = immediateOperand(value, width);
        instruction.disassembly = std::string(groupNames[group]) + " " + operandName(instruction.destination) +
                                  ", " + operandName(instruction.source);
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
    const bool arithmetic = opcode <= 0x3B && (opcode & 7U) <= 3;
    const bool test = opcode == 0x84 || opcode == 0x85;
    if (!byteMove && !wordMove && !immediateStore && !lea && !arithmetic && !test)
        return fail("unsupported opcode " + formatImmediate(opcode));

    uint8_t modrm = 0;
    if (!readByte(modrm)) return fail("truncated ModR/M byte or instruction fetch failed");
    const unsigned mod = modrm >> 6;
    const unsigned regField = (modrm >> 3) & 7U;
    if (lea && mod == 3) return fail("LEA requires a memory addressing operand");
    if (immediateStore && regField != 0) return fail("unsupported MOV immediate opcode extension");
    const bool byteArithmetic = arithmetic && (opcode & 1U) == 0;
    const unsigned width = (byteMove || opcode == 0xC6 || byteArithmetic || opcode == 0x84) ? 8U :
        ((rexPresent && (rex & 8U)) ? 64U : (operandOverride ? 16U : 32U));
    if (lea && width == 16)
        return fail("16-bit LEA is outside the supported subset");
    const unsigned regCode = regField + ((rexPresent && (rex & 4U)) ? 8U : 0U);
    const bool regHigh = width == 8 && !rexPresent && regField >= 4;
    AMD64Operand reg = regOperand(regHigh ? regCode - 4 : regCode, width, regHigh);
    AMD64Operand rm;
    if (!decodeRm(modrm, width, rm)) return fail(rmError);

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
        const bool rmDestination = opcode == 0x88 || opcode == 0x89 || test ||
            (arithmetic && (opcode & 2U) == 0);
        instruction.destination = rmDestination ? rm : reg;
        instruction.source = rmDestination ? reg : rm;
        if (byteMove || wordMove) {
            instruction.operation = AMD64DecodedInstruction::Operation::MOV;
            mnemonic = "mov";
        } else if (test) {
            instruction.operation = Op::TEST;
            mnemonic = "test";
        } else {
            const unsigned group = opcode >> 3;
            instruction.operation = groupOps[group];
            mnemonic = groupNames[group];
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
    uint64_t finalRip = nextRip;
    bool controlOperation = false;
    std::string branchDetail;
    const uint64_t oldRsp = state_.getRegister(4);
    try {
        using Op = AMD64DecodedInstruction::Operation;
        if (instruction.operation == Op::PUSH || instruction.operation == Op::POP ||
            instruction.operation == Op::JMP || instruction.operation == Op::JCC ||
            instruction.operation == Op::CALL || instruction.operation == Op::RET) {
            // Stage register changes until every ordinary-RAM access has succeeded.
            AMD64State staged = state_;
            const AMD64Operand stack = stackTop();
            const uint64_t rsp = state_.getRegister(4);
            if (instruction.operation == Op::PUSH) {
                const uint64_t value = readOperand(instruction.source, state_, memory, nextRip);
                staged.setRegister(4, rsp - 8);
                writeOperand(stack, staged, memory, nextRip, value);
            } else if (instruction.operation == Op::POP) {
                const uint64_t value = readOperand(stack, state_, memory, nextRip);
                staged.setRegister(4, rsp + 8);
                // A memory destination based on RSP uses the incremented pointer.
                // POP RSP overwrites that increment with the popped value.
                writeOperand(instruction.destination, staged, memory, nextRip, value);
            } else if (instruction.operation == Op::RET) {
                const uint64_t target = readOperand(stack, state_, memory, nextRip);
                validateTarget(target);
                staged.setRegister(4, rsp + 8 + instruction.source.immediate);
                finalRip = target;
            } else {
                const bool taken = instruction.operation != Op::JCC ||
                    conditionHolds(instruction.condition, state_.getRFLAGS());
                branchDetail = taken ? " taken" : " untaken";
                if (taken) {
                    // Indirect operands, including RSP-based addresses, use entry state.
                    const uint64_t target = readOperand(instruction.source, state_, memory, nextRip);
                    validateTarget(target);
                    if (instruction.operation == Op::CALL) {
                        staged.setRegister(4, rsp - 8);
                        writeOperand(stack, staged, memory, nextRip, nextRip);
                    }
                    finalRip = target;
                }
            }
            state_ = staged;
            controlOperation = true;
        } else if (instruction.operation == AMD64DecodedInstruction::Operation::LEA) {
            const uint64_t value = effectiveAddress(instruction.source.memory, state_, nextRip);
            writeOperand(instruction.destination, state_, memory, nextRip, value);
        } else if (instruction.operation == AMD64DecodedInstruction::Operation::MOV) {
            const uint64_t value = readOperand(instruction.source, state_, memory, nextRip);
            writeOperand(instruction.destination, state_, memory, nextRip, value);
        } else if (instruction.operation == Op::INC || instruction.operation == Op::DEC ||
                   instruction.operation == Op::NEG || instruction.operation == Op::NOT) {
            const uint64_t lhs = readOperand(instruction.destination, state_, memory, nextRip);
            const uint64_t mask = widthMask(instruction.width);
            const uint64_t oldCarry = state_.getRFLAGS() & 1ULL;
            const uint64_t value = (instruction.operation == Op::INC ? lhs + 1 :
                                    instruction.operation == Op::DEC ? lhs - 1 :
                                    instruction.operation == Op::NEG ? 0ULL - lhs : ~lhs) & mask;
            writeOperand(instruction.destination, state_, memory, nextRip, value);
            if (instruction.operation == Op::INC || instruction.operation == Op::DEC) {
                const bool inc = instruction.operation == Op::INC;
                updateArithmeticFlags(state_, inc ? Op::ADD : Op::SUB, instruction.width, lhs, 1, value, false);
                state_.setRFLAGS((state_.getRFLAGS() & ~1ULL) | oldCarry);
            } else if (instruction.operation == Op::NEG) {
                updateArithmeticFlags(state_, Op::SUB, instruction.width, 0, lhs, value, false);
            }
        } else if (instruction.operation == Op::BT || instruction.operation == Op::BTS ||
                   instruction.operation == Op::BTR || instruction.operation == Op::BTC) {
            const unsigned width = instruction.width;
            const uint64_t mask = widthMask(width);
            const uint64_t bitMask = width - 1U;
            // Capture the original index before any destination write. This matters when
            // ModR/M.reg and ModR/M.r/m name the same register.
            const uint64_t rawOffset = readOperand(instruction.source, state_, memory, nextRip);
            const unsigned bit = static_cast<unsigned>(rawOffset & bitMask);
            uint64_t flags = state_.getRFLAGS();
            uint64_t original = 0;
            const AMD64Operand& selected = instruction.destination;
            if (selected.kind == AMD64Operand::Kind::Memory) {
                uint64_t address = effectiveAddress(selected.memory, state_, nextRip);
                if (instruction.source.kind == AMD64Operand::Kind::Register) {
                    // A signed register offset selects a storage unit relative to the
                    // decoded base. Compute ceil(|offset|/width) for negative values,
                    // then use unsigned modulo-2^64 address arithmetic.
                    const unsigned offsetWidth = instruction.source.width;
                    const uint64_t offsetMask = widthMask(offsetWidth);
                    const uint64_t offset = rawOffset & offsetMask;
                    const uint64_t sign = 1ULL << (offsetWidth - 1U);
                    uint64_t units = 0;
                    uint64_t delta = 0;
                    if ((offset & sign) != 0) {
                        const uint64_t magnitude = ((~offset) + 1ULL) & offsetMask;
                        units = (magnitude + width - 1U) / width;
                        delta = 0ULL - units * (width / 8U);
                    } else {
                        units = offset / width;
                        delta = units * (width / 8U);
                    }
                    address += delta;
                }
                const size_t size = width / 8U;
                validateLinearRange(address, size);
                uint8_t bytes[8]{};
                memory.Read(address, bytes, size);
                original = 0;
                for (size_t i = 0; i < size; ++i) original |= static_cast<uint64_t>(bytes[i]) << (8U * i);
                const bool modifying = instruction.operation != Op::BT;
                if (modifying) {
                    uint64_t value = original;
                    if (instruction.operation == Op::BTS) value |= 1ULL << bit;
                    else if (instruction.operation == Op::BTR) value &= ~(1ULL << bit);
                    else value ^= 1ULL << bit;
                    for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t>(value >> (8U * i));
                    memory.Write(address, bytes, size);
                }
            } else {
                original = readOperand(selected, state_, memory, nextRip);
                if (instruction.operation != Op::BT) {
                    uint64_t value = original;
                    if (instruction.operation == Op::BTS) value |= 1ULL << bit;
                    else if (instruction.operation == Op::BTR) value &= ~(1ULL << bit);
                    else value ^= 1ULL << bit;
                    writeOperand(selected, state_, memory, nextRip, value & mask);
                }
            }
            setFlag(flags, 1ULL, ((original >> bit) & 1ULL) != 0);
            // CF is defined. ZF and all other non-CF bits retain the entry policy;
            // OF/SF/AF/PF are architecturally undefined and are preserved.
            state_.setRFLAGS(flags);
        } else if (instruction.operation == Op::SHLD || instruction.operation == Op::SHRD) {
            const unsigned width = instruction.width;
            const uint64_t mask = widthMask(width);
            const uint64_t sign = 1ULL << (width - 1);
            const uint64_t dst = readOperand(instruction.destination, state_, memory, nextRip);
            const uint64_t src = readOperand(instruction.source, state_, memory, nextRip);
            const unsigned count = static_cast<unsigned>(readOperand(instruction.count, state_, memory, nextRip))
                                   & (width == 64 ? 63U : 31U);
            const bool left = instruction.operation == Op::SHLD;
            uint64_t value = dst;
            uint64_t flags = state_.getRFLAGS();
            if (count > width) {
                // The result and status flags are undefined. Preserve the entry destination and flags.
            } else if (count != 0) {
                // A full-width shift takes the source directly, avoiding a host shift by 64.
                value = count == width ? src : left
                    ? ((dst << count) | (src >> (width - count))) & mask
                    : ((dst >> count) | (src << (width - count))) & mask;
                const bool carry = left ? ((dst >> (width - count)) & 1ULL) != 0
                                        : ((dst >> (count - 1)) & 1ULL) != 0;
                setFlag(flags, 1ULL, carry);
                setFlag(flags, 1ULL << 2, evenParity(static_cast<uint8_t>(value)));
                setFlag(flags, 1ULL << 6, value == 0);
                setFlag(flags, 1ULL << 7, (value & sign) != 0);
                if (count == 1) setFlag(flags, 1ULL << 11, ((dst ^ value) & sign) != 0);
                // AF and multi-bit OF retain their entry values.
            }
            // Even a zero count performs the width-specific write and checks RAM write access.
            writeOperand(instruction.destination, state_, memory, nextRip, value);
            state_.setRFLAGS(flags);
        } else if (instruction.operation == Op::ROL || instruction.operation == Op::ROR ||
                   instruction.operation == Op::RCL || instruction.operation == Op::RCR ||
                   instruction.operation == Op::SHL || instruction.operation == Op::SHR ||
                   instruction.operation == Op::SAR) {
            const unsigned width = instruction.width;
            const uint64_t mask = widthMask(width);
            const uint64_t sign = 1ULL << (width - 1);
            const uint64_t original = readOperand(instruction.destination, state_, memory, nextRip);
            const unsigned raw = static_cast<unsigned>(readOperand(instruction.source, state_, memory, nextRip));
            const unsigned count = raw & (width == 64 ? 63U : 31U);
            const bool rotate = instruction.operation == Op::ROL || instruction.operation == Op::ROR ||
                                instruction.operation == Op::RCL || instruction.operation == Op::RCR;
            const bool through = instruction.operation == Op::RCL || instruction.operation == Op::RCR;
            const unsigned effective = rotate ? count % (width + (through ? 1U : 0U)) : count;
            uint64_t value = original;
            uint64_t flags = state_.getRFLAGS();
            bool carry = (flags & 1ULL) != 0;
            // Single-bit steps avoid host shifts by the operand width or by larger counts.
            for (unsigned i = 0; i < effective; ++i) {
                const bool top = (value & sign) != 0;
                const bool low = (value & 1ULL) != 0;
                if (instruction.operation == Op::SHL || instruction.operation == Op::ROL ||
                    instruction.operation == Op::RCL) {
                    const bool incoming = instruction.operation == Op::ROL ? top :
                                          instruction.operation == Op::RCL ? carry : false;
                    value = ((value << 1) | static_cast<uint64_t>(incoming)) & mask;
                    carry = top;
                } else {
                    const bool incoming = instruction.operation == Op::ROR ? low :
                                          instruction.operation == Op::RCR ? carry :
                                          instruction.operation == Op::SAR ? top : false;
                    value = (value >> 1) | (incoming ? sign : 0);
                    carry = low;
                }
            }
            if (count != 0) {
                if (rotate) {
                    // ROL/ROR update CF even on a full rotation.
                    if (!through && effective == 0)
                        carry = instruction.operation == Op::ROL ? (value & 1ULL) != 0 : (value & sign) != 0;
                    setFlag(flags, 1ULL, carry);
                    if (count == 1) {
                        const bool overflow = (instruction.operation == Op::ROL || instruction.operation == Op::RCL)
                            ? ((value & sign) != 0) != carry
                            : ((value & sign) != 0) != ((value & (sign >> 1)) != 0);
                        setFlag(flags, 1ULL << 11, overflow);
                    }
                } else {
                    // Preserve undefined AF, OF and (for SHL/SHR at or above width) CF.
                    if (instruction.operation == Op::SAR || count < width) setFlag(flags, 1ULL, carry);
                    setFlag(flags, 1ULL << 2, evenParity(static_cast<uint8_t>(value)));
                    setFlag(flags, 1ULL << 6, value == 0);
                    setFlag(flags, 1ULL << 7, (value & sign) != 0);
                    if (count == 1) {
                        const bool overflow = instruction.operation == Op::SHL ? ((value & sign) != 0) != carry :
                                              instruction.operation == Op::SHR ? (original & sign) != 0 : false;
                        setFlag(flags, 1ULL << 11, overflow);
                    }
                }
            }
            // A checked memory write must succeed before flags are committed.
            writeOperand(instruction.destination, state_, memory, nextRip, value);
            state_.setRFLAGS(flags);
        } else if (instruction.operation != AMD64DecodedInstruction::Operation::NOP) {
            const uint64_t lhs = readOperand(instruction.destination, state_, memory, nextRip);
            const uint64_t rhs = readOperand(instruction.source, state_, memory, nextRip);
            const uint64_t mask = widthMask(instruction.width);
            const bool carryIn = (instruction.operation == Op::ADC || instruction.operation == Op::SBB) &&
                                 (state_.getRFLAGS() & 1ULL);
            uint64_t result = 0;
            switch (instruction.operation) {
                case Op::ADD: result = lhs + rhs; break;
                case Op::ADC: result = lhs + rhs + static_cast<uint64_t>(carryIn); break;
                case Op::SUB:
                case Op::CMP: result = lhs - rhs; break;
                case Op::SBB: result = lhs - rhs - static_cast<uint64_t>(carryIn); break;
                case Op::OR: result = lhs | rhs; break;
                case Op::AND:
                case Op::TEST: result = lhs & rhs; break;
                case Op::XOR: result = lhs ^ rhs; break;
                default: throw std::logic_error("unsupported arithmetic operation");
            }
            result &= mask;
            // The checked ordinary-RAM write completes before flags are changed.
            if (instruction.operation != Op::CMP && instruction.operation != Op::TEST)
                writeOperand(instruction.destination, state_, memory, nextRip, result);
            updateArithmeticFlags(state_, instruction.operation, instruction.width, lhs, rhs, result, carryIn);
        }
    } catch (const std::exception& error) {
        lastDiagnostic_ = "internal stop at " + formatImmediate(oldRIP)
            + ": " + instruction.disassembly + " length=" + std::to_string(instruction.length)
            + " rsp=" + formatImmediate(oldRsp) + " not retired; execution or memory access failed: "
            + std::string(error.what()) + " (no architectural exception delivery performed)";
        return ISAExecutionResult::EXCEPTION;
    }
    state_.setRIP(finalRip);
    lastDiagnostic_ = "executed at " + formatImmediate(oldRIP) + ": " + instruction.disassembly;
    if (controlOperation) {
        lastDiagnostic_ += " length=" + std::to_string(instruction.length) + branchDetail +
            " next=" + formatImmediate(finalRip) + " rsp=" + formatImmediate(oldRsp) +
            "->" + formatImmediate(state_.getRegister(4)) + " retired";
    }
    return ISAExecutionResult::CONTINUE;
}

std::unique_ptr<IISA> createAMD64ISA() {
    return std::make_unique<AMD64ISAPlugin>();
}

} // namespace ia64
