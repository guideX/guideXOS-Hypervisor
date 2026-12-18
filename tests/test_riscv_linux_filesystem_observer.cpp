#include "riscv_linux_filesystem_observer.h"

#include <iostream>

int main() {
    int failures = 0;
    const auto expect = [&](bool value, const char* label) {
        std::cout << (value ? "[PASS] " : "[FAIL] ") << label << '\n';
        if (!value) ++failures;
    };
    std::string record(32, '\0');
    record[16] = 32;
    record.replace(19, 5, "child");
    std::vector<std::string> names;
    expect(riscv33_test::ParseDirectory(record, names) &&
           names.size() == 1 && names[0] == "child", "valid bounded directory record");
    expect(riscv33_test::ParseDirectory("", names) && names.empty(), "directory EOF");
    expect(!riscv33_test::ParseDirectory(record.substr(0, 19), names), "short header");
    expect(!riscv33_test::ParseDirectory(record.substr(0, 31), names), "truncated record");
    auto malformed = record;
    malformed[16] = 0;
    expect(!riscv33_test::ParseDirectory(malformed, names), "zero record length");
    malformed = record;
    malformed[16] = 31;
    expect(!riscv33_test::ParseDirectory(malformed, names), "unaligned record length");
    malformed = record;
    for (size_t i = 19; i < malformed.size(); ++i) malformed[i] = 'x';
    expect(!riscv33_test::ParseDirectory(malformed, names), "missing name terminator");
    expect(!riscv33_test::ValidateFilesystem({}, "motd"), "missing syscall evidence");
    return failures ? 1 : 0;
}
