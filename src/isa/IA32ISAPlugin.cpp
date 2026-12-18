#include "IA32ISAPlugin.h"
#include "ISAPluginRegistry.h"
#include <algorithm>
#include <bit>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace ia64 {
namespace {

constexpr uint32_t kCr0ProtectedModeEnable = 1U;
constexpr uint8_t kSegmentFlagDefault32 = 1U << 2;
constexpr uint8_t kSegmentFlagGranularity = 1U << 3;
constexpr size_t kMaximumInstructionLength = 15;

void put16(std::vector<uint8_t>& bytes, size_t& offset, uint16_t value) {
    bytes[offset++] = static_cast<uint8_t>(value);
    bytes[offset++] = static_cast<uint8_t>(value >> 8);
}

void put32(std::vector<uint8_t>& bytes, size_t& offset, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        bytes[offset++] = static_cast<uint8_t>(value >> shift);
    }
}

uint16_t get16(const uint8_t* bytes, size_t& offset) {
    const uint16_t value = static_cast<uint16_t>(bytes[offset]) |
                           (static_cast<uint16_t>(bytes[offset + 1]) << 8);
    offset += 2;
    return value;
}

uint32_t get32(const uint8_t* bytes, size_t& offset) {
    uint32_t value = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        value |= static_cast<uint32_t>(bytes[offset++]) << shift;
    }
    return value;
}

bool isSegmentPrefix(uint8_t byte) {
    return byte == 0x26 || byte == 0x2E || byte == 0x36 || byte == 0x3E ||
           byte == 0x64 || byte == 0x65;
}

bool isRecognizedPrefix(uint8_t byte) {
    return byte == 0x66 || byte == 0x67 || byte == 0xF0 || byte == 0xF2 ||
           byte == 0xF3 || isSegmentPrefix(byte);
}

bool isSupportedOpcode(uint8_t opcode) {
    return opcode == 0x90 || (opcode >= 0xB0 && opcode <= 0xBF) ||
           (opcode >= 0x88 && opcode <= 0x8B) ||
           (opcode < 0x40 && (opcode & 7U) <= 5) ||
           (opcode >= 0x40 && opcode <= 0x4F) ||
           opcode == 0x80 || opcode == 0x81 || opcode == 0x83 ||
           opcode == 0x84 || opcode == 0x85 || opcode == 0xA8 || opcode == 0xA9 ||
           opcode == 0xF6 || opcode == 0xF7 || opcode == 0xFE || opcode == 0xFF;
}

bool isArithmeticOpcode(uint8_t opcode) {
    return (opcode < 0x40 && (opcode & 7U) <= 5) ||
           (opcode >= 0x40 && opcode <= 0x4F) || opcode == 0x80 || opcode == 0x81 ||
           opcode == 0x83 || opcode == 0x84 || opcode == 0x85 ||
           opcode == 0xA8 || opcode == 0xA9 || opcode == 0xF6 || opcode == 0xF7 ||
           opcode == 0xFE || opcode == 0xFF;
}

constexpr uint32_t kCF = 1U << 0, kPF = 1U << 2, kAF = 1U << 4;
constexpr uint32_t kZF = 1U << 6, kSF = 1U << 7, kOF = 1U << 11;
constexpr uint32_t kArithmeticFlags = kCF | kPF | kAF | kZF | kSF | kOF;

uint32_t resultFlags(uint32_t result, unsigned width) {
    uint32_t flags = 0;
    if (result == 0) flags |= kZF;
    if (result & (uint32_t{1} << (width - 1))) flags |= kSF;
    if ((std::popcount(result & 0xFFU) & 1) == 0) flags |= kPF;
    return flags;
}

struct ArithmeticResult {
    uint32_t value;
    uint32_t flags;
};

ArithmeticResult arithmetic(uint32_t a, uint32_t b, unsigned carry,
                            unsigned width, bool subtract) {
    const uint64_t modulus = uint64_t{1} << width;
    const uint64_t mask = modulus - 1;
    const uint64_t left = a & mask, right = b & mask;
    const uint64_t operand = right + carry;
    const uint64_t wide = subtract ? left + modulus - operand : left + operand;
    const uint32_t value = static_cast<uint32_t>(wide & mask);
    const uint32_t sign = uint32_t{1} << (width - 1);
    uint32_t flags = resultFlags(value, width);
    if (subtract ? left < operand : wide >= modulus) flags |= kCF;
    if ((a ^ b ^ value) & 0x10U) flags |= kAF;
    if ((subtract ? (a ^ b) & (a ^ value) : ~(a ^ b) & (a ^ value)) & sign)
        flags |= kOF;
    return {value, flags};
}

bool isKnownUnimplementedOpcode(uint8_t opcode) {
    // These encodings are unambiguously defined in legacy IA-32 mode. They are
    // deliberately identified as valid and unsupported instead of being
    // mistaken for NOPs or being labelled invalid.
    return (opcode >= 0x50 && opcode <= 0x5F) ||
           (opcode >= 0xA0 && opcode <= 0xAF) ||
           (opcode >= 0xD8 && opcode <= 0xDF) ||
           opcode == 0x0F || opcode == 0x68 || opcode == 0x6A ||
           opcode == 0xC2 || opcode == 0xC3 || opcode == 0xC9 ||
           opcode == 0xCC || opcode == 0xCD || opcode == 0xE8 ||
           opcode == 0xE9 || opcode == 0xEB || opcode == 0xF4 ||
           opcode == 0xF5 || (opcode >= 0xF8 && opcode <= 0xFD);
}

std::string hexValue(uint32_t value, unsigned width) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setfill('0') << std::setw(static_cast<int>(width))
        << value;
    return out.str();
}

const char* registerName(uint8_t index, uint8_t width, bool byteEncoding) {
    static constexpr const char* names32[] = {
        "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    static constexpr const char* names16[] = {
        "ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
    static constexpr const char* names8[] = {
        "al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"};
    if (byteEncoding || width == 8) return names8[index & 7U];
    if (width == 16) return names16[index & 7U];
    return names32[index & 7U];
}

} // namespace

IA32ISAState::IA32ISAState() {
    reset();
}

std::unique_ptr<ISAState> IA32ISAState::clone() const {
    return std::make_unique<IA32ISAState>(*this);
}

void IA32ISAState::reset() {
    profile_ = IA32ExecutionProfile::UNINITIALIZED;
    cr0_ = 0;
    eip_ = 0;
    eflags_ = kEflagsReservedOne;
    gpr_.fill(0);
    segments_.fill(IA32SegmentState{});
}

bool IA32ISAState::configureFlat32Fixture(uint32_t entryPoint, uint32_t stackPointer) {
    reset();
    profile_ = IA32ExecutionProfile::FLAT32_FIXTURE;
    cr0_ = kCr0ProtectedModeEnable;
    eip_ = entryPoint;
    gpr_[4] = stackPointer;

    const auto installFlatCache = [](IA32SegmentState& segment,
                                     uint16_t selector,
                                     uint16_t accessRights) {
        segment.selector = selector;
        segment.base = 0;
        segment.effectiveLimit = std::numeric_limits<uint32_t>::max();
        segment.accessRights = accessRights;
        segment.attributes = kSegmentFlagDefault32 | kSegmentFlagGranularity;
        segment.valid = true;
    };

    installFlatCache(segments_[static_cast<size_t>(IA32Segment::ES)], 0x10, 0x92);
    installFlatCache(segments_[static_cast<size_t>(IA32Segment::CS)], 0x08, 0x9A);
    installFlatCache(segments_[static_cast<size_t>(IA32Segment::SS)], 0x10, 0x92);
    installFlatCache(segments_[static_cast<size_t>(IA32Segment::DS)], 0x10, 0x92);
    installFlatCache(segments_[static_cast<size_t>(IA32Segment::FS)], 0x10, 0x92);
    installFlatCache(segments_[static_cast<size_t>(IA32Segment::GS)], 0x10, 0x92);
    return true;
}

void IA32ISAState::setEFLAGS(uint32_t value) {
    eflags_ = (value & kEflagsAllowedMask) | kEflagsReservedOne;
}

uint32_t IA32ISAState::readGPR32(size_t index) const {
    if (index >= kGeneralRegisterCount) {
        throw std::out_of_range("IA-32 general register index out of range");
    }
    return gpr_[index];
}

void IA32ISAState::writeGPR32(size_t index, uint32_t value) {
    if (index >= kGeneralRegisterCount) {
        throw std::out_of_range("IA-32 general register index out of range");
    }
    gpr_[index] = value;
}

uint16_t IA32ISAState::readGPR16(size_t index) const {
    return static_cast<uint16_t>(readGPR32(index));
}

void IA32ISAState::writeGPR16(size_t index, uint16_t value) {
    const uint32_t current = readGPR32(index);
    writeGPR32(index, (current & 0xFFFF0000U) | value);
}

uint8_t IA32ISAState::readGPR8(uint8_t encoding) const {
    if (encoding >= 8) {
        throw std::out_of_range("IA-32 byte register encoding out of range");
    }
    const size_t index = encoding & 3U;
    const unsigned shift = encoding < 4 ? 0U : 8U;
    return static_cast<uint8_t>(readGPR32(index) >> shift);
}

void IA32ISAState::writeGPR8(uint8_t encoding, uint8_t value) {
    if (encoding >= 8) {
        throw std::out_of_range("IA-32 byte register encoding out of range");
    }
    const size_t index = encoding & 3U;
    const unsigned shift = encoding < 4 ? 0U : 8U;
    const uint32_t mask = 0xFFU << shift;
    const uint32_t current = readGPR32(index);
    writeGPR32(index, (current & ~mask) | (static_cast<uint32_t>(value) << shift));
}

IA32SegmentState& IA32ISAState::segment(IA32Segment index) {
    const size_t slot = static_cast<size_t>(index);
    if (slot >= segments_.size()) {
        throw std::out_of_range("IA-32 segment index out of range");
    }
    return segments_[slot];
}

const IA32SegmentState& IA32ISAState::segment(IA32Segment index) const {
    const size_t slot = static_cast<size_t>(index);
    if (slot >= segments_.size()) {
        throw std::out_of_range("IA-32 segment index out of range");
    }
    return segments_[slot];
}

void IA32ISAState::serialize(uint8_t* buffer) const {
    if (buffer == nullptr) {
        throw std::invalid_argument("Null IA-32 state serialization buffer");
    }
    std::vector<uint8_t> bytes(kSerializedSize, 0);
    size_t offset = 0;
    bytes[offset++] = 'G';
    bytes[offset++] = 'X';
    bytes[offset++] = '3';
    bytes[offset++] = '2';
    put16(bytes, offset, kSerializationVersion);
    bytes[offset++] = static_cast<uint8_t>(profile_);
    bytes[offset++] = 0;
    put32(bytes, offset, cr0_);
    put32(bytes, offset, eip_);
    put32(bytes, offset, eflags_);
    for (uint32_t value : gpr_) put32(bytes, offset, value);
    for (const IA32SegmentState& segmentState : segments_) {
        put16(bytes, offset, segmentState.selector);
        put32(bytes, offset, segmentState.base);
        put32(bytes, offset, segmentState.effectiveLimit);
        put16(bytes, offset, segmentState.accessRights);
        bytes[offset++] = segmentState.attributes;
        bytes[offset++] = segmentState.valid ? 1 : 0;
    }
    if (offset != bytes.size()) {
        throw std::logic_error("IA-32 serialization size invariant failed");
    }
    std::copy(bytes.begin(), bytes.end(), buffer);
}

void IA32ISAState::deserialize(const uint8_t* buffer) {
    if (buffer == nullptr) {
        throw std::invalid_argument("Null IA-32 state deserialization buffer");
    }
    if (buffer[0] != 'G' || buffer[1] != 'X' || buffer[2] != '3' || buffer[3] != '2') {
        throw std::invalid_argument("Invalid IA-32 state magic");
    }

    size_t offset = 4;
    if (get16(buffer, offset) != kSerializationVersion) {
        throw std::invalid_argument("Unsupported IA-32 state serialization version");
    }
    const uint8_t profileByte = buffer[offset++];
    if (profileByte > static_cast<uint8_t>(IA32ExecutionProfile::FLAT32_FIXTURE)) {
        throw std::invalid_argument("Invalid IA-32 execution profile");
    }
    if (buffer[offset++] != 0) {
        throw std::invalid_argument("Nonzero reserved IA-32 state header byte");
    }

    IA32ISAState parsed;
    parsed.profile_ = static_cast<IA32ExecutionProfile>(profileByte);
    parsed.cr0_ = get32(buffer, offset);
    parsed.eip_ = get32(buffer, offset);
    parsed.eflags_ = get32(buffer, offset);
    if ((parsed.eflags_ & ~kEflagsAllowedMask) != 0 ||
        (parsed.eflags_ & kEflagsReservedOne) == 0) {
        throw std::invalid_argument("IA-32 EFLAGS reserved-bit invariant failed");
    }
    for (uint32_t& value : parsed.gpr_) value = get32(buffer, offset);
    for (IA32SegmentState& segmentState : parsed.segments_) {
        segmentState.selector = get16(buffer, offset);
        segmentState.base = get32(buffer, offset);
        segmentState.effectiveLimit = get32(buffer, offset);
        segmentState.accessRights = get16(buffer, offset);
        segmentState.attributes = buffer[offset++];
        const uint8_t valid = buffer[offset++];
        if (valid > 1 || (segmentState.attributes & 0xF0U) != 0) {
            throw std::invalid_argument("Invalid IA-32 segment cache encoding");
        }
        segmentState.valid = valid != 0;
    }
    if (offset != kSerializedSize) {
        throw std::logic_error("IA-32 deserialization size invariant failed");
    }

    if (parsed.profile_ == IA32ExecutionProfile::UNINITIALIZED) {
        if (parsed.cr0_ != 0) {
            throw std::invalid_argument("Uninitialized IA-32 profile has a nonzero CR0");
        }
        for (const IA32SegmentState& segmentState : parsed.segments_) {
            if (segmentState.valid) {
                throw std::invalid_argument("Uninitialized IA-32 profile has a valid segment");
            }
        }
    }
    if (parsed.profile_ == IA32ExecutionProfile::FLAT32_FIXTURE) {
        if (parsed.cr0_ != kCr0ProtectedModeEnable) {
            throw std::invalid_argument("Invalid CR0 for the flat 32-bit fixture");
        }
        for (size_t index = 0; index < parsed.segments_.size(); ++index) {
            const IA32SegmentState& segmentState = parsed.segments_[index];
            const bool code = index == static_cast<size_t>(IA32Segment::CS);
            const uint16_t expectedSelector = code ? 0x08 : 0x10;
            const uint16_t expectedAccess = code ? 0x9A : 0x92;
            if (!segmentState.valid || segmentState.selector != expectedSelector ||
                segmentState.base != 0 ||
                segmentState.effectiveLimit != std::numeric_limits<uint32_t>::max() ||
                segmentState.accessRights != expectedAccess ||
                segmentState.attributes != (kSegmentFlagDefault32 | kSegmentFlagGranularity)) {
                throw std::invalid_argument("Invalid flat 32-bit fixture segment state");
            }
        }
    }
    *this = parsed;
}

std::string IA32ISAState::toString() const {
    static constexpr const char* names[] = {
        "EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI"};
    std::ostringstream out;
    out << "IA-32 profile=" << static_cast<unsigned>(profile_)
        << " EIP=" << hexValue(eip_, 8)
        << " EFLAGS=" << hexValue(eflags_, 8)
        << " CR0=" << hexValue(cr0_, 8);
    for (size_t index = 0; index < gpr_.size(); ++index) {
        out << "\n" << names[index] << "=" << hexValue(gpr_[index], 8);
    }
    return out.str();
}

IA32ISAPlugin::IA32ISAPlugin() {
    reset();
}

void IA32ISAPlugin::reset() {
    state_.reset();
    decodedInstruction_ = DecodedInstruction{};
    lastDiagnostic_ = IA32DecodeDiagnostic{};
}

IA32ISAPlugin::ParseResult IA32ISAPlugin::parse(IMemory& memory, uint64_t address) const {
    ParseResult result;
    result.decoded.instructionAddress = address;
    result.diagnostic.instructionPointer = address;

    if (state_.getExecutionProfile() != IA32ExecutionProfile::FLAT32_FIXTURE) {
        result.diagnostic.status = IA32DecodeStatus::UNINITIALIZED_PROFILE;
        result.diagnostic.message = "execution requires the explicitly configured flat32 fixture";
        result.decoded.disassembly = result.diagnostic.message;
        return result;
    }
    if (address > std::numeric_limits<uint32_t>::max()) {
        result.diagnostic.status = IA32DecodeStatus::SEGMENT_LIMIT;
        result.diagnostic.message = "EIP exceeds the 32-bit code offset";
        result.decoded.disassembly = result.diagnostic.message;
        return result;
    }

    const IA32SegmentState& cs = state_.segment(IA32Segment::CS);
    if (!cs.valid || (cs.accessRights & 0x0080U) == 0 ||
        (cs.accessRights & 0x0018U) != 0x0018U) {
        result.diagnostic.status = IA32DecodeStatus::UNINITIALIZED_PROFILE;
        result.diagnostic.message = "CS cache is not a present readable code segment";
        result.decoded.disassembly = result.diagnostic.message;
        return result;
    }

    const uint32_t instructionPointer = static_cast<uint32_t>(address);
    std::vector<uint8_t> bytes;
    bytes.reserve(kMaximumInstructionLength);
    IA32DecodeStatus fetchFailure = IA32DecodeStatus::OK;
    std::string fetchMessage;

    const auto fetchNext = [&]() -> bool {
        if (bytes.size() >= kMaximumInstructionLength) {
            fetchFailure = IA32DecodeStatus::INSTRUCTION_TOO_LONG;
            fetchMessage = "instruction requires more than the architectural 15-byte maximum";
            return false;
        }
        const uint64_t offset = static_cast<uint64_t>(instructionPointer) + bytes.size();
        if (offset > cs.effectiveLimit || offset > std::numeric_limits<uint32_t>::max()) {
            fetchFailure = IA32DecodeStatus::SEGMENT_LIMIT;
            fetchMessage = "instruction fetch crosses the CS limit";
            return false;
        }
        if (cs.base > std::numeric_limits<uint32_t>::max() - static_cast<uint32_t>(offset)) {
            fetchFailure = IA32DecodeStatus::FETCH_FAULT;
            fetchMessage = "CS base plus EIP overflows the IA-32 linear address";
            return false;
        }
        const uint64_t linearAddress = static_cast<uint64_t>(cs.base) + offset;
        const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
        if (linearAddress >= totalSize) {
            fetchFailure = bytes.empty() ? IA32DecodeStatus::FETCH_FAULT
                                         : IA32DecodeStatus::TRUNCATED_INSTRUCTION;
            fetchMessage = "instruction byte is outside guest memory";
            return false;
        }
        uint8_t byte = 0;
        try {
            memory.Read(linearAddress, &byte, 1);
        } catch (const std::exception& exception) {
            fetchFailure = bytes.empty() ? IA32DecodeStatus::FETCH_FAULT
                                         : IA32DecodeStatus::TRUNCATED_INSTRUCTION;
            fetchMessage = std::string("guest instruction read failed: ") + exception.what();
            return false;
        }
        bytes.push_back(byte);
        return true;
    };

    const auto fail = [&](IA32DecodeStatus status,
                          const std::string& message,
                          bool isValidButUnimplemented = false) {
        result.diagnostic.status = status;
        result.diagnostic.length = bytes.size();
        result.diagnostic.message = message;
        result.decoded.instructionLength = bytes.size();
        result.decoded.valid = isValidButUnimplemented;
        result.decoded.disassembly = message;
    };

    bool operand16 = false;
    bool repeatedOperandPrefix = false;
    bool unsupportedPrefix = false;
    bool lockPrefix = false;
    bool otherUnsupportedPrefix = false;
    uint8_t opcode = 0;
    while (true) {
        if (!fetchNext()) {
            fail(fetchFailure, fetchMessage);
            return result;
        }
        opcode = bytes.back();
        if (!isRecognizedPrefix(opcode)) break;
        if (opcode == 0x66) {
            if (operand16) repeatedOperandPrefix = true;
            operand16 = true;
        } else {
            unsupportedPrefix = true;
            lockPrefix = lockPrefix || opcode == 0xF0;
            otherUnsupportedPrefix |= opcode != 0xF0;
        }
    }

    if (lockPrefix && (opcode == 0x90 || (opcode >= 0x88 && opcode <= 0x8B) ||
                       (opcode >= 0xB0 && opcode <= 0xBF))) {
        fail(IA32DecodeStatus::INVALID_ENCODING,
             "LOCK prefix is not valid with this NOP or register MOV encoding");
        return result;
    }

    if (!isSupportedOpcode(opcode)) {
        result.diagnostic.length = 0;
        result.decoded.instructionLength = 0;
        if (unsupportedPrefix || repeatedOperandPrefix) {
            result.diagnostic.status = IA32DecodeStatus::UNSUPPORTED_PREFIX;
            result.diagnostic.message = "unsupported or repeated legacy prefix";
            result.decoded.valid = false;
        } else if (isKnownUnimplementedOpcode(opcode)) {
            result.diagnostic.status = IA32DecodeStatus::VALID_UNIMPLEMENTED;
            result.diagnostic.message = "valid legacy IA-32 opcode is not implemented";
            result.decoded.valid = true;
        } else {
            result.diagnostic.status = IA32DecodeStatus::UNSUPPORTED_OPCODE;
            result.diagnostic.message = "opcode is outside the X86-1 decode table";
            result.decoded.valid = false;
        }
        std::ostringstream text;
        text << result.diagnostic.message << " (opcode " << hexValue(opcode, 2) << ")";
        result.diagnostic.message = text.str();
        result.decoded.disassembly = result.diagnostic.message;
        return result;
    }

    if (repeatedOperandPrefix) {
        fail(IA32DecodeStatus::UNSUPPORTED_PREFIX,
             "multiple operand-size override prefixes are not implemented");
        return result;
    }

    if (unsupportedPrefix && !(lockPrefix && !otherUnsupportedPrefix && isArithmeticOpcode(opcode))) {
        fail(IA32DecodeStatus::UNSUPPORTED_PREFIX,
             "legacy prefix is recognized but not implemented by X86-1");
        return result;
    }

    DecodedInstruction instruction;
    instruction.instructionPointer = instructionPointer;
    if (isArithmeticOpcode(opcode)) {
        static constexpr Operation group1[] = {
            Operation::ADD, Operation::OR, Operation::ADC, Operation::SBB,
            Operation::AND, Operation::SUB, Operation::XOR, Operation::CMP};
        const unsigned wideWidth = operand16 ? 16U : 32U;
        size_t immediateBytes = 0;
        bool hasModRM = false;
        bool reverse = false;
        instruction.width = static_cast<uint8_t>(wideWidth);
        if (opcode < 0x40) {
            const unsigned form = opcode & 7U;
            instruction.operation = group1[opcode >> 3U];
            instruction.width = static_cast<uint8_t>((form & 1U) ? wideWidth : 8U);
            hasModRM = form < 4;
            reverse = form == 2 || form == 3;
            if (!hasModRM) {
                instruction.destination = 0;
                immediateBytes = instruction.width / 8U;
            }
        } else if (opcode >= 0x40 && opcode <= 0x4F) {
            instruction.operation = opcode < 0x48 ? Operation::INC : Operation::DEC;
            instruction.destination = opcode & 7U;
        } else if (opcode == 0xA8 || opcode == 0xA9) {
            instruction.operation = Operation::TEST;
            instruction.width = static_cast<uint8_t>(opcode == 0xA8 ? 8U : wideWidth);
            immediateBytes = instruction.width / 8U;
        } else {
            hasModRM = true;
            if (opcode == 0x80 || opcode == 0x84 || opcode == 0xF6 || opcode == 0xFE)
                instruction.width = 8;
            if (opcode == 0x84 || opcode == 0x85) instruction.operation = Operation::TEST;
        }

        bool memoryOperand = false;
        bool unimplementedExtension = false;
        if (hasModRM) {
            if (!fetchNext()) { fail(fetchFailure, fetchMessage); return result; }
            const uint8_t modrm = bytes.back();
            const uint8_t mod = modrm >> 6U, reg = (modrm >> 3U) & 7U, rm = modrm & 7U;
            memoryOperand = mod != 3;
            instruction.destination = reverse ? reg : rm;
            instruction.source = reverse ? rm : reg;
            if (opcode == 0x80 || opcode == 0x81 || opcode == 0x83) {
                instruction.operation = group1[reg];
                immediateBytes = opcode == 0x81 ? instruction.width / 8U : 1U;
            } else if (opcode == 0xF6 || opcode == 0xF7) {
                if (reg == 0) {
                    instruction.operation = Operation::TEST;
                    immediateBytes = instruction.width / 8U;
                } else if (reg == 2) instruction.operation = Operation::NOT;
                else if (reg == 3) instruction.operation = Operation::NEG;
                else if (reg == 1) {
                    fail(IA32DecodeStatus::INVALID_ENCODING, "reserved Group 3 extension");
                    return result;
                } else {
                    unimplementedExtension = true;
                }
            } else if (opcode == 0xFE || opcode == 0xFF) {
                if (reg <= 1) instruction.operation = reg == 0 ? Operation::INC : Operation::DEC;
                else if (opcode == 0xFE || reg == 7 || (mod == 3 && (reg == 3 || reg == 5))) {
                    fail(IA32DecodeStatus::INVALID_ENCODING, "invalid Group 4 or Group 5 extension");
                    return result;
                } else {
                    unimplementedExtension = true;
                }
            }
            if (memoryOperand) {
                size_t displacementBytes = mod == 1 ? 1U : mod == 2 ? 4U : 0U;
                if (rm == 4) {
                    if (!fetchNext()) { fail(fetchFailure, fetchMessage); return result; }
                    if (mod == 0 && (bytes.back() & 7U) == 5) displacementBytes = 4;
                } else if (mod == 0 && rm == 5) displacementBytes = 4;
                for (size_t i = 0; i < displacementBytes; ++i) {
                    if (!fetchNext()) { fail(fetchFailure, fetchMessage); return result; }
                }
            }
        }
        if (immediateBytes != 0) {
            instruction.immediateForm = true;
            for (size_t i = 0; i < immediateBytes; ++i) {
                if (!fetchNext()) { fail(fetchFailure, fetchMessage); return result; }
                instruction.immediate |= static_cast<uint32_t>(bytes.back()) << (8U * i);
            }
            if (opcode == 0x83 && (instruction.immediate & 0x80U)) {
                instruction.immediate |= instruction.width == 16 ? 0xFF00U : 0xFFFFFF00U;
            }
        }
        if (lockPrefix) {
            const bool lockable = memoryOperand && hasModRM && !reverse && !unimplementedExtension &&
                instruction.operation != Operation::CMP && instruction.operation != Operation::TEST;
            fail(lockable ? IA32DecodeStatus::UNSUPPORTED_PREFIX : IA32DecodeStatus::INVALID_ENCODING,
                 lockable ? "LOCK memory execution is not implemented" : "LOCK requires a writable memory operand");
            return result;
        }
        if (unimplementedExtension) {
            fail(IA32DecodeStatus::VALID_UNIMPLEMENTED, "opcode extension is not implemented", true);
            return result;
        }
        if (memoryOperand) {
            fail(IA32DecodeStatus::UNSUPPORTED_ADDRESSING_MODE,
                 "valid arithmetic memory operand is not implemented", true);
            return result;
        }
        instruction.length = bytes.size();
        result.instruction = instruction;
        result.diagnostic.status = IA32DecodeStatus::OK;
        result.diagnostic.length = instruction.length;
        result.decoded.valid = true;
        result.decoded.instructionLength = instruction.length;
        const char* mnemonic = "";
        switch (instruction.operation) {
        case Operation::ADD: mnemonic = "add"; break;
        case Operation::ADC: mnemonic = "adc"; break;
        case Operation::SUB: mnemonic = "sub"; break;
        case Operation::SBB: mnemonic = "sbb"; break;
        case Operation::CMP: mnemonic = "cmp"; break;
        case Operation::AND: mnemonic = "and"; break;
        case Operation::OR: mnemonic = "or"; break;
        case Operation::XOR: mnemonic = "xor"; break;
        case Operation::TEST: mnemonic = "test"; break;
        case Operation::INC: mnemonic = "inc"; break;
        case Operation::DEC: mnemonic = "dec"; break;
        case Operation::NEG: mnemonic = "neg"; break;
        case Operation::NOT: mnemonic = "not"; break;
        default: break;
        }
        std::ostringstream text;
        text << mnemonic << " " << registerName(instruction.destination, instruction.width, false);
        const bool unary = instruction.operation == Operation::INC || instruction.operation == Operation::DEC ||
                           instruction.operation == Operation::NEG || instruction.operation == Operation::NOT;
        if (!unary) {
            text << ", ";
            if (instruction.immediateForm) text << hexValue(instruction.immediate, instruction.width / 4U);
            else text << registerName(instruction.source, instruction.width, false);
        }
        result.decoded.disassembly = text.str();
        return result;
    }
    if (opcode == 0x90) {
        instruction.operation = Operation::NOP;
        instruction.length = bytes.size();
        result.instruction = instruction;
        result.diagnostic.status = IA32DecodeStatus::OK;
        result.diagnostic.length = instruction.length;
        result.decoded.valid = true;
        result.decoded.instructionLength = instruction.length;
        result.decoded.disassembly = "nop";
        return result;
    }

    if (opcode >= 0xB0 && opcode <= 0xB7) {
        if (!fetchNext()) {
            fail(fetchFailure, fetchMessage);
            return result;
        }
        instruction.operation = Operation::MOV_IMMEDIATE;
        instruction.width = 8;
        instruction.destination = opcode & 7U;
        instruction.destinationIsByteEncoding = true;
        instruction.immediateForm = true;
        instruction.immediate = bytes.back();
        instruction.length = bytes.size();
    } else if (opcode >= 0xB8 && opcode <= 0xBF) {
        const uint8_t width = operand16 ? 16 : 32;
        const size_t immediateBytes = width == 16 ? 2 : 4;
        if (bytes.size() + immediateBytes > kMaximumInstructionLength) {
            fail(IA32DecodeStatus::INSTRUCTION_TOO_LONG,
                 "MOV immediate would exceed the architectural 15-byte maximum");
            return result;
        }
        uint32_t immediate = 0;
        for (size_t index = 0; index < immediateBytes; ++index) {
            if (!fetchNext()) {
                fail(fetchFailure, fetchMessage);
                return result;
            }
            immediate |= static_cast<uint32_t>(bytes.back()) << (index * 8);
        }
        instruction.operation = Operation::MOV_IMMEDIATE;
        instruction.width = width;
        instruction.destination = opcode & 7U;
        instruction.immediateForm = true;
        instruction.immediate = immediate;
        instruction.length = bytes.size();
    } else {
        if (!fetchNext()) {
            fail(fetchFailure, fetchMessage);
            return result;
        }
        const uint8_t modrm = bytes.back();
        const uint8_t mod = modrm >> 6;
        const uint8_t reg = (modrm >> 3) & 7U;
        const uint8_t rm = modrm & 7U;
        if (mod != 3) {
            size_t displacementBytes = 0;
            if (mod == 0 && rm == 5) {
                displacementBytes = 4;
            } else if (mod == 1) {
                displacementBytes = 1;
            } else if (mod == 2) {
                displacementBytes = 4;
            }
            if (mod != 0 && rm == 4) {
                if (!fetchNext()) {
                    fail(fetchFailure, fetchMessage);
                    return result;
                }
                if (mod == 0 && (bytes.back() & 7U) == 5) displacementBytes = 4;
            } else if (mod == 0 && rm == 4) {
                if (!fetchNext()) {
                    fail(fetchFailure, fetchMessage);
                    return result;
                }
                if ((bytes.back() & 7U) == 5) displacementBytes = 4;
            }
            if (bytes.size() + displacementBytes > kMaximumInstructionLength) {
                fail(IA32DecodeStatus::INSTRUCTION_TOO_LONG,
                     "MOV addressing form exceeds the architectural 15-byte maximum");
                return result;
            }
            for (size_t index = 0; index < displacementBytes; ++index) {
                if (!fetchNext()) {
                    fail(fetchFailure, fetchMessage);
                    return result;
                }
            }
            fail(IA32DecodeStatus::UNSUPPORTED_ADDRESSING_MODE,
                 "valid MOV memory-addressing form is not implemented by X86-1",
                 true);
            return result;
        }

        const bool byteWidth = opcode == 0x88 || opcode == 0x8A;
        instruction.operation = Operation::MOV_REGISTER;
        instruction.width = byteWidth ? 8 : (operand16 ? 16 : 32);
        instruction.destinationIsByteEncoding = byteWidth;
        instruction.source = (opcode == 0x89 || opcode == 0x88) ? reg : rm;
        instruction.destination = (opcode == 0x89 || opcode == 0x88) ? rm : reg;
        instruction.length = bytes.size();
    }

    result.instruction = instruction;
    result.diagnostic.status = IA32DecodeStatus::OK;
    result.diagnostic.length = instruction.length;
    result.decoded.valid = true;
    result.decoded.instructionLength = instruction.length;
    if (instruction.operation == Operation::MOV_IMMEDIATE) {
        std::ostringstream text;
        text << "mov " << registerName(instruction.destination, instruction.width,
                                       instruction.destinationIsByteEncoding)
             << ", " << hexValue(instruction.immediate, instruction.width / 4U);
        result.decoded.disassembly = text.str();
    } else {
        result.decoded.disassembly =
            std::string("mov ") + registerName(instruction.destination, instruction.width,
                                               instruction.destinationIsByteEncoding) + ", " +
            registerName(instruction.source, instruction.width,
                         instruction.destinationIsByteEncoding);
    }
    return result;
}

ISADecodeResult IA32ISAPlugin::decode(IMemory& memory) {
    ParseResult parsed = parse(memory, state_.getEIP());
    lastDiagnostic_ = parsed.diagnostic;
    decodedInstruction_ = parsed.instruction;
    if (lastDiagnostic_.status == IA32DecodeStatus::OK) {
        parsed.decoded.internalData = &decodedInstruction_;
    }
    return parsed.decoded;
}

size_t IA32ISAPlugin::getInstructionLength(IMemory& memory, uint64_t address) {
    const ParseResult parsed = parse(memory, address);
    if (parsed.diagnostic.status == IA32DecodeStatus::OK ||
        parsed.diagnostic.status == IA32DecodeStatus::UNSUPPORTED_ADDRESSING_MODE) {
        return parsed.diagnostic.length;
    }
    return 0;
}

ISAExecutionResult IA32ISAPlugin::execute(IMemory&,
                                          const ISADecodeResult& decodeResult) {
    if (!decodeResult.valid || lastDiagnostic_.status != IA32DecodeStatus::OK ||
        decodeResult.internalData != &decodedInstruction_ ||
        decodeResult.instructionAddress != state_.getEIP() ||
        decodedInstruction_.instructionPointer != state_.getEIP()) {
        return ISAExecutionResult::EXCEPTION;
    }

    switch (decodedInstruction_.operation) {
    case Operation::NOP:
        break;
    case Operation::MOV_IMMEDIATE:
        if (decodedInstruction_.width == 8) {
            state_.writeGPR8(decodedInstruction_.destination, static_cast<uint8_t>(decodedInstruction_.immediate));
        } else if (decodedInstruction_.width == 16) {
            state_.writeGPR16(decodedInstruction_.destination,
                              static_cast<uint16_t>(decodedInstruction_.immediate));
        } else {
            state_.writeGPR32(decodedInstruction_.destination, decodedInstruction_.immediate);
        }
        break;
    case Operation::MOV_REGISTER: {
        if (decodedInstruction_.width == 8) {
            const uint8_t source = state_.readGPR8(decodedInstruction_.source);
            state_.writeGPR8(decodedInstruction_.destination, source);
        } else if (decodedInstruction_.width == 16) {
            const uint16_t source = state_.readGPR16(decodedInstruction_.source);
            state_.writeGPR16(decodedInstruction_.destination, source);
        } else {
            const uint32_t source = state_.readGPR32(decodedInstruction_.source);
            state_.writeGPR32(decodedInstruction_.destination, source);
        }
        break;
    }
    case Operation::ADD: case Operation::ADC: case Operation::SUB: case Operation::SBB:
    case Operation::CMP: case Operation::AND: case Operation::OR: case Operation::XOR:
    case Operation::TEST: case Operation::INC: case Operation::DEC: case Operation::NEG:
    case Operation::NOT: {
        const DecodedInstruction& ins = decodedInstruction_;
        const auto read = [&](uint8_t reg) -> uint32_t {
            if (ins.width == 8) return state_.readGPR8(reg);
            if (ins.width == 16) return state_.readGPR16(reg);
            return state_.readGPR32(reg);
        };
        const auto write = [&](uint32_t value) {
            if (ins.width == 8) state_.writeGPR8(ins.destination, static_cast<uint8_t>(value));
            else if (ins.width == 16) state_.writeGPR16(ins.destination, static_cast<uint16_t>(value));
            else state_.writeGPR32(ins.destination, value);
        };
        const uint32_t oldFlags = state_.getEFLAGS();
        const uint32_t destination = read(ins.destination);
        const bool unary = ins.operation == Operation::INC || ins.operation == Operation::DEC ||
                           ins.operation == Operation::NEG || ins.operation == Operation::NOT;
        const uint32_t source = unary ? 0 : ins.immediateForm ? ins.immediate : read(ins.source);
        const uint32_t mask = ins.width == 32 ? 0xFFFFFFFFU : (uint32_t{1} << ins.width) - 1U;
        uint32_t value = 0, flags = 0;
        bool writeResult = true, updateFlags = true, preserveCarry = false;
        switch (ins.operation) {
        case Operation::ADD: case Operation::ADC: case Operation::SUB: case Operation::SBB:
        case Operation::CMP: case Operation::INC: case Operation::DEC: case Operation::NEG: {
            const bool subtract = ins.operation == Operation::SUB || ins.operation == Operation::SBB ||
                                  ins.operation == Operation::CMP || ins.operation == Operation::DEC ||
                                  ins.operation == Operation::NEG;
            const unsigned carry = (ins.operation == Operation::ADC || ins.operation == Operation::SBB)
                                       ? (oldFlags & kCF) : 0U;
            const bool increment = ins.operation == Operation::INC || ins.operation == Operation::DEC;
            const bool negate = ins.operation == Operation::NEG;
            const ArithmeticResult computed = arithmetic(negate ? 0U : destination,
                negate ? destination : increment ? 1U : source, carry, ins.width, subtract);
            value = computed.value;
            flags = computed.flags;
            preserveCarry = increment;
            writeResult = ins.operation != Operation::CMP;
            break;
        }
        case Operation::AND: case Operation::OR: case Operation::XOR: case Operation::TEST:
            if (ins.operation == Operation::OR) value = destination | source;
            else if (ins.operation == Operation::XOR) value = destination ^ source;
            else value = destination & source;
            value &= mask;
            flags = resultFlags(value, ins.width); // AF is deterministically cleared.
            writeResult = ins.operation != Operation::TEST;
            break;
        case Operation::NOT:
            value = ~destination & mask;
            updateFlags = false;
            break;
        default: return ISAExecutionResult::EXCEPTION;
        }
        if (writeResult) write(value);
        if (updateFlags) {
            const uint32_t changed = preserveCarry ? kArithmeticFlags & ~kCF : kArithmeticFlags;
            state_.setEFLAGS((oldFlags & ~changed) | (flags & changed));
        }
        break;
    }
    case Operation::NONE:
        return ISAExecutionResult::EXCEPTION;
    }

    state_.setEIP(static_cast<uint32_t>(state_.getEIP() + decodedInstruction_.length));
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult IA32ISAPlugin::step(IMemory& memory) {
    const ISADecodeResult result = decode(memory);
    if (!result.valid) return ISAExecutionResult::EXCEPTION;
    return execute(memory, result);
}

void IA32ISAPlugin::setState(const ISAState& state) {
    const auto* ia32 = dynamic_cast<const IA32ISAState*>(&state);
    if (ia32 == nullptr) throw std::invalid_argument("State is not IA32ISAState");
    state_ = *ia32;
    decodedInstruction_ = DecodedInstruction{};
    lastDiagnostic_ = IA32DecodeDiagnostic{};
}

std::vector<uint8_t> IA32ISAPlugin::serialize_state() const {
    std::vector<uint8_t> bytes(IA32ISAState::kSerializedSize);
    state_.serialize(bytes.data());
    return bytes;
}

bool IA32ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (data.size() != IA32ISAState::kSerializedSize) return false;
    try {
        IA32ISAState restored;
        restored.deserialize(data.data());
        state_ = restored;
        decodedInstruction_ = DecodedInstruction{};
        lastDiagnostic_ = IA32DecodeDiagnostic{};
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::string IA32ISAPlugin::dumpState() const {
    return state_.toString();
}

std::string IA32ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    const ParseResult parsed = parse(memory, address);
    if (parsed.diagnostic.status == IA32DecodeStatus::OK) {
        return parsed.decoded.disassembly;
    }
    return parsed.diagnostic.message;
}

bool IA32ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "IA-32" || feature == "IA-32-register-aliases" ||
           feature == "flat32-fixture" || feature == "x86-1-mov-nop";
}

const char* IA32ISAPlugin::statusName(IA32DecodeStatus status) {
    switch (status) {
    case IA32DecodeStatus::OK: return "ok";
    case IA32DecodeStatus::VALID_UNIMPLEMENTED: return "valid-unimplemented";
    case IA32DecodeStatus::UNSUPPORTED_ADDRESSING_MODE: return "unsupported-addressing-mode";
    case IA32DecodeStatus::UNSUPPORTED_PREFIX: return "unsupported-prefix";
    case IA32DecodeStatus::UNSUPPORTED_OPCODE: return "unsupported-opcode";
    case IA32DecodeStatus::INVALID_ENCODING: return "invalid-encoding";
    case IA32DecodeStatus::TRUNCATED_INSTRUCTION: return "truncated-instruction";
    case IA32DecodeStatus::INSTRUCTION_TOO_LONG: return "instruction-too-long";
    case IA32DecodeStatus::FETCH_FAULT: return "fetch-fault";
    case IA32DecodeStatus::SEGMENT_LIMIT: return "segment-limit";
    case IA32DecodeStatus::UNINITIALIZED_PROFILE: return "uninitialized-profile";
    }
    return "unknown-status";
}

} // namespace ia64

namespace ia64 {
namespace {

std::unique_ptr<IISA> ia32Factory(void*) {
    return std::make_unique<IA32ISAPlugin>();
}

struct IA32AutoRegistrar {
    IA32AutoRegistrar() {
        ISAPluginRegistry::instance().registerISA("IA-32", ia32Factory);
    }
} ia32AutoRegistrar;

} // namespace
} // namespace ia64
