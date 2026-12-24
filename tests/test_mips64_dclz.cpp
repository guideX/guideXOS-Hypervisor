// MIPS64-35 encoded DCLZ qualification.

#include "IMemory.h"
#include "Mips64FullSnapshot.h"
#include "Mips64ISAPlugin.h"
#include "Mips64MaltaBootstrap.h"
#include "Ns16550Uart.h"
#include "VirtualMachine.h"
#include "memory.h"
#include "mips64/Mips64Cpu.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ia64;
using namespace mips64;

namespace {

constexpr uint64_t kRamBytes = 2ULL * 1024ULL * 1024ULL;
constexpr uint64_t kAuthenticRamBytes = 256ULL * 1024ULL * 1024ULL;
constexpr uint64_t kTestPc = 0xFFFFFFFF80001000ULL;
constexpr uint64_t kTestPa = 0x1000ULL;
constexpr uint64_t kDataVa = 0xFFFFFFFF80002000ULL;

unsigned gPass = 0;
unsigned gFail = 0;

#define CHECK(expr) do { \
    if (expr) ++gPass; \
    else { ++gFail; std::cout << "FAIL " << __func__ << ":" << __LINE__ \
                              << " " #expr "\n"; } \
} while (0)

uint32_t encodeDclz(unsigned rs, unsigned rt, unsigned rd, unsigned sa = 0) {
    return (0x1CU << 26) | ((rs & 31U) << 21) | ((rt & 31U) << 16) |
           ((rd & 31U) << 11) | ((sa & 31U) << 6) | 0x24U;
}

uint32_t encodeSpecial2(unsigned rs, unsigned rt, unsigned rd,
                        unsigned sa, unsigned funct) {
    return (0x1CU << 26) | ((rs & 31U) << 21) | ((rt & 31U) << 16) |
           ((rd & 31U) << 11) | ((sa & 31U) << 6) | (funct & 63U);
}

uint32_t encodeI(unsigned opcode, unsigned rs, unsigned rt, uint16_t imm) {
    return ((opcode & 63U) << 26) | ((rs & 31U) << 21) |
           ((rt & 31U) << 16) | imm;
}

void storeWord(IMemory& memory, uint64_t address, uint32_t word,
               Mips64Endianness endian) {
    std::array<uint8_t, 4> bytes{};
    const bool little = endian == Mips64Endianness::Little;
    for (unsigned i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<uint8_t>(word >> (8U * (little ? i : 3U - i)));
    }
    memory.Write(address, bytes.data(), bytes.size());
}

unsigned referenceDclz(uint64_t source) {
    unsigned count = 0;
    for (uint64_t mask = uint64_t{1} << 63; mask != 0; mask >>= 1) {
        if ((source & mask) != 0) return count;
        ++count;
    }
    return count;
}

using Gprs = std::array<uint64_t, kNumGpr>;

Gprs gprsOf(const Mips64Cpu& cpu) {
    Gprs result{};
    for (unsigned i = 0; i < result.size(); ++i) result[i] = cpu.readGpr(i);
    return result;
}

std::array<uint64_t, 25> cp0ExceptCount(const Mips64Cpu& cpu) {
    return {{cpu.cp0Status(), cpu.cp0Cause(), cpu.cp0Epc(), cpu.cp0ErrorEpc(),
             cpu.cp0BadVAddr(), cpu.cp0EBase(), cpu.cp0Compare(), cpu.cp0Index(),
             cpu.cp0Random(), cpu.cp0EntryHi(), cpu.cp0EntryLo0(), cpu.cp0EntryLo1(),
             cpu.cp0Context(), cpu.cp0PageMask(), cpu.cp0Wired(), cpu.cp0XContext(),
             cpu.statusExl() ? 1ULL : 0ULL, cpu.statusErl() ? 1ULL : 0ULL,
             cpu.statusBev() ? 1ULL : 0ULL,
             cpu.hardwareInterruptLine(0) ? 1ULL : 0ULL,
             cpu.hardwareInterruptLine(1) ? 1ULL : 0ULL,
             cpu.hardwareInterruptLine(2) ? 1ULL : 0ULL,
             cpu.hardwareInterruptLine(3) ? 1ULL : 0ULL,
             cpu.hardwareInterruptLine(4) ? 1ULL : 0ULL,
             cpu.hardwareInterruptLine(5) ? 1ULL : 0ULL}};
}

bool sameReservation(const Mips64ReservationState& a,
                     const Mips64ReservationState& b) {
    return a.valid == b.valid && a.size == b.size &&
        a.cacheAttribute == b.cacheAttribute &&
        a.virtualAddress == b.virtualAddress &&
        a.physicalAddress == b.physicalAddress && a.backingId == b.backingId &&
        a.granuleOffset == b.granuleOffset && a.generation == b.generation;
}

bool sameTlb(const Mips64Cpu& cpu,
             const std::array<Mips64TlbEntry, kTlbEntries>& before) {
    for (unsigned i = 0; i < kTlbEntries; ++i) {
        Mips64TlbEntry after{};
        if (!cpu.tlbEntry(i, after)) return false;
        const Mips64TlbEntry& a = before[i];
        if (after.vpn2 != a.vpn2 || after.pfn0 != a.pfn0 ||
            after.pfn1 != a.pfn1 || after.mask != a.mask ||
            after.asid != a.asid || after.c0 != a.c0 || after.c1 != a.c1 ||
            after.v0 != a.v0 || after.d0 != a.d0 || after.v1 != a.v1 ||
            after.d1 != a.d1 || after.g != a.g || after.badMask != a.badMask) {
            return false;
        }
    }
    return true;
}

std::array<Mips64TlbEntry, kTlbEntries> tlbOf(const Mips64Cpu& cpu) {
    std::array<Mips64TlbEntry, kTlbEntries> result{};
    for (unsigned i = 0; i < kTlbEntries; ++i) cpu.tlbEntry(i, result[i]);
    return result;
}

bool samePhysicalMemory(const PhysicalAddressMapSnapshot& a,
                        const PhysicalAddressMapSnapshot& b) {
    if (a.payloadBytes != b.payloadBytes ||
        a.reservationTrackingVersion != b.reservationTrackingVersion ||
        a.nextReservationGeneration != b.nextReservationGeneration ||
        a.reservationGenerations != b.reservationGenerations ||
        a.regions.size() != b.regions.size()) return false;
    for (size_t i = 0; i < a.regions.size(); ++i) {
        const auto& x = a.regions[i];
        const auto& y = b.regions[i];
        if (x.info.base != y.info.base || x.info.size != y.info.size ||
            x.backendKind != y.backendKind || x.backingId != y.backingId ||
            x.denseBytes != y.denseBytes || x.sparseBytes != y.sparseBytes) return false;
    }
    return true;
}

Mips64FullVmSnapshot capture(VirtualMachine& vm) {
    Mips64FullVmSnapshot snapshot = vm.captureMips64FullSnapshot();
    if (!snapshot.ValidateIntegrity()) throw std::runtime_error("invalid full-VM snapshot");
    return snapshot;
}

bool sameSnapshot(const Mips64FullVmSnapshot& a, const Mips64FullVmSnapshot& b) {
    if (!a.ValidateIntegrity() || !b.ValidateIntegrity()) return false;
    Mips64FullVmSnapshot normalizedA = a;
    Mips64FullVmSnapshot normalizedB = b;
    normalizedA.console.generation = normalizedB.console.generation;
    return normalizedA.RefreshIntegrity() && normalizedB.RefreshIntegrity() &&
           normalizedA.integrityChecksum == normalizedB.integrityChecksum;
}

bool sameNonCpuState(const Mips64FullVmSnapshot& a,
                     const Mips64FullVmSnapshot& b) {
    Mips64FullVmSnapshot normalizedA = a;
    Mips64FullVmSnapshot normalizedB = b;
    normalizedA.cpus = normalizedB.cpus;
    normalizedA.totalVirtualCycles = normalizedB.totalVirtualCycles;
    normalizedA.scheduler = normalizedB.scheduler;
    normalizedA.activeCpuIndex = normalizedB.activeCpuIndex;
    normalizedA.vmStateValue = normalizedB.vmStateValue;
    // The production VM advances registered virtual-time devices once per
    // retired cycle. DCLZ must leave the UART's guest-visible contents and
    // control state unchanged while its virtual clock advances with the VM.
    normalizedA.uart.virtualTimeCycle = normalizedB.uart.virtualTimeCycle;
    return normalizedA.RefreshIntegrity() && normalizedB.RefreshIntegrity() &&
           sameSnapshot(normalizedA, normalizedB);
}

std::string describeNonCpuChanges(const Mips64FullVmSnapshot& a,
                                  const Mips64FullVmSnapshot& b) {
    std::ostringstream out;
    auto add = [&](const char* name, bool changed) {
        if (changed) out << (out.tellp() > 0 ? "," : "") << name;
    };
    const auto& x = a.uart;
    const auto& y = b.uart;
    add("RAM-map", !samePhysicalMemory(a.physicalMemory, b.physicalMemory));
    add("FPGA", a.fpga.version != b.fpga.version ||
        a.fpga.endianness != b.fpga.endianness || a.fpga.switches != b.fpga.switches ||
        a.fpga.jumpers != b.fpga.jumpers || a.fpga.ledBar != b.fpga.ledBar ||
        a.fpga.asciiDisplay != b.fpga.asciiDisplay ||
        a.fpga.breakReset != b.fpga.breakReset ||
        a.fpga.resetPending != b.fpga.resetPending ||
        a.fpga.resetRequestCount != b.fpga.resetRequestCount);
    add("UART-registers/FIFO", x.ier != y.ier || x.fcrLastWrite != y.fcrLastWrite ||
        x.lcr != y.lcr || x.mcr != y.mcr || x.scratch != y.scratch ||
        x.divisorLatchLow != y.divisorLatchLow ||
        x.divisorLatchHigh != y.divisorLatchHigh || x.dlab != y.dlab ||
        x.transmitterReady != y.transmitterReady || x.transmitCount != y.transmitCount ||
        x.fifoEnabled != y.fifoEnabled ||
        x.receiveTriggerLevel != y.receiveTriggerLevel ||
        x.receiveOverrun != y.receiveOverrun || x.receiveFifo != y.receiveFifo ||
        x.pendingHostInput != y.pendingHostInput ||
        x.receiveTimeoutDeadlineCycle != y.receiveTimeoutDeadlineCycle ||
        x.receiveTimeoutArmed != y.receiveTimeoutArmed ||
        x.receiveTimeoutPending != y.receiveTimeoutPending);
    add("UART-clock", x.virtualTimeCycle != y.virtualTimeCycle);
    add("IRQ-routing", a.uartInterruptTargetCpu != b.uartInterruptTargetCpu ||
        a.uartHardwareInterruptLine != b.uartHardwareInterruptLine ||
        a.uartCauseIp != b.uartCauseIp ||
        a.routedUartInterruptLevel != b.routedUartInterruptLevel);
    add("console", a.console.capacityBytes != b.console.capacityBytes ||
        a.console.bytes != b.console.bytes || a.console.sequence != b.console.sequence);
    add("deferred-reset", a.pendingDeferredBoardReset != b.pendingDeferredBoardReset);
    add("physical-map-metadata",
        a.physicalMemory.payloadBytes != b.physicalMemory.payloadBytes ||
        a.physicalMemory.reservationTrackingVersion != b.physicalMemory.reservationTrackingVersion ||
        a.physicalMemory.nextReservationGeneration != b.physicalMemory.nextReservationGeneration ||
        a.physicalMemory.reservationGenerations != b.physicalMemory.reservationGenerations);
    add("snapshot-header", a.magic != b.magic || a.formatVersion != b.formatVersion ||
        a.isaIdentity != b.isaIdentity || a.boardProfileIdentity != b.boardProfileIdentity ||
        a.cpuCount != b.cpuCount || a.endianness != b.endianness ||
        a.byteOrderTag != b.byteOrderTag || a.ramSize != b.ramSize ||
        a.romBase != b.romBase || a.romSize != b.romSize ||
        a.romContentHash != b.romContentHash || a.flashMirrorMapped != b.flashMirrorMapped ||
        a.configuredSwitches != b.configuredSwitches ||
        a.configuredJumpers != b.configuredJumpers || a.builtInDemoRom != b.builtInDemoRom ||
        a.mmuEnabled != b.mmuEnabled || a.cpuComponentVersion != b.cpuComponentVersion ||
        a.memoryComponentVersion != b.memoryComponentVersion ||
        a.fpgaComponentVersion != b.fpgaComponentVersion ||
        a.uartComponentVersion != b.uartComponentVersion ||
        a.irqRoutingComponentVersion != b.irqRoutingComponentVersion ||
        a.consoleComponentVersion != b.consoleComponentVersion ||
        a.schedulerComponentVersion != b.schedulerComponentVersion ||
        a.vmComponentVersion != b.vmComponentVersion);
    return out.str();
}

std::vector<std::string> readLines(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("cannot open trace: " + path.string());
    std::vector<std::string> lines;
    for (std::string line; std::getline(file, line);) lines.push_back(std::move(line));
    return lines;
}

std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open kernel ELF: " + path.string());
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), {});
}

std::vector<std::string> linesOfType(const std::vector<std::string>& lines,
                                     const std::string& type) {
    std::vector<std::string> result;
    const std::string marker = "\"type\":\"" + type + "\"";
    for (const std::string& line : lines) {
        if (line.find(marker) != std::string::npos) result.push_back(line);
    }
    return result;
}

bool recordHas(const std::string& line, const std::string& key,
               const std::string& value) {
    return line.find("\"" + key + "\":\"" + value + "\"") != std::string::npos;
}

std::string hexValue(uint64_t value, unsigned width) {
    std::ostringstream result;
    result << "0x" << std::hex << std::nouppercase << std::setw(width)
           << std::setfill('0') << value;
    return result.str();
}

uint32_t fetchWord(VirtualMachine& vm, Mips64Cpu& cpu, uint64_t address,
                   uint64_t& physical, std::array<uint8_t, 4>& bytes) {
    const Mips64Probe probe = cpu.probeAddress(address, Mips64Access::Fetch);
    if (!probe.ok) throw std::runtime_error("cannot fetch guest instruction at " +
                                            hexValue(address, 16));
    physical = probe.phys;
    vm.getMemory().Read(probe.phys, bytes.data(), bytes.size());
    return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
           (uint32_t(bytes[2]) << 8) | bytes[3];
}

struct Continuation {
    std::string reason;
    std::string detail;
    uint64_t pc = 0;
    uint64_t physical = 0;
    uint32_t word = 0;
    std::array<uint8_t, 4> bytes{};
    uint64_t attempts = 0;
    uint64_t retired = 0;
    uint64_t attemptedCount = 0;
    uint64_t cycles = 0;
    uint64_t totalRetired = 0;
    std::vector<std::string> instructions;
    Mips64FullVmSnapshot terminal;
};

Continuation continueLinux(VirtualMachine& vm, Mips64Cpu& cpu,
                           CPUContext& context, uint64_t budget) {
    Continuation stop;
    stop.reason = "instruction_budget_exhausted";
    for (uint64_t index = 0; index < budget; ++index) {
        stop.pc = cpu.pc();
        const Mips64Probe probe = cpu.probeAddress(stop.pc, Mips64Access::Fetch);
        if (!probe.ok) {
            stop.reason = Mips64Cpu::faultName(probe.fault);
            stop.physical = probe.phys;
            stop.attemptedCount = cpu.cp0Count();
            stop.cycles = vm.getCyclesExecuted();
            stop.totalRetired = context.instructionsExecuted;
            stop.terminal = capture(vm);
            return stop;
        }
        stop.physical = probe.phys;
        stop.word = fetchWord(vm, cpu, stop.pc, stop.physical, stop.bytes);
        const Mips64Decoded decoded = decodeInstruction(stop.word);
        if (!decoded.valid && decoded.fault == Mips64Fault::UnsupportedInstruction) {
            stop.reason = "unsupported_instruction";
            stop.detail = decoded.error;
            stop.attemptedCount = cpu.cp0Count();
            stop.cycles = vm.getCyclesExecuted();
            stop.totalRetired = context.instructionsExecuted;
            stop.terminal = capture(vm);
            return stop;
        }
        if (decoded.valid && (decoded.op == Mips64Op::Mfc0 ||
                              decoded.op == Mips64Op::Dmfc0 ||
                              decoded.op == Mips64Op::Mtc0 ||
                              decoded.op == Mips64Op::Dmtc0)) {
            Mips64Cpu probeCpu = cpu;
            if (probeCpu.step(vm.getMemory()) == Mips64StepResult::Fault &&
                probeCpu.fault() == Mips64Fault::Cp0Violation) {
                stop.reason = "unsupported_cp0_access";
                stop.detail = probeCpu.lastError();
                stop.attemptedCount = cpu.cp0Count();
                stop.cycles = vm.getCyclesExecuted();
                stop.totalRetired = context.instructionsExecuted;
                stop.terminal = capture(vm);
                return stop;
            }
        }

        const Gprs before = gprsOf(cpu);
        const uint64_t countBefore = cpu.cp0Count();
        const uint64_t cyclesBefore = vm.getCyclesExecuted();
        const uint64_t retiredBefore = context.instructionsExecuted;
        ++stop.attempts;
        const uint64_t cyclesRun = vm.run(1);
        if (cyclesRun == 1 && context.instructionsExecuted == retiredBefore + 1) {
            ++stop.retired;
            if (stop.instructions.size() < 128) {
                std::ostringstream line;
                line << "{\"type\":\"linux_continuation_instruction\",\"pc\":\""
                     << hexValue(stop.pc, 16) << "\",\"pa\":\""
                     << hexValue(stop.physical, 9) << "\",\"word\":\""
                     << hexValue(stop.word, 8) << "\",\"disassembly\":\""
                     << cpu.disassemble(decoded) << "\",\"v0_before\":\""
                     << hexValue(before[2], 16) << "\",\"v0_after\":\""
                     << hexValue(cpu.readGpr(2), 16) << "\",\"count_before\":"
                     << countBefore << ",\"count_after\":" << cpu.cp0Count()
                     << ",\"retired_after\":" << context.instructionsExecuted << "}";
                stop.instructions.push_back(line.str());
            }
            continue;
        }
        if (cyclesRun == 1 && vm.getCyclesExecuted() == cyclesBefore + 1) {
            stop.reason = "architectural_exception";
            stop.detail = Mips64Cpu::faultName(cpu.fault());
        } else if (vm.getState() == VMState::ERROR) {
            stop.reason = "vm_execution_error";
            stop.detail = cpu.lastError();
        } else {
            stop.reason = "stopped_without_retirement";
            stop.detail = Mips64Cpu::faultName(cpu.fault());
        }
        stop.attemptedCount = cpu.cp0Count();
        stop.cycles = vm.getCyclesExecuted();
        stop.totalRetired = context.instructionsExecuted;
        stop.terminal = capture(vm);
        return stop;
    }
    stop.pc = cpu.pc();
    stop.attemptedCount = cpu.cp0Count();
    stop.cycles = vm.getCyclesExecuted();
    stop.totalRetired = context.instructionsExecuted;
    stop.terminal = capture(vm);
    return stop;
}

bool sameContinuation(const Continuation& a, const Continuation& b) {
    return a.reason == b.reason && a.detail == b.detail && a.pc == b.pc &&
        a.physical == b.physical && a.word == b.word && a.bytes == b.bytes &&
        a.attempts == b.attempts && a.retired == b.retired &&
        a.attemptedCount == b.attemptedCount && a.cycles == b.cycles &&
        a.totalRetired == b.totalRetired && a.instructions == b.instructions &&
        sameSnapshot(a.terminal, b.terminal);
}

constexpr uint64_t kLinuxEntry = 0xFFFFFFFF80917670ULL;
constexpr uint64_t kSrsCtlPc = 0xFFFFFFFF8010C1E4ULL;
constexpr uint64_t kSrsCtlPa = 0x00010C1E4ULL;
constexpr uint32_t kSrsCtlWord = 0x40026002U;
constexpr uint64_t kDclzPc = 0xFFFFFFFF8010C384ULL;
constexpr uint64_t kDclzPa = 0x00010C384ULL;
constexpr uint32_t kAuthenticDclzWord = 0x70421024U;
constexpr uint64_t kRetiredBeforeSrsCtl = 158473;
constexpr uint64_t kRetiredBeforeDclz = 158521;
constexpr uint64_t kContinuationBudget = 1000000;
constexpr char kKernelSha256[] =
    "1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc";
constexpr char kPhase34CanonicalTraceSha256[] =
    "832429de72b9f33dd3ad30be34a9a9ea843c8894e6c6ad83c9fb7404d5c69ee";

Mips64ISAPlugin* pluginOf(VirtualMachine& vm);

int runAuthenticLinux(const std::filesystem::path& imagePath,
                      const std::filesystem::path& phase29Path,
                      const std::filesystem::path& phase33Path,
                      const std::filesystem::path& phase34ReplayPath,
                      const std::filesystem::path& phase34AcceptedPath,
                      const std::filesystem::path& outputPath) {
    if (std::filesystem::exists(outputPath)) {
        throw std::runtime_error("refusing to overwrite trace: " + outputPath.string());
    }
    const std::vector<uint8_t> image = readFile(imagePath);
    if (image.size() != 11013776) throw std::runtime_error("unexpected OpenWrt ELF size");

    const std::vector<std::string> phase29Lines = readLines(phase29Path);
    const std::vector<std::string> startup = linesOfType(phase29Lines, "instruction");
    const std::vector<std::string> phase33Lines = readLines(phase33Path);
    const std::vector<std::string> phase34Replay = readLines(phase34ReplayPath);
    const std::vector<std::string> phase34Accepted = readLines(phase34AcceptedPath);
    const std::vector<std::string> phase34Continuation =
        linesOfType(phase34Replay, "linux_continuation_instruction");
    const std::vector<std::string> phase34SrsRetirement =
        linesOfType(phase34Replay, "authentic_srsctl_retirement");
    const std::vector<std::string> phase34Frontier =
        linesOfType(phase34Replay, "authentic_srsctl_next_frontier");
    if (startup.size() != 256 || phase33Lines.size() != 4 ||
        phase33Lines[2].find("\"next_frontier\":\"0xffffffff8010c1e4\"") ==
            std::string::npos ||
        phase33Lines[3].find("\"instruction\":\"0x40026002\"") ==
            std::string::npos ||
        phase34Replay != phase34Accepted || phase34Replay.size() != 51 ||
        phase34Continuation.size() != 47 || phase34SrsRetirement.size() != 1 ||
        phase34Frontier.size() != 1) {
        throw std::runtime_error("accepted Phase 29/33/34 trace chain changed");
    }

    Logger::getInstance().setLogLevel(LogLevel::ERROR);
    VirtualMachine vm(static_cast<size_t>(kAuthenticRamBytes), "MIPS64");
    MaltaBootstrapConfig config;
    config.endianness = Mips64Endianness::Big;
    config.guestRamSize = kAuthenticRamBytes;
    config.prom.kernelImageName = imagePath.filename().string();
    config.prom.kernelCommandLine = "console=ttyS0,38400n8";
    std::string error;
    if (!vm.configureMips64MaltaElfHandoff(image.data(), image.size(), config, &error)) {
        throw std::runtime_error("Malta ELF handoff failed: " + error);
    }
    if (!vm.init()) throw std::runtime_error("production Malta VM initialization failed");
    CPUContext* context = vm.getCPUContext(0);
    Mips64ISAPlugin* plugin = pluginOf(vm);
    MaltaBootstrapBoard* board = vm.getMips64MaltaBootstrapBoard();
    if (!context || !plugin || !board || !board->Uart() || !board->ConsoleSink()) {
        throw std::runtime_error("production Malta VM components are unavailable");
    }
    Mips64Cpu& cpu = plugin->core();
    if (cpu.pc() != kLinuxEntry && cpu.pc() != 0xFFFFFFFFBFC00000ULL) {
        throw std::runtime_error("unexpected Malta ELF handoff PC");
    }

    for (size_t index = 0; index < startup.size(); ++index) {
        uint64_t physical = 0;
        std::array<uint8_t, 4> bytes{};
        const uint32_t word = fetchWord(vm, cpu, cpu.pc(), physical, bytes);
        const std::string& accepted = startup[index];
        if (!recordHas(accepted, "pc_va", hexValue(cpu.pc(), 16)) ||
            !recordHas(accepted, "pc_pa", hexValue(physical, 9)) ||
            !recordHas(accepted, "instruction", hexValue(word, 8)) ||
            vm.run(1) != 1) {
            throw std::runtime_error("Phase 29 authenticated startup prefix diverged");
        }
    }
    const uint64_t remaining = kRetiredBeforeSrsCtl - startup.size();
    if (vm.run(remaining) != remaining || cpu.pc() != kSrsCtlPc ||
        cpu.cp0Count() != kRetiredBeforeSrsCtl ||
        context->instructionsExecuted != kRetiredBeforeSrsCtl ||
        vm.getCyclesExecuted() != kRetiredBeforeSrsCtl) {
        throw std::runtime_error("authentic Linux prefix did not reach the Phase 34 frontier");
    }

    uint64_t srsPhysical = 0;
    std::array<uint8_t, 4> srsBytes{};
    const uint32_t srsWord = fetchWord(vm, cpu, cpu.pc(), srsPhysical, srsBytes);
    if (srsWord != kSrsCtlWord || srsPhysical != kSrsCtlPa ||
        srsBytes != std::array<uint8_t, 4>{{0x40, 0x02, 0x60, 0x02}} ||
        cpu.readGpr(2) != 0x000000000001228BULL ||
        cpu.cp0Status() != 0x00400080ULL || cpu.cp0Cause() != 0 ||
        cpu.cp0Epc() != 0 || cpu.cp0BadVAddr() != 0 || cpu.delayArmed()) {
        throw std::runtime_error("Phase 34 authentic SRSCtl prestate differs");
    }
    if (vm.run(1) != 1 || cpu.readGpr(2) != 0 || cpu.pc() != kSrsCtlPc + 4 ||
        cpu.cp0Count() != kRetiredBeforeSrsCtl + 1 ||
        context->instructionsExecuted != kRetiredBeforeSrsCtl + 1 ||
        vm.getCyclesExecuted() != kRetiredBeforeSrsCtl + 1 ||
        cpu.fault() != Mips64Fault::None || cpu.delayArmed()) {
        throw std::runtime_error("Phase 34 SRSCtl result did not reproduce");
    }

    for (const std::string& accepted : phase34Continuation) {
        uint64_t physical = 0;
        std::array<uint8_t, 4> bytes{};
        const uint64_t pcBefore = cpu.pc();
        const uint32_t word = fetchWord(vm, cpu, pcBefore, physical, bytes);
        const Mips64Decoded decoded = decodeInstruction(word);
        if (!decoded.valid || !recordHas(accepted, "pc", hexValue(pcBefore, 16)) ||
            !recordHas(accepted, "pa", hexValue(physical, 9)) ||
            !recordHas(accepted, "word", hexValue(word, 8)) ||
            !recordHas(accepted, "disassembly", cpu.disassemble(decoded)) ||
            vm.run(1) != 1) {
            throw std::runtime_error("Phase 34 Linux continuation diverged from accepted trace");
        }
    }
    if (cpu.pc() != kDclzPc || cpu.cp0Count() != kRetiredBeforeDclz ||
        context->instructionsExecuted != kRetiredBeforeDclz ||
        vm.getCyclesExecuted() != kRetiredBeforeDclz) {
        throw std::runtime_error("authentic execution did not reproduce the DCLZ frontier");
    }

    uint64_t physical = 0;
    std::array<uint8_t, 4> rawBytes{};
    const uint32_t word = fetchWord(vm, cpu, cpu.pc(), physical, rawBytes);
    const Mips64Decoded decoded = decodeInstruction(word);
    if (word != kAuthenticDclzWord || physical != kDclzPa ||
        rawBytes != std::array<uint8_t, 4>{{0x70, 0x42, 0x10, 0x24}} ||
        !decoded.valid || decoded.op != Mips64Op::Dclz || decoded.rs != 2 ||
        decoded.rt != 2 || decoded.rd != 2 || decoded.sa != 0 ||
        ((word >> 26) & 0x3FU) != 0x1C || (word & 0x3FU) != 0x24) {
        throw std::runtime_error("authentic DCLZ encoding or fetch bytes differ");
    }

    const uint64_t sourceBefore = cpu.readGpr(decoded.rs);
    const unsigned expected = referenceDclz(sourceBefore);
    const Gprs gprsBefore = gprsOf(cpu);
    const auto cp0Before = cp0ExceptCount(cpu);
    const auto reservationBefore = cpu.reservationState();
    const auto tlbBefore = tlbOf(cpu);
    const uint64_t hiBefore = cpu.hi();
    const uint64_t loBefore = cpu.lo();
    const uint64_t countBefore = cpu.cp0Count();
    const uint64_t cyclesBefore = vm.getCyclesExecuted();
    const uint64_t retiredBefore = context->instructionsExecuted;
    if (cpu.delayArmed() || countBefore != kRetiredBeforeDclz ||
        cyclesBefore != kRetiredBeforeDclz || retiredBefore != kRetiredBeforeDclz ||
        cp0Before[0] != 0x00400080ULL || cp0Before[1] != 0 ||
        cp0Before[2] != 0 || cp0Before[4] != 0) {
        throw std::runtime_error("authentic DCLZ prestate counters or CP0 differ");
    }
    const Mips64FullVmSnapshot before = capture(vm);
    if (before.formatVersion != Mips64FullVmSnapshot::kFormatVersion || before.cpuComponentVersion != 6 ||
        before.cpus[0].architecturalState.size() != 1001 ||
        before.memoryComponentVersion != 2 || before.uartComponentVersion != 4 ||
        before.irqRoutingComponentVersion != 1 ||
        before.ramSize != kAuthenticRamBytes ||
        before.romSize != 4194304) {
        throw std::runtime_error("authentic pre-DCLZ full-VM snapshot metadata differs");
    }

    if (vm.run(1) != 1 || cpu.readGpr(2) != expected || cpu.pc() != kDclzPc + 4 ||
        cpu.cp0Count() != countBefore + 1 || vm.getCyclesExecuted() != cyclesBefore + 1 ||
        context->instructionsExecuted != retiredBefore + 1 || cpu.delayArmed() ||
        cpu.fault() != Mips64Fault::None || Mips64Cpu::faultEntersException(cpu.fault()) ||
        expected > 64 || cp0ExceptCount(cpu) != cp0Before ||
        cpu.hi() != hiBefore || cpu.lo() != loBefore ||
        !sameReservation(reservationBefore, cpu.reservationState()) ||
        !sameTlb(cpu, tlbBefore)) {
        throw std::runtime_error("production VM did not retire authentic DCLZ correctly");
    }
    const Gprs gprsAfter = gprsOf(cpu);
    for (unsigned index = 0; index < kNumGpr; ++index) {
        const uint64_t wanted = index == decoded.rd && index != 0
            ? static_cast<uint64_t>(expected) : gprsBefore[index];
        if (gprsAfter[index] != wanted) {
            throw std::runtime_error("authentic DCLZ changed an unrelated GPR");
        }
    }
    const Mips64FullVmSnapshot after = capture(vm);
    const bool authenticRamUnchanged =
        samePhysicalMemory(before.physicalMemory, after.physicalMemory);
    const bool authenticNonCpuUnchanged = sameNonCpuState(before, after);
    if (!authenticRamUnchanged || !authenticNonCpuUnchanged) {
        throw std::runtime_error(std::string("authentic DCLZ changed VM state (RAM=") +
            (authenticRamUnchanged ? "same" : "different") + ", non-CPU=" +
            (authenticNonCpuUnchanged ? "same" : "different") + ", changed=" +
            describeNonCpuChanges(before, after) + ")");
    }
    const uint64_t dclzValueAfter = cpu.readGpr(2);
    const uint64_t dclzPcAfter = cpu.pc();
    const uint64_t dclzCountAfter = cpu.cp0Count();
    const uint64_t dclzCyclesAfter = vm.getCyclesExecuted();
    const uint64_t dclzRetiredAfter = context->instructionsExecuted;

    if (!vm.restoreMips64FullSnapshot(before, &error) || !error.empty() ||
        cpu.pc() != kDclzPc || cpu.cp0Count() != countBefore ||
        context->instructionsExecuted != retiredBefore ||
        vm.getCyclesExecuted() != cyclesBefore || vm.run(1) != 1) {
        throw std::runtime_error("authentic pre-DCLZ snapshot replay could not run");
    }
    const Mips64FullVmSnapshot replay = capture(vm);
    if (!sameSnapshot(after, replay) || cpu.readGpr(2) != expected ||
        cpu.pc() != kDclzPc + 4 || cpu.cp0Count() != countBefore + 1 ||
        context->instructionsExecuted != retiredBefore + 1) {
        throw std::runtime_error("authentic DCLZ full-VM snapshot replay diverged");
    }

    const Mips64FullVmSnapshot beforeRejectedRestore = capture(vm);
    Mips64FullVmSnapshot invalidSnapshot = before;
    invalidSnapshot.integrityChecksum ^= 1ULL;
    error.clear();
    if (vm.restoreMips64FullSnapshot(invalidSnapshot, &error) || error.empty() ||
        !sameSnapshot(beforeRejectedRestore, capture(vm))) {
        throw std::runtime_error("invalid full-VM snapshot rejection was not transactional");
    }

    const Continuation first = continueLinux(vm, cpu, *context, kContinuationBudget);
    if (!vm.restoreMips64FullSnapshot(after, &error) || !error.empty()) {
        throw std::runtime_error("could not restore authentic post-DCLZ snapshot");
    }
    const Continuation second = continueLinux(vm, cpu, *context, kContinuationBudget);
    if (!sameContinuation(first, second)) {
        throw std::runtime_error("authentic bounded Linux continuation replay diverged");
    }

    const auto uart = board->Uart()->CaptureSnapshot();
    const auto console = board->ConsoleSink()->CaptureSnapshot();
    std::ofstream trace(outputPath, std::ios::binary | std::ios::out | std::ios::trunc);
    if (!trace) throw std::runtime_error("cannot create DCLZ trace: " + outputPath.string());
    trace << "{\"type\":\"authenticated_openwrt_elf\",\"source_url\":"
          << "\"https://downloads.openwrt.org/releases/24.10.4/targets/malta/be64/"
          << "openwrt-24.10.4-malta-be64-vmlinux.elf\",\"recovery_path\":\""
          << imagePath.generic_string() << "\",\"size_bytes\":" << image.size()
          << ",\"sha256\":\"" << kKernelSha256
          << "\",\"elf_entry\":\"0xffffffff80917670\",\"loaded_by_production_elf_loader\":true}\n";
    trace << "{\"type\":\"phase34_replay\",\"accepted_trace_records\":"
          << phase34Replay.size() << ",\"phase34_replay_matches_historical_lines\":true"
          << ",\"phase34_trace_canonical_lf_sha256\":\""
          << kPhase34CanonicalTraceSha256 << "\",\"srscctl_result\":\"0x0000000000000000\""
          << ",\"pc_before_dclz\":\"" << hexValue(kDclzPc, 16)
          << "\",\"retired_before_dclz\":" << kRetiredBeforeDclz << "}\n";
    trace << "{\"type\":\"authentic_dclz_prestate\",\"pc_va\":\""
          << hexValue(kDclzPc, 16) << "\",\"fetch_pa\":\""
          << hexValue(physical, 9) << "\",\"raw_bytes_be\":\"70421024\""
          << ",\"word\":\"" << hexValue(word, 8) << "\",\"opcode\":28"
          << ",\"rs\":2,\"rt\":2,\"rd\":2,\"sa\":0,\"function\":36"
          << ",\"disassembly\":\"" << cpu.disassemble(decoded)
          << "\",\"source_v0\":\"" << hexValue(sourceBefore, 16)
          << "\",\"destination_v0_before\":\"" << hexValue(gprsBefore[2], 16)
          << "\",\"independent_expected_count\":" << expected
          << ",\"status\":\"" << hexValue(cp0Before[0], 16)
          << "\",\"cause\":\"" << hexValue(cp0Before[1], 16)
          << "\",\"epc\":\"" << hexValue(cp0Before[2], 16)
          << "\",\"count\":" << countBefore
          << ",\"vm_cycles\":" << cyclesBefore
          << ",\"retired\":" << retiredBefore
          << ",\"delay_armed\":false,\"snapshot_format\":3,\"cpu_version\":6"
          << ",\"cpu_bytes\":1001,\"memory_version\":2,\"uart_version\":4"
          << ",\"irq_version\":1,\"gprs_before\":[";
    for (size_t index = 0; index < gprsBefore.size(); ++index) {
        if (index != 0) trace << ',';
        trace << '\"' << hexValue(gprsBefore[index], 16) << '\"';
    }
    trace << "],\"reservation_before\":{\"valid\":"
          << (reservationBefore.valid ? "true" : "false")
          << ",\"size\":" << static_cast<unsigned>(reservationBefore.size)
          << ",\"cache_attribute\":"
          << static_cast<unsigned>(reservationBefore.cacheAttribute)
          << ",\"virtual_address\":\""
          << hexValue(reservationBefore.virtualAddress, 16)
          << "\",\"physical_address\":\""
          << hexValue(reservationBefore.physicalAddress, 16)
          << "\",\"backing_id\":\""
          << hexValue(reservationBefore.backingId, 16)
          << "\",\"granule_offset\":\""
          << hexValue(reservationBefore.granuleOffset, 16)
          << "\",\"generation\":\""
          << hexValue(reservationBefore.generation, 16) << "\"}"
          << ",\"snapshot_checksum\":\""
          << hexValue(before.integrityChecksum, 16) << "\"}\n";
    trace << "{\"type\":\"authentic_dclz_retirement\",\"observed_v0\":\""
          << hexValue(dclzValueAfter, 16) << "\",\"expected_count\":" << expected
          << ",\"pc_after\":\"" << hexValue(dclzPcAfter, 16)
          << "\",\"count_after\":" << dclzCountAfter
          << ",\"vm_cycles_after\":" << dclzCyclesAfter
          << ",\"retired_after\":" << dclzRetiredAfter
          << ",\"no_exception\":true,\"other_gprs_unchanged\":true"
          << ",\"cp0_unchanged_except_count\":true,\"hi_lo_tlb_reservation_unchanged\":true"
          << ",\"ram_devices_and_irq_unchanged\":true,\"full_vm_snapshot_replay\":true"
          << ",\"invalid_snapshot_rejection_transactional\":true"
          << ",\"post_snapshot_checksum\":\""
          << hexValue(after.integrityChecksum, 16) << "\"}\n";
    for (const std::string& line : first.instructions) trace << line << '\n';
    trace << "{\"type\":\"authentic_linux_continuation_summary\","
          << "\"total_retired\":" << first.totalRetired
          << ",\"retired_since_linux_entry\":"
          << (first.totalRetired >= 17 ? first.totalRetired - 17 : 0)
          << ",\"retired_after_dclz\":" << first.retired
          << ",\"attempts_after_dclz\":" << first.attempts
          << ",\"next_frontier\":\"" << hexValue(first.pc, 16)
          << "\",\"next_fetch_pa\":\"" << hexValue(first.physical, 9)
          << "\",\"next_word\":\"" << hexValue(first.word, 8)
          << "\",\"stop_reason\":\"" << first.reason
          << "\",\"stop_detail\":\"" << first.detail
          << "\",\"pre_stop_count\":" << first.attemptedCount
          << ",\"pre_stop_cycles\":" << first.cycles
          << ",\"pre_stop_retired\":" << first.totalRetired
          << ",\"terminal_snapshot_replay_verified\":true"
          << ",\"uart_tx_bytes\":" << uart.transmitCount
          << ",\"uart_rx_fifo_bytes\":" << uart.receiveFifo.size()
          << ",\"console_bytes\":" << console.bytes.size()
          << ",\"console_sequence\":" << console.sequence
          << ",\"mmio_observation\":\"not instrumented\""
          << ",\"budget\":" << kContinuationBudget << "}\n";
    const Mips64Decoded nextDecoded = decodeInstruction(first.word);
    trace << "{\"type\":\"authentic_linux_next_frontier\",\"pc_va\":\""
          << hexValue(first.pc, 16) << "\",\"fetch_pa\":\""
          << hexValue(first.physical, 9) << "\",\"raw_bytes_be\":\"";
    for (uint8_t byte : first.bytes) {
        trace << std::hex << std::setw(2) << std::setfill('0') << unsigned(byte);
    }
    trace << std::dec << "\",\"word\":\"" << hexValue(first.word, 8)
          << "\",\"decode_valid\":" << (nextDecoded.valid ? "true" : "false")
          << ",\"decode_fault\":\"" << Mips64Cpu::faultName(nextDecoded.fault)
          << "\",\"decode_detail\":\"" << nextDecoded.error
          << "\",\"architectural_exception\":"
          << (first.reason == "architectural_exception" ? "true" : "false")
          << ",\"delay_armed\":" << (cpu.delayArmed() ? "true" : "false")
          << ",\"status\":\"" << hexValue(cpu.cp0Status(), 16)
          << "\",\"cause\":\"" << hexValue(cpu.cp0Cause(), 16)
          << "\",\"epc\":\"" << hexValue(cpu.cp0Epc(), 16)
          << "\",\"badvaddr\":\"" << hexValue(cpu.cp0BadVAddr(), 16) << "\"}\n";
    trace.close();
    if (!trace) throw std::runtime_error("failed writing DCLZ continuation trace");

    std::cout << "DCLZ: PC=" << hexValue(kDclzPc, 16)
              << " PA=" << hexValue(physical, 9)
              << " source=" << hexValue(sourceBefore, 16)
              << " result=" << hexValue(dclzValueAfter, 16)
              << " retired=" << first.totalRetired
              << " next=" << hexValue(first.pc, 16)
              << " reason=" << first.reason << " replay=true\n";
    return 0;
}

Mips64ISAPlugin* pluginOf(VirtualMachine& vm) {
    CPUContext* context = vm.getCPUContext(0);
    return context && context->isaPlugin
        ? dynamic_cast<Mips64ISAPlugin*>(context->isaPlugin.get()) : nullptr;
}

std::unique_ptr<VirtualMachine> makeTestVm(Mips64Endianness endian) {
    auto vm = std::make_unique<VirtualMachine>(static_cast<size_t>(kRamBytes), "MIPS64");
    MaltaBootstrapConfig config;
    config.endianness = endian;
    config.guestRamSize = kRamBytes;
    vm->configureMips64MaltaBootstrap(config);
    if (!vm->init()) throw std::runtime_error("synthetic Malta VM initialization failed");
    return vm;
}

void runEncodedCase(Mips64Endianness endian, uint64_t source,
                    unsigned srcReg, unsigned dstReg) {
    Memory memory(0x10000);
    Mips64Cpu cpu(endian);
    cpu.setPc(kTestPc);
    cpu.setHi(0x0123456789ABCDEFULL);
    cpu.setLo(0xFEDCBA9876543210ULL);
    for (unsigned i = 1; i < kNumGpr; ++i) {
        cpu.writeGpr(i, 0x1020304050607080ULL + i);
    }
    cpu.writeGpr(srcReg, source);
    const uint32_t word = encodeDclz(srcReg, dstReg, dstReg);
    storeWord(memory, kTestPa, word, endian);
    const std::array<uint8_t, 4> rawBefore = [&] {
        std::array<uint8_t, 4> bytes{};
        memory.Read(kTestPa, bytes.data(), bytes.size());
        return bytes;
    }();

    const Gprs beforeGprs = gprsOf(cpu);
    const auto beforeCp0 = cp0ExceptCount(cpu);
    const auto beforeReservation = cpu.reservationState();
    const auto beforeTlb = tlbOf(cpu);
    const uint64_t beforeHi = cpu.hi();
    const uint64_t beforeLo = cpu.lo();
    const uint64_t beforeCount = cpu.cp0Count();
    const auto encoded = cpu.serialize();

    CHECK(decodeInstruction(word).valid);
    CHECK(cpu.step(memory) == Mips64StepResult::Continue);
    const unsigned expected = referenceDclz(source);
    CHECK(expected <= 64);
    CHECK(cpu.readGpr(dstReg) == (dstReg == 0 ? 0ULL : expected));
    CHECK(cpu.pc() == kTestPc + 4);
    CHECK(cpu.cp0Count() == beforeCount + 1);
    CHECK(cpu.cp0Status() == beforeCp0[0] && cpu.cp0Cause() == beforeCp0[1]);
    CHECK(cpu.fault() == Mips64Fault::None && !cpu.delayArmed());
    CHECK(cpu.hi() == beforeHi && cpu.lo() == beforeLo);
    CHECK(sameReservation(beforeReservation, cpu.reservationState()));
    CHECK(sameTlb(cpu, beforeTlb));
    CHECK(cp0ExceptCount(cpu) == beforeCp0);
    const Gprs afterGprs = gprsOf(cpu);
    for (unsigned i = 0; i < kNumGpr; ++i) {
        const uint64_t expectedGpr = i == dstReg && i != 0 ? expected : beforeGprs[i];
        CHECK(afterGprs[i] == expectedGpr);
    }
    std::array<uint8_t, 4> rawAfter{};
    memory.Read(kTestPa, rawAfter.data(), rawAfter.size());
    CHECK(rawAfter == rawBefore);

    Mips64Cpu replay(endian);
    CHECK(replay.deserialize(encoded.data(), encoded.size()));
    Memory replayMemory(0x10000);
    storeWord(replayMemory, kTestPa, word, endian);
    CHECK(replay.step(replayMemory) == Mips64StepResult::Continue);
    CHECK(replay.serialize() == cpu.serialize());

}

void testEncodingAndNames() {
    constexpr uint32_t authentic = 0x70421024U;
    const Mips64Decoded decoded = decodeInstruction(authentic);
    CHECK(authentic == encodeDclz(2, 2, 2));
    CHECK((authentic >> 26) == 0x1C);
    CHECK((authentic & 0x3F) == 0x24);
    CHECK(decoded.valid && decoded.op == Mips64Op::Dclz);
    CHECK(decoded.rs == 2 && decoded.rt == 2 && decoded.rd == 2 && decoded.sa == 0);
    CHECK(Mips64Cpu{}.disassemble(decoded) == "dclz $2, $2");
    CHECK(std::string(Mips64Cpu::opName(Mips64Op::Dclz)) == "dclz");

    const Mips64Decoded malformedSa = decodeInstruction(encodeDclz(2, 2, 2, 1));
    CHECK(!malformedSa.valid && malformedSa.fault == Mips64Fault::ReservedInstruction);
    CHECK(malformedSa.error == "reserved DCLZ shift amount must be zero");

    const Mips64Decoded unpredictable = decodeInstruction(encodeDclz(2, 3, 4));
    CHECK(!unpredictable.valid &&
          unpredictable.fault == Mips64Fault::UnsupportedInstruction);
    CHECK(unpredictable.error ==
          "UNPREDICTABLE DCLZ fields: rt=3 rd=4 (must match)");

    for (const unsigned funct : {0x00U, 0x02U, 0x20U, 0x21U, 0x25U, 0x3FU}) {
        const Mips64Decoded other = decodeInstruction(encodeSpecial2(2, 2, 2, 0, funct));
        CHECK(!other.valid && other.fault == Mips64Fault::UnsupportedInstruction);
    }
    const Mips64Decoded reserved = decodeInstruction(encodeSpecial2(2, 2, 2, 0, 0x22));
    CHECK(!reserved.valid && reserved.fault == Mips64Fault::ReservedInstruction);
}

void runKnownResultCase(Mips64Endianness endian, uint64_t source,
                        unsigned expected) {
    Memory memory(0x10000);
    Mips64Cpu cpu(endian);
    cpu.setPc(kTestPc);
    cpu.writeGpr(2, source);
    storeWord(memory, kTestPa, encodeDclz(2, 2, 2), endian);
    CHECK(cpu.step(memory) == Mips64StepResult::Continue);
    CHECK(cpu.readGpr(2) == expected);
    CHECK(cpu.pc() == kTestPc + 4);
}

void testArchitecturalResults(Mips64Endianness endian) {
    const std::array<std::pair<uint64_t, unsigned>, 9> specifiedResults{{
        {0x0000000000000000ULL, 64},
        {0x0000000000000001ULL, 63},
        {0x0000000000000002ULL, 62},
        {0x0000000080000000ULL, 32},
        {0x0000000100000000ULL, 31},
        {0x00000000FFFFFFFFULL, 32},
        {0x7FFFFFFFFFFFFFFFULL, 1},
        {0x8000000000000000ULL, 0},
        {0xFFFFFFFFFFFFFFFFULL, 0},
    }};
    for (const auto& [source, expected] : specifiedResults) {
        runKnownResultCase(endian, source, expected);
    }

    std::vector<uint64_t> cases{
        0x0000000000000000ULL,
        0x0000000000000001ULL,
        0x0000000000000002ULL,
        0x0000000080000000ULL,
        0x0000000100000000ULL,
        0x00000000FFFFFFFFULL,
        0x7FFFFFFFFFFFFFFFULL,
        0x8000000000000000ULL,
        0xFFFFFFFFFFFFFFFFULL,
        0xAAAAAAAAAAAAAAAAULL,
        0x5555555555555555ULL,
        0x00000000A5A5A5A5ULL,
        0xA5A5A5A500000000ULL,
        0x00000000000000FFULL,
        0xFF00000000000000ULL,
    };
    for (unsigned bit = 0; bit < 64; ++bit) {
        cases.push_back(uint64_t{1} << bit);
    }
    for (const uint64_t source : cases) {
        runEncodedCase(endian, source, 5, 9);
    }
    // Source/destination alias is the authentic architectural form.
    runEncodedCase(endian, 0x0000000100000000ULL, 2, 2);
    // Source and destination can differ when rt and rd match each other.
    runEncodedCase(endian, 0x0000000080000000ULL, 4, 7);
    // $zero is immutable as either destination or source.
    runEncodedCase(endian, 0x8000000000000000ULL, 5, 0);
    runEncodedCase(endian, 0, 0, 7);
}

void testUnpredictableAndReservedExecution(Mips64Endianness endian) {
    Memory memory(0x10000);
    Mips64Cpu cpu(endian);
    cpu.setPc(kTestPc);
    cpu.writeGpr(2, 0x123456789ABCDEF0ULL);
    cpu.writeGpr(4, 0xCAFEBABE11223344ULL);
    const uint32_t unpredictableWord = encodeDclz(2, 3, 4);
    storeWord(memory, kTestPa, unpredictableWord, endian);
    const uint64_t oldDestination = cpu.readGpr(4);
    const uint64_t oldPc = cpu.pc();
    std::array<uint8_t, 4> rawBefore{};
    memory.Read(kTestPa, rawBefore.data(), rawBefore.size());
    CHECK(cpu.step(memory) == Mips64StepResult::Fault);
    CHECK(cpu.fault() == Mips64Fault::UnsupportedInstruction);
    CHECK(!Mips64Cpu::faultEntersException(cpu.fault()));
    CHECK(cpu.lastError() == "UNPREDICTABLE DCLZ fields: rt=3 rd=4 (must match)");
    CHECK(cpu.readGpr(4) == oldDestination && cpu.pc() == oldPc);
    CHECK(cpu.cp0Count() == 1);
    std::array<uint8_t, 4> rawAfter{};
    memory.Read(kTestPa, rawAfter.data(), rawAfter.size());
    CHECK(rawAfter == rawBefore);

    Mips64Cpu malformed(endian);
    malformed.setPc(kTestPc);
    malformed.writeGpr(2, 0xFEDCBA9876543210ULL);
    storeWord(memory, kTestPa, encodeDclz(2, 2, 2, 1), endian);
    const uint64_t oldV0 = malformed.readGpr(2);
    CHECK(malformed.step(memory) == Mips64StepResult::Fault);
    CHECK(malformed.fault() == Mips64Fault::ReservedInstruction);
    CHECK(Mips64Cpu::faultEntersException(malformed.fault()));
    CHECK(malformed.readGpr(2) == oldV0);
    CHECK(malformed.cp0Count() == 1);
}

void testFullVmSnapshotReplay(Mips64Endianness endian) {
    auto vm = makeTestVm(endian);
    Mips64ISAPlugin* plugin = pluginOf(*vm);
    CPUContext* context = vm->getCPUContext(0);
    CHECK(plugin != nullptr && context != nullptr);
    if (!plugin || !context) return;
    Mips64Cpu& cpu = plugin->core();
    cpu.writeGpr(2, 0);
    cpu.writeGpr(7, 0x0123456789ABCDEFULL);
    const uint32_t word = encodeDclz(2, 7, 7);
    storeWord(vm->getMemory(), kTestPa, word, endian);
    vm->setEntryPoint(kTestPc);
    const Mips64FullVmSnapshot before = capture(*vm);
    CHECK(before.formatVersion == Mips64FullVmSnapshot::kFormatVersion && before.cpuComponentVersion == 6);
    CHECK(before.cpus[0].architecturalState.size() == 1001);

    const Gprs beforeGprs = gprsOf(cpu);
    const auto beforeCp0 = cp0ExceptCount(cpu);
    const auto beforeReservation = cpu.reservationState();
    const auto beforeTlb = tlbOf(cpu);
    const uint64_t beforeHi = cpu.hi();
    const uint64_t beforeLo = cpu.lo();
    CHECK(vm->run(1) == 1);
    CHECK(cpu.readGpr(7) == 64 && cpu.pc() == kTestPc + 4);
    CHECK(cpu.cp0Count() == 1 && context->instructionsExecuted == 1);
    CHECK(cpu.fault() == Mips64Fault::None && !cpu.delayArmed());
    CHECK(cpu.cp0Status() == beforeCp0[0] && cpu.cp0Cause() == beforeCp0[1]);
    CHECK(cp0ExceptCount(cpu) == beforeCp0);
    CHECK(cpu.hi() == beforeHi && cpu.lo() == beforeLo);
    CHECK(sameReservation(beforeReservation, cpu.reservationState()));
    CHECK(sameTlb(cpu, beforeTlb));
    const Gprs afterGprs = gprsOf(cpu);
    for (unsigned i = 0; i < kNumGpr; ++i) {
        CHECK(afterGprs[i] == (i == 7 ? 64ULL : beforeGprs[i]));
    }
    const Mips64FullVmSnapshot after = capture(*vm);
    CHECK(samePhysicalMemory(before.physicalMemory, after.physicalMemory));

    std::string error;
    CHECK(vm->restoreMips64FullSnapshot(before, &error) && error.empty());
    CHECK(cpu.readGpr(7) == 0x0123456789ABCDEFULL && context->instructionsExecuted == 0);
    CHECK(vm->run(1) == 1);
    const Mips64FullVmSnapshot replay = capture(*vm);
    CHECK(cpu.readGpr(7) == 64 && sameSnapshot(after, replay));

    const Mips64FullVmSnapshot beforeRejectedRestore = capture(*vm);
    Mips64FullVmSnapshot invalid = before;
    invalid.integrityChecksum ^= 1ULL;
    error.clear();
    CHECK(!vm->restoreMips64FullSnapshot(invalid, &error) && !error.empty());
    const Mips64FullVmSnapshot afterRejectedRestore = capture(*vm);
    CHECK(sameSnapshot(beforeRejectedRestore, afterRejectedRestore));
}

void testBranchDelayDclz(Mips64Endianness endian, bool taken) {
    auto vm = makeTestVm(endian);
    Mips64ISAPlugin* plugin = pluginOf(*vm);
    CPUContext* context = vm->getCPUContext(0);
    CHECK(plugin != nullptr && context != nullptr);
    if (!plugin || !context) return;
    Mips64Cpu& cpu = plugin->core();
    cpu.writeGpr(1, 0xAA);
    cpu.writeGpr(2, 0x0000000080000000ULL);
    const uint32_t branch = encodeI(taken ? 0x04U : 0x05U, 1, 1, 2);
    const uint32_t dclz = encodeDclz(2, 3, 3);
    storeWord(vm->getMemory(), kTestPa, branch, endian);
    storeWord(vm->getMemory(), kTestPa + 4, dclz, endian);
    storeWord(vm->getMemory(), kTestPa + 8, 0, endian);
    vm->setEntryPoint(kTestPc);
    CHECK(vm->run(1) == 1);
    CHECK(cpu.delayArmed() && cpu.pc() == kTestPc + 4);
    CHECK(vm->run(1) == 1);
    CHECK(cpu.readGpr(3) == 32);
    CHECK(!cpu.delayArmed());
    CHECK(cpu.pc() == (taken ? kTestPc + 12 : kTestPc + 8));
    CHECK(cpu.cp0Count() == 2 && context->instructionsExecuted == 2);
    CHECK(cpu.fault() == Mips64Fault::None);
}

void runFocusedTests() {
    testEncodingAndNames();
    for (const Mips64Endianness endian :
         {Mips64Endianness::Big, Mips64Endianness::Little}) {
        testArchitecturalResults(endian);
        testUnpredictableAndReservedExecution(endian);
        testFullVmSnapshotReplay(endian);
        testBranchDelayDclz(endian, true);
        testBranchDelayDclz(endian, false);
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 8 && std::string(argv[1]) == "--continue-authentic-kernel") {
            return runAuthenticLinux(argv[2], argv[3], argv[4], argv[5], argv[6], argv[7]);
        }
        if (argc != 1) {
            std::cerr << "Usage: test_mips64_dclz [--continue-authentic-kernel <ELF> "
                         "<phase29-trace> <phase33-trace> <phase34-replay> "
                         "<phase34-accepted> <output-jsonl>]\n";
            return 2;
        }
        Logger::getInstance().setLogLevel(LogLevel::ERROR);
        runFocusedTests();
        std::cout << "test_mips64_dclz: " << gPass << " passed, " << gFail
                  << " failed\n";
        return gFail == 0 ? 0 : 1;
    } catch (const std::exception& exception) {
        std::cerr << "test_mips64_dclz: " << exception.what() << "\n";
        return 1;
    }
}
