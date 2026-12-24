#include "mips64/Mips64Gt64120.h"
namespace ia64 {
Mips64Gt64120::Mips64Gt64120(mips64::Mips64Endianness e) : endian_(e) { Reset(); }
void Mips64Gt64120::Reset() {
    command_ = endian_ == mips64::Mips64Endianness::Little ? 0x10001U : 0;
}
static void validateGt(uint64_t offset, const void* data, size_t size) {
    if (!data || size != 4 || (offset & 3))
        throw PhysicalBusError(PhysicalBusErrorCode::InvalidWidth, "GT64120 requires aligned words");
    if (offset != kGtPci0Command)
        throw PhysicalBusError(PhysicalBusErrorCode::Unmapped, "unsupported GT64120 register");
}
void Mips64Gt64120::Read(uint64_t offset, uint8_t* dst, size_t size) const {
    validateGt(offset, dst, size);
    // Internal registers use little-endian byte lanes on the physical bus.
    for (unsigned i = 0; i < 4; ++i) dst[i] = uint8_t(command_ >> (8*i));
}
void Mips64Gt64120::Write(uint64_t offset, const uint8_t* src, size_t size) {
    validateGt(offset, src, size);
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) value |= uint32_t(src[i]) << (8*i);
    // Reserved bits read as zero. Reject other fields, including PCI
    // combining and synchronization controls, before changing state.
    value &= ~0xF800400EU;
    // Other command fields can affect PCI transactions and are not modeled.
    if (value & ~kSwapMask)
        throw PhysicalBusError(PhysicalBusErrorCode::DeviceFailure, "unsupported GT64120 command bits");
    command_ = value;
}
std::map<std::string, uint64_t> Mips64Gt64120::InspectState() const {
    return {{"PCI0_CMD", command_}};
}
}
