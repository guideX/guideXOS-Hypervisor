#pragma once

#include "IISA.h"
#include "IMemory.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace loongarch64 {

constexpr size_t kGeneralRegisterCount = 32;
constexpr size_t kInstructionSize = 4;
constexpr size_t kSerializedStateSize = 273;

enum class ExecutionStatus : uint8_t {
    Ready = 0,
    Running = 1,
    Faulted = 2
};

enum class InstructionId : uint8_t {
    Invalid = 0,
    AddW,
    AddD,
    AddiW,
    AddiD,
    SubW,
    SubD,
    B,
    BL,
    JIRL,
    BEQ,
    BNE,
    BLT,
    BGE,
    BLTU,
    BGEU,
    BEQZ,
    BNEZ,
    LdB,
    LdBU,
    LdH,
    LdHU,
    LdW,
    LdWU,
    LdD,
    StB,
    StH,
    StW,
    StD,
    And, Or, Xor, Nor, AndN, OrN,
    Andi, Ori, Xori,
    SllW, SrlW, SraW, SllD, SrlD, SraD,
    SlliW, SrliW, SraiW, SlliD, SrliD, SraiD,
    RotrW, RotrD, RotriW, RotriD,
    Lu12iW, Lu32iD, Lu52iD,
    Pcaddi, Pcaddu12i, Pcaddu18i, Pcalau12i,
    Slt, Sltu, Slti, Sltui, Addu16iD, AlslW, AlslWU, AlslD, MaskEqz, MaskNez,
    MulW, MulhW, MulhWU, MulD, MulhD, MulhDU,
    DivW, DivWU, DivD, DivDU, ModW, ModWU, ModD, ModDU,
    CloW, CloD, ClzW, ClzD, CtoW, CtoD, CtzW, CtzD,
    BstrinsW, BstrinsD, BstrpickW, BstrpickD,
    ExtWB, ExtWH, BytepickW, BytepickD
};

enum class DecodeClass : uint8_t {
    Supported,
    RecognizedUnsupported,
    InvalidOrUnclassified
};

enum class FaultKind : uint8_t {
    MisalignedInstructionAddress,
    InstructionFetchOutOfBounds,
    InstructionFetchExecutePermissionDenied,
    InstructionFetchAccessFailure,
    UnsupportedInstruction,
    InvalidInstructionEncoding,
    StaleDecodeResult,
    MisalignedDataAccess,
    DataReadPermissionDenied,
    DataWritePermissionDenied,
    DataReadAccessFailure,
    DataWriteAccessFailure
};

struct DecodedInstruction {
    uint32_t rawWord = 0;
    InstructionId id = InstructionId::Invalid;
    DecodeClass classification = DecodeClass::InvalidOrUnclassified;
    uint8_t rd = 0;
    uint8_t rj = 0;
    uint8_t rk = 0;
    int64_t immediate = 0;
    uint8_t msb = 0;
    uint8_t lsb = 0;
    uint8_t length = static_cast<uint8_t>(kInstructionSize);
};

struct ExecutionFault {
    FaultKind kind = FaultKind::InvalidInstructionEncoding;
    uint64_t pc = 0;
    bool hasRawInstruction = false;
    uint32_t rawInstruction = 0;
    std::string message;
    bool hasEffectiveAddress = false;
    uint64_t effectiveAddress = 0;
    uint8_t accessWidth = 0;
    bool isWrite = false;
};

enum class StepDisposition : uint8_t {
    Retired,
    Fault
};

struct StepResult {
    StepDisposition disposition = StepDisposition::Fault;
    std::optional<DecodedInstruction> instruction;
    std::optional<ExecutionFault> fault;
};

struct InstructionFetchResult {
    bool success = false;
    uint64_t pc = 0;
    uint32_t rawWord = 0;
    std::optional<ExecutionFault> fault;
};

struct DecodeResult {
    DecodedInstruction instruction;
    DecodeClass classification = DecodeClass::InvalidOrUnclassified;
};

InstructionFetchResult fetchInstruction(const ia64::IMemory& memory, uint64_t pc);
DecodeResult decodeInstruction(uint32_t rawWord);
std::string instructionName(InstructionId id);
// Address construction uses modulo-2^64 arithmetic and does not access memory.
uint64_t pcRelativeAddress(InstructionId id, uint64_t pc, int64_t signedImmediate20);

/**
 * LA64 application state for the bounded unprivileged integer, control-flow,
 * and scalar-memory slice.
 * This is emulator initialization state, not a claim about hardware reset
 * register values. r0 is never stored as mutable state.
 */
class CPUState final : public ia64::ISAState {
public:
    CPUState();

    uint64_t readGR(size_t index) const;
    void writeGR(size_t index, uint64_t value);
    uint64_t getPC() const { return pc_; }
    void setPC(uint64_t value) { pc_ = value; }
    ExecutionStatus status() const { return status_; }
    void setStatus(ExecutionStatus value) { status_ = value; }
    uint64_t retiredInstructions() const { return retiredInstructions_; }
    void setRetiredInstructions(uint64_t value) { retiredInstructions_ = value; }

    std::unique_ptr<ia64::ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override { return kSerializedStateSize; }
    std::string toString() const override;
    void reset() override;

    std::vector<uint8_t> serializeVersioned() const;
    bool deserializeVersioned(const std::vector<uint8_t>& bytes);

private:
    std::array<uint64_t, kGeneralRegisterCount> gpr_{};
    uint64_t pc_ = 0;
    ExecutionStatus status_ = ExecutionStatus::Ready;
    uint64_t retiredInstructions_ = 0;
};

/**
 * LA64 ISA plugin. Its step() is called by the repository's CPU::step() and
 * VirtualMachine::step() production path when the VM selects "LA64".
 */
class ISAPlugin final : public ia64::IISA {
public:
    ISAPlugin();

    std::string getName() const override;
    std::string getVersion() const override;
    void reset() override;
    ia64::ISADecodeResult decode(ia64::IMemory& memory) override;
    size_t getInstructionLength(ia64::IMemory& memory, uint64_t address) override;
    ia64::ISAExecutionResult execute(ia64::IMemory& memory,
                                     const ia64::ISADecodeResult& decodeResult) override;
    ia64::ISAExecutionResult step(ia64::IMemory& memory) override;
    ia64::ISAState& getState() override { return state_; }
    const ia64::ISAState& getState() const override { return state_; }
    void setState(const ia64::ISAState& state) override;
    uint64_t getPC() const override { return state_.getPC(); }
    void setPC(uint64_t pc) override { state_.setPC(pc); }
    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    std::string dumpState() const override;
    std::string disassemble(ia64::IMemory& memory, uint64_t address) override;
    size_t getWordSize() const override { return 64; }
    bool isLittleEndian() const override { return true; }
    bool hasFeature(const std::string& feature) const override;

    bool readGeneralRegister(size_t index, uint64_t& value) const override;
    bool writeGeneralRegister(size_t index, uint64_t value) override;
    StepResult stepDetailed(ia64::IMemory& memory);
    const std::optional<ExecutionFault>& lastFault() const { return lastFault_; }
    uint64_t retiredInstructions() const { return state_.retiredInstructions(); }
    CPUState& la64State() { return state_; }
    const CPUState& la64State() const { return state_; }

private:
    CPUState state_;
    DecodedInstruction currentInstruction_{};
    std::optional<ExecutionFault> lastFault_;
    bool currentInstructionValid_ = false;

    StepResult faultResult(ExecutionFault fault,
                           std::optional<DecodedInstruction> instruction = std::nullopt);
};

} // namespace loongarch64
