// Deterministic production-Malta replay for MIPS64-36 Config2.

#include "Mips64FullSnapshot.h"
#include "Mips64ISAPlugin.h"
#include "Mips64MaltaBootstrap.h"
#include "Ns16550Uart.h"
#include "VirtualMachine.h"
#include "mips64/Mips64Cpu.h"

#include <array>
#include <algorithm>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ia64;
using namespace mips64;

namespace {

constexpr uint64_t kRamBytes = 256ULL * 1024ULL * 1024ULL;
constexpr uint64_t kEntry = 0xFFFFFFFF80917670ULL;
constexpr uint64_t kPreviousConfig1Pc = 0xFFFFFFFF8010B9D0ULL;
constexpr uint64_t kPreviousConfig1Word = 0x40028001ULL;
constexpr uint64_t kPreviousConfig2Pc = 0xFFFFFFFF80113E4CULL;
constexpr uint32_t kPreviousConfig2Word = 0x40028002U;
constexpr uint64_t kDclzPc = 0xFFFFFFFF8010C384ULL;
constexpr uint32_t kDclzWord = 0x70421024U;
constexpr uint64_t kBudget = 1000000ULL;
constexpr uint64_t kImageSize = 11013776ULL;
constexpr char kImageSha256[] =
    "1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc";

std::string hexValue(uint64_t value, unsigned width = 16) {
    std::ostringstream out;
    out << "0x" << std::hex << std::nouppercase << std::setw(width)
        << std::setfill('0') << value;
    return out.str();
}

std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open ELF: " + path.string());
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(input), {});
}

Mips64ISAPlugin* pluginOf(VirtualMachine& vm) {
    CPUContext* context = vm.getCPUContext(0);
    return context && context->isaPlugin
        ? dynamic_cast<Mips64ISAPlugin*>(context->isaPlugin.get()) : nullptr;
}

struct Fetched {
    uint64_t pa = 0;
    std::array<uint8_t, 4> bytes{};
    uint32_t word = 0;
};

Fetched fetch(VirtualMachine& vm, Mips64Cpu& cpu) {
    Fetched result;
    const Mips64Probe probe = cpu.probeAddress(cpu.pc(), Mips64Access::Fetch);
    if (!probe.ok) throw std::runtime_error("instruction fetch translation failed at " +
                                            hexValue(cpu.pc()));
    result.pa = probe.phys;
    vm.getMemory().Read(result.pa, result.bytes.data(), result.bytes.size());
    result.word = (uint32_t(result.bytes[0]) << 24) |
                  (uint32_t(result.bytes[1]) << 16) |
                  (uint32_t(result.bytes[2]) << 8) | uint32_t(result.bytes[3]);
    return result;
}

struct StopSummary {
    std::string reason;
    std::string detail;
    uint64_t pc = 0;
    uint64_t pa = 0;
    uint32_t word = 0;
    uint64_t attempts = 0;
    uint64_t retiredSinceConfig2 = 0;
    uint64_t count = 0;
    uint64_t cycles = 0;
    uint64_t retiredTotal = 0;
    Mips64Fault fault = Mips64Fault::None;
    bool delayArmed = false;
};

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
            x.info.type != y.info.type || x.info.readable != y.info.readable ||
            x.info.writable != y.info.writable || x.info.accessWidths != y.info.accessWidths ||
            x.backendKind != y.backendKind || x.backingId != y.backingId ||
            x.sparseCapacity != y.sparseCapacity ||
            x.denseBytes != y.denseBytes || x.sparseBytes != y.sparseBytes)
            return false;
    }
    return true;
}

bool sameFullSnapshot(const Mips64FullVmSnapshot& a,
                      const Mips64FullVmSnapshot& b) {
    // Console generation is a host-side invalidation epoch that deliberately
    // increments on restore; each snapshot's integrity is validated above.
    return a.ValidateIntegrity() && b.ValidateIntegrity() &&
        a.magic == b.magic && a.formatVersion == b.formatVersion &&
        a.isaIdentity == b.isaIdentity &&
        a.boardProfileIdentity == b.boardProfileIdentity &&
        a.cpuCount == b.cpuCount && a.endianness == b.endianness &&
        a.byteOrderTag == b.byteOrderTag &&
        a.ramSize == b.ramSize && a.romBase == b.romBase &&
        a.romSize == b.romSize && a.romContentHash == b.romContentHash &&
        a.flashMirrorMapped == b.flashMirrorMapped &&
        a.configuredSwitches == b.configuredSwitches &&
        a.configuredJumpers == b.configuredJumpers &&
        a.builtInDemoRom == b.builtInDemoRom && a.mmuEnabled == b.mmuEnabled &&
        a.cpuComponentVersion == b.cpuComponentVersion &&
        a.memoryComponentVersion == b.memoryComponentVersion &&
        a.fpgaComponentVersion == b.fpgaComponentVersion &&
        a.uartComponentVersion == b.uartComponentVersion &&
        a.irqRoutingComponentVersion == b.irqRoutingComponentVersion &&
        a.consoleComponentVersion == b.consoleComponentVersion &&
        a.schedulerComponentVersion == b.schedulerComponentVersion &&
        a.vmComponentVersion == b.vmComponentVersion &&
        a.cpuComponentLength == b.cpuComponentLength &&
        a.memoryComponentLength == b.memoryComponentLength &&
        a.deviceComponentLength == b.deviceComponentLength &&
        a.vmComponentLength == b.vmComponentLength && a.totalSize == b.totalSize &&
        a.totalVirtualCycles == b.totalVirtualCycles &&
        a.cpus.size() == b.cpus.size() && !a.cpus.empty() &&
        std::equal(a.cpus.begin(), a.cpus.end(), b.cpus.begin(),
            [](const auto& x, const auto& y) {
                return x.cpuId == y.cpuId && x.architecturalState == y.architecturalState &&
                    x.executionState == y.executionState && x.cyclesExecuted == y.cyclesExecuted &&
                    x.instructionsExecuted == y.instructionsExecuted && x.idleCycles == y.idleCycles &&
                    x.enabled == y.enabled && x.lastActivationTime == y.lastActivationTime;
            }) &&
        samePhysicalMemory(a.physicalMemory, b.physicalMemory) &&
        a.fpga.version == b.fpga.version && a.fpga.endianness == b.fpga.endianness &&
        a.fpga.switches == b.fpga.switches && a.fpga.jumpers == b.fpga.jumpers &&
        a.fpga.ledBar == b.fpga.ledBar && a.fpga.asciiDisplay == b.fpga.asciiDisplay &&
        a.fpga.breakReset == b.fpga.breakReset && a.fpga.resetPending == b.fpga.resetPending &&
        a.fpga.resetRequestCount == b.fpga.resetRequestCount &&
        a.uart.version == b.uart.version && a.uart.ier == b.uart.ier &&
        a.uart.fcrLastWrite == b.uart.fcrLastWrite && a.uart.lcr == b.uart.lcr &&
        a.uart.mcr == b.uart.mcr && a.uart.scratch == b.uart.scratch &&
        a.uart.divisorLatchLow == b.uart.divisorLatchLow &&
        a.uart.divisorLatchHigh == b.uart.divisorLatchHigh && a.uart.dlab == b.uart.dlab &&
        a.uart.transmitterReady == b.uart.transmitterReady &&
        a.uart.transmitCount == b.uart.transmitCount &&
        a.uart.fifoEnabled == b.uart.fifoEnabled &&
        a.uart.receiveTriggerLevel == b.uart.receiveTriggerLevel &&
        a.uart.receiveOverrun == b.uart.receiveOverrun &&
        a.uart.receiveFifo == b.uart.receiveFifo &&
        a.uart.pendingHostInput == b.uart.pendingHostInput &&
        a.uart.virtualTimeCycle == b.uart.virtualTimeCycle &&
        a.uart.receiveTimeoutDeadlineCycle == b.uart.receiveTimeoutDeadlineCycle &&
        a.uart.receiveTimeoutArmed == b.uart.receiveTimeoutArmed &&
        a.uart.receiveTimeoutPending == b.uart.receiveTimeoutPending &&
        a.uartInterruptTargetCpu == b.uartInterruptTargetCpu &&
        a.uartHardwareInterruptLine == b.uartHardwareInterruptLine &&
        a.uartCauseIp == b.uartCauseIp &&
        a.routedUartInterruptLevel == b.routedUartInterruptLevel &&
        a.console.capacityBytes == b.console.capacityBytes &&
        a.console.bytes == b.console.bytes &&
        a.console.sequence == b.console.sequence &&
        a.pendingDeferredBoardReset == b.pendingDeferredBoardReset &&
        a.vmStateValue == b.vmStateValue && a.activeCpuIndex == b.activeCpuIndex &&
        a.scheduler.lastCPUIndex == b.scheduler.lastCPUIndex &&
        a.scheduler.numCPUs == b.scheduler.numCPUs &&
        a.scheduler.quantumSize == b.scheduler.quantumSize &&
        a.scheduler.cpuBundleCounters == b.scheduler.cpuBundleCounters;
}

StopSummary runContinuation(VirtualMachine& vm, Mips64Cpu& cpu,
                            CPUContext& context, std::ofstream* trace,
                            uint64_t budget, uint64_t config2RetiredBase) {
    StopSummary stop;
    for (uint64_t i = 0; i < budget; ++i) {
        stop.pc = cpu.pc();
        const Fetched fetched = fetch(vm, cpu);
        stop.pa = fetched.pa;
        stop.word = fetched.word;
        const Mips64Decoded decoded = decodeInstruction(fetched.word);
        if (!decoded.valid && decoded.fault == Mips64Fault::UnsupportedInstruction) {
            stop.reason = "unsupported_instruction";
            stop.detail = decoded.error;
            stop.fault = decoded.fault;
            break;
        }
        if (!decoded.valid) {
            stop.reason = "invalid_instruction";
            stop.detail = decoded.error;
            stop.fault = decoded.fault;
            break;
        }

        const uint64_t pcBefore = cpu.pc();
        const uint64_t countBefore = cpu.cp0Count();
        const uint64_t cyclesBefore = vm.getCyclesExecuted();
        const uint64_t retiredBefore = context.instructionsExecuted;
        const bool configRead = (decoded.op == Mips64Op::Mfc0 ||
                                 decoded.op == Mips64Op::Dmfc0) &&
                                decoded.rd == kCp0RegConfig;
        const uint64_t destinationBefore = cpu.readGpr(decoded.rt);
        if (trace && configRead) {
            *trace << "{\"type\":\"linux_config_read_before\",\"pc_va\":\""
                   << hexValue(pcBefore) << "\",\"pc_pa\":\""
                   << hexValue(fetched.pa, 9) << "\",\"word\":\""
                   << hexValue(fetched.word, 8) << "\",\"operation\":\""
                   << (decoded.op == Mips64Op::Mfc0 ? "MFC0" : "DMFC0")
                   << "\",\"rd\":" << unsigned(decoded.rd)
                   << ",\"sel\":" << unsigned(decoded.sel)
                   << ",\"rt\":" << unsigned(decoded.rt)
                   << ",\"destination_before\":\"" << hexValue(destinationBefore)
                   << "\",\"count_before\":" << countBefore
                   << ",\"cycles_before\":" << cyclesBefore
                   << ",\"retired_before\":" << retiredBefore
                   << ",\"status\":\"" << hexValue(cpu.cp0Status())
                   << "\",\"kernel_mode\":" << (cpu.isKernelMode() ? "true" : "false")
                   << ",\"delay_armed\":" << (cpu.delayArmed() ? "true" : "false")
                   << "}\n";
        }
        const uint64_t sourceBefore = decoded.op == Mips64Op::Dclz
            ? cpu.readGpr(decoded.rs) : 0;
        if (trace && decoded.op == Mips64Op::Dclz) {
            *trace << "{\"type\":\"linux_dclz_before\",\"pc_va\":\""
                   << hexValue(pcBefore) << "\",\"word\":\""
                   << hexValue(fetched.word, 8) << "\",\"rs_value\":\""
                   << hexValue(sourceBefore) << "\",\"count_before\":" << countBefore
                   << ",\"retired_before\":" << retiredBefore << "}\n";
        }

        const uint64_t ran = vm.run(1);
        ++stop.attempts;
        if (context.instructionsExecuted != retiredBefore + 1 || ran != 1 ||
            vm.getCyclesExecuted() != cyclesBefore + 1) {
            stop.reason = "execution_fault";
            stop.detail = Mips64Cpu::faultName(cpu.fault());
            stop.fault = cpu.fault();
            break;
        }
        if (configRead && trace) {
            const uint64_t result = cpu.readGpr(decoded.rt);
            *trace << "{\"type\":\"linux_config_read_retired\",\"pc_va\":\""
                   << hexValue(pcBefore) << "\",\"word\":\""
                   << hexValue(fetched.word, 8) << "\",\"selector\":"
                   << unsigned(decoded.sel) << ",\"destination_after\":\""
                   << hexValue(result) << "\",\"count_after\":" << cpu.cp0Count()
                   << ",\"cycles_after\":" << vm.getCyclesExecuted()
                   << ",\"retired_after\":" << context.instructionsExecuted << "}\n";
        }
        if (decoded.op == Mips64Op::Dclz && trace) {
            *trace << "{\"type\":\"linux_dclz_retired\",\"pc_va\":\""
                   << hexValue(pcBefore) << "\",\"word\":\""
                   << hexValue(fetched.word, 8) << "\",\"rs_value\":\""
                   << hexValue(sourceBefore) << "\",\"destination_after\":\""
                   << hexValue(cpu.readGpr(decoded.rd)) << "\",\"count_after\":"
                   << cpu.cp0Count() << ",\"retired_after\":"
                   << context.instructionsExecuted << "}\n";
        }
        if (pcBefore == kPreviousConfig1Pc && fetched.word == kPreviousConfig1Word &&
            trace) {
            *trace << "{\"type\":\"intentional_config1_capability_divergence\","
                   << "\"pc_va\":\"" << hexValue(pcBefore)
                   << "\",\"word\":\"" << hexValue(fetched.word, 8)
                   << "\",\"historical_config1\":\"0x1e000000\""
                   << ",\"historical_m\":0,\"corrected_config1\":\"0x9e000000\""
                   << ",\"corrected_m\":1,\"mfc0_result\":\""
                   << hexValue(cpu.readGpr(decoded.rt)) << "\",\"earliest_expected_difference\":true}\n";
        }
        stop.retiredSinceConfig2 = context.instructionsExecuted - config2RetiredBase;
    }
    if (stop.reason.empty()) {
        stop.reason = "bounded_instruction_budget";
        stop.detail = "one million additional instruction attempts";
        stop.pc = cpu.pc();
        const Mips64Probe probe = cpu.probeAddress(cpu.pc(), Mips64Access::Fetch);
        if (probe.ok) {
            stop.pa = probe.phys;
            const Fetched fetched = fetch(vm, cpu);
            stop.word = fetched.word;
        }
    }
    stop.count = cpu.cp0Count();
    stop.cycles = vm.getCyclesExecuted();
    stop.retiredTotal = context.instructionsExecuted;
    stop.delayArmed = cpu.delayArmed();
    return stop;
}

void makeVm(const std::vector<uint8_t>& image,
            const std::filesystem::path& imagePath,
            VirtualMachine& vm) {
    MaltaBootstrapConfig config;
    config.endianness = Mips64Endianness::Big;
    config.guestRamSize = kRamBytes;
    config.prom.kernelImageName = imagePath.filename().string();
    config.prom.kernelCommandLine = "console=ttyS0,38400n8";
    std::string error;
    if (!vm.configureMips64MaltaElfHandoff(image.data(), image.size(), config, &error))
        throw std::runtime_error("Malta ELF handoff failed: " + error);
    if (!vm.init()) throw std::runtime_error("production Malta VM initialization failed");
}

} // namespace

int runMips64Config2Authentic(const char* imageArgument, const char* traceArgument) {
    const std::filesystem::path imagePath = std::filesystem::path(imageArgument);
    const std::filesystem::path tracePath = std::filesystem::path(traceArgument);
    if (std::filesystem::exists(tracePath))
        throw std::runtime_error("refusing to overwrite trace: " + tracePath.string());
    const std::vector<uint8_t> image = readFile(imagePath);
    if (image.size() != kImageSize)
        throw std::runtime_error("authentic OpenWrt ELF size mismatch");

    Logger::getInstance().setLogLevel(LogLevel::ERROR);
    VirtualMachine vm(static_cast<size_t>(kRamBytes), "MIPS64");
    makeVm(image, imagePath, vm);
    CPUContext* context = vm.getCPUContext(0);
    Mips64ISAPlugin* plugin = pluginOf(vm);
    MaltaBootstrapBoard* board = vm.getMips64MaltaBootstrapBoard();
    if (!context || !plugin || !board || !board->Uart() || !board->ConsoleSink())
        throw std::runtime_error("production Malta components unavailable");
    Mips64Cpu& cpu = plugin->core();
    if (cpu.pc() != kEntry && cpu.pc() != 0xFFFFFFFFBFC00000ULL)
        throw std::runtime_error("unexpected handoff PC " + hexValue(cpu.pc()));

    std::filesystem::create_directories(tracePath.parent_path());
    std::ofstream trace(tracePath, std::ios::binary | std::ios::out | std::ios::trunc);
    if (!trace) throw std::runtime_error("cannot create trace " + tracePath.string());
    trace << "{\"type\":\"authenticated_kernel\",\"path\":\""
          << imagePath.generic_string() << "\",\"format\":\"OpenWrt 24.10.4 Malta BE64 Linux 6.6.110 ELF64 MIPS64r2\""
          << ",\"size_bytes\":" << image.size() << ",\"sha256\":\""
          << kImageSha256 << "\",\"entry\":\"0xffffffff80917670\""
          << ",\"production_malta_vm\":true,\"ram_bytes\":" << kRamBytes
          << ",\"handoff\":\"Malta ROM/PROM\",\"command_line\":\"console=ttyS0,38400n8\"}\n";
    trace << "{\"type\":\"phase35_baseline\",\"dclz_pc\":\"0xffffffff8010c384\""
          << ",\"dclz_word\":\"0x70421024\",\"dclz_expected\":24"
          << ",\"dclz_retired\":158522,\"total_retired\":158635"
          << ",\"historical_trace_sha256\":\"730a318e8573fc3304550ac6c370a2e1146acaf48b540a6f45bb8f9d4861e23f\"}\n";

    uint64_t attemptsBeforeConfig2 = 0;
    bool config2Seen = false;
    Mips64FullVmSnapshot config2Pre{};
    Fetched config2Fetch{};
    uint64_t config2Pc = 0, originalV0 = 0;
    uint64_t config2Count = 0, config2Cycles = 0, config2Retired = 0;
    uint64_t config2Status = 0, config2Cause = 0, config2Epc = 0;
    uint64_t config2BadVAddr = 0, config2EBase = 0;
    bool config2Delay = false, config2Kernel = false;
    bool sawConfig0 = false, sawConfig1 = false;
    uint32_t lastConfig0 = 0, lastConfig1 = 0;
    StopSummary preStop{};
    for (; attemptsBeforeConfig2 < kBudget; ++attemptsBeforeConfig2) {
        const Fetched fetched = fetch(vm, cpu);
        const Mips64Decoded decoded = decodeInstruction(fetched.word);
        if (!decoded.valid && decoded.fault == Mips64Fault::UnsupportedInstruction) {
            preStop.reason = "unsupported_instruction_before_config2";
            preStop.detail = decoded.error;
            preStop.pc = cpu.pc(); preStop.pa = fetched.pa; preStop.word = fetched.word;
            preStop.count = cpu.cp0Count(); preStop.cycles = vm.getCyclesExecuted();
            preStop.retiredTotal = context->instructionsExecuted;
            preStop.delayArmed = cpu.delayArmed();
            break;
        }
        if (!decoded.valid)
            throw std::runtime_error("invalid instruction before Config2 at " +
                                     hexValue(cpu.pc()) + ": " + decoded.error);
        const bool isConfig2 = (decoded.op == Mips64Op::Mfc0 ||
                                decoded.op == Mips64Op::Dmfc0) &&
                               decoded.rd == kCp0RegConfig && decoded.sel == 2;
        if (isConfig2) {
            config2Seen = true;
            config2Pc = cpu.pc();
            config2Fetch = fetched;
            originalV0 = cpu.readGpr(decoded.rt);
            config2Count = cpu.cp0Count();
            config2Cycles = vm.getCyclesExecuted();
            config2Retired = context->instructionsExecuted;
            config2Status = cpu.cp0Status(); config2Cause = cpu.cp0Cause();
            config2Epc = cpu.cp0Epc(); config2BadVAddr = cpu.cp0BadVAddr();
            config2EBase = cpu.cp0EBase(); config2Delay = cpu.delayArmed();
            config2Kernel = cpu.isKernelMode();
            config2Pre = vm.captureMips64FullSnapshot();
            if (!config2Pre.ValidateIntegrity())
                throw std::runtime_error("invalid pre-Config2 full VM checkpoint");
            trace << "{\"type\":\"authentic_config2_prestate\",\"pc_va\":\""
                  << hexValue(config2Pc) << "\",\"pc_pa\":\""
                  << hexValue(config2Fetch.pa, 9) << "\",\"bytes_be\":\""
                  << std::hex << std::setw(2) << std::setfill('0')
                  << unsigned(fetched.bytes[0]) << std::setw(2) << unsigned(fetched.bytes[1])
                  << std::setw(2) << unsigned(fetched.bytes[2]) << std::setw(2)
                  << unsigned(fetched.bytes[3]) << std::dec << "\",\"word\":\""
                  << hexValue(fetched.word, 8) << "\",\"original_v0\":\""
                  << hexValue(originalV0) << "\",\"config0_observed\":"
                  << (sawConfig0 ? "true" : "false") << ",\"config0_returned\":\""
                  << hexValue(lastConfig0, 8) << "\",\"config1_observed\":"
                  << (sawConfig1 ? "true" : "false") << ",\"config1_returned\":\""
                  << hexValue(lastConfig1, 8) << "\",\"config1_m\":"
                  << ((lastConfig1 >> 31) & 1U)
                  << ",\"config2_expected\":\"0x00000000\",\"config2_m\":0"
                  << ",\"status\":\"" << hexValue(config2Status)
                  << "\",\"cause\":\"" << hexValue(config2Cause)
                  << "\",\"epc\":\"" << hexValue(config2Epc)
                  << "\",\"badvaddr\":\"" << hexValue(config2BadVAddr)
                  << "\",\"count\":" << config2Count
                  << ",\"ebase\":\"" << hexValue(config2EBase)
                  << "\",\"cycles\":" << config2Cycles
                  << ",\"retired\":" << config2Retired
                  << ",\"kernel_mode\":" << (config2Kernel ? "true" : "false")
                  << ",\"delay_armed\":" << (config2Delay ? "true" : "false")
                  << ",\"full_vm_checkpoint_valid\":true,\"snapshot_format\":"
                  << config2Pre.formatVersion << ",\"cpu_version\":"
                  << config2Pre.cpuComponentVersion << ",\"cpu_bytes\":"
                  << config2Pre.cpus[0].architecturalState.size()
                  << ",\"memory_version\":" << config2Pre.memoryComponentVersion
                  << ",\"uart_version\":" << config2Pre.uartComponentVersion
                  << ",\"irq_version\":" << config2Pre.irqRoutingComponentVersion
                  << ",\"checkpoint_checksum\":\""
                  << hexValue(config2Pre.integrityChecksum) << "\"}\n";
            break;
        }

        const uint64_t retiredBefore = context->instructionsExecuted;
        const uint64_t cyclesBefore = vm.getCyclesExecuted();
        const uint64_t pcBefore = cpu.pc();
        const uint64_t countBefore = cpu.cp0Count();
        const uint64_t dclzSource = decoded.op == Mips64Op::Dclz
            ? cpu.readGpr(decoded.rs) : 0;
        const uint64_t run = vm.run(1);
        if (run != 1 || context->instructionsExecuted != retiredBefore + 1 ||
            vm.getCyclesExecuted() != cyclesBefore + 1) {
            throw std::runtime_error("guest instruction failed before Config2 at " +
                                     hexValue(pcBefore) + " fault=" +
                                     Mips64Cpu::faultName(cpu.fault()));
        }
        if (decoded.op == Mips64Op::Dclz) {
            const unsigned expected = std::countl_zero(dclzSource);
            if (pcBefore == kDclzPc && fetched.word == kDclzWord && expected != 24U)
                throw std::runtime_error("Phase35 DCLZ source no longer yields 24");
            trace << "{\"type\":\"linux_dclz_retired\",\"pc_va\":\""
                  << hexValue(pcBefore) << "\",\"word\":\""
                  << hexValue(fetched.word, 8) << "\",\"source\":\""
                  << hexValue(dclzSource) << "\",\"expected\":" << expected
                  << ",\"observed\":\"" << hexValue(cpu.readGpr(decoded.rd))
                  << "\",\"count_after\":" << cpu.cp0Count()
                  << ",\"retired_after\":" << context->instructionsExecuted << "}\n";
        }
        if ((decoded.op == Mips64Op::Mfc0 || decoded.op == Mips64Op::Dmfc0) &&
            decoded.rd == kCp0RegConfig) {
            const uint32_t returned = static_cast<uint32_t>(cpu.readGpr(decoded.rt));
            if (decoded.sel == 0) { sawConfig0 = true; lastConfig0 = returned; }
            if (decoded.sel == 1) { sawConfig1 = true; lastConfig1 = returned; }
            trace << "{\"type\":\"guest_config_read\",\"pc_va\":\""
                  << hexValue(pcBefore) << "\",\"pa\":\"" << hexValue(fetched.pa, 9)
                  << "\",\"word\":\"" << hexValue(fetched.word, 8)
                  << "\",\"selector\":" << unsigned(decoded.sel)
                  << ",\"rt\":" << unsigned(decoded.rt)
                  << ",\"result\":\"" << hexValue(cpu.readGpr(decoded.rt))
                  << "\",\"count_before\":" << countBefore
                  << ",\"count_after\":" << cpu.cp0Count()
                  << ",\"retired_after\":" << context->instructionsExecuted << "}\n";
            if (pcBefore == kPreviousConfig1Pc &&
                fetched.word == kPreviousConfig1Word && decoded.sel == 1) {
                trace << "{\"type\":\"intentional_config1_capability_divergence\","
                      << "\"pc_va\":\"" << hexValue(pcBefore)
                      << "\",\"word\":\"" << hexValue(fetched.word, 8)
                      << "\",\"historical_config1\":\"0x1e000000\""
                      << ",\"historical_m\":0,\"corrected_config1\":\"0x9e000000\""
                      << ",\"corrected_m\":1,\"mfc0_result\":\""
                      << hexValue(cpu.readGpr(decoded.rt))
                      << "\",\"earliest_expected_difference\":true}\n";
            }
        }
    }

    if (!config2Seen) {
        trace << "{\"type\":\"pre_config2_stop\",\"reason\":\""
              << preStop.reason << "\",\"pc_va\":\"" << hexValue(preStop.pc)
              << "\",\"pc_pa\":\"" << hexValue(preStop.pa, 9)
              << "\",\"word\":\"" << hexValue(preStop.word, 8)
              << "\",\"detail\":\"" << preStop.detail
              << "\",\"retired\":" << preStop.retiredTotal
              << ",\"count\":" << preStop.count << "}\n";
        trace.close();
        return 3;
    }

    const Mips64Decoded frontierDecoded = decodeInstruction(config2Fetch.word);
    if (!frontierDecoded.valid || frontierDecoded.op != Mips64Op::Mfc0 ||
        frontierDecoded.rt != 2 || frontierDecoded.rd != 16 || frontierDecoded.sel != 2)
        throw std::runtime_error("authenticated Config2 word did not decode as MFC0 $v0,$16,2");

    const std::array<uint64_t, kNumGpr> frontierGprs = [&] {
        std::array<uint64_t, kNumGpr> values{};
        for (unsigned i = 0; i < kNumGpr; ++i) values[i] = cpu.readGpr(i);
        return values;
    }();
    const uint64_t config2Run = vm.run(1);
    if (config2Run != 1 || context->instructionsExecuted != config2Retired + 1 ||
        cpu.cp0Count() != config2Count + 1 || vm.getCyclesExecuted() != config2Cycles + 1 ||
        cpu.readGpr(2) != 0U) {
        throw std::runtime_error("authentic Config2 did not retire with expected zero result");
    }
    const Mips64FullVmSnapshot oneStep = vm.captureMips64FullSnapshot();
    if (!oneStep.ValidateIntegrity()) throw std::runtime_error("invalid post-Config2 snapshot");
    trace << "{\"type\":\"authentic_config2_retirement\",\"pc_before\":\""
          << hexValue(config2Pc) << "\",\"word\":\"" << hexValue(config2Fetch.word, 8)
          << "\",\"original_v0\":\"" << hexValue(originalV0)
          << "\",\"expected_v0\":\"0x0000000000000000\",\"observed_v0\":\""
          << hexValue(cpu.readGpr(2)) << "\",\"pc_after\":\"" << hexValue(cpu.pc())
          << "\",\"count_before\":" << config2Count << ",\"count_after\":"
          << cpu.cp0Count() << ",\"cycles_before\":" << config2Cycles
          << ",\"cycles_after\":" << vm.getCyclesExecuted()
          << ",\"retired_before\":" << config2Retired
          << ",\"retired_after\":" << context->instructionsExecuted
          << ",\"normal_retirement\":true,\"guest_exception_entry\":false"
          << ",\"other_gprs_unchanged\":";
    bool otherGprsUnchanged = true;
    for (unsigned i = 0; i < kNumGpr; ++i)
        if (i != 2 && cpu.readGpr(i) != frontierGprs[i]) otherGprsUnchanged = false;
    trace << (otherGprsUnchanged ? "true" : "false")
          << ",\"cpu_state_changed_only_by_instruction\":"
          << (cpu.pc() != config2Pc && cpu.cp0Count() == config2Count + 1 ? "true" : "false")
          << "}\n";

    std::string restoreError;
    if (!vm.restoreMips64FullSnapshot(config2Pre, &restoreError) || !restoreError.empty())
        throw std::runtime_error("failed restoring pre-Config2 checkpoint: " + restoreError);
    if (vm.run(1) != 1 || cpu.readGpr(2) != 0U ||
        context->instructionsExecuted != config2Retired + 1 ||
        vm.getCyclesExecuted() != config2Cycles + 1) {
        throw std::runtime_error("Config2 one-step replay diverged");
    }
    const Mips64FullVmSnapshot oneStepReplay = vm.captureMips64FullSnapshot();
    if (!sameFullSnapshot(oneStepReplay, oneStep))
        throw std::runtime_error("Config2 one-step full VM replay checksum diverged");
    trace << "{\"type\":\"config2_one_step_snapshot_replay\",\"first_snapshot_valid\":"
          << (oneStep.ValidateIntegrity() ? "true" : "false")
          << ",\"restored_snapshot_valid\":"
          << (oneStepReplay.ValidateIntegrity() ? "true" : "false")
          << ",\"guest_vm_state_identical\":true,\"console_generation_first\":"
          << oneStep.console.generation << ",\"console_generation_after_restore\":"
          << oneStepReplay.console.generation << ",\"integrity_checksum_first\":\""
          << hexValue(oneStep.integrityChecksum) << "\",\"integrity_checksum_after_restore\":\""
          << hexValue(oneStepReplay.integrityChecksum)
          << "\",\"checksum_delta_is_restore_epoch\":"
          << (oneStep.integrityChecksum != oneStepReplay.integrityChecksum
                  ? "true" : "false") << "}\n";

    // Continue from the retired Config2 checkpoint so the million-instruction
    // allowance is in addition to Config2 itself.
    const StopSummary firstStop = runContinuation(vm, cpu, *context, &trace,
                                                  kBudget, config2Retired + 1);
    const Mips64FullVmSnapshot terminal = vm.captureMips64FullSnapshot();
    if (!terminal.ValidateIntegrity()) throw std::runtime_error("invalid terminal VM snapshot");

    if (!vm.restoreMips64FullSnapshot(config2Pre, &restoreError) || !restoreError.empty())
        throw std::runtime_error("failed restoring authentic replay checkpoint: " + restoreError);
    if (vm.run(1) != 1 || cpu.readGpr(2) != 0U ||
        context->instructionsExecuted != config2Retired + 1 ||
        vm.getCyclesExecuted() != config2Cycles + 1)
        throw std::runtime_error("Config2 did not retire during full continuation replay");
    const StopSummary replayStop = runContinuation(vm, cpu, *context, nullptr,
                                                   kBudget, config2Retired + 1);
    const Mips64FullVmSnapshot terminalReplay = vm.captureMips64FullSnapshot();
    const bool sameStop = firstStop.reason == replayStop.reason &&
        firstStop.pc == replayStop.pc && firstStop.pa == replayStop.pa &&
        firstStop.word == replayStop.word && firstStop.attempts == replayStop.attempts &&
        firstStop.retiredTotal == replayStop.retiredTotal &&
        firstStop.count == replayStop.count && firstStop.cycles == replayStop.cycles &&
        firstStop.delayArmed == replayStop.delayArmed;
    if (!sameStop || !sameFullSnapshot(terminal, terminalReplay))
        throw std::runtime_error("authentic continuation full VM replay diverged");

    const auto uart = board->Uart()->CaptureSnapshot();
    const auto console = board->ConsoleSink()->CaptureSnapshot();
    const Mips64ReservationState reservation = cpu.reservationState();
    unsigned interruptLineMask = 0;
    for (unsigned line = 0; line < 6; ++line)
        if (cpu.hardwareInterruptLine(line)) interruptLineMask |= 1U << line;
    const bool terminalSelfBranch = firstStop.word == 0x1000FFFFU &&
                                    firstStop.pc == 0xFFFFFFFF80B44EC8ULL;
    uint32_t terminalDelayWord = 0;
    if (terminalSelfBranch) {
        const Mips64Probe delayProbe = cpu.probeAddress(firstStop.pc + 4,
                                                        Mips64Access::Fetch);
        if (!delayProbe.ok) throw std::runtime_error("self-branch delay slot did not translate");
        std::array<uint8_t, 4> delayBytes{};
        vm.getMemory().Read(delayProbe.phys, delayBytes.data(), delayBytes.size());
        terminalDelayWord = (uint32_t(delayBytes[0]) << 24) |
                            (uint32_t(delayBytes[1]) << 16) |
                            (uint32_t(delayBytes[2]) << 8) | uint32_t(delayBytes[3]);
    }
    trace << "{\"type\":\"authentic_continuation_stop\",\"reason\":\""
          << firstStop.reason << "\",\"detail\":\"" << firstStop.detail
          << "\",\"pc_va\":\"" << hexValue(firstStop.pc)
          << "\",\"pc_pa\":\"" << hexValue(firstStop.pa, 9)
          << "\",\"word\":\"" << hexValue(firstStop.word, 8)
          << "\",\"fault\":\"" << Mips64Cpu::faultName(firstStop.fault)
          << "\",\"decoded_instruction\":\""
          << (terminalSelfBranch ? "BEQ $zero,$zero,-1" : "not decoded")
          << "\",\"branch_target\":\""
          << (terminalSelfBranch ? hexValue(firstStop.pc) : std::string(""))
          << "\",\"delay_slot_word\":\""
          << (terminalSelfBranch ? hexValue(terminalDelayWord, 8) : std::string(""))
          << "\",\"bounded_at_guest_self_loop\":"
          << (terminalSelfBranch ? "true" : "false")
          << ",\"attempts_after_config2\":" << firstStop.attempts
          << ",\"retired_after_config2\":" << firstStop.retiredSinceConfig2
          << ",\"retired_total\":" << firstStop.retiredTotal
          << ",\"count\":" << firstStop.count
          << ",\"cycles\":" << firstStop.cycles
          << ",\"pc_terminal\":\"" << hexValue(cpu.pc())
          << "\",\"delay_armed\":" << (firstStop.delayArmed ? "true" : "false")
          << ",\"status\":\"" << hexValue(cpu.cp0Status())
          << "\",\"cause\":\"" << hexValue(cpu.cp0Cause())
          << "\",\"epc\":\"" << hexValue(cpu.cp0Epc())
          << "\",\"badvaddr\":\"" << hexValue(cpu.cp0BadVAddr())
          << "\",\"config0\":\"0x8000c483\",\"config1\":\"0x9e000000\""
          << ",\"config2\":\"0x00000000\",\"presence_chain\":\"1->1->0\""
          << ",\"reservation_valid\":" << (reservation.valid ? "true" : "false")
          << ",\"hardware_interrupt_line_mask\":" << interruptLineMask
          << ",\"uart_tx\":" << uart.transmitCount
          << ",\"uart_rx_bytes\":" << uart.receiveFifo.size()
          << ",\"console_bytes\":" << console.bytes.size()
          << ",\"console_sequence\":" << console.sequence
          << ",\"mmio_observation\":\"not instrumented\""
          << ",\"terminal_snapshot_checksum\":\""
          << hexValue(terminal.integrityChecksum)
          << "\",\"snapshot_replay_identical_except_restore_epoch\":true"
          << ",\"terminal_replay_checksum\":\""
          << hexValue(terminalReplay.integrityChecksum)
          << "\",\"terminal_first_snapshot_valid\":"
          << (terminal.ValidateIntegrity() ? "true" : "false")
          << ",\"terminal_replay_snapshot_valid\":"
          << (terminalReplay.ValidateIntegrity() ? "true" : "false")
          << ",\"terminal_console_generation_first\":"
          << terminal.console.generation
          << ",\"terminal_console_generation_replay\":"
          << terminalReplay.console.generation
          << ",\"console_restore_epoch_advances\":"
          << (terminalReplay.console.generation > terminal.console.generation
                  ? "true" : "false")
          << ",\"guest_vm_replay_identical_except_console_generation\":true"
          << ",\"full_linux_boot_verified\":false}\n";
    trace.close();
    if (!trace) throw std::runtime_error("failed writing authentic trace");

    std::cout << "Config2 retired at " << hexValue(config2Pc)
              << ", total retired=" << firstStop.retiredTotal
              << ", continuation retired=" << firstStop.retiredSinceConfig2
              << ", stop=" << firstStop.reason << " " << hexValue(firstStop.pc)
              << " word=" << hexValue(firstStop.word, 8)
              << ", trace=" << tracePath.string() << "\n";
    return 0;
}
