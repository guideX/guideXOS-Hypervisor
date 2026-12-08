#pragma once

#include "IISA.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ia64 {

class SPARC64ISAState final : public ISAState {
public:
    static constexpr size_t WindowCount = 8;

    SPARC64ISAState();

    std::unique_ptr<ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override;
    std::string toString() const override;
    void reset() override;

    uint64_t readRegister(size_t index) const;
    void writeRegister(size_t index, uint64_t value);

    uint64_t getPC() const { return pc_; }
    uint64_t getNPC() const { return npc_; }
    void setPCAndNPC(uint64_t pc, uint64_t npc) { pc_ = pc; npc_ = npc; }

    uint8_t getCWP() const { return cwp_; }
    void setCWP(uint8_t cwp);
    uint8_t getCCR() const { return ccr_; }
    void setCCR(uint8_t ccr) { ccr_ = ccr; }

private:
    std::array<uint64_t, 8> globals_{};
    std::array<std::array<uint64_t, 8>, WindowCount> locals_{};
    std::array<std::array<uint64_t, 8>, WindowCount> outs_{};
    uint8_t cwp_ = 0;
    uint8_t ccr_ = 0;
    uint64_t pc_ = 0;
    uint64_t npc_ = 4;
};

/**
 * SPARC V9 big-endian integer subset plugin. Register windows and PC/nPC are
 * represented architecturally; SAVE/RESTORE, traps, MMU and platform support
 * remain outside this initial execution profile.
 */
class SPARC64ISAPlugin final : public IISA {
public:
    SPARC64ISAPlugin() = default;

    std::string getName() const override { return "SPARC64"; }
    std::string getVersion() const override { return "SPARC V9 R1.4.5 subset"; }
    void reset() override;
    ISADecodeResult decode(IMemory& memory) override;
    size_t getInstructionLength(IMemory& memory, uint64_t address) override;
    ISAExecutionResult execute(IMemory& memory, const ISADecodeResult& decodeResult) override;
    ISAExecutionResult step(IMemory& memory) override;

    ISAState& getState() override { return state_; }
    const ISAState& getState() const override { return state_; }
    void setState(const ISAState& state) override;
    uint64_t getPC() const override { return state_.getPC(); }
    void setPC(uint64_t pc) override { state_.setPCAndNPC(pc, pc + 4U); }

    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    std::string dumpState() const override;
    std::string disassemble(IMemory& memory, uint64_t address) override;
    size_t getWordSize() const override { return 64; }
    bool isLittleEndian() const override { return false; }
    bool hasFeature(const std::string& feature) const override;
    bool readGeneralRegister(size_t index, uint64_t& value) const override;
    bool writeGeneralRegister(size_t index, uint64_t value) override;

    const std::string& lastDiagnostic() const { return lastDiagnostic_; }

private:
    struct DecodedInstruction {
        uint32_t word = 0;
        uint8_t op = 0;
        uint8_t op2 = 0;
        uint8_t op3 = 0;
        uint8_t rd = 0;
        uint8_t rs1 = 0;
        uint8_t rs2 = 0;
        bool immediate = false;
    };

    ISADecodeResult decodeAt(IMemory& memory, uint64_t address);
    static bool isDefinedArithmeticOp3(uint8_t op3);
    static bool isDefinedMemoryOp3(uint8_t op3);
    static int64_t signExtend13(uint16_t value);

    SPARC64ISAState state_;
    DecodedInstruction decoded_;
    std::string lastDiagnostic_;
};

} // namespace ia64
