#include "SPARC64ISAPlugin.h"

#include "IMemory.h"
#include "ISAPluginRegistry.h"

#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace ia64 {
namespace {

constexpr size_t kSerializedSize = 1116;
constexpr uint32_t kStateVersion = 1;
constexpr uint8_t kOpFormat2 = 0;
constexpr uint8_t kOpFormat3 = 2;
constexpr uint8_t kOpLoadStore = 3;

void writeU32BE(uint8_t* buffer, size_t& offset, uint32_t value) {
    buffer[offset++] = static_cast<uint8_t>(value >> 24);
    buffer[offset++] = static_cast<uint8_t>(value >> 16);
    buffer[offset++] = static_cast<uint8_t>(value >> 8);
    buffer[offset++] = static_cast<uint8_t>(value);
}

void writeU64BE(uint8_t* buffer, size_t& offset, uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buffer[offset++] = static_cast<uint8_t>(value >> shift);
    }
}

uint32_t readU32BE(const uint8_t* buffer, size_t& offset) {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value = (value << 8) | buffer[offset++];
    }
    return value;
}

uint64_t readU64BE(const uint8_t* buffer, size_t& offset) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | buffer[offset++];
    }
    return value;
}

std::string registerName(uint8_t reg) {
    if (reg < 8) return "%g" + std::to_string(reg);
    if (reg < 16) return "%o" + std::to_string(reg - 8);
    if (reg < 24) return "%l" + std::to_string(reg - 16);
    return "%i" + std::to_string(reg - 24);
}

int64_t signExtend13Local(uint16_t value) {
    const uint16_t immediate = static_cast<uint16_t>(value & 0x1fffU);
    return (immediate & 0x1000U) != 0
        ? static_cast<int64_t>(immediate) - 0x2000
        : static_cast<int64_t>(immediate);
}

std::string instructionText(const uint32_t word, uint8_t op, uint8_t op2, uint8_t op3,
                            uint8_t rd, uint8_t rs1, bool immediate) {
    std::ostringstream text;
    if (op == kOpFormat2 && op2 == 4) {
        const uint32_t imm22 = word & 0x3fffffU;
        if (rd == 0 && imm22 == 0) return "nop";
        text << "sethi 0x" << std::hex << imm22 << ", " << registerName(rd);
        return text.str();
    }

    if (op == kOpFormat3) {
        const char* mnemonic = nullptr;
        switch (op3) {
            case 0x00: mnemonic = "add"; break;
            case 0x01: mnemonic = "and"; break;
            case 0x02: mnemonic = "or"; break;
            case 0x03: mnemonic = "xor"; break;
            case 0x04: mnemonic = "sub"; break;
            case 0x25: mnemonic = "sllx"; break;
            case 0x26: mnemonic = "srlx"; break;
            case 0x27: mnemonic = "srax"; break;
            case 0x09: mnemonic = "mulx"; break;
            default: break;
        }
        if (mnemonic != nullptr) {
            text << mnemonic << ' ' << registerName(rs1) << ", ";
            if (immediate && op3 >= 0x25 && op3 <= 0x27) {
                text << (word & 0x3fU);
            } else if (immediate) {
                const uint16_t operand = static_cast<uint16_t>(word & 0x1fffU);
                text << signExtend13Local(operand);
            } else {
                text << registerName(static_cast<uint8_t>(word & 0x1fU));
            }
            text << ", " << registerName(rd);
            return text.str();
        }
    }

    text << ".word 0x" << std::hex << std::setw(8) << std::setfill('0') << word;
    return text.str();
}

std::unique_ptr<IISA> createSPARC64ISA(void*) {
    return std::make_unique<SPARC64ISAPlugin>();
}

struct SPARC64AutoRegistrar {
    SPARC64AutoRegistrar() {
        ISAPluginRegistry::instance().registerISA("SPARC64", createSPARC64ISA);
    }
} sparc64AutoRegistrar;

} // namespace

SPARC64ISAState::SPARC64ISAState() {
    reset();
}

std::unique_ptr<ISAState> SPARC64ISAState::clone() const {
    return std::make_unique<SPARC64ISAState>(*this);
}

size_t SPARC64ISAState::getStateSize() const {
    return kSerializedSize;
}

void SPARC64ISAState::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) {
        throw std::invalid_argument("SPARC64 state serialize received a null buffer");
    }

    size_t offset = 0;
    buffer[offset++] = 'S';
    buffer[offset++] = '9';
    buffer[offset++] = 'S';
    buffer[offset++] = 'T';
    writeU32BE(buffer, offset, kStateVersion);
    buffer[offset++] = cwp_;
    buffer[offset++] = ccr_;
    buffer[offset++] = 0;
    buffer[offset++] = 0;
    writeU64BE(buffer, offset, pc_);
    writeU64BE(buffer, offset, npc_);

    for (uint64_t value : globals_) writeU64BE(buffer, offset, value);
    for (const auto& window : locals_) {
        for (uint64_t value : window) writeU64BE(buffer, offset, value);
    }
    for (const auto& window : outs_) {
        for (uint64_t value : window) writeU64BE(buffer, offset, value);
    }

    if (offset != kSerializedSize) {
        throw std::logic_error("SPARC64 state serializer size mismatch");
    }
}

void SPARC64ISAState::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) {
        throw std::invalid_argument("SPARC64 state deserialize received a null buffer");
    }

    size_t offset = 0;
    if (buffer[offset++] != 'S' || buffer[offset++] != '9' ||
        buffer[offset++] != 'S' || buffer[offset++] != 'T') {
        throw std::invalid_argument("Invalid SPARC64 state signature");
    }
    if (readU32BE(buffer, offset) != kStateVersion) {
        throw std::invalid_argument("Unsupported SPARC64 state version");
    }

    const uint8_t newCwp = buffer[offset++];
    const uint8_t newCcr = buffer[offset++];
    const uint8_t reserved0 = buffer[offset++];
    const uint8_t reserved1 = buffer[offset++];
    if (newCwp >= WindowCount || reserved0 != 0 || reserved1 != 0) {
        throw std::invalid_argument("Invalid SPARC64 state control fields");
    }

    const uint64_t newPC = readU64BE(buffer, offset);
    const uint64_t newNPC = readU64BE(buffer, offset);
    std::array<uint64_t, 8> newGlobals{};
    std::array<std::array<uint64_t, 8>, WindowCount> newLocals{};
    std::array<std::array<uint64_t, 8>, WindowCount> newOuts{};
    for (uint64_t& value : newGlobals) value = readU64BE(buffer, offset);
    for (auto& window : newLocals) {
        for (uint64_t& value : window) value = readU64BE(buffer, offset);
    }
    for (auto& window : newOuts) {
        for (uint64_t& value : window) value = readU64BE(buffer, offset);
    }
    if (offset != kSerializedSize || newGlobals[0] != 0) {
        throw std::invalid_argument("Invalid SPARC64 serialized register data");
    }

    cwp_ = newCwp;
    ccr_ = newCcr;
    pc_ = newPC;
    npc_ = newNPC;
    globals_ = newGlobals;
    locals_ = newLocals;
    outs_ = newOuts;
}

std::string SPARC64ISAState::toString() const {
    std::ostringstream text;
    text << "SPARC V9 state: PC=0x" << std::hex << pc_
         << " nPC=0x" << npc_ << " CWP=" << std::dec << static_cast<unsigned>(cwp_)
         << " CCR=0x" << std::hex << static_cast<unsigned>(ccr_) << '\n';
    for (size_t reg = 0; reg < 32; ++reg) {
        text << "  " << registerName(static_cast<uint8_t>(reg)) << "=0x"
             << std::hex << readRegister(reg) << ((reg % 4 == 3) ? '\n' : ' ');
    }
    return text.str();
}

void SPARC64ISAState::reset() {
    globals_.fill(0);
    for (auto& window : locals_) window.fill(0);
    for (auto& window : outs_) window.fill(0);
    cwp_ = 0;
    ccr_ = 0;
    pc_ = 0;
    npc_ = 4;
}

uint64_t SPARC64ISAState::readRegister(size_t index) const {
    if (index >= 32) throw std::out_of_range("SPARC64 register index out of range");
    if (index == 0) return 0;
    if (index < 8) return globals_[index];
    if (index < 16) return outs_[cwp_][index - 8];
    if (index < 24) return locals_[cwp_][index - 16];

    const size_t previousWindow = (static_cast<size_t>(cwp_) + WindowCount - 1) % WindowCount;
    return outs_[previousWindow][index - 24];
}

void SPARC64ISAState::writeRegister(size_t index, uint64_t value) {
    if (index >= 32) throw std::out_of_range("SPARC64 register index out of range");
    if (index == 0) return;
    if (index < 8) {
        globals_[index] = value;
    } else if (index < 16) {
        outs_[cwp_][index - 8] = value;
    } else if (index < 24) {
        locals_[cwp_][index - 16] = value;
    } else {
        const size_t previousWindow = (static_cast<size_t>(cwp_) + WindowCount - 1) % WindowCount;
        outs_[previousWindow][index - 24] = value;
    }
}

void SPARC64ISAState::setCWP(uint8_t cwp) {
    if (cwp >= WindowCount) throw std::out_of_range("SPARC64 CWP is outside configured window count");
    cwp_ = cwp;
}

void SPARC64ISAPlugin::reset() {
    state_.reset();
    decoded_ = DecodedInstruction{};
    lastDiagnostic_.clear();
}

ISADecodeResult SPARC64ISAPlugin::decode(IMemory& memory) {
    return decodeAt(memory, state_.getPC());
}

size_t SPARC64ISAPlugin::getInstructionLength(IMemory&, uint64_t) {
    return 4;
}

ISADecodeResult SPARC64ISAPlugin::decodeAt(IMemory& memory, uint64_t address) {
    uint8_t bytes[4]{};
    memory.Read(address, bytes, sizeof(bytes));
    decoded_.word = (static_cast<uint32_t>(bytes[0]) << 24) |
                    (static_cast<uint32_t>(bytes[1]) << 16) |
                    (static_cast<uint32_t>(bytes[2]) << 8) |
                    static_cast<uint32_t>(bytes[3]);
    decoded_.op = static_cast<uint8_t>((decoded_.word >> 30) & 0x03U);
    decoded_.op2 = static_cast<uint8_t>((decoded_.word >> 22) & 0x07U);
    decoded_.op3 = static_cast<uint8_t>((decoded_.word >> 19) & 0x3fU);
    decoded_.rd = static_cast<uint8_t>((decoded_.word >> 25) & 0x1fU);
    decoded_.rs1 = static_cast<uint8_t>((decoded_.word >> 14) & 0x1fU);
    decoded_.rs2 = static_cast<uint8_t>(decoded_.word & 0x1fU);
    decoded_.immediate = ((decoded_.word >> 13) & 1U) != 0;

    ISADecodeResult result;
    result.instructionAddress = address;
    result.instructionLength = 4;
    result.internalData = &decoded_;

    bool defined = true;
    if (decoded_.op == kOpFormat2) {
        defined = decoded_.op2 != 7;
    } else if (decoded_.op == kOpFormat3) {
        defined = isDefinedArithmeticOp3(decoded_.op3);
        if (defined && decoded_.op3 >= 0x25 && decoded_.op3 <= 0x27 && decoded_.immediate) {
            const bool extended = ((decoded_.word >> 12) & 1U) != 0;
            const bool reservedShiftBitsClear = (decoded_.word & 0x0fc0U) == 0;
            defined = extended ? reservedShiftBitsClear : ((decoded_.word & 0x1fe0U) == 0);
        }
    } else if (decoded_.op == kOpLoadStore) {
        defined = isDefinedMemoryOp3(decoded_.op3);
    }

    result.valid = defined;
    result.disassembly = instructionText(decoded_.word, decoded_.op, decoded_.op2,
                                         decoded_.op3, decoded_.rd, decoded_.rs1,
                                         decoded_.immediate);
    if (!defined) {
        std::ostringstream text;
        text << "Reserved or illegal SPARC V9 encoding 0x" << std::hex << std::setw(8)
             << std::setfill('0') << decoded_.word << " at PC 0x" << address;
        lastDiagnostic_ = text.str();
        result.disassembly += " (reserved)";
    } else {
        lastDiagnostic_.clear();
    }
    return result;
}

ISAExecutionResult SPARC64ISAPlugin::execute(IMemory&, const ISADecodeResult& decodeResult) {
    if (!decodeResult.valid || decodeResult.internalData != &decoded_ ||
        decodeResult.instructionAddress != state_.getPC()) {
        lastDiagnostic_ = "Stale or invalid SPARC64 decoded instruction";
        return ISAExecutionResult::EXCEPTION;
    }

    const uint32_t word = decoded_.word;
    uint64_t resultValue = 0;
    bool implemented = false;
    if (decoded_.op == kOpFormat2 && decoded_.op2 == 4) {
        const uint64_t imm22 = word & 0x3fffffU;
        resultValue = (imm22 << 10) & 0xffffffffULL;
        state_.writeRegister(decoded_.rd, resultValue);
        implemented = true;
    } else if (decoded_.op == kOpFormat3) {
        const uint64_t lhs = state_.readRegister(decoded_.rs1);
        uint64_t rhs = 0;
        const bool isShift = decoded_.op3 >= 0x25 && decoded_.op3 <= 0x27;
        uint32_t shiftCount = 0;
        if (isShift) {
            const bool xBit = ((word >> 12) & 1U) != 0;
            if (!decoded_.immediate || !xBit) {
                lastDiagnostic_ = "Valid SPARC V9 shift encoding is not implemented by this profile";
                return ISAExecutionResult::EXCEPTION;
            }
            shiftCount = word & 0x3fU;
            rhs = shiftCount;
        } else if (decoded_.immediate) {
            rhs = static_cast<uint64_t>(signExtend13(static_cast<uint16_t>(word & 0x1fffU)));
        } else {
            rhs = state_.readRegister(decoded_.rs2);
        }

        switch (decoded_.op3) {
            case 0x00: resultValue = lhs + rhs; implemented = true; break;
            case 0x01: resultValue = lhs & rhs; implemented = true; break;
            case 0x02: resultValue = lhs | rhs; implemented = true; break;
            case 0x03: resultValue = lhs ^ rhs; implemented = true; break;
            case 0x04: resultValue = lhs - rhs; implemented = true; break;
            case 0x25: resultValue = lhs << shiftCount; implemented = true; break;
            case 0x26: resultValue = lhs >> shiftCount; implemented = true; break;
            case 0x27:
                if (shiftCount == 0 || (lhs & (uint64_t{1} << 63)) == 0) {
                    resultValue = lhs >> shiftCount;
                } else {
                    resultValue = (lhs >> shiftCount) | (~uint64_t{0} << (64U - shiftCount));
                }
                implemented = true;
                break;
            default: break;
        }
        if (implemented) state_.writeRegister(decoded_.rd, resultValue);
    }

    if (!implemented) {
        std::ostringstream text;
        text << "Valid SPARC V9 instruction is unsupported by this profile: 0x"
             << std::hex << std::setw(8) << std::setfill('0') << word;
        lastDiagnostic_ = text.str();
        return ISAExecutionResult::EXCEPTION;
    }

    const uint64_t nextPC = state_.getNPC();
    state_.setPCAndNPC(nextPC, nextPC + 4U);
    lastDiagnostic_.clear();
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult SPARC64ISAPlugin::step(IMemory& memory) {
    const ISADecodeResult decoded = decode(memory);
    if (!decoded.valid) return ISAExecutionResult::EXCEPTION;
    return execute(memory, decoded);
}

void SPARC64ISAPlugin::setState(const ISAState& state) {
    const auto* sparcState = dynamic_cast<const SPARC64ISAState*>(&state);
    if (sparcState == nullptr) throw std::invalid_argument("State is not SPARC64 state");
    state_ = *sparcState;
}

std::vector<uint8_t> SPARC64ISAPlugin::serialize_state() const {
    std::vector<uint8_t> bytes(state_.getStateSize());
    state_.serialize(bytes.data());
    return bytes;
}

bool SPARC64ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (data.size() != state_.getStateSize()) return false;
    try {
        SPARC64ISAState restored;
        restored.deserialize(data.data());
        state_ = restored;
        lastDiagnostic_.clear();
        return true;
    } catch (const std::exception& error) {
        lastDiagnostic_ = std::string("Invalid SPARC64 serialized state: ") + error.what();
        return false;
    }
}

std::string SPARC64ISAPlugin::dumpState() const {
    return state_.toString();
}

std::string SPARC64ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    const ISADecodeResult result = decodeAt(memory, address);
    return result.disassembly;
}

bool SPARC64ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "integer-basic" || feature == "register-window-mapping" ||
           feature == "pc-npc" || feature == "big-endian-fetch" ||
           feature == "state-serialization";
}

bool SPARC64ISAPlugin::readGeneralRegister(size_t index, uint64_t& value) const {
    if (index >= 32) return false;
    value = state_.readRegister(index);
    return true;
}

bool SPARC64ISAPlugin::writeGeneralRegister(size_t index, uint64_t value) {
    if (index >= 32) return false;
    state_.writeRegister(index, value);
    return true;
}

bool SPARC64ISAPlugin::isDefinedArithmeticOp3(uint8_t op3) {
    switch (op3) {
        case 0x19: // Reserved by the V9 op3 map.
        case 0x1d:
        case 0x29:
        case 0x33:
        case 0x3f:
            return false;
        default:
            return true;
    }
}

bool SPARC64ISAPlugin::isDefinedMemoryOp3(uint8_t op3) {
    switch (op3) {
        case 0x0c:
        case 0x1c:
        case 0x28:
        case 0x29:
        case 0x2a:
        case 0x2b:
        case 0x2c:
        case 0x2e:
        case 0x2f:
        case 0x31:
        case 0x35:
        case 0x38:
        case 0x39:
        case 0x3a:
        case 0x3b:
        case 0x3f:
            return false;
        default:
            return true;
    }
}

int64_t SPARC64ISAPlugin::signExtend13(uint16_t value) {
    const uint16_t immediate = static_cast<uint16_t>(value & 0x1fffU);
    if ((immediate & 0x1000U) != 0) {
        return static_cast<int64_t>(immediate) - 0x2000;
    }
    return static_cast<int64_t>(immediate);
}

} // namespace ia64
