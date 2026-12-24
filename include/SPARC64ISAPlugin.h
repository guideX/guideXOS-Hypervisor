#pragma once

#include "IISA.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ia64 {

struct SPARC64TrapStackEntry {
    uint64_t tpc = 0;
    uint64_t tnpc = 0;
    uint64_t tstate = 0;
    uint16_t tt = 0;
};

class SPARC64ISAState final : public ISAState {
public:
    static constexpr size_t WindowCount = 8;
    static constexpr uint8_t MaxTrapLevel = 5;
    static constexpr size_t TrapStackEntryCount = static_cast<size_t>(MaxTrapLevel) + 1;

    static constexpr uint16_t PStateAG = 1U << 0;
    static constexpr uint16_t PStateIE = 1U << 1;
    static constexpr uint16_t PStatePriv = 1U << 2;
    static constexpr uint16_t PStateAM = 1U << 3;
    static constexpr uint16_t PStatePEF = 1U << 4;
    static constexpr uint16_t PStateRED = 1U << 5;
    static constexpr uint16_t PStateMM = 3U << 6;
    static constexpr uint16_t PStateTLE = 1U << 8;
    static constexpr uint16_t PStateCLE = 1U << 9;
    static constexpr uint16_t PStateMG = 1U << 10;
    static constexpr uint16_t PStateIG = 1U << 11;
    static constexpr uint16_t PStateImplementedMask = 0x0fffU;

    enum class GlobalBank : uint8_t { Primary = 0, Alternate = 1, Interrupt = 2, MMU = 3 };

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
    uint8_t getCANSAVE() const { return cansave_; }
    uint8_t getCANRESTORE() const { return canrestore_; }
    uint8_t getCLEANWIN() const { return cleanwin_; }
    uint8_t getOTHERWIN() const { return otherwin_; }
    uint8_t getWSTATE() const { return wstate_; }
    // Individual privileged writes may temporarily leave the counters inconsistent.
    void setCANSAVE(uint64_t v) { cansave_ = static_cast<uint8_t>(v & 7); }
    void setCANRESTORE(uint64_t v) { canrestore_ = static_cast<uint8_t>(v & 7); }
    void setCLEANWIN(uint64_t v) { cleanwin_ = static_cast<uint8_t>(v & 7); }
    void setOTHERWIN(uint64_t v) { otherwin_ = static_cast<uint8_t>(v & 7); }
    void setWSTATE(uint64_t v) { wstate_ = static_cast<uint8_t>(v & 63); }
    uint8_t getCCR() const { return ccr_; }
    void setCCR(uint8_t ccr) { ccr_ = ccr; }
    uint8_t getTL() const { return tl_; }
    void setTL(uint8_t tl);
    uint64_t getTBA() const { return tba_; }
    void setTBA(uint64_t tba) { tba_ = tba & ~uint64_t{0x7fff}; }
    uint16_t getPState() const { return pstate_; }
    void setPState(uint16_t pstate);
    uint8_t getASI() const { return asi_; }
    void setASI(uint8_t asi) { asi_ = asi; }
    const SPARC64TrapStackEntry& getTrapStackEntry(size_t level) const;
    void updateTrapStackEntry(uint8_t level, const SPARC64TrapStackEntry& entry);
    GlobalBank activeGlobalBank() const;
    uint64_t readGlobalRegister(GlobalBank bank, size_t index) const;
    void writeGlobalRegister(GlobalBank bank, size_t index, uint64_t value);

    // These fixture-oriented setters model a completed architectural trap save.
    void saveTrapEntry(uint8_t level, uint64_t pc, uint64_t npc,
                       uint64_t tstate, uint16_t tt);

private:
    std::array<std::array<uint64_t, 8>, 4> globalBanks_{};
    std::array<std::array<uint64_t, 8>, WindowCount> locals_{};
    std::array<std::array<uint64_t, 8>, WindowCount> outs_{};
    std::array<SPARC64TrapStackEntry, TrapStackEntryCount> trapStack_{};
    uint64_t tba_ = 0;
    uint8_t cwp_ = 0;
    uint8_t cansave_ = 6, canrestore_ = 0, cleanwin_ = 7, otherwin_ = 0, wstate_ = 0;
    uint8_t ccr_ = 0;
    uint8_t tl_ = 0;
    uint8_t asi_ = 0;
    uint16_t pstate_ = 0;
    uint64_t pc_ = 0;
    uint64_t npc_ = 4;
};

/**
 * SPARC V9 big-endian integer subset plugin for an UltraSPARC-IIi-compatible
 * trap profile. The delivered control-transfer subset includes JMPL and
 * synchronous ILLTRAP/mem_address_not_aligned entry; other instruction and
 * platform functionality remains intentionally limited.
 */
class SPARC64ISAPlugin final : public IISA {
public:
    SPARC64ISAPlugin() = default;

    std::string getName() const override { return "SPARC64"; }
    std::string getVersion() const override { return "SPARC V9 R1.4.5 / UltraSPARC-IIi trap subset"; }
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
    bool enterSynchronousTrap(uint16_t trapType);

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
    bool deliverIllegalInstructionTrap();
    bool deliverPrivilegedOpcodeTrap();
    bool deliverPrivilegedActionTrap();
    bool deliverMemAddressNotAlignedTrap();
    ISAExecutionResult validateDataAddress(uint64_t& address, unsigned width);
    ISAExecutionResult returnFromTrap(bool done);

    SPARC64ISAState state_;
    DecodedInstruction decoded_;
    std::string lastDiagnostic_;
};

} // namespace ia64
