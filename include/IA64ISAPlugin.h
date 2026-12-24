#pragma once

#include "ia64_instruction_fault.h"
#include "IISA.h"
#include "cpu_state.h"
#include "decoder.h"
#include "IMemory.h"
#include "IDecoder.h"
#include "FATParser.h"
#include "IA64EfiMemoryMap.h"
#include <memory>
#include <cstring>
#include <array>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace ia64 {

class IA64TranslationFault;

// IA-64 control-register selectors used by the interrupt and interval-timer
// paths.  These are the values carried in the indirect MOV_FROM_CR/
// MOV_TO_CR cr3 field.  Linux's ia64_getreg constants are a separate magic
// namespace: the IA64_REG_CR_* values in ia64regs.h are 4096 + this selector.
// The architectural external-interrupt names are CR64..CR81; their cr3
// selectors are listed explicitly here so an internal enum cannot silently
// alias TPR/ITV/LRR or the IRR banks.
constexpr size_t IA64_CR_ITM = 1;
constexpr size_t IA64_CR_IVA = 2;
constexpr size_t IA64_CR_IPSR = 16;
constexpr size_t IA64_CR_ISR = 17;
constexpr size_t IA64_CR_IIP = 19;
constexpr size_t IA64_CR_IIPA = 22;
constexpr size_t IA64_CR_IIM = 24;
constexpr size_t IA64_CR_LID = 64;
constexpr size_t IA64_CR_IVR = 65;
constexpr size_t IA64_CR_TPR = 66;
constexpr size_t IA64_CR_EOI = 67;
constexpr size_t IA64_CR_IRR0 = 68;
constexpr size_t IA64_CR_IRR1 = 69;
constexpr size_t IA64_CR_IRR2 = 70;
constexpr size_t IA64_CR_IRR3 = 71;
constexpr size_t IA64_CR_ITV = 72;
constexpr size_t IA64_CR_PMV = 73;
constexpr size_t IA64_CR_CMCV = 74;
constexpr size_t IA64_CR_LRR0 = 80;
constexpr size_t IA64_CR_LRR1 = 81;
constexpr uint8_t IA64_SPURIOUS_INT_VECTOR = 0x0f;
constexpr uint64_t IA64_PSR_IC = 1ULL << 13;
constexpr uint64_t IA64_PSR_I = 1ULL << 14;
constexpr uint64_t IA64_PSR_RI_SHIFT = 41;
constexpr uint64_t IA64_PSR_RI_MASK = 3ULL << IA64_PSR_RI_SHIFT;
constexpr uint64_t IA64_ITV_MASK = 1ULL << 16;
constexpr uint64_t IA64_BREAK_INSTRUCTION_VECTOR_OFFSET = 0x2C00ULL;

constexpr bool isIA64IrrSelector(size_t selector) {
    return selector >= IA64_CR_IRR0 && selector <= IA64_CR_IRR3;
}

constexpr size_t ia64IrrBankForSelector(size_t selector) {
    return selector - IA64_CR_IRR0;
}

struct IA64InterruptTelemetry {
    uint64_t irrReads = 0;
    uint64_t ivrReads = 0;
    uint64_t eoiWrites = 0;
    uint64_t tprWrites = 0;
    uint64_t itvWrites = 0;
    uint64_t itmWrites = 0;
    uint64_t queuedInterrupts = 0;
    uint64_t timerCompareEvents = 0;
    uint64_t interruptEntries = 0;
    uint64_t interruptReturns = 0;
    uint64_t blockedByPsr = 0;
    uint64_t blockedByTpr = 0;
    uint64_t spuriousIvrReads = 0;
    uint64_t timerVectorReads = 0;
    uint64_t otherVectorReads = 0;
    uint64_t transactionRepeats = 0;
    std::array<uint64_t, 256> ivrVectorHistogram{};
    std::array<uint64_t, 256> deliveredVectorHistogram{};
    std::array<uint64_t, 128> indirectControlRegisterReadHistogram{};
    std::array<uint64_t, 128> indirectControlRegisterWriteHistogram{};

    bool firstItvWriteSeen = false;
    uint64_t firstItvWriteIP = 0;
    uint64_t firstItvValue = 0;
    bool firstItmWriteSeen = false;
    uint64_t firstItmWriteIP = 0;
    uint64_t firstItmValue = 0;
    uint64_t firstItmProgrammingITC = 0;
    bool firstTimerFiringSeen = false;
    uint64_t firstTimerFiringITC = 0;
    uint64_t firstTimerVector = 0;
    uint64_t firstTimerHandlerIP = 0;
    uint64_t firstTimerEoiIP = 0;
    uint64_t firstReplacementITM = 0;

    bool firstIrrReadSeen = false;
    uint64_t firstIrrReadIP = 0;
    size_t firstIrrReadSlot = 0;
    uint64_t firstIrrReadRawBits = 0;
    size_t firstIrrReadSelector = 0;
    uint8_t firstIrrReadDestination = 0;
    uint64_t firstIrrReadValue = 0;
    bool secondIrrReadSeen = false;
    uint64_t secondIrrReadValue = 0;
};

// Forward declarations
class SyscallDispatcher;
class Profiler;

/**
 * IA64ISAState - IA-64 specific architectural state
 * 
 * Wraps CPUState and additional IA-64 runtime state into the ISAState interface.
 */
class IA64ISAState : public ISAState {
public:
    IA64ISAState();
    explicit IA64ISAState(const CPUState& cpuState);
    ~IA64ISAState() override = default;
    
    std::unique_ptr<ISAState> clone() const override;
    void serialize(uint8_t* buffer) const override;
    void deserialize(const uint8_t* buffer) override;
    size_t getStateSize() const override;
    std::string toString() const override;
    void reset() override;
    
    // Access to underlying CPUState
    CPUState& getCPUState() { return cpuState_; }
    const CPUState& getCPUState() const { return cpuState_; }
    
    // Bundle execution state
    Bundle currentBundle_;
    size_t currentSlot_;
    bool bundleValid_;
    std::array<bool, NUM_PREDICATE_REGISTERS> predicateGroupSnapshot_;
    
    // Interrupt state
    std::vector<uint8_t> pendingInterrupts_;
    uint64_t interruptVectorBase_;
    
private:
    CPUState cpuState_;
};

/**
 * IA64ISAPlugin - IA-64 ISA implementation as a plugin
 * 
 * This class wraps the existing IA-64 CPU implementation behind the IISA interface,
 * enabling it to work within the generic ISA plugin architecture.
 * 
 * Design:
 * - Delegates to existing IDecoder for instruction decoding
 * - Implements instruction execution using existing InstructionEx framework
 * - Maintains IA-64 specific state (registers, bundles, interrupts)
 * - Provides serialization for VM checkpointing
 * 
 * IA-64 Specific Features:
 * - Bundle-based execution (3 instructions per 128-bit bundle)
 * - Predicated execution support
 * - Register rotation and register stack engine
 * - EPIC parallel instruction semantics
 */
class IA64ISAPlugin : public IISA {
public:
    /**
     * Constructor
     * @param decoder IA-64 instruction decoder
     */
    explicit IA64ISAPlugin(IDecoder& decoder);
    
    /**
     * Constructor with optional components
     * @param decoder IA-64 instruction decoder
     * @param syscallDispatcher Optional syscall dispatcher
     * @param profiler Optional profiler
     */
    IA64ISAPlugin(IDecoder& decoder, SyscallDispatcher* syscallDispatcher, Profiler* profiler);
    
    ~IA64ISAPlugin() override = default;
    
    // ========================================================================
    // IISA Interface Implementation
    // ========================================================================
    
    std::string getName() const override { return "IA-64"; }
    std::string getVersion() const override { return "1.0"; }
    
    void reset() override;
    
    ISADecodeResult decode(IMemory& memory) override;
    size_t getInstructionLength(IMemory& memory, uint64_t address) override;
    
    ISAExecutionResult execute(IMemory& memory, const ISADecodeResult& decodeResult) override;
    ISAExecutionResult step(IMemory& memory) override;
    
    ISAState& getState() override { return state_; }
    const ISAState& getState() const override { return state_; }
    void setState(const ISAState& state) override;
    
    uint64_t getPC() const override { return state_.getCPUState().GetIP(); }
    void setPC(uint64_t pc) override { state_.getCPUState().SetIP(pc); }
    
    std::vector<uint8_t> serialize_state() const override;
    bool deserialize_state(const std::vector<uint8_t>& data) override;
    
    std::string dumpState() const override;
    std::string disassemble(IMemory& memory, uint64_t address) override;
    
    size_t getWordSize() const override { return 64; }
    bool isLittleEndian() const override { return true; }
    bool hasFeature(const std::string& feature) const override;
    
    // ========================================================================
    // IA-64 Specific Extensions
    // ========================================================================
    
    /**
     * Get reference to underlying CPUState for IA-64 specific operations
     * This provides access to IA-64 specific registers and state.
     */
    CPUState& getCPUState() { return state_.getCPUState(); }
    const CPUState& getCPUState() const { return state_.getCPUState(); }
    
    /**
     * Register access (IA-64 specific)
     */
    uint64_t readGR(size_t index) const;
    void writeGR(size_t index, uint64_t value);
    
    bool readPR(size_t index) const;
    void writePR(size_t index, bool value);
    
    uint64_t readBR(size_t index) const;
    void writeBR(size_t index, uint64_t value);
    
    uint64_t getCFM() const;
    void setCFM(uint64_t value);
    
    /**
     * Interrupt management (IA-64 specific)
     */
    void queueInterrupt(uint8_t vector);
    bool hasPendingInterrupt() const;
    void setInterruptsEnabled(bool enabled);
    bool areInterruptsEnabled() const;
    void setInterruptVectorBase(uint64_t baseAddress);
    uint64_t getInterruptVectorBase() const;
    void advanceITC(uint64_t ticks = 1);

    // Architectural indirect control-register access.  MOV_FROM_CR and
    // MOV_TO_CR use these entry points so IVR/EOI/TPR/ITV/ITM are not treated
    // as ordinary storage locations.  IRR0..IRR3 are read-only architectural
    // views over the canonical pending-vector queue.
    uint64_t readControlRegister(size_t selector);
    void writeControlRegister(size_t selector, uint64_t value);
    bool tryDeliverPendingInterrupt();
    bool hasInServiceInterrupt() const { return interruptInService_; }
    uint8_t getInServiceVector() const { return inServiceVector_; }
    const IA64InterruptTelemetry& getInterruptTelemetry() const {
        return interruptTelemetry_;
    }
    
    /**
     * Bundle execution state (IA-64 specific)
     */
    bool isAtBundleBoundary() const;
    size_t getCurrentSlot() const;
    
    /**
     * Set optional components
     */
    void setSyscallDispatcher(SyscallDispatcher* dispatcher) { 
        syscallDispatcher_ = dispatcher; 
    }
    
    void setProfiler(Profiler* profiler) { 
        profiler_ = profiler; 
    }

    /**
     * Provide the EFI boot image backing store directly from VMManager.
     * This lets the firmware file path consume the same extracted media
     * even if the live guest memory object is not the source of truth.
     */
    void setBootImageBackingStore(std::vector<uint8_t> bootImage);

    /**
     * Load the VM's initial EFI application as the firmware-created image
     * handle (EFI_IMAGE_HANDLE == 1).  This is the host-side equivalent of
     * EFI LoadImage for the firmware entry image: pages come from the shared
     * EFI memory map, PE sections/relocations use PEParser, and the initial
     * LoadedImage protocol is populated at the normal fixed handoff address.
     */
    struct InitialEfiImageInfo {
        uint64_t preferredImageBase = 0;
        uint64_t imageBase = 0;
        uint64_t imageSize = 0;
        uint64_t entryPoint = 0;
        uint32_t addressOfEntryPoint = 0;
        uint32_t relocationDirectoryRva = 0;
        uint32_t relocationDirectorySize = 0;
        uint64_t relocationBlocksProcessed = 0;
        uint64_t relocationsApplied = 0;
        uint64_t relocationErrors = 0;
        std::vector<uint32_t> relocationTypesEncountered;
        uint64_t globalPointer = 0;
        bool hasGlobalPointer = false;
    };

    bool loadInitialEfiImage(IMemory& memory,
                             const std::vector<uint8_t>& image,
                             InitialEfiImageInfo& result);

    /**
     * Register a page-aligned guest range that must remain unavailable to EFI
     * page and pool allocation. The reservation is folded into the EFI
     * memory-map descriptors before the first map is exposed.
     */
    bool reserveEfiMemoryRange(uint64_t physicalStart,
                               uint64_t size,
                               uint32_t memoryType);

    // Host input is delivered through the same bounded queue consumed by the
    // guest's EFI Simple Text Input protocol.
    static constexpr size_t kEfiInputQueueCapacity = 64;
    bool enqueueEfiInputKey(uint16_t scanCode, uint16_t unicodeChar,
                            uint32_t shiftState = 0, uint8_t toggleState = 0);

    struct EfiTraceSummary {
        struct PlacementEvent {
            uint64_t step = 0;
            uint64_t destination = 0;
            uint64_t source = 0;
            uint64_t length = 0;
            uint64_t cumulativeFileBackedBytes = 0;
            uint64_t elfOffset = 0;
            int segmentIndex = -1;
        };

        size_t textOutputCalls = 0;
        size_t openVolumeCalls = 0;
        size_t fileOpenCalls = 0;
        size_t fileReadCalls = 0;
        size_t fileGetInfoCalls = 0;
        size_t fileCloseCalls = 0;
        size_t fileGetPositionCalls = 0;
        size_t fileSetPositionCalls = 0;
        size_t getMemoryMapCalls = 0;
        size_t allocatePoolCalls = 0;
        size_t freePoolCalls = 0;
        size_t allocatePagesCalls = 0;
        size_t freePagesCalls = 0;
        size_t loadImageCalls = 0;
        size_t startImageCalls = 0;
        size_t exitBootServicesCalls = 0;
        size_t readKeyStrokeCalls = 0;
        size_t readKeyStrokeNotReadyCalls = 0;
        size_t readKeyStrokeSuccessCalls = 0;
        size_t waitForEventCalls = 0;
        size_t checkEventCalls = 0;
        uint64_t totalFileBytesRead = 0;
        uint64_t memoryMapKey = 0;
        std::vector<std::string> openFilePaths;
        std::vector<uint64_t> openFilePositions;
        std::vector<uint64_t> openFileSizes;
        std::vector<PlacementEvent> placementEvents;
    };

    EfiTraceSummary getEfiTraceSummary() const;

    // Readback evidence captured by EFI_FILE_PROTOCOL.Read.  guestBytes are
    // copied from guest memory after a successful firmware write, so the
    // matrix harness can verify the bytes that were actually visible to the
    // guest rather than trusting only the FAT source buffer.
    struct EfiFileReadTraceRecord {
        uint64_t cycle = 0;
        uint64_t callerIP = 0;
        uint64_t handle = 0;
        std::string path;
        uint64_t bufferAddress = 0;
        uint64_t requestedBytes = 0;
        uint64_t actualBytes = 0;
        uint64_t filePositionBefore = 0;
        uint64_t filePositionAfter = 0;
        uint64_t status = 0;
        bool isDirectory = false;
        bool guestBufferVerified = false;
        std::vector<uint8_t> guestBytes;
    };

    const std::vector<EfiFileReadTraceRecord>& getEfiFileReadTrace() const {
        return efiFileReadTrace_;
    }

    struct EfiHandoffCheckpointBoundary {
        bool valid = false;
        uint64_t callerIP = 0;
        size_t callerSlot = 0;
        uint64_t rawTarget = 0;
        uint64_t targetIP = 0;
        size_t targetSlot = 0;
    };

    // The boundary is raised only after the existing successful
    // ExitBootServices-to-kernel control-flow observation.  It is consumed by
    // the VM after instruction accounting and timer delivery complete.
    bool hasEfiHandoffCheckpointBoundary() const { return efiHandoffBoundaryPending_; }
    EfiHandoffCheckpointBoundary consumeEfiHandoffCheckpointBoundary();

    // Full IA-64/plugin state for the diagnostic checkpoint facility.  This is
    // intentionally separate from the legacy IISA serialization contract,
    // whose format predates NaT, translation-register, and RSE persistence.
    std::vector<uint8_t> serializeCheckpointState() const;
    bool deserializeCheckpointState(const std::vector<uint8_t>& data);
    
    /**
     * Get optional components
     */
    SyscallDispatcher* getSyscallDispatcher() const { 
        return syscallDispatcher_; 
    }
    
    Profiler* getProfiler() const { 
        return profiler_; 
    }
    
    bool isProfilingEnabled() const;
    
private:
    friend struct IA64ISAPluginCheckpointTestAccess;

    // ========================================================================
    // Internal Helper Methods
    // ========================================================================
    
    /**
     * Fetch and decode current bundle from memory
     */
    void fetchBundle(IMemory& memory);
    void capturePredicateGroupSnapshot();
    void rememberBranchTarget(uint64_t target);
    void logEfiServiceCall(IMemory& memory,
                           const char* serviceName,
                           uint64_t callerIP,
                           uint64_t descriptorAddress,
                           uint64_t codePointer,
                           uint64_t status);
    void logEfiVoidServiceCall(IMemory& memory,
                               const char* serviceName,
                               uint64_t callerIP,
                               uint64_t descriptorAddress,
                               uint64_t codePointer);
    void recordRecentInstruction(uint64_t ip, size_t slot, const std::string& disasm);
    void recordTrackedRegisterWrite(size_t reg, uint64_t value, uint64_t ip, size_t slot, const std::string& disasm);
    void recordPlacementTelemetry(const CPUState& cpu);
    void dumpRecentFaultContext(const CPUState& cpu, uint64_t ip, size_t slot, const InstructionEx& instr, uint64_t baseBefore) const;
    bool ensureEfiHandoffLayout(IMemory& memory);
    bool ensureEfiBootFat(IMemory& memory);
    void installFileProtocolTable(IMemory& memory, uint64_t protocolAddress);
    uint64_t allocateEfiPool(IMemory& memory,
                             uint64_t size,
                             uint32_t memoryType,
                             uint64_t alignment = 16);
    uint64_t allocateEfiImagePages(IMemory& memory,
                                   uint64_t numberOfPages,
                                   uint32_t memoryType);
    bool releaseEfiImagePages(uint64_t physicalStart,
                              uint64_t numberOfPages);
    uint64_t handleEfiLoadImage(IMemory& memory);
    uint64_t handleEfiFreePool(IMemory& memory);
    uint64_t handleEfiFileOpen(IMemory& memory);
    uint64_t handleEfiFileRead(IMemory& memory);
    uint64_t handleEfiFileGetInfo(IMemory& memory);
    uint64_t handleEfiFileClose(IMemory& memory);
    uint64_t handleEfiFileGetPosition(IMemory& memory);
    uint64_t handleEfiFileSetPosition(IMemory& memory);
    uint64_t handleEfiInstallProtocolInterface(IMemory& memory);
    uint64_t handleEfiLocateHandle(IMemory& memory);
    uint64_t handleEfiLocateProtocol(IMemory& memory);
    void resetEfiConsoleInput();
    uint64_t handleEfiReadKeyStroke(IMemory& memory, bool extended);
    uint64_t handleEfiWaitForEvent(IMemory& memory, bool checkOnly);
    bool ensureEfiMemoryMap(IMemory& memory);
    bool replaceEfiMemoryMapRange(uint64_t physicalStart,
                                  uint64_t numberOfPages,
                                  uint32_t type);
    uint64_t handleEfiAllocatePages(IMemory& memory);
    uint64_t handleEfiGetMemoryMap(IMemory& memory);
    void resetEfiProtocolAttachments();
    
    /**
     * Execute a single IA-64 instruction
     */
    bool executeInstruction(IMemory& memory, const InstructionEx& instr, bool ignorePredicate = false);
    
    /**
     * Apply register rotation for IA-64 stacked registers
     */
    size_t applyRegisterRotation(size_t logicalReg, char regType) const;
    
    /**
     * Check predicate register value (with rotation)
     */
    bool checkPredicate(size_t predicateReg) const;
    
    /**
     * Service pending interrupts
     */
    bool servicePendingInterrupt();
    void enterTranslationFault(const IA64TranslationFault& fault,
                              bool mandatoryRseTransfer,
                              bool incompleteTargetFrame,
                              uint64_t faultingInstructionIP,
                              uint64_t interruptedPsr);
    void enterBreakInstructionFault(uint64_t immediate);
    void enterInstructionFault(const IA64InstructionFault& fault);
    bool isInterruptEligible(uint8_t vector) const;
    int findHighestEligibleInterrupt() const;
    void updateIntervalTimer();
    void noteInterruptTransaction(uint8_t vector);
    
    /**
     * Extract rotation bases from CFM
     */
    uint8_t getGRRotationBase() const;
    uint8_t getFRRotationBase() const;
    uint8_t getPRRotationBase() const;
    
    // ========================================================================
    // Member Variables
    // ========================================================================
    
    IDecoder& decoder_;
    IA64ISAState state_;
    
    // Optional components
    SyscallDispatcher* syscallDispatcher_;
    Profiler* profiler_;
    
    // Cached decoded instruction for execute()
    InstructionEx cachedInstruction_;
    bool hasCachedInstruction_;
    uint64_t efiCurrentTpl_;
    uint64_t lastEfiDescriptorFieldAddress_;
    struct EfiProtocolAttachment {
        uint64_t handle;
        std::array<uint8_t, 16> protocol;
        uint64_t interfaceAddress;
    };
    std::vector<EfiProtocolAttachment> efiProtocolAttachments_;
    uint64_t efiNextSyntheticHandle_;
    size_t efiTextOutputCalls_;
    size_t efiTextOutputMirrored_;
    size_t efiTextOutputFramebuffer_;
    size_t efiOpenVolumeCalls_;
    size_t efiSimpleFsProtocolReturns_;
    size_t efiGenericSuccessCalls_;
    size_t efiGenericUnsupportedCalls_;
    size_t efiZeroGuidProtocolCalls_;
    size_t efiHandleProtocolCalls_;
    size_t efiLocateHandleCalls_;
    size_t efiLocateProtocolCalls_;
    size_t efiGetMemoryMapCalls_;
    size_t efiExitBootServicesCalls_;
    size_t efiAllocatePoolCalls_;
    size_t efiAllocatePagesCalls_;
    size_t efiFreePagesCalls_;
    size_t efiFreePoolCalls_;
    size_t efiCopyMemCalls_;
    size_t efiLoadImageCalls_;
    size_t efiStartImageCalls_;
    size_t efiSetMemCalls_;
    size_t efiFileOpenCalls_;
    size_t efiFileReadCalls_;
    size_t efiFileGetInfoCalls_;
    size_t efiFileCloseCalls_;
    size_t efiFileSetPositionCalls_;
    size_t efiFileGetPositionCalls_;
    size_t efiReadKeyStrokeCalls_;
    size_t efiReadKeyStrokeExCalls_;
    size_t efiReadKeyStrokeNotReadyCalls_;
    size_t efiReadKeyStrokeSuccessCalls_;
    size_t efiReadKeyStrokeExNotReadyCalls_;
    size_t efiReadKeyStrokeExSuccessCalls_;
    size_t efiWaitForEventCalls_;
    size_t efiCheckEventCalls_;
    size_t efiFirstSuccessfulFileOpen_;
    uint64_t efiTotalFileBytesRead_;
    size_t descriptorCallCount_;
    size_t gpSwitchCount_;
    size_t suspiciousGpCount_;
    size_t unknownRegionCallCount_;
    size_t recoveredLoadStoreCount_;
    size_t postSimpleFsTraceBudget_;
    bool postSimpleFsTraceActive_;
    uint64_t postSimpleFsProtocolAddress_;
    std::string lastEfiCallName_;
    uint64_t lastEfiCallIP_;
    uint64_t lastDescriptorAddress_;
    uint64_t lastDescriptorCode_;
    uint64_t lastDescriptorGp_;
    std::vector<uint64_t> lastBranchTargets_;
    struct RecentInstructionTrace {
        uint64_t ip = 0;
        size_t slot = 0;
        std::string disasm;
    };
    struct RecentRegisterWriteTrace {
        size_t reg = 0;
        uint64_t value = 0;
        bool nat = false;
        uint64_t ip = 0;
        size_t slot = 0;
        std::string disasm;
    };
    std::deque<RecentInstructionTrace> recentInstructions_;
    std::deque<RecentRegisterWriteTrace> recentTrackedRegisterWrites_;
    std::map<size_t, RecentRegisterWriteTrace> lastTrackedRegisterWrites_;
    size_t recentInstructionSequenceRepeatCount_;
    uint64_t pluginStepOrdinal_ = 0;
    uint64_t handoffInstructionTraceTarget_ = 0;
    size_t handoffInstructionTraceRemaining_ = 0;
    bool handoffInstructionTraceActive_ = false;
    uint64_t placementStepCount_ = 0;
    uint64_t placementFileBackedBytes_ = 0;
    std::vector<EfiTraceSummary::PlacementEvent> placementEvents_;

    struct EfiFileHandle {
        uint64_t protocolAddress = 0;
        std::string path;
        bool isDirectory = false;
        std::vector<uint8_t> data;
        std::vector<guideXOS::FATFileInfo> directoryEntries;
        size_t directoryIndex = 0;
        uint64_t position = 0;
    };
    std::map<uint64_t, EfiFileHandle> efiFileHandles_;
    std::vector<EfiFileReadTraceRecord> efiFileReadTrace_;

    struct EfiInputKey {
        uint16_t scanCode = 0;
        uint16_t unicodeChar = 0;
        uint32_t shiftState = 0;
        uint8_t toggleState = 0;
    };
    std::deque<EfiInputKey> efiInputQueue_;

    using EfiMemoryDescriptor = ia64::EfiMemoryDescriptor;
    struct EfiMemoryReservation {
        uint32_t type = 0;
        uint64_t physicalStart = 0;
        uint64_t numberOfPages = 0;
    };
    struct EfiPageAllocation {
        uint64_t physicalStart = 0;
        uint64_t numberOfPages = 0;
        uint32_t type = 0;
    };
    struct EfiPoolAllocation {
        uint64_t physicalStart = 0;
        uint64_t numberOfPages = 0;
        uint32_t type = 0;
    };
    struct EfiLoadedImage {
        uint64_t handle = 0;
        uint64_t protocolAddress = 0;
        uint64_t parentHandle = 0;
        uint64_t deviceHandle = 0;
        uint64_t imageBase = 0;
        uint64_t imageSize = 0;
        uint64_t entryPoint = 0;
        uint64_t globalPointer = 0;
        uint64_t filePath = 0;
    };
    std::vector<EfiMemoryDescriptor> efiMemoryMap_;
    std::vector<EfiMemoryReservation> efiMemoryReservations_;
    std::vector<EfiPageAllocation> efiPageAllocations_;
    std::vector<EfiPoolAllocation> efiPoolAllocations_;
    std::map<uint64_t, EfiLoadedImage> efiLoadedImages_;
    uint64_t efiMemoryMapKey_;
    uint64_t efiMemoryMapMemorySize_;
    bool efiMemoryMapInitialized_;
    std::vector<uint8_t> efiBootImage_;
    std::unique_ptr<guideXOS::FATParser> efiBootFat_;
    bool efiBootImageFromVmManager_;
    uint64_t efiHandoffLayoutMemorySize_;
    bool efiHandoffLayoutInitialized_;

    // Narrow diagnostics for register_config_options only.
    uint64_t pendingRegisterConfigEntryTarget_;
    uint64_t pendingRegisterConfigEntryCallsite_;
    bool pendingRegisterConfigEntryArmed_;
    bool efiHandoffBoundaryPending_;
    EfiHandoffCheckpointBoundary efiHandoffBoundary_;
    bool efiHandoffCheckpointConsumed_;

    // IA-64 local interrupt-controller and interval-timer state.  Pending
    // vectors remain in IA64ISAState so existing checkpoint payloads retain
    // their queue; these fields are appended as optional checkpoint data.
    bool interruptInService_ = false;
    uint8_t inServiceVector_ = IA64_SPURIOUS_INT_VECTOR;
    bool timerCompareLatched_ = false;
    bool intervalTimerConfigured_ = false;
    IA64InterruptTelemetry interruptTelemetry_;
    bool lastInterruptTransactionValid_ = false;
    uint64_t lastInterruptTransactionIP_ = 0;
    uint8_t lastInterruptTransactionVector_ = IA64_SPURIOUS_INT_VECTOR;
    uint64_t lastInterruptTransactionTPR_ = 0;
    uint64_t lastInterruptTransactionITV_ = 0;
    uint64_t lastInterruptTransactionITM_ = 0;
};

/**
 * Factory function for creating IA-64 ISA instances
 */
std::unique_ptr<IISA> createIA64ISA(IDecoder& decoder);

std::unique_ptr<IISA> createIA64ISA(IDecoder& decoder, 
                                     SyscallDispatcher* syscallDispatcher,
                                     Profiler* profiler);

} // namespace ia64
