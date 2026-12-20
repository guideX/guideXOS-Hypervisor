#pragma once

#include "IA32ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace ia32_memory_qualification {
using namespace ia64;
inline uint64_t cases = 0, decodeCases = 0, checks = 0;
inline void check(bool ok, const char* message) {
    ++checks;
    if (!ok) throw std::runtime_error(message);
}
inline void initialize(IA32ISAPlugin& p) {
    p.getIA32State().configureFlat32Fixture(0x100, 0x3000);
    p.getIA32State().setEFLAGS(0x8D7);
}
inline void put(Memory& m, const std::vector<uint8_t>& bytes) {
    m.loadBuffer(0x100, bytes);
}
inline uint32_t randomWord(uint32_t& seed) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}

// Construct encodings from semantic inputs and calculate the expected address
// using wide mathematical arithmetic, independently of the production decoder.
inline void addressCase(Memory& memory, IA32ISAPlugin& p, const std::array<uint32_t, 8>& regs,
                        int base, int index, unsigned scale, uint32_t displacement,
                        unsigned dispBytes, unsigned mod, unsigned rm, int sib,
                        bool address16 = false, bool word = false) {
    std::vector<uint8_t> code;
    if (word) code.push_back(0x66);
    if (address16) code.push_back(0x67);
    code.push_back(0x8D);
    code.push_back(static_cast<uint8_t>((mod << 6) | rm)); // LEA EAX / AX
    if (sib >= 0) code.push_back(static_cast<uint8_t>(sib));
    for (unsigned i = 0; i < dispBytes; ++i) code.push_back(static_cast<uint8_t>(displacement >> (8*i)));
    int64_t signedDisp = dispBytes ? displacement : 0;
    if (dispBytes == 1 && (displacement & 0x80)) signedDisp -= 256;
    if (dispBytes == 2 && mod != 0 && (displacement & 0x8000)) signedDisp -= 65536;
    uint64_t total = static_cast<uint64_t>(signedDisp);
    if (base >= 0) total += regs[base];
    if (index >= 0) total += uint64_t(regs[index]) * scale;
    uint32_t expected = static_cast<uint32_t>(total) & (address16 ? 0xFFFFU : UINT32_MAX);
    if (word) expected = (regs[0] & 0xFFFF0000U) | (expected & 0xFFFFU);
    initialize(p);
    for (unsigned i = 0; i < 8; ++i) p.getIA32State().writeGPR32(i, regs[i]);
    put(memory, code);
    check(p.getInstructionLength(memory, 0x100) == code.size(), "LEA length");
    check(p.step(memory) == ISAExecutionResult::CONTINUE, "LEA execution");
    check(p.getIA32State().readGPR32(0) == expected, "effective address mismatch");
    check(p.getPC() == 0x100 + code.size(), "LEA EIP");
    check(p.getIA32State().getEFLAGS() == 0x8D7, "LEA flags");
    for (unsigned i = 1; i < 8; ++i) check(p.getIA32State().readGPR32(i) == regs[i], "LEA register preservation");
    ++cases;
}

inline void addresses() {
    Memory memory(0x4000, false);
    IA32ISAPlugin p;
    const std::array<uint32_t, 8> values = {0, 1, UINT32_MAX, 0x80000000U, 0x7FFFFFFFU, 0xFFFF, 0x12345678, 0xABCDEF01};
    for (unsigned rotation = 0; rotation < 8; ++rotation) {
        std::array<uint32_t, 8> regs{};
        for (unsigned i = 0; i < 8; ++i) regs[i] = values[(i + rotation) % 8];
        for (unsigned mod = 0; mod < 3; ++mod) for (unsigned rm = 0; rm < 8; ++rm) {
            for (unsigned sib = 0; sib < (rm == 4 ? 256U : 1U); ++sib) {
                int base = rm, index = -1, sibByte = -1;
                unsigned scale = 1, disp = mod == 1 ? 1 : mod == 2 ? 4 : 0;
                if (rm == 4) {
                    sibByte = static_cast<int>(sib);
                    base = sib & 7; index = (sib >> 3) & 7; scale = 1U << (sib >> 6);
                    if (index == 4) index = -1;
                }
                if (mod == 0 && base == 5) { base = -1; disp = 4; }
                if (rm == 4 && mod == 0 && (sib & 7) == 5) { base = -1; disp = 4; }
                const std::array<uint32_t, 5> ds = disp == 1
                    ? std::array<uint32_t, 5>{0, 1, 0x7F, 0x80, 0xFF}
                    : std::array<uint32_t, 5>{0, 1, 0x7FFFFFFF, 0x80000000U, UINT32_MAX};
                for (uint32_t d : ds)
                    addressCase(memory, p, regs, base, index, scale, d, disp, mod, rm, sibByte, false, rotation & 1);
            }
        }
        constexpr int bases[] = {3,3,5,5,6,7,5,3}, indexes[] = {6,7,6,7,-1,-1,-1,-1};
        for (unsigned mod = 0; mod < 3; ++mod) for (unsigned rm = 0; rm < 8; ++rm) {
            const bool absolute = mod == 0 && rm == 6;
            unsigned disp = absolute ? 2 : mod == 1 ? 1 : mod == 2 ? 2 : 0;
            for (uint32_t d : {0U, 1U, 0x7FU, 0x80U, 0xFFU, 0x7FFFU, 0x8000U, 0xFFFFU}) {
                if (disp == 1) d &= 255;
                if (disp == 0) d = 0;
                addressCase(memory, p, regs, absolute ? -1 : bases[rm], absolute ? -1 : indexes[rm],
                            1, d, disp, mod, rm, -1, true, rotation & 1);
            }
        }
    }
    uint32_t seed = 0x86A3C0DE;
    for (unsigned n = 0; n < 20000; ++n) {
        std::array<uint32_t, 8> regs{};
        for (auto& r : regs) r = randomWord(seed);
        unsigned sib = randomWord(seed) & 255, mod = 1 + (randomWord(seed) & 1);
        unsigned disp = mod == 1 ? 1 : 4;
        uint32_t d = randomWord(seed);
        if (disp == 1) d &= 255;
        int base = sib & 7, index = (sib >> 3) & 7;
        if (index == 4) index = -1;
        addressCase(memory, p, regs, base, index, 1U << (sib >> 6), d, disp, mod, 4, sib);
    }
}

inline void decoding() {
    Memory memory(0x400, false);
    IA32ISAPlugin p;
    for (unsigned mod = 0; mod < 4; ++mod) for (unsigned reg = 0; reg < 8; ++reg)
        for (unsigned rm = 0; rm < 8; ++rm) for (unsigned sib = 0; sib < (mod != 3 && rm == 4 ? 256U : 1U); ++sib) {
            std::vector<uint8_t> code{0x8B, static_cast<uint8_t>((mod << 6) | (reg << 3) | rm)};
            if (mod != 3 && rm == 4) code.push_back(static_cast<uint8_t>(sib));
            const unsigned disp = mod == 1 ? 1 : mod == 2 ? 4 :
                mod == 0 && (rm == 5 || (rm == 4 && (sib & 7) == 5)) ? 4 : 0;
            for (unsigned i = 0; i < disp; ++i) code.push_back(0x80);
            initialize(p);
            put(memory, code);
            const auto before = p.serialize_state();
            const auto decoded = p.decode(memory);
            check(decoded.valid && p.getLastDecodeDiagnostic().status == IA32DecodeStatus::OK &&
                  decoded.instructionLength == code.size(), "ModR/M length");
            check(p.serialize_state() == before, "decode changed state");
            ++decodeCases;
        }
    // Place each proper prefix of a multi-field instruction at the RAM boundary.
    const std::vector<uint8_t> full{0x66,0xC7,0x84,0x8D,0x80,0,0,0,0x34,0x12};
    for (size_t n = 1; n < full.size(); ++n) {
        const uint32_t ip = static_cast<uint32_t>(0x400 - n);
        initialize(p); p.getIA32State().setEIP(ip);
        memory.loadBuffer(ip, full.data(), n);
        const auto before = p.serialize_state();
        check(p.step(memory) == ISAExecutionResult::EXCEPTION &&
              p.getLastDecodeDiagnostic().status == IA32DecodeStatus::TRUNCATED_INSTRUCTION, "truncated field");
        check(p.serialize_state() == before, "truncated decode changed state");
    }
    for (uint8_t opcode : {uint8_t{0xC6}, uint8_t{0xC7}}) for (unsigned ext = 1; ext < 8; ++ext) {
        initialize(p); put(memory, {opcode, static_cast<uint8_t>(0xC0 | (ext << 3)), 0,0,0,0});
        const auto decoded = p.decode(memory);
        check(ext == 7 ? decoded.valid && p.getLastDecodeDiagnostic().status == IA32DecodeStatus::VALID_UNIMPLEMENTED
                       : !decoded.valid && p.getLastDecodeDiagnostic().status == IA32DecodeStatus::INVALID_ENCODING,
              "invalid or unimplemented MOV extension");
    }
    initialize(p);
    std::vector<uint8_t> boundary(14, 0x66); boundary.push_back(0x90);
    put(memory, boundary);
    check(!p.decode(memory).valid && p.getLastDecodeDiagnostic().length == 15, "15-byte prefix policy");
    boundary.insert(boundary.begin(), 0x66); put(memory, boundary);
    check(!p.decode(memory).valid && p.getLastDecodeDiagnostic().status == IA32DecodeStatus::INSTRUCTION_TOO_LONG,
          "overlength decode");
}

struct TestDevice final : IMemoryMappedDevice {
    mutable unsigned reads = 0;
    unsigned writes = 0;
    uint64_t GetBaseAddress() const override { return 0x2800; }
    size_t GetSize() const override { return 16; }
    bool Read(uint64_t, uint8_t*, size_t) const override { ++reads; return true; }
    bool Write(uint64_t, const uint8_t*, size_t) override { ++writes; return true; }
};

inline void memoryAccess() {
    Memory memory(0x4000, true);
    IA32ISAPlugin p;
    const auto setup = [&](const std::vector<uint8_t>& code, uint32_t address) {
        initialize(p);
        p.getIA32State().writeGPR32(3, address);
        put(memory, code);
    };
    const auto run = [&]() { return p.step(memory); };
    const auto fail = [&]() {
        const auto before = p.serialize_state();
        const auto ram = memory.CreateSnapshot().data;
        check(run() == ISAExecutionResult::EXCEPTION, "expected data failure");
        check(p.getLastDecodeDiagnostic().status == IA32DecodeStatus::DATA_FAULT, "data diagnostic");
        check(p.serialize_state() == before, "failure changed architectural state");
        check(memory.CreateSnapshot().data == ram, "failure changed RAM");
    };
    setup({0xC7,0x03,0x78,0x56,0x34,0x12}, 0x1FFF);
    check(run() == ISAExecutionResult::CONTINUE, "cross-page store");
    auto image = memory.CreateSnapshot().data;
    check(image[0x1FFE] == 0 && image[0x1FFF] == 0x78 && image[0x2000] == 0x56 &&
          image[0x2001] == 0x34 && image[0x2002] == 0x12 && image[0x2003] == 0, "little endian and neighbors");
    setup({0x66,0x8B,0x03}, 0x1FFF);
    check(run() == ISAExecutionResult::CONTINUE && p.getIA32State().readGPR16(0) == 0x5678, "cross-page word load");
    setup({0x66,0xC7,0x03,0xAB,0xCD}, 0x2011);
    check(run() == ISAExecutionResult::CONTINUE, "unaligned word store");
    image = memory.CreateSnapshot().data;
    check(image[0x2010] == 0 && image[0x2011] == 0xAB && image[0x2012] == 0xCD && image[0x2013] == 0, "word neighbors");
    memory.GetMMU().SetPagePermissions(0x2000, PermissionFlags::READ);
    setup({0xC7,0x03,1,2,3,4}, 0x1FFF); fail();
    setup({0x83,0x03,1}, 0x1FFF); fail(); // read succeeds, write denied
    setup({0x83,0x13,0}, 0x2000); fail(); // ADC with incoming CF
    setup({0x83,0x1B,0}, 0x2000); fail(); // SBB
    setup({0x83,0x3B,1}, 0x1FFF);
    check(run() == ISAExecutionResult::CONTINUE, "CMP read-only");
    setup({0xF7,0x03,1,0,0,0}, 0x1FFF);
    check(run() == ISAExecutionResult::CONTINUE, "TEST read-only");
    memory.GetMMU().UnmapPage(0x2000);
    setup({0x8B,0x03}, 0x1FFF); fail();
    setup({0x89,0x03}, 0x1FFF); fail();
    setup({0x8D,0x03}, 0xDEADBEEF);
    check(run() == ISAExecutionResult::CONTINUE && p.getIA32State().readGPR32(0) == 0xDEADBEEF, "unmapped LEA");
    memory.GetMMU().MapPage(0x2000, 0x3000, PermissionFlags::READ_WRITE);
    setup({0xC7,0x03,0x11,0x22,0x33,0x44}, 0x1FFF);
    check(run() == ISAExecutionResult::CONTINUE, "noncontiguous mapping store");
    image = memory.CreateSnapshot().data;
    check(image[0x1FFF] == 0x11 && image[0x3000] == 0x22 && image[0x3001] == 0x33 && image[0x3002] == 0x44, "translated spans");
    setup({0x8B,0x03}, 0x4000); fail();
    setup({0x89,0x03}, 0xFFFFFFFE); fail();
    TestDevice device;
    memory.RegisterDevice(&device);
    setup({0x8B,0x03}, 0x27FF); fail();
    setup({0x89,0x03}, 0x2800); fail();
    check(device.reads == 0 && device.writes == 0, "device accessed through RAM path");
    memory.UnregisterDevice(&device);
    setup({0x8B,0x45,0}, 0);
    p.getIA32State().writeGPR32(5, 0x3000);
    p.getIA32State().segment(IA32Segment::SS).valid = false;
    fail(); // EBP selects SS
    setup({0x8B,0x03}, 0x3000);
    p.getIA32State().segment(IA32Segment::SS).valid = false;
    check(run() == ISAExecutionResult::CONTINUE, "EBX selects DS");
    setup({0x8D,0x45,0}, 0);
    p.getIA32State().segment(IA32Segment::SS).valid = false;
    check(run() == ISAExecutionResult::CONTINUE, "LEA does not access segment");
    // A denied hook on the second span must not commit the first span.
    memory.GetMMU().RegisterWriteHook([](HookContext& ctx, uint8_t*) {
        if (ctx.address >= 0x2000) *ctx.allowAccess = false;
    });
    setup({0xC7,0x03,9,8,7,6}, 0x1FFF); fail();
    memory.GetMMU().ClearHooks();
    memory.GetMMU().SetPagePermissions(0x1000, PermissionFlags::NONE);
    initialize(p);
    p.getIA32State().setEIP(0x1000);
    check(p.step(memory) == ISAExecutionResult::EXCEPTION &&
          p.getLastDecodeDiagnostic().status == IA32DecodeStatus::FETCH_FAULT, "fetch failure classification");
    memory.loadBuffer(0x1000, std::vector<uint8_t>{0x90});
    memory.GetMMU().SetPagePermissions(0x1000, PermissionFlags::READ);
    initialize(p); p.getIA32State().setEIP(0x1000);
    check(p.step(memory) == ISAExecutionResult::EXCEPTION &&
          p.getLastDecodeDiagnostic().status == IA32DecodeStatus::FETCH_FAULT, "non-executable page");
    memory.GetMMU().SetPagePermissions(0x1000, PermissionFlags::EXECUTE);
    check(p.step(memory) == ISAExecutionResult::CONTINUE && p.getPC() == 0x1001, "execute-only fetch");
}

struct Reference {
    uint32_t ip, next, flags, mask;
    std::array<uint32_t, 8> regs;
    std::vector<uint8_t> data;
};
inline std::vector<uint8_t> binary(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    check(f.good(), "fixture open");
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
inline std::vector<Reference> trace(const std::string& path) {
    std::ifstream f(path);
    check(f.good(), "trace open");
    std::string line;
    std::getline(f, line);
    std::vector<Reference> result;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::istringstream row(line);
        unsigned index;
        std::string ip, next, flags, mask, value, data;
        check(bool(row >> index >> ip >> next >> flags >> mask), "trace header");
        check(index == result.size(), "trace index");
        const auto number = [](const std::string& s) { return static_cast<uint32_t>(std::stoul(s, nullptr, 0)); };
        Reference r{number(ip), number(next), number(flags), number(mask), {}, {}};
        for (auto& reg : r.regs) { check(bool(row >> value), "trace register"); reg = number(value); }
        check(bool(row >> data) && data.size() == 1024, "trace RAM");
        for (size_t i = 0; i < data.size(); i += 2)
            r.data.push_back(static_cast<uint8_t>(std::stoul(data.substr(i, 2), nullptr, 16)));
        result.push_back(std::move(r));
    }
    return result;
}
inline IA32ISAPlugin& plugin(VirtualMachine& vm) {
    auto* p = dynamic_cast<IA32ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
    check(p != nullptr, "registered IA-32 plugin");
    return *p;
}
inline Memory& ram(VirtualMachine& vm) {
    auto* m = dynamic_cast<Memory*>(&vm.getMemory());
    check(m != nullptr, "production memory");
    return *m;
}
inline void prepare(VirtualMachine& vm, const std::vector<uint8_t>& code) {
    check(vm.init(), "VM init");
    check(vm.loadProgram(code.data(), code.size(), 0x1000), "VM load");
    auto& state = plugin(vm).getIA32State();
    state.configureFlat32Fixture(0x1000, 0x3040);
    state.setEFLAGS(0x202);
    vm.setEntryPoint(0x1000);
    std::vector<uint8_t> pattern(256);
    for (unsigned i = 0; i < 256; ++i) pattern[i] = static_cast<uint8_t>(i * 37 + 11);
    ram(vm).loadBuffer(0x2000, pattern);
    ram(vm).loadBuffer(0x3000, pattern);
}
inline void compare(VirtualMachine& vm, const Reference& r, const std::vector<uint8_t>& initial) {
    const auto& s = plugin(vm).getIA32State();
    check(s.getEIP() == r.next, "Unicorn EIP");
    check(((s.getEFLAGS() ^ r.flags) & r.mask) == 0, "Unicorn flags");
    check(s.generalRegisters() == r.regs, "Unicorn GPRs");
    auto expected = initial;
    std::copy_n(r.data.begin(), 256, expected.begin() + 0x2000);
    std::copy_n(r.data.begin() + 256, 256, expected.begin() + 0x3000);
    check(ram(vm).CreateSnapshot().data == expected, "Unicorn RAM or adjacent bytes");
}
inline void fixtures(const std::string& directory) {
    unsigned retired = 0, continuations = 0;
    for (unsigned n = 1; n <= 10; ++n) {
        const std::string stem = directory + "/x86_phase3_" + std::to_string(n);
        auto code = binary(stem + ".bin");
        auto reference = trace(stem + ".tsv");
        check(!reference.empty(), "empty trace");
        VirtualMachine first(0x5000, 1, "IA-32"), second(0x5000, 1, "IA-32"), restored(0x5000, 1, "IA-32");
        prepare(first, code); prepare(second, code); prepare(restored, code);
        const auto initial = ram(first).CreateSnapshot().data;
        struct Checkpoint { VMStateSnapshot vm; std::vector<uint8_t> isa; };
        std::vector<Checkpoint> checkpoints;
        for (const auto& r : reference) {
            check(first.getIP(0) == r.ip && second.getIP(0) == r.ip, "VM boundary");
            checkpoints.push_back({first.captureVMSnapshot(), plugin(first).serialize_state()});
            check(first.step() && second.step(), "VM step");
            compare(first, r, initial); compare(second, r, initial);
            check(plugin(first).serialize_state() == plugin(second).serialize_state(), "independent VM state");
            ++retired;
        }
        checkpoints.push_back({first.captureVMSnapshot(), plugin(first).serialize_state()});
        const auto finalState = plugin(first).serialize_state();
        const auto finalRAM = ram(first).CreateSnapshot().data;
        for (size_t i = 0; i < checkpoints.size(); ++i) {
            check(restored.restoreVMSnapshot(checkpoints[i].vm), "VM snapshot restore");
            check(plugin(restored).deserialize_state(checkpoints[i].isa), "IA-32 sidecar restore");
            check(ram(restored).CreateSnapshot().data == checkpoints[i].vm.memoryState.data, "snapshot RAM");
            for (size_t j = i; j < reference.size(); ++j) {
                check(restored.step(), "checkpoint continuation");
                compare(restored, reference[j], initial);
            }
            check(plugin(restored).serialize_state() == finalState, "checkpoint final state");
            check(ram(restored).CreateSnapshot().data == finalRAM, "checkpoint final RAM");
            ++continuations;
        }
    }
    std::cout << "IA-32 memory fixtures=10 reference_steps=" << retired
              << " checkpoint_continuations=" << continuations << "\n";
}
inline void qualify(const std::string& directory) {
    decoding();
    addresses();
    memoryAccess();
    fixtures(directory);
    std::cout << "IA-32 memory address_cases=" << cases << " decode_cases=" << decodeCases << " checks=" << checks
              << " seed=0x86A3C0DE random_cases=20000\n";
}
} // namespace ia32_memory_qualification
