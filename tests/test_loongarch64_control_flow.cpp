#include "VirtualMachine.h"
#include "VMSnapshotManager.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

size_t checks = 0;
size_t failures = 0;

void check(bool condition, const std::string& message) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

std::vector<uint8_t> loadBytes(const char* path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error(std::string("cannot open fixture: ") + path);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

uint32_t wordAt(const std::vector<uint8_t>& bytes, size_t index) {
    const size_t offset = index * 4;
    if (offset + 4 > bytes.size()) throw std::out_of_range("instruction index outside fixture");
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

std::array<uint8_t, 4> toBytes(uint32_t word) {
    return {{static_cast<uint8_t>(word), static_cast<uint8_t>(word >> 8),
             static_cast<uint8_t>(word >> 16), static_cast<uint8_t>(word >> 24)}};
}

loongarch64::ISAPlugin& plugin(ia64::VirtualMachine& vm) {
    auto* cpu = dynamic_cast<ia64::CPU*>(vm.getActiveCPU());
    if (!cpu) throw std::runtime_error("VM did not provide production CPU adapter");
    auto* isa = dynamic_cast<loongarch64::ISAPlugin*>(cpu->getISAPlugin());
    if (!isa) throw std::runtime_error("VM did not select LA64 plugin");
    return *isa;
}

void prepare(ia64::VirtualMachine& vm, const std::vector<uint8_t>& bytes) {
    check(vm.init(), "production LA64 VM initializes");
    check(vm.loadProgram(bytes.data(), bytes.size(), 0x10000), "control-flow fixture loads at 0x10000");
    vm.setEntryPoint(0x10000);
    vm.writeGR(13, 0x100d0); // Independently assembled cf_indirect_function symbol.
}

struct Event {
    uint64_t pc;
    uint32_t instruction;
    bool operator==(const Event& rhs) const {
        return pc == rhs.pc && instruction == rhs.instruction;
    }
};

struct SparseFetchMemory final : ia64::IMemory {
    std::array<uint8_t, 4> bytes{};
    void Read(uint64_t, uint8_t* destination, size_t size) const override {
        if (size > bytes.size()) throw std::out_of_range("sparse fetch exceeds one instruction");
        std::copy_n(bytes.data(), size, destination);
    }
    void Write(uint64_t, const uint8_t*, size_t) override {}
    void loadBuffer(uint64_t, const uint8_t* source, size_t size) override {
        if (size > bytes.size()) throw std::out_of_range("sparse write exceeds one instruction");
        std::copy_n(source, size, bytes.data());
    }
    void loadBuffer(uint64_t address, const std::vector<uint8_t>& source) override {
        loadBuffer(address, source.data(), source.size());
    }
    size_t GetTotalSize() const override { return std::numeric_limits<size_t>::max(); }
    void Clear() override { bytes.fill(0); }
    const uint8_t* GetRawData() const override { return bytes.data(); }
};

bool samePageTable(const std::map<uint64_t, ia64::PageEntry>& left,
                   const std::map<uint64_t, ia64::PageEntry>& right) {
    if (left.size() != right.size()) return false;
    auto a = left.begin();
    auto b = right.begin();
    for (; a != left.end(); ++a, ++b) {
        if (a->first != b->first || a->second.physicalAddress != b->second.physicalAddress ||
            a->second.permissions != b->second.permissions || a->second.present != b->second.present ||
            a->second.accessed != b->second.accessed || a->second.dirty != b->second.dirty) return false;
    }
    return true;
}

std::vector<Event> runToCompletion(ia64::VirtualMachine& vm, size_t budget = 2048) {
    std::vector<Event> trace;
    for (size_t step = 0; step < budget && vm.getIP() != 0x100d8; ++step) {
        const uint64_t pc = vm.getIP();
        std::array<uint8_t, 4> bytes{};
        vm.getMemory().Read(pc, bytes.data(), bytes.size());
        const uint32_t instruction = static_cast<uint32_t>(bytes[0]) |
            (static_cast<uint32_t>(bytes[1]) << 8) |
            (static_cast<uint32_t>(bytes[2]) << 16) |
            (static_cast<uint32_t>(bytes[3]) << 24);
        if (!vm.step()) throw std::runtime_error("production VM step failed at PC " + std::to_string(pc));
        trace.push_back({pc, instruction});
    }
    if (vm.getIP() != 0x100d8) throw std::runtime_error("control-flow program exceeded instruction budget");
    return trace;
}

std::vector<uint64_t> registers(const ia64::VirtualMachine& vm) {
    std::vector<uint64_t> result;
    for (size_t i = 0; i < loongarch64::kGeneralRegisterCount; ++i) result.push_back(vm.readGR(i));
    return result;
}

void testIndependentDecoder(const std::vector<uint8_t>& bounds) {
    constexpr std::array<loongarch64::InstructionId, 16> ids{{
        loongarch64::InstructionId::B, loongarch64::InstructionId::B,
        loongarch64::InstructionId::B, loongarch64::InstructionId::B,
        loongarch64::InstructionId::BL, loongarch64::InstructionId::BL,
        loongarch64::InstructionId::B,
        loongarch64::InstructionId::BEQZ, loongarch64::InstructionId::BNEZ,
        loongarch64::InstructionId::BEQZ, loongarch64::InstructionId::BEQ,
        loongarch64::InstructionId::BNE, loongarch64::InstructionId::BEQ,
        loongarch64::InstructionId::JIRL, loongarch64::InstructionId::JIRL,
        loongarch64::InstructionId::JIRL
    }};
    constexpr std::array<int64_t, 16> offsets{{
        0x7fffffc, -0x8000000, 0, 4, 0x7fffffc, -0x8000000, 0x1000,
        0x3ffffc, -0x400000, 0,
        0x1fffc, -0x20000, 0, 131068, -131072, 0
    }};
    check(bounds.size() == ids.size() * 4, "GNU assembled offset-boundary fixture has 16 instructions");
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto decoded = loongarch64::decodeInstruction(wordAt(bounds, i));
        check(decoded.classification == loongarch64::DecodeClass::Supported,
              "independent branch boundary encoding is supported at index " + std::to_string(i));
        check(decoded.instruction.id == ids[i],
              "independent branch boundary instruction identity at index " + std::to_string(i));
        check(decoded.instruction.immediate == offsets[i],
              "independent split/scaled displacement at index " + std::to_string(i));
    }
    check(loongarch64::decodeInstruction(wordAt(bounds, 7)).instruction.rj == 31,
          "BEQZ decoder preserves the maximum source register index");
    check(loongarch64::decodeInstruction(wordAt(bounds, 8)).instruction.rj == 0,
          "BNEZ decoder preserves r0 source index");
    check(loongarch64::decodeInstruction(wordAt(bounds, 10)).instruction.rj == 31 &&
              loongarch64::decodeInstruction(wordAt(bounds, 10)).instruction.rd == 0,
          "conditional branch decodes both register-index boundaries");
    check(loongarch64::decodeInstruction(wordAt(bounds, 15)).instruction.rd == 1 &&
              loongarch64::decodeInstruction(wordAt(bounds, 15)).instruction.rj == 1,
          "JIRL decoder supports source/destination alias");
    check(loongarch64::decodeInstruction(0x48000000u).classification !=
              loongarch64::DecodeClass::Supported,
          "nearby unimplemented BCNEZ/BCEQZ opcode family is not accidentally treated as a supported branch");
}

loongarch64::StepResult stepFixtureWord(ia64::Memory& memory,
                                        loongarch64::ISAPlugin& cpu,
                                        uint32_t word,
                                        uint64_t pc) {
    const auto bytes = toBytes(word);
    memory.loadBuffer(0x10000, bytes.data(), bytes.size());
    cpu.la64State().setPC(pc);
    return cpu.stepDetailed(memory);
}

void testBranchSemantics(const std::vector<uint8_t>& program,
                         const std::vector<uint8_t>& bounds) {
    ia64::Memory memory(0x30000, false);
    memory.loadBuffer(0x10000, program);
    loongarch64::ISAPlugin cpu;

    auto result = stepFixtureWord(memory, cpu, wordAt(bounds, 2), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10000,
          "B zero displacement targets current PC and retires once");
    check(cpu.retiredInstructions() == 1, "taken zero-offset B retires exactly once");
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 3), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10004,
          "B positive displacement is relative to current PC");

    cpu.la64State().writeGR(5, 0x8000000000000000ULL);
    cpu.la64State().writeGR(6, 0x7fffffffffffffffULL);
    result = stepFixtureWord(memory, cpu, wordAt(program, 5), 0x10014);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x1000c,
          "BLT compares full-width signed extrema and takes backward branch");
    cpu.la64State().writeGR(5, 0x0000000100000000ULL);
    cpu.la64State().writeGR(6, 0);
    result = stepFixtureWord(memory, cpu, wordAt(program, 5), 0x10014);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10018,
          "BLT sees upper 32-bit difference and leaves branch untaken");

    cpu.la64State().writeGR(11, 0x7fffffffffffffffULL);
    cpu.la64State().writeGR(12, 0x8000000000000000ULL);
    result = stepFixtureWord(memory, cpu, wordAt(program, 21), 0x10054);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() != 0x10058,
          "BGE takes for signed maximum compared with signed minimum");
    cpu.la64State().writeGR(11, 0x8000000000000000ULL);
    cpu.la64State().writeGR(12, 0x7fffffffffffffffULL);
    result = stepFixtureWord(memory, cpu, wordAt(program, 21), 0x10054);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10058,
          "BGE leaves branch untaken for signed minimum compared with signed maximum");

    cpu.la64State().writeGR(11, 0xffffffffffffffffULL);
    cpu.la64State().writeGR(12, 1);
    result = stepFixtureWord(memory, cpu, wordAt(program, 22), 0x10058);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x1005c,
          "BLTU uses unsigned comparison when signed and unsigned ordering differ");
    cpu.la64State().writeGR(11, 0);
    result = stepFixtureWord(memory, cpu, wordAt(program, 22), 0x10058);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() != 0x1005c,
          "BLTU takes when unsigned left operand is smaller");
    cpu.la64State().writeGR(11, 0xffffffffffffffffULL);
    cpu.la64State().writeGR(12, 1);
    result = stepFixtureWord(memory, cpu, wordAt(program, 23), 0x1005c);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() != 0x10060,
          "BGEU takes unsigned comparison opposite to signed ordering");
    cpu.la64State().writeGR(11, 0);
    result = stepFixtureWord(memory, cpu, wordAt(program, 23), 0x1005c);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10060,
          "BGEU advances when unsigned left operand is smaller");

    cpu.la64State().writeGR(31, 0);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 10), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10000 + 0x1fffc,
          "BEQ with r0 operand takes at assembled positive boundary displacement");
    cpu.la64State().writeGR(31, 1);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 10), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10004,
          "BEQ untaken path advances by four bytes");
    cpu.la64State().writeGR(31, 1);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 11), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.getPC() == (uint64_t{0x10000} - uint64_t{0x20000}),
          "BNE takes backward displacement and wraps in architectural PC width");
    cpu.la64State().writeGR(31, 0);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 11), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10004,
          "BNE equal operands follow sequential path");

    cpu.la64State().writeGR(20, 0);
    result = stepFixtureWord(memory, cpu, wordAt(program, 11), 0x1002c);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() != 0x10030,
          "BEQZ takes when its 64-bit source is zero");
    cpu.la64State().writeGR(20, 1);
    result = stepFixtureWord(memory, cpu, wordAt(program, 11), 0x1002c);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10030,
          "BEQZ advances when its source is nonzero");
    result = stepFixtureWord(memory, cpu, wordAt(program, 13), 0x10034);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() != 0x10038,
          "BNEZ takes when its source is nonzero");
    cpu.la64State().writeGR(20, 0);
    result = stepFixtureWord(memory, cpu, wordAt(program, 13), 0x10034);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x10038,
          "BNEZ advances when its source is zero");

    cpu.la64State().writeGR(1, 0x80);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 15), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 0x80 &&
              cpu.la64State().readGR(1) == 0x10004,
          "JIRL rd=rj computes target from original source before writing link");
    cpu.la64State().writeGR(31, 0x180);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 14), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired &&
              cpu.getPC() == (uint64_t{0x180} - uint64_t{0x20000}) &&
              cpu.la64State().readGR(0) == 0,
          "JIRL rd=r0 branches without link-register modification");
    cpu.la64State().writeGR(0, 9);
    result = stepFixtureWord(memory, cpu, wordAt(bounds, 13), 0x10000);
    check(result.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 131068 &&
              cpu.la64State().readGR(31) == 0x10004 && cpu.la64State().readGR(0) == 0,
          "JIRL uses r0 as zero base, writes link, and honors positive boundary offset");

    SparseFetchMemory sparse;
    loongarch64::ISAPlugin wrappingCPU;
    const auto largeForwardBranch = toBytes(wordAt(bounds, 0));
    sparse.loadBuffer(0, largeForwardBranch.data(), largeForwardBranch.size());
    const uint64_t highPC = std::numeric_limits<uint64_t>::max() - 7;
    wrappingCPU.setPC(highPC);
    result = wrappingCPU.stepDetailed(sparse);
    const uint64_t wrappedTarget = highPC + static_cast<uint64_t>(0x7fffffcULL);
    check(result.disposition == loongarch64::StepDisposition::Retired && wrappingCPU.getPC() == wrappedTarget,
          "B target arithmetic wraps modulo the 64-bit PC width near the upper address boundary");
}

void testFetchProtection() {
    ia64::Memory memory(8192, true);
    const auto addi = toBytes(0x02800021u); // independently harmless ADDI.W encoding
    memory.loadBuffer(0, addi.data(), addi.size());
    memory.GetMMU().SetPagePermissions(0, ia64::PermissionFlags::READ_WRITE);
    const auto denied = loongarch64::fetchInstruction(memory, 0);
    check(!denied.success && denied.fault->kind ==
              loongarch64::FaultKind::InstructionFetchExecutePermissionDenied,
          "instruction fetch rejects a mapped page without execute permission");
    memory.GetMMU().SetPagePermissions(0, ia64::PermissionFlags::READ_EXECUTE);
    check(loongarch64::fetchInstruction(memory, 0).success,
          "instruction fetch succeeds from explicitly executable page");

    // A direct branch may retire to an NX page; the following fetch faults at
    // the destination and does not retroactively fault the branch instruction.
    ia64::Memory branchMemory(8192, true);
    const auto branch = toBytes(wordAt(loadBytes(LA64_BRANCH_BOUNDS_FIXTURE_BIN_PATH), 6));
    branchMemory.loadBuffer(0, branch.data(), branch.size());
    branchMemory.GetMMU().SetPagePermissions(0, ia64::PermissionFlags::READ_EXECUTE);
    branchMemory.GetMMU().SetPagePermissions(4096, ia64::PermissionFlags::READ_WRITE);
    loongarch64::ISAPlugin cpu;
    auto step = cpu.stepDetailed(branchMemory);
    check(step.disposition == loongarch64::StepDisposition::Retired && cpu.getPC() == 4096 &&
              cpu.retiredInstructions() == 1,
          "taken branch retires to a non-executable destination without early target validation");
    step = cpu.stepDetailed(branchMemory);
    check(step.disposition == loongarch64::StepDisposition::Fault && cpu.getPC() == 4096 &&
              cpu.retiredInstructions() == 1 && cpu.lastFault()->kind ==
                  loongarch64::FaultKind::InstructionFetchExecutePermissionDenied,
          "subsequent NX destination fetch faults without PC advance or retirement");

    ia64::Memory misalignedMemory(4096, false);
    const auto aliasJirl = toBytes(0x4c000021u); // GNU assembled JIRL r1,r1,0 from the boundary fixture.
    misalignedMemory.loadBuffer(0, aliasJirl.data(), aliasJirl.size());
    loongarch64::ISAPlugin misalignedCPU;
    misalignedCPU.la64State().writeGR(1, 0x81);
    step = misalignedCPU.stepDetailed(misalignedMemory);
    check(step.disposition == loongarch64::StepDisposition::Retired && misalignedCPU.getPC() == 0x81 &&
              misalignedCPU.retiredInstructions() == 1,
          "misaligned JIRL target does not early-fault or mask target bits");
    step = misalignedCPU.stepDetailed(misalignedMemory);
    check(step.disposition == loongarch64::StepDisposition::Fault && misalignedCPU.getPC() == 0x81 &&
              misalignedCPU.retiredInstructions() == 1 && misalignedCPU.lastFault()->kind ==
                  loongarch64::FaultKind::MisalignedInstructionAddress,
          "misaligned JIRL target faults on the subsequent instruction fetch");

    ia64::Memory compatibilityMemory(4096, false);
    compatibilityMemory.loadBuffer(0, addi.data(), addi.size());
    check(loongarch64::fetchInstruction(compatibilityMemory, 0).success,
          "MMU-disabled legacy memory retains unrestricted instruction fetch behavior");
}

void testVMExecutionAndSnapshots(const std::vector<uint8_t>& program) {
    constexpr uint64_t kEntry = 0x10000;
    constexpr uint64_t kCompletion = 0x100d8;
    const std::array<std::pair<const char*, uint64_t>, 6> boundaries{{
        {"entry", kEntry}, {"conditional", 0x1002c}, {"loop", 0x1000c},
        {"after_direct_call", 0x10070}, {"before_return", 0x100cc}, {"before_completion", 0x1009c}
    }};

    ia64::VirtualMachine full(1024 * 1024, 1, "LA64");
    prepare(full, program);
    {
        std::ofstream initial(std::filesystem::path(LA64_PHASE2_EVIDENCE_DIR) /
                                  "vm-control-flow-initial-state.txt",
                              std::ios::trunc);
        check(initial.good(), "VM initial state opens in the phase evidence directory");
        initial << "architecture=LA64\npc=" << std::hex << full.getIP() << std::dec << "\nretired=0\n";
        for (size_t i = 0; i < loongarch64::kGeneralRegisterCount; ++i) {
            initial << "r" << i << "=0x" << std::hex << full.readGR(i) << std::dec << '\n';
        }
    }
    std::vector<Event> fullTrace = runToCompletion(full);
    const std::vector<uint64_t> finalRegisters = registers(full);
    const uint64_t totalRetired = plugin(full).retiredInstructions();
    check(full.getIP() == kCompletion, "production control-flow program reaches host completion boundary");
    check(full.readGR(0) == 0 && full.readGR(4) == 5050,
          "counted backward loop computes sum 1 through 100 and preserves r0");
    check(full.readGR(1) == 0x10070 && full.readGR(14) == 0x10074,
          "BL and indirect JIRL preserve exact return addresses");
    check(full.readGR(9) == 7 && full.readGR(15) == 1 && full.readGR(24) == 0,
          "direct/indirect functions run and all poison paths remain untouched");
    check(fullTrace.size() == totalRetired && totalRetired < 2048,
          "bounded production trace matches architectural retirement count");
    std::cout << "Control-flow body retired instructions: " << totalRetired << '\n';
    {
        const std::filesystem::path evidence(LA64_PHASE2_EVIDENCE_DIR);
        std::ofstream trace(evidence / "vm-control-flow-trace.tsv", std::ios::trunc);
        std::ofstream state(evidence / "vm-control-flow-final-state.txt", std::ios::trunc);
        check(trace.good() && state.good(), "VM trace and final state open in the phase evidence directory");
        if (trace.good()) {
            trace << "step\tpc\tinstruction\tnext_pc\n";
            for (size_t i = 0; i < fullTrace.size(); ++i) {
                const uint64_t nextPC = i + 1 < fullTrace.size() ? fullTrace[i + 1].pc : kCompletion;
                trace << std::dec << i << '\t' << std::hex << fullTrace[i].pc << '\t'
                      << fullTrace[i].instruction << '\t' << nextPC << '\n';
            }
        }
        if (state.good()) {
            state << "architecture=LA64\npc=" << std::hex << full.getIP() << std::dec
                  << "\nretired=" << totalRetired << '\n';
            for (size_t i = 0; i < finalRegisters.size(); ++i) {
                state << "r" << i << "=0x" << std::hex << finalRegisters[i] << std::dec << '\n';
            }
        }
    }
    check(full.getCyclesExecuted() == totalRetired,
          "VM cycle counter matches successful LA64 instruction retirements");
    check(totalRetired == 331, "control-flow fixture has its qualified exact 331-instruction retirement count");
    const std::array<uint64_t, 32> expectedRegisters{{
        0, 0x10070, 0, 0, 5050, 101, 101, 0, 1, 7, 0,
        0xffffffffffffffffULL, 1, 0x100d0, 0x10074, 1, 1,
        0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
    }};
    for (size_t i = 0; i < finalRegisters.size(); ++i) {
        check(full.readGR(i) == expectedRegisters[i],
              "production fixture final GPR r" + std::to_string(i) + " matches expected value");
    }

    size_t poisonCount = 0;
    for (const Event& event : fullTrace) {
        if (event.pc == 0x10020 || event.pc == 0x10030 || event.pc == 0x10040 ||
            event.pc == 0x10050 || event.pc == 0x10060 || event.pc == 0x10068 ||
            (event.pc >= 0x100a0 && event.pc < 0x100c0)) {
            ++poisonCount;
            std::cerr << "POISON PATH PC=0x" << std::hex << event.pc << " insn=0x"
                      << event.instruction << std::dec << '\n';
        }
        check(loongarch64::decodeInstruction(event.instruction).classification ==
                  loongarch64::DecodeClass::Supported,
              "every dynamically executed program instruction is supported");
    }
    check(poisonCount == 0, "conditional and unconditional branches skip every poison path");
    for (loongarch64::InstructionId id : {
             loongarch64::InstructionId::B, loongarch64::InstructionId::BL,
             loongarch64::InstructionId::JIRL, loongarch64::InstructionId::BEQ,
             loongarch64::InstructionId::BNE, loongarch64::InstructionId::BLT,
             loongarch64::InstructionId::BGE, loongarch64::InstructionId::BLTU,
             loongarch64::InstructionId::BGEU, loongarch64::InstructionId::BEQZ,
             loongarch64::InstructionId::BNEZ}) {
        bool seen = false;
        for (const Event& event : fullTrace) {
            if (loongarch64::decodeInstruction(event.instruction).instruction.id == id) seen = true;
        }
        check(seen, std::string("dynamic production fixture executes ") +
                        loongarch64::instructionName(id));
    }

    for (const auto& [name, boundary] : boundaries) {
        ia64::VirtualMachine source(1024 * 1024, 1, "LA64");
        prepare(source, program);
        auto& sourceMemory = dynamic_cast<ia64::Memory&>(source.getMemory());
        sourceMemory.GetMMU().SetPagePermissions(0x18000, ia64::PermissionFlags::READ_WRITE);
        const uint8_t snapshotData = 0x5a;
        sourceMemory.Write(0x18000, &snapshotData, 1);
        size_t loopVisits = 0;
        size_t prefixSteps = 0;
        const size_t cap = 2048;
        while (source.getIP() != boundary || (std::string(name) == "loop" && ++loopVisits < 50)) {
            if (source.getIP() == boundary && std::string(name) != "loop") break;
            if (prefixSteps++ >= cap || !source.step()) throw std::runtime_error("failed reaching snapshot boundary");
        }
        if (std::string(name) == "loop") check(loopVisits == 50 && source.getIP() == boundary,
                                                "loop snapshot is captured on its 50th backward-loop visit");
        const ia64::VMStateSnapshot saved = source.captureVMSnapshot();
        const uint64_t savedRetired = plugin(source).retiredInstructions();
        check(saved.architecture == "LA64" && saved.cpus.size() == 1 &&
                  !saved.cpus[0].isaState.empty(),
              std::string(name) + " snapshot preserves LA64 architecture and plugin state");

        std::vector<Event> expectedTail = runToCompletion(source);
        const std::vector<uint64_t> expectedFinalRegs = registers(source);
        const uint64_t expectedRetired = plugin(source).retiredInstructions();
        const auto expectedMemory = dynamic_cast<const ia64::Memory&>(source.getMemory()).CreateSnapshot();

        // Corrupt the original after checkpoint creation and after its expected
        // continuation. The restored VM must still use the captured CPU and RAM.
        source.writeGR(4, 0xdeadbeef);
        const std::array<uint8_t, 4> scribble{{0xde, 0xad, 0xbe, 0xef}};
        source.getMemory().Write(kEntry, scribble.data(), scribble.size());

        ia64::VirtualMachine replay(1024 * 1024, 1, "LA64");
        prepare(replay, program);
        check(replay.restoreVMSnapshot(saved), std::string(name) + " VM snapshot restores into a fresh VM");
        check(replay.getIP() == boundary, std::string(name) + " restore resumes at captured PC");
        std::vector<Event> replayTail = runToCompletion(replay);
        check(replayTail == expectedTail, std::string(name) + " remaining instruction sequence replays exactly");
        check(replayTail.size() == expectedRetired - savedRetired,
              std::string(name) + " replay executes the exact remaining retirement count");
        check(registers(replay) == expectedFinalRegs && plugin(replay).retiredInstructions() == expectedRetired,
              std::string(name) + " replay produces identical final GPRs and retirement count");
        const auto replayMemory = dynamic_cast<const ia64::Memory&>(replay.getMemory()).CreateSnapshot();
        check(replayMemory.data == expectedMemory.data &&
                  samePageTable(replayMemory.pageTable, expectedMemory.pageTable) &&
                  replayMemory.mmuEnabled == expectedMemory.mmuEnabled,
              std::string(name) + " replay produces identical guest memory and permissions");
        check(replay.getIP() == kCompletion, std::string(name) + " replay stops at the same completion boundary");
    }

    // Test malformed and incompatible in-memory snapshot rejection before any
    // live state or RAM changes.
    ia64::VirtualMachine target(1024 * 1024, 1, "LA64");
    prepare(target, program);
    auto& targetMemory = dynamic_cast<ia64::Memory&>(target.getMemory());
    targetMemory.GetMMU().SetPagePermissions(0x18000, ia64::PermissionFlags::READ_WRITE);
    const uint8_t checkpointData = 0x5a;
    targetMemory.Write(0x18000, &checkpointData, 1);
    target.writeGR(7, 0x7777);
    const uint64_t beforeIP = target.getIP();
    const auto beforeCPU = plugin(target).serialize_state();
    const ia64::MemorySnapshot beforeMemory = targetMemory.CreateSnapshot();
    auto incompatible = target.captureVMSnapshot();
    incompatible.architecture = "IA-64";
    check(!target.restoreVMSnapshot(incompatible), "architecture-mismatched VM snapshot is rejected");
    auto malformed = target.captureVMSnapshot();
    malformed.cpus[0].isaState[0] ^= 0xff;
    check(!target.restoreVMSnapshot(malformed), "malformed plugin state is rejected transactionally");
    malformed = target.captureVMSnapshot();
    malformed.memoryState.pageTable.at(0x10000).permissions = static_cast<ia64::PermissionFlags>(0x80);
    check(!target.restoreVMSnapshot(malformed), "invalid memory permissions are rejected transactionally");
    check(target.getIP() == beforeIP && plugin(target).serialize_state() == beforeCPU && target.readGR(7) == 0x7777,
          "rejected snapshots leave architectural CPU state unchanged");
    const ia64::MemorySnapshot afterRejectedMemory = targetMemory.CreateSnapshot();
    check(afterRejectedMemory.data == beforeMemory.data &&
              samePageTable(afterRejectedMemory.pageTable, beforeMemory.pageTable),
          "rejected snapshots leave guest RAM and page permissions unchanged");

    ia64::VMSnapshotManager manager;
    const std::string managerId = manager.createFullSnapshot(target, "LA64 full snapshot");
    target.writeGR(7, 0x8888);
    check(manager.restoreSnapshot(target, managerId) && target.readGR(7) == 0x7777,
          "VMSnapshotManager full snapshot restores generic LA64 VM state");

    const std::filesystem::path checkpointPath =
        std::filesystem::path(LA64_PHASE2_EVIDENCE_DIR) / "control-flow-generic.vmckpt";
    std::string checkpointError;
    check(target.writeDiagnosticCheckpoint(checkpointPath.string(), "loongarch2-control-flow", &checkpointError),
          "generic on-disk LA64 checkpoint writes: " + checkpointError);
    target.writeGR(7, 0x9999);
    const std::array<uint8_t, 4> dataBefore{{0x11, 0x22, 0x33, 0x44}};
    target.getMemory().Write(0x18000, dataBefore.data(), dataBefore.size());
    checkpointError.clear();
    check(target.readDiagnosticCheckpoint(checkpointPath.string(), "loongarch2-control-flow", &checkpointError),
          "generic on-disk LA64 checkpoint restores: " + checkpointError);
    check(target.readGR(7) == 0x7777,
          "disk checkpoint restores CPU state through architecture plugin interface");
    uint8_t restoredData = 0xff;
    target.getMemory().Read(0x18000, &restoredData, 1);
    const auto* restoredPage = targetMemory.GetMMU().GetPageEntry(0x18000);
    check(restoredData == checkpointData && restoredPage != nullptr &&
              restoredPage->permissions == ia64::PermissionFlags::READ_WRITE,
          "disk checkpoint restores guest data and non-executable page permissions");

    const auto validBytes = [&] {
        std::ifstream input(checkpointPath, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }();
    target.writeGR(7, 0x9999);
    const std::array<uint8_t, 4> rejectSentinel{{0xa5, 0xa5, 0xa5, 0xa5}};
    target.getMemory().Write(0x18000, rejectSentinel.data(), rejectSentinel.size());
    const std::vector<uint8_t> beforeRejectedCPU = plugin(target).serialize_state();
    const auto rejectedRestoreIsTransactional = [&](const std::filesystem::path& path,
                                                    const std::string& expectedIdentity,
                                                    const std::string& description) {
        std::string error;
        check(!target.readDiagnosticCheckpoint(path.string(), expectedIdentity, &error), description);
        const std::vector<uint8_t> currentCPU = plugin(target).serialize_state();
        std::array<uint8_t, 4> currentData{};
        target.getMemory().Read(0x18000, currentData.data(), currentData.size());
        check(currentCPU == beforeRejectedCPU && currentData == rejectSentinel && target.readGR(7) == 0x9999,
              description + " leaves LA64 CPU and RAM unchanged");
    };
    rejectedRestoreIsTransactional(checkpointPath, "wrong-guest", "wrong checkpoint guest identity is rejected");

    const std::filesystem::path truncatedPath = checkpointPath.string() + ".truncated";
    {
        std::ofstream output(truncatedPath, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(validBytes.data()),
                     static_cast<std::streamsize>(validBytes.size() - 1));
    }
    rejectedRestoreIsTransactional(truncatedPath, "loongarch2-control-flow",
                                   "truncated generic checkpoint is rejected");

    const std::filesystem::path versionPath = checkpointPath.string() + ".version";
    std::vector<uint8_t> unsupportedVersion = validBytes;
    unsupportedVersion.at(8) = 3;
    unsupportedVersion.at(9) = unsupportedVersion.at(10) = unsupportedVersion.at(11) = 0;
    {
        std::ofstream output(versionPath, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(unsupportedVersion.data()),
                     static_cast<std::streamsize>(unsupportedVersion.size()));
    }
    rejectedRestoreIsTransactional(versionPath, "loongarch2-control-flow",
                                   "incompatible generic checkpoint version is rejected");
}

} // namespace

int main() {
    try {
        const auto program = loadBytes(LA64_CONTROL_FLOW_FIXTURE_BIN_PATH);
        const auto bounds = loadBytes(LA64_BRANCH_BOUNDS_FIXTURE_BIN_PATH);
        testIndependentDecoder(bounds);
        testBranchSemantics(program, bounds);
        testFetchProtection();
        testVMExecutionAndSnapshots(program);
    } catch (const std::exception& error) {
        ++failures;
        std::cerr << "FATAL: " << error.what() << '\n';
    }
    std::cout << "LA64 control-flow qualification checks: " << checks
              << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
