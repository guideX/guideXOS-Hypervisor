#pragma once
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace riscv35_test {
inline constexpr char Marker[] = "guideXOS RISCV-35: metadata and rename ready\n";
inline constexpr char A[] = "/etc/riscv35-a";
inline constexpr char B[] = "/etc/riscv35-b";
inline constexpr char C[] = "/etc/riscv35-c";
inline constexpr char Missing[] = "/etc/riscv35-missing";
inline constexpr char BadParent[] = "/etc/riscv35-missing/child";

inline uint64_t Le(const std::vector<uint8_t>& b, size_t off, size_t n) {
    uint64_t value = 0;
    for (size_t i = 0; i < n; ++i) value |= uint64_t(b[off+i]) << (8*i);
    return value;
}
inline std::string Hex(const std::vector<uint8_t>& b) {
    std::ostringstream out;
    for (auto v : b) out << std::hex << std::setw(2) << std::setfill('0') << unsigned(v);
    return out.str();
}
struct Identity {
    uint64_t dev = 0, ino = 0;
    bool operator==(const Identity&) const = default;
};
template<class Calls>
bool Validate(const Calls& calls, uint64_t begin, uint64_t end, uint64_t child,
              std::string& evidence) {
    bool valid = begin < end && child > 1;
    bool haveSource = false, haveReplaced = false, initial = false, extended = false;
    bool unlinked = false, statPath = false, statFd = false, marker = false, cleanup = false;
    bool childOld = false, childNew = false, childFdRead = false, replacedRead = false;
    bool childReady = false, parentReady = false, parentGo = false, childGo = false;
    bool missingRename = false, badParent = false, noReplace = false, oldParent = false;
    bool childPid = false, childPpid = false, parentPpid = false;
    unsigned renames = 0, pipes = 0, pathStats = 0, fdStats = 0;
    uint64_t firstRename = 0, secondRename = 0, readyReturn = 0, goReturn = 0;
    Identity source{}, replaced{};
    std::ostringstream out;
    out << "{\n  \"scope\":\"live RAM-backed initramfs\",\n  \"events\":[\n";
    size_t count = 0;
    for (const auto& call : calls) {
        if (call.ecallPc < begin || call.ecallPc >= end) continue;
        if (count++) out << ",\n";
        const int64_t r = static_cast<int64_t>(call.returnValue);
        valid = valid && call.returnedToUser && call.trapDeliveredToSupervisor &&
            (call.callerPid == 1 || call.callerPid == child);
        out << "    {\"pid\":" << call.callerPid << ",\"ppid\":" << call.callerParentPid
            << ",\"number\":" << call.number << ",\"pc\":" << call.ecallPc
            << ",\"entered\":" << call.retiredAtEcall << ",\"returned\":" << call.retiredAtReturn
            << ",\"result\":" << r << ",\"path\":" << std::quoted(call.path)
            << ",\"destination\":" << std::quoted(call.secondPath)
            << ",\"bytesHex\":" << std::quoted(Hex(call.resultBytes))
            << ",\"write\":" << std::quoted(call.userBuffer == Marker ? "success marker" :
                  call.userBuffer == "R" ? "R" : call.userBuffer == "G" ? "G" :
                  call.userBuffer == "01234567" ? "01234567" :
                  call.userBuffer == "XY" ? "XY" : call.userBuffer == "TAIL" ? "TAIL" :
                  call.userBuffer == "OLD!" ? "OLD!" : "")
            << ",\"args\":[";
        for (size_t i = 0; i < call.args.size(); ++i) {
            if (i) out << ',';
            out << call.args[i];
        }
        out << "]}";
        if (call.number == 173 && call.callerPid == 1) parentPpid = r == 0;
        if (call.number == 172 && call.callerPid == child) childPid = r == int64_t(child);
        if (call.number == 173 && call.callerPid == child) childPpid = r == 1;
        if (call.number == 59) {
            ++pipes;
            valid = valid && r == 0 && call.resultBytes.size() == 8;
        }
        if (call.number == 79 || call.number == 80) {
            if (call.number == 79) ++pathStats; else ++fdStats;
            if (r != 0 || call.resultBytes.size() != 128) { valid = false; continue; }
            const auto& bytes = call.resultBytes;
            const Identity id{Le(bytes,0,8), Le(bytes,8,8)};
            const auto mode = Le(bytes,16,4), links = Le(bytes,20,4), size = Le(bytes,48,8);
            valid = valid && id.ino != 0 && mode == 0100600;
            if (size == 8 || size == 12) {
                if (!haveSource) { source = id; haveSource = true; }
                valid = valid && id == source && links == 1;
                initial |= size == 8; extended |= size == 12;
                statPath |= call.number == 79; statFd |= call.number == 80;
                if (call.number == 79)
                    valid = valid && (call.path == A || call.path == B || call.path == C);
            } else if (size == 4) {
                if (!haveReplaced) { replaced = id; haveReplaced = true; }
                valid = valid && id == replaced && (!haveSource || !(id == source));
                valid = valid && (links == 1 || (links == 0 && call.number == 80));
                unlinked |= links == 0;
            } else valid = false;
        }
        if (call.number == 276 && call.args[4] == 0) {
            if (call.path == Missing && call.secondPath == B && r == -2) missingRename = true;
            else if (call.path == A && call.secondPath == BadParent && r == -2) badParent = true;
            else if (call.path == A && call.secondPath == B && r == 0 && renames == 0) {
                firstRename = call.retiredAtReturn; ++renames;
            } else if (call.path == B && call.secondPath == C && r == 0 && renames == 1) {
                secondRename = call.retiredAtReturn; ++renames;
            } else valid = false;
        }
        if (call.number == 276 && call.args[4] == 1) {
            noReplace = call.path == A && call.secondPath == C && call.args[4] == 1 &&
                (r == -17 || r == -38 || r == -95);
            valid = valid && noReplace;
        }
        if (call.number == 56) {
            if (call.callerPid == child && call.path == A && r >= 0) childOld = true;
            if (call.callerPid == child && call.path == C && r >= 0) childNew = true;
            if (call.callerPid == 1 && (call.path == A || call.path == B) && r == -2)
                oldParent = true;
            if (r < 0) valid = valid && r == -2;
        }
        if (call.number == 67) {
            const std::string data(call.resultBytes.begin(), call.resultBytes.end());
            valid = valid && r == int64_t(data.size()) && (data == "01XY4567TAIL" || data == "OLD!");
            childFdRead |= call.callerPid == child && data == "01XY4567TAIL";
            replacedRead |= call.callerPid == 1 && data == "OLD!";
        }
        if (call.number == 64 && call.userBuffer == "R") childReady |= call.callerPid == child && r == 1;
        if (call.number == 63 && call.callerPid == 1 && r == 1 &&
            std::string(call.resultBytes.begin(), call.resultBytes.end()) == "R") {
            parentReady = true; readyReturn = call.retiredAtReturn;
        }
        if (call.number == 64 && call.userBuffer == "G" && call.callerPid == 1 && r == 1) {
            parentGo = true; goReturn = call.retiredAtReturn;
        }
        if (call.number == 63 && call.callerPid == child && r == 1 &&
            std::string(call.resultBytes.begin(), call.resultBytes.end()) == "G") childGo = true;
        if (call.number == 35 && call.path == C && call.callerPid == 1 && r == 0) cleanup = true;
        if (call.number == 64 && call.userBuffer == Marker)
            marker = call.callerPid == 1 && r == sizeof(Marker)-1 &&
                call.outputObserved && call.uartProvenanceValid;
    }
    valid = valid && haveSource && haveReplaced && !(source == replaced) &&
        initial && extended && unlinked && statPath && statFd && pathStats >= 4 && fdStats >= 4 &&
        renames == 2 && missingRename && badParent && noReplace && oldParent && childOld &&
        childNew && childFdRead && replacedRead && childReady && parentReady && parentGo &&
        childGo && childPid && childPpid && parentPpid && pipes == 2 && cleanup && marker &&
        readyReturn < firstRename && firstRename < secondRename && secondRename < goReturn;
    out << "\n  ],\n  \"markerObserved\":" << (marker ? "true" : "false")
        << ",\n  \"valid\":" << (valid ? "true" : "false") << "\n}\n";
    evidence = out.str();
    return valid;
}
} // namespace riscv35_test
