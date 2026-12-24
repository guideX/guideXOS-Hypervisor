#pragma once

#include <cstdint>
#include <exception>

namespace ia64 {

enum class ARM32AccessKind { Fetch, Read, Write };
enum class ARM32AccessStatus {
    Success, AlignmentFault, ExternalAbort, BackingFailure, Unsupported,
    TranslationFault, DomainFault, PermissionFault
};

struct ARM32Access {
    uint32_t address;
    unsigned width;
    ARM32AccessKind kind;
    bool privileged;
};

class IMemory;
// Transfers little-endian values. A failed write must have no side effects;
// device providers must opt in only when they can satisfy that contract.
ARM32AccessStatus accessARM32Memory(IMemory& memory, const ARM32Access& access,
                                    bool alignmentCheck, uint32_t& value);

// Only a backing provider that models a synchronous external bus abort may
// signal this exception. Ordinary host exceptions remain backing failures.
class ARM32ExternalAbort final : public std::exception {
public:
    const char* what() const noexcept override { return "synchronous external abort"; }
};

} // namespace ia64
