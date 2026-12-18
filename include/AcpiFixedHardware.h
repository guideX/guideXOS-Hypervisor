#pragma once

#include "IODevice.h"
#include <cstdint>
#include <functional>
#include <utility>

namespace ia64 {

// Virtual platform address allocation. Neither aperture is guest RAM.
constexpr uint64_t kAcpiFixedBase = 0xF0000000ULL;
constexpr uint64_t kAcpiIoSapicBase = 0xF0001000ULL;
// Keep SCI outside the legacy ISA range used by IA-64 Itanium kernels.
constexpr uint32_t kAcpiSciGsi = 32;

struct AcpiFixedState {
    uint32_t counter = 0;
    uint32_t fraction = 0;
    uint16_t status = 0;
    uint16_t enable = 0;
    uint16_t control = 0;
    bool operator==(const AcpiFixedState&) const = default;
};

// ACPI fixed registers, with a 24-bit PM timer. One VM cycle represents
// one nanosecond. SCI_EN is hardwired for this ACPI-only platform.
class AcpiFixedHardware final : public IMemoryMappedDevice, public ITickableDevice {
public:
    static constexpr uint32_t kTimerHz = 3579545;
    static constexpr uint32_t kCyclesPerSecond = 1000000000;
    static constexpr uint16_t kEventMask = 0x0121;
    using SciLine = std::function<void(bool)>;
    using AccessObserver = std::function<void(uint64_t, size_t, bool, uint32_t)>;
    explicit AcpiFixedHardware(SciLine line = {});
    uint64_t GetBaseAddress() const override { return kAcpiFixedBase; }
    size_t GetSize() const override { return 0x1000; }
    bool Read(uint64_t address, uint8_t* data, size_t size) const override;
    bool Write(uint64_t address, const uint8_t* data, size_t size) override;
    void Tick(uint64_t cycles) override;
    // Platform inputs for a firmware global-lock notification or power button.
    void SignalEvent(uint16_t events);
    void SetAccessObserver(AccessObserver observer) { observer_ = std::move(observer); }
    AcpiFixedState State() const { return state_; }
    bool Restore(const AcpiFixedState& state);
    bool SciAsserted() const { return (state_.status & state_.enable) != 0; }
private:
    AcpiFixedState state_{};
    SciLine line_;
    AccessObserver observer_;
    void UpdateLine(bool previous);
};

struct AcpiIoSapicState {
    uint32_t selector = 0;
    uint32_t low = 1U << 16;
    uint32_t high = 0;
    bool line = false;
    bool remoteIrr = false;
    bool operator==(const AcpiIoSapicState&) const = default;
};

// One level-triggered GSI, with the IA-64 I/O SAPIC indirect register window.
class AcpiIoSapic final : public IMemoryMappedDevice {
public:
    using Deliver = std::function<bool(uint16_t, uint8_t)>;
    explicit AcpiIoSapic(Deliver deliver = {});
    uint64_t GetBaseAddress() const override { return kAcpiIoSapicBase; }
    size_t GetSize() const override { return 0x1000; }
    bool Read(uint64_t address, uint8_t* data, size_t size) const override;
    bool Write(uint64_t address, const uint8_t* data, size_t size) override;
    void SetLine(bool asserted);
    AcpiIoSapicState State() const { return state_; }
    bool Restore(const AcpiIoSapicState& state);
private:
    AcpiIoSapicState state_{};
    Deliver deliver_;
    void TryDeliver();
};

} // namespace ia64
