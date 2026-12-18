#pragma once

#include <array>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace riscv33_test {

struct FsEvent {
    uint64_t number = 0, pc = 0, retired = 0;
    size_t command = SIZE_MAX;
    std::array<uint64_t, 6> args{};
    int64_t result = 0;
    std::string path, bytes;
    bool readable = false, sentinelOk = false;
};

// Linux getdents64 records contain a 19-byte header and a bounded NUL name.
inline bool ParseDirectory(const std::string& bytes, std::vector<std::string>& names) {
    names.clear();
    size_t offset = 0;
    while (offset < bytes.size()) {
        if (bytes.size() - offset < 20) return false;
        const auto lo = static_cast<uint8_t>(bytes[offset + 16]);
        const auto hi = static_cast<uint8_t>(bytes[offset + 17]);
        const size_t length = lo | (static_cast<size_t>(hi) << 8U);
        if (length < 20 || length % 8 || length > bytes.size() - offset) return false;
        const size_t end = bytes.find('\0', offset + 19);
        if (end == std::string::npos || end >= offset + length || end == offset + 19)
            return false;
        names.push_back(bytes.substr(offset + 19, end - offset - 19));
        if (names.size() > 32) return false;
        offset += length;
    }
    return true;
}

inline bool ValidateFilesystem(const std::vector<FsEvent>& events, const std::string& motd) {
    if (motd.empty() || motd.size() > 56 || events.size() > 128) return false;
    bool missing = false, directoryRead = false, invalidFd = false;
    bool empty = false, zero = false;
    int64_t startupFd = -1;
    for (const auto& e : events) {
        if (e.command != SIZE_MAX) continue;
        if (e.number == 56) {
            if (e.path == "/etc/missing" && e.result == -2) missing = true;
            if (e.path == "/bin" || e.path == "/etc/empty") startupFd = e.result;
        } else if (e.number == 63 && static_cast<int64_t>(e.args[0]) == startupFd) {
            if (e.result == -21 && e.args[2] == 8) directoryRead = true;
            if (e.result == 0 && e.args[2] == 8) empty = true;
            if (e.result == 0 && e.args[2] == 0) zero = true;
        } else if (e.number == 61 && e.args[0] == UINT64_MAX && e.result == -9) {
            invalidFd = true;
        }
    }
    if (!(missing && directoryRead && invalidFd && empty && zero)) return false;

    for (const size_t command : {size_t{2}, size_t{3}, size_t{6}}) {
        const bool directory = command == 2;
        int64_t fd = -1;
        bool eof = false, closed = false, child = false;
        size_t iterations = 0;
        uint64_t nextAddress = 0;
        std::string data;
        for (const auto& e : events) {
            if (e.command != command) continue;
            if (e.number == 56) {
                if (fd != -1 || e.result < 0 ||
                    e.path != (directory ? "/bin" : "/etc/motd")) return false;
                fd = e.result;
            } else if (e.number == (directory ? 61U : 63U)) {
                if (fd < 0 || e.args[0] != static_cast<uint64_t>(fd) || eof ||
                    ++iterations > 16 || e.result < 0) return false;
                if (!directory && (e.args[2] != 8 || !e.sentinelOk ||
                    (nextAddress && e.args[1] != nextAddress))) return false;
                if (e.result == 0) { eof = true; continue; }
                if (!e.readable || e.bytes.size() != static_cast<size_t>(e.result) ||
                    e.bytes.size() > e.args[2]) return false;
                if (directory) {
                    std::vector<std::string> names;
                    if (!ParseDirectory(e.bytes, names)) return false;
                    for (const auto& name : names) if (name == "child") child = true;
                } else {
                    data += e.bytes;
                    if (data.size() > 64) return false;
                    nextAddress = e.args[1] + static_cast<uint64_t>(e.result);
                }
            } else if (e.number == 57) {
                if (fd < 0 || e.args[0] != static_cast<uint64_t>(fd) ||
                    e.result != 0 || !eof || closed) return false;
                closed = true;
            } else return false;
        }
        if (!closed || !eof || (directory ? !child : data != motd)) return false;
    }
    for (const auto& e : events)
        if (e.command != SIZE_MAX && e.command != 2 && e.command != 3 &&
            e.command != 6) return false;
    return true;
}

inline std::string FilesystemJson(const std::vector<FsEvent>& events, bool valid) {
    std::ostringstream out;
    out << "{\n  \"valid\":" << (valid ? "true" : "false") << ",\n  \"events\":[\n";
    for (size_t i = 0; i < events.size(); ++i) {
        const auto& e = events[i];
        if (i) out << ",\n";
        out << "    {\"number\":" << e.number << ",\"pc\":" << e.pc
            << ",\"retiredAtReturn\":" << e.retired << ",\"command\":";
        if (e.command == SIZE_MAX) out << "null"; else out << e.command;
        out << ",\"path\":" << std::quoted(e.path) << ",\"result\":" << e.result
            << ",\"args\":[";
        for (size_t j = 0; j < e.args.size(); ++j) {
            if (j) out << ',';
            out << e.args[j];
        }
        out << "],\"readable\":" << (e.readable ? "true" : "false")
            << ",\"sentinelOk\":" << (e.sentinelOk ? "true" : "false")
            << ",\"userBytesHex\":\"";
        for (unsigned char byte : e.bytes)
            out << std::hex << std::setw(2) << std::setfill('0') << unsigned(byte);
        out << std::dec << "\"}";
    }
    out << "\n  ]\n}\n";
    return out.str();
}

} // namespace riscv33_test
