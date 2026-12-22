#pragma once
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace riscv34_test {
struct Operation {
    uint64_t number;
    int64_t result;
    uint64_t pid;
    int64_t argument;
    const char* text;
};
inline constexpr int64_t NewFd = -1000;
inline constexpr char Original[] = "0123456789abcdef";
inline constexpr char Edited[] = "0123EDIT89abcdef";
inline constexpr char ChildEdited[] = "01234567CHLDcdef";
inline constexpr char Marker[] = "guideXOS RISCV-34: writable fs ready\n";

// argument is the open flags, seek offset, or requested byte count.
inline std::vector<Operation> Expected(uint64_t child) {
    constexpr auto local = "/etc/riscv34-local";
    constexpr auto shared = "/etc/riscv34-shared";
    constexpr auto missing = "/etc/riscv34-missing";
    return {
        {173,0,1,0,""}, {56,NewFd,1,194,local}, {64,16,1,16,Original}, {62,0,1,0,""},
        {63,16,1,16,Original}, {62,4,1,4,""}, {64,4,1,4,"EDIT"},
        {62,0,1,0,""}, {63,16,1,16,Edited}, {57,0,1,0,""},
        {56,NewFd,1,2,local}, {63,16,1,16,Edited}, {63,0,1,1,""},
        {56,-17,1,194,local}, {56,-2,1,2,missing}, {62,0,1,0,""},
        {63,16,1,16,Edited}, {57,0,1,0,""}, {35,0,1,0,local},
        {56,-2,1,2,local}, {56,NewFd,1,194,shared},
        {64,16,1,16,Original}, {57,0,1,0,""},
        {56,NewFd,child,2,shared}, {63,16,child,16,Original},
        {62,8,child,8,""}, {64,4,child,4,"CHLD"}, {62,0,child,0,""},
        {63,16,child,16,ChildEdited}, {57,0,child,0,""},
        {56,NewFd,1,2,shared}, {63,16,1,16,ChildEdited}, {57,0,1,0,""},
        {35,0,1,0,shared}, {56,-2,1,2,shared},
    };
}

template<class Calls>
bool Validate(const Calls& calls, uint64_t begin, uint64_t end, uint64_t child,
              std::string& evidence) {
    const auto expected = Expected(child);
    size_t index = 0;
    int64_t parentFd = -1, childFd = -1;
    bool marker = false, valid = begin < end && child > 1;
    std::ostringstream out;
    out << "{\n  \"scope\":\"live initramfs\",\n  \"events\":[\n";
    for (const auto& call : calls) {
        if (call.ecallPc < begin || call.ecallPc >= end) continue;
        if (call.number == 64 && call.userBuffer == Marker) {
            marker = call.callerPid == 1 && call.returnedToUser &&
                call.returnValue == sizeof(Marker)-1 && call.outputObserved &&
                call.uartProvenanceValid;
            continue;
        }
        if (index) out << ",\n";
        out << "    {\"pid\":" << call.callerPid << ",\"ppid\":" << call.callerParentPid
            << ",\"number\":" << call.number << ",\"pc\":" << call.ecallPc
            << ",\"retired\":" << call.retiredAtReturn << ",\"result\":"
            << static_cast<int64_t>(call.returnValue) << ",\"path\":";
        // Paths and payloads in this fixture contain ASCII without JSON escapes.
        out << std::quoted(call.path) << ",\"content\":" << std::quoted(call.userBuffer)
            << ",\"args\":[";
        for (size_t i = 0; i < call.args.size(); ++i) {
            if (i) out << ',';
            out << call.args[i];
        }
        out << "]}";
        if (index >= expected.size()) { valid = false; ++index; continue; }
        const auto& e = expected[index++];
        int64_t& fd = e.pid == 1 ? parentFd : childFd;
        const int64_t result = static_cast<int64_t>(call.returnValue);
        valid = valid && call.number == e.number && call.callerPid == e.pid &&
            (e.number == 173 || call.callerParentPid == (e.pid == 1 ? 0U : 1U)) &&
            call.returnedToUser && call.trapDeliveredToSupervisor &&
            (e.result == NewFd ? result >= 0 : result == e.result);
        if (e.number == 173) {
            // PID 1's parent is established by this real getppid return.
        } else if (e.number == 56) {
            valid = valid && call.path == e.text && call.args[0] == uint64_t(-100) &&
                call.args[1] != 0 && call.args[2] == uint64_t(e.argument);
            if (e.result == NewFd) {
                valid = valid && fd == -1;
                fd = result;
            }
        } else if (e.number == 35) {
            valid = valid && call.path == e.text && call.args[0] == uint64_t(-100) &&
                call.args[2] == 0;
        } else {
            valid = valid && fd >= 0 && call.args[0] == uint64_t(fd);
            if (e.number == 62)
                valid = valid && call.args[1] == uint64_t(e.argument) && call.args[2] == 0;
            if (e.number == 63 || e.number == 64)
                valid = valid && call.args[2] == uint64_t(e.argument) &&
                    call.userBuffer == e.text;
            if (e.number == 57) fd = -1;
        }
    }
    valid = valid && index == expected.size() && parentFd == -1 && childFd == -1 && marker;
    out << "\n  ],\n  \"markerObserved\":" << (marker ? "true" : "false")
        << ",\n  \"valid\":" << (valid ? "true" : "false") << "\n}\n";
    evidence = out.str();
    return valid;
}
} // namespace riscv34_test
