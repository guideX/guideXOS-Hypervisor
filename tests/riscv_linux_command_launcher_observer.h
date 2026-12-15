#pragma once

#include <cstdint>
#include <optional>

namespace riscv32_test {

inline std::optional<uint8_t> DecodeNormalExitCode(uint32_t waitStatus) {
    if ((waitStatus & 0x7FU) != 0 || (waitStatus & 0x80U) != 0)
        return std::nullopt;
    return static_cast<uint8_t>((waitStatus >> 8U) & 0xFFU);
}

inline bool WaitStatusMatchesExitCode(uint32_t waitStatus, uint8_t expected) {
    const auto code = DecodeNormalExitCode(waitStatus);
    return code.has_value() && *code == expected;
}

} // namespace riscv32_test
