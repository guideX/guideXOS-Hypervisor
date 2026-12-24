#include "VirtualMachine.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Id = loongarch64::InstructionId;
constexpr std::array<Id, 4> operations{{Id::ExtWB, Id::ExtWH, Id::BytepickW, Id::BytepickD}};
constexpr std::array<uint32_t, 4> opcodes{{0x5c00u, 0x5800u, 0x80000u, 0xc0000u}};
uint64_t checks = 0;
uint64_t randomCases = 0;
std::array<uint8_t, 4> little(uint32_t value);

void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}

uint32_t encode(size_t op, unsigned rd, unsigned rj, unsigned rk = 0, unsigned selector = 0) {
    const unsigned selectorShift = op >= 2 ? selector << 15 : 0;
    const unsigned source2 = op >= 2 ? rk << 10 : 0;
    return opcodes.at(op) | selectorShift | source2 | (rj << 5) | rd;
}

uint32_t encodeRR(uint32_t opcode, unsigned rd, unsigned rj, unsigned rk) {
    return opcode | (rk << 10) | (rj << 5) | rd;
}

uint32_t encodeImmediate(uint32_t opcode, unsigned rd, unsigned rj, int immediate) {
    return opcode | ((static_cast<uint32_t>(immediate) & 0xfffu) << 10) | (rj << 5) | rd;
}

uint32_t encodeBranch(uint32_t opcode, unsigned rj, unsigned wordOffset) {
    return opcode | ((wordOffset & 0xffffu) << 10) | (((wordOffset >> 16) & 0x1fu)) | (rj << 5);
}

std::vector<uint8_t> workloadProgram() {
    const std::array<uint32_t, 15> words{{
        0x18000000u | (2048u << 5) | 12u,                 // pcaddi r12, 2048
        encodeImmediate(0x28c00000u, 4, 12, 0),           // ld.d r4, r12, 0
        encode(0, 5, 4),                                  // ext.w.b r5, r4
        encode(1, 6, 4),                                  // ext.w.h r6, r4
        encode(2, 7, 4, 6, 3),                            // bytepick.w r7, r4, r6, 3
        encode(3, 8, 4, 6, 7),                            // bytepick.d r8, r4, r6, 7
        encodeRR(0x00108000u, 9, 5, 6),                   // add.d r9, r5, r6
        encodeRR(0x00158000u, 9, 9, 7),                   // xor r9, r9, r7
        encodeRR(0x00108000u, 9, 9, 8),                   // add.d r9, r9, r8
        encodeImmediate(0x29c00000u, 9, 12, 8),           // st.d r9, r12, 8
        encodeImmediate(0x28c00000u, 10, 12, 8),          // ld.d r10, r12, 8
        encodeBranch(0x40000000u, 5, 3),                  // beqz r5, bad
        encodeImmediate(0x02c00000u, 11, 10, 0),          // addi.d r11, r10, 0
        encodeBranch(0x44000000u, 10, 2),                 // bnez r10, done
        encodeImmediate(0x02c00000u, 11, 0, -1)           // bad: addi.d r11, r0, -1
    }};
    std::vector<uint8_t> result;
    result.reserve(words.size() * 4);
    for (uint32_t word : words) {
        const auto bytes = little(word);
        result.insert(result.end(), bytes.begin(), bytes.end());
    }
    return result;
}

uint64_t nextRandom(uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

uint64_t byteOracle(size_t op, uint64_t rj, uint64_t rk, unsigned selector) {
    const unsigned count = op == 2 ? 4 : 8;
    const unsigned registerBytes = count;
    std::array<uint8_t, 16> joined{};
    // Architectural splice order, from the most significant byte to the least:
    // rk followed by rj. Select from the left, then assemble the selected bytes.
    for (unsigned i = 0; i < registerBytes; ++i) {
        joined[i] = static_cast<uint8_t>(rk >> (8u * (registerBytes - 1u - i)));
        joined[registerBytes + i] = static_cast<uint8_t>(rj >> (8u * (registerBytes - 1u - i)));
    }
    uint64_t result = 0;
    for (unsigned i = 0; i < count; ++i) {
        result = (result << 8) | joined[selector + i];
    }
    if (op == 2 && (result & 0x80000000u) != 0) {
        result |= 0xffffffff00000000ULL;
    }
    return result;
}

uint64_t oracle(size_t op, uint64_t source, uint64_t second, unsigned selector) {
    if (op == 0) {
        const uint8_t value = static_cast<uint8_t>(source);
        return (value & 0x80u) != 0 ? 0xffffffffffffff00ULL | value : value;
    }
    if (op == 1) {
        const uint16_t value = static_cast<uint16_t>(source);
        return (value & 0x8000u) != 0 ? 0xffffffffffff0000ULL | value : value;
    }
    return byteOracle(op, source, second, selector);
}

std::array<uint8_t, 4> little(uint32_t value) {
    return {{static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8),
             static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 24)}};
}

void decoderTests() {
    ia64::Memory memory(0x10000, true);
    loongarch64::ISAPlugin cpu;
    for (size_t op = 0; op < operations.size(); ++op) {
        const unsigned selectorCount = op == 2 ? 4u : op == 3 ? 8u : 1u;
        for (unsigned selector = 0; selector < selectorCount; ++selector) {
            for (unsigned r = 0; r < 32; ++r) {
                for (unsigned field = 0; field < (op < 2 ? 2u : 3u); ++field) {
                    const unsigned rd = field == 0 ? r : 9;
                    const unsigned rj = field == 1 ? r : 10;
                    const unsigned rk = field == 2 ? r : 11;
                    const uint32_t raw = encode(op, rd, rj, rk, selector);
                    const auto decoded = loongarch64::decodeInstruction(raw);
                    check(decoded.classification == loongarch64::DecodeClass::Supported &&
                          decoded.instruction.id == operations[op] &&
                          decoded.instruction.rd == rd && decoded.instruction.rj == rj &&
                          (op < 2 || decoded.instruction.rk == rk) &&
                          (op < 2 || decoded.instruction.immediate == selector),
                          "register and selector decode");
                    const auto bytes = little(raw);
                    memory.loadBuffer(0x1000, bytes.data(), bytes.size());
                    const std::string expected = op < 2
                        ? std::string(op == 0 ? "ext.w.b " : "ext.w.h ") + "r" +
                              std::to_string(rd) + ", r" + std::to_string(rj)
                        : std::string(op == 2 ? "bytepick.w " : "bytepick.d ") + "r" +
                              std::to_string(rd) + ", r" + std::to_string(rj) + ", r" +
                              std::to_string(rk) + ", " + std::to_string(selector);
                    check(cpu.disassemble(memory, 0x1000) == expected, "instruction disassembly");
                }
            }
        }
    }
    // The selector fields have no illegal values: every bit pattern is legal.
    // Mutating fixed opcode bits must not silently remain in this family.
    for (uint32_t raw : {0x00004000u, 0x00006000u, 0x00007000u, 0x000a0000u}) {
        const auto decoded = loongarch64::decodeInstruction(raw);
        check(decoded.instruction.id != Id::ExtWB && decoded.instruction.id != Id::ExtWH &&
              decoded.instruction.id != Id::BytepickW && decoded.instruction.id != Id::BytepickD,
              "adjacent opcode discrimination");
    }
}

void runCase(ia64::Memory& memory, loongarch64::ISAPlugin& cpu, size_t op,
             uint64_t first, uint64_t second, unsigned selector,
             unsigned rd, unsigned rj, unsigned rk) {
    std::array<uint64_t, 32> before{};
    for (unsigned r = 1; r < 32; ++r) {
        before[r] = 0x91e10da5c79e7b1dULL ^ (uint64_t{r} * 0x9e3779b97f4a7c15ULL);
    }
    if (rd != 0) before[rd] = 0x8123456789abcdefULL;
    if (rj != 0) before[rj] = first;
    if (op >= 2 && rk != 0) before[rk] = second;
    const uint64_t expected = oracle(op, before[rj], op >= 2 ? before[rk] : 0, selector);

    cpu.reset();
    auto& state = cpu.la64State();
    state.setPC(0x1000);
    for (unsigned r = 1; r < 32; ++r) state.writeGR(r, before[r]);
    const auto instruction = little(encode(op, rd, rj, rk, selector));
    memory.loadBuffer(0x1000, instruction.data(), instruction.size());
    check(cpu.step(memory) == ia64::ISAExecutionResult::CONTINUE && cpu.getPC() == 0x1004 &&
          cpu.retiredInstructions() == 1, "instruction retirement and sequential PC");
    for (unsigned r = 0; r < 32; ++r) {
        const uint64_t actual = state.readGR(r);
        const uint64_t wanted = r == 0 ? 0 : r == rd ? expected : before[r];
        if (actual != wanted) {
            std::cerr << "mismatch op=" << op << " selector=" << selector << " rd=" << rd
                      << " rj=" << rj << " rk=" << rk << " register=" << r << " got=0x"
                      << std::hex << actual << " expected=0x" << wanted << std::dec << '\n';
            throw std::runtime_error("result bytes, sign extension and unrelated registers");
        }
        check(true, "result bytes, sign extension and unrelated registers");
    }
    std::array<uint8_t, 8> sentinel{};
    memory.Read(0x2000, sentinel.data(), sentinel.size());
    check(sentinel == std::array<uint8_t, 8>{{0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe}},
          "instruction does not change memory");
}

void semanticTests() {
    ia64::Memory memory(0x10000, true);
    loongarch64::ISAPlugin cpu;
    const std::array<uint8_t, 8> sentinel{{0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe}};
    memory.loadBuffer(0x2000, sentinel.data(), sentinel.size());

    for (unsigned value = 0; value < 256; ++value) {
        runCase(memory, cpu, 0, 0xfeedbeef12345600ULL | value, 0, 0, 3, 1, 0);
    }
    for (unsigned value = 0; value < 65536; ++value) {
        const uint64_t source = 0xa55aa55a00000000ULL | value;
        runCase(memory, cpu, 1, source, 0, 0, 3, 1, 0);
    }

    constexpr std::array<uint64_t, 6> extensionBoundaries{{
        0x112233445566007fULL, 0x8877665544330080ULL, 0xfedcba98765400ffULL,
        0x1122334455667fffULL, 0x8877665544338000ULL, 0xfedcba987654ffffULL}};
    for (size_t op = 0; op < 2; ++op) {
        for (unsigned r = 0; r < 32; ++r) {
            for (uint64_t value : extensionBoundaries) {
                runCase(memory, cpu, op, value, 0, 0, r, r, 0);
            }
        }
    }

    constexpr std::array<uint64_t, 12> patterns{{
        0, ~uint64_t{0}, 0x0102030405060708ULL, 0x8877665544332211ULL,
        0xaaaaaaaaaaaaaaaaULL, 0x5555555555555555ULL, 0x00ff807f0102fe80ULL,
        0x7f80ff00017f80ffULL, 0x8000000080000000ULL, 0x7fffffff7fffffffULL,
        0x00000000ffffffffULL, 0xffffffff00000000ULL}};
    for (size_t op = 2; op < 4; ++op) {
        const unsigned selectorCount = op == 2 ? 4u : 8u;
        for (unsigned selector = 0; selector < selectorCount; ++selector) {
            for (size_t i = 0; i < patterns.size(); ++i) {
                runCase(memory, cpu, op, patterns[i], patterns[(i * 5 + 3) % patterns.size()],
                        selector, 4, 5, 6);
            }
            for (unsigned r = 0; r < 32; ++r) {
                runCase(memory, cpu, op, patterns[r % patterns.size()],
                        patterns[(r + 1) % patterns.size()], selector, r, r, (r + 1) % 32);
                runCase(memory, cpu, op, patterns[(r + 3) % patterns.size()],
                        patterns[r % patterns.size()], selector, r, (r + 1) % 32, r);
                runCase(memory, cpu, op, patterns[r % patterns.size()],
                        patterns[r % patterns.size()], selector, (r + 2) % 32, r, r);
                runCase(memory, cpu, op, patterns[r % patterns.size()],
                        patterns[(r + 7) % patterns.size()], selector, r, r, r);
            }
        }
    }

    uint64_t seed = 0x8f3f73b5cf1c9adeULL;
    for (unsigned i = 0; i < 4096; ++i) {
        for (size_t op = 0; op < operations.size(); ++op) {
            const uint64_t first = nextRandom(seed);
            const uint64_t second = nextRandom(seed);
            const unsigned selector = op == 2 ? static_cast<unsigned>(nextRandom(seed) & 3u)
                : op == 3 ? static_cast<unsigned>(nextRandom(seed) & 7u) : 0u;
            const unsigned rd = static_cast<unsigned>(nextRandom(seed) & 31u);
            const unsigned rj = static_cast<unsigned>(nextRandom(seed) & 31u);
            const unsigned rk = static_cast<unsigned>(nextRandom(seed) & 31u);
            runCase(memory, cpu, op, first, second, selector, rd, rj, rk);
            ++randomCases;
        }
    }
    for (unsigned r = 0; r < 32; ++r) {
        const uint64_t value = patterns[r % patterns.size()];
        for (size_t op = 0; op < 2; ++op) {
            runCase(memory, cpu, op, value ^ (uint64_t{r} << 40), value, 0, r, r, 0);
            runCase(memory, cpu, op, value, value ^ 0x8000000000000000ULL, 0, 0, r, 0);
        }
    }
    std::cout << "deterministic xorshift seed 0x8f3f73b5cf1c9ade\n";
}

using VM = ia64::VirtualMachine;
struct WorkloadBoundary {
    uint64_t pc = 0;
    uint64_t next = 0;
    uint64_t storeAddress = 0;
    uint32_t instruction = 0;
    std::string disassembly;
    std::array<uint64_t, 32> registers{};
    std::vector<uint8_t> stored;
};
struct WorkloadResult {
    uint64_t pc = 0;
    uint64_t cycles = 0;
    std::array<uint64_t, 32> registers{};
    std::vector<uint8_t> data;
    std::vector<WorkloadBoundary> trace;
};

void prepareWorkload(VM& vm, const std::vector<uint8_t>& program, uint64_t base,
                     const std::array<uint8_t, 8>& input) {
    check(vm.init(), "production VM init");
    check(vm.loadProgram(program.data(), program.size(), base), "production workload load");
    vm.setEntryPoint(base);
    auto& memory = dynamic_cast<ia64::Memory&>(vm.getMemory());
    memory.GetMMU().SetPagePermissions(base, ia64::PermissionFlags::READ_EXECUTE);
    memory.GetMMU().SetPagePermissions(base + 0x2000, ia64::PermissionFlags::READ_WRITE);
    std::array<uint8_t, 4096> data{};
    data.fill(0xa5);
    std::copy(input.begin(), input.end(), data.begin());
    memory.loadBuffer(base + 0x2000, data.data(), data.size());
}

WorkloadResult runWorkload(VM& vm, uint64_t done) {
    unsigned steps = 0;
    std::vector<WorkloadBoundary> trace;
    auto* isa = dynamic_cast<loongarch64::ISAPlugin*>(vm.getCPU().getISAPlugin());
    check(isa != nullptr, "production workload LA64 plugin");
    while (vm.getIP() != done) {
        if (++steps > 32) throw std::runtime_error("production workload exceeded its step budget");
        WorkloadBoundary boundary;
        boundary.pc = vm.getIP();
        std::array<uint8_t, 4> rawBytes{};
        vm.getMemory().Read(boundary.pc, rawBytes.data(), rawBytes.size());
        boundary.instruction = uint32_t{rawBytes[0]} | (uint32_t{rawBytes[1]} << 8) |
            (uint32_t{rawBytes[2]} << 16) | (uint32_t{rawBytes[3]} << 24);
        boundary.disassembly = isa->disassemble(vm.getMemory(), boundary.pc);
        check(!boundary.disassembly.empty(), "production instruction disassembly");
        const auto decoded = loongarch64::decodeInstruction(boundary.instruction).instruction;
        if (decoded.id == Id::StD) boundary.storeAddress = vm.readGR(decoded.rj) +
            static_cast<uint64_t>(decoded.immediate);
        check(vm.step(), "production workload step");
        boundary.next = vm.getIP();
        for (unsigned r = 0; r < 32; ++r) boundary.registers[r] = vm.readGR(r);
        if (decoded.id == Id::StD) {
            boundary.stored.resize(8);
            vm.getMemory().Read(boundary.storeAddress, boundary.stored.data(), boundary.stored.size());
        }
        trace.push_back(std::move(boundary));
    }
    WorkloadResult result;
    result.pc = vm.getIP();
    result.cycles = vm.getCyclesExecuted();
    for (unsigned r = 0; r < 32; ++r) result.registers[r] = vm.readGR(r);
    result.trace = std::move(trace);
    result.data.resize(4096);
    vm.getMemory().Read(vm.readGR(12), result.data.data(), result.data.size());
    return result;
}

void writeWorkloadTrace(const std::filesystem::path& path,
                        const std::vector<WorkloadBoundary>& trace) {
    std::ofstream out(path);
    out << "step\tpc\tinstruction\tdisassembly\tnext_pc";
    for (unsigned r = 0; r < 32; ++r) out << "\tr" << r;
    out << "\tstore_address\tstore_width\tstore_bytes\n";
    for (size_t i = 0; i < trace.size(); ++i) {
        const auto& row = trace[i];
        out << std::dec << i << '\t' << std::hex << row.pc << '\t' << row.instruction << '\t'
            << row.disassembly << '\t' << row.next;
        for (uint64_t value : row.registers) out << '\t' << value;
        if (row.stored.empty()) out << "\t-\t0\t-\n";
        else {
            out << '\t' << row.storeAddress << '\t' << std::dec << row.stored.size() << '\t' << std::hex;
            for (uint8_t value : row.stored) out << (value < 16 ? "0" : "") << static_cast<unsigned>(value);
            out << '\n';
        }
    }
    check(static_cast<bool>(out), "workload trace evidence write");
}

void productionTests() {
    constexpr std::array<uint8_t, 8> input{{0x80, 0x80, 0x00, 0x80, 0x7f, 0xff, 0x01, 0x55}};
    uint64_t source = 0;
    for (unsigned i = 0; i < input.size(); ++i) source |= uint64_t{input[i]} << (8u * i);
    const uint64_t extByte = oracle(0, source, 0, 0);
    const uint64_t extHalf = oracle(1, source, 0, 0);
    const uint64_t pickedWord = byteOracle(2, source, extHalf, 3);
    const uint64_t pickedDouble = byteOracle(3, source, extHalf, 7);
    const uint64_t checksum = (extByte + extHalf) ^ pickedWord;
    const uint64_t expectedChecksum = checksum + pickedDouble;
    const auto program = workloadProgram();
    constexpr uint64_t evidenceBase = 0x10000;
    const std::filesystem::path evidence(LA64_PHASE8_EVIDENCE_DIR);
    std::filesystem::create_directories(evidence);
    {
        std::ofstream binary(evidence / "workload-program.bin", std::ios::binary);
        binary.write(reinterpret_cast<const char*>(program.data()),
                     static_cast<std::streamsize>(program.size()));
        check(static_cast<bool>(binary), "workload machine-code evidence write");
    }

    for (uint64_t base : {0x10000ULL, 0x20000ULL}) {
        VM vm(0x100000, 1, "LA64");
        prepareWorkload(vm, program, base, input);
        const auto final = runWorkload(vm, base + program.size());
        writeWorkloadTrace(evidence / ("workload-" + std::string(base == evidenceBase ? "10000" : "20000") + "-guide.tsv"),
                           final.trace);
        check(final.cycles == 14 && final.pc == base + program.size(),
              "workload retires the expected branch path");
        check(final.registers[5] == extByte && final.registers[6] == extHalf &&
              final.registers[7] == pickedWord && final.registers[8] == pickedDouble &&
              final.registers[9] == expectedChecksum && final.registers[10] == expectedChecksum &&
              final.registers[11] == expectedChecksum,
              "production parsing results match the independent byte model");
        check(final.data.size() == 4096 &&
              std::equal(input.begin(), input.end(), final.data.begin()) &&
              std::all_of(final.data.begin() + 16, final.data.end(), [](uint8_t b) { return b == 0xa5; }),
              "production workload preserves unrelated memory");
        uint64_t stored = 0;
        for (unsigned i = 0; i < 8; ++i) stored |= uint64_t{final.data[8 + i]} << (8u * i);
        check(stored == expectedChecksum, "dependent store and load preserve checksum bytes");

        const std::string tag = base == evidenceBase ? "10000" : "20000";
        std::ofstream stateFile(evidence / ("workload-" + tag + "-final.txt"));
        stateFile << "pc=" << std::hex << final.pc << "\nretired=" << std::dec << final.cycles
                  << "\nchecksum=" << std::hex << expectedChecksum << '\n';
        for (unsigned r = 0; r < 32; ++r) stateFile << "r" << std::dec << r << '=' << std::hex
                                                   << final.registers[r] << '\n';
        check(static_cast<bool>(stateFile), "workload state evidence write");
        std::cout << "Placement " << tag << " retired " << final.cycles << " checksum 0x"
                  << std::hex << expectedChecksum << std::dec << '\n';

        if (base != evidenceBase) continue;
        for (unsigned point = 0; point <= 14; ++point) {
            VM checkpointSource(0x100000, 1, "LA64");
            prepareWorkload(checkpointSource, program, base, input);
            for (unsigned i = 0; i < point; ++i) check(checkpointSource.step(), "advance snapshot point");
            const auto snapshot = checkpointSource.captureVMSnapshot();
            VM replay(0x100000, 1, "LA64");
            prepareWorkload(replay, program, base, input);
            check(replay.restoreVMSnapshot(snapshot), "restore in-memory workload snapshot");
            const auto replayed = runWorkload(replay, base + program.size());
            check(replayed.pc == final.pc && replayed.cycles == final.cycles &&
                  replayed.registers == final.registers && replayed.data == final.data,
                  "restored workload matches uninterrupted execution");
            if (point == 10 || point == 12) {
                std::string error;
                const std::string path = (evidence / ("bytepick-replay-" + std::to_string(point) + ".vmckpt")).string();
                check(checkpointSource.writeDiagnosticCheckpoint(path, "loongarch8", &error),
                      "write disk-backed bytepick checkpoint");
                VM diskReplay(0x100000, 1, "LA64");
                prepareWorkload(diskReplay, program, base, input);
                check(diskReplay.readDiagnosticCheckpoint(path, "loongarch8", &error),
                      "read disk-backed bytepick checkpoint");
                const auto diskResult = runWorkload(diskReplay, base + program.size());
                check(diskResult.pc == final.pc && diskResult.cycles == final.cycles &&
                      diskResult.registers == final.registers && diskResult.data == final.data,
                      "disk replay matches uninterrupted workload");
            }
        }
        std::cout << "Snapshot replay boundaries 15; disk replays 2\n";
    }
}

void invalidTests() {
    ia64::Memory memory(0x10000, true);
    loongarch64::ISAPlugin cpu;
    for (uint32_t raw : {0x00004000u, 0x00006000u, 0x00007000u, 0x000a0000u}) {
        cpu.reset();
        std::array<uint64_t, 32> before{};
        for (unsigned r = 1; r < 32; ++r) {
            before[r] = 0x123456789abcdef0ULL ^ (uint64_t{r} * 0x0101010101010101ULL);
            cpu.writeGeneralRegister(r, before[r]);
        }
        cpu.setPC(0x1000);
        const auto bytes = little(raw);
        memory.loadBuffer(0x1000, bytes.data(), bytes.size());
        const auto result = cpu.stepDetailed(memory);
        if (result.disposition != loongarch64::StepDisposition::Fault || !cpu.lastFault() ||
            (cpu.lastFault()->kind != loongarch64::FaultKind::InvalidInstructionEncoding &&
             cpu.lastFault()->kind != loongarch64::FaultKind::UnsupportedInstruction)) {
            std::cerr << "non-faulting invalid candidate 0x" << std::hex << raw << std::dec << '\n';
            throw std::runtime_error("reserved encoding unexpectedly executed");
        }
        bool registersUnchanged = true;
        for (unsigned r = 0; r < 32; ++r) {
            uint64_t actual = 0;
            cpu.readGeneralRegister(r, actual);
            registersUnchanged &= actual == (r == 0 ? 0 : before[r]);
        }
        const bool unchanged = cpu.retiredInstructions() == 0 && cpu.getPC() == 0x1000 &&
              registersUnchanged &&
              cpu.lastFault() &&
              (cpu.lastFault()->kind == loongarch64::FaultKind::InvalidInstructionEncoding ||
               cpu.lastFault()->kind == loongarch64::FaultKind::UnsupportedInstruction);
        if (!unchanged) {
            std::cerr << "invalid candidate 0x" << std::hex << raw << " pc=" << cpu.getPC()
                      << " retired=" << std::dec << cpu.retiredInstructions()
                      << " registers_unchanged=" << registersUnchanged << " fault="
                      << (cpu.lastFault() ? static_cast<unsigned>(cpu.lastFault()->kind) : 255u)
                      << std::dec << '\n';
        }
        check(unchanged, "invalid encoding fault does not retire or advance PC");
    }
}

void historicalCompatibility() {
#ifdef LA64_PHASE7_DISK_CHECKPOINT
    const std::filesystem::path checkpoint(LA64_PHASE7_DISK_CHECKPOINT);
    if (std::filesystem::exists(checkpoint)) {
        VM vm(0x100000, 1, "LA64");
        check(vm.init(), "historical phase 7 VM init");
        std::string error;
        check(vm.readDiagnosticCheckpoint(checkpoint.string(), "loongarch7", &error),
              "historical phase 7 checkpoint restore");
        check(vm.getIP() == 0x1007c && vm.getCyclesExecuted() == 112 && vm.readGR(7) == 0x85ea,
              "historical phase 7 checkpoint boundary compatibility");
        check(vm.step() && vm.getIP() == 0x10080 && vm.getCyclesExecuted() == 113 &&
                  vm.readGR(7) == 0x85ea,
              "historical phase 7 checkpoint continuation compatibility");
        std::cout << "Historical LOONGARCH-7 disk checkpoint restored and continued\n";
    } else {
        std::cout << "Historical phase 7 checkpoint unavailable\n";
    }
#else
    std::cout << "Historical phase 7 checkpoint not configured\n";
#endif
}
} // namespace

int main() {
    try {
        decoderTests();
        semanticTests();
        invalidTests();
        productionTests();
        historicalCompatibility();
    } catch (const std::exception& error) {
        std::cerr << "LA64 sign/bytepick failure: " << error.what() << '\n';
        return 1;
    }
    std::cout << "LA64 sign/bytepick checks: " << checks << ", randomized cases: "
              << randomCases << '\n';
    return 0;
}
