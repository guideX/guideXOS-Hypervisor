#include "AMD64ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#if GUIDE_XOS_AMD64_PHASE3_NATIVE
extern "C" void amd64_phase3_array_body();
extern "C" void amd64_phase3_nested_body();
extern "C" void amd64_phase3_recursive_body();
extern "C" void amd64_phase3_alias_body();
extern "C" void amd64_phase3_run(uint64_t*, uint8_t*, uint8_t*, void (*)());
#endif

namespace {
using Op = ia64::AMD64DecodedInstruction::Operation;
using Result = ia64::ISAExecutionResult;
constexpr uint64_t CF = 1, PF = 4, ZF = 64, SF = 128, OF = 2048;
void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
auto stateBytes(const ia64::AMD64State& state) {
    std::array<uint8_t, ia64::AMD64State::kSerializedSize> bytes{};
    state.serialize(bytes.data());
    return bytes;
}
void step(ia64::AMD64ISAPlugin& cpu, ia64::IMemory& mem) {
    check(cpu.step(mem) == Result::CONTINUE, cpu.lastDiagnostic());
}
void testConditions() {
    for (unsigned bits = 0; bits < 32; ++bits) {
        const bool c = bits & 1, p = bits & 2, z = bits & 4, s = bits & 8, o = bits & 16;
        const uint64_t flags = (c ? CF : 0) | (p ? PF : 0) | (z ? ZF : 0) |
                               (s ? SF : 0) | (o ? OF : 0) | 0x210;
        const std::array<bool, 16> expected = {
            o, !o, c, !c, z, !z, c || z, !c && !z,
            s, !s, p, !p, s != o, s == o, z || s != o, !z && s == o};
        for (unsigned cc = 0; cc < 16; ++cc) {
            for (bool nearForm : {false, true}) {
                for (int displacement : {-16, 16}) {
                    ia64::Memory mem(512, false);
                    std::vector<uint8_t> code;
                    if (nearForm) code = {0x0f, static_cast<uint8_t>(0x80 + cc)};
                    else code = {static_cast<uint8_t>(0x70 + cc)};
                    const uint32_t raw = static_cast<uint32_t>(displacement);
                    for (unsigned i = 0; i < (nearForm ? 4U : 1U); ++i)
                        code.push_back(static_cast<uint8_t>(raw >> (8 * i)));
                    mem.loadBuffer(128, code);
                    ia64::AMD64ISAPlugin cpu;
                    auto& state = cpu.amd64State();
                    for (unsigned r = 0; r < 16; ++r) state.setRegister(r, 0x123400 + r);
                    state.setRFLAGS(flags);
                    cpu.setPC(128);
                    const auto before = stateBytes(state);
                    step(cpu, mem);
                    const uint64_t sequential = 128 + code.size();
                    check(cpu.getPC() == sequential + (expected[cc] ? displacement : 0) &&
                          state.getRFLAGS() == (flags | 2), "Jcc condition or flags");
                    for (unsigned r = 0; r < 16; ++r)
                        check(state.getRegister(r) == 0x123400 + r, "Jcc modified register");
                    (void)before;
                }
            }
        }
    }
    std::cout << "  Jcc matrix: 2048 condition/flag/encoding/direction cases\n";
    // Flags produced by actual arithmetic and comparison instructions.
    for (const auto& sample : std::vector<std::pair<std::vector<uint8_t>, bool>>{
             {{0x48,0x01,0xd8}, true},  // add rax,rbx: -1 + 1
             {{0x48,0x29,0xd8}, false}, // sub rax,rbx: -1 - 1
             {{0x48,0x31,0xc0}, true},  // xor rax,rax
             {{0x48,0x39,0xd8}, false}}) { // cmp rax,rbx
        ia64::Memory mem(64, false);
        auto code = sample.first;
        code.insert(code.end(), {0x74, 0x04});
        mem.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, ~0ULL);
        cpu.amd64State().setRegister(3, 1);
        step(cpu, mem); step(cpu, mem);
        check(cpu.getPC() == (sample.second ? 9U : 5U), "arithmetic-generated Jcc");
    }
}
void testStackRegistersAndImmediates() {
    for (unsigned reg = 0; reg < 16; ++reg) {
        ia64::Memory mem(1024, false);
        std::vector<uint8_t> code;
        if (reg >= 8) code.push_back(0x41);
        code.push_back(static_cast<uint8_t>(0x50 + (reg & 7)));
        const size_t pushLength = code.size();
        if (reg >= 8) code.push_back(0x41);
        code.push_back(static_cast<uint8_t>(0x58 + (reg & 7)));
        mem.loadBuffer(0, code);
        mem.write<uint64_t>(496, 0xaaaaaaaaaaaaaaaaULL);
        mem.write<uint64_t>(520, 0xbbbbbbbbbbbbbbbbULL);
        ia64::AMD64ISAPlugin cpu;
        auto& state = cpu.amd64State();
        for (unsigned r = 0; r < 16; ++r) state.setRegister(r, 0x1234567800000000ULL + r);
        state.setRegister(4, 512);
        state.setRFLAGS(0x8d5);
        const auto flags = state.getRFLAGS();
        const auto initial = state.getRegister(reg);
        step(cpu, mem);
        check(cpu.getPC() == pushLength && state.getRegister(4) == 504 &&
              mem.read<uint64_t>(504) == initial, "PUSH register value/order");
        step(cpu, mem);
        check(cpu.getPC() == code.size() && state.getRegister(4) == 512 &&
              state.getRegister(reg) == initial && state.getRFLAGS() == flags &&
              mem.read<uint64_t>(496) == 0xaaaaaaaaaaaaaaaaULL &&
              mem.read<uint64_t>(520) == 0xbbbbbbbbbbbbbbbbULL, "POP register/order");
    }
    for (const auto& item : std::vector<std::pair<std::vector<uint8_t>, uint64_t>>{
             {{0x6a,0x80}, 0xffffffffffffff80ULL}, {{0x6a,0x7f}, 127},
             {{0x68,0,0,0,0x80}, 0xffffffff80000000ULL},
             {{0x68,0xff,0xff,0xff,0x7f}, 0x7fffffffULL}}) {
        ia64::Memory mem(1024, true, 256);
        mem.loadBuffer(0, item.first);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 516); // Unaligned, crossing a page.
        cpu.amd64State().setRFLAGS(0x8d5);
        const auto flags = cpu.amd64State().getRFLAGS();
        step(cpu, mem);
        check(cpu.amd64State().getRegister(4) == 508 && mem.read<uint64_t>(508) == item.second &&
              cpu.amd64State().getRFLAGS() == flags, "PUSH immediate sign extension");
    }
    // Group encodings also allow register-direct operands.
    {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0x41,0xff,0xf0, 0x41,0x8f,0xc1});
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 512);
        cpu.amd64State().setRegister(8, 0x123456789abcdef0ULL);
        step(cpu, mem); step(cpu, mem);
        check(cpu.amd64State().getRegister(9) == 0x123456789abcdef0ULL &&
              cpu.amd64State().getRegister(4) == 512, "group register PUSH/POP");
    }
}
void testBranchesAndReturns() {
    for (bool nearForm : {false, true}) {
        const std::vector<int64_t> displacements = nearForm
            ? std::vector<int64_t>{-2147483648LL, -1, 0, 1, 2147483647LL}
            : std::vector<int64_t>{-128, -1, 0, 1, 127};
        for (int64_t displacement : displacements) {
            ia64::Memory mem(512, false);
            std::vector<uint8_t> code = {static_cast<uint8_t>(nearForm ? 0xe9 : 0xeb)};
            for (unsigned i = 0; i < (nearForm ? 4U : 1U); ++i)
                code.push_back(static_cast<uint8_t>(static_cast<uint64_t>(displacement) >> (8*i)));
            mem.loadBuffer(256, code);
            ia64::AMD64ISAPlugin cpu;
            cpu.setPC(256);
            cpu.amd64State().setRFLAGS(0x8d5);
            auto flags = cpu.amd64State().getRFLAGS();
            step(cpu, mem);
            check(cpu.getPC() == 256 + code.size() + static_cast<uint64_t>(displacement) &&
                  cpu.amd64State().getRFLAGS() == flags, "relative JMP boundary");
        }
    }
    for (unsigned reg = 0; reg < 16; ++reg) {
        for (bool call : {false, true}) {
            ia64::Memory mem(1024, false);
            std::vector<uint8_t> code;
            if (reg >= 8) code.push_back(0x41);
            code.push_back(0xff);
            code.push_back(static_cast<uint8_t>(0xc0 | ((call ? 2 : 4) << 3) | (reg & 7)));
            mem.loadBuffer(0, code);
            ia64::AMD64ISAPlugin cpu;
            auto& state = cpu.amd64State();
            state.setRegister(4, 512);
            if (reg != 4) state.setRegister(reg, 700);
            const uint64_t target = reg == 4 ? 512 : 700;
            const auto flags = state.getRFLAGS();
            step(cpu, mem);
            check(cpu.getPC() == target && state.getRegister(4) == (call ? 504U : 512U) &&
                  state.getRFLAGS() == flags, "indirect register target");
            if (call) check(mem.read<uint64_t>(504) == code.size(), "indirect CALL return address");
        }
    }
    for (uint16_t adjustment : {uint16_t(0), uint16_t(1), uint16_t(65535)}) {
        ia64::Memory mem(1024, true, 256);
        mem.loadBuffer(0, std::vector<uint8_t>{0xc2, static_cast<uint8_t>(adjustment),
                                               static_cast<uint8_t>(adjustment >> 8)});
        mem.write<uint64_t>(508, 700);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 508);
        cpu.amd64State().setRFLAGS(0x8d5);
        auto flags = cpu.amd64State().getRFLAGS();
        step(cpu, mem);
        check(cpu.getPC() == 700 && cpu.amd64State().getRegister(4) == 516ULL + adjustment &&
              cpu.amd64State().getRFLAGS() == flags, "RET unsigned adjustment");
    }
    // A valid transfer retires even when the destination cannot be fetched.
    {
        ia64::Memory mem(512, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0xff,0xd0});
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0x2000);
        cpu.amd64State().setRegister(4, 400);
        step(cpu, mem);
        check(cpu.getPC() == 0x2000 && cpu.amd64State().getRegister(4) == 392 &&
              mem.read<uint64_t>(392) == 2, "CALL incorrectly fetched target");
        auto before = stateBytes(cpu.amd64State());
        check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before,
              "failed subsequent fetch changed retired CALL");
    }
}
void testRelativeCallsAndAddressBounds() {
    for (int64_t displacement : {-2147483648LL, -32LL, 0LL, 32LL, 2147483647LL}) {
        ia64::Memory mem(1024, true, 256);
        std::vector<uint8_t> code{0x48, 0xe8}; // REX.W is ignored for near CALL.
        for (unsigned i=0; i<4; ++i)
            code.push_back(static_cast<uint8_t>(static_cast<uint64_t>(displacement) >> (8*i)));
        mem.loadBuffer(256, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.setPC(256);
        cpu.amd64State().setRegister(4, 516);
        cpu.amd64State().setRFLAGS(0x8d5);
        const auto flags = cpu.amd64State().getRFLAGS();
        step(cpu, mem);
        check(cpu.getPC() == 262 + static_cast<uint64_t>(displacement) &&
              cpu.amd64State().getRegister(4) == 508 && mem.read<uint64_t>(508) == 262 &&
              cpu.amd64State().getRFLAGS() == flags, "relative CALL displacement/return");
    }
    // The stack store wraps its starting address, then its eight-byte range overflows.
    for (uint64_t rsp : {0ULL, 1ULL, 4ULL, 7ULL, 0x0000800000000008ULL}) {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0x50});
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, rsp);
        const auto before = stateBytes(cpu.amd64State());
        const auto ram = mem.CreateSnapshot().data;
        check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before &&
              mem.CreateSnapshot().data == ram, "invalid stack range retired");
    }
    for (uint8_t modrm : {uint8_t(0x13), uint8_t(0x23)}) {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0xff, modrm});
        mem.write<uint64_t>(512, 0x0000800000000000ULL);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(3, 512);
        cpu.amd64State().setRegister(4, 768);
        const auto before = stateBytes(cpu.amd64State());
        const auto ram = mem.CreateSnapshot().data;
        check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before &&
              mem.CreateSnapshot().data == ram && cpu.lastDiagnostic().find("noncanonical") != std::string::npos,
              "invalid indirect memory target retired");
    }
}

void testFailuresAndDecode() {
    const std::vector<std::vector<uint8_t>> invalid = {
        {0xe8}, {0xe9,1,2,3}, {0xeb}, {0x70}, {0x0f}, {0x0f,0x80,1,2,3},
        {0x0f,0x05}, {0x68,1,2}, {0x6a}, {0xc2,1}, {0xff}, {0xff,0x14},
        {0xff,0x94,0x24,1}, {0x8f,0x0c,0x24}, {0xff,0xd8}, {0xff,0xe8},
        {0xff,0xf8}, {0x66,0x50}, {0x66,0xc3}, {0x66,0xe8,0,0,0,0},
        {0x67,0xff,0x20}, {0xf0,0xff,0x20}, {0xf3,0xc3}, {0x64,0xff,0x20},
        {0xca,0,0}, {0xcb}, {0x9a}, std::vector<uint8_t>(16, 0x48)};
    for (const auto& code : invalid) {
        ia64::Memory mem(code.size(), false);
        mem.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 0x1234);
        const auto before = stateBytes(cpu.amd64State());
        const auto ram = mem.CreateSnapshot().data;
        check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before &&
              mem.CreateSnapshot().data == ram && !cpu.lastDiagnostic().empty(), "invalid decode retired");
    }
    struct Case { std::vector<uint8_t> code; uint64_t rsp; uint64_t rbx; };
    const std::vector<Case> cases = {
        {{0x50},1028,0},             // PUSH writes across protected boundary.
        {{0x58},1020,0},             // POP reads across protected boundary.
        {{0xff,0x33},512,1020},      // PUSH source read.
        {{0x8f,0x03},512,1020},      // POP destination write.
        {{0xff,0x13},512,1020},      // CALL target read.
        {{0xff,0x23},512,1020},      // JMP target read.
        {{0xe8,0,0,0,0},1028,0},    // CALL stack write.
        {{0xc3},1020,0},             // RET target read.
        {{0xc2,0xff,0xff},1020,0}};
    for (const auto& item : cases) {
        for (unsigned mode = 0; mode < 3; ++mode) {
            ia64::Memory mem(2048, true, 256);
            mem.loadBuffer(0, item.code);
            if (mode == 0) mem.GetMMU().SetPagePermissions(1024, ia64::PermissionFlags::NONE);
            if (mode == 1) mem.GetMMU().UnmapPage(1024);
            if (mode == 2) mem.GetMMU().SetPagePermissions(1024, ia64::PermissionFlags::READ);
            // Read-only pages are valid for read-only cases.
            const bool readOnlySuccess = mode == 2 &&
                (item.rsp == 1020 || item.rbx == 1020) &&
                item.code[0] != 0x8f;
            if (readOnlySuccess) continue;
            ia64::AMD64ISAPlugin cpu;
            cpu.amd64State().setRegister(4, item.rsp);
            cpu.amd64State().setRegister(3, item.rbx);
            cpu.amd64State().setRFLAGS(0x8d5);
            const auto before = stateBytes(cpu.amd64State());
            const auto ram = mem.CreateSnapshot().data;
            check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before &&
                  mem.CreateSnapshot().data == ram, "failed stack access partially committed");
        }
    }
    for (const auto& code : std::vector<std::vector<uint8_t>>{{0xff,0xd0},{0xff,0xe0},{0xc3}}) {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, code);
        mem.write<uint64_t>(512, 0x0000800000000000ULL);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0x0000800000000000ULL);
        cpu.amd64State().setRegister(4, 512);
        auto before = stateBytes(cpu.amd64State());
        auto ram = mem.CreateSnapshot().data;
        check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before &&
              mem.CreateSnapshot().data == ram && cpu.lastDiagnostic().find("noncanonical") != std::string::npos,
              "noncanonical target partially committed");
    }
    {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0x50});
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 0x0000800000000008ULL);
        auto before = stateBytes(cpu.amd64State());
        check(cpu.step(mem) == Result::EXCEPTION && stateBytes(cpu.amd64State()) == before,
              "noncanonical stack address");
    }
}

void testIndependentEncodings() {
#if GUIDE_XOS_AMD64_PHASE3_NATIVE
    const std::string root = GUIDE_XOS_AMD64_PHASE3_CHECKED;
    std::ifstream bin(root + "/amd64_phase3_encodings.bin", std::ios::binary);
    std::ifstream manifest(root + "/amd64_phase3_encodings.tsv");
    check(bin && manifest, "independent encoding fixture missing");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(bin)), {});
    ia64::Memory mem(code.size(), false);
    mem.loadBuffer(0, code);
    ia64::AMD64ISAPlugin cpu;
    size_t offset, length, count = 0, cursor = 0;
    std::string mnemonic;
    while (manifest >> offset >> length >> mnemonic) {
        check(offset == cursor && length > 0 && offset + length <= code.size(), "encoding manifest bounds");
        cpu.setPC(offset);
        const auto decoded = cpu.decode(mem);
        check(decoded.valid && decoded.instructionLength == length &&
              decoded.disassembly.substr(0, decoded.disassembly.find(' ')) == mnemonic,
              "independent encoding mismatch at " + std::to_string(offset) + " " + mnemonic);
        cursor += length;
        ++count;
    }
    check(cursor == code.size() && count == 112, "independent encoding count");
    std::cout << "  Independent objdump encoding boundaries: " << count << '\n';
#else
    throw std::runtime_error("AMD64-3 encoding reference unavailable");
#endif
}

void testIndirectMemory() {
    for (bool call : {false, true}) {
        for (unsigned form = 0; form < 4; ++form) {
            ia64::Memory mem(2048, true, 256);
            std::vector<uint8_t> code;
            const uint8_t group = call ? 0x10 : 0x20;
            uint64_t location = 512;
            if (form == 0) code = {0xff, static_cast<uint8_t>(group | 0x03)}; // [rbx]
            if (form == 1) code = {0xff, static_cast<uint8_t>(0x40 | group | 0x04), 0x24, 0x08}; // [rsp+8]
            if (form == 2) code = {0xff, static_cast<uint8_t>(0x04 | group), 0x8b}; // [rbx+rcx*4]
            if (form == 3) {
                code = {0xff, static_cast<uint8_t>(0x05 | group), 0,0,0,0};
                const uint32_t disp = static_cast<uint32_t>(location - code.size());
                for (unsigned i=0;i<4;++i) code[2+i] = static_cast<uint8_t>(disp >> (8*i));
            }
            mem.loadBuffer(0, code);
            ia64::AMD64ISAPlugin cpu;
            auto& s = cpu.amd64State();
            s.setRegister(4, 504);
            s.setRegister(3, form == 2 ? 500 : 512);
            s.setRegister(1, 3);
            s.setRFLAGS(0x8d5);
            const auto flags = s.getRFLAGS();
            mem.write<uint64_t>(location, 700);
            step(cpu, mem);
            check(cpu.getPC() == 700 && s.getRegister(4) == (call ? 496U : 504U) &&
                  s.getRFLAGS() == flags, "indirect memory form");
            if (call) check(mem.read<uint64_t>(496) == code.size(), "memory CALL return");
        }
    }
    // The target at [rsp-8] overlaps the CALL's return-address write.
    {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0xff,0x54,0x24,0xf8});
        mem.write<uint64_t>(504, 700);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 512);
        step(cpu, mem);
        check(cpu.getPC() == 700 && cpu.amd64State().getRegister(4) == 504 &&
              mem.read<uint64_t>(504) == 4, "CALL target must precede stack write");
    }
    {
        ia64::Memory mem(1024, false);
        mem.loadBuffer(0, std::vector<uint8_t>{0xff,0x34,0x24, 0x8f,0x44,0x24,0x08});
        mem.write<uint64_t>(512, 0x1122334455667788ULL);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 512);
        step(cpu, mem);
        check(mem.read<uint64_t>(504) == 0x1122334455667788ULL, "PUSH [rsp] entry address");
        step(cpu, mem);
        check(cpu.amd64State().getRegister(4) == 512 &&
              mem.read<uint64_t>(520) == 0x1122334455667788ULL, "POP [rsp+8] incremented address");
    }
}

#if GUIDE_XOS_AMD64_PHASE3_NATIVE
using NativeBody = void (*)();
uint64_t word(const uint8_t* bytes) {
    uint64_t value = 0;
    for (unsigned b=0;b<8;++b) value |= uint64_t(bytes[b]) << (8*b);
    return value;
}
void runWorkload(const std::string& name, NativeBody body, uint64_t expected,
                 uint64_t expectedCount, unsigned expectedDepth) {
    constexpr uint64_t codeBase = 0x1000, dataBase = 0x3000, stackBase = 0x6000;
    constexpr uint64_t stackTop = 0x8000, exitAddress = 0xf000;
    std::ifstream bin(std::string(GUIDE_XOS_AMD64_PHASE3_DIR) + "/phase3_" + name + ".bin", std::ios::binary);
    std::ifstream checked(std::string(GUIDE_XOS_AMD64_PHASE3_CHECKED) + "/amd64_phase3_" + name + ".bin", std::ios::binary);
    check(bin && checked, name + " fixture missing");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(bin)), {});
    const std::vector<uint8_t> checkedCode((std::istreambuf_iterator<char>(checked)), {});
    check(code == checkedCode && !code.empty(), name + " fixture differs from checked binary");
    std::array<uint8_t,1024> initial;
    initial.fill(0xa5);
    if (name == "array") {
        for (uint64_t i=1;i<=100;++i)
            for (unsigned b=0;b<8;++b) initial[(i-1)*8+b] = static_cast<uint8_t>(i >> (8*b));
    }
    auto nativeData = initial;
    alignas(16) std::array<uint8_t, 8192 + 32> nativeStack;
    nativeStack.fill(0xa5);
    auto* nativeTop = nativeStack.data() + 8192;
    std::array<uint64_t,17> native{};
    amd64_phase3_run(native.data(), nativeData.data(), nativeTop, body);

    ia64::VirtualMachine vm(65536, 1, "AMD64"), restored(65536, 1, "AMD64");
    check(vm.init() && restored.init(), name + " VM init");
    check(vm.loadProgram(code.data(), code.size(), codeBase), name + " load");
    vm.getMemory().Write(dataBase, initial.data(), initial.size());
    // Native execution has already changed its stack. Start the guest with clean RAM.
    std::vector<uint8_t> emptyStack(8192, 0xa5);
    vm.getMemory().Write(stackBase, emptyStack.data(), emptyStack.size());
    vm.getMemory().write<uint64_t>(stackTop - 8, exitAddress);
    vm.setEntryPoint(codeBase);
    auto* context = vm.getCPUContext(0);
    auto* cpu = dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    check(cpu != nullptr, "production AMD64 plugin");
    auto& state = cpu->amd64State();
    for (unsigned r=0;r<16;++r) state.setRegister(r, r);
    state.setRegister(4, stackTop - 8);
    state.setRegister(7, dataBase);
    state.setRFLAGS(2);

    using Snapshot = decltype(vm.createSnapshot());
    std::vector<std::pair<std::string, Snapshot>> checkpoints;
    std::vector<uint64_t> returns{exitAddress};
    std::vector<std::pair<uint64_t, uint64_t>> transferTrace;
    unsigned maxDepth = 1, conditionalCount = 0, calls = 0, retCount = 0;
    bool previousCall = false;
    ia64::AMD64ISAPlugin decoder;
    for (unsigned budget=0; cpu->getPC() != exitAddress && budget<5000; ++budget) {
        const uint64_t pc = cpu->getPC();
        decoder.setPC(pc);
        const auto decoded = decoder.decode(vm.getMemory());
        check(decoded.valid && decoder.lastDecodedInstruction().has_value(), name + " decode at " + std::to_string(pc));
        const auto op = decoder.lastDecodedInstruction()->operation;
        const auto length = decoded.instructionLength;
        auto checkpoint = [&](const std::string& label) { checkpoints.emplace_back(label, vm.createSnapshot()); };
        if (name == "nested" && op == Op::CALL && calls == 0) checkpoint("before CALL");
        if (name == "nested" && previousCall && returns.size() == 3) checkpoint("after nested CALL");
        if (name == "nested" && op == Op::RET && returns.size() == 3) checkpoint("before nested RET");
        if (name == "array" && op == Op::JCC && conditionalCount == 49) checkpoint("inside loop");
        if (name == "recursive" && returns.size() == 8 && previousCall) checkpoint("recursive depth");
        previousCall = op == Op::CALL;
        if (op == Op::CALL) {
            returns.push_back(pc + length);
            ++calls;
            maxDepth = std::max(maxDepth, static_cast<unsigned>(returns.size()));
        }
        if (op == Op::JCC) ++conditionalCount;
        if (op == Op::RET && returns.size() == 1)
            check(state.getRegister(4) == stackTop - 8, name + " entry-frame RSP restoration");
        check(vm.stepCPU(0), name + " production step: " + cpu->lastDiagnostic());
        if (op == Op::CALL || op == Op::RET) transferTrace.emplace_back(pc, cpu->getPC());
        if (op == Op::RET) {
            check(!returns.empty() && cpu->getPC() == returns.back(), name + " return ordering");
            returns.pop_back();
            ++retCount;
        }
    }
    check(cpu->getPC() == exitAddress && returns.empty(), name + " budget or termination");
    check(context->instructionsExecuted == expectedCount && maxDepth == expectedDepth &&
          retCount == calls + 1, name + " retirement/depth");
    check(checkpoints.size() == (name == "nested" ? 3U : name == "alias" ? 0U : 1U), name + " checkpoint coverage");
    std::array<uint8_t,1024> actual{};
    vm.getMemory().Read(dataBase, actual.data(), actual.size());
    check(actual == nativeData && word(actual.data() + (name == "array" ? 800 : 0)) == expected,
          name + " native output or sentinel mismatch");
    if (name == "array") {
        check(conditionalCount == 100 && state.getRegister(0) == 5050 &&
              state.getRegister(1) == 0 && state.getRegister(6) == dataBase + 800 &&
              std::equal(initial.begin(), initial.begin()+800, actual.begin()), "array loop evidence");
    }
    if (name == "nested") check(calls == 2 && state.getRegister(0) == 42, "nested result");
    if (name == "recursive") check(calls == 11 && state.getRegister(0) == 55, "recursive result");
    if (name == "alias") check(state.getRegister(0) == 1 &&
        word(actual.data()) == 6 && word(actual.data()+8) == 6, "native RSP alias result");
    check(state.getRegister(4) == stackTop, name + " final RSP");
    const uint64_t nativeCode = reinterpret_cast<uint64_t>(body);
    const uint64_t nativeDataBase = reinterpret_cast<uint64_t>(nativeData.data());
    const uint64_t nativeStackTop = reinterpret_cast<uint64_t>(nativeTop);
    auto normalize = [&](uint64_t value) {
        if (value >= codeBase && value < codeBase + code.size()) return nativeCode + value - codeBase;
        if (value >= dataBase && value <= dataBase + initial.size()) return nativeDataBase + value - dataBase;
        if (value >= stackBase && value <= stackTop) return nativeStackTop - (stackTop - value);
        return value;
    };
    for (unsigned r=0;r<16;++r)
        check(normalize(state.getRegister(r)) == native[r], name + " native register " + std::to_string(r));
    std::cout << "  " << name << " native normalized registers:" << std::hex;
    for (unsigned r=0;r<16;++r) std::cout << " r" << r << "=" << state.getRegister(r);
    std::cout << " flags=" << (native[16] & ia64::AMD64State::kRflagsStatusMask) << "\n";
    std::cout << "  " << name << " call/return destinations:";
    for (const auto& [from, to] : transferTrace) std::cout << " " << from << "->" << to;
    std::cout << std::dec << '\n';
    check((state.getRFLAGS() & ia64::AMD64State::kRflagsStatusMask) ==
          (native[16] & ia64::AMD64State::kRflagsStatusMask), name + " native flags");
    // The outer return address differs between the native wrapper and the guest harness.
    std::vector<uint8_t> guestStack(8192);
    vm.getMemory().Read(stackBase, guestStack.data(), guestStack.size());
    for (size_t off=0;off<8192-8;off+=8) {
        const uint64_t guestWord = word(guestStack.data()+off);
        uint64_t nativeWord = word(nativeStack.data()+off);
        if (nativeWord >= nativeCode && nativeWord < nativeCode + code.size())
            nativeWord = codeBase + nativeWord - nativeCode;
        check(guestWord == nativeWord, name + " native stack at " + std::to_string(off));
        if (nativeWord != 0xa5a5a5a5a5a5a5a5ULL)
            std::cout << "  " << name << " stack[" << std::hex << stackBase + off << "]=" << nativeWord << std::dec << '\n';
    }
    const auto final = vm.createSnapshot();
    for (const auto& [label, snap] : checkpoints) {
        check(restored.restoreSnapshot(snap), name + " restore " + label);
        const auto remaining = expectedCount - snap.cpus[0].instructionsExecuted;
        check(restored.run(remaining) == remaining, name + " resume " + label);
        const auto continued = restored.createSnapshot();
        check(final.memory.data == continued.memory.data &&
              final.cpus[0].runtime.pluginState == continued.cpus[0].runtime.pluginState &&
              final.cpus[0].instructionsExecuted == continued.cpus[0].instructionsExecuted &&
              final.cyclesExecuted == continued.cyclesExecuted, name + " continuation " + label);
    }
    std::cout << "  " << name << ": result=" << expected << " retired=" << context->instructionsExecuted
              << " calls=" << calls << " max-depth=" << maxDepth
              << " native registers/flags/stack/data agree; checkpoints=" << checkpoints.size() << '\n';
}
#endif
} // namespace

void runAMD64ControlTests() {
    testConditions();
    testStackRegistersAndImmediates();
    testBranchesAndReturns();
    testRelativeCallsAndAddressBounds();
    testFailuresAndDecode();
    testIndependentEncodings();
    testIndirectMemory();
#if GUIDE_XOS_AMD64_PHASE3_NATIVE
    runWorkload("array", amd64_phase3_array_body, 5050, 509, 1);
    runWorkload("nested", amd64_phase3_nested_body, 42, 29, 3);
    runWorkload("recursive", amd64_phase3_recursive_body, 55, 103, 12);
    runWorkload("alias", amd64_phase3_alias_body, 6, 26, 2);
#else
    throw std::runtime_error("Win64 native AMD64-3 reference unavailable");
#endif
}
