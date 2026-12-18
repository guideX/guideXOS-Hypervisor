#pragma once

#include <cstdint>
#include <algorithm>
#include <stdexcept>
#include <vector>

// Synthetic firmware reserves the Malta REVISION word in the reset window.
inline std::vector<uint8_t> reserveMaltaRevisionWord(std::vector<uint8_t> rom, bool little) {
    constexpr size_t offset = 0x20;
    constexpr size_t window = 4 * 1024 * 1024;
    if (rom.size() == window) {
        if (std::any_of(rom.end() - offset, rom.end(), [](uint8_t b) { return b != 0; }))
            throw std::invalid_argument("synthetic Malta ROM has no padding");
        rom.resize(window - offset);
    }
    rom.insert(rom.begin(), offset, 0);
    // BEQ zero,zero,+7 followed by a NOP delay slot.
    rom[little ? 0 : 3] = 7;
    rom[little ? 3 : 0] = 0x10;
    return rom;
}
