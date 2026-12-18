#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace aarch64 {

// Armv8.0 debug register backing state. Debug event delivery is not implemented.
class AArch64DebugState {
public:
    static constexpr uint32_t kRevision = 1;
    static constexpr size_t kBreakpoints = 2;
    static constexpr size_t kWatchpoints = 2;
    static constexpr size_t kContextCapableIndex = 1;
    static constexpr uint64_t kMdscrMask =
        (UINT64_C(1) << 30) | (UINT64_C(1) << 29) | (UINT64_C(1) << 27) |
        (UINT64_C(1) << 26) | (UINT64_C(3) << 22) | (UINT64_C(1) << 21) |
        (UINT64_C(15) << 12) | (UINT64_C(1) << 6) | UINT64_C(1);
    // MDSCR fields accessible for writing only while the OS Lock is set.
    static constexpr uint64_t kMdscrLockedWriteMask = UINT64_C(0x6ce04040);
    // No FEAT_BWE, RME, ABLE or Debugv8p9. BAS is RES1 for AArch64-only.
    static constexpr uint32_t kBcrMask = 0x00FFE1E7u;
    static constexpr uint32_t kBcrBas = 0x000001E0u;
    static constexpr uint32_t kWcrMask = 0x1F1FFFFFu;

    struct Comparator {
        uint64_t value = 0;
        uint32_t control = 0;
    };

    AArch64DebugState() { reset(); }
    void reset() noexcept {
        breakpoints_ = {};
        for (auto& bp : breakpoints_) bp.control = kBcrBas;
        watchpoints_ = {};
        mdscr_ = 0;
        osLocked_ = true;
        doubleLocked_ = false;
        claims_ = receive_ = transmit_ = 0;
    }
    const Comparator& breakpoint(size_t index) const { return breakpoints_.at(index); }
    const Comparator& watchpoint(size_t index) const { return watchpoints_.at(index); }
    // Internal state installation rejects reserved bits and invalid indices.
    bool setBreakpoint(size_t index, uint64_t value, uint32_t control) noexcept {
        if (index >= kBreakpoints || (control & ~kBcrMask) != 0 ||
            (control & kBcrBas) != kBcrBas) return false;
        const uint32_t type = (control >> 20) & 15u;
        if (type > 3 || (type >= 2 && index != kContextCapableIndex)) return false;
        if (type >= 2 ? value > UINT32_MAX : !validAddress(value)) return false;
        breakpoints_[index] = {value, control};
        return true;
    }
    bool setWatchpoint(size_t index, uint64_t value, uint32_t control) noexcept {
        if (index >= kWatchpoints || (control & ~kWcrMask) != 0 ||
            !validAddress(value)) return false;
        watchpoints_[index] = {value, control};
        return true;
    }
    uint64_t mdscr() const noexcept { return mdscr_; }
    bool setMdscr(uint64_t value) noexcept {
        if ((value & ~kMdscrMask) != 0) return false;
        mdscr_ = value;
        return true;
    }
    bool osLocked() const noexcept { return osLocked_; }
    bool doubleLocked() const noexcept { return doubleLocked_; }
    void setLockState(bool os, bool twice) noexcept { osLocked_ = os; doubleLocked_ = twice; }
    uint32_t claims() const noexcept { return claims_; }
    bool setClaims(uint32_t value) noexcept {
        if (value > 0xffu) return false;
        claims_ = value;
        return true;
    }
    uint32_t receive() const noexcept { return receive_; }
    uint32_t transmit() const noexcept { return transmit_; }
    void setDccData(uint32_t rx, uint32_t tx) noexcept { receive_ = rx; transmit_ = tx; }
    bool isReset() const noexcept {
        if (mdscr_ || !osLocked_ || doubleLocked_ || claims_ || receive_ || transmit_) return false;
        for (const auto& bp : breakpoints_) if (bp.value || bp.control != kBcrBas) return false;
        for (const auto& wp : watchpoints_) if (wp.value || wp.control) return false;
        return true;
    }
private:
    // The baseline has no LVA extension. Address values retain the sign
    // extension of VA[48], and bits [1:0] are RES0.
    static bool validAddress(uint64_t value) noexcept {
        const uint64_t high = value >> 49;
        return (value & 3u) == 0 && high == ((value & (UINT64_C(1) << 48)) ? 0x7fffu : 0u);
    }
    std::array<Comparator, kBreakpoints> breakpoints_{};
    std::array<Comparator, kWatchpoints> watchpoints_{};
    uint64_t mdscr_ = 0;
    bool osLocked_ = true;
    bool doubleLocked_ = false;
    uint32_t claims_ = 0;
    uint32_t receive_ = 0;
    uint32_t transmit_ = 0;
};

} // namespace aarch64
