#include "riscv_linux_command_launcher_observer.h"

#include <iostream>
#include <string_view>

namespace {

int failures = 0;

void Expect(bool condition, std::string_view description) {
    if (condition) {
        std::cout << "[PASS] " << description << '\n';
    } else {
        std::cerr << "[FAIL] " << description << '\n';
        ++failures;
    }
}

} // namespace

int main() {
    using riscv32_test::DecodeNormalExitCode;
    using riscv32_test::WaitStatusMatchesExitCode;

    Expect(DecodeNormalExitCode(10752).value_or(0xFFU) == 42,
           "normal wait status 10752 decodes to exit code 42");
    Expect(WaitStatusMatchesExitCode(10752, 42),
           "expected child exit status is accepted");
    Expect(DecodeNormalExitCode(11008).value_or(0xFFU) == 43,
           "a different normal exit status retains its actual code");
    Expect(!WaitStatusMatchesExitCode(11008, 42),
           "incorrect child exit code is rejected");
    Expect(!DecodeNormalExitCode(42).has_value(),
           "signal termination is not decoded as a normal exit");
    Expect(!DecodeNormalExitCode(0x80U).has_value(),
           "core-dump status is not decoded as a normal exit");
    Expect(!DecodeNormalExitCode(10753).has_value(),
           "wait status with a nonzero low signal field is rejected");
    Expect(WaitStatusMatchesExitCode(0, 0),
           "normal zero exit remains distinguishable from an invalid status");
    return failures == 0 ? 0 : 1;
}
