#include "ARM32ISAPlugin.h"
#include "IMemory.h"

#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace ia64 {
namespace {

constexpr uint8_t kConditionEQ = 0x0;
constexpr uint8_t kConditionNE = 0x1;
constexpr uint8_t kConditionCS = 0x2;
constexpr uint8_t kConditionCC = 0x3;
constexpr uint8_t kConditionMI = 0x4;
constexpr uint8_t kConditionPL = 0x5;
constexpr uint8_t kConditionVS = 0x6;
constexpr uint8_t kConditionVC = 0x7;
constexpr uint8_t kConditionHI = 0x8;
constexpr uint8_t kConditionLS = 0x9;
constexpr uint8_t kConditionGE = 0xA;
constexpr uint8_t kConditionLT = 0xB;
constexpr uint8_t kConditionGT = 0xC;
constexpr uint8_t kConditionLE = 0xD;
constexpr uint8_t kConditionAL = 0xE;

uint32_t readLE32(const uint8_t* bytes) {
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) |
           (static_cast<uint32_t>(bytes[3]) << 24);
}

void writeLE32(uint8_t* bytes, uint32_t value) {
    bytes[0] = static_cast<uint8_t>(value);
    bytes[1] = static_cast<uint8_t>(value >> 8);
    bytes[2] = static_cast<uint8_t>(value >> 16);
    bytes[3] = static_cast<uint8_t>(value >> 24);
}

} // namespace

ARM32AccessStatus accessARM32Memory(IMemory& memory, const ARM32Access& access,
                                   bool alignmentCheck, uint32_t& value) {
    const unsigned width = access.width;
    if ((width != 1 && width != 2 && width != 4) ||
        (access.kind == ARM32AccessKind::Fetch && width != 4))
        return ARM32AccessStatus::Unsupported;
    if ((access.address & (width - 1U)) &&
        (alignmentCheck || access.kind == ARM32AccessKind::Fetch))
        return ARM32AccessStatus::AlignmentFault;
    if (uint64_t(access.address) + width > (uint64_t(1) << 32))
        return ARM32AccessStatus::Unsupported;
    uint8_t bytes[4]{};
    try {
        if (!memory.AllowsARM32Access(access)) return ARM32AccessStatus::Unsupported;
        if (access.kind == ARM32AccessKind::Write) {
            writeLE32(bytes, value);
            memory.Write(access.address, bytes, width);
        } else {
            memory.Read(access.address, bytes, width);
            value = readLE32(bytes);
        }
    } catch (const ARM32ExternalAbort&) {
        return ARM32AccessStatus::ExternalAbort;
    } catch (...) {
        return ARM32AccessStatus::BackingFailure;
    }
    return ARM32AccessStatus::Success;
}

ARM32ISAState::ARM32ISAState() {
    reset();
}

void ARM32ISAState::reset() {
    low_.fill(0);
    high_.fill(0);
    fiqHigh_.fill(0);
    for (auto& bank : spLr_) bank.fill(0);
    // Deterministic emulator initialization. Hardware does not guarantee
    // initial values for the banked registers or SPSRs.
    spsr_.fill(0x1D3U);
    pc_ = 0;
    cpsr_ = 0x1D3U;
    sctlr_ = kSctlrFixed;
    vbar_ = 0;
    ttbr0_ = ttbr1_ = ttbcr_ = dacr_ = 0;
    dfsr_ = dfar_ = ifsr_ = ifar_ = 0;
    irq_ = {};
    fiq_ = {};
    lastDeliveredInterrupt_ = 0;
}

void ARM32ISAState::requestIRQ() {
    if (!irq_.asserted) irq_ = {true, true, false, irq_.deliveries};
}

void ARM32ISAState::clearIRQ() { irq_.asserted = irq_.pending = irq_.acknowledged = false; }

void ARM32ISAState::requestFIQ() {
    if (!fiq_.asserted) fiq_ = {true, true, false, fiq_.deliveries};
}

void ARM32ISAState::clearFIQ() { fiq_.asserted = fiq_.pending = fiq_.acknowledged = false; }

bool ARM32ISAState::irqAsserted() const { return irq_.asserted; }
bool ARM32ISAState::irqPending() const { return irq_.pending; }
bool ARM32ISAState::irqAcknowledged() const { return irq_.acknowledged; }
uint64_t ARM32ISAState::irqDeliveries() const { return irq_.deliveries; }
bool ARM32ISAState::fiqAsserted() const { return fiq_.asserted; }
bool ARM32ISAState::fiqPending() const { return fiq_.pending; }
bool ARM32ISAState::fiqAcknowledged() const { return fiq_.acknowledged; }
uint64_t ARM32ISAState::fiqDeliveries() const { return fiq_.deliveries; }

bool ARM32ISAState::acknowledgeIRQ() {
    if (!irq_.pending) return false;
    irq_.pending = false;
    irq_.acknowledged = true;
    ++irq_.deliveries;
    lastDeliveredInterrupt_ = 1;
    return true;
}

bool ARM32ISAState::acknowledgeFIQ() {
    if (!fiq_.pending) return false;
    fiq_.pending = false;
    fiq_.acknowledged = true;
    ++fiq_.deliveries;
    lastDeliveredInterrupt_ = 2;
    return true;
}

bool ARM32ISAState::validInterruptLine(const InterruptLine& line) {
    if (line.pending && (!line.asserted || line.acknowledged)) return false;
    if (line.acknowledged && (!line.asserted || line.pending)) return false;
    if (!line.asserted && (line.pending || line.acknowledged)) return false;
    if (line.asserted && !line.pending && !line.acknowledged) return false;
    return true;
}

bool ARM32ISAState::writeSCTLR(uint32_t value) {
    // Preserve fixed ones and reject requests for unimplemented controls.
    if (value & ~(kSctlrFixed | kSctlrV | kSctlrA | kSctlrM)) return false;
    sctlr_ = kSctlrFixed | (value & (kSctlrV | kSctlrA | kSctlrM));
    return true;
}

bool ARM32ISAState::writeTTBR0(uint32_t value) {
    if (value & 0x3FFFU) return false;
    ttbr0_ = value;
    return true;
}

bool ARM32ISAState::writeTTBR1(uint32_t value) {
    if (value & 0x3FFFU) return false;
    ttbr1_ = value;
    return true;
}

bool ARM32ISAState::writeTTBCR(uint32_t value) {
    if (value != 0) return false;
    ttbcr_ = 0;
    return true;
}

bool ARM32ISAState::writeDACR(uint32_t value) {
    for (unsigned domain = 0; domain < 16; ++domain)
        if (((value >> (domain * 2)) & 3U) == 2U) return false;
    dacr_ = value;
    return true;
}

bool ARM32ISAState::decodeMode(uint32_t bits, Mode& mode) {
    switch (bits) {
        case 0x10: case 0x11: case 0x12: case 0x13:
        case 0x17: case 0x1B: case 0x1F:
            mode = static_cast<Mode>(bits);
            return true;
        default: return false;
    }
}

ARM32ISAState::Mode ARM32ISAState::getMode() const {
    Mode mode;
    if (!decodeMode(cpsr_ & kCpsrModeMask, mode))
        throw std::logic_error("Invalid ARM32 mode");
    return mode;
}

size_t ARM32ISAState::registerBank(Mode mode) {
    switch (mode) {
        case Mode::User: case Mode::System: return 0;
        case Mode::Fiq: return 1;
        case Mode::Irq: return 2;
        case Mode::Supervisor: return 3;
        case Mode::Abort: return 4;
        case Mode::Undefined: return 5;
    }
    throw std::logic_error("Invalid ARM32 mode");
}

bool ARM32ISAState::validCPSR(uint32_t value) {
    Mode mode;
    return (value & ~kStatusMask) == 0 && decodeMode(value & kCpsrModeMask, mode);
}

bool ARM32ISAState::hasSPSR() const { return registerBank(getMode()) != 0; }

size_t ARM32ISAState::spsrIndex() const {
    const size_t bank = registerBank(getMode());
    if (bank == 0) throw std::logic_error("ARM32 mode has no SPSR");
    return bank - 1;
}

uint32_t ARM32ISAState::getSPSR() const { return spsr_[spsrIndex()]; }

void ARM32ISAState::setSPSR(uint32_t value) {
    const size_t index = spsrIndex();
    if (!validCPSR(value)) throw std::invalid_argument("Unsupported ARM32 SPSR state");
    spsr_[index] = value;
}

uint32_t ARM32ISAState::readRegister(size_t index) const {
    if (index < 8) return low_[index];
    if (index < 13) return (getMode() == Mode::Fiq ? fiqHigh_ : high_)[index - 8];
    if (index < 15) return spLr_[registerBank(getMode())][index - 13];
    if (index == 15) return pc_;
    throw std::out_of_range("ARM32 register index out of range");
}

void ARM32ISAState::writeRegister(size_t index, uint32_t value) {
    if (index < 8) low_[index] = value;
    else if (index < 13) (getMode() == Mode::Fiq ? fiqHigh_ : high_)[index - 8] = value;
    else if (index < 15) spLr_[registerBank(getMode())][index - 13] = value;
    else if (index == 15) setPC(value);
    else throw std::out_of_range("ARM32 register index out of range");
}

void ARM32ISAState::setPC(uint32_t value) {
    if ((value & 3U) != 0) throw std::invalid_argument("A32 PC must be four-byte aligned");
    pc_ = value;
}

void ARM32ISAState::setCPSR(uint32_t value) {
    if (!validCPSR(value)) throw std::invalid_argument("Unsupported ARM32 CPSR state");
    cpsr_ = value;
}

std::unique_ptr<ISAState> ARM32ISAState::clone() const {
    return std::make_unique<ARM32ISAState>(*this);
}

void ARM32ISAState::serialize(uint8_t* buffer) const {
    if (!buffer) throw std::invalid_argument("ARM32 serialization buffer is null");
    buffer[0] = 'G'; buffer[1] = 'X'; buffer[2] = 'A'; buffer[3] = 'R';
    buffer[4] = 6; buffer[5] = 0;
    buffer[6] = 216; buffer[7] = 0;
    size_t offset = 8;
    auto put = [&](uint32_t value) { writeLE32(buffer + offset, value); offset += 4; };
    for (auto value : low_) put(value);
    for (auto value : high_) put(value);
    for (auto value : fiqHigh_) put(value);
    for (const auto& bank : spLr_) for (auto value : bank) put(value);
    put(pc_);
    put(cpsr_);
    for (auto value : spsr_) put(value);
    put(sctlr_);
    put(vbar_);
    put(dfsr_); put(dfar_); put(ifsr_); put(ifar_);
    const auto flags = [](const InterruptLine& line) {
        return (line.asserted ? 1U : 0U) | (line.pending ? 2U : 0U) |
               (line.acknowledged ? 4U : 0U);
    };
    put(flags(irq_)); put(flags(fiq_));
    const auto put64 = [&](uint64_t value) { put(static_cast<uint32_t>(value)); put(static_cast<uint32_t>(value >> 32)); };
    put64(irq_.deliveries); put64(fiq_.deliveries);
    put(lastDeliveredInterrupt_);
    put(ttbr0_); put(ttbr1_); put(ttbcr_); put(dacr_);
}

void ARM32ISAState::deserialize(const uint8_t* buffer) {
    // ISAState's pointer interface requires a complete buffer. The plugin's
    // vector interface checks the exact size before invoking this method.
    if (!buffer || buffer[0] != 'G' || buffer[1] != 'X' ||
        buffer[2] != 'A' || buffer[3] != 'R' || buffer[5] != 0 || buffer[7] != 0)
        throw std::invalid_argument("Unsupported ARM32 architectural state format");
    ARM32ISAState restored;
    if (buffer[4] == 1 && buffer[6] == 68) {
        // Version 1 represented only the SVC-visible registers.
        const uint32_t cpsr = readLE32(buffer + 72);
        if ((cpsr & kCpsrModeMask) != kModeSupervisor)
            throw std::invalid_argument("Invalid ARM32 version 1 mode");
        restored.setCPSR(cpsr);
        for (size_t i = 0; i < 16; ++i) restored.writeRegister(i, readLE32(buffer + 8 + 4*i));
    } else if ((buffer[4] == 2 && buffer[6] == 148) ||
               (buffer[4] == 3 && buffer[6] == 156) ||
               (buffer[4] == 4 && buffer[6] == 172) ||
               (buffer[4] == 5 && buffer[6] == 200) ||
               (buffer[4] == 6 && buffer[6] == 216)) {
        size_t offset = 8;
        auto get = [&]() { uint32_t value = readLE32(buffer + offset); offset += 4; return value; };
        for (auto& value : restored.low_) value = get();
        for (auto& value : restored.high_) value = get();
        for (auto& value : restored.fiqHigh_) value = get();
        for (auto& bank : restored.spLr_) for (auto& value : bank) value = get();
        restored.setPC(get());
        restored.setCPSR(get());
        for (auto& value : restored.spsr_) {
            value = get();
            if (!validCPSR(value)) throw std::invalid_argument("Invalid ARM32 saved status");
        }
        if (buffer[4] >= 3) {
            const uint32_t sctlr = get();
            const uint32_t vbar = get();
            const uint32_t supportedControls = kSctlrV |
                (buffer[4] >= 4 ? kSctlrA : 0U) |
                (buffer[4] >= 6 ? kSctlrM : 0U);
            if ((sctlr & ~supportedControls) != kSctlrFixed || (vbar & 31U))
                throw std::invalid_argument("Invalid ARM32 system control state");
            restored.sctlr_ = sctlr;
            restored.vbar_ = vbar;
        }
        if (buffer[4] >= 4) {
            restored.dfsr_ = get(); restored.dfar_ = get();
            restored.ifsr_ = get(); restored.ifar_ = get();
            if ((restored.dfsr_ & ~0x1CFFU) || (restored.ifsr_ & ~0x140FU))
                throw std::invalid_argument("Invalid ARM32 fault status");
        }
        if (buffer[4] >= 5) {
            const uint32_t irqFlags = get(), fiqFlags = get();
            if ((irqFlags & ~7U) || (fiqFlags & ~7U))
                throw std::invalid_argument("Invalid ARM32 interrupt line state");
            restored.irq_ = {(irqFlags & 1U) != 0, (irqFlags & 2U) != 0,
                             (irqFlags & 4U) != 0, 0};
            restored.fiq_ = {(fiqFlags & 1U) != 0, (fiqFlags & 2U) != 0,
                             (fiqFlags & 4U) != 0, 0};
            const auto get64 = [&]() { const uint64_t low = get(); return low | (uint64_t(get()) << 32); };
            restored.irq_.deliveries = get64();
            restored.fiq_.deliveries = get64();
            restored.lastDeliveredInterrupt_ = get();
            if (!validInterruptLine(restored.irq_) || !validInterruptLine(restored.fiq_) ||
                restored.lastDeliveredInterrupt_ > 2 ||
                (restored.lastDeliveredInterrupt_ == 1 && restored.irq_.deliveries == 0) ||
                (restored.lastDeliveredInterrupt_ == 2 && restored.fiq_.deliveries == 0) ||
                (restored.lastDeliveredInterrupt_ == 0 &&
                 (restored.irq_.deliveries != 0 || restored.fiq_.deliveries != 0)))
                throw std::invalid_argument("Invalid ARM32 interrupt snapshot state");
        }
        if (buffer[4] == 6) {
            if (!restored.writeTTBR0(get()) || !restored.writeTTBR1(get()) ||
                !restored.writeTTBCR(get()) || !restored.writeDACR(get()))
                throw std::invalid_argument("Invalid ARM32 translation state");
        }
    } else throw std::invalid_argument("Unsupported ARM32 architectural state format");
    *this = restored;
}

std::string ARM32ISAState::toString() const {
    std::ostringstream out;
    out << "ARM32 A32 state PC=0x" << std::hex << std::setw(8) << std::setfill('0')
        << pc_ << " CPSR=0x" << std::setw(8) << cpsr_;
    for (size_t i = 0; i < 15; ++i) {
        out << "\nR" << std::dec << i << "=0x" << std::hex << std::setw(8) << readRegister(i);
    }
    out << "\nIRQ asserted=" << irq_.asserted << " pending=" << irq_.pending
        << " acknowledged=" << irq_.acknowledged << " deliveries=" << irq_.deliveries
        << "\nFIQ asserted=" << fiq_.asserted << " pending=" << fiq_.pending
        << " acknowledged=" << fiq_.acknowledged << " deliveries=" << fiq_.deliveries;
    return out.str();
}

ARM32ISAPlugin::ARM32ISAPlugin() = default;

std::string ARM32ISAPlugin::getName() const { return "ARM32"; }
std::string ARM32ISAPlugin::getVersion() const { return "ARMv7-A A32 bounded translation subset 7"; }

void ARM32ISAPlugin::reset() {
    state_.reset();
    decoded_ = DecodedInstruction{};
    decodedValid_ = false;
    systemControlError_.clear();
}

void ARM32ISAPlugin::setState(const ISAState& state) {
    const auto* armState = dynamic_cast<const ARM32ISAState*>(&state);
    if (armState == nullptr) {
        throw std::invalid_argument("Cannot assign non-ARM32 state to ARM32 plugin");
    }
    state_ = *armState;
    decodedValid_ = false;
}

void ARM32ISAPlugin::setPC(uint64_t pc) {
    if (pc > UINT32_MAX) {
        throw std::out_of_range("ARM32 PC exceeds 32-bit address space");
    }
    state_.setPC(static_cast<uint32_t>(pc));
    decodedValid_ = false;
}

std::vector<uint8_t> ARM32ISAPlugin::serialize_state() const {
    std::vector<uint8_t> result(state_.getStateSize());
    state_.serialize(result.data());
    return result;
}

bool ARM32ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    if (data.size() != ARM32ISAState::kSerializedSize && data.size() != 208 && data.size() != 180 &&
        data.size() != 164 && data.size() != 156 && data.size() != 76) {
        return false;
    }
    if (data.size() < 8 ||
        !((data.size() == 76 && data[4] == 1 && data[6] == 68) ||
          (data.size() == 156 && data[4] == 2 && data[6] == 148) ||
          (data.size() == 164 && data[4] == 3 && data[6] == 156) ||
          (data.size() == 180 && data[4] == 4 && data[6] == 172) ||
          (data.size() == 208 && data[4] == 5 && data[6] == 200) ||
          (data.size() == ARM32ISAState::kSerializedSize && data[4] == 6 && data[6] == 216)))
        return false;
    ARM32ISAState restored;
    try {
        restored.deserialize(data.data());
    } catch (const std::exception&) {
        return false;
    }
    state_ = restored;
    decodedValid_ = false;
    return true;
}

std::string ARM32ISAPlugin::dumpState() const { return state_.toString(); }

bool ARM32ISAPlugin::hasFeature(const std::string& feature) const {
    return feature == "A32" || feature == "ARM32-1" || feature == "ARM32-2" || feature == "ARM32-3" || feature == "ARM32-4" || feature == "ARM32-5" ||
           feature == "ARM32-6" || feature == "ARM32-7" ||
           feature == "ARMv7-A-data-processing-subset" || feature == "ARMv7-A-short-descriptor-section-translation";
}

uint32_t ARM32ISAPlugin::rotateRight(uint32_t value, unsigned amount) {
    amount &= 31U;
    return amount == 0 ? value : (value >> amount) | (value << (32U - amount));
}

bool ARM32ISAPlugin::translateAddress(IMemory& memory, const ARM32Access& access,
                                     uint32_t& physicalAddress,
                                     MemoryAccessResult& result) const {
    if ((state_.getSCTLR() & ARM32ISAState::kSctlrM) == 0) {
        physicalAddress = access.address;
        return true;
    }

    // TTBCR.N is fixed at zero, so the complete 32-bit VA space uses TTBR0.
    // One first-level descriptor describes each 1 MiB virtual section.
    const uint32_t descriptorAddress = state_.getTTBR0() + ((access.address >> 20) * 4U);
    uint8_t descriptorBytes[4]{};
    try {
        const ARM32Access walkAccess{descriptorAddress, 4, ARM32AccessKind::Read, true};
        if (!memory.AllowsARM32Access(walkAccess)) {
            result.status = ARM32AccessStatus::Unsupported;
            result.error = "translation-table descriptor read prohibited by backing provider";
            return false;
        }
        memory.Read(descriptorAddress, descriptorBytes, sizeof descriptorBytes);
    } catch (const ARM32ExternalAbort&) {
        result.status = ARM32AccessStatus::ExternalAbort;
        result.faultStatus = 12; // Synchronous external abort on first-level walk.
        result.error = "synchronous external abort on translation-table walk";
        return false;
    } catch (...) {
        result.status = ARM32AccessStatus::BackingFailure;
        result.error = "translation-table backing read failed";
        return false;
    }

    const uint32_t descriptor = readLE32(descriptorBytes);
    const uint32_t type = descriptor & 3U;
    if (type == 0 || type == 3) {
        // Without the optional PXN attribute, first-level type 11 is reserved
        // and the architecture defines an access to it as a Translation fault.
        result.status = ARM32AccessStatus::TranslationFault;
        result.faultStatus = 5; // Section, first-level translation fault.
        return false;
    }
    if (type == 1) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "coarse second-level page tables are outside the selected profile";
        return false;
    }
    if (descriptor & (1U << 18)) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "short-descriptor supersections are outside the selected profile";
        return false;
    }

    // Accept only the conventional section fields used by this profile.
    // NS and the implementation-defined field are fixed to zero; nG has no
    // effect because this implementation has no TLB or address-space IDs.
    constexpr uint32_t kSectionFields = 0xFFF00000U | (1U << 17) | (1U << 16) |
        (1U << 15) | (7U << 12) | (3U << 10) | (15U << 5) |
        (1U << 4) | (1U << 3) | (1U << 2) | (1U << 1);
    if (descriptor & ~kSectionFields) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "section descriptor uses unsupported or reserved fields";
        return false;
    }
    // TEX=001,C=0,B=0 is Normal, outer and inner non-cacheable memory.
    if (((descriptor >> 12) & 7U) != 1U || (descriptor & 0xCU) != 0) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "section memory attributes are outside the selected profile";
        return false;
    }

    const uint8_t domain = static_cast<uint8_t>((descriptor >> 5) & 15U);
    result.domain = domain;
    const uint32_t domainAccess = (state_.getDACR() >> (domain * 2U)) & 3U;
    if (domainAccess == 0) {
        result.status = ARM32AccessStatus::DomainFault;
        result.faultStatus = 9;
        return false;
    }
    if (domainAccess == 2) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "reserved DACR domain mode";
        return false;
    }

    if (domainAccess == 1) {
        const uint8_t ap = static_cast<uint8_t>(((descriptor >> 10) & 3U) |
                                                 ((descriptor >> 13) & 4U));
        if (ap == 4) {
            result.status = ARM32AccessStatus::Unsupported;
            result.error = "reserved section AP encoding";
            return false;
        }
        bool readable = false;
        bool writable = false;
        switch (ap) {
            case 0: break;
            case 1: readable = access.privileged; writable = access.privileged; break;
            case 2: readable = true; writable = access.privileged; break;
            case 3: readable = true; writable = true; break;
            case 5: readable = access.privileged; break;
            case 6: case 7: readable = true; break;
            default: break;
        }
        const bool executeNever = (descriptor & (1U << 4)) != 0;
        const bool permissionDenied =
            (access.kind == ARM32AccessKind::Write && !writable) ||
            (access.kind != ARM32AccessKind::Write && !readable) ||
            (access.kind == ARM32AccessKind::Fetch && executeNever);
        if (permissionDenied) {
            result.status = ARM32AccessStatus::PermissionFault;
            result.faultStatus = 13;
            return false;
        }
    }

    physicalAddress = (descriptor & 0xFFF00000U) | (access.address & 0x000FFFFFU);
    return true;
}

ARM32ISAPlugin::MemoryAccessResult ARM32ISAPlugin::accessMemory(
        IMemory& memory, const ARM32Access& access, uint32_t& value) {
    MemoryAccessResult result;
    if ((access.width != 1 && access.width != 2 && access.width != 4) ||
        (access.kind == ARM32AccessKind::Fetch && access.width != 4)) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "unsupported ARM32 memory access width";
        return result;
    }
    if ((uint64_t(access.address) + access.width) > (uint64_t(1) << 32)) {
        result.status = ARM32AccessStatus::Unsupported;
        result.error = "ARM32 access crosses the 32-bit address-space boundary";
        return result;
    }
    if ((access.address & (access.width - 1U)) &&
        (state_.alignmentCheck() || access.kind == ARM32AccessKind::Fetch)) {
        result.status = ARM32AccessStatus::AlignmentFault;
        result.faultStatus = 1;
        return result;
    }

    uint32_t physicalAddress = access.address;
    if (!translateAddress(memory, access, physicalAddress, result)) return result;
    result.status = accessARM32Memory(memory,
        {physicalAddress, access.width, access.kind, access.privileged},
        state_.alignmentCheck(), value);
    if (result.status == ARM32AccessStatus::ExternalAbort) result.faultStatus = 8;
    if (result.status == ARM32AccessStatus::Unsupported)
        result.error = "translated access prohibited by backing provider";
    if (result.status == ARM32AccessStatus::BackingFailure)
        result.error = "translated data backing access failed";
    return result;
}

ARM32ISAPlugin::FetchResult ARM32ISAPlugin::fetchInstruction(IMemory& memory,
                                                              uint64_t address) {
    FetchResult result;
    if (address > UINT32_MAX) {
        result.error = "instruction address exceeds ARM32 address space";
        return result;
    }
    if ((address & 3U) != 0) {
        result.error = "misaligned A32 instruction address";
        return result;
    }
    uint32_t value = 0;
    const auto access = accessMemory(memory,
        {static_cast<uint32_t>(address), 4, ARM32AccessKind::Fetch, state_.isPrivileged()}, value);
    result.ok = access.status == ARM32AccessStatus::Success;
    result.word = value;
    if (access.status == ARM32AccessStatus::TranslationFault ||
        access.status == ARM32AccessStatus::DomainFault ||
        access.status == ARM32AccessStatus::PermissionFault ||
        (access.status == ARM32AccessStatus::ExternalAbort && access.faultStatus == 12)) {
        result.guestFault = true;
        result.faultStatus = access.faultStatus;
    } else if (access.status == ARM32AccessStatus::ExternalAbort) {
        result.externalAbort = true;
        result.guestFault = true;
        result.faultStatus = 8;
    } else if (!result.ok) {
        result.error = access.error.empty() ? "instruction backing read failed" : access.error;
        systemControlError_ = result.error;
    }
    return result;
}

bool ARM32ISAPlugin::decodeInstruction(uint32_t raw, uint32_t address,
                                       DecodedInstruction& decoded,
                                       std::string& error) {
    const uint8_t condition = static_cast<uint8_t>(raw >> 28);
    if (raw == 0xF57FF04FU || raw == 0xF57FF05FU || raw == 0xF57FF06FU) {
        decoded = DecodedInstruction{};
        decoded.raw = raw;
        decoded.address = address;
        decoded.condition = kConditionAL;
        decoded.operation = raw == 0xF57FF04FU ? Operation::DSB :
                            raw == 0xF57FF05FU ? Operation::DMB : Operation::ISB;
        return true;
    }
    if (condition == 0xFU) {
        error = "unconditional encoding space is unsupported";
        return false;
    }
    if ((raw & 0x0F000010U) == 0x0E000010U) {
        decoded = DecodedInstruction{};
        decoded.raw = raw;
        decoded.address = address;
        decoded.condition = condition;
        decoded.operation = (raw & (1U << 20)) ? Operation::MRC : Operation::MCR;
        decoded.opc1 = (raw >> 21) & 7U;
        decoded.crn = (raw >> 16) & 15U;
        decoded.rd = (raw >> 12) & 15U;
        decoded.coprocessor = (raw >> 8) & 15U;
        decoded.opc2 = (raw >> 5) & 7U;
        decoded.crm = raw & 15U;
        return true;
    }
    // A32 SVC A1, UDF A1 and the bounded MOVS PC, LR return form.
    if ((raw & 0x0F000000U) == 0x0F000000U ||
        (raw & 0x0FF000F0U) == 0x07F000F0U ||
        (raw & 0x0FFFFFFFU) == 0x01B0F00EU) {
        decoded = DecodedInstruction{};
        decoded.raw = raw;
        decoded.address = address;
        decoded.condition = condition;
        if ((raw & 0x0F000000U) == 0x0F000000U) {
            decoded.operation = Operation::SVC;
            decoded.immediate = raw & 0xFFFFFFU;
        } else if ((raw & 0x0FF000F0U) == 0x07F000F0U) {
            decoded.operation = Operation::UDF;
            decoded.immediate = ((raw >> 4) & 0xFFF0U) | (raw & 15U);
        } else {
            decoded.operation = Operation::ExceptionReturn;
        }
        return true;
    }
    // SUBS PC, LR, #4/#8 restores CPSR for abort retry.
    if ((raw & 0x0FFFFFFFU) == 0x025EF004U ||
        (raw & 0x0FFFFFFFU) == 0x025EF008U) {
        decoded = DecodedInstruction{};
        decoded.raw = raw; decoded.address = address; decoded.condition = condition;
        decoded.operation = Operation::ExceptionReturn; decoded.immediate = raw & 255U;
        return true;
    }
    const bool single = (raw & 0x0C000000U) == 0x04000000U;
    const bool half = (raw & 0x0E0000F0U) == 0x000000B0U;
    if (single || half) {
        decoded = DecodedInstruction{};
        auto& d = decoded;
        d.raw = raw; d.address = address; d.condition = condition;
        d.operation = (raw & (1U << 20)) ? Operation::Load : Operation::Store;
        d.rn = (raw >> 16) & 15U; d.rd = (raw >> 12) & 15U;
        d.rm = raw & 15U;
        d.preIndex = (raw & (1U << 24)) != 0;
        d.addOffset = (raw & (1U << 23)) != 0;
        const bool w = (raw & (1U << 21)) != 0;
        d.writeback = !d.preIndex || w;
        d.width = half ? 2 : ((raw & (1U << 22)) ? 1 : 4);
        d.immediateOperand = half ? (raw & (1U << 22)) != 0 : (raw & (1U << 25)) == 0;
        if (!d.preIndex && w) {
            error = "unprivileged transfer forms are unsupported"; return false;
        }
        if (d.rd == 15 || (d.writeback && (d.rn == 15 || d.rn == d.rd)) ||
            (d.rn == 15 && (!d.preIndex || !d.immediateOperand || d.operation != Operation::Load)) ||
            (!d.immediateOperand && (d.rm == 15 || (d.writeback && d.rm == d.rn)))) {
            error = "unpredictable or unsupported transfer operands"; return false;
        }
        if (d.immediateOperand)
            d.immediate = half ? (((raw >> 8) & 15U) << 4) | (raw & 15U) : raw & 0xFFFU;
        else if ((half && (raw & 0xF00U)) || (!half && (raw & 0xFF0U))) {
            error = "shifted or reserved transfer offset unsupported"; return false;
        }
        return true;
    }
    if (((raw >> 26) & 3U) != 0) {
        error = "instruction is outside A32 data-processing class";
        return false;
    }

    // Status-register encodings occupy the data-processing space. Decode
    // them before ordinary data processing and reject invalid operands.
    const bool mrs = (raw & 0x0FBF0FFFU) == 0x010F0000U;
    const bool msrRegister = (raw & 0x0FB0FFF0U) == 0x0120F000U;
    const bool msrImmediate = (raw & 0x0FB0F000U) == 0x0320F000U;
    if (mrs || msrRegister || msrImmediate) {
        decoded = DecodedInstruction{};
        decoded.raw = raw;
        decoded.address = address;
        decoded.condition = condition;
        decoded.operation = mrs ? Operation::MRS : Operation::MSR;
        decoded.savedStatus = (raw & (1U << 22)) != 0;
        decoded.rd = static_cast<uint8_t>((raw >> 12) & 15U);
        decoded.rm = static_cast<uint8_t>(raw & 15U);
        decoded.fieldMask = static_cast<uint8_t>((raw >> 16) & 15U);
        decoded.immediateOperand = msrImmediate;
        if ((mrs && decoded.rd == 15) ||
            (!mrs && (decoded.fieldMask == 0 || (msrRegister && decoded.rm == 15)))) {
            error = "unpredictable or unsupported status-register operand";
            return false;
        }
        if (msrImmediate)
            decoded.immediate = rotateRight(raw & 0xFFU, ((raw >> 8) & 15U) * 2U);
        return true;
    }

    const uint8_t opcode = static_cast<uint8_t>((raw >> 21) & 0xFU);
    Operation operation;
    switch (opcode) {
        case 0xD: operation = Operation::MOV; break;
        case 0x4: operation = Operation::ADD; break;
        case 0x2: operation = Operation::SUB; break;
        case 0xA: operation = Operation::CMP; break;
        case 0x0: operation = Operation::AND; break;
        case 0xC: operation = Operation::ORR; break;
        case 0x1: operation = Operation::EOR; break;
        case 0xE: operation = Operation::BIC; break;
        default:
            error = "unsupported A32 data-processing opcode";
            return false;
    }

    const bool immediateOperand = ((raw >> 25) & 1U) != 0;
    const bool setFlags = ((raw >> 20) & 1U) != 0;
    const uint8_t rn = static_cast<uint8_t>((raw >> 16) & 0xFU);
    const uint8_t rd = static_cast<uint8_t>((raw >> 12) & 0xFU);
    const uint8_t rm = static_cast<uint8_t>(raw & 0xFU);
    if (rd == 15) {
        error = "writes to R15 require branch or exception-return semantics";
        return false;
    }
    if (operation == Operation::BIC && (rn == 15 || (!immediateOperand && rm == 15))) {
        error = "BIC PC source operands are outside the bounded profile";
        return false;
    }
    if (operation == Operation::MOV && rn != 0) {
        error = "MOV requires the reserved Rn field to be zero";
        return false;
    }
    if (operation == Operation::CMP && (!setFlags || rd != 0)) {
        error = "CMP requires S=1 and the reserved Rd field to be zero";
        return false;
    }

    decoded = DecodedInstruction{};
    decoded.raw = raw;
    decoded.address = address;
    decoded.operation = operation;
    decoded.condition = condition;
    decoded.rn = rn;
    decoded.rd = rd;
    decoded.rm = rm;
    decoded.immediateOperand = immediateOperand;
    decoded.setFlags = operation == Operation::CMP || setFlags;

    if (immediateOperand) {
        const uint32_t imm8 = raw & 0xFFU;
        const unsigned rotation = ((raw >> 8) & 0xFU) * 2U;
        decoded.immediate = rotateRight(imm8, rotation);
        decoded.immediateCarryValid = rotation != 0;
        decoded.immediateCarry = (decoded.immediate & 0x80000000U) != 0;
    } else {
        // ARM32-1 supports only an unshifted Rm.  This explicitly excludes
        // all barrel-shifter and register-specified shift encodings.
        if ((raw & 0xFF0U) != 0) {
            error = "only unshifted register operands are supported";
            return false;
        }
    }
    return true;
}

const char* ARM32ISAPlugin::operationName(Operation operation) {
    switch (operation) {
        case Operation::MOV: return "MOV";
        case Operation::ADD: return "ADD";
        case Operation::SUB: return "SUB";
        case Operation::CMP: return "CMP";
        case Operation::AND: return "AND";
        case Operation::ORR: return "ORR";
        case Operation::EOR: return "EOR";
        case Operation::MRS: return "MRS";
        case Operation::MSR: return "MSR";
        case Operation::SVC: return "SVC";
        case Operation::UDF: return "UDF";
        case Operation::ExceptionReturn: return "MOVS";
        case Operation::MRC: return "MRC";
        case Operation::MCR: return "MCR";
        case Operation::ISB: return "ISB";
        case Operation::DSB: return "DSB";
        case Operation::DMB: return "DMB";
        case Operation::Load: return "LDR";
        case Operation::Store: return "STR";
        case Operation::PrefetchAbort: return "PREFETCH ABORT";
        case Operation::BIC: return "BIC";
    }
    return "?";
}

std::string ARM32ISAPlugin::formatDisassembly(const DecodedInstruction& decoded) {
    static const char* conditions[] = {
        "EQ", "NE", "CS", "CC", "MI", "PL", "VS", "VC",
        "HI", "LS", "GE", "LT", "GT", "LE", "", "NV"
    };
    std::ostringstream out;
    out << operationName(decoded.operation) << conditions[decoded.condition];
    if (decoded.operation == Operation::ISB) return out.str() + " SY";
    if (decoded.operation == Operation::MRC || decoded.operation == Operation::MCR) {
        out << " p" << unsigned(decoded.coprocessor) << ", " << unsigned(decoded.opc1)
            << ", R" << unsigned(decoded.rd) << ", c" << unsigned(decoded.crn)
            << ", c" << unsigned(decoded.crm) << ", " << unsigned(decoded.opc2);
        return out.str();
    }
    if (decoded.operation == Operation::SVC || decoded.operation == Operation::UDF) {
        out << " #0x" << std::hex << decoded.immediate;
        return out.str();
    }
    if (decoded.operation == Operation::ExceptionReturn)
        return decoded.immediate ? "SUBS PC, LR, #" + std::to_string(decoded.immediate) : out.str() + " PC, LR";
    if (decoded.operation == Operation::Load || decoded.operation == Operation::Store) {
        if (decoded.width == 1) out << "B";
        if (decoded.width == 2) out << "H";
        out << " R" << unsigned(decoded.rd) << ", [R" << unsigned(decoded.rn) << "]";
        return out.str();
    }
    if (decoded.operation == Operation::MRS) {
        out << " R" << unsigned(decoded.rd) << ", " << (decoded.savedStatus ? "SPSR" : "CPSR");
        return out.str();
    }
    if (decoded.operation == Operation::MSR) {
        out << " " << (decoded.savedStatus ? "SPSR" : "CPSR") << "_";
        for (int bit = 3; bit >= 0; --bit)
            if (decoded.fieldMask & (1U << bit)) out << "cxsf"[bit];
        if (decoded.immediateOperand) out << ", #0x" << std::hex << decoded.immediate;
        else out << ", R" << unsigned(decoded.rm);
        return out.str();
    }

    if (decoded.operation != Operation::CMP && decoded.setFlags) out << 'S';
    out << " R" << static_cast<unsigned>(decoded.rd);
    if (decoded.operation != Operation::MOV) {
        out << ", R" << static_cast<unsigned>(decoded.rn);
    }
    if (decoded.immediateOperand) {
        out << ", #0x" << std::hex << decoded.immediate;
    } else {
        out << ", R" << std::dec << static_cast<unsigned>(decoded.rm);
    }
    return out.str();
}

ISADecodeResult ARM32ISAPlugin::decode(IMemory& memory) {
    decodedValid_ = false;
    ISADecodeResult result;
    const uint32_t address = state_.getPC();
    result.instructionAddress = address;
    result.instructionLength = 4;
    const FetchResult fetched = fetchInstruction(memory, address);
    if (!fetched.ok) {
        if (fetched.guestFault) {
            decoded_ = DecodedInstruction{};
            decoded_.address = address; decoded_.condition = kConditionAL;
            decoded_.operation = Operation::PrefetchAbort;
            decoded_.faultStatus = fetched.faultStatus;
            decodedValid_ = true; result.valid = true; result.internalData = &decoded_;
            result.disassembly = "PREFETCH ABORT";
            return result;
        }
        result.disassembly = "FETCH ERROR: " + fetched.error;
        return result;
    }
    std::string error;
    if (!decodeInstruction(fetched.word, address, decoded_, error)) {
        std::ostringstream out;
        out << "UNSUPPORTED 0x" << std::hex << std::setw(8) << std::setfill('0')
            << fetched.word << ": " << error;
        result.disassembly = out.str();
        return result;
    }
    decodedValid_ = true;
    result.valid = true;
    result.internalData = &decoded_;
    result.disassembly = formatDisassembly(decoded_);
    return result;
}

size_t ARM32ISAPlugin::getInstructionLength(IMemory& memory, uint64_t address) {
    return fetchInstruction(memory, address).ok ? 4 : 0;
}

bool ARM32ISAPlugin::conditionPassed(uint8_t condition, const ARM32ISAState& state) {
    const bool n = state.flagN();
    const bool z = state.flagZ();
    const bool c = state.flagC();
    const bool v = state.flagV();
    switch (condition) {
        case kConditionEQ: return z;
        case kConditionNE: return !z;
        case kConditionCS: return c;
        case kConditionCC: return !c;
        case kConditionMI: return n;
        case kConditionPL: return !n;
        case kConditionVS: return v;
        case kConditionVC: return !v;
        case kConditionHI: return c && !z;
        case kConditionLS: return !c || z;
        case kConditionGE: return n == v;
        case kConditionLT: return n != v;
        case kConditionGT: return !z && n == v;
        case kConditionLE: return z || n != v;
        case kConditionAL: return true;
        default: return false;
    }
}

uint32_t ARM32ISAPlugin::readOperandRegister(const ARM32ISAState& state,
                                             uint8_t index,
                                             uint32_t instructionAddress) {
    return index == 15 ? instructionAddress + 8U : state.readRegister(index);
}

void ARM32ISAPlugin::updateNZ(uint32_t result) {
    uint32_t cpsr = state_.getCPSR() & ~(ARM32ISAState::kCpsrN | ARM32ISAState::kCpsrZ);
    if ((result & 0x80000000U) != 0) cpsr |= ARM32ISAState::kCpsrN;
    if (result == 0) cpsr |= ARM32ISAState::kCpsrZ;
    state_.setCPSR(cpsr);
}

void ARM32ISAPlugin::updateArithmeticFlags(uint32_t left, uint32_t right,
                                            uint32_t result, bool subtraction,
                                            bool carry) {
    uint32_t cpsr = state_.getCPSR() & ~(ARM32ISAState::kCpsrN |
                                          ARM32ISAState::kCpsrZ |
                                          ARM32ISAState::kCpsrC |
                                          ARM32ISAState::kCpsrV);
    if ((result & 0x80000000U) != 0) cpsr |= ARM32ISAState::kCpsrN;
    if (result == 0) cpsr |= ARM32ISAState::kCpsrZ;
    if (carry) cpsr |= ARM32ISAState::kCpsrC;
    const bool overflow = subtraction
        ? (((left ^ right) & (left ^ result) & 0x80000000U) != 0)
        : (((~(left ^ right)) & (left ^ result) & 0x80000000U) != 0);
    if (overflow) cpsr |= ARM32ISAState::kCpsrV;
    state_.setCPSR(cpsr);
}

void ARM32ISAPlugin::advancePC(uint32_t instructionAddress) {
    state_.setPC(instructionAddress + 4U);
}

void ARM32ISAPlugin::enterException(ExceptionClass exception, uint32_t instructionAddress) {
    using Mode = ARM32ISAState::Mode;
    struct Entry { Mode mode; uint32_t vectorOffset; uint32_t setMask; };
    // A32 and little endian remain fixed. SCTLR.V overrides VBAR.
    static constexpr Entry entries[] = {{Mode::Supervisor, 0x08U, ARM32ISAState::kCpsrI},
        {Mode::Undefined, 0x04U, ARM32ISAState::kCpsrI},
        {Mode::Abort, 0x0CU, ARM32ISAState::kCpsrI | (1U << 8)},
        {Mode::Abort, 0x10U, ARM32ISAState::kCpsrI | (1U << 8)},
        {Mode::Irq, 0x18U, ARM32ISAState::kCpsrI | ARM32ISAState::kCpsrA},
        {Mode::Fiq, 0x1CU, ARM32ISAState::kCpsrI | ARM32ISAState::kCpsrF | ARM32ISAState::kCpsrA}};
    const Entry entry = entries[static_cast<unsigned>(exception)];
    const uint32_t saved = state_.getCPSR();
    const uint32_t returnAddress = instructionAddress + (exception == ExceptionClass::DataAbort ? 8U : 4U);
    const uint32_t next = (saved & ~ARM32ISAState::kCpsrModeMask) |
                          static_cast<uint32_t>(entry.mode) | entry.setMask;
    state_.setCPSR(next);
    state_.setSPSR(saved);
    state_.writeRegister(14, returnAddress);
    state_.setPC(state_.vectorBase() + entry.vectorOffset);
}

ISAExecutionResult ARM32ISAPlugin::executeSystemControl() {
    const auto& d = decoded_;
    enum class Register { Midr, Mpidr, Sctlr, Vbar, TTBR0, TTBR1, TTBCR, DACR,
                          Dfsr, Dfar, Ifsr, Ifar, Unsupported };
    Register reg = Register::Unsupported;
    const bool barrier = d.coprocessor == 15 && d.opc1 == 0 && d.crn == 7 &&
        d.operation == Operation::MCR &&
        ((d.crm == 5 && d.opc2 == 4) || (d.crm == 10 && (d.opc2 == 4 || d.opc2 == 5)));
    if (barrier) {
        if (d.rd == 15) {
            systemControlError_ = "CP15 R15 operand is unpredictable and outside the bounded profile";
            return ISAExecutionResult::EXCEPTION;
        }
        // CP15BEN is fixed enabled. Execution is synchronous and this subset
        // has no pending memory operations or instruction prefetch state.
        advancePC(d.address);
        return ISAExecutionResult::CONTINUE;
    }
    const bool invalidateAll = d.coprocessor == 15 && d.opc1 == 0 &&
        d.operation == Operation::MCR && d.crn == 8 && d.crm == 7 && d.opc2 == 0;
    if (d.coprocessor == 15 && d.opc1 == 0 && d.crm == 0) {
        // Unallocated principal ID encodings map to MIDR (DDI 0406C.d B3).
        if (d.crn == 0 && (d.opc2 == 0 || d.opc2 == 4 || d.opc2 == 6 || d.opc2 == 7))
            reg = Register::Midr;
        if (d.crn == 0 && d.opc2 == 5) reg = Register::Mpidr;
        if (d.crn == 1 && d.opc2 == 0) reg = Register::Sctlr;
        if (d.crn == 2 && d.opc2 == 0) reg = Register::TTBR0;
        if (d.crn == 2 && d.opc2 == 1) reg = Register::TTBR1;
        if (d.crn == 2 && d.opc2 == 2) reg = Register::TTBCR;
        if (d.crn == 3 && d.opc2 == 0) reg = Register::DACR;
        if (d.crn == 5 && d.opc2 == 0) reg = Register::Dfsr;
        if (d.crn == 5 && d.opc2 == 1) reg = Register::Ifsr;
        if (d.crn == 6 && d.opc2 == 0) reg = Register::Dfar;
        if (d.crn == 6 && d.opc2 == 2) reg = Register::Ifar;
        if (d.crn == 12 && d.opc2 == 0) reg = Register::Vbar;
    }
    // B3: all User-mode CP15 accesses are UNDEFINED, including unallocated
    // selectors. PC/APSR operands are UNPREDICTABLE for CP15.
    if (d.coprocessor == 15 && !state_.isPrivileged()) {
        enterException(ExceptionClass::UndefinedInstruction, d.address);
        return ISAExecutionResult::CONTINUE;
    }
    if (d.coprocessor == 15 && d.rd == 15) {
        systemControlError_ = "CP15 R15 operand is unpredictable and outside the bounded profile";
        return ISAExecutionResult::EXCEPTION;
    }
    if (invalidateAll) {
        // No TLB is implemented; a global invalidate has no cached state.
        advancePC(d.address);
        return ISAExecutionResult::CONTINUE;
    }
    // No Security, Generic Timer or implementation-defined c15 registers
    // are modeled. These primary registers are unallocated in this profile.
    if (d.coprocessor == 15 && (d.crn == 4 || d.crn == 14 || d.crn == 15)) {
        enterException(ExceptionClass::UndefinedInstruction, d.address);
        return ISAExecutionResult::CONTINUE;
    }
    if (reg == Register::Unsupported) {
        systemControlError_ = "unsupported coprocessor or CP15 selector";
        return ISAExecutionResult::EXCEPTION;
    }
    const bool read = d.operation == Operation::MRC;
    if (!read && (reg == Register::Midr || reg == Register::Mpidr)) {
        systemControlError_ = "write to read-only CP15 register is unpredictable";
        return ISAExecutionResult::EXCEPTION;
    }
    if (read) {
        uint32_t value = 0;
        switch (reg) {
            case Register::Midr: value = ARM32ISAState::kMidr; break;
            case Register::Mpidr: value = ARM32ISAState::kMpidr; break;
            case Register::Sctlr: value = state_.getSCTLR(); break;
            case Register::Vbar: value = state_.getVBAR(); break;
            case Register::TTBR0: value = state_.getTTBR0(); break;
            case Register::TTBR1: value = state_.getTTBR1(); break;
            case Register::TTBCR: value = state_.getTTBCR(); break;
            case Register::DACR: value = state_.getDACR(); break;
            case Register::Dfsr: value = state_.getDFSR(); break;
            case Register::Dfar: value = state_.getDFAR(); break;
            case Register::Ifsr: value = state_.getIFSR(); break;
            case Register::Ifar: value = state_.getIFAR(); break;
            case Register::Unsupported: return ISAExecutionResult::EXCEPTION;
        }
        state_.writeRegister(d.rd, value);
    } else {
        const uint32_t value = state_.readRegister(d.rd);
        if (reg == Register::Sctlr && !state_.writeSCTLR(value)) {
            systemControlError_ = "SCTLR requests an unsupported control setting";
            return ISAExecutionResult::EXCEPTION;
        }
        if (reg == Register::TTBR0 && !state_.writeTTBR0(value)) {
            systemControlError_ = "TTBR0 base is not 16 KiB aligned or uses unsupported attributes";
            return ISAExecutionResult::EXCEPTION;
        }
        if (reg == Register::TTBR1 && !state_.writeTTBR1(value)) {
            systemControlError_ = "TTBR1 base is not 16 KiB aligned or uses unsupported attributes";
            return ISAExecutionResult::EXCEPTION;
        }
        if (reg == Register::TTBCR && !state_.writeTTBCR(value)) {
            systemControlError_ = "TTBCR setting is outside the selected N=0 profile";
            return ISAExecutionResult::EXCEPTION;
        }
        if (reg == Register::DACR && !state_.writeDACR(value)) {
            systemControlError_ = "DACR contains a reserved domain access mode";
            return ISAExecutionResult::EXCEPTION;
        }
        if (reg == Register::Vbar) state_.writeVBAR(value);
        if (reg == Register::Dfsr) state_.writeDFSR(value);
        if (reg == Register::Dfar) state_.writeDFAR(value);
        if (reg == Register::Ifsr) state_.writeIFSR(value);
        if (reg == Register::Ifar) state_.writeIFAR(value);
    }
    advancePC(d.address);
    return ISAExecutionResult::CONTINUE;
}

bool ARM32ISAPlugin::returnFromException(uint32_t adjustment) {
    if (!state_.hasSPSR()) return false;
    // Read both operands from the exception bank before changing mode.
    const uint32_t saved = state_.getSPSR();
    const uint32_t target = state_.readRegister(14) - adjustment;
    ARM32ISAState::Mode mode;
    if ((saved & ~ARM32ISAState::kStatusMask) != 0 ||
        !ARM32ISAState::decodeMode(saved & ARM32ISAState::kCpsrModeMask, mode)) return false;
    state_.setCPSR(saved);
    // ARMv7 BranchWritePC in ARM state clears address bits [1:0].
    state_.setPC(target & ~3U);
    return true;
}

ISAExecutionResult ARM32ISAPlugin::executeMemory(IMemory& memory) {
    const auto& d = decoded_;
    const bool load = d.operation == Operation::Load;
    const uint32_t base = d.rn == 15 ? d.address + 8U : state_.readRegister(d.rn);
    const uint32_t offset = d.immediateOperand ? d.immediate : state_.readRegister(d.rm);
    const uint32_t indexed = d.addOffset ? base + offset : base - offset;
    const uint32_t address = d.preIndex ? indexed : base;
    uint32_t value = load ? 0 : state_.readRegister(d.rd);
    const auto access = accessMemory(memory,
        {address, d.width, load ? ARM32AccessKind::Read : ARM32AccessKind::Write,
         state_.isPrivileged()}, value);
    const auto status = access.status;
    if (status == ARM32AccessStatus::AlignmentFault ||
        status == ARM32AccessStatus::ExternalAbort ||
        status == ARM32AccessStatus::TranslationFault ||
        status == ARM32AccessStatus::DomainFault ||
        status == ARM32AccessStatus::PermissionFault) {
        uint32_t fault = status == ARM32AccessStatus::AlignmentFault ? 1U : access.faultStatus;
        if (status == ARM32AccessStatus::DomainFault || status == ARM32AccessStatus::PermissionFault)
            fault |= uint32_t(access.domain) << 4;
        state_.recordDataFault(address, fault, !load);
        enterException(ExceptionClass::DataAbort, d.address);
        return ISAExecutionResult::CONTINUE;
    }
    if (status != ARM32AccessStatus::Success) {
        systemControlError_ = access.error.empty() ? "unsupported memory access" : access.error;
        return ISAExecutionResult::EXCEPTION;
    }
    // The supported single transfers perform writeback after the memory
    // operation. Synchronous faults leave the destination and base unchanged.
    if (load) state_.writeRegister(d.rd, value);
    if (d.writeback) state_.writeRegister(d.rn, indexed);
    advancePC(d.address);
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult ARM32ISAPlugin::execute(IMemory& memory, const ISADecodeResult& decodeResult) {
    systemControlError_.clear();
    if (!decodeResult.valid || decodeResult.internalData != &decoded_ || !decodedValid_ ||
        decodeResult.instructionLength != 4 || decodeResult.instructionAddress != state_.getPC() ||
        decoded_.address != state_.getPC()) {
        return ISAExecutionResult::EXCEPTION;
    }
    decodedValid_ = false;
    if (decoded_.operation == Operation::PrefetchAbort) {
        // IFSR has no Domain field in the short-descriptor format.
        state_.recordInstructionFault(decoded_.address, decoded_.faultStatus);
        enterException(ExceptionClass::PrefetchAbort, decoded_.address);
        return ISAExecutionResult::CONTINUE;
    }
    if (!conditionPassed(decoded_.condition, state_)) {
        advancePC(decoded_.address);
        return ISAExecutionResult::CONTINUE;
    }

    if (decoded_.operation == Operation::ISB || decoded_.operation == Operation::DSB ||
        decoded_.operation == Operation::DMB) {
        advancePC(decoded_.address);
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.operation == Operation::MRC || decoded_.operation == Operation::MCR)
        return executeSystemControl();
    if (decoded_.operation == Operation::Load || decoded_.operation == Operation::Store)
        return executeMemory(memory);

    if (decoded_.operation == Operation::SVC || decoded_.operation == Operation::UDF) {
        enterException(decoded_.operation == Operation::SVC ? ExceptionClass::SupervisorCall :
                       ExceptionClass::UndefinedInstruction, decoded_.address);
        return ISAExecutionResult::CONTINUE;
    }
    if (decoded_.operation == Operation::ExceptionReturn)
        return returnFromException(decoded_.immediate) ? ISAExecutionResult::CONTINUE : ISAExecutionResult::EXCEPTION;

    if (decoded_.operation == Operation::MRS || decoded_.operation == Operation::MSR) {
        // A missing SPSR or an invalid requested state is an explicit profile
        // failure. No architectural state is changed on failure.
        if (decoded_.savedStatus && !state_.hasSPSR()) return ISAExecutionResult::EXCEPTION;
        if (decoded_.operation == Operation::MRS) {
            state_.writeRegister(decoded_.rd, decoded_.savedStatus ? state_.getSPSR() : state_.getCPSR());
        } else {
            const uint32_t source = decoded_.immediateOperand ? decoded_.immediate :
                state_.readRegister(decoded_.rm);
            uint32_t bytes = 0;
            for (unsigned i = 0; i < 4; ++i)
                if (decoded_.fieldMask & (1U << i)) bytes |= 0xFFU << (8*i);
            // MSR cannot change CPSR execution-state bits other than E.
            // This profile fixes E to little endian and rejects a request
            // to change it. SPSR writes must also describe supported A32.
            if ((bytes & (1U << 9)) && (source & (1U << 9)))
                return ISAExecutionResult::EXCEPTION;
            if (decoded_.savedStatus &&
                (source & bytes & ((1U << 24) | (3U << 25) | (63U << 10) | (1U << 5))))
                return ISAExecutionResult::EXCEPTION;
            uint32_t writable = 0xF80F0000U; // NZCVQ and GE
            if (decoded_.savedStatus || state_.isPrivileged()) writable |= 0x1DFU; // AIF, M
            const uint32_t mask = bytes & writable;
            const uint32_t old = decoded_.savedStatus ? state_.getSPSR() : state_.getCPSR();
            const uint32_t value = (old & ~mask) | (source & mask);
            ARM32ISAState::Mode mode;
            if (!ARM32ISAState::decodeMode(value & ARM32ISAState::kCpsrModeMask, mode))
                return ISAExecutionResult::EXCEPTION;
            if (decoded_.savedStatus) state_.setSPSR(value);
            else state_.setCPSR(value);
        }
        advancePC(decoded_.address);
        return ISAExecutionResult::CONTINUE;
    }

    const uint32_t left = decoded_.operation == Operation::MOV ? 0 :
        readOperandRegister(state_, decoded_.rn, decoded_.address);
    const uint32_t right = decoded_.immediateOperand ? decoded_.immediate :
        readOperandRegister(state_, decoded_.rm, decoded_.address);
    uint32_t result = 0;
    bool arithmetic = false;
    bool subtraction = false;
    bool carry = false;
    switch (decoded_.operation) {
        case Operation::MOV: result = right; break;
        case Operation::ADD:
            arithmetic = true;
            result = left + right;
            carry = (static_cast<uint64_t>(left) + right) > UINT32_MAX;
            break;
        case Operation::SUB:
        case Operation::CMP:
            arithmetic = true;
            subtraction = true;
            result = left - right;
            carry = left >= right; // ARM C means no borrow for subtraction.
            break;
        case Operation::AND: result = left & right; break;
        case Operation::ORR: result = left | right; break;
        case Operation::EOR: result = left ^ right; break;
        case Operation::BIC: result = left & ~right; break;
        case Operation::MRS: case Operation::MSR: case Operation::SVC:
        case Operation::UDF: case Operation::ExceptionReturn: case Operation::MRC:
        case Operation::MCR: case Operation::ISB: case Operation::DSB: case Operation::DMB:
        case Operation::Load: case Operation::Store:
        case Operation::PrefetchAbort: return ISAExecutionResult::EXCEPTION;
    }

    if (decoded_.operation != Operation::CMP) {
        state_.writeRegister(decoded_.rd, result);
    }
    if (decoded_.setFlags) {
        if (arithmetic) {
            updateArithmeticFlags(left, right, result, subtraction, carry);
        } else {
            updateNZ(result);
            if (decoded_.immediateCarryValid) {
                uint32_t cpsr = state_.getCPSR() & ~ARM32ISAState::kCpsrC;
                if (decoded_.immediateCarry) cpsr |= ARM32ISAState::kCpsrC;
                state_.setCPSR(cpsr);
            }
        }
    }
    advancePC(decoded_.address);
    return ISAExecutionResult::CONTINUE;
}

ISAExecutionResult ARM32ISAPlugin::step(IMemory& memory) {
    // Sample the deterministic interrupt source at the boundary before the
    // next instruction. Entry itself retires no guest instruction.
    const uint32_t cpsr = state_.getCPSR();
    if (state_.fiqPending() && !(cpsr & ARM32ISAState::kCpsrF)) {
        if (!state_.acknowledgeFIQ()) return ISAExecutionResult::EXCEPTION;
        enterException(ExceptionClass::FIQ, state_.getPC());
        decodedValid_ = false;
        return ISAExecutionResult::CONTINUE;
    }
    if (state_.irqPending() && !(cpsr & ARM32ISAState::kCpsrI)) {
        if (!state_.acknowledgeIRQ()) return ISAExecutionResult::EXCEPTION;
        enterException(ExceptionClass::IRQ, state_.getPC());
        decodedValid_ = false;
        return ISAExecutionResult::CONTINUE;
    }
    const ISADecodeResult decoded = decode(memory);
    if (!decoded.valid) return ISAExecutionResult::EXCEPTION;
    return execute(memory, decoded);
}

std::string ARM32ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    const FetchResult fetched = fetchInstruction(memory, address);
    if (!fetched.ok) return "<" + fetched.error + ">";
    DecodedInstruction decoded;
    std::string error;
    if (!decodeInstruction(fetched.word, static_cast<uint32_t>(address), decoded, error)) {
        return "<UNSUPPORTED: " + error + ">";
    }
    return formatDisassembly(decoded);
}

} // namespace ia64
