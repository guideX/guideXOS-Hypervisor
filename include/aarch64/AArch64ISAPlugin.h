#pragma once

// AArch64 ISA plugin: connects the isolated AArch64 CPU core to the generic
// guideXOS IISA abstraction and ISAPluginRegistry.
//
// Reused (unchanged, genuinely architecture-neutral):
//   - ia64::IISA / ia64::ISAState contracts (decode/execute/step, PC,
//     serialize, word size, endianness, features).
//   - ia64::ISAPluginRegistry (name -> factory mapping).
//   - ia64::IMemory (flat byte-addressable guest memory for instruction fetch).
// Deliberately NOT reused / NOT required:
//   - IA64FactoryData, IDecoder, IA64 CPU state, IA-64 firmware. Creating an
//     AArch64 plugin instance requires none of those; the registry factory
//     adapter accepts (and ignores) the void* construction data, so nullptr
//     is valid. This differs from the IA-64 factory, which throws when its
//     decoder is missing.

#include "IISA.h"
#include "aarch64/AArch64Cpu.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aarch64 {

class AArch64DeviceSnapshot;

// Canonical architecture name used for registry integration.
inline constexpr const char* kArchName = "AArch64";

// Version-1 serialization layout (all fields little-endian):
//   magic[4] = {'A','6','4','1'}, version u32 = 1,
//   X0..X30 (31 x u64), SP u64, PC u64, PSTATE u32, reserved u32.
// Version 2 adds SP_EL0, SP_EL1, ELR_EL1, SPSR_EL1, VBAR_EL1, ESR_EL1 and
// FAR_EL1, replacing the single legacy SP with both banks. Version 3 appends
// programmed and context-synchronized SCTLR/TCR/TTBR0/TTBR1/MAIR state. The
// v3 reserved word stores one bounded exception-vector dispatch flag.
inline constexpr std::size_t kSerializedStateV1Size = 4 + 4 + 31 * 8 + 8 + 8 + 4 + 4;
inline constexpr std::size_t kSerializedStateV2Size = 320;
inline constexpr std::size_t kSerializedStateSize = 400;
inline constexpr std::size_t kSerializedStateV4Size = 488;
inline constexpr std::size_t kSerializedStateV5Size = 496;
inline constexpr uint32_t kStateMagic = 0x41363431u; // "A641"
inline constexpr uint32_t kStateVersion = 3u;
inline constexpr uint32_t kStateVersionDebug = 4u;
inline constexpr uint32_t kStateVersionContext = 5u;

// ISAState implementation holding an AArch64 architectural snapshot.
class AArch64State : public ia64::ISAState {
public:
    AArch64State();
    explicit AArch64State(const Cpu& cpu);
    ~AArch64State() override = default;

    std::unique_ptr<ia64::ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override {
        return contextIdrEl1_ != 0 ? kSerializedStateV5Size :
               debug_.isReset() ? kSerializedStateSize : kSerializedStateV4Size;
    }
    std::string toString() const override;
    void reset() override;

    void capture(const Cpu& cpu);
    void applyTo(Cpu& cpu) const;

    uint64_t x(unsigned index) const;
    uint64_t sp() const;
    uint64_t pc() const { return pc_; }
    uint32_t pstate() const { return pstate_; }
    uint64_t spEl0() const { return spEl0_; }
    uint64_t spEl1() const { return spEl1_; }
    uint64_t elrEl1() const { return elrEl1_; }
    uint32_t spsrEl1() const { return spsrEl1_; }
    uint64_t vbarEl1() const { return vbarEl1_; }
    uint32_t esrEl1() const { return esrEl1_; }
    uint64_t farEl1() const { return farEl1_; }
    uint32_t contextIdrEl1() const { return contextIdrEl1_; }
    uint64_t sctlrEl1() const { return sctlrEl1_; }
    uint64_t tcrEl1() const { return tcrEl1_; }
    uint64_t ttbr0El1() const { return ttbr0El1_; }
    uint64_t ttbr1El1() const { return ttbr1El1_; }
    uint64_t mairEl1() const { return mairEl1_; }

private:
    AArch64DebugState debug_{};
    uint64_t x_[31] = {};
    uint64_t spEl0_ = 0;
    uint64_t spEl1_ = 0;
    uint64_t pc_ = 0;
    uint32_t pstate_ = 0;
    uint64_t elrEl1_ = 0;
    uint32_t spsrEl1_ = 0;
    uint64_t vbarEl1_ = 0;
    uint32_t esrEl1_ = 0;
    uint64_t farEl1_ = 0;
    uint32_t contextIdrEl1_ = 0;
    uint64_t sctlrEl1_ = kSctlrEl1FixedOneMask;
    uint64_t tcrEl1_ = 0;
    uint64_t ttbr0El1_ = 0;
    uint64_t ttbr1El1_ = 0;
    uint64_t mairEl1_ = 0;
    uint64_t effectiveSctlrEl1_ = kSctlrEl1FixedOneMask;
    uint64_t effectiveTcrEl1_ = 0;
    uint64_t effectiveTtbr0El1_ = 0;
    uint64_t effectiveTtbr1El1_ = 0;
    uint64_t effectiveMairEl1_ = 0;
    bool exceptionVectorPending_ = false;
};

// IISA implementation backed by aarch64::Cpu.
class AArch64ISAPlugin : public ia64::IISA {
public:
    explicit AArch64ISAPlugin(uint64_t entryPoint = 0,
                              ExceptionLevel entryLevel = ExceptionLevel::EL0);

    // -- identity ------------------------------------------------------
    std::string getName() const override { return kArchName; }
    std::string getVersion() const override { return "AARCH64-6 (ARMv8-A Stage-1 MMU subset)"; }
    void reset() override;

    // -- decode / execute -----------------------------------------------
    ia64::ISADecodeResult decode(ia64::IMemory& memory) override;
    ia64::ISAExecutionResult step(ia64::IMemory& memory) override;
    size_t getInstructionLength(ia64::IMemory& memory, uint64_t address) override;
    ia64::ISAExecutionResult execute(ia64::IMemory& memory,
                                     const ia64::ISADecodeResult& decodeResult) override;

    // -- state ------------------------------------------------------------
    ia64::ISAState& getState() override;
    const ia64::ISAState& getState() const override;
    void setState(const ia64::ISAState& state) override;
    uint64_t getPC() const override;
    void setPC(uint64_t pc) override;

    // -- serialization ----------------------------------------------------
    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;

    // -- debugging ----------------------------------------------------------
    std::string dumpState() const override;
    std::string disassemble(ia64::IMemory& memory, uint64_t address) override;

    // -- capabilities -------------------------------------------------------
    size_t getWordSize() const override { return 64; }
    bool isLittleEndian() const override { return true; }
    bool hasFeature(const std::string& feature) const override;

    // Direct access for tests and embedders (non-IISA API).
    Cpu& cpu() { return cpu_; }
    const Cpu& cpu() const { return cpu_; }

private:
    friend class AArch64ExecutionSnapshot;
    friend class AArch64DeviceSnapshot;

    Cpu cpu_;
    AArch64State state_;
    Decoded lastDecoded_;
    uint64_t entryPoint_;
    ExceptionLevel entryLevel_;
    bool instructionDecodedPending_ = false;
};

// Create an AArch64 ISA instance. No IA-64 firmware, decoder or CPU state is
// required; entryPoint selects the initial PC (reset/entry profile).
std::unique_ptr<ia64::IISA> createAArch64ISA(
    uint64_t entryPoint = 0,
    ExceptionLevel entryLevel = ExceptionLevel::EL0);

} // namespace aarch64
