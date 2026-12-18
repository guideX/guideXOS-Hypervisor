#include "AcpiFixedHardware.h"

#include <algorithm>
#include <utility>

namespace ia64 {
namespace {
bool registerAccess(uint64_t offset, size_t size, uint64_t start, size_t length) {
    return (size == 1 || size == 2) && offset >= start &&
           offset - start < length && size <= length - (offset - start) &&
           (offset - start) % size == 0;
}
}

AcpiFixedHardware::AcpiFixedHardware(SciLine line) : line_(std::move(line)) {}

void AcpiFixedHardware::UpdateLine(bool previous) {
    if (line_ && previous != SciAsserted()) line_(SciAsserted());
}

bool AcpiFixedHardware::Read(uint64_t address, uint8_t* data, size_t size) const {
    if (!data || address < kAcpiFixedBase) return false;
    const uint64_t offset = address - kAcpiFixedBase;
    uint64_t start = 0;
    uint32_t value = 0;
    if (registerAccess(offset, size, 0, 2)) value = state_.status;
    else if (registerAccess(offset, size, 2, 2)) { start = 2; value = state_.enable; }
    else if (registerAccess(offset, size, 4, 2)) { start = 4; value = 1U | state_.control; }
    else if (offset == 8 && size == 4) { start = 8; value = state_.counter; }
    else return false;
    value >>= static_cast<unsigned>((offset - start) * 8);
    for (size_t i = 0; i < size; ++i) data[i] = static_cast<uint8_t>(value >> (8 * i));
    if (observer_) observer_(address, size, false, value);
    return true;
}

bool AcpiFixedHardware::Write(uint64_t address, const uint8_t* data, size_t size) {
    if (!data || address < kAcpiFixedBase) return false;
    const uint64_t offset = address - kAcpiFixedBase;
    const bool status = registerAccess(offset, size, 0, 2);
    const bool enable = registerAccess(offset, size, 2, 2);
    const bool control = registerAccess(offset, size, 4, 2);
    if (!status && !enable && !control) return false;
    const uint64_t start = status ? 0 : enable ? 2 : 4;
    uint16_t value = 0, mask = 0;
    for (size_t i = 0; i < size; ++i) {
        const unsigned shift = static_cast<unsigned>((offset - start + i) * 8);
        value |= static_cast<uint16_t>(data[i]) << shift;
        mask |= static_cast<uint16_t>(0xffU << shift);
    }
    const bool previous = SciAsserted();
    if (status) state_.status &= static_cast<uint16_t>(~(value & kEventMask));
    if (enable) state_.enable = static_cast<uint16_t>(
        ((state_.enable & ~mask) | (value & mask)) & kEventMask);
    // SLP_TYP is retained. No sleep states are published by this platform.
    // SCI_EN is read-only and SLP_EN is a write-only request.
    if (control) state_.control = static_cast<uint16_t>(
        ((state_.control & ~mask) | (value & mask)) & 0x1c00U);
    UpdateLine(previous);
    if (observer_) observer_(address, size, true, value);
    return true;
}

void AcpiFixedHardware::Tick(uint64_t cycles) {
    const uint64_t scaled = (cycles % kCyclesPerSecond) * kTimerHz + state_.fraction;
    const uint64_t ticks = (cycles / kCyclesPerSecond) * kTimerHz +
                           scaled / kCyclesPerSecond;
    state_.fraction = static_cast<uint32_t>(scaled % kCyclesPerSecond);
    if (!ticks) return;
    const bool previous = SciAsserted();
    if (ticks >= (1ULL << 23) - (state_.counter & ((1U << 23) - 1)))
        state_.status |= 1;
    state_.counter = static_cast<uint32_t>((state_.counter + ticks) & 0xffffffU);
    UpdateLine(previous);
}

void AcpiFixedHardware::SignalEvent(uint16_t events) {
    const bool previous = SciAsserted();
    state_.status |= events & 0x0120U;
    UpdateLine(previous);
}

bool AcpiFixedHardware::Restore(const AcpiFixedState& state) {
    if (state.counter > 0xffffffU || state.fraction >= kCyclesPerSecond ||
        (state.status & ~kEventMask) || (state.enable & ~kEventMask) ||
        (state.control & ~0x1c00U)) return false;
    state_ = state;
    return true;
}

AcpiIoSapic::AcpiIoSapic(Deliver deliver) : deliver_(std::move(deliver)) {}

bool AcpiIoSapic::Read(uint64_t address, uint8_t* data, size_t size) const {
    if (!data || size != 4 || address < kAcpiIoSapicBase) return false;
    const uint64_t offset = address - kAcpiIoSapicBase;
    uint32_t value = 0;
    if (offset == 0) value = state_.selector;
    else if (offset == 0x10) {
        switch (state_.selector) {
        case 0: value = 0; break;
        case 1: value = 0x20; break; // one redirection entry
        case 0x10: value = state_.low | (state_.remoteIrr ? 1U << 14 : 0); break;
        case 0x11: value = state_.high; break;
        default: return false;
        }
    } else return false;
    for (size_t i = 0; i < 4; ++i) data[i] = static_cast<uint8_t>(value >> (8 * i));
    return true;
}

bool AcpiIoSapic::Write(uint64_t address, const uint8_t* data, size_t size) {
    if (!data || size != 4 || address < kAcpiIoSapicBase) return false;
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) value |= static_cast<uint32_t>(data[i]) << (8 * i);
    const uint64_t offset = address - kAcpiIoSapicBase;
    if (offset == 0) state_.selector = value & 0xffU;
    else if (offset == 0x10) {
        if (state_.selector == 0x10) {
            // Vector, delivery, polarity, trigger and mask are writable.
            state_.low = value & 0x1a7ffU;
        } else if (state_.selector == 0x11) state_.high = value & 0xffff0000U;
        else return false;
        TryDeliver();
    } else if (offset == 0x40) {
        if ((value & 0xffU) == (state_.low & 0xffU)) {
            state_.remoteIrr = false;
            TryDeliver();
        }
    } else return false;
    return true;
}

void AcpiIoSapic::SetLine(bool asserted) {
    const bool previous = state_.line;
    state_.line = asserted;
    if (!previous && asserted) TryDeliver();
}

void AcpiIoSapic::TryDeliver() {
    if (!state_.line || state_.remoteIrr || (state_.low & (1U << 16)) ||
        (state_.low & 0x700U) || (state_.low & 0xffU) < 16 || !deliver_) return;
    if (deliver_(static_cast<uint16_t>(state_.high >> 16),
                 static_cast<uint8_t>(state_.low))) {
        state_.remoteIrr = (state_.low & (1U << 15)) != 0;
    }
}

bool AcpiIoSapic::Restore(const AcpiIoSapicState& state) {
    if (state.selector > 0xff || (state.low & ~0x1a7ffU) ||
        (state.high & 0xffffU) || (state.remoteIrr && !(state.low & (1U << 15))))
        return false;
    state_ = state;
    return true;
}

} // namespace ia64
