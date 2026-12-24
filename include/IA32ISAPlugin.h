#pragma once

#include "IISA.h"
#include "IMemory.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ia64 {

enum class IA32ExecutionProfile : uint8_t {
    UNINITIALIZED = 0,
    REAL_ADDRESS = 1,
    PROTECTED32 = 2,
    FLAT32_FIXTURE = 3
};

enum class IA32Segment : uint8_t {
    ES = 0,
    CS = 1,
    SS = 2,
    DS = 3,
    FS = 4,
    GS = 5
};

struct IA32SegmentState {
    uint16_t selector = 0;
    uint32_t base = 0;
    uint32_t effectiveLimit = 0;
    uint16_t accessRights = 0;
    uint8_t attributes = 0;
    bool valid = false;
};

class IA32ISAState final : public ISAState {
public:
    static constexpr size_t kGeneralRegisterCount = 8;
    static constexpr size_t kSegmentCount = 6;
    static constexpr size_t kSerializedSize = 136;
    static constexpr uint16_t kSerializationVersion = 1;
    static constexpr uint32_t kEflagsAllowedMask = 0x003F7FD7U;
    static constexpr uint32_t kEflagsReservedOne = 1U << 1;

    IA32ISAState();
    ~IA32ISAState() override = default;

    std::unique_ptr<ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override { return kSerializedSize; }
    std::string toString() const override;
    void reset() override;

    bool configureFlat32Fixture(uint32_t entryPoint, uint32_t stackPointer);
    bool configureRealAddressFixture(
        uint32_t entryPoint,
        uint32_t stackPointer,
        const std::array<uint16_t, kSegmentCount>& selectors = {});
    void resetToIntelFamily06();
    IA32ExecutionProfile getExecutionProfile() const { return profile_; }
    uint32_t getCR0() const { return cr0_; }
    uint32_t getEIP() const { return eip_; }
    void setEIP(uint32_t value) { eip_ = value; }
    uint32_t getEFLAGS() const { return eflags_; }
    void setEFLAGS(uint32_t value);

    uint32_t readGPR32(size_t index) const;
    void writeGPR32(size_t index, uint32_t value);
    uint16_t readGPR16(size_t index) const;
    void writeGPR16(size_t index, uint16_t value);
    uint8_t readGPR8(uint8_t encoding) const;
    void writeGPR8(uint8_t encoding, uint8_t value);

    IA32SegmentState& segment(IA32Segment index);
    const IA32SegmentState& segment(IA32Segment index) const;
    const std::array<uint32_t, kGeneralRegisterCount>& generalRegisters() const {
        return gpr_;
    }

private:
    IA32ExecutionProfile profile_;
    uint32_t cr0_;
    uint32_t eip_;
    uint32_t eflags_;
    std::array<uint32_t, kGeneralRegisterCount> gpr_;
    std::array<IA32SegmentState, kSegmentCount> segments_;
};

enum class IA32DecodeStatus : uint8_t {
    OK,
    VALID_UNIMPLEMENTED,
    UNSUPPORTED_ADDRESSING_MODE,
    UNSUPPORTED_PREFIX,
    UNSUPPORTED_OPCODE,
    INVALID_ENCODING,
    TRUNCATED_INSTRUCTION,
    INSTRUCTION_TOO_LONG,
    FETCH_FAULT,
    DATA_FAULT,
    SEGMENT_LIMIT,
    INVALID_SEGMENT_STATE,
    UNINITIALIZED_PROFILE
};

struct IA32DecodeDiagnostic {
    IA32DecodeStatus status = IA32DecodeStatus::OK;
    uint64_t instructionPointer = 0;
    size_t length = 0;
    std::string message;
};

class IA32ISAPlugin final : public IISA {
public:
    IA32ISAPlugin();
    ~IA32ISAPlugin() override = default;

    std::string getName() const override { return "IA-32"; }
    std::string getVersion() const override { return "X86-5"; }
    void reset() override;
    void resetToIntelFamily06();
    ISADecodeResult decode(IMemory& memory) override;
    size_t getInstructionLength(IMemory& memory, uint64_t address) override;
    ISAExecutionResult execute(IMemory& memory,
                               const ISADecodeResult& decodeResult) override;
    ISAExecutionResult step(IMemory& memory) override;

    ISAState& getState() override { return state_; }
    const ISAState& getState() const override { return state_; }
    void setState(const ISAState& state) override;
    uint64_t getPC() const override { return state_.getEIP(); }
    void setPC(uint64_t pc) override { state_.setEIP(static_cast<uint32_t>(pc)); }
    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    std::string dumpState() const override;
    std::string disassemble(IMemory& memory, uint64_t address) override;
    size_t getWordSize() const override { return 32; }
    bool isLittleEndian() const override { return true; }
    bool hasFeature(const std::string& feature) const override;

    IA32ISAState& getIA32State() { return state_; }
    const IA32ISAState& getIA32State() const { return state_; }
    IA32DecodeDiagnostic getLastDecodeDiagnostic() const { return lastDiagnostic_; }

private:
    enum class Operation : uint8_t {
        NONE,
        NOP,
        MOV, LEA,
        ADD, ADC, SUB, SBB, CMP, AND, OR, XOR, TEST, INC, DEC, NEG, NOT,
        JMP, JCC, CALL, RET, PUSH, POP
    };

    struct MemoryOperand {
        uint8_t addressWidth = 32;
        int8_t base = -1;
        int8_t index = -1;
        uint8_t scale = 1;
        uint32_t displacement = 0;
        uint8_t displacementWidth = 0;
        IA32Segment segment = IA32Segment::DS;
    };
    struct Operand {
        enum class Kind : uint8_t { NONE, REGISTER, MEMORY, IMMEDIATE };
        Kind kind = Kind::NONE;
        uint8_t reg = 0;
        MemoryOperand memory;
        uint32_t immediate = 0;
        uint8_t immediateWidth = 0;
        bool signExtended = false;
    };
    struct DecodedInstruction {
        Operation operation = Operation::NONE;
        uint8_t width = 0;
        Operand destination;
        Operand source;
        uint32_t instructionPointer = 0;
        size_t length = 0;
        uint8_t condition = 0;
        uint16_t stackAdjustment = 0;
    };

    struct ParseResult {
        ISADecodeResult decoded;
        IA32DecodeDiagnostic diagnostic;
        DecodedInstruction instruction;
    };

    ParseResult parse(IMemory& memory, uint64_t address) const;
    static const char* statusName(IA32DecodeStatus status);

    IA32ISAState state_;
    DecodedInstruction decodedInstruction_;
    IA32DecodeDiagnostic lastDiagnostic_;
};

} // namespace ia64
