#include "VirtualMachine.h"
#include "VMCheckpoint.h"
#include "VMSnapshotManager.h"
#include "IA64ISAPlugin.h"
#include "cpu.h"
#include "decoder.h"
#include "memory.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* description) {
    if (!condition) {
        ++failures;
        std::cerr << "[checkpoint-test] FAIL: " << description << "\n";
    }
}

bool sameRse(const ia64::RSEState& left, const ia64::RSEState& right) {
    return left.cfm == right.cfm && left.rsc == right.rsc && left.bsp == right.bsp &&
           left.bspstore == right.bspstore && left.rnat == right.rnat && left.pfs == right.pfs &&
           left.bspLoad == right.bspLoad && left.bof == right.bof &&
           left.storeReg == right.storeReg && left.loadReg == right.loadReg &&
           left.physicalPartition == right.physicalPartition &&
           left.sof == right.sof && left.sol == right.sol && left.sor == right.sor;
}

} // namespace

namespace ia64 {
struct IA64ISAPluginCheckpointTestAccess {
    static void markPostHandoffCheckpointBoundary(IA64ISAPlugin& plugin) {
        plugin.efiHandoffCheckpointConsumed_ = true;
    }
    static void clearPostHandoffCheckpointBoundary(IA64ISAPlugin& plugin) {
        plugin.efiHandoffCheckpointConsumed_ = false;
    }
};
} // namespace ia64

int main() {
    auto vm = std::make_unique<ia64::VirtualMachine>(1 * 1024 * 1024, 1, "IA-64");
    check(vm->init(), "minimal IA-64 VM initializes");
    ia64::CPUContext* context = vm->getCPUContext(0);
    check(context != nullptr && context->cpu != nullptr, "CPU context is available");
    if (context == nullptr || context->cpu == nullptr) return failures == 0 ? 1 : failures;

    ia64::CPUState& cpu = context->cpu->getState();
    cpu.SetGRPhysical(32, 0x1122334455667788ULL);
    cpu.SetGRNaTPhysical(32, true);
    cpu.SetGRPhysical(16, 0x1616ULL);
    cpu.SetGRPhysical(ia64::NUM_GENERAL_REGISTERS, 0xB016ULL);
    cpu.SetGRNaTPhysical(ia64::NUM_GENERAL_REGISTERS, true);
    cpu.SetPSR(ia64::IA64_PSR_BN_MASK);
    cpu.SetPRPhysical(6, true);
    cpu.SetBR(0, 0x12340ULL);
    cpu.SetIP(0x240ULL);
    cpu.SetCFM(0x205ULL);
    cpu.SetRSC(0xA5ULL);
    cpu.SetBSP(0x18000ULL);
    cpu.SetBSPSTORE(0x1C000ULL);
    cpu.SetRNAT(0x8000000000000040ULL);
    cpu.SetPFS(0x101ULL);
    constexpr uint64_t testRid = 5;
    constexpr uint64_t testRr = 0x539ULL;
    constexpr uint64_t testItir = (testRid << 8) | (14ULL << 2);
    cpu.SetRR(5, testRr);
    cpu.InsertITLB(0x1000000003c661ULL, 0xA0007FFFFFC80000ULL,
                   testItir, testRr);
    cpu.InsertDTLB(0x1000000003c661ULL, 0xA0007FFFFFC80000ULL,
                   testItir, testRr);
    cpu.SetITLBReplacementIndexForCheckpoint(17);
    cpu.SetDTLBReplacementIndexForCheckpoint(23);
    ia64::RSEState rse = cpu.GetRSEState();
    rse.cfm = 0x205ULL;
    rse.rsc = 0xA5ULL;
    rse.bsp = 0x18000ULL;
    rse.bspstore = 0x1C000ULL;
    rse.rnat = 0x8000000000000040ULL;
    rse.pfs = 0x101ULL;
    rse.sof = 5;
    rse.sol = 4;
    rse.sor = 0;
    rse.bspLoad = 0x17800ULL;
    rse.bof = 7;
    rse.storeReg = 91;
    rse.loadReg = 19;
    rse.physicalPartition[0] = ia64::RSERegisterPartition::DIRTY;
    rse.physicalPartition[1] = ia64::RSERegisterPartition::CLEAN;
    rse.physicalPartition[2] = ia64::RSERegisterPartition::CURRENT;
    rse.physicalPartition[3] = ia64::RSERegisterPartition::INVALID;
    cpu.SetRSEStateForCheckpoint(rse);
    const ia64::CPURuntimeStateSnapshot cpuSnapshot = context->cpu->createSnapshot();
    cpu.SetGRPhysical(32, 0);
    cpu.SetGRNaTPhysical(32, false);
    cpu.SetGRPhysical(16, 0);
    cpu.SetGRPhysical(ia64::NUM_GENERAL_REGISTERS, 0);
    cpu.SetGRNaTPhysical(ia64::NUM_GENERAL_REGISTERS, false);
    cpu.SetPSR(0);
    cpu.SetPRPhysical(6, false);
    cpu.SetBR(0, 0);
    cpu.SetIP(0);
    cpu.PurgeITLB(0xA0007FFFFFC80000ULL, 14, testRid);
    cpu.PurgeDTLB(0xA0007FFFFFC80000ULL, 14, testRid);
    cpu.SetITLBReplacementIndexForCheckpoint(0);
    cpu.SetDTLBReplacementIndexForCheckpoint(0);
    context->cpu->restoreSnapshot(cpuSnapshot);
    check(cpu.GetGRPhysical(32) == 0x1122334455667788ULL, "general register survives CPU round trip");
    check(cpu.GetGRNaTPhysical(32), "NaT bit survives CPU round trip");
    check(cpu.GetGRPhysical(16) == 0x1616ULL &&
              cpu.GetGRPhysical(ia64::NUM_GENERAL_REGISTERS) == 0xB016ULL &&
              cpu.GetGRNaTPhysical(ia64::NUM_GENERAL_REGISTERS) &&
              cpu.GetGR(16) == 0xB016ULL,
          "both static GR banks and active BN survive CPU round trip");
    check(cpu.GetPRPhysical(6) && cpu.GetBR(0) == 0x12340ULL, "predicate and branch state survive CPU round trip");
    check(cpu.GetIP() == 0x240ULL && sameRse(cpu.GetRSEState(), rse), "IP and RSE state survive CPU round trip");
    check(cpu.GetITLB(0).valid && cpu.GetDTLB(0).valid,
          "instruction and data TLB entries survive CPU round trip");
    check(cpu.GetITLBReplacementIndex() == 17 && cpu.GetDTLBReplacementIndex() == 23,
          "TLB replacement state survives CPU round trip");

    {
        ia64::VMStateSnapshot parent;
        ia64::VMStateSnapshot current;
        ia64::CPUSnapshotRecord parentCpu;
        parentCpu.cpuId = 0;
        parentCpu.architecturalState.SetGRPhysical(16, 0x1616ULL);
        parentCpu.architecturalState.SetGRPhysical(ia64::NUM_GENERAL_REGISTERS, 0xB016ULL);
        parent.cpus.push_back(parentCpu);
        current = parent;
        current.cpus[0].architecturalState.SetGRPhysical(
            ia64::NUM_GENERAL_REGISTERS, 0xB117ULL);

        const ia64::VMStateSnapshotDelta delta =
            ia64::VMSnapshotManager::computeDelta(current, parent);
        const ia64::VMStateSnapshot restored =
            ia64::VMSnapshotManager::applyDelta(parent, delta);
        check(restored.cpus[0].architecturalState.GetGRPhysical(
                  ia64::NUM_GENERAL_REGISTERS) == 0xB117ULL,
              "snapshot deltas retain inactive static-register bank changes");
    }

    // A Data Nested TLB fault vectors through the IVT but preserves every
    // interruption resource from the original context (IA-64 SDM Vol. 2,
    // Sections 5.5 and 16.4.4).
    {
        constexpr uint64_t rr5 = 0x539ULL;
        constexpr uint64_t region5 = 5ULL << 61;
        const uint8_t frontierBundle[16] = {
            0x03, 0xD0, 0x00, 0x48, 0x18, 0x10, 0x60, 0x03,
            0x90, 0x00, 0x42, 0x20, 0xE3, 0xD2, 0x30, 0x80
        };
        ia64::InstructionDecoder decoder;
        ia64::IA64ISAPlugin plugin(decoder);
        ia64::IA64ISAState& isaState =
            static_cast<ia64::IA64ISAState&>(plugin.getState());
        ia64::CPUState& faultCpu = isaState.getCPUState();
        ia64::Memory faultMemory(0x20000, false);
        faultMemory.Write(0x1000, frontierBundle, sizeof(frontierBundle));

        constexpr uint64_t oldIpsr = 0x12345678ULL | ia64::IA64_PSR_BN_MASK;
        constexpr uint64_t oldIsr = (1ULL << 38) | (1ULL << 34) | (1ULL << 7);
        constexpr uint64_t oldIip = 0x2340ULL;
        constexpr uint64_t oldIipa = 0x3450ULL;
        constexpr uint64_t oldIfs = (1ULL << 63) | 0x345ULL;
        constexpr uint64_t oldIfa = 0x5678000ULL;
        constexpr uint64_t oldItir = 0x9cULL;
        constexpr uint64_t oldIha = 0x12345000ULL;
        faultCpu.SetIP(0x1000);
        faultCpu.SetPSR((1ULL << 17) | ia64::IA64_PSR_BN_MASK);
        faultCpu.SetRR(5, rr5);
        faultCpu.SetCR(2, 0x4000000);
        faultCpu.SetCR(8, 0);
        faultCpu.SetCR(16, oldIpsr);
        faultCpu.SetCR(17, oldIsr);
        faultCpu.SetCR(18, oldIipa);
        faultCpu.SetCR(19, oldIip);
        faultCpu.SetCR(3, oldIfs);
        faultCpu.SetCR(20, oldIfa);
        faultCpu.SetCR(21, oldItir);
        faultCpu.SetCR(25, oldIha);
        faultCpu.SetGRPhysical(16, 0x1616ULL);
        faultCpu.SetGRPhysical(ia64::NUM_GENERAL_REGISTERS, 0xB016ULL);
        faultCpu.SetGR(36, region5 + 0x1234);

        const ia64::ISADecodeResult decoded = plugin.decode(faultMemory);
        check(decoded.valid, "nested-miss LD8 fixture decodes");
        if (decoded.valid) {
            check(plugin.execute(faultMemory, decoded) == ia64::ISAExecutionResult::CONTINUE,
                  "nested translation fault dispatches to the guest vector");
        }
        check(faultCpu.GetIP() == 0x4001400,
              "nested DTLB vectors the current execution IP");
        check((faultCpu.GetPSR() & ia64::IA64_PSR_BN_MASK) == 0,
              "interrupt entry switches to static register bank zero");
        check(faultCpu.GetGR(16) == 0x1616ULL,
              "interrupt entry exposes bank-zero static registers");
        check(faultCpu.GetCR(19) == oldIip,
              "nested DTLB preserves the prior IIP");
        check(faultCpu.GetCR(16) == oldIpsr,
              "nested DTLB preserves the prior IPSR");
        check(faultCpu.GetCR(17) == oldIsr,
              "nested DTLB preserves the prior ISR");
        check(faultCpu.GetCR(18) == oldIipa,
              "nested DTLB preserves the prior IIPA");
        check(faultCpu.GetCR(3) == oldIfs,
              "nested DTLB preserves the prior IFS");
        check(faultCpu.GetCR(20) == oldIfa, "nested DTLB preserves IFA");
        check(faultCpu.GetCR(21) == oldItir, "nested DTLB preserves ITIR");
        check(faultCpu.GetCR(25) == oldIha, "nested DTLB preserves IHA");
    }

    std::vector<uint8_t> expectedMemory(256);
    for (size_t i = 0; i < expectedMemory.size(); ++i) expectedMemory[i] = static_cast<uint8_t>(i ^ 0x5A);
    vm->getMemory().loadBuffer(0x4000, expectedMemory);
    const ia64::MemorySnapshot memorySnapshot = dynamic_cast<ia64::Memory&>(vm->getMemory()).CreateSnapshot();
    std::vector<uint8_t> zeroes(expectedMemory.size(), 0);
    vm->getMemory().loadBuffer(0x4000, zeroes);
    dynamic_cast<ia64::Memory&>(vm->getMemory()).RestoreSnapshot(memorySnapshot);
    std::vector<uint8_t> restoredMemory(expectedMemory.size(), 0);
    vm->getMemory().Read(0x4000, restoredMemory.data(), restoredMemory.size());
    check(restoredMemory == expectedMemory, "guest RAM survives byte-for-byte memory round trip");

    auto* plugin = dynamic_cast<ia64::IA64ISAPlugin*>(context->cpu->getISAPlugin());
    check(plugin != nullptr, "IA-64 plugin is available for a full checkpoint round trip");
    if (plugin != nullptr) {
        // The friend only satisfies the plugin's normal post-handoff gate for
        // this unit fixture. The production VM checkpoint writer and reader
        // still process the complete plugin payload and guest RAM.
        ia64::IA64ISAPluginCheckpointTestAccess::markPostHandoffCheckpointBoundary(*plugin);
        vm->getMemory().loadBuffer(0x6000, expectedMemory);
        const std::filesystem::path roundTrip =
            std::filesystem::temp_directory_path() / "guidexos-checkpoint-rse-roundtrip.gxcp";
        // Exercise the production MMIO router and retain a pending SCI in the
        // checkpoint, including a nonzero fractional timer phase.
        const auto parentSnapshot = vm->captureVMSnapshot();
        auto& fixed = vm->getAcpiFixedHardware();
        const uint8_t enablePower[2]{0, 1};
        vm->getMemory().Write(0xF0000002ULL, enablePower, sizeof(enablePower));
        fixed.SignalEvent(0x100);
        fixed.Tick(1234);
        const auto expectedFixed = fixed.State();
        check(vm->getAcpiIoSapic().State().line, "production SCI line follows fixed event");
        const auto currentSnapshot = vm->captureVMSnapshot();
        const auto delta = ia64::VMSnapshotManager::computeDelta(currentSnapshot, parentSnapshot);
        const auto applied = ia64::VMSnapshotManager::applyDelta(parentSnapshot, delta);
        check(applied.acpiFixed == currentSnapshot.acpiFixed &&
              applied.acpiIoSapic == currentSnapshot.acpiIoSapic,
              "snapshot deltas preserve ACPI timer and SCI state");
        std::string roundTripError;
        check(vm->writeDiagnosticCheckpoint(roundTrip.string(), "test-identity", &roundTripError),
              "full checkpoint writer captures plugin state and guest RAM");
        vm.reset(); // The serialized source VM and its live CPU are destroyed.

        vm = std::make_unique<ia64::VirtualMachine>(1 * 1024 * 1024, 1, "IA-64");
        check(vm->init(), "fresh VM initializes for checkpoint restore");
        ia64::CPUContext* restoredContext = vm->getCPUContext(0);
        check(restoredContext != nullptr && restoredContext->cpu != nullptr,
              "fresh VM exposes a CPU context");
        roundTripError.clear();
        check(vm->readDiagnosticCheckpoint(roundTrip.string(), "test-identity", &roundTripError),
              "full checkpoint reader restores the production payload into a fresh VM");
        ia64::CPUState& restoredCpu = restoredContext->cpu->getState();
        check(restoredCpu.GetGRPhysical(32) == 0x1122334455667788ULL,
              "full checkpoint restores physical GR state");
        check(sameRse(restoredCpu.GetRSEState(), rse),
              "full checkpoint restores RSE ring and partition state");
        const auto restoredFixed = vm->getAcpiFixedHardware().State();
        check(restoredFixed.counter == expectedFixed.counter &&
              restoredFixed.fraction == expectedFixed.fraction &&
              restoredFixed.status == expectedFixed.status &&
              restoredFixed.enable == expectedFixed.enable &&
              vm->getAcpiIoSapic().State().line,
              "checkpoint restores ACPI timer phase and pending SCI");
        std::vector<uint8_t> checkpointMemory(expectedMemory.size(), 0);
        vm->getMemory().Read(0x6000, checkpointMemory.data(), checkpointMemory.size());
        check(checkpointMemory == expectedMemory,
              "full checkpoint restores guest RAM byte-for-byte");
        check(restoredCpu.GetBR(0) == 0x12340ULL &&
                  restoredCpu.GetCFM() == 0x205ULL &&
                  restoredCpu.GetPFS() == 0x101ULL,
              "fresh checkpoint restores pending branch and frame state");

        auto* restoredPlugin = dynamic_cast<ia64::IA64ISAPlugin*>(
            restoredContext->cpu->getISAPlugin());
        if (restoredPlugin != nullptr) {
            const std::vector<uint8_t> unknownPluginVersion = {
                'I', 'A', '6', '4', 0xFF, 0xFF, 0xFF, 0x7F};
            check(!restoredPlugin->deserializeCheckpointState(unknownPluginVersion),
                  "unknown IA-64 plugin checkpoint version is rejected explicitly");
            ia64::IA64ISAPluginCheckpointTestAccess::clearPostHandoffCheckpointBoundary(
                *restoredPlugin);
        }

        const std::filesystem::path invalidRsePath =
            std::filesystem::temp_directory_path() / "guidexos-checkpoint-invalid-rse.gxcp";
        auto malformedSource =
            std::make_unique<ia64::VirtualMachine>(1 * 1024 * 1024, 1, "IA-64");
        check(malformedSource->init(), "source VM initializes for malformed RSE checkpoint");
        auto* malformedSourcePlugin = dynamic_cast<ia64::IA64ISAPlugin*>(
            malformedSource->getCPU().getISAPlugin());
        check(malformedSourcePlugin != nullptr,
              "malformed RSE source has an IA-64 plugin");
        if (malformedSourcePlugin != nullptr) {
            malformedSource->getCPU().getState().SetCFM(
                ia64::NUM_STACKED_GENERAL_REGISTERS + 1);
            ia64::IA64ISAPluginCheckpointTestAccess::markPostHandoffCheckpointBoundary(
                *malformedSourcePlugin);
            std::string invalidRseError;
            check(malformedSource->writeDiagnosticCheckpoint(
                      invalidRsePath.string(), "test-invalid-rse", &invalidRseError),
                  "writer creates a malformed RSE fixture for restore validation");
        }
        malformedSource.reset();

        auto invalidRseTarget =
            std::make_unique<ia64::VirtualMachine>(1 * 1024 * 1024, 1, "IA-64");
        check(invalidRseTarget->init(), "fresh VM initializes for malformed RSE rejection");
        std::string invalidRseLoadError;
        check(!invalidRseTarget->readDiagnosticCheckpoint(
                  invalidRsePath.string(), "test-invalid-rse", &invalidRseLoadError),
              "checkpoint with an impossible RSE frame size is rejected");
        check(!invalidRseLoadError.empty(), "malformed RSE rejection reports an error");
        check(invalidRseTarget->getState() == ia64::VMState::ERROR &&
                  !invalidRseTarget->stepCPU(0),
              "VM cannot resume after restore fails at its mutation boundary");
        invalidRseTarget.reset();
        std::filesystem::remove(invalidRsePath);

        const std::filesystem::path invalidPartitionPath =
            std::filesystem::temp_directory_path() /
            "guidexos-checkpoint-invalid-rse-partition.gxcp";
        auto invalidPartitionSource =
            std::make_unique<ia64::VirtualMachine>(1 * 1024 * 1024, 1, "IA-64");
        check(invalidPartitionSource->init(),
              "source VM initializes for malformed RSE partition checkpoint");
        auto* invalidPartitionPlugin = dynamic_cast<ia64::IA64ISAPlugin*>(
            invalidPartitionSource->getCPU().getISAPlugin());
        check(invalidPartitionPlugin != nullptr,
              "malformed partition source has an IA-64 plugin");
        if (invalidPartitionPlugin != nullptr) {
            invalidPartitionSource->getCPU().getState().SetRSEPhysicalPartition(
                0, static_cast<ia64::RSERegisterPartition>(0xFF));
            ia64::IA64ISAPluginCheckpointTestAccess::markPostHandoffCheckpointBoundary(
                *invalidPartitionPlugin);
            std::string invalidPartitionError;
            check(invalidPartitionSource->writeDiagnosticCheckpoint(
                      invalidPartitionPath.string(), "test-invalid-rse-partition",
                      &invalidPartitionError),
                  "writer creates an invalid RSE partition fixture");
        }
        invalidPartitionSource.reset();
        auto invalidPartitionTarget =
            std::make_unique<ia64::VirtualMachine>(1 * 1024 * 1024, 1, "IA-64");
        check(invalidPartitionTarget->init(),
              "fresh VM initializes for invalid RSE partition rejection");
        std::string invalidPartitionLoadError;
        check(!invalidPartitionTarget->readDiagnosticCheckpoint(
                  invalidPartitionPath.string(), "test-invalid-rse-partition",
                  &invalidPartitionLoadError),
              "checkpoint with an impossible RSE partition value is rejected");
        check(invalidPartitionTarget->getState() == ia64::VMState::ERROR &&
                  !invalidPartitionTarget->stepCPU(0),
              "invalid partition restore also leaves the VM unusable");
        invalidPartitionTarget.reset();
        std::filesystem::remove(invalidPartitionPath);
        std::filesystem::remove(roundTrip);
    }

    const std::filesystem::path malformed =
        std::filesystem::temp_directory_path() / "guidexos-checkpoint-truncated.gxcp";
    {
        std::ofstream output(malformed, std::ios::binary | std::ios::trunc);
        output.write("GXIA64VM", 8);
    }
    std::string error;
    check(!vm->readDiagnosticCheckpoint(malformed.string(), "test-identity", &error),
          "truncated checkpoint is rejected");
    check(!error.empty(), "truncated checkpoint reports an error");
    std::filesystem::remove(malformed);

    const std::filesystem::path unsupported =
        std::filesystem::temp_directory_path() / "guidexos-checkpoint-before-handoff.gxcp";
    error.clear();
    check(!vm->writeDiagnosticCheckpoint(unsupported.string(), "test-identity", &error),
          "checkpoint before the real EFI handoff is rejected");
    check(!error.empty(), "pre-handoff checkpoint rejection reports an error");
    std::filesystem::remove(unsupported);

    std::cout << (failures == 0 ? "checkpoint tests passed\n" : "checkpoint tests failed\n");
    return failures;
}
