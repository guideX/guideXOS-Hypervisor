#include "AMD64ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"

#include <array>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#if GUIDE_XOS_AMD64_PHASE2_NATIVE
extern "C" void amd64_phase2_run(uint64_t*, uint8_t*);
#endif

namespace {
void check(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

void step(ia64::AMD64ISAPlugin& cpu, ia64::IMemory& memory) {
    check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE, cpu.lastDiagnostic());
}

std::array<uint8_t, ia64::AMD64State::kSerializedSize> stateBytes(const ia64::AMD64State& state) {
    std::array<uint8_t, ia64::AMD64State::kSerializedSize> bytes{};
    state.serialize(bytes.data());
    return bytes;
}

void testAddressFixture() {
#ifdef GUIDE_XOS_AMD64_ADDRESS_DIR
    const std::string dir = GUIDE_XOS_AMD64_ADDRESS_DIR;
    std::ifstream binary(dir + "/address.bin", std::ios::binary);
    std::ifstream manifest(dir + "/address.tsv");
    check(binary && manifest, "address fixture missing");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(binary)), {});
    ia64::Memory memory(code.size(), false);
    memory.loadBuffer(0, code);
    ia64::AMD64ISAPlugin cpu;
    size_t n = 0;
    int base, index, scale, rip;
    int64_t displacement;
    while (manifest >> base >> index >> scale >> displacement >> rip) {
        const size_t pc = n * 16;
        check(pc + 16 <= code.size(), "address fixture record bounds");
        for (size_t r = 0; r < 16; ++r)
            cpu.amd64State().setRegister(r, 0x1020304050607080ULL + r * 0x111111111111111ULL);
        uint64_t expected = rip ? pc + code[pc + 15] : 0;
        if (base >= 0) expected += cpu.amd64State().getRegister(base);
        if (index >= 0) expected += cpu.amd64State().getRegister(index) * static_cast<unsigned>(scale);
        expected += static_cast<uint64_t>(displacement);
        cpu.setPC(pc);
        const auto flags = cpu.amd64State().getRFLAGS();
        step(cpu, memory);
        check(cpu.getPC() == pc + code[pc + 15] && cpu.amd64State().getRegister(0) == expected &&
              cpu.amd64State().getRFLAGS() == flags, "address fixture mismatch at record " + std::to_string(n));
        ++n;
    }
    check(n > 7000 && n * 16 == code.size(), "address fixture count mismatch");
    std::cout << "  Address fixture: " << n << " independently assembled cases\n";
#else
    throw std::runtime_error("NASM/Python address qualification unavailable");
#endif
}

void testMemorySemantics() {
    // Exercise all MOV widths, high-byte aliases, and immediate sign extension.
    const std::vector<uint8_t> code = {
        0x88,0x23,                         // mov [rbx],ah
        0x8a,0x23,                         // mov ah,[rbx]
        0x40,0x88,0x23,                    // mov [rbx],spl
        0x66,0x89,0x03,                    // mov [rbx],ax
        0x66,0x8b,0x0b,                    // mov cx,[rbx]
        0x89,0x03,                         // mov [rbx],eax
        0x8b,0x13,                         // mov edx,[rbx]
        0x48,0x89,0x03,                    // mov [rbx],rax
        0x48,0x8b,0x0b,                    // mov rcx,[rbx]
        0xc6,0x03,0xab,                    // mov byte [rbx],ab
        0x66,0xc7,0x03,0x34,0x12,          // mov word [rbx],1234
        0xc7,0x03,0x78,0x56,0x34,0x12,      // mov dword [rbx],12345678
        0x48,0xc7,0x03,0x00,0x00,0x00,0x80 // mov qword [rbx],sign-extended imm32
    };
    ia64::Memory memory(1024, true, 256);
    memory.loadBuffer(0, code);
    ia64::AMD64ISAPlugin cpu;
    auto& s = cpu.amd64State();
    s.setRegister(0, 0x1122334455667788ULL);
    s.setRegister(3, 259); // Unaligned ordinary RAM.
    s.setRegister(4, 0x55);
    s.setRegister(1, ~0ULL);
    s.setRegister(2, ~0ULL);
    s.setRFLAGS(0x815);
    const auto flags = s.getRFLAGS();
    uint8_t bytes[8]{};
    step(cpu, memory); memory.Read(259, bytes, 1); check(bytes[0] == 0x77, "AH store");
    step(cpu, memory); check(s.getRegister(0) == 0x1122334455667788ULL, "AH load");
    step(cpu, memory); memory.Read(259, bytes, 1); check(bytes[0] == 0x55, "REX SPL store");
    step(cpu, memory); step(cpu, memory);
    check(s.getRegister(1) == 0xffffffffffff7788ULL, "word partial load");
    step(cpu, memory); step(cpu, memory); check(s.getRegister(2) == 0x55667788, "dword zero extension");
    step(cpu, memory); step(cpu, memory); check(s.getRegister(1) == s.getRegister(0), "qword load");
    step(cpu, memory); memory.Read(259, bytes, 1); check(bytes[0] == 0xab, "byte immediate");
    step(cpu, memory); memory.Read(259, bytes, 2); check(bytes[0] == 0x34 && bytes[1] == 0x12, "word immediate");
    step(cpu, memory); memory.Read(259, bytes, 4);
    check(bytes[0] == 0x78 && bytes[1] == 0x56 && bytes[2] == 0x34 && bytes[3] == 0x12, "dword immediate");
    step(cpu, memory); memory.Read(259, bytes, 8);
    check(bytes[0] == 0 && bytes[3] == 0x80 && bytes[4] == 0xff && bytes[7] == 0xff, "qword sign extension");
    check(s.getRFLAGS() == flags, "MOV changed flags");

    // Destination aliases the address base, index, and both.
    const std::vector<uint8_t> aliases = {
        0x48,0x8b,0x1b,             // mov rbx,[rbx]
        0x48,0x03,0x0c,0x4b,        // add rcx,[rbx+rcx*2]
        0x48,0x8d,0x1c,0x5b,        // lea rbx,[rbx+rbx*2]
        0x48,0x8d,0x0c,0x4b,        // lea rcx,[rbx+rcx*2]
        0x48,0x89,0x1c,0x5b         // mov [rbx+rbx*2],rbx
    };
    memory.loadBuffer(0, aliases); cpu.setPC(0);
    s.setRegister(3, 256); memory.write<uint64_t>(256, 300);
    step(cpu, memory); check(s.getRegister(3) == 300, "base alias load");
    s.setRegister(1, 2); memory.write<uint64_t>(304, 7);
    step(cpu, memory); check(s.getRegister(1) == 9, "index alias arithmetic");
    step(cpu, memory); check(s.getRegister(3) == 900, "base/index alias LEA");
    step(cpu, memory); check(s.getRegister(1) == 918, "index alias LEA");
    s.setRegister(3, 100);
    step(cpu, memory); check(memory.read<uint64_t>(300) == 100, "source/address alias store");
}

void testFailuresAndPages() {
    const std::vector<std::vector<uint8_t>> invalid = {
        {0xf4}, {0x48,0x8d,0xc0}, {0x8b}, {0x8b,0x04},
        {0x8b,0x85,1,2}, {0xc7,0x05,0,0,0,0,1,2},
        {0xc7,0x08,0,0,0,0}, {0x67,0x8b,0}, {0x64,0x8b,0},
        {0xf0,0x01,0}, {0xf3,0x8b,0}, {0xf2,0x8b,0},
        std::vector<uint8_t>(16, 0x66)
    };
    for (const auto& code : invalid) {
        ia64::Memory mem(code.size(), false);
        mem.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, 0x1234);
        const auto before = stateBytes(cpu.amd64State());
        check(cpu.step(mem) == ia64::ISAExecutionResult::EXCEPTION &&
              stateBytes(cpu.amd64State()) == before && !cpu.lastDiagnostic().empty(), "invalid instruction retired");
    }
    for (uint8_t opcode : {uint8_t(0x01), uint8_t(0x29), uint8_t(0x31), uint8_t(0x89)}) {
        for (uint64_t address : {uint64_t(254), uint64_t(256), uint64_t(1020),
                                 0x0000800000000000ULL, 0xffffffffffffffffULL}) {
            ia64::Memory mem(1024, true, 256);
            const std::vector<uint8_t> code = {0x48, opcode, 0x03};
            mem.loadBuffer(0, code);
            mem.GetMMU().SetPagePermissions(256, ia64::PermissionFlags::READ);
            ia64::AMD64ISAPlugin cpu;
            cpu.amd64State().setRegister(3, address);
            cpu.amd64State().setRegister(0, 1);
            cpu.amd64State().setRFLAGS(0x815);
            const auto before = stateBytes(cpu.amd64State());
            const auto memoryBefore = mem.CreateSnapshot().data;
            check(cpu.step(mem) == ia64::ISAExecutionResult::EXCEPTION &&
                  before == stateBytes(cpu.amd64State()) && memoryBefore == mem.CreateSnapshot().data,
                  "rejected memory write changed state");
        }
    }
    {
        ia64::Memory mem(1024, true, 256);
        const std::vector<uint8_t> code = {0x48,0x8d,0x03, 0x48,0x8b,0x03};
        mem.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(3, 0x0000800000000000ULL);
        step(cpu, mem);
        check(cpu.amd64State().getRegister(0) == 0x0000800000000000ULL, "LEA validated a dereference");
        const auto before = stateBytes(cpu.amd64State());
        check(cpu.step(mem) == ia64::ISAExecutionResult::EXCEPTION && before == stateBytes(cpu.amd64State()),
              "noncanonical read retired");
    }
    {
        ia64::Memory mem(1024, true, 256);
        mem.GetMMU().MapPage(256, 512, ia64::PermissionFlags::READ_WRITE);
        const uint8_t data[] = {1,2,3,4,5,6,7,8};
        uint8_t result[8]{};
        mem.Write(252, data, 8);
        mem.Read(252, result, 8);
        check(std::equal(std::begin(data), std::end(data), std::begin(result)), "cross-page translation");
        check(mem.GetRawData()[512] == 5, "second page translation");
        mem.GetMMU().UnmapPage(256);
        try { mem.Read(252, result, 8); check(false, "unmapped read allowed"); }
        catch (const ia64::PageFault&) {}
    }
    {
        ia64::Memory mem(1024, true, 256);
        mem.loadBuffer(0, std::vector<uint8_t>{0x48,0x8b,0x03});
        mem.GetMMU().SetPagePermissions(256, ia64::PermissionFlags::NONE);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(3, 252);
        const auto before = stateBytes(cpu.amd64State());
        check(cpu.step(mem) == ia64::ISAExecutionResult::EXCEPTION && before == stateBytes(cpu.amd64State()),
              "cross-page read permission");
    }
    {
        ia64::Memory mem(1024, true, 256);
        mem.loadBuffer(0, std::vector<uint8_t>{0x48,0x01,0x03});
        mem.GetMMU().RegisterWriteHook([](ia64::HookContext& context, uint8_t*) {
            if (context.address >= 256) *context.allowAccess = false;
        });
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(3, 252);
        cpu.amd64State().setRegister(0, 1);
        const auto before = stateBytes(cpu.amd64State());
        const auto memoryBefore = mem.CreateSnapshot().data;
        check(cpu.step(mem) == ia64::ISAExecutionResult::EXCEPTION &&
              before == stateBytes(cpu.amd64State()) && memoryBefore == mem.CreateSnapshot().data,
              "later write-hook denial partially committed");
    }
    for (size_t prefixes : {size_t(3), size_t(4)}) {
        ia64::Memory mem(1024, false);
        std::vector<uint8_t> code(prefixes, 0x66);
        // REX.W MOV [rsp+disp32],imm32, including SIB.
        code.insert(code.end(), {0x48,0xc7,0x84,0x24,0,0,0,0,1,0,0,0});
        mem.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(4, 256);
        const auto before = stateBytes(cpu.amd64State());
        const auto outcome = cpu.step(mem);
        if (prefixes == 3)
            check(outcome == ia64::ISAExecutionResult::CONTINUE && cpu.getPC() == 15 &&
                  mem.read<uint64_t>(256) == 1, "15-byte instruction rejected");
        else
            check(outcome == ia64::ISAExecutionResult::EXCEPTION && before == stateBytes(cpu.amd64State()) &&
                  cpu.lastDiagnostic().find("15-byte limit") != std::string::npos, "overlength instruction accepted");
    }
}

void testArithmeticAndRip() {
    for (unsigned width : {32U, 64U}) {
        for (uint8_t opcode : {uint8_t(0x01),uint8_t(0x03),uint8_t(0x29),uint8_t(0x2b),
                               uint8_t(0x31),uint8_t(0x33),uint8_t(0x39),uint8_t(0x3b)}) {
            ia64::Memory mem(512, false);
            std::vector<uint8_t> code;
            if (width == 64) code.push_back(0x48);
            code.push_back(opcode); code.push_back(0x03); // RAX and [RBX]
            mem.loadBuffer(0, code);
            ia64::AMD64ISAPlugin cpu;
            auto& s = cpu.amd64State();
            s.setRegister(0, 5); s.setRegister(3, 256);
            mem.write<uint64_t>(256, 7);
            s.setRFLAGS(0x12);
            step(cpu, mem);
            const bool rmDest = (opcode & 2) == 0;
            const unsigned family = opcode & 0xf8;
            const uint64_t result = family == 0 ? 12 : family == 0x30 ? 2 :
                (rmDest ? 2 : (width == 32 ? 0xfffffffeULL : ~1ULL));
            const bool cmp = family == 0x38;
            check(s.getRegister(0) == (!rmDest && !cmp ? result : 5) &&
                  mem.read<uint64_t>(256) == (rmDest && !cmp ? result : 7), "arithmetic operands");
            const uint64_t mask = ia64::AMD64State::kRflagsStatusMask & (family == 0x30 ? ~0x10ULL : ~0ULL);
            const uint64_t expected = family == 0 ? 4 : family == 0x30 ? 0 : rmDest ? 0 : 0x91;
            check((s.getRFLAGS() & mask) == expected, "arithmetic status flags");
        }
    }
    for (uint64_t pc : {uint64_t(64), uint64_t(200)}) {
        ia64::Memory mem(512, false);
        // RIP is after the immediate, eleven bytes after the instruction start.
        const uint64_t target = 128;
        const uint32_t disp = static_cast<uint32_t>(target - (pc + 11));
        std::vector<uint8_t> code = {0x48,0xc7,0x05};
        for (unsigned i = 0; i < 4; ++i) code.push_back(static_cast<uint8_t>(disp >> (8 * i)));
        code.insert(code.end(), {0xff,0xff,0xff,0xff});
        mem.loadBuffer(pc, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.setPC(pc); step(cpu, mem);
        check(mem.read<uint64_t>(target) == ~0ULL && cpu.getPC() == pc + 11, "RIP immediate base");
    }
    {
        ia64::Memory mem(8, false);
        const std::vector<uint8_t> code = {0x8d,0x03}; // lea eax,[rbx]
        mem.loadBuffer(0, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.amd64State().setRegister(0, ~0ULL);
        cpu.amd64State().setRegister(3, 0x123456789abcdef0ULL);
        step(cpu, mem);
        check(cpu.amd64State().getRegister(0) == 0x9abcdef0, "LEA dword zero extension");
    }
#if GUIDE_XOS_AMD64_PHASE2_NATIVE
    {
        const std::string checked = GUIDE_XOS_AMD64_PHASE2_CHECKED;
        std::ifstream fixture(checked.substr(0, checked.find_last_of("/\\") + 1) +
                              "amd64_phase2_rip.bin", std::ios::binary);
        check(static_cast<bool>(fixture), "RIP fixture missing");
        const std::vector<uint8_t> code((std::istreambuf_iterator<char>(fixture)), {});
        check(code.size() == 32, "RIP fixture size");
        ia64::Memory mem(256, false);
        mem.loadBuffer(64, code);
        ia64::AMD64ISAPlugin cpu;
        cpu.setPC(64);
        step(cpu, mem); step(cpu, mem); step(cpu, mem);
        check(mem.read<uint64_t>(88) == ~0ULL && cpu.amd64State().getRegister(0) == 0xffffffffULL &&
              cpu.amd64State().getRegister(3) == 88 && cpu.getPC() == 88, "assembled RIP fixture");
    }
#endif
}

void testProductionFixture() {
#if GUIDE_XOS_AMD64_PHASE2_NATIVE
    std::ifstream binary(GUIDE_XOS_AMD64_PHASE2_BIN, std::ios::binary);
    check(static_cast<bool>(binary), "phase 2 fixture missing");
    const std::vector<uint8_t> code((std::istreambuf_iterator<char>(binary)), {});
    std::ifstream checked(GUIDE_XOS_AMD64_PHASE2_CHECKED, std::ios::binary);
    check(static_cast<bool>(checked), "checked phase 2 fixture missing");
    const std::vector<uint8_t> checkedCode((std::istreambuf_iterator<char>(checked)), {});
    check(code == checkedCode, "phase 2 NASM output differs from checked fixture");
    check(code.size() > 9 && code[code.size() - 9] == 0xc3, "phase 2 fixture boundary");
    std::array<uint8_t, 128> initial;
    initial.fill(0xa5);
    const std::array<uint64_t, 3> inputs = {0x123456789abcdef0ULL, 0x8000000000000001ULL, 0xfedcba9876543210ULL};
    for (size_t i = 0; i < inputs.size(); ++i)
        for (size_t b = 0; b < 8; ++b) initial[i * 8 + b] = static_cast<uint8_t>(inputs[i] >> (8 * b));
    auto nativeMemory = initial;
    std::array<uint64_t, 17> native{};
    amd64_phase2_run(native.data(), nativeMemory.data());

    ia64::VirtualMachine vm(65536, 1, "AMD64"), restored(65536, 1, "AMD64");
    check(vm.init() && restored.init(), "VM initialization");
    check(vm.loadProgram(code.data(), code.size(), 0x1000), "fixture load");
    vm.getMemory().Write(0x2000, initial.data(), initial.size());
    vm.setEntryPoint(0x1000);
    auto* context = vm.getCPUContext(0);
    auto* cpu = dynamic_cast<ia64::AMD64ISAPlugin*>(context->isaPlugin.get());
    check(cpu != nullptr, "production AMD64 plugin");
    cpu->amd64State().setRegister(7, 0x2000);
    // 26 instructions complete the three output stores, immediately before RMW.
    for (size_t i = 0; i < 26; ++i) check(vm.stepCPU(0), "fixture failed before checkpoint");
    const auto checkpoint = vm.createSnapshot();
    check(checkpoint.memory.data[0x2040] != 0xa5 && cpu->getPC() == 0x1083, "checkpoint location");
    for (size_t i = 0; i < 5; ++i) check(vm.stepCPU(0), "fixture failed after checkpoint");
    check(cpu->getPC() == 0x1000 + code.size() - 9 && context->instructionsExecuted == 31,
          "fixture retirement count or RIP");
    std::array<uint8_t, 128> actual{};
    vm.getMemory().Read(0x2000, actual.data(), actual.size());
    check(actual == nativeMemory, "native memory or sentinel mismatch");
    for (size_t i = 0; i < actual.size(); ++i)
        if (i < 64 || i >= 88) check(actual[i] == initial[i], "input or sentinel modified");
    const uint64_t constant = 0x1122334455667788ULL;
    const std::array<uint64_t, 3> expected = {inputs[0] + constant + constant,
        inputs[1] - constant - constant, inputs[2]}; // XOR twice.
    for (size_t i = 0; i < expected.size(); ++i) {
        uint64_t value = 0;
        for (size_t b = 0; b < 8; ++b) value |= uint64_t(actual[64 + i * 8 + b]) << (8 * b);
        check(value == expected[i], "output element mismatch");
    }
    for (size_t r = 0; r < 16; ++r) {
        if (r == 4) continue; // Native stack belongs to the wrapper.
        uint64_t guest = cpu->amd64State().getRegister(r);
        if (r == 7 || r == 12) guest = reinterpret_cast<uint64_t>(nativeMemory.data()) + (guest - 0x2000);
        check(guest == native[r], "native register mismatch " + std::to_string(r));
    }
    check((cpu->amd64State().getRFLAGS() & ia64::AMD64State::kRflagsStatusMask) ==
          (native[16] & ia64::AMD64State::kRflagsStatusMask), "native flags mismatch");
    const auto final = vm.createSnapshot();
    check(restored.restoreSnapshot(checkpoint), "separate VM restore failed");
    check(restored.run(5) == 5, "restored execution failed");
    const auto continued = restored.createSnapshot();
    check(final.memory.data == continued.memory.data &&
          final.cpus[0].runtime.pluginState == continued.cpus[0].runtime.pluginState &&
          final.cpus[0].instructionsExecuted == continued.cpus[0].instructionsExecuted &&
          final.cyclesExecuted == continued.cyclesExecuted, "memory-backed continuation mismatch");
    std::cout << "  Native/production fixture: 31 retired, memory and snapshot agree, RFLAGS-status=0x"
              << std::hex << (native[16] & ia64::AMD64State::kRflagsStatusMask) << std::dec << '\n';
#else
    throw std::runtime_error("Win64 native phase 2 reference unavailable");
#endif
}
} // namespace

void runAMD64MemoryTests() {
    testAddressFixture();
    testMemorySemantics();
    testFailuresAndPages();
    testArithmeticAndRip();
    testProductionFixture();
}
