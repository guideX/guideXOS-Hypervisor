#pragma once

#include <stdexcept>
#include <cstdint>

// Faults raised by instruction execution and delivered by the IA-64 ISA.
enum class IA64InstructionFaultKind { ReservedRegisterField, RegisterNaTConsumption, IllegalOperation, UnalignedData };

class IA64InstructionFault final : public std::runtime_error {
public:
    explicit IA64InstructionFault(IA64InstructionFaultKind kind,
                                  uint64_t address = 0, bool write = false)
        : std::runtime_error("IA-64 instruction fault"), kind_(kind),
          address_(address), write_(write) {}
    IA64InstructionFaultKind GetKind() const { return kind_; }
    uint64_t GetAddress() const { return address_; }
    bool IsWrite() const { return write_; }
private:
    IA64InstructionFaultKind kind_;
    uint64_t address_;
    bool write_;
};
