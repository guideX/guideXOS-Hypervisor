#pragma once

#include "ARM32MemoryAccess.h"
#include "IISA.h"

#include <array>
#include <cstdint>
#include <string>

namespace ia64 {

/**
 * Architectural state for the ARM32 A32 subset.
 *
 * R0-R14 are ordinary stored registers.  R15 stores the address of the
 * current instruction (the emulator's instruction address); A32 data
 * processing reads of R15 use instruction_address + 8 as required by ARMv7-A.
 * R15 writes are restricted to the MOVS PC, LR exception-return form.
 */
class ARM32ISAState final : public ISAState {
public:
    static constexpr size_t kRegisterCount = 16;
    static constexpr size_t kSerializedSize = 224;
    static constexpr uint32_t kSctlrFixed = 0x00C50078U;
    static constexpr uint32_t kSctlrV = 1U << 13;
    static constexpr uint32_t kSctlrA = 1U << 1;
    static constexpr uint32_t kSctlrM = 1U;
    static constexpr uint32_t kMidr = 0x000F0000U;
    static constexpr uint32_t kMpidr = 0;
    static constexpr uint32_t kCpsrN = 1U << 31;
    static constexpr uint32_t kCpsrZ = 1U << 30;
    static constexpr uint32_t kCpsrC = 1U << 29;
    static constexpr uint32_t kCpsrV = 1U << 28;
    static constexpr uint32_t kCpsrI = 1U << 7;
    static constexpr uint32_t kCpsrF = 1U << 6;
    static constexpr uint32_t kCpsrA = 1U << 8;
    static constexpr uint32_t kCpsrT = 1U << 5;
    static constexpr uint32_t kCpsrModeMask = 0x1FU;
    static constexpr uint32_t kModeSupervisor = 0x13U;
    static constexpr uint32_t kStatusMask = 0xF80F01DFU; // NZCVQ, GE, AIF, M
    enum class Mode : uint32_t {
        User = 0x10, Fiq = 0x11, Irq = 0x12, Supervisor = 0x13,
        Abort = 0x17, Undefined = 0x1B, System = 0x1F
    };

    ARM32ISAState();

    uint32_t readRegister(size_t index) const;
    void writeRegister(size_t index, uint32_t value);
    uint32_t getPC() const { return pc_; }
    void setPC(uint32_t value);
    uint32_t getCPSR() const { return cpsr_; }
    void setCPSR(uint32_t value);
    static bool decodeMode(uint32_t bits, Mode& mode);
    Mode getMode() const;
    bool isPrivileged() const { return getMode() != Mode::User; }
    bool hasSPSR() const;
    uint32_t getSPSR() const;
    void setSPSR(uint32_t value);
    uint32_t getSCTLR() const { return sctlr_; }
    uint32_t getVBAR() const { return vbar_; }
    uint32_t getTTBR0() const { return ttbr0_; }
    uint32_t getTTBR1() const { return ttbr1_; }
    uint32_t getTTBCR() const { return ttbcr_; }
    uint32_t getDACR() const { return dacr_; }
    uint32_t getDFSR() const { return dfsr_; }
    uint32_t getDFAR() const { return dfar_; }
    uint32_t getIFSR() const { return ifsr_; }
    uint32_t getIFAR() const { return ifar_; }
    void writeDFSR(uint32_t v) { dfsr_ = v & 0x1CFFU; }
    void writeDFAR(uint32_t v) { dfar_ = v; }
    void writeIFSR(uint32_t v) { ifsr_ = v & 0x140FU; }
    void writeIFAR(uint32_t v) { ifar_ = v; }
    void recordDataFault(uint32_t address, uint32_t status, bool write) {
        dfar_ = address; dfsr_ = status | (write ? 1U << 11 : 0);
    }
    void recordInstructionFault(uint32_t address, uint32_t status) {
        ifar_ = address; ifsr_ = status;
    }
    bool alignmentCheck() const { return (sctlr_ & kSctlrA) != 0; }
    bool writeSCTLR(uint32_t value);
    bool writeTTBR0(uint32_t value);
    bool writeTTBR1(uint32_t value);
    bool writeTTBCR(uint32_t value);
    bool writeDACR(uint32_t value);
    void writeVBAR(uint32_t value) { vbar_ = value & ~31U; }
    uint32_t vectorBase() const { return (sctlr_ & kSctlrV) ? 0xFFFF0000U : vbar_; }
    bool flagN() const { return (cpsr_ & kCpsrN) != 0; }
    bool flagZ() const { return (cpsr_ & kCpsrZ) != 0; }
    bool flagC() const { return (cpsr_ & kCpsrC) != 0; }
    bool flagV() const { return (cpsr_ & kCpsrV) != 0; }

    // The bounded interrupt source is a synchronous, single-owner-thread
    // interface. A request remains pending while masked. Acceptance clears
    // pending and latches acknowledged while the line remains asserted;
    // clearIRQ/clearFIQ deassert and re-arm the source.
    void requestIRQ();
    void clearIRQ();
    void requestFIQ();
    void clearFIQ();
    bool irqAsserted() const;
    bool irqPending() const;
    bool irqAcknowledged() const;
    uint64_t irqDeliveries() const;
    bool fiqAsserted() const;
    bool fiqPending() const;
    bool fiqAcknowledged() const;
    uint64_t fiqDeliveries() const;
    uint32_t lastDeliveredInterrupt() const { return lastDeliveredInterrupt_; }
    bool acknowledgeIRQ();
    bool acknowledgeFIQ();

    std::unique_ptr<ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override { return kSerializedSize; }
    std::string toString() const override;
    void reset() override;

private:
    struct InterruptLine {
        bool asserted = false;
        bool pending = false;
        bool acknowledged = false;
        uint64_t deliveries = 0;
    };
    static bool validCPSR(uint32_t value);
    static bool validInterruptLine(const InterruptLine& line);

    static size_t registerBank(Mode mode);
    size_t spsrIndex() const;
    std::array<uint32_t, 8> low_{};
    std::array<uint32_t, 5> high_{};
    std::array<uint32_t, 5> fiqHigh_{};
    // User/System, FIQ, IRQ, SVC, ABT, UND.
    std::array<std::array<uint32_t, 2>, 6> spLr_{};
    std::array<uint32_t, 5> spsr_{};
    uint32_t pc_ = 0;
    uint32_t cpsr_ = 0;
    uint32_t sctlr_ = kSctlrFixed;
    uint32_t vbar_ = 0;
    uint32_t ttbr0_ = 0, ttbr1_ = 0, ttbcr_ = 0, dacr_ = 0;
    uint32_t dfsr_ = 0, dfar_ = 0, ifsr_ = 0, ifar_ = 0;
    InterruptLine irq_{};
    InterruptLine fiq_{};
    uint32_t lastDeliveredInterrupt_ = 0; // 0 none, 1 IRQ, 2 FIQ
};

/** ARMv7-A A32 plugin for the implemented instruction subset. */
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
    const std::string& lastSystemControlError() const { return systemControlError_; }

private:
    enum class Operation : uint8_t { MOV, ADD, SUB, CMP, AND, ORR, EOR, MRS, MSR, SVC, UDF, ExceptionReturn, MRC, MCR, ISB, DSB, DMB, Load, Store, PrefetchAbort, BIC };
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
        bool savedStatus = false;
        uint8_t fieldMask = 0;
        uint8_t coprocessor = 0, opc1 = 0, crn = 0, crm = 0, opc2 = 0;
        uint8_t width = 4;
        bool preIndex = true, addOffset = true, writeback = false;
        uint32_t faultStatus = 0;
    };
    struct FetchResult {
        bool ok = false;
        uint32_t word = 0;
        bool externalAbort = false;
        bool guestFault = false;
        uint32_t faultStatus = 0;
        std::string error;
    };
    struct MemoryAccessResult {
        ARM32AccessStatus status = ARM32AccessStatus::Success;
        uint32_t faultStatus = 0;
        uint8_t domain = 0;
        std::string error;
    };

    FetchResult fetchInstruction(IMemory& memory, uint64_t address);
    MemoryAccessResult accessMemory(IMemory& memory, const ARM32Access& access,
                                    uint32_t& value);
    bool translateAddress(IMemory& memory, const ARM32Access& access,
                          uint32_t& physicalAddress, MemoryAccessResult& result) const;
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
    enum class ExceptionClass { SupervisorCall, UndefinedInstruction, PrefetchAbort, DataAbort, IRQ, FIQ };
    void enterException(ExceptionClass exception, uint32_t instructionAddress);
    bool returnFromException(uint32_t adjustment = 0);
    ISAExecutionResult executeMemory(IMemory& memory);
    ISAExecutionResult executeSystemControl();

    ARM32ISAState state_;
    DecodedInstruction decoded_;
    bool decodedValid_ = false;
    std::string systemControlError_;
};

} // namespace ia64
