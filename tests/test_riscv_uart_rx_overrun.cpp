// RISCV-31 isolated production UART receiver overrun and UART0/UART1 controls.
#include "riscv_cpu.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace riscv;

namespace {

constexpr uint64_t kRamBase = 0x80000000ULL;
constexpr uint64_t kRamSize = 0x04000000ULL;
constexpr uint64_t kGuestEntry = 0x80200000ULL;
constexpr uint64_t kResults = 0x83E00000ULL;
constexpr uint64_t kUart0 = 0x10000000ULL;
constexpr uint64_t kUart1 = 0x1000A000ULL;
constexpr uint64_t kPlic = 0x0C000000ULL;
constexpr uint32_t kUartSources = (1U << 10) | (1U << 12);

unsigned gChecks = 0;
unsigned gFailures = 0;

void Expect(bool ok, const std::string& message) {
    ++gChecks;
    if (!ok) {
        ++gFailures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

uint32_t EncodeU(uint32_t rd, uint32_t immediate20) {
    return ((immediate20 & 0xFFFFFU) << 12) | ((rd & 31U) << 7) | 0x37U;
}

uint32_t EncodeI(uint32_t opcode, uint32_t rd, uint32_t funct3,
                 uint32_t rs1, int32_t immediate) {
    return ((static_cast<uint32_t>(immediate) & 0xFFFU) << 20) |
        ((rs1 & 31U) << 15) | ((funct3 & 7U) << 12) |
        ((rd & 31U) << 7) | (opcode & 0x7FU);
}

uint32_t EncodeS(uint32_t funct3, uint32_t rs1, uint32_t rs2,
                 int32_t immediate) {
    const uint32_t value = static_cast<uint32_t>(immediate) & 0xFFFU;
    return ((value >> 5) << 25) | ((rs2 & 31U) << 20) |
        ((rs1 & 31U) << 15) | ((funct3 & 7U) << 12) |
        ((value & 31U) << 7) | 0x23U;
}

bool Write8(RV64CPU& cpu, uint64_t address, uint8_t value) {
    return cpu.writePhysical(address, &value, 1);
}

bool Write32(RV64CPU& cpu, uint64_t address, uint32_t value) {
    const std::array<uint8_t, 4> bytes{{static_cast<uint8_t>(value),
        static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value >> 16),
        static_cast<uint8_t>(value >> 24)}};
    return cpu.writePhysical(address, bytes.data(), bytes.size());
}

uint32_t Read32(const RV64CPU& cpu, uint64_t address, bool& ok) {
    std::array<uint8_t, 4> bytes{};
    ok = cpu.readPhysical(address, bytes.data(), bytes.size());
    if (!ok) return 0;
    return static_cast<uint32_t>(bytes[0]) |
        (static_cast<uint32_t>(bytes[1]) << 8) |
        (static_cast<uint32_t>(bytes[2]) << 16) |
        (static_cast<uint32_t>(bytes[3]) << 24);
}

std::vector<uint8_t> GuestProgram() {
    const std::array<uint32_t, 10> instructions{{
        EncodeU(5, 0x10000),                    // lui x5, UART0
        EncodeI(0x03, 6, 4, 5, 5),             // lbu x6, LSR(x5)
        EncodeS(3, 3, 6, 16),                  // sd x6, result+16(x3)
        EncodeI(0x03, 6, 4, 5, 0),             // lbu x6, RBR(x5)
        EncodeS(3, 3, 6, 0),                   // sd x6, result+0(x3)
        EncodeU(5, 0x1000A),                   // lui x5, UART1
        EncodeI(0x03, 6, 4, 5, 5),             // lbu x6, LSR(x5)
        EncodeS(3, 3, 6, 24),                  // sd x6, result+24(x3)
        EncodeI(0x03, 6, 4, 5, 0),             // lbu x6, RBR(x5)
        EncodeS(3, 3, 6, 8),                   // sd x6, result+8(x3)
    }};
    std::vector<uint8_t> bytes;
    bytes.reserve(instructions.size() * 4);
    for (const uint32_t instruction : instructions) {
        bytes.push_back(static_cast<uint8_t>(instruction));
        bytes.push_back(static_cast<uint8_t>(instruction >> 8));
        bytes.push_back(static_cast<uint8_t>(instruction >> 16));
        bytes.push_back(static_cast<uint8_t>(instruction >> 24));
    }
    return bytes;
}

bool RunToPc(RV64CPU& cpu, uint64_t target, uint64_t maxSteps) {
    for (uint64_t index = 0; index < maxSteps && cpu.getPC() != target; ++index) {
        const StepResult step = cpu.step();
        if (step.outcome != StepOutcome::Ok) return false;
    }
    return cpu.getPC() == target;
}

bool ReadU64(const RV64CPU& cpu, uint64_t address, uint64_t& value) {
    return cpu.readU64(address, value);
}

std::string Hex(uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

bool WriteEvidence(const std::filesystem::path& path, const RV64CPU& cpu,
                   bool inject0A, bool inject0B, bool inject1A, bool inject1B,
                   uint64_t lsr0, uint64_t first0, uint64_t lsr1, uint64_t first1,
                   bool retry0, bool retry1,
                   bool lsr0Cleared, bool lsr1Cleared,
                   bool rbr0Cleared, bool rbr1Cleared,
                   uint32_t claim10, uint32_t claim12,
                   bool complete10, bool complete12) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << "{\n  \"schemaVersion\":1,\n  \"phase\":\"RISCV-31\","
        << "\n  \"receiverCapacityBytes\":1,"
        << "\n  \"uart0\":{\"firstInjectionAccepted\":"
        << (inject0A ? "true" : "false") << ",\"secondInjectionRejected\":"
        << (!inject0B ? "true" : "false") << ",\"lsr\":" << lsr0
        << ",\"firstUnreadByte\":" << first0 << "},"
        << "\n  \"uart1\":{\"firstInjectionAccepted\":"
        << (inject1A ? "true" : "false") << ",\"secondInjectionRejected\":"
        << (!inject1B ? "true" : "false") << ",\"lsr\":" << lsr1
        << ",\"firstUnreadByte\":" << first1 << "},"
        << "\n  \"overrunClearedAfterGuestLsrRead\":"
        << ((lsr0Cleared && lsr1Cleared) ? "true" : "false") << ','
        << "\n  \"uartLsrClearObserved\":["
        << (lsr0Cleared ? "true" : "false") << ','
        << (lsr1Cleared ? "true" : "false") << "],"
        << "\n  \"uartRbrReadyClearObserved\":["
        << (rbr0Cleared ? "true" : "false") << ','
        << (rbr1Cleared ? "true" : "false") << "],"
        << "\n  \"plicSources\":{\"uart0\":10,\"uart1\":12},"
        << "\n  \"plicClaims\":[" << claim10 << ',' << claim12 << "],"
        << "\n  \"plicCompletions\":["
        << (complete10 ? "10" : "null") << ','
        << (complete12 ? "12" : "null") << "],"
        << "\n  \"subsequentInjectionAccepted\":["
        << (retry0 ? "true" : "false") << ','
        << (retry1 ? "true" : "false") << "],"
        << "\n  \"source10Asserted\":"
        << (cpu.machinePlicSourceAsserted(10) ? "true" : "false")
        << ",\n  \"source12Asserted\":"
        << (cpu.machinePlicSourceAsserted(12) ? "true" : "false")
        << ",\n  \"mmioEvents\":[";
    const auto& trace = cpu.machineMmioTrace();
    for (size_t index = 0; index < trace.size(); ++index) {
        const auto& event = trace[index];
        if (index != 0) out << ',';
        out << "{\"sequence\":" << event.sequence
            << ",\"pc\":\"" << Hex(event.pc) << "\",\"address\":\""
            << Hex(event.address) << "\",\"value\":" << event.value
            << ",\"size\":" << static_cast<unsigned>(event.size)
            << ",\"operation\":"
            << static_cast<unsigned>(event.operation) << ",\"device\":"
            << static_cast<unsigned>(event.device) << '}';
    }
    out << "]\n}\n";
    return out.good();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: test_riscv_uart_rx_overrun <evidence.json>\n";
        return 2;
    }

    RV64CPU cpu;
    cpu.loadProgram(kRamBase, std::vector<uint8_t>(static_cast<size_t>(kRamSize), 0));
    Expect(cpu.configureMachineUart(MachineUartMapping{kUart0, true}),
           "UART0 production mapping configures");
    Expect(cpu.configureMachineUart1(MachineUartMapping{kUart1, true}),
           "UART1 production mapping configures");
    Expect(cpu.configureMachinePlic(MachinePlicMapping{kPlic, 96, true}),
           "production PLIC mapping configures");
    Expect(Write8(cpu, kUart0 + 1, 1) && Write8(cpu, kUart1 + 1, 1),
           "both independent receive interrupts enable");
    Expect(Write32(cpu, kPlic + 40, 1) && Write32(cpu, kPlic + 48, 1) &&
           Write32(cpu, kPlic + 0x2080, kUartSources) &&
           Write32(cpu, kPlic + 0x201000, 0),
           "PLIC enables UART source 10 and 12 for the supervisor context");
    Expect(cpu.writePhysical(kGuestEntry, GuestProgram().data(), GuestProgram().size()),
           "bounded machine-mode guest program loads into RAM");

    const bool inject0A = cpu.injectMachineUartReceiveByte('A');
    Expect(inject0A, "UART0 accepts its first receive byte");
    Expect(cpu.machineUartReceiveDataReady() && !cpu.machineUart1ReceiveDataReady() &&
           cpu.machinePlicSourceAsserted(10) && !cpu.machinePlicSourceAsserted(12),
           "UART0 injection populates only its receiver and asserts source 10");
    const bool inject0B = cpu.injectMachineUartReceiveByte('B');
    Expect(!inject0B && cpu.machineUartReceiveOverrun() &&
           !cpu.machineUart1ReceiveOverrun() && cpu.machineUartReceiveDataReady(),
           "UART0 rejects a second byte, marks overrun, and preserves unread A");

    const bool inject1A = cpu.injectMachineUart1ReceiveByte('a');
    Expect(inject1A, "UART1 accepts its first receive byte independently");
    Expect(cpu.machineUartReceiveOverrun() && !cpu.machineUart1ReceiveOverrun() &&
           cpu.machineUart1ReceiveDataReady() && cpu.machinePlicSourceAsserted(12),
           "UART1 injection does not alter UART0 overrun or pending byte state");
    const bool inject1B = cpu.injectMachineUart1ReceiveByte('b');
    Expect(!inject1B && cpu.machineUart1ReceiveOverrun() &&
           cpu.machineUartReceiveOverrun() && cpu.machineUart1ReceiveDataReady(),
           "UART1 rejects a second byte without changing UART0 overrun state");
    Expect(cpu.machinePlicSourcePending(10) && cpu.machinePlicSourcePending(12) &&
           cpu.machinePlicOutput(MachinePlicContext::Supervisor),
           "independent UART receive requests reach PLIC sources 10 and 12");

    Expect(cpu.writePhysical(kGuestEntry, GuestProgram().data(), GuestProgram().size()),
           "guest MMIO read program remains in RAM");
    cpu.writeGR(3, kResults);
    cpu.setPC(kGuestEntry);
    Expect(RunToPc(cpu, kGuestEntry + 12, 4),
           "guest executes UART0 LSR through CPU MMIO before RBR");
    uint64_t lsr0 = 0;
    Expect(ReadU64(cpu, kResults + 16, lsr0) && lsr0 == 0x63,
           "guest UART0 LSR reports DR and OE while preserving the first byte");
    const bool lsr0Cleared = !cpu.machineUartReceiveOverrun() &&
        cpu.machineUartReceiveDataReady() && cpu.machineUart1ReceiveOverrun() &&
        cpu.machineUart1ReceiveDataReady();
    Expect(lsr0Cleared,
           "UART0 LSR read clears only UART0 overrun and leaves both RBR bytes ready");

    Expect(RunToPc(cpu, kGuestEntry + 32, 8),
           "guest executes UART0 RBR then UART1 LSR using production instructions");
    uint64_t first0 = 0;
    uint64_t lsr1 = 0;
    Expect(ReadU64(cpu, kResults, first0) && first0 == 'A',
           "actual guest RBR read consumes the preserved UART0 byte A");
    Expect(ReadU64(cpu, kResults + 24, lsr1) && lsr1 == 0x63,
           "guest UART1 LSR independently reports DR and OE");
    const bool rbr0Cleared = !cpu.machineUartReceiveDataReady() &&
        !cpu.machineUartReceiveOverrun() && cpu.machineUart1ReceiveDataReady();
    Expect(rbr0Cleared && !cpu.machineUartReceiveIrqAsserted() &&
           cpu.machineUart1ReceiveIrqAsserted(),
           "UART0 RBR deasserts only UART0 while UART1 retains its pending byte and IRQ");
    const bool lsr1Cleared = !cpu.machineUartReceiveOverrun() &&
        !cpu.machineUart1ReceiveOverrun() && cpu.machineUart1ReceiveDataReady();

    Expect(RunToPc(cpu, kGuestEntry + 40, 4),
           "guest executes UART1 RBR through CPU MMIO");
    uint64_t first1 = 0;
    Expect(ReadU64(cpu, kResults + 8, first1) && first1 == 'a',
           "actual guest RBR read consumes the preserved UART1 byte a");
    const bool rbr1Cleared = !cpu.machineUartReceiveDataReady() &&
        !cpu.machineUart1ReceiveDataReady();
    Expect(rbr1Cleared && !cpu.machineUartReceiveIrqAsserted() &&
           !cpu.machineUart1ReceiveIrqAsserted(),
           "guest RBR reads deassert both independent UART receive lines");

    bool plicOk = false;
    const uint32_t claim10 = Read32(cpu, kPlic + 0x201004, plicOk);
    Expect(plicOk && claim10 == 10, "PLIC claim returns UART0 source 10 first");
    const bool complete10 = Write32(cpu, kPlic + 0x201004, 10);
    Expect(complete10, "PLIC completes source 10");
    const uint32_t claim12 = Read32(cpu, kPlic + 0x201004, plicOk);
    Expect(plicOk && claim12 == 12, "PLIC independently claims UART1 source 12");
    const bool complete12 = Write32(cpu, kPlic + 0x201004, 12);
    Expect(complete12, "PLIC completes source 12");
    Expect(!cpu.machinePlicSourcePending(10) && !cpu.machinePlicSourcePending(12),
           "completed and deasserted UART requests clear from PLIC pending state");

    const bool retry0 = cpu.injectMachineUartReceiveByte('C');
    const bool retry1 = cpu.injectMachineUart1ReceiveByte('c');
    Expect(retry0 && retry1 && cpu.machineUartReceiveDataReady() &&
           cpu.machineUart1ReceiveDataReady(),
           "both receivers accept fresh input after the consumed bytes");
    Expect(Write8(cpu, kUart0 + 1, 0), "UART0 receive interrupt can be masked independently");
    Expect(!cpu.machineUartReceiveIrqAsserted() && cpu.machineUart1ReceiveIrqAsserted() &&
           !cpu.machinePlicSourceAsserted(10) && cpu.machinePlicSourceAsserted(12),
           "UART0 interrupt deassertion leaves UART1 source 12 asserted");
    Expect(Write8(cpu, kUart0 + 1, 1) && cpu.machineUartReceiveIrqAsserted() &&
           cpu.machineUart1ReceiveIrqAsserted(),
           "UART0 receive interrupt re-enables without changing UART1");

    const std::filesystem::path evidencePath(argv[1]);
    std::error_code error;
    std::filesystem::create_directories(evidencePath.parent_path(), error);
    Expect(!error && WriteEvidence(evidencePath, cpu, inject0A, inject0B,
        inject1A, inject1B, lsr0, first0, lsr1, first1, retry0, retry1,
        lsr0Cleared, lsr1Cleared, rbr0Cleared, rbr1Cleared,
        claim10, claim12, complete10, complete12),
        "UART overrun and isolation evidence is written to the fresh RISCV-31 output path");
    std::cout << "RISCV-31 UART checks=" << gChecks << " failures=" << gFailures
        << " source10=" << cpu.machinePlicSourceAsserted(10)
        << " source12=" << cpu.machinePlicSourceAsserted(12) << '\n';
    return gFailures == 0 ? 0 : 1;
}
