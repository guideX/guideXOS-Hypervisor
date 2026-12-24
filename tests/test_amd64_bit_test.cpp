#include "AMD64ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifndef GUIDE_XOS_AMD64_PHASE8_NATIVE
#define GUIDE_XOS_AMD64_PHASE8_NATIVE 0
#endif

#if GUIDE_XOS_AMD64_PHASE8_NATIVE
extern "C" void amd64_phase8_native(uint64_t* record);
extern "C" void amd64_phase8_register_alias(uint64_t* record);
extern "C" void amd64_phase8_address_alias(uint64_t* record);
extern "C" void amd64_phase8_extended_alias(uint64_t* record);
extern "C" void amd64_phase3_run(uint64_t*, uint8_t*, uint8_t*, void (*)());
extern "C" void amd64_phase8_membership();
extern "C" void amd64_phase8_allocate();
extern "C" void amd64_phase8_release();
extern "C" void amd64_phase8_toggle();
extern "C" void amd64_phase8_multiword();
extern "C" void amd64_phase8_registers();
extern "C" void amd64_phase8_search_loop();
#ifdef _WIN32
extern "C" void amd64_phase8_probe(void* page, unsigned operation);
extern "C" char amd64_phase8_probe_bt[], amd64_phase8_probe_bts[];
extern "C" char amd64_phase8_probe_btr[], amd64_phase8_probe_btc[];
extern "C" char amd64_phase8_probe_resume[];
#endif
#endif

#ifndef GUIDE_XOS_AMD64_PHASE8_ENCODING_DIR
#define GUIDE_XOS_AMD64_PHASE8_ENCODING_DIR ""
#endif

namespace {
using Op = ia64::AMD64DecodedInstruction::Operation;
using Result = ia64::ISAExecutionResult;
constexpr uint64_t kCF = 1ULL;
constexpr uint64_t kZF = 1ULL << 6;
constexpr uint64_t kUndefined = (1ULL << 2) | (1ULL << 4) | (1ULL << 7) | (1ULL << 11);
constexpr uint64_t kStatus = kCF | kZF | kUndefined;

void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

uint64_t mask(unsigned width) {
    return width == 64 ? ~0ULL : (1ULL << width) - 1ULL;
}

unsigned opGroup(Op op) {
    switch (op) {
        case Op::BT: return 4;
        case Op::BTS: return 5;
        case Op::BTR: return 6;
        case Op::BTC: return 7;
        default: throw std::logic_error("invalid bit operation");
    }
}

Op opFromIndex(unsigned op) {
    static constexpr Op ops[] = {Op::BT, Op::BTS, Op::BTR, Op::BTC};
    return ops[op];
}

uint64_t changed(unsigned op, unsigned width, uint64_t value, unsigned bit) {
    const uint64_t selected = 1ULL << bit;
    if (op == 1) value |= selected;
    else if (op == 2) value &= ~selected;
    else if (op == 3) value ^= selected;
    return value & mask(width);
}

std::vector<uint8_t> regOffsetCode(unsigned op, unsigned width,
                                   unsigned destination, unsigned offset) {
    std::vector<uint8_t> code;
    if (width == 16) code.push_back(0x66);
    const uint8_t rex = static_cast<uint8_t>(0x40U | (width == 64 ? 8U : 0U) |
                                             (offset >= 8 ? 4U : 0U) |
                                             (destination >= 8 ? 1U : 0U));
    if (rex != 0x40) code.push_back(rex);
    static constexpr uint8_t opcodes[] = {0xA3, 0xAB, 0xB3, 0xBB};
    code.push_back(0x0F);
    code.push_back(opcodes[op]);
    code.push_back(static_cast<uint8_t>(0xC0U | ((offset & 7U) << 3U) | (destination & 7U)));
    return code;
}

std::vector<uint8_t> memRegOffsetCode(unsigned op, unsigned width,
                                      unsigned base, unsigned offset) {
    std::vector<uint8_t> code;
    if (width == 16) code.push_back(0x66);
    const uint8_t rex = static_cast<uint8_t>(0x40U | (width == 64 ? 8U : 0U) |
                                             (offset >= 8 ? 4U : 0U) |
                                             (base >= 8 ? 1U : 0U));
    if (rex != 0x40) code.push_back(rex);
    static constexpr uint8_t opcodes[] = {0xA3, 0xAB, 0xB3, 0xBB};
    code.push_back(0x0F);
    code.push_back(opcodes[op]);
    code.push_back(static_cast<uint8_t>(((offset & 7U) << 3U) | (base & 7U)));
    return code;
}

std::vector<uint8_t> immediateCode(unsigned op, unsigned width, unsigned destination,
                                   uint8_t immediate, bool memory) {
    std::vector<uint8_t> code;
    if (width == 16) code.push_back(0x66);
    const uint8_t rex = static_cast<uint8_t>(0x40U | (width == 64 ? 8U : 0U) |
                                             (memory ? 0U : destination >= 8 ? 1U : 0U));
    if (rex != 0x40) code.push_back(rex);
    code.insert(code.end(), {0x0F, 0xBA,
        static_cast<uint8_t>((memory ? 0U : 0xC0U) | (opGroup(opFromIndex(op)) << 3U) | (destination & 7U)),
        immediate});
    return code;
}

void execute(ia64::AMD64ISAPlugin& cpu, ia64::Memory& memory,
             const std::vector<uint8_t>& code) {
    memory.loadBuffer(0, code);
    cpu.amd64State().setRIP(0);
    require(cpu.step(memory) == Result::CONTINUE,
            "bit operation did not execute: " + cpu.lastDiagnostic());
    require(cpu.getPC() == code.size(), "bit instruction length or RIP advancement is wrong");
}

void checkRegister(unsigned op, unsigned width, unsigned dest, unsigned offsetReg,
                   uint64_t initial, uint64_t bitOffset, bool initialZF) {
    ia64::Memory memory(4096, false);
    ia64::AMD64ISAPlugin cpu;
    auto& state = cpu.amd64State();
    const unsigned bit = static_cast<unsigned>(bitOffset & (width - 1U));
    const bool selected = ((initial >> bit) & 1ULL) != 0;
    const uint64_t originalFlags = (0x8D7ULL & ~kZF) | (initialZF ? kZF : 0ULL);
    state.setRegister(dest, initial);
    state.setRegister(offsetReg, bitOffset);
    state.setRFLAGS(originalFlags);
    const auto code = regOffsetCode(op, width, dest, offsetReg);
    execute(cpu, memory, code);
    const uint64_t expected = op == 0 ? initial : width == 16
        ? ((initial & ~0xFFFFULL) | changed(op, width, initial, bit))
        : changed(op, width, initial, bit);
    if (state.getRegister(dest) != expected) {
        throw std::runtime_error("register result mismatch op=" + std::to_string(op) +
                                 " width=" + std::to_string(width) + " bit=" + std::to_string(bit) +
                                 " initial=" + std::to_string(initial) + " offset=" + std::to_string(bitOffset) +
                                 " expected=" + std::to_string(expected) + " actual=" +
                                 std::to_string(state.getRegister(dest)));
    }
    const uint64_t expectedFlags = (originalFlags & ~kCF) | (selected ? kCF : 0ULL);
    if (state.getRFLAGS() != expectedFlags) {
        throw std::runtime_error("BT flags mismatch op=" + std::to_string(op) +
            " width=" + std::to_string(width) + " bit=" + std::to_string(bit) +
            " initial=" + std::to_string(initial) + " offset=" + std::to_string(bitOffset) +
            " expected=" + std::to_string(expectedFlags) + " actual=" +
            std::to_string(state.getRFLAGS()));
    }
}

int64_t floorQuotient(int64_t value, int64_t divisor) {
    int64_t quotient = value / divisor;
    if (value < 0 && value % divisor != 0) --quotient;
    return quotient;
}

uint64_t loadWidth(const ia64::Memory& memory, uint64_t address, unsigned width) {
    uint8_t bytes[8]{};
    memory.Read(address, bytes, width / 8U);
    uint64_t value = 0;
    for (unsigned i = 0; i < width / 8U; ++i) value |= uint64_t(bytes[i]) << (8U * i);
    return value;
}

void storeWidth(ia64::Memory& memory, uint64_t address, unsigned width, uint64_t value) {
    uint8_t bytes[8]{};
    for (unsigned i = 0; i < width / 8U; ++i) bytes[i] = static_cast<uint8_t>(value >> (8U * i));
    memory.Write(address, bytes, width / 8U);
}

void registerSemantics() {
    ia64::Memory memory(4096, false);
    ia64::AMD64ISAPlugin cpu;
    for (unsigned op = 0; op < 4; ++op) {
        for (unsigned width : {16U, 32U, 64U}) {
            for (unsigned bit = 0; bit < width; ++bit) {
                const uint64_t pattern = width == 64 ? 0xA5A55A5A0F0FF0F0ULL : 0xA5A55A5AULL;
                for (bool setBit : {false, true}) {
                    uint64_t initial = pattern & mask(width);
                    if (setBit) initial |= 1ULL << bit;
                    else initial &= ~(1ULL << bit);
                    for (bool zf : {false, true})
                        checkRegister(op, width, 13, 9, initial, bit, zf);
                }
            }
            for (uint64_t offset : {0ULL, 1ULL, static_cast<uint64_t>(width - 1U),
                                    static_cast<uint64_t>(width), static_cast<uint64_t>(width + 1U),
                                    static_cast<uint64_t>(3U * width + 7U), mask(width)}) {
                checkRegister(op, width, 8, 15, 0xF0E1D2C3B4A59687ULL, offset, true);
            }
        }
    }

    // Execute every ModR/M.reg and ModR/M.r/m selection, including REX.R and
    // REX.B independently and together.
    for (unsigned op = 0; op < 4; ++op) for (unsigned width : {16U, 32U, 64U})
        for (unsigned destination = 0; destination < 16; ++destination)
            for (unsigned offsetReg = 0; offsetReg < 16; ++offsetReg) {
                ia64::Memory m(128, false);
                ia64::AMD64ISAPlugin c;
                auto& s = c.amd64State();
                const uint64_t original = (0x9E3779B97F4A7C15ULL ^
                    (static_cast<uint64_t>(destination) << 40U) ^ offsetReg) & mask(width);
                const uint64_t offset = destination == offsetReg ? original :
                    (destination * 17U + offsetReg * 29U) & mask(width);
                const unsigned bit = static_cast<unsigned>(offset & (width - 1U));
                for (unsigned r = 0; r < 16; ++r) s.setRegister(r, 0x1000000000000000ULL + r);
                s.setRegister(destination, original);
                if (offsetReg != destination) s.setRegister(offsetReg, offset);
                s.setRFLAGS(0x242);
                const auto code = regOffsetCode(op, width, destination, offsetReg);
                execute(c, m, code);
                const uint64_t expected = op == 0 ? original : width == 16
                    ? ((original & ~0xFFFFULL) | changed(op, width, original, bit))
                    : changed(op, width, original, bit);
                require(s.getRegister(destination) == expected,
                        "ModR/M register selection failed for an extended register");
                if (offsetReg != destination)
                    require(s.getRegister(offsetReg) == offset,
                            "bit offset register changed during destination write");
                const uint64_t expectedFlags = (0x242ULL & ~kCF) |
                    (((original >> bit) & 1ULL) ? kCF : 0ULL);
                require(s.getRFLAGS() == expectedFlags,
                        "extended register selection produced incorrect CF or ZF");
            }

    // Register aliases must use the pre-instruction bit offset.
    for (unsigned op = 0; op < 4; ++op) {
        ia64::Memory m(128, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        const uint64_t original = 0x1108ULL;
        s.setRegister(1, original);
        s.setRFLAGS(0x242);
        execute(c, m, regOffsetCode(op, 64, 1, 1));
        const uint64_t expected = op == 0 ? original : changed(op, 64, original, original & 63U);
        require(s.getRegister(1) == expected && (s.getRFLAGS() & kCF) != 0,
                "aliased register bit offset was not captured before the write");
    }

    // A modifying 32-bit instruction zero-extends even when the selected bit
    // already has its requested value. BT itself does not write the base.
    for (unsigned op = 0; op < 4; ++op) {
        ia64::Memory m(128, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        s.setRegister(0, op == 2 ? 0xFFFFFFFF80000000ULL : 0xFFFFFFFF80000001ULL);
        s.setRegister(1, 0);
        const uint64_t original = s.getRegister(0);
        execute(c, m, regOffsetCode(op, 32, 0, 1));
        const uint64_t expected = op == 0 ? original : changed(op, 32, original, 0);
        if (s.getRegister(0) != expected)
            throw std::runtime_error("32-bit write mismatch op=" + std::to_string(op) +
                " original=" + std::to_string(original) + " expected=" + std::to_string(expected) +
                " actual=" + std::to_string(s.getRegister(0)));
    }
}

void memorySemantics() {
    ia64::Memory memory(65536, false);
    ia64::AMD64ISAPlugin cpu;
    auto& state = cpu.amd64State();
    constexpr uint64_t base = 32768;
    for (unsigned op = 0; op < 4; ++op) {
        for (unsigned width : {16U, 32U, 64U}) {
            std::vector<int64_t> offsets = {-65, -64, -63, -33, -32, -31, -17, -16,
                -15, -1, 0, 1, static_cast<int64_t>(width - 1U), static_cast<int64_t>(width),
                static_cast<int64_t>(width + 1U), -static_cast<int64_t>(width) - 1,
                2 * static_cast<int64_t>(width) + 3};
            if (width == 16) {
                offsets.push_back(-32768);
                offsets.push_back(32767);
            }
            for (int64_t bitOffset : offsets) {
                const int64_t units = floorQuotient(bitOffset, width);
                const unsigned bit = static_cast<unsigned>(bitOffset - units * width);
                const uint64_t address = static_cast<uint64_t>(static_cast<int64_t>(base) + units * (width / 8));
                const uint64_t original = ((static_cast<uint64_t>(bitOffset) ^ 0xA5A55A5AA5A55A5AULL) & mask(width));
                storeWidth(memory, address, width, original);
                state.setRegister(3, base);
                state.setRegister(9, static_cast<uint64_t>(bitOffset));
                state.setRFLAGS(0x8D5ULL | ((bitOffset & 1) ? kZF : 0ULL));
                const uint64_t flags = state.getRFLAGS();
                execute(cpu, memory, memRegOffsetCode(op, width, 3, 9));
                const uint64_t expected = op == 0 ? original : changed(op, width, original, bit);
                require(loadWidth(memory, address, width) == expected,
                        "signed memory bit addressing or modification failed");
                const uint64_t expectedFlags = (flags & ~kCF) |
                    (((original >> bit) & 1ULL) ? kCF : 0ULL);
                require(state.getRFLAGS() == expectedFlags,
                        "memory bit operation flags or ZF preservation failed");
            }
        }
    }

    // Raw imm8 selects within the explicitly addressed storage unit. It does not
    // move the memory address; only assembler-generated displacement can do that.
    for (unsigned op = 0; op < 4; ++op) {
        for (unsigned width : {16U, 32U, 64U}) {
            for (unsigned immediate = 0; immediate < 256; ++immediate) {
                const unsigned bit = immediate & (width - 1U);
                const uint64_t initial = (immediate & 1U) ? mask(width) : 0ULL;
                storeWidth(memory, base, width, initial);
                state.setRegister(3, base);
                state.setRFLAGS((immediate & 2U) ? 0x242ULL : 0x202ULL);
                const uint64_t flags = state.getRFLAGS();
                execute(cpu, memory, immediateCode(op, width, 3, static_cast<uint8_t>(immediate), true));
                require(loadWidth(memory, base, width) ==
                            (op == 0 ? initial : changed(op, width, initial, bit)),
                        "raw immediate memory bit offset was not reduced within the operand");
                const uint64_t expectedFlags = (flags & ~kCF) |
                    (((initial >> bit) & 1ULL) ? kCF : 0ULL);
                require(state.getRFLAGS() == expectedFlags, "immediate memory CF/ZF mismatch");
            }
        }
    }

    // SIB, REX.X/B, displacement, and RIP-relative memory operands are decoded
    // by the shared effective-address parser before bit-string adjustment.
    {
        ia64::Memory m(8192, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        const std::vector<uint8_t> code = {0x4F, 0x0F, 0xAB, 0x4C, 0xA3, 0xF8};
        // bts qword [r11+r12*4-8], r9; the low offset is 1.
        m.loadBuffer(0, code);
        s.setRegister(11, 512);
        s.setRegister(12, 16);
        s.setRegister(9, 1);
        s.setRFLAGS(0x202);
        m.write<uint64_t>(568, 0);
        require(c.decode(m).valid && c.lastDecodedInstruction()->destination.memory.index == 12,
                "REX.X SIB decode failed");
        require(c.step(m) == Result::CONTINUE && m.read<uint64_t>(568) == 2,
                "SIB memory bit operation failed");
    }
    for (unsigned width : {16U, 32U, 64U}) {
        ia64::Memory m(8192, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        const auto code = memRegOffsetCode(1, width, 3, 1);
        m.loadBuffer(0, code);
        s.setRegister(3, 513);
        s.setRegister(1, 1);
        storeWidth(m, 513, width, 0);
        s.setRFLAGS(0x202);
        require(c.step(m) == Result::CONTINUE && loadWidth(m, 513, width) == 2,
                "unaligned memory storage unit failed");
    }
    {
        ia64::Memory m(4096, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        // BTS dword [rbx+rcx], ebx: RBX is both the bit offset and SIB index.
        const std::vector<uint8_t> code = {0x0F, 0xAB, 0x1C, 0x0B};
        m.loadBuffer(0, code);
        s.setRegister(1, 0);
        s.setRegister(3, 256);
        m.write<uint32_t>(288, 0);
        require(c.step(m) == Result::CONTINUE && m.read<uint32_t>(288) == 1,
                "offset register also used by effective-address calculation failed");
    }
    {
        ia64::Memory m(4096, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        const std::vector<uint8_t> code = {0x0F, 0xBA, 0x2D, 0x00, 0x01, 0, 0, 0xFF};
        // bts dword [rip+0x100], 255; address is next RIP + sign-extended disp32.
        m.loadBuffer(0, code);
        s.setRFLAGS(0x202);
        m.write<uint32_t>(264, 0);
        require(c.decode(m).valid && c.lastDecodedInstruction()->destination.memory.ripRelative,
                "RIP-relative immediate bit decode failed");
        require(c.step(m) == Result::CONTINUE && m.read<uint32_t>(264) == 0x80000000U,
                "RIP-relative immediate bit operation failed");
    }
}

void permissionsAndFailures() {
    ia64::Memory memory(4096, true, 256);
    ia64::AMD64ISAPlugin cpu;
    auto& state = cpu.amd64State();
    const auto bt = memRegOffsetCode(0, 32, 3, 1);
    const auto bts = memRegOffsetCode(1, 32, 3, 1);
    memory.write<uint32_t>(512, 1);
    memory.GetMMU().SetPagePermissions(512, ia64::PermissionFlags::READ);
    memory.loadBuffer(0, bt);
    state.setRegister(3, 512);
    state.setRegister(1, 0);
    state.setRFLAGS(0x202);
    require(cpu.step(memory) == Result::CONTINUE && (state.getRFLAGS() & kCF) != 0,
            "BT must succeed on readable nonwritable memory");
    for (unsigned op : {1U, 2U, 3U}) {
        memory.loadBuffer(0, memRegOffsetCode(op, 32, 3, 1));
        memory.write<uint32_t>(512, op == 1 ? 1U : 0U);
        memory.GetMMU().SetPagePermissions(512, ia64::PermissionFlags::READ);
        const auto beforeMemory = memory.CreateSnapshot().data;
        state.setRIP(0);
        state.setRFLAGS(0x242);
        const auto expectedState = state;
        require(cpu.step(memory) == Result::EXCEPTION, "modifying operation ignored write protection");
        require(state.getRIP() == expectedState.getRIP() && state.getRFLAGS() == expectedState.getRFLAGS() &&
                memory.CreateSnapshot().data == beforeMemory,
                "failed bit modification committed flags, RIP, or memory");
    }

    // Check each architectural access width against read-only, cross-page and
    // unmapped RAM. BTS/BTR cases deliberately request no change where possible.
    for (unsigned width : {16U, 32U, 64U}) {
        const unsigned bytes = width / 8U;
        for (unsigned op = 0; op < 4; ++op) {
            ia64::Memory m(2048, true, 256);
            ia64::AMD64ISAPlugin c;
            auto& s = c.amd64State();
            constexpr uint64_t address = 512;
            const uint64_t initial = op == 1 ? 1ULL : 0ULL;
            storeWidth(m, address, width, initial);
            m.GetMMU().SetPagePermissions(address, ia64::PermissionFlags::READ);
            m.loadBuffer(0, memRegOffsetCode(op, width, 3, 1));
            s.setRegister(3, address);
            s.setRegister(1, 0);
            s.setRFLAGS(0x242);
            const auto before = s;
            const auto ramBefore = m.CreateSnapshot().data;
            const auto result = c.step(m);
            if (op == 0) {
                require(result == Result::CONTINUE && s.getRIP() == before.getRIP() +
                            memRegOffsetCode(op, width, 3, 1).size() &&
                        ((s.getRFLAGS() ^ before.getRFLAGS()) & kZF) == 0,
                        "width-specific read-only BT failed");
            } else {
                require(result == Result::EXCEPTION && s.getRIP() == before.getRIP() &&
                        s.getRFLAGS() == before.getRFLAGS() && m.CreateSnapshot().data == ramBefore,
                        "width-specific modifying operation ignored read-only protection");
            }

            ia64::Memory crossing(1024, true, 256);
            ia64::AMD64ISAPlugin crossCpu;
            auto& crossState = crossCpu.amd64State();
            const uint64_t crossAddress = 256U - bytes / 2U;
            storeWidth(crossing, crossAddress, width, initial);
            crossing.GetMMU().SetPagePermissions(256, ia64::PermissionFlags::NONE);
            crossing.loadBuffer(0, memRegOffsetCode(op, width, 3, 1));
            crossState.setRegister(3, crossAddress);
            crossState.setRegister(1, 0);
            crossState.setRFLAGS(0x242);
            const auto crossBefore = crossState;
            const auto crossRam = crossing.CreateSnapshot().data;
            require(crossCpu.step(crossing) == Result::EXCEPTION &&
                    crossState.getRIP() == crossBefore.getRIP() &&
                    crossState.getRFLAGS() == crossBefore.getRFLAGS() &&
                    crossing.CreateSnapshot().data == crossRam,
                    "width-specific cross-page access committed partial state");

            ia64::Memory unmapped(1024, true, 256);
            ia64::AMD64ISAPlugin unmappedCpu;
            auto& unmappedState = unmappedCpu.amd64State();
            unmapped.loadBuffer(0, memRegOffsetCode(op, width, 3, 1));
            unmappedState.setRegister(3, 0x100000);
            unmappedState.setRegister(1, 0);
            unmappedState.setRFLAGS(0x242);
            const auto unmappedBefore = unmappedState;
            require(unmappedCpu.step(unmapped) == Result::EXCEPTION &&
                    unmappedState.getRIP() == unmappedBefore.getRIP() &&
                    unmappedState.getRFLAGS() == unmappedBefore.getRFLAGS(),
                    "width-specific unmapped access committed architectural state");
        }
    }

    // The storage unit may overlap the instruction bytes: decode must finish
    // before BTS changes the byte containing its own opcode.
    {
        ia64::Memory m(4096, false);
        ia64::AMD64ISAPlugin c;
        const std::vector<uint8_t> code = {0x0F, 0xAB, 0x0B}; // bts [rbx], rcx
        m.loadBuffer(0, code);
        auto& s = c.amd64State();
        s.setRegister(3, 0);
        s.setRegister(1, 4);
        s.setRFLAGS(0x202);
        require(c.step(m) == Result::CONTINUE && s.getRIP() == code.size() &&
                m.read<uint8_t>(0) == 0x1F,
                "bit modification overlapping instruction bytes failed");
    }

    // A storage unit crossing a page boundary must validate the complete width.
    for (unsigned op : {0U, 1U}) {
        ia64::Memory m(1024, true, 256);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        m.loadBuffer(0, memRegOffsetCode(op, 64, 3, 1));
        m.write<uint64_t>(252, 0);
        m.GetMMU().SetPagePermissions(256, ia64::PermissionFlags::NONE);
        s.setRegister(3, 252);
        s.setRegister(1, 0);
        s.setRFLAGS(0x242);
        const auto original = s;
        const auto ram = m.CreateSnapshot().data;
        require(c.step(m) == Result::EXCEPTION && s.getRIP() == original.getRIP() &&
                s.getRFLAGS() == original.getRFLAGS() && m.CreateSnapshot().data == ram,
                "cross-page access did not fail precisely");
    }

    // Noncanonical and wrapped adjusted addresses fail without architectural commit.
    for (uint64_t base : {0x0000800000000000ULL, 0ULL}) {
        ia64::Memory m(1024, false);
        ia64::AMD64ISAPlugin c;
        auto& s = c.amd64State();
        m.loadBuffer(0, memRegOffsetCode(1, 64, 3, 1));
        s.setRegister(3, base);
        s.setRegister(1, static_cast<uint64_t>(-65LL));
        s.setRFLAGS(0x242);
        const auto original = s;
        require(c.step(m) == Result::EXCEPTION && s.getRIP() == original.getRIP() &&
                s.getRFLAGS() == original.getRFLAGS(), "bad adjusted address committed state");
    }

    for (const std::vector<uint8_t>& code : {
            std::vector<uint8_t>{0xF0, 0x0F, 0xAB, 0x0B}, // LOCK BTS
            std::vector<uint8_t>{0x0F, 0xBA, 0x03, 1},    // unsupported /0
            std::vector<uint8_t>{0x0F, 0xBA, 0x0B, 1},    // unsupported /1
            std::vector<uint8_t>{0x0F, 0xBA, 0x13, 1},    // unsupported /2
            std::vector<uint8_t>{0x0F, 0xBA, 0x1B, 1},    // unsupported /3
            std::vector<uint8_t>{0x0F, 0xA2, 0xC0},       // adjacent unsupported opcode
            std::vector<uint8_t>{0x0F, 0xBA, 0x23},       // truncated immediate
            std::vector<uint8_t>{0x67, 0x0F, 0xA3, 0x0B}}) {
        ia64::Memory m(code.size(), false);
        ia64::AMD64ISAPlugin c;
        m.loadBuffer(0, code);
        require(!c.decode(m).valid, "unsupported or truncated bit encoding was accepted");
    }
}

void independentEncodings() {
    const std::string root = std::string(GUIDE_XOS_AMD64_PHASE8_ENCODING_DIR) + "/";
    std::ifstream binary(root + "encodings.bin", std::ios::binary);
    std::ifstream manifest(root + "encodings.tsv");
    require(static_cast<bool>(binary) && static_cast<bool>(manifest),
            "AMD64-8 independent encoding artifacts are missing");
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(binary)), {});
    ia64::Memory memory(bytes.size(), false);
    memory.loadBuffer(0, bytes);
    ia64::AMD64ISAPlugin cpu;
    size_t cursor = 0;
    size_t cases = 0;
    size_t offset = 0, length = 0;
    std::string mnemonic, encodedHex;
    unsigned width = 0, addressId = 0, form = 0, immediate = 0;
    int destination = 0, source = 0;
    while (manifest >> offset >> length >> mnemonic >> width >> addressId >> destination >>
                      source >> form >> immediate >> encodedHex) {
        require(offset == cursor && offset + length <= bytes.size(),
                "AMD64-8 encoding manifest is not contiguous");
        cpu.setPC(offset);
        const auto decoded = cpu.decode(memory);
        require(decoded.valid && decoded.instructionLength == length,
                "production decoder length disagrees with independent encoding");
        const auto& instruction = *cpu.lastDecodedInstruction();
        static constexpr Op ops[] = {Op::BT, Op::BTS, Op::BTR, Op::BTC};
        unsigned op = mnemonic == "bt" ? 0U : mnemonic == "bts" ? 1U :
                      mnemonic == "btr" ? 2U : 3U;
        require(instruction.operation == ops[op] && instruction.width == width,
                "production decoder operation or width mismatch");
        if (destination >= 0) {
            require(instruction.destination.kind == ia64::AMD64Operand::Kind::Register &&
                    instruction.destination.reg == static_cast<unsigned>(destination),
                    "independent register destination decode mismatch");
        } else {
            require(instruction.destination.kind == ia64::AMD64Operand::Kind::Memory,
                    "independent memory destination decode mismatch");
            const auto& address = instruction.destination.memory;
            if (addressId == 1)
                require(address.base == 3 && address.index == 1 && address.scale == 2 &&
                        address.displacement == 0x1234, "SIB displacement decode mismatch");
            if (addressId == 2)
                require(address.base == 13 && address.index == 12 && address.scale == 4 &&
                        address.displacement == -128, "extended negative SIB decode mismatch");
            if (addressId == 3)
                require(address.base == 5 && !address.index && address.displacement == -8,
                        "negative displacement decode mismatch");
            if (addressId == 4)
                require(address.ripRelative &&
                        static_cast<int64_t>(offset + length) + address.displacement ==
                            static_cast<int64_t>(offset) + 0x1234,
                        "RIP-relative bit address calculation mismatch");
        }
        if (form == 0) {
            require(instruction.source.kind == ia64::AMD64Operand::Kind::Register &&
                    instruction.source.reg == static_cast<unsigned>(source),
                    "independent register offset decode mismatch");
        } else {
            require(instruction.source.kind == ia64::AMD64Operand::Kind::Immediate &&
                    instruction.source.immediate == immediate,
                    "independent imm8 decode mismatch");
        }
        cursor += length;
        ++cases;
    }
    require(cursor == bytes.size() && cases != 0, "AMD64-8 independent encoding count mismatch");
    std::cout << "  Independent encodings=" << cases << " bytes=" << bytes.size() << '\n';
}

#if GUIDE_XOS_AMD64_PHASE8_NATIVE
struct NativeRecord {
    uint64_t destination;
    uint64_t offset;
    uint64_t flags;
    uint64_t operation;
    uint64_t width;
    uint64_t form;
    uint64_t memoryAddress;
    uint64_t flagsOut;
    uint64_t destinationOut;
};
static_assert(sizeof(NativeRecord) == 72, "native AMD64-8 record layout changed");

uint64_t randomWord(uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

int64_t signedBitOffset(uint64_t raw, unsigned width) {
    raw &= mask(width);
    const uint64_t sign = 1ULL << (width - 1U);
    if ((raw & sign) == 0) return static_cast<int64_t>(raw);
    const uint64_t magnitude = ((~raw) + 1ULL) & mask(width);
    return -static_cast<int64_t>(magnitude);
}

struct NativeStats { uint64_t cases = 0, flags = 0; };

void nativeAliasQualification(ia64::AMD64ISAPlugin& cpu, ia64::Memory& memory,
                              NativeStats& stats) {
    for (unsigned op = 0; op < 4; ++op) for (unsigned width : {16U, 32U, 64U}) {
        const uint64_t original = width == 16 ? 0xA50FULL : width == 32
            ? 0xA50F8C31ULL : 0xA50F8C3172D4B691ULL;
        uint64_t record[6] = {original, 0x242, op, width, 0, 0};
        amd64_phase8_register_alias(record);
        auto& state = cpu.amd64State();
        state.setRegister(0, original);
        state.setRFLAGS(record[1]);
        execute(cpu, memory, regOffsetCode(op, width, 0, 0));
        const uint64_t definedMask = ~kUndefined;
        require(state.getRegister(0) == record[5] &&
                ((state.getRFLAGS() ^ record[4]) & definedMask) == 0,
                "native register alias comparison failed");
        ++stats.cases;
        for (uint64_t bits = definedMask; bits != 0; bits &= bits - 1U) ++stats.flags;
    }

    for (unsigned op = 0; op < 4; ++op) for (unsigned width : {16U, 32U, 64U})
        for (unsigned reg = 8; reg < 16; ++reg) {
            const uint64_t original = width == 16 ? 0xA50FULL : width == 32
                ? 0xA50F8C31ULL : 0xA50F8C3172D4B691ULL;
            uint64_t record[8] = {original, 0, 0x242, op, width, reg - 8U, 0, 0};
            amd64_phase8_extended_alias(record);
            auto& state = cpu.amd64State();
            state.setRegister(reg, original);
            state.setRFLAGS(record[2]);
            execute(cpu, memory, regOffsetCode(op, width, reg, reg));
            require(state.getRegister(reg) == record[7] &&
                    ((state.getRFLAGS() ^ record[6]) & ~kUndefined) == 0,
                    "native extended-register alias comparison failed");
            ++stats.cases;
            for (uint64_t bits = ~kUndefined; bits != 0; bits &= bits - 1U) ++stats.flags;
        }

    // RBX supplies the bit offset and is also the SIB index. RDI supplies the
    // address base. An unaligned selected storage unit exercises both inputs.
    constexpr uint64_t base = 16384;
    constexpr uint64_t offset = 257;
    std::array<uint8_t, 1024> nativeMemory{};
    for (unsigned op = 0; op < 4; ++op) {
        std::fill(nativeMemory.begin(), nativeMemory.end(), 0xA5);
        const uint32_t original = (op & 1U) ? 2U : 0U;
        std::memcpy(nativeMemory.data() + 512 + offset + ((offset / 32U) * 4U),
                    &original, sizeof(original));
        memory.loadBuffer(base - 512, nativeMemory.data(), nativeMemory.size());
        uint64_t record[6] = {offset, 0x202, op, 32,
            reinterpret_cast<uint64_t>(nativeMemory.data() + 512), 0};
        amd64_phase8_address_alias(record);

        static constexpr uint8_t opcodes[] = {0xA3, 0xAB, 0xB3, 0xBB};
        const std::vector<uint8_t> code = {0x0F, opcodes[op], 0x1C, 0x1F};
        memory.loadBuffer(0, code);
        auto& state = cpu.amd64State();
        state.setRegister(7, base); // RDI, effective-address base.
        state.setRegister(3, offset); // RBX, both SIB index and bit offset.
        state.setRIP(0);
        state.setRFLAGS(0x202);
        require(cpu.step(memory) == Result::CONTINUE,
                "native address-alias guest operation failed: " + cpu.lastDiagnostic());
        std::array<uint8_t, 1024> emulatedMemory{};
        memory.Read(base - 512, emulatedMemory.data(), emulatedMemory.size());
        require(emulatedMemory == nativeMemory &&
                ((state.getRFLAGS() ^ record[5]) & ~kUndefined) == 0,
                "native memory address alias comparison failed");
        ++stats.cases;
        for (uint64_t bits = ~kUndefined; bits != 0; bits &= bits - 1U) ++stats.flags;
    }
}

void compareNative(unsigned op, unsigned width, unsigned form, uint64_t offset,
                   uint64_t initial, bool initialZF, NativeStats& stats,
                   ia64::AMD64ISAPlugin& cpu, ia64::Memory& memory) {
    constexpr uint64_t base = 16384;
    const bool memoryBase = form >= 2;
    const bool immediate = (form & 1U) != 0;
    const int64_t signedOffset = immediate ? 0 : signedBitOffset(offset, width);
    const int64_t unit = floorQuotient(signedOffset, width);
    const int64_t adjustment = memoryBase && !immediate ? unit * (width / 8U) : 0;
    const size_t span = adjustment < -128 || adjustment > 128 ? 16384U : 512U;
    const size_t center = span / 2U;
    const uint64_t windowAddress = base - center;
    std::vector<uint8_t> nativeMemory(span);
    for (size_t i = 0; i < nativeMemory.size(); ++i)
        nativeMemory[i] = static_cast<uint8_t>(0xA5U ^ static_cast<unsigned>(i * 29U));
    uint64_t targetAddress = base;
    if (memoryBase && !immediate)
        targetAddress = static_cast<uint64_t>(static_cast<int64_t>(base) + adjustment);
    if (memoryBase) {
        memory.loadBuffer(windowAddress, nativeMemory.data(), nativeMemory.size());
        storeWidth(memory, targetAddress, width, initial);
        memory.Read(windowAddress, nativeMemory.data(), nativeMemory.size());
    }

    NativeRecord native{initial, offset, 0x202ULL | (initialZF ? kZF : 0ULL),
                        op, width, form,
                        reinterpret_cast<uint64_t>(nativeMemory.data() + center), 0, 0};
    amd64_phase8_native(reinterpret_cast<uint64_t*>(&native));

    ia64::AMD64State& state = cpu.amd64State();
    state.setRegister(0, initial);
    state.setRegister(1, offset);
    state.setRegister(3, base);
    state.setRFLAGS(native.flags);
    const std::vector<uint8_t> code = immediate
        ? immediateCode(op, width, memoryBase ? 3U : 0U, static_cast<uint8_t>(offset), memoryBase)
        : memoryBase ? memRegOffsetCode(op, width, 3, 1)
                     : regOffsetCode(op, width, 0, 1);
    execute(cpu, memory, code);

    const uint64_t definedMask = ~kUndefined;
    if (((state.getRFLAGS() ^ native.flagsOut) & definedMask) != 0) {
        throw std::runtime_error("native flag mismatch op=" + std::to_string(op) +
            " width=" + std::to_string(width) + " form=" + std::to_string(form) +
            " offset=" + std::to_string(offset));
    }
    if (!memoryBase) {
        if (state.getRegister(0) != native.destinationOut)
            throw std::runtime_error("native register result mismatch op=" + std::to_string(op) +
                " width=" + std::to_string(width) + " form=" + std::to_string(form) +
                " offset=" + std::to_string(offset) + " initial=" + std::to_string(initial) +
                " emulator=" + std::to_string(state.getRegister(0)) +
                " native=" + std::to_string(native.destinationOut));
    } else {
        std::vector<uint8_t> emulatedMemory(span);
        memory.Read(windowAddress, emulatedMemory.data(), emulatedMemory.size());
        require(emulatedMemory == nativeMemory, "native memory bit operation mismatch");
    }
    ++stats.cases;
    for (uint64_t bits = definedMask; bits != 0; bits &= bits - 1U) ++stats.flags;
}

void nativeQualification() {
    ia64::Memory memory(32768, false);
    ia64::AMD64ISAPlugin cpu;
    NativeStats stats;
    const uint64_t seed = 0x8f12d40ac573b691ULL;
    uint64_t random = seed;

    // Every register bit position, both original bit values and both ZF values.
    for (unsigned op = 0; op < 4; ++op) for (unsigned width : {16U, 32U, 64U}) {
        for (unsigned bit = 0; bit < width; ++bit) for (bool selected : {false, true})
            for (bool zf : {false, true}) {
                uint64_t value = randomWord(random) & mask(width);
                value = selected ? value | (1ULL << bit) : value & ~(1ULL << bit);
                compareNative(op, width, 0, bit, value, zf, stats, cpu, memory);
            }
        // Signed memory offsets on both sides of the addressed storage unit.
        std::vector<int64_t> offsets = {-65, -64, -63, -33, -32, -31, -17, -16,
            -15, -1, 0, 1, static_cast<int64_t>(width - 1U), static_cast<int64_t>(width),
            static_cast<int64_t>(width + 1U), -static_cast<int64_t>(2U * width) - 3,
            static_cast<int64_t>(2U * width) + 3};
        if (width == 16) { offsets.push_back(-32768); offsets.push_back(32767); }
        for (int64_t bitOffset : offsets) for (bool selected : {false, true})
            for (bool zf : {false, true}) {
                uint64_t value = randomWord(random) & mask(width);
                const unsigned bit = static_cast<unsigned>(bitOffset - floorQuotient(bitOffset, width) * width);
                value = selected ? value | (1ULL << bit) : value & ~(1ULL << bit);
                compareNative(op, width, 2, static_cast<uint64_t>(bitOffset), value,
                              zf, stats, cpu, memory);
            }
        // Deterministic randomized register offsets and operand patterns.
        for (unsigned i = 0; i < 64; ++i) {
            const uint64_t offset = randomWord(random);
            compareNative(op, width, 0, offset, randomWord(random), i & 1U,
                          stats, cpu, memory);
            const uint64_t safeMemoryOffset = static_cast<uint64_t>(
                static_cast<int64_t>(randomWord(random) % 401U) - 200);
            compareNative(op, width, 2, safeMemoryOffset, randomWord(random), i & 1U,
                          stats, cpu, memory);
        }
    }

    // All imm8 encodings at all widths for register and memory bit bases,
    // with both selected-bit values and initial ZF values.
    for (unsigned op = 0; op < 4; ++op) for (unsigned width : {16U, 32U, 64U})
        for (unsigned immediate = 0; immediate < 256; ++immediate)
            for (bool memoryBase : {false, true}) for (bool selected : {false, true})
                for (bool zf : {false, true}) {
                    const unsigned bit = immediate & (width - 1U);
                    uint64_t value = randomWord(random) & mask(width);
                    value = selected ? value | (1ULL << bit) : value & ~(1ULL << bit);
                    compareNative(op, width, memoryBase ? 3U : 1U, immediate, value,
                                  zf, stats, cpu, memory);
                }

    nativeAliasQualification(cpu, memory, stats);

    std::cout << "  Native comparisons=" << stats.cases << " defined-flag bits=" << stats.flags
              << " seed=0x" << std::hex << seed << std::dec << '\n';
}

void productionWorkload(unsigned id, void (*nativeBody)()) {
    constexpr uint64_t codeBase = 0x1000, dataBase = 0x3000, stackTop = 0x8000, exit = 0xf000;
    std::ifstream file(std::string(GUIDE_XOS_AMD64_PHASE3_DIR) + "/phase8_" +
                       std::to_string(id) + ".bin", std::ios::binary);
    require(bool(file), "AMD64-8 guest workload fixture is missing");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(file)), {});

    std::array<uint8_t, 1024> initial{};
    initial.fill(0xa5);
    if (id == 0) initial[8] |= 1U << 3U;
    if (id == 2) initial[8] |= 1U << 7U;
    if (id == 3) initial[16] |= 1U << 3U;
    if (id == 4) {
        const uint64_t signBit = 1ULL << 63U;
        std::memcpy(initial.data(), &signBit, sizeof(signBit));
    }
    if (id == 6) {
        uint64_t allocated = 7;
        std::memcpy(initial.data(), &allocated, sizeof(allocated));
    }
    auto nativeData = initial;
    alignas(16) std::array<uint8_t, 8224> nativeStack{};
    nativeStack.fill(0xa5);
    std::array<uint64_t, 17> native{};
    static void (*const bodies[])() = {amd64_phase8_membership, amd64_phase8_allocate,
        amd64_phase8_release, amd64_phase8_toggle, amd64_phase8_multiword,
        amd64_phase8_registers, amd64_phase8_search_loop};
    require(nativeBody == bodies[id], "AMD64-8 native workload mapping changed");
    amd64_phase3_run(native.data(), nativeData.data(), nativeStack.data() + 8192, nativeBody);

    ia64::VirtualMachine vm(65536, 1, "AMD64"), resumed(65536, 1, "AMD64");
    require(vm.init() && resumed.init() && vm.loadProgram(code.data(), code.size(), codeBase),
            "AMD64-8 production workload VM setup failed");
    vm.getMemory().Write(dataBase, initial.data(), initial.size());
    vm.getMemory().write<uint64_t>(stackTop - 8, exit);
    vm.setEntryPoint(codeBase);
    auto* context = vm.getCPUContext(0);
    auto* cpu = dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(cpu != nullptr, "AMD64-8 production workload CPU unavailable");
    auto& state = cpu->amd64State();
    for (unsigned reg = 0; reg < 16; ++reg) state.setRegister(reg, reg);
    state.setRegister(4, stackTop - 8);
    state.setRegister(7, dataBase);

    std::vector<ia64::DebuggerSnapshot> checkpoints;
    bool beforeRegisterBT = false, afterBT = false, beforeCFBranch = false;
    bool multiword = false, negativeOffset = false, afterModify = false, allocationLoop = false;
    Op previous = Op::NOP;
    uint64_t retired = 0;
    while (cpu->getPC() != exit && retired < 1000) {
        const auto decoded = cpu->decode(vm.getMemory());
        require(decoded.valid && cpu->lastDecodedInstruction().has_value(),
                "AMD64-8 production workload decode failed");
        const auto ins = *cpu->lastDecodedInstruction();
        const bool bitOp = ins.operation == Op::BT || ins.operation == Op::BTS ||
            ins.operation == Op::BTR || ins.operation == Op::BTC;
        const bool memoryRegisterOffset = bitOp &&
            ins.destination.kind == ia64::AMD64Operand::Kind::Memory &&
            ins.source.kind == ia64::AMD64Operand::Kind::Register;
        if (id == 0 && !beforeRegisterBT && ins.operation == Op::BT && memoryRegisterOffset) {
            checkpoints.push_back(vm.createSnapshot());
            beforeRegisterBT = true;
        }
        if (previous == Op::BT && id == 0 && !afterBT) {
            checkpoints.push_back(vm.createSnapshot());
            afterBT = true;
        }
        if (previous == Op::BT && id == 0 && ins.operation == Op::JCC && !beforeCFBranch) {
            checkpoints.push_back(vm.createSnapshot());
            beforeCFBranch = true;
        }
        if (id == 4 && memoryRegisterOffset && ins.operation == Op::BT &&
            static_cast<int64_t>(state.getRegister(ins.source.reg)) < 0) {
            checkpoints.push_back(vm.createSnapshot());
            negativeOffset = true;
            multiword = true;
        }
        if (!afterModify && (previous == Op::BTS || previous == Op::BTR || previous == Op::BTC)) {
            checkpoints.push_back(vm.createSnapshot());
            afterModify = true;
        }
        if (id == 6 && ins.operation == Op::BTS && memoryRegisterOffset &&
            state.getRegister(ins.source.reg) != 0 && !allocationLoop) {
            checkpoints.push_back(vm.createSnapshot());
            allocationLoop = true;
        }
        require(vm.stepCPU(0), "AMD64-8 production workload execution failed");
        ++retired;
        previous = ins.operation;
    }
    require(cpu->getPC() == exit, "AMD64-8 production workload did not return");
    if (id == 0) require(beforeRegisterBT && afterBT && beforeCFBranch,
                         "AMD64-8 membership snapshot coverage failed");
    if (id == 4) require(negativeOffset && multiword,
                         "AMD64-8 signed multiword snapshot coverage failed");
    if (id == 6) require(allocationLoop, "AMD64-8 allocation-loop snapshot coverage failed");
    require((id == 0 || afterModify) && retired > 0,
            "AMD64-8 memory-modification snapshot missing");

    std::array<uint8_t, 1024> actual{};
    vm.getMemory().Read(dataBase, actual.data(), actual.size());
    require(actual == nativeData, "AMD64-8 native and guest workload RAM differ");
    for (unsigned reg = 0; reg < 16; ++reg) {
        const uint64_t guestExpected = reg == 4 ? stackTop : reg == 7 ? dataBase : native[reg];
        const bool nativeMatches = reg == 4
            ? native[reg] == reinterpret_cast<uint64_t>(nativeStack.data() + 8192)
            : reg == 7 ? native[reg] == reinterpret_cast<uint64_t>(nativeData.data())
                       : state.getRegister(reg) == native[reg];
        require(state.getRegister(reg) == guestExpected && nativeMatches,
                "AMD64-8 native and guest workload register mismatch id=" + std::to_string(id) +
                " reg=" + std::to_string(reg));
    }
    require(((state.getRFLAGS() ^ native[16]) & (kCF | kZF)) == 0,
            "AMD64-8 native and guest workload defined flags differ");

    const auto final = vm.createSnapshot();
    for (const auto& checkpoint : checkpoints) {
        require(resumed.restoreSnapshot(checkpoint), "AMD64-8 workload snapshot restore failed");
        const uint64_t remaining = final.cpus[0].instructionsExecuted -
            checkpoint.cpus[0].instructionsExecuted;
        if (remaining != 0) require(resumed.run(remaining) == remaining,
                                    "AMD64-8 workload snapshot stopped early");
        const auto continued = resumed.createSnapshot();
        require(continued.memory.data == final.memory.data &&
                continued.cpus[0].runtime.pluginState == final.cpus[0].runtime.pluginState &&
                continued.cpus[0].instructionsExecuted == final.cpus[0].instructionsExecuted &&
                continued.cyclesExecuted == final.cyclesExecuted,
                "AMD64-8 workload snapshot continuation diverged");
    }
    std::cout << "  Workload " << id << " retired=" << retired
              << " snapshots=" << checkpoints.size() << " native=match\n";
}

#ifdef _WIN32
volatile LONG gProbeFault = 0;
volatile LONG gProbeAccess = -1;

LONG CALLBACK bitProbeHandler(EXCEPTION_POINTERS* exception) {
    const uint64_t rip = exception->ContextRecord->Rip;
    if (exception->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        (rip != reinterpret_cast<uint64_t>(amd64_phase8_probe_bt) &&
         rip != reinterpret_cast<uint64_t>(amd64_phase8_probe_bts) &&
         rip != reinterpret_cast<uint64_t>(amd64_phase8_probe_btr) &&
         rip != reinterpret_cast<uint64_t>(amd64_phase8_probe_btc)))
        return EXCEPTION_CONTINUE_SEARCH;
    gProbeFault = 1;
    gProbeAccess = static_cast<LONG>(exception->ExceptionRecord->ExceptionInformation[0]);
    exception->ContextRecord->Rip = reinterpret_cast<uint64_t>(amd64_phase8_probe_resume);
    return EXCEPTION_CONTINUE_EXECUTION;
}

void nativeProtectionQualification() {
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    require(page != nullptr, "native memory protection page allocation failed");
    void* handler = AddVectoredExceptionHandler(1, bitProbeHandler);
    if (handler == nullptr) {
        VirtualFree(page, 0, MEM_RELEASE);
        throw std::runtime_error("native memory protection handler setup failed");
    }
    uint64_t checks = 0;
    bool okay = true;
    for (DWORD protection : {PAGE_READONLY, PAGE_NOACCESS, PAGE_READWRITE}) {
        for (unsigned op = 0; op < 4; ++op) {
            DWORD oldProtection = 0;
            VirtualProtect(page, 4096, PAGE_READWRITE, &oldProtection);
            const uint64_t initial = op == 1 ? 1ULL : 0ULL; // BTS and BTR both include no-change cases.
            *static_cast<volatile uint64_t*>(page) = initial;
            if (!VirtualProtect(page, 4096, protection, &oldProtection)) { okay = false; break; }
            gProbeFault = 0;
            gProbeAccess = -1;
            amd64_phase8_probe(page, op);
            const bool expectedFault = protection == PAGE_NOACCESS ||
                (protection == PAGE_READONLY && op != 0);
            const LONG expectedAccess = op == 0 ? 0 : 1;
            if ((gProbeFault != 0) != expectedFault ||
                (expectedFault && gProbeAccess != expectedAccess)) okay = false;
            ++checks;
        }
        if (!okay) break;
    }
    DWORD ignored = 0;
    VirtualProtect(page, 4096, PAGE_READWRITE, &ignored);
    RemoveVectoredExceptionHandler(handler);
    VirtualFree(page, 0, MEM_RELEASE);
    require(okay, "native BT-family permission probe mismatch");
    std::cout << "  Native protected-memory probes=" << checks << '\n';
}
#endif
#endif

void snapshotContinuation() {
    constexpr uint64_t codeBase = 0x1000, dataBase = 0x3000;
    const std::vector<uint8_t> code = {
        0x0F, 0xAB, 0x0B,       // bts [rbx], rcx
        0x0F, 0xA3, 0x0B,       // bt [rbx], rcx
        0x72, 0x03,             // jc over btc
        0x0F, 0xBB, 0x0B,       // btc [rbx], rcx
        0x0F, 0xB3, 0x0B};      // btr [rbx], rcx
    ia64::VirtualMachine vm(65536, 1, "AMD64"), resumed(65536, 1, "AMD64");
    require(vm.init() && resumed.init() && vm.loadProgram(code.data(), code.size(), codeBase),
            "snapshot VM setup failed");
    vm.setEntryPoint(codeBase);
    vm.getMemory().write<uint64_t>(dataBase, 0);
    auto* context = vm.getCPUContext(0);
    auto* cpu = dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    require(cpu != nullptr, "snapshot AMD64 CPU unavailable");
    cpu->amd64State().setRegister(3, dataBase);
    cpu->amd64State().setRegister(1, 0);

    std::vector<ia64::DebuggerSnapshot> checkpoints;
    checkpoints.push_back(vm.createSnapshot()); // Before register-offset BTS.
    require(vm.stepCPU(0), "snapshot BTS failed");
    checkpoints.push_back(vm.createSnapshot()); // Before register-offset BT.
    require(vm.stepCPU(0), "snapshot BT failed");
    checkpoints.push_back(vm.createSnapshot()); // CF established.
    checkpoints.push_back(vm.createSnapshot()); // Immediately before JC.
    require(vm.stepCPU(0), "snapshot JC failed");
    require(vm.stepCPU(0), "snapshot BTR failed");
    checkpoints.push_back(vm.createSnapshot()); // After a memory modification.
    const auto final = vm.createSnapshot();
    require(cpu->getPC() == codeBase + 14 && vm.getMemory().read<uint64_t>(dataBase) == 0 &&
            context->instructionsExecuted == 4, "snapshot workload result or retirement count is wrong");

    for (const auto& checkpoint : checkpoints) {
        require(resumed.restoreSnapshot(checkpoint), "snapshot restore failed");
        const uint64_t remaining = final.cpus[0].instructionsExecuted - checkpoint.cpus[0].instructionsExecuted;
        if (remaining != 0)
            require(resumed.run(remaining) == remaining, "snapshot continuation stopped early");
        const auto continued = resumed.createSnapshot();
        require(continued.memory.data == final.memory.data &&
                continued.cpus[0].runtime.pluginState == final.cpus[0].runtime.pluginState &&
                continued.cpus[0].instructionsExecuted == final.cpus[0].instructionsExecuted &&
                continued.cyclesExecuted == final.cyclesExecuted,
                "snapshot continuation diverged from uninterrupted execution");
    }
    std::cout << "  Snapshot checkpoints=" << checkpoints.size() << " retired="
              << context->instructionsExecuted << '\n';
}
} // namespace

void runAMD64BitTestModifyTests() {
    independentEncodings();
    registerSemantics();
    std::cout << "  Register BT/BTS/BTR/BTC bit-position matrix passed\n";
    memorySemantics();
    std::cout << "  Signed and immediate memory bit-address matrix passed\n";
    permissionsAndFailures();
    std::cout << "  Bit-operation permission and decode failures passed\n";
#if GUIDE_XOS_AMD64_PHASE8_NATIVE
    nativeQualification();
#ifdef _WIN32
    nativeProtectionQualification();
#endif
    productionWorkload(0, amd64_phase8_membership);
    productionWorkload(1, amd64_phase8_allocate);
    productionWorkload(2, amd64_phase8_release);
    productionWorkload(3, amd64_phase8_toggle);
    productionWorkload(4, amd64_phase8_multiword);
    productionWorkload(5, amd64_phase8_registers);
    productionWorkload(6, amd64_phase8_search_loop);
#else
    throw std::runtime_error("Win64 native AMD64-8 reference unavailable");
#endif
    snapshotContinuation();
}
