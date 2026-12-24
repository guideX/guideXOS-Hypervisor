#pragma once

#include "IISA.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ia64 {

/**
 * Explicitly initialized AMD64 long-mode integer state for the AMD64-1
 * execution profile. This is a controlled execution context, not reset or
 * mode-transition state.
 */
class AMD64State final : public ISAState {
public:
    static constexpr size_t kRegisterCount = 16;
    static constexpr size_t kSerializedSize = (kRegisterCount + 2) * sizeof(uint64_t);
    static constexpr uint64_t kRflagsFixedOne = 1ULL << 1;
    static constexpr uint64_t kRflagsStatusMask =
        (1ULL << 0) | (1ULL << 2) | (1ULL << 4) |
        (1ULL << 6) | (1ULL << 7) | (1ULL << 11);

    AMD64State();

    void reset() override;
    std::unique_ptr<ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override { return kSerializedSize; }
    std::string toString() const override;

    uint64_t getRegister(size_t index) const;
    void setRegister(size_t index, uint64_t value);
    uint64_t readRegister(size_t index, unsigned width, bool highByte = false) const;
    void writeRegister(size_t index, unsigned width, uint64_t value, bool highByte = false);

    uint64_t getRIP() const { return rip_; }
    void setRIP(uint64_t value) { rip_ = value; }
    uint64_t getRFLAGS() const { return rflags_; }
    void setRFLAGS(uint64_t value);

private:
    std::array<uint64_t, kRegisterCount> registers_{};
    uint64_t rip_ = 0;
    uint64_t rflags_ = kRflagsFixedOne;
};

struct AMD64MemoryOperand {
    std::optional<uint8_t> base;
    std::optional<uint8_t> index;
    uint8_t scale = 1;
    int64_t displacement = 0;
    bool ripRelative = false;
    uint8_t addressSize = 64;
};

struct AMD64Operand {
    enum class Kind : uint8_t { Register, Immediate, Memory };
    Kind kind = Kind::Register;
    uint8_t reg = 0;
    bool highByte = false;
    uint8_t width = 0;
    uint64_t immediate = 0;
    AMD64MemoryOperand memory;
};

struct AMD64DecodedInstruction {
    enum class Operation : uint8_t { NOP, MOV, ADD, OR, ADC, SBB, AND, SUB, XOR, CMP, LEA, PUSH, POP, JMP, JCC, CALL, RET, INC, DEC, NEG, NOT, TEST, BT, BTS, BTR, BTC, ROL, ROR, RCL, RCR, SHL, SHR, SAR, SHLD, SHRD };
    Operation operation = Operation::NOP;
    uint8_t length = 0;
    uint8_t width = 0;
    uint8_t condition = 0;
    AMD64Operand destination;
    AMD64Operand source;
    AMD64Operand count; // Third operand for double-precision shifts.
    std::string disassembly;
};

/**
 * Bounded decoder and interpreter for the documented flat AMD64 integer profile.
 */
class AMD64ISAPlugin final : public IISA {
public:
    AMD64ISAPlugin() = default;

    std::string getName() const override { return "AMD64"; }
    std::string getVersion() const override { return "AMD64-8"; }
    void reset() override;
    ISADecodeResult decode(IMemory& memory) override;
    size_t getInstructionLength(IMemory& memory, uint64_t address) override;
    ISAExecutionResult execute(IMemory& memory, const ISADecodeResult& decodeResult) override;
    ISAState& getState() override { return state_; }
    const ISAState& getState() const override { return state_; }
    void setState(const ISAState& state) override;
    uint64_t getPC() const override { return state_.getRIP(); }
    void setPC(uint64_t pc) override { state_.setRIP(pc); }
    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    std::string dumpState() const override;
    std::string disassemble(IMemory& memory, uint64_t address) override;
    size_t getWordSize() const override { return 64; }
    bool isLittleEndian() const override { return true; }
    bool hasFeature(const std::string& feature) const override;

    AMD64State& amd64State() { return state_; }
    const AMD64State& amd64State() const { return state_; }
    const std::string& lastDiagnostic() const { return lastDiagnostic_; }
    const std::optional<AMD64DecodedInstruction>& lastDecodedInstruction() const { return decoded_; }

private:
    AMD64State state_;
    std::optional<AMD64DecodedInstruction> decoded_;
    std::string lastDiagnostic_;

    ISADecodeResult decodeAt(IMemory& memory, uint64_t address);
};

std::unique_ptr<IISA> createAMD64ISA();

} // namespace ia64
