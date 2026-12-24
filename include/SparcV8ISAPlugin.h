#pragma once

#include "IISA.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sparcv8 {

constexpr uint32_t kDefaultWindowCount = 8;
constexpr uint32_t kMinimumWindowCount = 2;
constexpr uint32_t kMaximumWindowCount = 32;

enum class ExecutionFaultKind {
    IllegalInstruction,
    InstructionAddressMisaligned,
    InstructionAccess,
    UnsupportedInstruction,
    WindowOverflow,
    WindowUnderflow,
    PrivilegedInstruction,
    DataAccess,
    DataAlignment
};

struct ExecutionFault {
    ExecutionFaultKind kind;
    uint32_t address;
    uint32_t instruction;
    bool hasInstruction;
    int expectedTrapType; // -1 when this host-side fault has no guest trap yet.
    std::string message;
};

/**
 * Architectural state for a 32-bit SPARC V8 integer unit.
 * Eight windows are selected by default. Each physical window stores eight
 * input and eight local registers; outs alias the following physical window's
 * inputs, matching the V8 register-window overlap rule.
 */
class CPUState final : public ia64::ISAState {
public:
    explicit CPUState(uint32_t windowCount = kDefaultWindowCount);

    std::unique_ptr<ia64::ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override;
    std::string toString() const override;
    void reset() override;

    uint32_t windowCount() const { return windowCount_; }
    uint32_t currentWindow() const { return psr_ & 0x1fU; }
    uint32_t readRegister(size_t index) const;
    void writeRegister(size_t index, uint64_t value);

    uint32_t pc() const { return pc_; }
    uint32_t npc() const { return npc_; }
    void setPC(uint32_t value) { pc_ = value; }
    void setNPC(uint32_t value) { npc_ = value; }
    bool annulNextInstruction() const { return annulNextInstruction_; }
    void setAnnulNextInstruction(bool value) { annulNextInstruction_ = value; }

    uint32_t psr() const { return psr_; }
    void setPSR(uint32_t value);
    uint32_t wim() const { return wim_; }
    void setWIM(uint32_t value) { wim_ = value & windowMask(); }
    uint32_t tbr() const { return tbr_; }
    void setTBR(uint32_t value) { tbr_ = value; }
    uint32_t y() const { return y_; }
    void setY(uint32_t value) { y_ = value; }
    uint32_t windowMask() const { return windowCount_ == 32 ? UINT32_MAX : (1U << windowCount_) - 1U; }
    bool inErrorMode() const { return errorMode_; }
    // Returns false when ET is clear and the processor enters error mode.
    bool enterTrap(uint8_t trapType);
    void enterRettError(uint8_t trapType);

    std::vector<uint8_t> serializeBytes() const;
    bool deserializeBytes(const std::vector<uint8_t>& bytes);

private:
    struct Window {
        std::array<uint32_t, 8> inputs{};
        std::array<uint32_t, 8> locals{};
    };

    std::array<uint32_t, 8> globals_{};
    uint32_t windowCount_;
    std::vector<Window> windows_;
    uint32_t pc_;
    uint32_t npc_;
    uint32_t psr_;
    uint32_t wim_;
    uint32_t tbr_;
    uint32_t y_;
    bool errorMode_ = false;
    bool annulNextInstruction_ = false;
};

class ISAPlugin final : public ia64::IISA {
public:
    ISAPlugin();

    std::string getName() const override;
    std::string getVersion() const override;
    void reset() override;
    ia64::ISADecodeResult decode(ia64::IMemory& memory) override;
    size_t getInstructionLength(ia64::IMemory& memory, uint64_t address) override;
    ia64::ISAExecutionResult execute(
        ia64::IMemory& memory,
        const ia64::ISADecodeResult& decodeResult) override;
    ia64::ISAExecutionResult step(ia64::IMemory& memory) override;

    ia64::ISAState& getState() override { return state_; }
    const ia64::ISAState& getState() const override { return state_; }
    void setState(const ia64::ISAState& state) override;
    uint64_t getPC() const override { return state_.pc(); }
    void setPC(uint64_t pc) override { state_.setPC(static_cast<uint32_t>(pc)); }
    bool readGeneralRegister(size_t index, uint64_t& value) const override;
    bool writeGeneralRegister(size_t index, uint64_t value) override;
    bool usesLegacyCPUShadowState() const override { return false; }
    bool isProcessorError() const override { return state_.inErrorMode(); }

    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    std::string dumpState() const override;
    std::string disassemble(ia64::IMemory& memory, uint64_t address) override;
    size_t getWordSize() const override { return 32; }
    bool isLittleEndian() const override { return false; }
    bool hasFeature(const std::string& feature) const override;

    CPUState& cpuState() { return state_; }
    const CPUState& cpuState() const { return state_; }
    const std::optional<ExecutionFault>& lastFault() const { return lastFault_; }

private:
    enum class Operation {
        Invalid,
        Unsupported,
        Sethi,
        Add,
        Sub,
        And,
        Or,
        Xor,
        Andn,
        Orn,
        Xnor,
        AddCC,
        SubCC,
        AndCC,
        AndnCC,
        OrCC,
        OrnCC,
        XorCC,
        XnorCC,
        Branch,
        Save,
        Restore,
        ReadY, ReadPSR, ReadWIM, ReadTBR,
        WriteY, WritePSR, WriteWIM, WriteTBR,
        Jmpl, Rett, LoadWord, StoreWord
    };

    struct DecodedInstruction {
        Operation operation = Operation::Invalid;
        uint32_t word = 0;
        uint32_t address = 0;
        uint8_t rd = 0;
        uint8_t rs1 = 0;
        uint8_t rs2 = 0;
        bool immediate = false;
        bool annul = false;
        uint8_t condition = 0;
        int32_t simm13 = 0;
        uint32_t imm22 = 0;
        int32_t disp22 = 0;
        std::string mnemonic;
        std::string disassembly;
    };

    CPUState state_;
    DecodedInstruction decoded_;
    std::optional<ExecutionFault> lastFault_;

    bool fetchWord(ia64::IMemory& memory, uint32_t address, uint32_t& word);
    bool decodeWord(uint32_t address, uint32_t word, DecodedInstruction& decoded);
    void setFault(ExecutionFaultKind kind, uint32_t address,
                  uint32_t instruction, bool hasInstruction,
                  int expectedTrapType, std::string message);
    ia64::ISAExecutionResult deliverWindowTrap(uint8_t trapType);
    ia64::ISAExecutionResult retireSequential();
    ia64::ISAExecutionResult instructionTrap(uint8_t trapType, ExecutionFaultKind kind,
                                             const char* message);
};

} // namespace sparcv8
