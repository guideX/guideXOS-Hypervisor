#pragma once

#include "IISA.h"

#include <array>
#include <cstdint>
#include <string>

namespace ia64 {

/**
 * Architectural state for the ARM32-1 A32 subset.
 *
 * R0-R14 are ordinary stored registers.  R15 stores the address of the
 * current instruction (the emulator's instruction address); A32 data
 * processing reads of R15 use instruction_address + 8 as required by ARMv7-A.
 * Writes to R15 through the supported data-processing subset are rejected.
 */
class ARM32ISAState final : public ISAState {
public:
    static constexpr size_t kRegisterCount = 16;
    static constexpr size_t kSerializedSize = 76;
    static constexpr uint32_t kCpsrN = 1U << 31;
    static constexpr uint32_t kCpsrZ = 1U << 30;
    static constexpr uint32_t kCpsrC = 1U << 29;
    static constexpr uint32_t kCpsrV = 1U << 28;
    static constexpr uint32_t kCpsrT = 1U << 5;
    static constexpr uint32_t kCpsrModeMask = 0x1FU;
    static constexpr uint32_t kModeSupervisor = 0x13U;

    ARM32ISAState();

    uint32_t readRegister(size_t index) const;
    void writeRegister(size_t index, uint32_t value);
    uint32_t getPC() const { return registers_[15]; }
    void setPC(uint32_t value);
    uint32_t getCPSR() const { return cpsr_; }
    void setCPSR(uint32_t value);
    bool flagN() const { return (cpsr_ & kCpsrN) != 0; }
    bool flagZ() const { return (cpsr_ & kCpsrZ) != 0; }
    bool flagC() const { return (cpsr_ & kCpsrC) != 0; }
    bool flagV() const { return (cpsr_ & kCpsrV) != 0; }

    std::unique_ptr<ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override { return kSerializedSize; }
    std::string toString() const override;
    void reset() override;

private:
    static bool validCPSR(uint32_t value);

    std::array<uint32_t, kRegisterCount> registers_{};
    uint32_t cpsr_ = 0;
};

/** ARMv7-A A32 plugin for the intentionally small ARM32-1 instruction set. */
class ARM32ISAPlugin final : public IISA {
public:
    ARM32ISAPlugin();

    std::string getName() const override;
    std::string getVersion() const override;
    void reset() override;
    ISADecodeResult decode(IMemory& memory) override;
    size_t getInstructionLength(IMemory& memory, uint64_t address) override;
    ISAExecutionResult execute(IMemory& memory, const ISADecodeResult& decodeResult) override;
    ISAExecutionResult step(IMemory& memory) override;
    ISAState& getState() override { return state_; }
    const ISAState& getState() const override { return state_; }
    void setState(const ISAState& state) override;
    uint64_t getPC() const override { return state_.getPC(); }
    void setPC(uint64_t pc) override;
    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    std::string dumpState() const override;
    std::string disassemble(IMemory& memory, uint64_t address) override;
    size_t getWordSize() const override { return 32; }
    bool isLittleEndian() const override { return true; }
    bool hasFeature(const std::string& feature) const override;

private:
    enum class Operation : uint8_t { MOV, ADD, SUB, CMP, AND, ORR, EOR };
    struct DecodedInstruction {
        uint32_t raw = 0;
        uint32_t address = 0;
        uint32_t immediate = 0;
        Operation operation = Operation::MOV;
        uint8_t condition = 0;
        uint8_t rn = 0;
        uint8_t rd = 0;
        uint8_t rm = 0;
        bool immediateOperand = false;
        bool setFlags = false;
        bool immediateCarryValid = false;
        bool immediateCarry = false;
    };
    struct FetchResult {
        bool ok = false;
        uint32_t word = 0;
        std::string error;
    };

    static FetchResult fetchInstruction(IMemory& memory, uint64_t address);
    static bool decodeInstruction(uint32_t raw, uint32_t address,
                                  DecodedInstruction& decoded, std::string& error);
    static bool conditionPassed(uint8_t condition, const ARM32ISAState& state);
    static uint32_t readOperandRegister(const ARM32ISAState& state, uint8_t index,
                                        uint32_t instructionAddress);
    static const char* operationName(Operation operation);
    static std::string formatDisassembly(const DecodedInstruction& decoded);
    static uint32_t rotateRight(uint32_t value, unsigned amount);
    void updateNZ(uint32_t result);
    void updateArithmeticFlags(uint32_t left, uint32_t right, uint32_t result,
                               bool subtraction, bool carry);
    void advancePC(uint32_t instructionAddress);

    ARM32ISAState state_;
    DecodedInstruction decoded_;
    bool decodedValid_ = false;
};

} // namespace ia64
