#include "SparcV8ISAPlugin.h"

#include "IMemory.h"
#include "ISAPluginRegistry.h"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace sparcv8 {
namespace {

constexpr uint32_t kStateVersion = 3;
constexpr uint32_t kResetSupervisor = 1U << 7;
constexpr uint32_t kTrapEnable = 1U << 5;
constexpr uint32_t kPreviousSupervisor = 1U << 6;
constexpr uint32_t kICC_MASK = 0x00f00000U;

void setICC(CPUState& state, bool negative, bool zero, bool overflow, bool carry) {
    const uint32_t bits = (negative ? (1U << 23) : 0U) |
        (zero ? (1U << 22) : 0U) |
        (overflow ? (1U << 21) : 0U) |
        (carry ? (1U << 20) : 0U);
    state.setPSR((state.psr() & ~kICC_MASK) | bits);
}

const char* branchConditionName(uint8_t condition) {
    static constexpr const char* names[16] = {
        "bn", "be", "ble", "bl", "bleu", "bcs", "bneg", "bvs",
        "ba", "bne", "bg", "bge", "bgu", "bcc", "bpos", "bvc"
    };
    return names[condition & 0x0fU];
}

bool branchCondition(uint8_t condition, uint32_t psr) {
    const bool n = (psr & (1U << 23)) != 0;
    const bool z = (psr & (1U << 22)) != 0;
    const bool v = (psr & (1U << 21)) != 0;
    const bool c = (psr & (1U << 20)) != 0;
    const bool nv = n != v;
    switch (condition & 0x0fU) {
    case 0: return false;
    case 1: return z;
    case 2: return z || nv;
    case 3: return nv;
    case 4: return c || z;
    case 5: return c;
    case 6: return n;
    case 7: return v;
    case 8: return true;
    case 9: return !z;
    case 10: return !(z || nv);
    case 11: return !nv;
    case 12: return !(c || z);
    case 13: return !c;
    case 14: return !n;
    case 15: return !v;
    }
    return false;
}

void appendU32(std::vector<uint8_t>& bytes, uint32_t value) {
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
    bytes.push_back(static_cast<uint8_t>(value >> 16));
    bytes.push_back(static_cast<uint8_t>(value >> 24));
}

uint32_t readU32(const std::vector<uint8_t>& bytes, size_t& offset) {
    const uint32_t value = static_cast<uint32_t>(bytes[offset]) |
        (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
        (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
        (static_cast<uint32_t>(bytes[offset + 3]) << 24);
    offset += 4;
    return value;
}

std::string registerName(uint8_t index) {
    if (index < 8) return "%g" + std::to_string(index);
    if (index < 16) return "%o" + std::to_string(index - 8);
    if (index < 24) return "%l" + std::to_string(index - 16);
    return "%i" + std::to_string(index - 24);
}

bool isAllocatedArithmeticOp3(uint8_t op3) {
    switch (op3) {
    case 0x00: case 0x01: case 0x02: case 0x03:
    case 0x04: case 0x05: case 0x06: case 0x07:
    case 0x08: case 0x0a: case 0x0b:
    case 0x0c: case 0x0e: case 0x0f:
    case 0x10: case 0x11: case 0x12: case 0x13:
    case 0x14: case 0x15: case 0x16: case 0x17:
    case 0x18: case 0x1a: case 0x1b:
    case 0x1c: case 0x1e: case 0x1f:
    case 0x20: case 0x21: case 0x22: case 0x23:
    case 0x24: case 0x25: case 0x26: case 0x27:
    case 0x28: case 0x29: case 0x2a: case 0x2b:
    case 0x30: case 0x31: case 0x32: case 0x33:
    case 0x34: case 0x35:
    case 0x38: case 0x39: case 0x3a: case 0x3b:
    case 0x3c: case 0x3d:
        return true;
    default:
        return false;
    }
}

bool isAllocatedMemoryOp3(uint8_t op3) {
    switch (op3) {
    case 0x00: case 0x01: case 0x02: case 0x03:
    case 0x04: case 0x05: case 0x06: case 0x07:
    case 0x09: case 0x0a: case 0x0d: case 0x0f:
    case 0x10: case 0x11: case 0x12: case 0x13:
    case 0x14: case 0x15: case 0x16: case 0x17:
    case 0x19: case 0x1a: case 0x1d: case 0x1f:
    case 0x20: case 0x21: case 0x23: case 0x24:
    case 0x25: case 0x27: case 0x30: case 0x31:
    case 0x33: case 0x34: case 0x35: case 0x37:
        return true;
    default:
        return false;
    }
}

std::string op3Name(uint8_t op3) {
    switch (op3) {
    case 0x10: return "addcc";
    case 0x11: return "andcc";
    case 0x12: return "orcc";
    case 0x13: return "xorcc";
    case 0x14: return "subcc";
    case 0x15: return "andncc";
    case 0x16: return "orncc";
    case 0x17: return "xnorcc";
    case 0x08: return "addx";
    case 0x0a: return "umul";
    case 0x0b: return "smul";
    case 0x0c: return "subx";
    case 0x0e: return "udiv";
    case 0x0f: return "sdiv";
    case 0x18: return "addxcc";
    case 0x1a: return "umulcc";
    case 0x1b: return "smulcc";
    case 0x1c: return "subxcc";
    case 0x1e: return "udivcc";
    case 0x1f: return "sdivcc";
    case 0x20: return "taddcc";
    case 0x21: return "tsubcc";
    case 0x22: return "taddcctv";
    case 0x23: return "tsubcctv";
    case 0x24: return "mulscc";
    case 0x25: return "sll";
    case 0x26: return "srl";
    case 0x27: return "sra";
    case 0x28: return "rdy";
    case 0x29: return "rdpsr";
    case 0x2a: return "rdwim";
    case 0x2b: return "rdtbr";
    case 0x30: return "wry";
    case 0x31: return "wrpsr";
    case 0x32: return "wrwim";
    case 0x33: return "wrtbr";
    case 0x34: return "fpop1";
    case 0x35: return "fpop2";
    case 0x38: return "jmpl";
    case 0x39: return "rett";
    case 0x3a: return "tcc";
    case 0x3b: return "flush";
    case 0x3c: return "save";
    case 0x3d: return "restore";
    default: return "op3_" + std::to_string(op3);
    }
}

} // namespace

CPUState::CPUState(uint32_t windowCount)
    : globals_{},
      windowCount_(windowCount),
      windows_(),
      pc_(0),
      npc_(4),
      psr_(kResetSupervisor),
      wim_(0),
      tbr_(0),
      y_(0) {
    if (windowCount < kMinimumWindowCount || windowCount > kMaximumWindowCount) {
        throw std::invalid_argument("SPARC V8 window count must be in [2, 32]");
    }
    windows_.resize(windowCount_);
}

std::unique_ptr<ia64::ISAState> CPUState::clone() const {
    return std::make_unique<CPUState>(*this);
}

void CPUState::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) {
        throw std::invalid_argument("SPARC V8 serialization buffer is null");
    }
    const std::vector<uint8_t> bytes = serializeBytes();
    std::copy(bytes.begin(), bytes.end(), buffer);
}

void CPUState::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) {
        throw std::invalid_argument("SPARC V8 serialization buffer is null");
    }
    std::vector<uint8_t> bytes(getStateSize());
    std::copy(buffer, buffer + bytes.size(), bytes.begin());
    if (!deserializeBytes(bytes)) {
        throw std::invalid_argument("invalid SPARC V8 architectural state image");
    }
}

size_t CPUState::getStateSize() const {
    return 76U + static_cast<size_t>(windowCount_) * 64U;
}

std::vector<uint8_t> CPUState::serializeBytes() const {
    std::vector<uint8_t> bytes;
    bytes.reserve(getStateSize());
    bytes.insert(bytes.end(), {'S', 'P', 'V', '8'});
    appendU32(bytes, kStateVersion);
    appendU32(bytes, windowCount_);
    for (uint32_t value : globals_) appendU32(bytes, value);
    for (const Window& window : windows_) {
        for (uint32_t value : window.inputs) appendU32(bytes, value);
        for (uint32_t value : window.locals) appendU32(bytes, value);
    }
    appendU32(bytes, pc_);
    appendU32(bytes, npc_);
    appendU32(bytes, psr_);
    appendU32(bytes, wim_);
    appendU32(bytes, tbr_);
    appendU32(bytes, y_);
    appendU32(bytes, errorMode_ ? 1U : 0U);
    appendU32(bytes, annulNextInstruction_ ? 1U : 0U);
    return bytes;
}

bool CPUState::deserializeBytes(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 12 ||
        bytes[0] != 'S' || bytes[1] != 'P' || bytes[2] != 'V' || bytes[3] != '8') {
        return false;
    }
    size_t offset = 4;
    const uint32_t version = readU32(bytes, offset);
    if ((version != 2 && version != kStateVersion) || readU32(bytes, offset) != windowCount_) {
        return false;
    }
    const size_t expectedSize = 72U + static_cast<size_t>(windowCount_) * 64U +
        (version == 2 ? 0U : sizeof(uint32_t));
    if (bytes.size() != expectedSize) return false;

    CPUState candidate(windowCount_);
    for (uint32_t& value : candidate.globals_) value = readU32(bytes, offset);
    for (Window& window : candidate.windows_) {
        for (uint32_t& value : window.inputs) value = readU32(bytes, offset);
        for (uint32_t& value : window.locals) value = readU32(bytes, offset);
    }
    candidate.pc_ = readU32(bytes, offset);
    candidate.npc_ = readU32(bytes, offset);
    candidate.psr_ = readU32(bytes, offset);
    candidate.wim_ = readU32(bytes, offset);
    candidate.tbr_ = readU32(bytes, offset);
    candidate.y_ = readU32(bytes, offset);
    const uint32_t errorMode = readU32(bytes, offset);
    candidate.errorMode_ = errorMode != 0;
    const uint32_t annulNext = version == 2 ? 0U : readU32(bytes, offset);
    candidate.annulNextInstruction_ = annulNext != 0;
    if (offset != bytes.size() || (candidate.psr_ & 0x1fU) >= windowCount_ ||
        candidate.globals_[0] != 0 || errorMode > 1 || annulNext > 1 ||
        (candidate.errorMode_ && candidate.annulNextInstruction_) ||
        (candidate.wim_ & ~windowMask()) != 0 ||
        (candidate.errorMode_ && (candidate.psr_ & kTrapEnable))) return false;
    *this = std::move(candidate);
    return true;
}

std::string CPUState::toString() const {
    std::ostringstream out;
    out << "SPARC V8: PC=0x" << std::hex << std::setw(8) << std::setfill('0') << pc_
        << " nPC=0x" << std::setw(8) << npc_
        << " PSR=0x" << std::setw(8) << psr_
        << " WIM=0x" << std::setw(8) << wim_
        << " TBR=0x" << std::setw(8) << tbr_
        << " Y=0x" << std::setw(8) << y_
        << " CWP=" << std::dec << currentWindow()
        << " NWINDOWS=" << windowCount_;
    return out.str();
}

void CPUState::reset() {
    globals_.fill(0);
    std::fill(windows_.begin(), windows_.end(), Window{});
    pc_ = 0;
    npc_ = 4;
    // V8 reset starts in supervisor mode with traps disabled. The remaining
    // register and control state is initialized to zero for deterministic use.
    psr_ = kResetSupervisor;
    wim_ = 0;
    tbr_ = 0;
    y_ = 0;
    errorMode_ = false;
    annulNextInstruction_ = false;
}

bool CPUState::enterTrap(uint8_t trapType) {
    if (errorMode_) return false;
    annulNextInstruction_ = false;
    if ((psr_ & kTrapEnable) == 0) {
        // V8 precise traps with ET=0 enter error mode without standard trap actions.
        errorMode_ = true;
        return false;
    }
    const uint32_t oldPC = pc_;
    const uint32_t oldNPC = npc_;
    const uint32_t nextWindow = (currentWindow() + windowCount_ - 1U) % windowCount_;
    const uint32_t oldSupervisor = (psr_ & kResetSupervisor) ? kPreviousSupervisor : 0U;
    psr_ = (psr_ & ~(0x1fU | kTrapEnable | kPreviousSupervisor)) |
           nextWindow | oldSupervisor | kResetSupervisor;
    writeRegister(17, oldPC);
    writeRegister(18, oldNPC);
    tbr_ = (tbr_ & 0xfffff000U) | (static_cast<uint32_t>(trapType) << 4);
    pc_ = tbr_;
    npc_ = tbr_ + 4U;
    return true;
}

void CPUState::enterRettError(uint8_t trapType) {
    tbr_ = (tbr_ & 0xfffff000U) | (static_cast<uint32_t>(trapType) << 4);
    errorMode_ = true;
}

uint32_t CPUState::readRegister(size_t index) const {
    if (index >= 32) throw std::out_of_range("SPARC V8 register index must be below 32");
    if (index == 0) return 0;
    const uint32_t cwp = currentWindow();
    if (index < 8) return globals_[index];
    if (index < 16) {
        const uint32_t outWindow = (cwp + windowCount_ - 1U) % windowCount_;
        return windows_[outWindow].inputs[index - 8];
    }
    if (index < 24) return windows_[cwp].locals[index - 16];
    return windows_[cwp].inputs[index - 24];
}

void CPUState::writeRegister(size_t index, uint64_t value) {
    if (index >= 32) throw std::out_of_range("SPARC V8 register index must be below 32");
    if (index == 0) return;
    const uint32_t narrowed = static_cast<uint32_t>(value);
    const uint32_t cwp = currentWindow();
    if (index < 8) {
        globals_[index] = narrowed;
    } else if (index < 16) {
        const uint32_t outWindow = (cwp + windowCount_ - 1U) % windowCount_;
        windows_[outWindow].inputs[index - 8] = narrowed;
    } else if (index < 24) {
        windows_[cwp].locals[index - 16] = narrowed;
    } else {
        windows_[cwp].inputs[index - 24] = narrowed;
    }
}

void CPUState::setPSR(uint32_t value) {
    if ((value & 0x1fU) >= windowCount_) {
        throw std::out_of_range("SPARC V8 PSR CWP selects a nonexistent window");
    }
    psr_ = value;
}

ISAPlugin::ISAPlugin() : state_(), decoded_(), lastFault_() {}

std::string ISAPlugin::getName() const { return "SPARC-V8"; }

std::string ISAPlugin::getVersion() const {
    return "SPARC V8 (SAV080SI9308)";
}

void ISAPlugin::reset() {
    state_.reset();
    decoded_ = DecodedInstruction{};
    lastFault_.reset();
}

void ISAPlugin::setState(const ia64::ISAState& state) {
    const auto* sparcState = dynamic_cast<const CPUState*>(&state);
    if (sparcState == nullptr || sparcState->windowCount() != state_.windowCount()) {
        throw std::invalid_argument("incompatible SPARC V8 state");
    }
    state_ = *sparcState;
}

bool ISAPlugin::readGeneralRegister(size_t index, uint64_t& value) const {
    if (index >= 32) return false;
    value = state_.readRegister(index);
    return true;
}

bool ISAPlugin::writeGeneralRegister(size_t index, uint64_t value) {
    if (index >= 32) return false;
    state_.writeRegister(index, value);
    return true;
}

std::vector<uint8_t> ISAPlugin::serialize_state() const {
    return state_.serializeBytes();
}

bool ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    CPUState candidate(state_.windowCount());
    if (!candidate.deserializeBytes(data)) return false;
    state_ = std::move(candidate);
    return true;
}

std::string ISAPlugin::dumpState() const { return state_.toString(); }

bool ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "integer" || feature == "windowed-registers" ||
           feature == "pc-npc" || feature == "big-endian" ||
           feature == "sethi" || feature == "add-sub" || feature == "logical";
}

void ISAPlugin::setFault(ExecutionFaultKind kind, uint32_t address,
                         uint32_t instruction, bool hasInstruction,
                         int expectedTrapType, std::string message) {
    lastFault_ = ExecutionFault{kind, address, instruction, hasInstruction,
                                expectedTrapType, std::move(message)};
}

bool ISAPlugin::fetchWord(ia64::IMemory& memory, uint32_t address, uint32_t& word) {
    if ((address & 3U) != 0) {
        setFault(ExecutionFaultKind::InstructionAddressMisaligned, address, 0,
                 false, 0x07, "instruction address is not four-byte aligned");
        return false;
    }
    const uint64_t size = memory.GetTotalSize();
    if (static_cast<uint64_t>(address) > size || size - address < 4U) {
        setFault(ExecutionFaultKind::InstructionAccess, address, 0, false,
                 0x01, "instruction fetch is outside guest memory");
        return false;
    }
    uint8_t bytes[4]{};
    try {
        memory.Read(address, bytes, sizeof(bytes));
    } catch (const std::exception& error) {
        setFault(ExecutionFaultKind::InstructionAccess, address, 0, false,
                 0x01, std::string("instruction fetch failed: ") + error.what());
        return false;
    } catch (...) {
        setFault(ExecutionFaultKind::InstructionAccess, address, 0, false,
                 0x01, "instruction fetch failed with an unknown memory error");
        return false;
    }
    word = (static_cast<uint32_t>(bytes[0]) << 24) |
           (static_cast<uint32_t>(bytes[1]) << 16) |
           (static_cast<uint32_t>(bytes[2]) << 8) |
           static_cast<uint32_t>(bytes[3]);
    return true;
}

bool ISAPlugin::decodeWord(uint32_t address, uint32_t word,
                           DecodedInstruction& decoded) {
    decoded = DecodedInstruction{};
    decoded.address = address;
    decoded.word = word;
    decoded.rd = static_cast<uint8_t>((word >> 25) & 0x1fU);
    const uint8_t op = static_cast<uint8_t>(word >> 30);

    if (op == 0) {
        const uint8_t op2 = static_cast<uint8_t>((word >> 22) & 0x7U);
        if (op2 == 4) {
            decoded.operation = Operation::Sethi;
            decoded.imm22 = word & 0x3fffffU;
            decoded.mnemonic = (decoded.rd == 0 && decoded.imm22 == 0) ? "nop" : "sethi";
            if (decoded.mnemonic == "nop") {
                decoded.disassembly = "nop";
            } else {
                std::ostringstream text;
                text << "sethi 0x" << std::hex << decoded.imm22 << ", "
                     << registerName(decoded.rd);
                decoded.disassembly = text.str();
            }
            return true;
        }
        if (op2 == 2) {
            decoded.operation = Operation::Branch;
            decoded.annul = ((word >> 29) & 1U) != 0;
            decoded.condition = static_cast<uint8_t>((word >> 25) & 0x0fU);
            uint32_t displacement = word & 0x3fffffU;
            if (displacement & 0x200000U) displacement |= 0xffc00000U;
            decoded.disp22 = static_cast<int32_t>(displacement);
            decoded.mnemonic = branchConditionName(decoded.condition);
            if (decoded.annul) decoded.mnemonic += ",a";
            const uint32_t target = address + (static_cast<uint32_t>(decoded.disp22) << 2U);
            std::ostringstream text;
            text << decoded.mnemonic << " 0x" << std::hex << target;
            decoded.disassembly = text.str();
            return true;
        }
        if (op2 == 6 || op2 == 7) {
            decoded.operation = Operation::Unsupported;
            decoded.mnemonic = op2 == 2 ? "bicc" : (op2 == 6 ? "fbfcc" : "cbccc");
            std::ostringstream text;
            text << decoded.mnemonic << " 0x" << std::hex << (word & 0x3fffffU)
                 << " (control transfer not implemented)";
            decoded.disassembly = text.str();
            return true;
        }
        const char* reason = op2 == 0 ? "UNIMP instruction" : "reserved format-2 op2 encoding";
        setFault(ExecutionFaultKind::IllegalInstruction, address, word, true,
                 0x02, reason);
        return false;
    }

    if (op == 1) {
        decoded.operation = Operation::Unsupported;
        decoded.mnemonic = "call";
        decoded.disassembly = "call (control transfer not implemented)";
        return true;
    }

    if (op == 2) {
        const uint8_t op3 = static_cast<uint8_t>((word >> 19) & 0x3fU);
        decoded.rs1 = static_cast<uint8_t>((word >> 14) & 0x1fU);
        decoded.immediate = ((word >> 13) & 1U) != 0;
        if (decoded.immediate) {
            uint32_t immediate = word & 0x1fffU;
            if (immediate & 0x1000U) immediate |= 0xffffe000U;
            decoded.simm13 = static_cast<int32_t>(immediate);
        } else {
            decoded.rs2 = static_cast<uint8_t>(word & 0x1fU);
        }

        switch (op3) {
        case 0x00: decoded.operation = Operation::Add; decoded.mnemonic = "add"; break;
        case 0x01: decoded.operation = Operation::And; decoded.mnemonic = "and"; break;
        case 0x02: decoded.operation = Operation::Or; decoded.mnemonic = "or"; break;
        case 0x03: decoded.operation = Operation::Xor; decoded.mnemonic = "xor"; break;
        case 0x04: decoded.operation = Operation::Sub; decoded.mnemonic = "sub"; break;
        case 0x05: decoded.operation = Operation::Andn; decoded.mnemonic = "andn"; break;
        case 0x06: decoded.operation = Operation::Orn; decoded.mnemonic = "orn"; break;
        case 0x07: decoded.operation = Operation::Xnor; decoded.mnemonic = "xnor"; break;
        case 0x10: decoded.operation = Operation::AddCC; decoded.mnemonic = "addcc"; break;
        case 0x11: decoded.operation = Operation::AndCC; decoded.mnemonic = "andcc"; break;
        case 0x12: decoded.operation = Operation::OrCC; decoded.mnemonic = "orcc"; break;
        case 0x13: decoded.operation = Operation::XorCC; decoded.mnemonic = "xorcc"; break;
        case 0x14: decoded.operation = Operation::SubCC; decoded.mnemonic = "subcc"; break;
        case 0x15: decoded.operation = Operation::AndnCC; decoded.mnemonic = "andncc"; break;
        case 0x16: decoded.operation = Operation::OrnCC; decoded.mnemonic = "orncc"; break;
        case 0x17: decoded.operation = Operation::XnorCC; decoded.mnemonic = "xnorcc"; break;
        case 0x28:
            decoded.operation = decoded.rs1 == 0 ? Operation::ReadY : Operation::Unsupported;
            decoded.mnemonic = decoded.rs1 == 0 ? "rdy" : "rdasr";
            break;
        case 0x29: decoded.operation = Operation::ReadPSR; decoded.mnemonic = "rdpsr"; break;
        case 0x2a: decoded.operation = Operation::ReadWIM; decoded.mnemonic = "rdwim"; break;
        case 0x2b: decoded.operation = Operation::ReadTBR; decoded.mnemonic = "rdtbr"; break;
        case 0x30:
            decoded.operation = decoded.rd == 0 ? Operation::WriteY : Operation::Unsupported;
            decoded.mnemonic = decoded.rd == 0 ? "wry" : "wrasr";
            break;
        case 0x31: decoded.operation = Operation::WritePSR; decoded.mnemonic = "wrpsr"; break;
        case 0x32: decoded.operation = Operation::WriteWIM; decoded.mnemonic = "wrwim"; break;
        case 0x33: decoded.operation = Operation::WriteTBR; decoded.mnemonic = "wrtbr"; break;
        case 0x38: decoded.operation = Operation::Jmpl; decoded.mnemonic = "jmpl"; break;
        case 0x39: decoded.operation = Operation::Rett; decoded.mnemonic = "rett"; break;
        case 0x3c: decoded.operation = Operation::Save; decoded.mnemonic = "save"; break;
        case 0x3d: decoded.operation = Operation::Restore; decoded.mnemonic = "restore"; break;
        default:
            if (!isAllocatedArithmeticOp3(op3)) {
                std::ostringstream message;
                message << "unallocated SPARC V8 arithmetic op3=0x" << std::hex
                        << static_cast<unsigned>(op3);
                setFault(ExecutionFaultKind::IllegalInstruction, address, word,
                         true, 0x02, message.str());
                return false;
            }
            decoded.operation = Operation::Unsupported;
            decoded.mnemonic = op3Name(op3);
            break;
        }

        const std::string source2 = decoded.immediate
            ? std::to_string(decoded.simm13) : registerName(decoded.rs2);
        if (decoded.operation == Operation::ReadY || decoded.operation == Operation::ReadPSR ||
            decoded.operation == Operation::ReadWIM || decoded.operation == Operation::ReadTBR) {
            decoded.disassembly = decoded.mnemonic + " " + registerName(decoded.rd);
        } else if (decoded.operation == Operation::WriteY || decoded.operation == Operation::WritePSR ||
                   decoded.operation == Operation::WriteWIM || decoded.operation == Operation::WriteTBR) {
            decoded.disassembly = decoded.mnemonic + " " + registerName(decoded.rs1) + ", " + source2;
        } else if (decoded.operation == Operation::Jmpl || decoded.operation == Operation::Rett) {
            decoded.disassembly = decoded.mnemonic + " " + registerName(decoded.rs1) + " + " + source2;
            if (decoded.operation == Operation::Jmpl) decoded.disassembly += ", " + registerName(decoded.rd);
        } else {
            decoded.disassembly = decoded.mnemonic + " " + registerName(decoded.rs1) +
                ", " + source2 + ", " + registerName(decoded.rd);
        }
        return true;
    }

    const uint8_t op3 = static_cast<uint8_t>((word >> 19) & 0x3fU);
    if (op3 == 0x00 || op3 == 0x04) {
        decoded.operation = op3 == 0 ? Operation::LoadWord : Operation::StoreWord;
        decoded.mnemonic = op3 == 0 ? "ld" : "st";
        decoded.rs1 = static_cast<uint8_t>((word >> 14) & 31U);
        decoded.immediate = (word & 0x2000U) != 0;
        decoded.rs2 = static_cast<uint8_t>(word & 31U);
        uint32_t imm = word & 0x1fffU;
        if (imm & 0x1000U) imm |= 0xffffe000U;
        decoded.simm13 = static_cast<int32_t>(imm);
        const std::string addressText = "[" + registerName(decoded.rs1) + " + " +
            (decoded.immediate ? std::to_string(decoded.simm13) : registerName(decoded.rs2)) + "]";
        decoded.disassembly = op3 == 0
            ? "ld " + addressText + ", " + registerName(decoded.rd)
            : "st " + registerName(decoded.rd) + ", " + addressText;
        return true;
    }
    if (!isAllocatedMemoryOp3(op3)) {
        std::ostringstream message;
        message << "unallocated SPARC V8 memory op3=0x" << std::hex
                << static_cast<unsigned>(op3);
        setFault(ExecutionFaultKind::IllegalInstruction, address, word, true,
                 0x02, message.str());
        return false;
    }
    decoded.operation = Operation::Unsupported;
    decoded.mnemonic = "memory-op";
    std::ostringstream text;
    text << "memory-op op3=0x" << std::hex << static_cast<unsigned>(op3)
         << " (memory execution not implemented)";
    decoded.disassembly = text.str();
    return true;
}

ia64::ISADecodeResult ISAPlugin::decode(ia64::IMemory& memory) {
    lastFault_.reset();
    ia64::ISADecodeResult result;
    const uint32_t address = state_.pc();
    result.instructionAddress = address;
    result.instructionLength = 4;
    uint32_t word = 0;
    if (!fetchWord(memory, address, word)) {
        result.disassembly = lastFault_->message;
        return result;
    }
    if (!decodeWord(address, word, decoded_)) {
        result.disassembly = lastFault_->message;
        return result;
    }
    result.valid = true;
    result.disassembly = decoded_.disassembly;
    result.internalData = &decoded_;
    return result;
}

size_t ISAPlugin::getInstructionLength(ia64::IMemory& memory, uint64_t address) {
    lastFault_.reset();
    uint32_t word = 0;
    if (address > UINT32_MAX || !fetchWord(memory, static_cast<uint32_t>(address), word)) {
        return 0;
    }
    return 4;
}

ia64::ISAExecutionResult ISAPlugin::execute(
    ia64::IMemory& memory,
    const ia64::ISADecodeResult& decodeResult) {
    if (state_.inErrorMode()) return ia64::ISAExecutionResult::PROCESSOR_ERROR;
    if (state_.annulNextInstruction()) {
        state_.setAnnulNextInstruction(false);
        return retireSequential();
    }
    if (!decodeResult.valid || decodeResult.internalData != &decoded_ ||
        decoded_.address != state_.pc() || decoded_.operation == Operation::Invalid) {
        if (!lastFault_) {
            setFault(ExecutionFaultKind::IllegalInstruction, state_.pc(), 0,
                     false, 0x02, "missing or stale SPARC V8 decode result");
        }
        return ia64::ISAExecutionResult::EXCEPTION;
    }
    if (decoded_.operation == Operation::Unsupported) {
        setFault(ExecutionFaultKind::UnsupportedInstruction, decoded_.address,
                 decoded_.word, true, -1,
                 decoded_.mnemonic + " is legal SPARC V8 but is not implemented");
        return ia64::ISAExecutionResult::EXCEPTION;
    }

    const Operation op = decoded_.operation;
    const bool supervisor = (state_.psr() & kResetSupervisor) != 0;
    const bool privileged = op == Operation::ReadPSR || op == Operation::ReadWIM ||
        op == Operation::ReadTBR || op == Operation::WritePSR ||
        op == Operation::WriteWIM || op == Operation::WriteTBR;
    if (privileged && !supervisor) {
        return instructionTrap(0x03, ExecutionFaultKind::PrivilegedInstruction, "privileged instruction");
    }
    if (op == Operation::Sethi) {
        state_.writeRegister(decoded_.rd,
            static_cast<uint32_t>(decoded_.imm22 << 10));
    } else {
        const uint32_t lhs = state_.readRegister(decoded_.rs1);
        const uint32_t rhs = decoded_.immediate
            ? static_cast<uint32_t>(decoded_.simm13)
            : state_.readRegister(decoded_.rs2);
        uint32_t value = 0;
        switch (decoded_.operation) {
        case Operation::ReadY: value = state_.y(); break;
        case Operation::ReadPSR: value = state_.psr(); break;
        case Operation::ReadWIM: value = state_.wim(); break;
        case Operation::ReadTBR: value = state_.tbr(); break;
        case Operation::WriteY:
            state_.setY(lhs ^ rhs);
            return retireSequential();
        case Operation::WritePSR: {
            const uint32_t result = lhs ^ rhs;
            if ((result & 31U) >= state_.windowCount()) {
                return instructionTrap(0x02, ExecutionFaultKind::IllegalInstruction, "invalid PSR CWP");
            }
            constexpr uint32_t writable = 0x00f03fffU;
            state_.setPSR((state_.psr() & ~writable) | (result & writable));
            return retireSequential();
        }
        case Operation::WriteWIM:
            state_.setWIM(lhs ^ rhs);
            return retireSequential();
        case Operation::WriteTBR:
            state_.setTBR(((lhs ^ rhs) & 0xfffff000U) | (state_.tbr() & 0xff0U));
            return retireSequential();
        case Operation::Branch: {
            const uint32_t oldNPC = state_.npc();
            const bool taken = branchCondition(decoded_.condition, state_.psr());
            const uint32_t target = decoded_.address +
                (static_cast<uint32_t>(decoded_.disp22) << 2U);
            const bool unconditional = decoded_.condition == 0 || decoded_.condition == 8;
            const bool annulDelay = decoded_.annul && (unconditional || !taken);
            state_.setPC(oldNPC);
            state_.setNPC(taken ? target : oldNPC + 4U);
            state_.setAnnulNextInstruction(annulDelay);
            lastFault_.reset();
            return ia64::ISAExecutionResult::CONTINUE;
        }
        case Operation::Jmpl:
        case Operation::Rett: {
            const uint32_t target = lhs + rhs;
            if (op == Operation::Rett) {
                const uint32_t candidate = (state_.currentWindow() + 1U) % state_.windowCount();
                if (state_.psr() & kTrapEnable) {
                    return instructionTrap(supervisor ? 0x02 : 0x03,
                        supervisor ? ExecutionFaultKind::IllegalInstruction : ExecutionFaultKind::PrivilegedInstruction,
                        "RETT with traps enabled");
                }
                const uint8_t tt = !supervisor ? 0x03 :
                    (state_.wim() & (1U << candidate)) ? 0x06 : (target & 3U) ? 0x07 : 0;
                if (tt) {
                    setFault(tt == 0x03 ? ExecutionFaultKind::PrivilegedInstruction :
                        tt == 0x06 ? ExecutionFaultKind::WindowUnderflow : ExecutionFaultKind::InstructionAddressMisaligned,
                        decoded_.address, decoded_.word, true, tt, "RETT error mode");
                    state_.enterRettError(tt);
                    return ia64::ISAExecutionResult::PROCESSOR_ERROR;
                }
                const uint32_t psr = state_.psr();
                state_.setPSR((psr & ~(31U | kResetSupervisor)) | candidate |
                    ((psr & kPreviousSupervisor) ? kResetSupervisor : 0U) | kTrapEnable);
            } else {
                if (target & 3U) return instructionTrap(0x07, ExecutionFaultKind::InstructionAddressMisaligned,
                                                        "misaligned JMPL target");
                state_.writeRegister(decoded_.rd, state_.pc());
            }
            const uint32_t delay = state_.npc();
            state_.setPC(delay);
            state_.setNPC(target);
            lastFault_.reset();
            return ia64::ISAExecutionResult::CONTINUE;
        }
        case Operation::LoadWord:
        case Operation::StoreWord: {
            const uint32_t address = lhs + rhs;
            if (address & 3U) return instructionTrap(0x07, ExecutionFaultKind::DataAlignment, "unaligned word access");
            const uint64_t size = memory.GetTotalSize();
            if (address > size || size - address < 4U) {
                return instructionTrap(0x09, ExecutionFaultKind::DataAccess, "word access outside guest memory");
            }
            uint8_t bytes[4]{};
            try {
                if (op == Operation::LoadWord) {
                    memory.Read(address, bytes, 4);
                    value = (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
                        (uint32_t(bytes[2]) << 8) | uint32_t(bytes[3]);
                } else {
                    const uint32_t data = state_.readRegister(decoded_.rd);
                    for (unsigned i = 0; i < 4; ++i) bytes[i] = uint8_t(data >> (24U - 8U * i));
                    memory.Write(address, bytes, 4);
                    return retireSequential();
                }
            } catch (...) {
                return instructionTrap(0x09, ExecutionFaultKind::DataAccess, "word memory access denied");
            }
            break;
        }
        case Operation::Save:
        case Operation::Restore: {
            const bool save = decoded_.operation == Operation::Save;
            const uint32_t count = state_.windowCount();
            const uint32_t candidate = (state_.currentWindow() + (save ? count - 1U : 1U)) % count;
            if (state_.wim() & (1U << candidate)) {
                const uint8_t tt = save ? 0x05 : 0x06;
                setFault(save ? ExecutionFaultKind::WindowOverflow : ExecutionFaultKind::WindowUnderflow,
                         decoded_.address, decoded_.word, true, tt,
                         save ? "window overflow" : "window underflow");
                return deliverWindowTrap(tt);
            }
            value = lhs + rhs;
            state_.setPSR((state_.psr() & ~0x1fU) | candidate);
            break;
        }
        case Operation::Add:
        case Operation::AddCC:
            value = lhs + rhs;
            if (op == Operation::AddCC) {
                const bool overflow = ((~(lhs ^ rhs) & (lhs ^ value)) & 0x80000000U) != 0;
                const bool carry = (static_cast<uint64_t>(lhs) + rhs) > UINT32_MAX;
                setICC(state_, (value & 0x80000000U) != 0, value == 0, overflow, carry);
            }
            break;
        case Operation::Sub:
        case Operation::SubCC:
            value = lhs - rhs;
            if (op == Operation::SubCC) {
                const bool overflow = (((lhs ^ rhs) & (lhs ^ value)) & 0x80000000U) != 0;
                const bool borrow = lhs < rhs;
                setICC(state_, (value & 0x80000000U) != 0, value == 0, overflow, borrow);
            }
            break;
        case Operation::And:
        case Operation::AndCC: value = lhs & rhs; break;
        case Operation::Or:
        case Operation::OrCC: value = lhs | rhs; break;
        case Operation::Xor:
        case Operation::XorCC: value = lhs ^ rhs; break;
        case Operation::Andn:
        case Operation::AndnCC: value = lhs & ~rhs; break;
        case Operation::Orn:
        case Operation::OrnCC: value = lhs | ~rhs; break;
        case Operation::Xnor:
        case Operation::XnorCC: value = ~(lhs ^ rhs); break;
        default:
            setFault(ExecutionFaultKind::IllegalInstruction, decoded_.address,
                     decoded_.word, true, 0x02, "invalid decoded SPARC V8 operation");
            return ia64::ISAExecutionResult::EXCEPTION;
        }
        if (op == Operation::AndCC || op == Operation::AndnCC || op == Operation::OrCC ||
            op == Operation::OrnCC || op == Operation::XorCC || op == Operation::XnorCC) {
            setICC(state_, (value & 0x80000000U) != 0, value == 0, false, false);
        }
        state_.writeRegister(decoded_.rd, value);
    }

    return retireSequential();
}

ia64::ISAExecutionResult ISAPlugin::retireSequential() {
    const uint32_t nextPC = state_.npc();
    state_.setPC(nextPC);
    state_.setNPC(nextPC + 4U);
    lastFault_.reset();
    return ia64::ISAExecutionResult::CONTINUE;
}

ia64::ISAExecutionResult ISAPlugin::instructionTrap(uint8_t trapType, ExecutionFaultKind kind,
                                                   const char* message) {
    setFault(kind, decoded_.address, decoded_.word, true, trapType, message);
    return deliverWindowTrap(trapType);
}

ia64::ISAExecutionResult ISAPlugin::step(ia64::IMemory& memory) {
    if (state_.inErrorMode()) return ia64::ISAExecutionResult::PROCESSOR_ERROR;
    if (state_.annulNextInstruction()) {
        state_.setAnnulNextInstruction(false);
        return retireSequential();
    }
    const ia64::ISADecodeResult result = decode(memory);
    if (!result.valid) return ia64::ISAExecutionResult::EXCEPTION;
    return execute(memory, result);
}

ia64::ISAExecutionResult ISAPlugin::deliverWindowTrap(uint8_t trapType) {
    return state_.enterTrap(trapType) ? ia64::ISAExecutionResult::TRAP
                                     : ia64::ISAExecutionResult::PROCESSOR_ERROR;
}

std::string ISAPlugin::disassemble(ia64::IMemory& memory, uint64_t address) {
    if (address > UINT32_MAX) return "instruction address exceeds SPARC V8 address width";
    const uint32_t previousPC = state_.pc();
    state_.setPC(static_cast<uint32_t>(address));
    const ia64::ISADecodeResult result = decode(memory);
    state_.setPC(previousPC);
    return result.disassembly;
}

namespace {
std::unique_ptr<ia64::IISA> createPlugin(void*) {
    return std::make_unique<ISAPlugin>();
}

struct RegisterPlugin {
    RegisterPlugin() {
        ia64::ISAPluginRegistry::instance().registerISA("SPARC-V8", createPlugin);
    }
} registerPlugin;
} // namespace

} // namespace sparcv8
