#pragma once
#include "PhysicalAddressMap.h"
#include "mips64/Mips64Cpu.h"

namespace ia64 {
constexpr uint64_t kMaltaGtBase = 0x1BE00000ULL;
constexpr uint64_t kMaltaGtSize = 0x1000;
constexpr uint64_t kGtPci0Command = 0xC00;
class Mips64Gt64120 final : public IMmioDevice {
public:
    static constexpr uint32_t kSwapMask = 0x00010C01;
    explicit Mips64Gt64120(mips64::Mips64Endianness endian);
    bool SupportsAccessWidth(size_t n) const noexcept override { return n == 4; }
    void Read(uint64_t offset, uint8_t* dst, size_t size) const override;
    void Write(uint64_t offset, const uint8_t* src, size_t size) override;
    void Reset() override;
    uint32_t Command() const noexcept { return command_; }
    bool ValidCommand(uint32_t value) const noexcept { return (value & ~kSwapMask) == 0; }
    void RestoreCommand(uint32_t value) noexcept { command_ = value; }
    std::map<std::string, uint64_t> InspectState() const override;
private:
    mips64::Mips64Endianness endian_;
    uint32_t command_ = 0;
};
}
