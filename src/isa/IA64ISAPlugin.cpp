#include "IA64ISAPlugin.h"
#include "IA64AddressTranslation.h"
#include "IA64EfiBootLifecycle.h"
#include "IA64EfiHandoffLayout.h"
#include "IA64AcpiFirmware.h"
#include "IA64SalFirmware.h"
#include "SyscallDispatcher.h"
#include "Profiler.h"
#include "PEParser.h"
#include "memory.h"
#include "BootStageTrace.h"
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <cstring>
#include <array>
#include <cctype>
#include <algorithm>
#include <iomanip>
#include <cstdint>
#include <utility>
#include <cstdlib>
#include <new>
#include <limits>
#include <fstream>
#include <filesystem>

namespace ia64 {

namespace {

struct CountedLoopTraceState {
    bool active = false;
    uint64_t start = 0;
    uint64_t end = 0;
    uint64_t suppressed = 0;
};

CountedLoopTraceState g_countedLoopTrace;

bool isStaticRegisterPalProcedure(uint64_t index) {
    return index <= 255 || (index >= 512 && index <= 767) || index >= 1024;
}

bool isStackedRegisterPalProcedure(uint64_t index) {
    return (index >= 256 && index <= 511) ||
           (index >= 768 && index <= 1023);
}

bool environmentFlagEnabled(const char* name) {
    const char* raw = nullptr;
#ifdef _MSC_VER
    char* rawBuffer = nullptr;
    size_t rawLength = 0;
    if (_dupenv_s(&rawBuffer, &rawLength, name) != 0) {
        return false;
    }
    raw = rawBuffer;
#else
    raw = std::getenv(name);
#endif
    if (!raw || *raw == '\0') {
#ifdef _MSC_VER
        std::free(const_cast<char*>(raw));
#endif
        return false;
    }
    std::string value(raw);
#ifdef _MSC_VER
    std::free(const_cast<char*>(raw));
#endif
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value != "0" &&
           value != "false" &&
           value != "off" &&
           value != "no";
}

uint64_t configuredBranchTraceTarget() {
    static const uint64_t target = []() {
        const char* raw = nullptr;
#ifdef _MSC_VER
        char* rawBuffer = nullptr;
        size_t rawLength = 0;
        if (_dupenv_s(&rawBuffer, &rawLength, "GUIDEXOS_IA64_TRACE_BRANCH_TARGET") != 0) {
            return uint64_t{0};
        }
        raw = rawBuffer;
#else
        raw = std::getenv("GUIDEXOS_IA64_TRACE_BRANCH_TARGET");
#endif
        if (!raw || *raw == '\0') {
#ifdef _MSC_VER
            std::free(const_cast<char*>(raw));
#endif
            return uint64_t{0};
        }
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(raw, &end, 0);
        const bool valid = end != raw && *end == '\0';
#ifdef _MSC_VER
        std::free(const_cast<char*>(raw));
#endif
        return valid ? static_cast<uint64_t>(parsed) : uint64_t{0};
    }();
    return target;
}

size_t configuredBranchTraceInstructionCount() {
    static const size_t count = []() {
        const char* raw = nullptr;
#ifdef _MSC_VER
        char* rawBuffer = nullptr;
        size_t rawLength = 0;
        if (_dupenv_s(&rawBuffer, &rawLength,
                      "GUIDEXOS_IA64_TRACE_BRANCH_INSTRUCTIONS") != 0) {
            return size_t{1000};
        }
        raw = rawBuffer;
#else
        raw = std::getenv("GUIDEXOS_IA64_TRACE_BRANCH_INSTRUCTIONS");
#endif
        if (!raw || *raw == '\0') {
#ifdef _MSC_VER
            std::free(const_cast<char*>(raw));
#endif
            return size_t{1000};
        }
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(raw, &end, 0);
        const bool valid = end != raw && *end == '\0';
#ifdef _MSC_VER
        std::free(const_cast<char*>(raw));
#endif
        if (!valid || parsed == 0) return size_t{0};
        return static_cast<size_t>(std::min<unsigned long long>(parsed, 1000ULL));
    }();
    return count;
}

std::string environmentValue(const char* name) {
#ifdef _MSC_VER
    char* raw = nullptr;
    size_t length = 0;
    if (_dupenv_s(&raw, &length, name) != 0 || !raw) return {};
    std::string value(raw);
    std::free(raw);
    return value;
#else
    const char* raw = std::getenv(name);
    return raw ? std::string(raw) : std::string();
#endif
}

bool shouldSuppressVerboseTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_SUPPRESS_VERBOSE_TRACE");
    return enabled;
}

bool shouldEmitInstructionTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_INSTRUCTION_TRACE");
    return enabled;
}

bool shouldEmitPlacementTelemetry() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_PLACEMENT_TRACE");
    return enabled;
}

bool shouldEmitBootPathTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_BOOT_PATH_TRACE");
    return enabled;
}

bool shouldEmitGuestRelocationTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_RELOCATION_TRACE");
    return enabled;
}

bool shouldEmitGpRelativeDataDiag() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_EFI_DIAG_SEED_LOAD_OPTIONS");
    return enabled;
}

bool shouldEmitA5dTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_A5D_TRACE");
    return enabled;
}

bool shouldEmitPalTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_PAL_TRACE");
    return enabled;
}

bool shouldEmitIa64TimeLoopTrace() {
    static const bool enabled = environmentFlagEnabled("GUIDEXOS_IA64_TIME_LOOP_TRACE");
    return enabled;
}

uint64_t gPalDispatchCount = 0;

bool isA5dTraceIP(uint64_t ip) {
    // The replay executes the kernel image at its flat physical placement.
    // Keep the helper range containing POPCNT, and include the A5D function
    // plus its nearby caller so the trace can prove the complete call/return
    // path without enabling a process-wide instruction trace.
    return (ip >= 0x043F0000ULL && ip < 0x043F4000ULL) ||
           (ip >= 0x04A5D400ULL && ip < 0x04A5D560ULL) ||
           (ip >= 0x04A11200ULL && ip < 0x04A11320ULL);
}

constexpr uint64_t kRegisterConfigCallsiteA = 0xEC60ULL;
constexpr uint64_t kRegisterConfigCallsiteB = 0xECA0ULL;
constexpr uint64_t kRegisterConfigComputedListHead0Delta = 0x1FAFB0ULL;
constexpr uint64_t kRegisterConfigComputedListHead1Delta = 0x1FAFA8ULL;
constexpr uint64_t kRegisterConfigExpectedListHead0 = 0x382D0ULL;
constexpr uint64_t kRegisterConfigExpectedListHead1 = 0x382D8ULL;

bool isRegisterConfigCallsite(uint64_t ip) {
    return ip == kRegisterConfigCallsiteA || ip == kRegisterConfigCallsiteB;
}

bool isLikelyGuestPointer(const IMemory& memory, uint64_t value) {
    return value >= 0x1000ULL && value < memory.GetTotalSize();
}

constexpr uint64_t EFI_STATUS_SUCCESS = 0ULL;
constexpr uint64_t EFI_STATUS_INVALID_PARAMETER = 0x8000000000000002ULL;
constexpr uint64_t EFI_STATUS_UNSUPPORTED = 0x8000000000000003ULL;
constexpr uint64_t EFI_STATUS_BUFFER_TOO_SMALL = 0x8000000000000005ULL;
constexpr uint64_t EFI_STATUS_DEVICE_ERROR = 0x8000000000000007ULL;
constexpr uint64_t EFI_STATUS_WRITE_PROTECTED = 0x8000000000000008ULL;
constexpr uint64_t EFI_STATUS_OUT_OF_RESOURCES = 0x8000000000000009ULL;
constexpr uint64_t EFI_STATUS_NOT_FOUND = 0x800000000000000EULL;
constexpr uint64_t EFI_STATUS_NO_MEDIA = 0x800000000000000CULL;
constexpr uint64_t EFI_STATUS_NOT_READY = 0x8000000000000006ULL;
constexpr uint64_t EFI_CONSOLE_INPUT_HANDLE = 0x41ULL;
constexpr uint64_t EFI_IMAGE_HANDLE = 0x1ULL;
constexpr uint64_t EFI_IMAGE_DEVICE_HANDLE = 0x40ULL;
constexpr uint64_t EFI_LOCATE_SEARCH_ALL_HANDLES = 0ULL;
constexpr uint64_t EFI_LOCATE_SEARCH_BY_REGISTER_NOTIFY = 1ULL;
constexpr uint64_t EFI_LOCATE_SEARCH_BY_PROTOCOL = 2ULL;
constexpr uint64_t EFI_PAGE_SIZE = 0x1000ULL;
constexpr uint32_t EFI_ALLOCATE_ANY_PAGES = 0U;
constexpr uint32_t EFI_ALLOCATE_MAX_ADDRESS = 1U;
constexpr uint32_t EFI_ALLOCATE_ADDRESS = 2U;
constexpr uint32_t EFI_MAX_MEMORY_TYPE = 16U;
constexpr uint32_t EFI_MEMORY_RESERVED = 0U;
constexpr uint32_t EFI_MEMORY_LOADER_CODE = 1U;
constexpr uint32_t EFI_MEMORY_LOADER_DATA = 2U;
constexpr uint32_t EFI_MEMORY_BOOT_SERVICES_CODE = 3U;
constexpr uint32_t EFI_MEMORY_BOOT_SERVICES_DATA = 4U;
constexpr uint32_t EFI_MEMORY_RUNTIME_CODE = 5U;
constexpr uint32_t EFI_MEMORY_RUNTIME_DATA = 6U;
constexpr uint32_t EFI_MEMORY_CONVENTIONAL = 7U;
constexpr uint32_t EFI_MEMORY_UNUSABLE = 8U;
constexpr uint32_t EFI_MEMORY_MMIO = 11U;
constexpr uint32_t EFI_MEMORY_MMIO_PORT = 12U;
constexpr uint32_t EFI_MEMORY_PAL_CODE = 13U;
constexpr uint32_t EFI_MEMORY_PERSISTENT = 14U;
constexpr uint32_t EFI_MEMORY_UNACCEPTED = 15U;
constexpr uint64_t EFI_MEMORY_ATTRIBUTES = 0xFULL;

bool isValidEfiPoolType(uint32_t type) {
    return type == EFI_MEMORY_LOADER_DATA ||
           type == EFI_MEMORY_BOOT_SERVICES_DATA ||
           type == EFI_MEMORY_RUNTIME_DATA;
}

constexpr uint64_t EFI_DEFAULT_HANDOFF_REGION_BASE = 0x1FE00000ULL;
constexpr uint64_t EFI_DEFAULT_HANDOFF_REGION_END = 0x20000000ULL;
uint64_t EFI_HANDOFF_REGION_BASE = EFI_DEFAULT_HANDOFF_REGION_BASE;
uint64_t EFI_HANDOFF_REGION_END = EFI_DEFAULT_HANDOFF_REGION_END;
uint64_t EFI_CONFIGURATION_TABLE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiConfigurationTableOffset;
uint64_t EFI_SAL_SYSTEM_TABLE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSalSystemTableOffset;
uint64_t EFI_SAL_PROCEDURE_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSalProcedureCodeOffset;
uint64_t EFI_PAL_PROCEDURE_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiPalProcedureCodeOffset;
uint64_t EFI_SAL_GLOBAL_POINTER_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSalGlobalPointerOffset;
uint64_t EFI_RSDP_ADDR = EFI_HANDOFF_REGION_BASE + kEfiRsdpOffset;
uint64_t EFI_RSDT_ADDR = EFI_HANDOFF_REGION_BASE + kEfiRsdtOffset;
uint64_t EFI_XSDT_ADDR = EFI_HANDOFF_REGION_BASE + kEfiXsdtOffset;
uint64_t EFI_MADT_ADDR = EFI_HANDOFF_REGION_BASE + kEfiMadtOffset;
uint64_t EFI_FADT_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFadtOffset;
uint64_t EFI_FACS_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFacsOffset;
uint64_t EFI_DSDT_ADDR = EFI_HANDOFF_REGION_BASE + kEfiDsdtOffset;
uint64_t EFI_RUNTIME_SERVICES_ADDR = EFI_HANDOFF_REGION_BASE + kEfiRuntimeServicesOffset;
uint64_t EFI_BOOT_SERVICES_ADDR = EFI_HANDOFF_REGION_BASE + kEfiBootServicesOffset;
uint64_t EFI_BOOT_IMAGE_METADATA_ADDR = EFI_HANDOFF_REGION_BASE + kEfiBootImageMetadataOffset;
constexpr uint64_t EFI_BOOT_IMAGE_METADATA_SIGNATURE = 0x42465441494D4645ULL; // "EFMIATFB"
constexpr uint64_t EFI_BOOT_IMAGE_GUEST_BASE = 0x18000000ULL;
uint64_t EFI_OPEN_VOLUME_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiOpenVolumeStubCodeOffset;
uint64_t EFI_OPEN_VOLUME_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiOpenVolumeStubDescOffset;
uint64_t EFI_LOADED_IMAGE_PROTOCOL_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLoadedImageProtocolOffset;
uint64_t EFI_GET_VARIABLE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiGetVariableStubDescOffset;
uint64_t EFI_ALLOCATE_POOL_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiAllocatePoolStubDescOffset;
uint64_t EFI_HANDLE_PROTOCOL_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiHandleProtocolStubDescOffset;
uint64_t EFI_UNSUPPORTED_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiUnsupportedStubDescOffset;
uint64_t EFI_SUCCESS_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSuccessStubDescOffset;
uint64_t EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSimpleFileSystemProtocolOffset;
uint64_t EFI_ROOT_FILE_PROTOCOL_ADDR = EFI_HANDOFF_REGION_BASE + kEfiRootFileProtocolOffset;
uint64_t EFI_TEXT_OUTPUT_PROTOCOL_ADDR = EFI_HANDOFF_REGION_BASE + kEfiTextOutputProtocolOffset;
uint64_t EFI_TEXT_OUTPUT_MODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiTextOutputModeOffset;
uint64_t EFI_TEXT_OUTPUT_STRING_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiTextOutputStringStubCodeOffset;
uint64_t EFI_TEXT_OUTPUT_STRING_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiTextOutputStringStubDescOffset;
uint64_t EFI_TEXT_OUTPUT_QUERY_MODE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiTextOutputQueryModeStubCodeOffset;
uint64_t EFI_TEXT_OUTPUT_QUERY_MODE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiTextOutputQueryModeStubDescOffset;
uint64_t EFI_FILE_OPEN_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileOpenStubCodeOffset;
uint64_t EFI_FILE_OPEN_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileOpenStubDescOffset;
uint64_t EFI_FILE_CLOSE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileCloseStubCodeOffset;
uint64_t EFI_FILE_CLOSE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileCloseStubDescOffset;
uint64_t EFI_FILE_READ_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileReadStubCodeOffset;
uint64_t EFI_FILE_READ_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileReadStubDescOffset;
uint64_t EFI_FILE_GET_POSITION_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileGetPositionStubCodeOffset;
uint64_t EFI_FILE_GET_POSITION_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileGetPositionStubDescOffset;
uint64_t EFI_FILE_SET_POSITION_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileSetPositionStubCodeOffset;
uint64_t EFI_FILE_SET_POSITION_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileSetPositionStubDescOffset;
uint64_t EFI_FILE_GET_INFO_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileGetInfoStubCodeOffset;
uint64_t EFI_FILE_GET_INFO_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiFileGetInfoStubDescOffset;
uint64_t EFI_LOCATE_HANDLE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLocateHandleStubCodeOffset;
uint64_t EFI_LOCATE_HANDLE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLocateHandleStubDescOffset;
uint64_t EFI_LOCATE_PROTOCOL_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLocateProtocolStubCodeOffset;
uint64_t EFI_LOCATE_PROTOCOL_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLocateProtocolStubDescOffset;
uint64_t EFI_GET_MEMORY_MAP_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiGetMemoryMapStubCodeOffset;
uint64_t EFI_GET_MEMORY_MAP_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiGetMemoryMapStubDescOffset;
uint64_t EFI_EXIT_BOOT_SERVICES_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiExitBootServicesStubCodeOffset;
uint64_t EFI_EXIT_BOOT_SERVICES_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiExitBootServicesStubDescOffset;
uint64_t EFI_LOAD_IMAGE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLoadImageStubCodeOffset;
uint64_t EFI_LOAD_IMAGE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLoadImageStubDescOffset;
uint64_t EFI_START_IMAGE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiStartImageStubCodeOffset;
uint64_t EFI_START_IMAGE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiStartImageStubDescOffset;
uint64_t EFI_SET_MEM_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSetMemStubCodeOffset;
uint64_t EFI_SET_MEM_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSetMemStubDescOffset;
uint64_t EFI_SIMPLE_TEXT_INPUT_PROTOCOL_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSimpleTextInputProtocolOffset;
uint64_t EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSimpleTextInputExProtocolOffset;
uint64_t EFI_CONSOLE_INPUT_EVENT_ADDR = EFI_HANDOFF_REGION_BASE + kEfiConsoleInputEventOffset;
uint64_t EFI_INPUT_RESET_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputResetStubCodeOffset;
uint64_t EFI_INPUT_RESET_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputResetStubDescOffset;
uint64_t EFI_INPUT_READ_KEY_STROKE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputReadKeyStrokeStubCodeOffset;
uint64_t EFI_INPUT_READ_KEY_STROKE_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputReadKeyStrokeStubDescOffset;
uint64_t EFI_INPUT_READ_KEY_STROKE_EX_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputReadKeyStrokeExStubCodeOffset;
uint64_t EFI_INPUT_READ_KEY_STROKE_EX_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputReadKeyStrokeExStubDescOffset;
uint64_t EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputRegisterKeyNotifyStubCodeOffset;
uint64_t EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputRegisterKeyNotifyStubDescOffset;
uint64_t EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputUnregisterKeyNotifyStubCodeOffset;
uint64_t EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiInputUnregisterKeyNotifyStubDescOffset;
uint64_t EFI_WAIT_FOR_EVENT_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiWaitForEventStubCodeOffset;
uint64_t EFI_WAIT_FOR_EVENT_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiWaitForEventStubDescOffset;
uint64_t EFI_CHECK_EVENT_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiCheckEventStubCodeOffset;
uint64_t EFI_CHECK_EVENT_STUB_DESC_ADDR = EFI_HANDOFF_REGION_BASE + kEfiCheckEventStubDescOffset;
uint64_t EFI_LOADED_IMAGE_FILE_PATH_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLoadedImageFilePathOffset;
uint64_t EFI_LOADED_IMAGE_LOAD_OPTIONS_ADDR = EFI_HANDOFF_REGION_BASE + kEfiLoadedImageLoadOptionsOffset;
uint64_t EFI_GET_VARIABLE_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiGetVariableStubCodeOffset;
uint64_t EFI_ALLOCATE_POOL_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiAllocatePoolStubCodeOffset;
uint64_t EFI_HANDLE_PROTOCOL_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiHandleProtocolStubCodeOffset;
uint64_t EFI_UNSUPPORTED_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiUnsupportedStubCodeOffset;
uint64_t EFI_SUCCESS_STUB_CODE_ADDR = EFI_HANDOFF_REGION_BASE + kEfiSuccessStubCodeOffset;
uint64_t EFI_LOADED_IMAGE_LOAD_OPTIONS_TRACE_ADDR = EFI_LOADED_IMAGE_LOAD_OPTIONS_ADDR;
uint64_t EFI_POST_SIMPLEFS_OUT_WATCH_ADDR = EFI_HANDOFF_REGION_BASE + 0x193010ULL;
constexpr bool IA64_STRICT_RECOVERY = true;
constexpr uint64_t IA64_EXECUTABLE_IMAGE_BASE = 0x100000ULL;
constexpr uint64_t IA64_EXECUTABLE_IMAGE_END = 0x200000ULL;
using EfiGuid = std::array<uint8_t, 16>;
struct EfiSlotName {
    uint64_t offset;
    const char* name;
};

std::string cpuSummary(const CPUState& cpu) {
    const RSEState& rse = cpu.GetRSEState();
    size_t invalidPartitions = 0;
    size_t cleanPartitions = 0;
    size_t dirtyPartitions = 0;
    size_t currentPartitions = 0;
    for (RSERegisterPartition partition : rse.physicalPartition) {
        switch (partition) {
            case RSERegisterPartition::INVALID: ++invalidPartitions; break;
            case RSERegisterPartition::CLEAN: ++cleanPartitions; break;
            case RSERegisterPartition::DIRTY: ++dirtyPartitions; break;
            case RSERegisterPartition::CURRENT: ++currentPartitions; break;
        }
    }
    std::ostringstream oss;
    oss << "ip=" << BootStageTrace::Hex(cpu.GetIP())
        << " r1_gp=" << BootStageTrace::Hex(cpu.GetGR(1))
        << " r8_ret=" << BootStageTrace::Hex(cpu.GetGR(8))
        << " r12_sp=" << BootStageTrace::Hex(cpu.GetGR(12))
        << " r32=" << BootStageTrace::Hex(cpu.GetGR(32))
        << " r33=" << BootStageTrace::Hex(cpu.GetGR(33))
        << " br0=" << BootStageTrace::Hex(cpu.GetBR(0))
        << " br6=" << BootStageTrace::Hex(cpu.GetBR(6))
        << " cfm=" << BootStageTrace::Hex(cpu.GetCFM())
        << " psr=" << BootStageTrace::Hex(cpu.GetPSR())
        << " rsc=" << BootStageTrace::Hex(rse.rsc)
        << " bsp=" << BootStageTrace::Hex(rse.bsp)
        << " bspstore=" << BootStageTrace::Hex(rse.bspstore)
        << " rnat=" << BootStageTrace::Hex(rse.rnat)
        << " pfs=" << BootStageTrace::Hex(rse.pfs)
        << " bspLoad=" << BootStageTrace::Hex(rse.bspLoad)
        << " rseRing={bof:" << static_cast<unsigned>(rse.bof)
        << ",store:" << static_cast<unsigned>(rse.storeReg)
        << ",load:" << static_cast<unsigned>(rse.loadReg)
        << ",sof:" << static_cast<unsigned>(rse.sof)
        << ",sol:" << static_cast<unsigned>(rse.sol)
        << ",sor:" << static_cast<unsigned>(rse.sor) << '}'
        << " rsePartitions={invalid:" << invalidPartitions
        << ",clean:" << cleanPartitions
        << ",dirty:" << dirtyPartitions
        << ",current:" << currentPartitions << '}';
    return oss.str();
}

std::string predicateWindowSummary(const CPUState& cpu, size_t count = 8) {
    std::ostringstream oss;
    for (size_t i = 0; i < count; ++i) {
        if (i != 0) {
            oss << ' ';
        }
        oss << 'p' << i << '=' << (cpu.GetPR(i) ? 1 : 0);
    }
    return oss.str();
}

std::string generalRegisterWindowSummary(const CPUState& cpu, size_t first, size_t count) {
    std::ostringstream oss;
    for (size_t i = 0; i < count; ++i) {
        if (i != 0) {
            oss << ' ';
        }
        const size_t reg = first + i;
        oss << 'r' << reg << '=' << BootStageTrace::Hex(cpu.GetGR(reg));
    }
    return oss.str();
}

std::string formatHex(uint64_t value) {
    std::ostringstream oss;
    oss << "0x" << std::hex << value;
    return oss.str();
}

void logScanLoopState(const char* phase, const CPUState& cpu, size_t slot,
                      const InstructionEx& instr) {
    std::cout << "[IA64-SCAN] phase=" << phase
              << " ip=" << formatHex(cpu.GetIP())
              << " slot=" << std::dec << slot
              << " instr=\"" << instr.GetDisassembly() << "\""
              << " r1=" << formatHex(cpu.GetGR(1))
              << " r8=" << formatHex(cpu.GetGR(8))
              << " r12=" << formatHex(cpu.GetGR(12))
              << " r16=" << formatHex(cpu.GetGR(16))
              << " r17=" << formatHex(cpu.GetGR(17))
              << " r18=" << formatHex(cpu.GetGR(18))
              << " r19=" << formatHex(cpu.GetGR(19))
              << " r20=" << formatHex(cpu.GetGR(20))
              << " r21=" << formatHex(cpu.GetGR(21))
              << " r22=" << formatHex(cpu.GetGR(22))
              << " r23=" << formatHex(cpu.GetGR(23))
              << " r24=" << formatHex(cpu.GetGR(24))
              << " r25=" << formatHex(cpu.GetGR(25))
              << " r26=" << formatHex(cpu.GetGR(26))
              << " r27=" << formatHex(cpu.GetGR(27))
              << " r32=" << formatHex(cpu.GetGR(32))
              << " r33=" << formatHex(cpu.GetGR(33))
              << " br0=" << formatHex(cpu.GetBR(0))
              << " br4=" << formatHex(cpu.GetBR(4))
              << " br6=" << formatHex(cpu.GetBR(6))
              << " p6=" << cpu.GetPR(6)
              << " p7=" << cpu.GetPR(7)
              << " p8=" << cpu.GetPR(8)
              << " cfm=" << formatHex(cpu.GetCFM())
              << std::dec << std::endl;
}

bool isBranchRegisterTargetInstruction(InstructionType type) {
    return type == InstructionType::BR_COND ||
           type == InstructionType::BR_CALL ||
           type == InstructionType::BR_RET;
}

constexpr EfiGuid EFI_LOADED_IMAGE_PROTOCOL_GUID = {{
    0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xD2, 0x11,
    0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
}};
constexpr EfiGuid EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID = {{
    0x22, 0x5B, 0x4E, 0x96, 0x59, 0x64, 0xD2, 0x11,
    0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
}};
constexpr EfiGuid EFI_SIMPLE_TEXT_INPUT_PROTOCOL_GUID = {{
    0xC1, 0x77, 0x74, 0x38, 0xC7, 0x69, 0xD2, 0x11,
    0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
}};
constexpr EfiGuid EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_GUID = {{
    0x34, 0x75, 0x9E, 0xDD, 0x62, 0x77, 0x98, 0x46,
    0x8C, 0x14, 0xF5, 0x85, 0x17, 0xA6, 0x25, 0xAA
}};
constexpr EfiGuid EFI_FILE_INFO_GUID = {{
    0x92, 0x6E, 0x57, 0x09, 0x3F, 0x6D, 0xD2, 0x11,
    0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
}};
constexpr EfiGuid EFI_FILE_SYSTEM_INFO_GUID = {{
    0x93, 0x6E, 0x57, 0x09, 0x3F, 0x6D, 0xD2, 0x11,
    0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
}};

uint64_t normalizeKernelEntryIP(uint64_t target) {
    constexpr uint64_t kIa64KernelVirtualBase = 0xA000000100000000ULL;
    constexpr uint64_t kIa64KernelPhysicalBase = 0x04000000ULL;
    constexpr uint64_t kIa64KernelVirtualSpan = 0x01000000ULL;
    const uint64_t bundleTarget = target & ~0xFULL;
    if (bundleTarget >= kIa64KernelVirtualBase &&
        bundleTarget - kIa64KernelVirtualBase < kIa64KernelVirtualSpan) {
        return kIa64KernelPhysicalBase + (bundleTarget - kIa64KernelVirtualBase);
    }
    return bundleTarget;
}

uint64_t canonicalizeKernelInstructionPointer(uint64_t ip) {
    constexpr uint64_t kIa64KernelVirtualBase = 0xA000000100000000ULL;
    constexpr uint64_t kIa64KernelPhysicalBase = 0x04000000ULL;
    constexpr uint64_t kIa64KernelVirtualSpan = 0x01000000ULL;
    if (ip >= kIa64KernelPhysicalBase &&
        ip - kIa64KernelPhysicalBase < kIa64KernelVirtualSpan) {
        return kIa64KernelVirtualBase + (ip - kIa64KernelPhysicalBase);
    }
    return ip;
}

uint64_t normalizeBranchEntryIP(uint64_t target) {
    const uint64_t normalized = normalizeKernelEntryIP(target);
    constexpr uint64_t kIa64RegionOffsetMask = (1ULL << 61) - 1ULL;
    constexpr uint64_t kIa64KernelRegionBase = 7ULL << 61;
    const uint64_t bundleTarget = normalized & ~0xFULL;
    if ((bundleTarget & ~kIa64RegionOffsetMask) == kIa64KernelRegionBase) {
        const uint64_t physicalTarget = bundleTarget & kIa64RegionOffsetMask;
        if (physicalTarget >= EFI_HANDOFF_REGION_BASE &&
            physicalTarget < EFI_HANDOFF_REGION_END) {
            return physicalTarget;
        }
    }
    return normalized;
}

uint64_t normalizeRfiEntryIP(uint64_t target) {
    return normalizeKernelEntryIP(target);
}

bool tryResolveIa64FunctionDescriptor(IMemory& memory,
                                      uint64_t target,
                                      uint64_t& codePointer,
                                      uint64_t& descriptorGp) {
    if (target == 0 || (target & 0xFULL) != 0) {
        return false;
    }

    if (memory.GetTotalSize() != 0 && target >= memory.GetTotalSize()) {
        return false;
    }

    try {
        memory.Read(target, reinterpret_cast<uint8_t*>(&codePointer), sizeof(codePointer));
        memory.Read(target + 8, reinterpret_cast<uint8_t*>(&descriptorGp), sizeof(descriptorGp));
    } catch (const std::exception&) {
        return false;
    }

    if (codePointer == 0 || codePointer == target || (codePointer & 0xFULL) != 0) {
        return false;
    }

    if (memory.GetTotalSize() != 0 && codePointer >= memory.GetTotalSize()) {
        return false;
    }

    return true;
}

bool isZeroFilledEfiHandoffBundle(IMemory& memory, uint64_t target) {
    const uint64_t entryIP = normalizeBranchEntryIP(target);
    if (entryIP < EFI_HANDOFF_REGION_BASE || entryIP >= EFI_HANDOFF_REGION_END) {
        return false;
    }

    uint8_t bundle[16] = {};
    try {
        memory.Read(entryIP, bundle, sizeof(bundle));
    } catch (const std::exception&) {
        return false;
    }

    for (uint8_t byte : bundle) {
        if (byte != 0) {
            return false;
        }
    }

    return true;
}

template <size_t N>
const char* lookupEfiSlotName(uint64_t offset, const EfiSlotName (&slots)[N]) {
    for (const EfiSlotName& slot : slots) {
        if (slot.offset == offset) {
            return slot.name;
        }
    }
    return nullptr;
}

void applyEfiHandoffLayoutBase(uint64_t base) {
    EFI_HANDOFF_REGION_BASE = base;
    EFI_HANDOFF_REGION_END = base + kEfiHandoffRegionSpan;
    EFI_CONFIGURATION_TABLE_ADDR = base + kEfiConfigurationTableOffset;
    EFI_SAL_SYSTEM_TABLE_ADDR = base + kEfiSalSystemTableOffset;
    EFI_SAL_PROCEDURE_CODE_ADDR = base + kEfiSalProcedureCodeOffset;
    EFI_PAL_PROCEDURE_CODE_ADDR = base + kEfiPalProcedureCodeOffset;
    EFI_SAL_GLOBAL_POINTER_ADDR = base + kEfiSalGlobalPointerOffset;
    EFI_RSDP_ADDR = base + kEfiRsdpOffset;
    EFI_RSDT_ADDR = base + kEfiRsdtOffset;
    EFI_XSDT_ADDR = base + kEfiXsdtOffset;
    EFI_MADT_ADDR = base + kEfiMadtOffset;
    EFI_FADT_ADDR = base + kEfiFadtOffset;
    EFI_FACS_ADDR = base + kEfiFacsOffset;
    EFI_DSDT_ADDR = base + kEfiDsdtOffset;
    EFI_RUNTIME_SERVICES_ADDR = base + kEfiRuntimeServicesOffset;
    EFI_BOOT_SERVICES_ADDR = base + kEfiBootServicesOffset;
    EFI_BOOT_IMAGE_METADATA_ADDR = base + kEfiBootImageMetadataOffset;
    EFI_OPEN_VOLUME_STUB_CODE_ADDR = base + kEfiOpenVolumeStubCodeOffset;
    EFI_OPEN_VOLUME_STUB_DESC_ADDR = base + kEfiOpenVolumeStubDescOffset;
    EFI_LOADED_IMAGE_PROTOCOL_ADDR = base + kEfiLoadedImageProtocolOffset;
    EFI_GET_VARIABLE_STUB_DESC_ADDR = base + kEfiGetVariableStubDescOffset;
    EFI_ALLOCATE_POOL_STUB_DESC_ADDR = base + kEfiAllocatePoolStubDescOffset;
    EFI_HANDLE_PROTOCOL_STUB_DESC_ADDR = base + kEfiHandleProtocolStubDescOffset;
    EFI_UNSUPPORTED_STUB_DESC_ADDR = base + kEfiUnsupportedStubDescOffset;
    EFI_SUCCESS_STUB_DESC_ADDR = base + kEfiSuccessStubDescOffset;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR = base + kEfiSimpleFileSystemProtocolOffset;
    EFI_ROOT_FILE_PROTOCOL_ADDR = base + kEfiRootFileProtocolOffset;
    EFI_TEXT_OUTPUT_PROTOCOL_ADDR = base + kEfiTextOutputProtocolOffset;
    EFI_TEXT_OUTPUT_MODE_ADDR = base + kEfiTextOutputModeOffset;
    EFI_TEXT_OUTPUT_STRING_STUB_CODE_ADDR = base + kEfiTextOutputStringStubCodeOffset;
    EFI_TEXT_OUTPUT_STRING_STUB_DESC_ADDR = base + kEfiTextOutputStringStubDescOffset;
    EFI_TEXT_OUTPUT_QUERY_MODE_STUB_CODE_ADDR = base + kEfiTextOutputQueryModeStubCodeOffset;
    EFI_TEXT_OUTPUT_QUERY_MODE_STUB_DESC_ADDR = base + kEfiTextOutputQueryModeStubDescOffset;
    EFI_FILE_OPEN_STUB_CODE_ADDR = base + kEfiFileOpenStubCodeOffset;
    EFI_FILE_OPEN_STUB_DESC_ADDR = base + kEfiFileOpenStubDescOffset;
    EFI_FILE_CLOSE_STUB_CODE_ADDR = base + kEfiFileCloseStubCodeOffset;
    EFI_FILE_CLOSE_STUB_DESC_ADDR = base + kEfiFileCloseStubDescOffset;
    EFI_FILE_READ_STUB_CODE_ADDR = base + kEfiFileReadStubCodeOffset;
    EFI_FILE_READ_STUB_DESC_ADDR = base + kEfiFileReadStubDescOffset;
    EFI_FILE_GET_POSITION_STUB_CODE_ADDR = base + kEfiFileGetPositionStubCodeOffset;
    EFI_FILE_GET_POSITION_STUB_DESC_ADDR = base + kEfiFileGetPositionStubDescOffset;
    EFI_FILE_SET_POSITION_STUB_CODE_ADDR = base + kEfiFileSetPositionStubCodeOffset;
    EFI_FILE_SET_POSITION_STUB_DESC_ADDR = base + kEfiFileSetPositionStubDescOffset;
    EFI_FILE_GET_INFO_STUB_CODE_ADDR = base + kEfiFileGetInfoStubCodeOffset;
    EFI_FILE_GET_INFO_STUB_DESC_ADDR = base + kEfiFileGetInfoStubDescOffset;
    EFI_LOCATE_HANDLE_STUB_CODE_ADDR = base + kEfiLocateHandleStubCodeOffset;
    EFI_LOCATE_HANDLE_STUB_DESC_ADDR = base + kEfiLocateHandleStubDescOffset;
    EFI_LOCATE_PROTOCOL_STUB_CODE_ADDR = base + kEfiLocateProtocolStubCodeOffset;
    EFI_LOCATE_PROTOCOL_STUB_DESC_ADDR = base + kEfiLocateProtocolStubDescOffset;
    EFI_GET_MEMORY_MAP_STUB_CODE_ADDR = base + kEfiGetMemoryMapStubCodeOffset;
    EFI_GET_MEMORY_MAP_STUB_DESC_ADDR = base + kEfiGetMemoryMapStubDescOffset;
    EFI_EXIT_BOOT_SERVICES_STUB_CODE_ADDR = base + kEfiExitBootServicesStubCodeOffset;
    EFI_EXIT_BOOT_SERVICES_STUB_DESC_ADDR = base + kEfiExitBootServicesStubDescOffset;
    EFI_LOAD_IMAGE_STUB_CODE_ADDR = base + kEfiLoadImageStubCodeOffset;
    EFI_LOAD_IMAGE_STUB_DESC_ADDR = base + kEfiLoadImageStubDescOffset;
    EFI_START_IMAGE_STUB_CODE_ADDR = base + kEfiStartImageStubCodeOffset;
    EFI_START_IMAGE_STUB_DESC_ADDR = base + kEfiStartImageStubDescOffset;
    EFI_SET_MEM_STUB_CODE_ADDR = base + kEfiSetMemStubCodeOffset;
    EFI_SET_MEM_STUB_DESC_ADDR = base + kEfiSetMemStubDescOffset;
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL_ADDR = base + kEfiSimpleTextInputProtocolOffset;
    EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_ADDR = base + kEfiSimpleTextInputExProtocolOffset;
    EFI_CONSOLE_INPUT_EVENT_ADDR = base + kEfiConsoleInputEventOffset;
    EFI_INPUT_RESET_STUB_CODE_ADDR = base + kEfiInputResetStubCodeOffset;
    EFI_INPUT_RESET_STUB_DESC_ADDR = base + kEfiInputResetStubDescOffset;
    EFI_INPUT_READ_KEY_STROKE_STUB_CODE_ADDR = base + kEfiInputReadKeyStrokeStubCodeOffset;
    EFI_INPUT_READ_KEY_STROKE_STUB_DESC_ADDR = base + kEfiInputReadKeyStrokeStubDescOffset;
    EFI_INPUT_READ_KEY_STROKE_EX_STUB_CODE_ADDR = base + kEfiInputReadKeyStrokeExStubCodeOffset;
    EFI_INPUT_READ_KEY_STROKE_EX_STUB_DESC_ADDR = base + kEfiInputReadKeyStrokeExStubDescOffset;
    EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_CODE_ADDR = base + kEfiInputRegisterKeyNotifyStubCodeOffset;
    EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_DESC_ADDR = base + kEfiInputRegisterKeyNotifyStubDescOffset;
    EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_CODE_ADDR = base + kEfiInputUnregisterKeyNotifyStubCodeOffset;
    EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_DESC_ADDR = base + kEfiInputUnregisterKeyNotifyStubDescOffset;
    EFI_WAIT_FOR_EVENT_STUB_CODE_ADDR = base + kEfiWaitForEventStubCodeOffset;
    EFI_WAIT_FOR_EVENT_STUB_DESC_ADDR = base + kEfiWaitForEventStubDescOffset;
    EFI_CHECK_EVENT_STUB_CODE_ADDR = base + kEfiCheckEventStubCodeOffset;
    EFI_CHECK_EVENT_STUB_DESC_ADDR = base + kEfiCheckEventStubDescOffset;
    EFI_LOADED_IMAGE_FILE_PATH_ADDR = base + kEfiLoadedImageFilePathOffset;
    EFI_LOADED_IMAGE_LOAD_OPTIONS_ADDR = base + kEfiLoadedImageLoadOptionsOffset;
    EFI_GET_VARIABLE_STUB_CODE_ADDR = base + kEfiGetVariableStubCodeOffset;
    EFI_ALLOCATE_POOL_STUB_CODE_ADDR = base + kEfiAllocatePoolStubCodeOffset;
    EFI_HANDLE_PROTOCOL_STUB_CODE_ADDR = base + kEfiHandleProtocolStubCodeOffset;
    EFI_UNSUPPORTED_STUB_CODE_ADDR = base + kEfiUnsupportedStubCodeOffset;
    EFI_SUCCESS_STUB_CODE_ADDR = base + kEfiSuccessStubCodeOffset;
    EFI_LOADED_IMAGE_LOAD_OPTIONS_TRACE_ADDR = EFI_LOADED_IMAGE_LOAD_OPTIONS_ADDR;
    EFI_POST_SIMPLEFS_OUT_WATCH_ADDR = base + 0x193010ULL;
}

void resetEfiHandoffLayoutGlobals() {
    applyEfiHandoffLayoutBase(EFI_DEFAULT_HANDOFF_REGION_BASE);
}

enum class EfiBootServiceKind {
    Unknown,
    RaiseTPL,
    RestoreTPL,
    AllocatePages,
    FreePages,
    GetMemoryMap,
    AllocatePool,
    FreePool,
    InstallProtocolInterface,
    CopyMem,
};

bool isEfiBootServicesFieldAddress(uint64_t address) {
    return address >= EFI_BOOT_SERVICES_ADDR + 0x18ULL &&
           address < EFI_BOOT_SERVICES_ADDR + 0x180ULL &&
           ((address - EFI_BOOT_SERVICES_ADDR) & 7ULL) == 0;
}

bool isBootServiceOrBootProtocolStubCode(uint64_t address) {
    return address == EFI_ALLOCATE_POOL_STUB_CODE_ADDR ||
           address == EFI_HANDLE_PROTOCOL_STUB_CODE_ADDR ||
           address == EFI_OPEN_VOLUME_STUB_CODE_ADDR ||
           address == EFI_FILE_OPEN_STUB_CODE_ADDR ||
           address == EFI_FILE_CLOSE_STUB_CODE_ADDR ||
           address == EFI_FILE_READ_STUB_CODE_ADDR ||
           address == EFI_FILE_GET_POSITION_STUB_CODE_ADDR ||
           address == EFI_FILE_SET_POSITION_STUB_CODE_ADDR ||
           address == EFI_FILE_GET_INFO_STUB_CODE_ADDR ||
           address == EFI_LOCATE_HANDLE_STUB_CODE_ADDR ||
           address == EFI_LOCATE_PROTOCOL_STUB_CODE_ADDR ||
           address == EFI_GET_MEMORY_MAP_STUB_CODE_ADDR ||
           address == EFI_EXIT_BOOT_SERVICES_STUB_CODE_ADDR ||
           address == EFI_LOAD_IMAGE_STUB_CODE_ADDR ||
           address == EFI_START_IMAGE_STUB_CODE_ADDR ||
           address == EFI_SET_MEM_STUB_CODE_ADDR ||
           address == EFI_INPUT_RESET_STUB_CODE_ADDR ||
           address == EFI_INPUT_READ_KEY_STROKE_STUB_CODE_ADDR ||
           address == EFI_INPUT_READ_KEY_STROKE_EX_STUB_CODE_ADDR ||
           address == EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_CODE_ADDR ||
           address == EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_CODE_ADDR ||
           address == EFI_WAIT_FOR_EVENT_STUB_CODE_ADDR ||
           address == EFI_CHECK_EVENT_STUB_CODE_ADDR ||
           address == EFI_TEXT_OUTPUT_STRING_STUB_CODE_ADDR ||
           address == EFI_TEXT_OUTPUT_QUERY_MODE_STUB_CODE_ADDR;
}

EfiBootServiceKind efiBootServiceKindForField(uint64_t address) {
    if (!isEfiBootServicesFieldAddress(address)) {
        return EfiBootServiceKind::Unknown;
    }
    switch (address - EFI_BOOT_SERVICES_ADDR) {
        case 0x18: return EfiBootServiceKind::RaiseTPL;
        case 0x20: return EfiBootServiceKind::RestoreTPL;
        case 0x28: return EfiBootServiceKind::AllocatePages;
        case 0x30: return EfiBootServiceKind::FreePages;
        case 0x38: return EfiBootServiceKind::GetMemoryMap;
        case 0x40: return EfiBootServiceKind::AllocatePool;
        case 0x48: return EfiBootServiceKind::FreePool;
        case 0x80: return EfiBootServiceKind::InstallProtocolInterface;
        case 0x160: return EfiBootServiceKind::CopyMem;
        default: return EfiBootServiceKind::Unknown;
    }
}

const char* efiBootServiceKindName(EfiBootServiceKind kind) {
    switch (kind) {
        case EfiBootServiceKind::RaiseTPL: return "RaiseTPL";
        case EfiBootServiceKind::RestoreTPL: return "RestoreTPL";
        case EfiBootServiceKind::AllocatePages: return "AllocatePages";
        case EfiBootServiceKind::FreePages: return "FreePages";
        case EfiBootServiceKind::GetMemoryMap: return "GetMemoryMap";
        case EfiBootServiceKind::AllocatePool: return "AllocatePool";
        case EfiBootServiceKind::FreePool: return "FreePool";
        case EfiBootServiceKind::InstallProtocolInterface:
            return "InstallProtocolInterface";
        case EfiBootServiceKind::CopyMem: return "CopyMem";
        default: return nullptr;
    }
}

std::string describeEfiTableSlot(uint64_t address) {
    static constexpr EfiSlotName runtimeServices[] = {
        {0x18, "GetTime"}, {0x20, "SetTime"}, {0x28, "GetWakeupTime"},
        {0x30, "SetWakeupTime"}, {0x38, "SetVirtualAddressMap"},
        {0x40, "ConvertPointer"}, {0x48, "GetVariable"},
        {0x50, "GetNextVariableName"}, {0x58, "SetVariable"},
        {0x60, "GetNextHighMonotonicCount"}, {0x68, "ResetSystem"},
        {0x70, "UpdateCapsule"}, {0x78, "QueryCapsuleCapabilities"},
        {0x80, "QueryVariableInfo"}
    };
    static constexpr EfiSlotName bootServices[] = {
        {0x18, "RaiseTPL"}, {0x20, "RestoreTPL"}, {0x28, "AllocatePages"},
        {0x30, "FreePages"}, {0x38, "GetMemoryMap"}, {0x40, "AllocatePool"},
        {0x48, "FreePool"}, {0x50, "CreateEvent"}, {0x58, "SetTimer"},
        {0x60, "WaitForEvent"}, {0x68, "SignalEvent"}, {0x70, "CloseEvent"},
        {0x78, "CheckEvent"}, {0x80, "InstallProtocolInterface"},
        {0x88, "ReinstallProtocolInterface"}, {0x90, "UninstallProtocolInterface"},
        {0x98, "HandleProtocol"}, {0xA0, "Reserved"}, {0xA8, "RegisterProtocolNotify"},
        {0xB0, "LocateHandle"}, {0xB8, "LocateDevicePath"},
        {0xC0, "InstallConfigurationTable"}, {0xC8, "LoadImage"},
        {0xD0, "StartImage"}, {0xD8, "Exit"}, {0xE0, "UnloadImage"},
        {0xE8, "ExitBootServices"}, {0xF0, "GetNextMonotonicCount"},
        {0xF8, "Stall"}, {0x100, "SetWatchdogTimer"},
        {0x108, "ConnectController"}, {0x110, "DisconnectController"},
        {0x118, "OpenProtocol"}, {0x120, "CloseProtocol"},
        {0x128, "OpenProtocolInformation"}, {0x130, "ProtocolsPerHandle"},
        {0x138, "LocateHandleBuffer"}, {0x140, "LocateProtocol"},
        {0x148, "InstallMultipleProtocolInterfaces"},
        {0x150, "UninstallMultipleProtocolInterfaces"}, {0x158, "CalculateCrc32"},
        {0x160, "CopyMem"}, {0x168, "SetMem"}, {0x170, "CreateEventEx"}
    };
    static constexpr EfiSlotName simpleTextOut[] = {
        {0x00, "Reset"}, {0x08, "OutputString"}, {0x10, "TestString"},
        {0x18, "QueryMode"}, {0x20, "SetMode"}, {0x28, "SetAttribute"},
        {0x30, "ClearScreen"}, {0x38, "SetCursorPosition"},
        {0x40, "EnableCursor"}, {0x48, "Mode"}
    };
    static constexpr EfiSlotName simpleFs[] = {
        {0x00, "Revision"}, {0x08, "OpenVolume"}
    };
    static constexpr EfiSlotName fileProtocol[] = {
        {0x00, "Revision"}, {0x08, "Open"}, {0x10, "Close"},
        {0x18, "Delete"}, {0x20, "Read"}, {0x28, "Write"},
        {0x30, "GetPosition"}, {0x38, "SetPosition"}, {0x40, "GetInfo"},
        {0x48, "SetInfo"}, {0x50, "Flush"}
    };
    static constexpr EfiSlotName loadedImage[] = {
        {0x00, "Revision"}, {0x08, "ParentHandle"}, {0x10, "SystemTable"},
        {0x18, "DeviceHandle"}, {0x20, "FilePath"}, {0x30, "LoadOptionsSize"},
        {0x38, "LoadOptions"}, {0x40, "ImageBase"}, {0x48, "ImageSize"},
        {0x50, "ImageCodeType/ImageDataType"}, {0x58, "Unload"}
    };

    auto describeRange = [](uint64_t value,
                            uint64_t base,
                            uint64_t size,
                            const char* tableName,
                            const auto& slots) -> std::string {
        if (value < base || value >= base + size) {
            return {};
        }
        const uint64_t offset = value - base;
        std::ostringstream oss;
        oss << tableName << "+0x" << std::hex << offset;
        const char* name = lookupEfiSlotName(offset, slots);
        if (name != nullptr) {
            oss << " (" << name << ")";
        }
        return oss.str();
    };

    std::string description = describeRange(address, EFI_RUNTIME_SERVICES_ADDR, 0x88, "RuntimeServices", runtimeServices);
    if (!description.empty()) {
        return description;
    }
    description = describeRange(address, EFI_BOOT_SERVICES_ADDR, 0x180, "BootServices", bootServices);
    if (!description.empty()) {
        return description;
    }
    description = describeRange(address, EFI_LOADED_IMAGE_PROTOCOL_ADDR, 0x60, "LoadedImage", loadedImage);
    if (!description.empty()) {
        return description;
    }
    description = describeRange(address, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 0x10, "SimpleFileSystem", simpleFs);
    if (!description.empty()) {
        return description;
    }
    description = describeRange(address, EFI_ROOT_FILE_PROTOCOL_ADDR, 0x58, "FileProtocol", fileProtocol);
    if (!description.empty()) {
        return description;
    }
    description = describeRange(address, EFI_TEXT_OUTPUT_PROTOCOL_ADDR, 0x50, "SimpleTextOut", simpleTextOut);
    if (!description.empty()) {
        return description;
    }
    if (address >= EFI_TEXT_OUTPUT_MODE_ADDR && address < EFI_TEXT_OUTPUT_MODE_ADDR + 0x18) {
        std::ostringstream oss;
        oss << "SimpleTextOut.Mode+0x" << std::hex << (address - EFI_TEXT_OUTPUT_MODE_ADDR);
        return oss.str();
    }
    return {};
}

std::string describeEfiDescriptor(uint64_t address) {
    if (address == EFI_GET_VARIABLE_STUB_DESC_ADDR) {
        return "GetVariable descriptor";
    }
    if (address == EFI_ALLOCATE_POOL_STUB_DESC_ADDR) {
        return "AllocatePool descriptor";
    }
    if (address == EFI_HANDLE_PROTOCOL_STUB_DESC_ADDR) {
        return "HandleProtocol descriptor";
    }
    if (address == EFI_OPEN_VOLUME_STUB_DESC_ADDR) {
        return "OpenVolume descriptor";
    }
    if (address == EFI_UNSUPPORTED_STUB_DESC_ADDR) {
        return "Unsupported descriptor";
    }
    if (address == EFI_SUCCESS_STUB_DESC_ADDR) {
        return "Success descriptor";
    }
    if (address == EFI_TEXT_OUTPUT_STRING_STUB_DESC_ADDR) {
        return "SimpleTextOut.OutputString descriptor";
    }
    if (address == EFI_TEXT_OUTPUT_QUERY_MODE_STUB_DESC_ADDR) {
        return "SimpleTextOut.QueryMode descriptor";
    }
    if (address == EFI_FILE_OPEN_STUB_DESC_ADDR) return "FileProtocol.Open descriptor";
    if (address == EFI_FILE_CLOSE_STUB_DESC_ADDR) return "FileProtocol.Close descriptor";
    if (address == EFI_FILE_READ_STUB_DESC_ADDR) return "FileProtocol.Read descriptor";
    if (address == EFI_FILE_GET_POSITION_STUB_DESC_ADDR) return "FileProtocol.GetPosition descriptor";
    if (address == EFI_FILE_SET_POSITION_STUB_DESC_ADDR) return "FileProtocol.SetPosition descriptor";
    if (address == EFI_FILE_GET_INFO_STUB_DESC_ADDR) return "FileProtocol.GetInfo descriptor";
    if (address == EFI_LOCATE_HANDLE_STUB_DESC_ADDR) return "BootServices.LocateHandle descriptor";
    if (address == EFI_LOCATE_PROTOCOL_STUB_DESC_ADDR) return "BootServices.LocateProtocol descriptor";
    if (address == EFI_GET_MEMORY_MAP_STUB_DESC_ADDR) return "BootServices.GetMemoryMap descriptor";
    if (address == EFI_EXIT_BOOT_SERVICES_STUB_DESC_ADDR) return "BootServices.ExitBootServices descriptor";
    if (address == EFI_LOAD_IMAGE_STUB_DESC_ADDR) return "BootServices.LoadImage descriptor";
    if (address == EFI_START_IMAGE_STUB_DESC_ADDR) return "BootServices.StartImage descriptor";
    if (address == EFI_SET_MEM_STUB_DESC_ADDR) return "BootServices.SetMem descriptor";
    if (address == EFI_INPUT_RESET_STUB_DESC_ADDR) return "SimpleTextInput.Reset descriptor";
    if (address == EFI_INPUT_READ_KEY_STROKE_STUB_DESC_ADDR) return "SimpleTextInput.ReadKeyStroke descriptor";
    if (address == EFI_INPUT_READ_KEY_STROKE_EX_STUB_DESC_ADDR) return "SimpleTextInputEx.ReadKeyStrokeEx descriptor";
    if (address == EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_DESC_ADDR) return "SimpleTextInputEx.RegisterKeyNotify descriptor";
    if (address == EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_DESC_ADDR) return "SimpleTextInputEx.UnregisterKeyNotify descriptor";
    if (address == EFI_WAIT_FOR_EVENT_STUB_DESC_ADDR) return "BootServices.WaitForEvent descriptor";
    if (address == EFI_CHECK_EVENT_STUB_DESC_ADDR) return "BootServices.CheckEvent descriptor";
    return {};
}

uint64_t efiDescriptorForCodePointer(uint64_t codePointer) {
    if (codePointer == EFI_OPEN_VOLUME_STUB_CODE_ADDR) return EFI_OPEN_VOLUME_STUB_DESC_ADDR;
    if (codePointer == EFI_GET_VARIABLE_STUB_CODE_ADDR) return EFI_GET_VARIABLE_STUB_DESC_ADDR;
    if (codePointer == EFI_ALLOCATE_POOL_STUB_CODE_ADDR) return EFI_ALLOCATE_POOL_STUB_DESC_ADDR;
    if (codePointer == EFI_HANDLE_PROTOCOL_STUB_CODE_ADDR) return EFI_HANDLE_PROTOCOL_STUB_DESC_ADDR;
    if (codePointer == EFI_UNSUPPORTED_STUB_CODE_ADDR) return EFI_UNSUPPORTED_STUB_DESC_ADDR;
    if (codePointer == EFI_SUCCESS_STUB_CODE_ADDR) return EFI_SUCCESS_STUB_DESC_ADDR;
    if (codePointer == EFI_TEXT_OUTPUT_STRING_STUB_CODE_ADDR) return EFI_TEXT_OUTPUT_STRING_STUB_DESC_ADDR;
    if (codePointer == EFI_TEXT_OUTPUT_QUERY_MODE_STUB_CODE_ADDR) return EFI_TEXT_OUTPUT_QUERY_MODE_STUB_DESC_ADDR;
    if (codePointer == EFI_FILE_OPEN_STUB_CODE_ADDR) return EFI_FILE_OPEN_STUB_DESC_ADDR;
    if (codePointer == EFI_FILE_CLOSE_STUB_CODE_ADDR) return EFI_FILE_CLOSE_STUB_DESC_ADDR;
    if (codePointer == EFI_FILE_READ_STUB_CODE_ADDR) return EFI_FILE_READ_STUB_DESC_ADDR;
    if (codePointer == EFI_FILE_GET_POSITION_STUB_CODE_ADDR) return EFI_FILE_GET_POSITION_STUB_DESC_ADDR;
    if (codePointer == EFI_FILE_SET_POSITION_STUB_CODE_ADDR) return EFI_FILE_SET_POSITION_STUB_DESC_ADDR;
    if (codePointer == EFI_FILE_GET_INFO_STUB_CODE_ADDR) return EFI_FILE_GET_INFO_STUB_DESC_ADDR;
    if (codePointer == EFI_LOCATE_HANDLE_STUB_CODE_ADDR) return EFI_LOCATE_HANDLE_STUB_DESC_ADDR;
    if (codePointer == EFI_LOCATE_PROTOCOL_STUB_CODE_ADDR) return EFI_LOCATE_PROTOCOL_STUB_DESC_ADDR;
    if (codePointer == EFI_GET_MEMORY_MAP_STUB_CODE_ADDR) return EFI_GET_MEMORY_MAP_STUB_DESC_ADDR;
    if (codePointer == EFI_EXIT_BOOT_SERVICES_STUB_CODE_ADDR) return EFI_EXIT_BOOT_SERVICES_STUB_DESC_ADDR;
    if (codePointer == EFI_LOAD_IMAGE_STUB_CODE_ADDR) return EFI_LOAD_IMAGE_STUB_DESC_ADDR;
    if (codePointer == EFI_START_IMAGE_STUB_CODE_ADDR) return EFI_START_IMAGE_STUB_DESC_ADDR;
    if (codePointer == EFI_SET_MEM_STUB_CODE_ADDR) return EFI_SET_MEM_STUB_DESC_ADDR;
    if (codePointer == EFI_INPUT_RESET_STUB_CODE_ADDR) return EFI_INPUT_RESET_STUB_DESC_ADDR;
    if (codePointer == EFI_INPUT_READ_KEY_STROKE_STUB_CODE_ADDR) return EFI_INPUT_READ_KEY_STROKE_STUB_DESC_ADDR;
    if (codePointer == EFI_INPUT_READ_KEY_STROKE_EX_STUB_CODE_ADDR) return EFI_INPUT_READ_KEY_STROKE_EX_STUB_DESC_ADDR;
    if (codePointer == EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_CODE_ADDR) return EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_DESC_ADDR;
    if (codePointer == EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_CODE_ADDR) return EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_DESC_ADDR;
    if (codePointer == EFI_WAIT_FOR_EVENT_STUB_CODE_ADDR) return EFI_WAIT_FOR_EVENT_STUB_DESC_ADDR;
    if (codePointer == EFI_CHECK_EVENT_STUB_CODE_ADDR) return EFI_CHECK_EVENT_STUB_DESC_ADDR;
    return 0;
}

const char* efiStatusName(uint64_t status) {
    switch (status) {
        case EFI_STATUS_SUCCESS: return "EFI_SUCCESS";
        case EFI_STATUS_INVALID_PARAMETER: return "EFI_INVALID_PARAMETER";
        case EFI_STATUS_UNSUPPORTED: return "EFI_UNSUPPORTED";
        case EFI_STATUS_DEVICE_ERROR: return "EFI_DEVICE_ERROR";
        case EFI_STATUS_BUFFER_TOO_SMALL: return "EFI_BUFFER_TOO_SMALL";
        case EFI_STATUS_WRITE_PROTECTED: return "EFI_WRITE_PROTECTED";
        case EFI_STATUS_NO_MEDIA: return "EFI_NO_MEDIA";
        case EFI_STATUS_NOT_READY: return "EFI_NOT_READY";
        case EFI_STATUS_OUT_OF_RESOURCES: return "EFI_OUT_OF_RESOURCES";
        case EFI_STATUS_NOT_FOUND: return "EFI_NOT_FOUND";
        default: return "EFI_STATUS_UNKNOWN";
    }
}

std::string normalizeEfiPath(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    while (path.size() > 1 && path.front() == '/') {
        path.erase(path.begin());
    }
    return path;
}

std::string joinEfiPath(const std::string& parent, const std::string& child) {
    std::string normalizedChild = normalizeEfiPath(child);
    if (normalizedChild.empty() || normalizedChild == ".") {
        return normalizeEfiPath(parent);
    }
    if (normalizedChild == "/") {
        return {};
    }
    std::string normalizedParent = normalizeEfiPath(parent);
    if (normalizedParent.empty()) {
        return normalizedChild;
    }
    if (normalizedParent.back() != '/') {
        normalizedParent.push_back('/');
    }
    return normalizedParent + normalizedChild;
}

std::vector<uint8_t> makeEfiFileInfoBuffer(const std::string& name,
                                           uint64_t fileSize,
                                           bool isDirectory) {
    std::vector<uint16_t> utf16Name;
    for (char c : name) {
        utf16Name.push_back(static_cast<uint16_t>(static_cast<unsigned char>(c)));
    }
    utf16Name.push_back(0);

    const uint64_t fixedSize = 80;
    const uint64_t totalSize = fixedSize + static_cast<uint64_t>(utf16Name.size() * sizeof(uint16_t));
    std::vector<uint8_t> buffer(static_cast<size_t>(totalSize), 0);
    auto write64 = [&](size_t offset, uint64_t value) {
        std::memcpy(buffer.data() + offset, &value, sizeof(value));
    };
    write64(0, totalSize);
    write64(8, fileSize);
    write64(16, fileSize);
    write64(72, isDirectory ? 0x10ULL : 0x1ULL);
    std::memcpy(buffer.data() + fixedSize,
                utf16Name.data(),
                utf16Name.size() * sizeof(uint16_t));
    return buffer;
}

std::vector<uint8_t> makeEfiFileSystemInfoBuffer(uint64_t volumeSize) {
    static const uint16_t volumeLabel[] = { 'g','u','i','d','e','X','O','S','-','b','o','o','t',0 };
    const uint64_t fixedSize = 56;
    const uint64_t totalSize = fixedSize + sizeof(volumeLabel);
    std::vector<uint8_t> buffer(static_cast<size_t>(totalSize), 0);
    auto write64 = [&](size_t offset, uint64_t value) {
        std::memcpy(buffer.data() + offset, &value, sizeof(value));
    };
    write64(0, totalSize);
    buffer[8] = 1; // ReadOnly
    write64(16, volumeSize);
    write64(24, 0);
    write64(32, 512);
    std::memcpy(buffer.data() + fixedSize, volumeLabel, sizeof(volumeLabel));
    return buffer;
}

bool isLoadInstruction(InstructionType type) {
    switch (type) {
        case InstructionType::LD1:
        case InstructionType::LD2:
        case InstructionType::LD4:
        case InstructionType::LD8:
        case InstructionType::LD1_S:
        case InstructionType::LD2_S:
        case InstructionType::LD4_S:
        case InstructionType::LD8_S:
            return true;
        default:
            return false;
    }
}

bool isStoreInstruction(InstructionType type) {
    switch (type) {
        case InstructionType::ST1:
        case InstructionType::ST2:
        case InstructionType::ST4:
        case InstructionType::ST8:
            return true;
        default:
            return false;
    }
}

size_t storeSizeForInstruction(InstructionType type) {
    switch (type) {
        case InstructionType::ST1:
            return 1;
        case InstructionType::ST2:
            return 2;
        case InstructionType::ST4:
            return 4;
        case InstructionType::ST8:
            return 8;
        default:
            return 0;
    }
}

size_t loadSizeForInstruction(InstructionType type) {
    switch (type) {
        case InstructionType::LD1:
        case InstructionType::LD1_S:
            return 1;
        case InstructionType::LD2:
        case InstructionType::LD2_S:
            return 2;
        case InstructionType::LD4:
        case InstructionType::LD4_S:
            return 4;
        case InstructionType::LD8:
        case InstructionType::LD8_S:
            return 8;
        default:
            return 0;
    }
}

bool rangesOverlap(uint64_t leftStart, size_t leftSize, uint64_t rightStart, size_t rightSize) {
    if (leftSize == 0 || rightSize == 0) {
        return false;
    }
    const uint64_t leftEnd = leftStart > UINT64_MAX - static_cast<uint64_t>(leftSize)
        ? UINT64_MAX
        : leftStart + static_cast<uint64_t>(leftSize);
    const uint64_t rightEnd = rightStart > UINT64_MAX - static_cast<uint64_t>(rightSize)
        ? UINT64_MAX
        : rightStart + static_cast<uint64_t>(rightSize);
    return leftStart < rightEnd && rightStart < leftEnd;
}

bool isAdvancedLoadCheckInstruction(InstructionType type) {
    return type == InstructionType::CHK_A_NC ||
           type == InstructionType::CHK_A_CLR;
}

const char* instructionAccessTypeName(InstructionType type) {
    switch (type) {
        case InstructionType::LD1: return "LD1";
        case InstructionType::LD2: return "LD2";
        case InstructionType::LD4: return "LD4";
        case InstructionType::LD8: return "LD8";
        case InstructionType::LD1_S: return "LD1_S";
        case InstructionType::LD2_S: return "LD2_S";
        case InstructionType::LD4_S: return "LD4_S";
        case InstructionType::LD8_S: return "LD8_S";
        case InstructionType::ST1: return "ST1";
        case InstructionType::ST2: return "ST2";
        case InstructionType::ST4: return "ST4";
        case InstructionType::ST8: return "ST8";
        default: return "OTHER";
    }
}

std::string readHexBytesPreview(IMemory& memory, uint64_t address, size_t count);
std::string describeEfiDevicePath(IMemory& memory, uint64_t address);

void logBootLocalAccess(const char* phase,
                        const CPUState& cpu,
                        size_t slot,
                        const InstructionEx& instr,
                        uint64_t address,
                        size_t size,
                        uint64_t registerNumber,
                        uint64_t registerValue,
                        IMemory& memory) {
    static constexpr uint64_t kBootLocalTraceBase = 0x5E000ULL;
    static constexpr uint64_t kBootLocalTraceEnd = 0x5E080ULL;
    if (size == 0 || !rangesOverlap(address, size, kBootLocalTraceBase,
                                    static_cast<size_t>(kBootLocalTraceEnd - kBootLocalTraceBase))) {
        return;
    }

    std::ostringstream trace;
    trace << "phase=" << phase
          << " ip=" << BootStageTrace::Hex(cpu.GetIP())
          << " slot=" << slot
          << " type=" << instructionAccessTypeName(instr.GetType())
          << " disasm=\"" << instr.GetDisassembly() << "\""
          << " address=" << BootStageTrace::Hex(address)
          << " size=" << BootStageTrace::Hex(static_cast<uint64_t>(size))
          << " reg=r" << std::dec << registerNumber
          << " value=" << BootStageTrace::Hex(registerValue);
    if (instr.HasImmediate()) {
        trace << " imm=" << static_cast<int64_t>(instr.GetImmediate());
    }
    trace << " bytes=" << readHexBytesPreview(memory, address, size);
    std::cout << "[EFI-LOCAL-TRACE] " << trace.str() << std::endl;
    BootStageTrace::Event("EFI_LOCAL_TRACE", trace.str());
}

std::string describeEfiHandoffAccessMeaning(uint64_t address, size_t size, IMemory& memory) {
    std::ostringstream oss;
    bool first = true;
    auto append = [&](const char* text) {
        if (!first) {
            oss << ";";
        }
        oss << text;
        first = false;
    };

    const auto overlaps = [&](uint64_t base, size_t span) {
        return rangesOverlap(address, size, base, span);
    };

    if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR, 0x70ULL)) {
        append("LoadedImage");
        if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x20ULL, sizeof(uint64_t))) {
            append("LoadedImage.FilePathField");
        }
        if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x30ULL, sizeof(uint32_t))) {
            append("LoadedImage.LoadOptionsSize");
        }
        if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x38ULL, sizeof(uint64_t))) {
            append("LoadedImage.LoadOptions");
        }
    }

    if (overlaps(EFI_LOADED_IMAGE_FILE_PATH_ADDR, 0x40ULL)) {
        append("LoadedImage.FilePathNode");
        if (address <= EFI_LOADED_IMAGE_FILE_PATH_ADDR + 4ULL &&
            address + static_cast<uint64_t>(size) > EFI_LOADED_IMAGE_FILE_PATH_ADDR + 4ULL) {
            append("FilePathUtf16");
        }
        if (overlaps(EFI_LOADED_IMAGE_FILE_PATH_ADDR + 0x36ULL, 0x4ULL)) {
            append("FilePathEndNode");
        }
    }

    if (overlaps(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 0x10ULL)) {
        append("SimpleFileSystem");
        if (overlaps(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, sizeof(uint64_t))) {
            append("SimpleFileSystem.Revision");
        }
        if (overlaps(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR + 0x8ULL, sizeof(uint64_t))) {
            append("SimpleFileSystem.OpenVolumeField");
        }
    }

    if (overlaps(EFI_OPEN_VOLUME_STUB_DESC_ADDR, 0x20ULL)) {
        append("OpenVolumeDescriptor");
    }

    if (overlaps(0x5E000ULL, 0x80ULL)) {
        append("LoaderLocalBuffer");
        if (overlaps(0x5E018ULL, sizeof(uint16_t))) {
            append("LocalUtf16Probe");
        }
    }

    if (overlaps(EFI_CONFIGURATION_TABLE_ADDR, 48ULL)) {
        append("EFI.ConfigurationTable");
    }
    if (overlaps(EFI_SAL_SYSTEM_TABLE_ADDR, sal::kSalSystemTableSize)) {
        append("SAL.SystemTable");
    }
    if (overlaps(EFI_RSDP_ADDR, acpi::kRsdpSizeAcpi2)) {
        append("ACPI.RSDP");
    }
    if (overlaps(EFI_RSDT_ADDR, acpi::kRsdtSize)) {
        append("ACPI.RSDT");
    }
    if (overlaps(EFI_XSDT_ADDR, acpi::kXsdtSize)) {
        append("ACPI.XSDT");
    }
    if (overlaps(EFI_MADT_ADDR, acpi::kMadtSize)) {
        append("ACPI.MADT");
    }
    if (overlaps(EFI_FADT_ADDR, acpi::kFadtV3Size)) {
        append("ACPI.FADT");
    }
    if (overlaps(EFI_FACS_ADDR, acpi::kFacsSize)) {
        append("ACPI.FACS");
    }
    if (overlaps(EFI_DSDT_ADDR, acpi::kDsdtSize)) {
        append("ACPI.DSDT");
    }

    if (first) {
        return {};
    }

    oss << "decoded=";
    if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR, 0x70ULL)) {
        if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x20ULL, sizeof(uint64_t))) {
            oss << "LoadedImage.FilePath pointer field";
        } else if (overlaps(EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x38ULL, sizeof(uint64_t))) {
            oss << "LoadedImage.LoadOptions pointer field";
        } else {
            oss << "LoadedImage protocol block";
        }
    } else if (overlaps(EFI_LOADED_IMAGE_FILE_PATH_ADDR, 0x40ULL)) {
        if (address == EFI_LOADED_IMAGE_FILE_PATH_ADDR) {
            oss << describeEfiDevicePath(memory, EFI_LOADED_IMAGE_FILE_PATH_ADDR);
        } else {
            oss << "LoadedImage.FilePath payload";
        }
    } else if (overlaps(0x5E000ULL, 0x80ULL)) {
        oss << "loader-local CHAR16 buffer";
    } else if (overlaps(EFI_CONFIGURATION_TABLE_ADDR, 48ULL)) {
        oss << "EFI configuration table";
    } else if (overlaps(EFI_SAL_SYSTEM_TABLE_ADDR, sal::kSalSystemTableSize)) {
        oss << "SAL System Table";
    } else if (overlaps(EFI_RSDP_ADDR, acpi::kRsdpSizeAcpi2)) {
        oss << "ACPI RSDP";
    } else if (overlaps(EFI_RSDT_ADDR, acpi::kRsdtSize)) {
        oss << "ACPI RSDT";
    } else if (overlaps(EFI_XSDT_ADDR, acpi::kXsdtSize)) {
        oss << "ACPI XSDT";
    } else if (overlaps(EFI_MADT_ADDR, acpi::kMadtSize)) {
        oss << "ACPI MADT";
    } else if (overlaps(EFI_FADT_ADDR, acpi::kFadtV3Size)) {
        oss << "ACPI FADT";
    } else if (overlaps(EFI_FACS_ADDR, acpi::kFacsSize)) {
        oss << "ACPI FACS";
    } else if (overlaps(EFI_DSDT_ADDR, acpi::kDsdtSize)) {
        oss << "ACPI DSDT";
    }
    return oss.str();
}

void logEfiHandoffAccess(const char* phase,
                         const CPUState& cpu,
                         size_t slot,
                         const InstructionEx& instr,
                         uint64_t address,
                         size_t size,
                         uint64_t registerNumber,
                         uint64_t registerValue,
                         IMemory& memory) {
    if (size == 0 || shouldSuppressVerboseTrace()) {
        return;
    }

    const bool overlapsLoadedImage =
        rangesOverlap(address, size, EFI_LOADED_IMAGE_PROTOCOL_ADDR, 0x70ULL);
    const bool overlapsFilePath =
        rangesOverlap(address, size, EFI_LOADED_IMAGE_FILE_PATH_ADDR, 0x40ULL);
    const bool overlapsSimpleFs =
        rangesOverlap(address, size, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 0x10ULL);
    const bool overlapsOpenVolumeDescriptor =
        rangesOverlap(address, size, EFI_OPEN_VOLUME_STUB_DESC_ADDR, 0x20ULL);
    const bool overlapsLocalBuffer =
        rangesOverlap(address, size, 0x5E000ULL, 0x80ULL);
    const bool overlapsConfigurationTable =
        rangesOverlap(address, size, EFI_CONFIGURATION_TABLE_ADDR, 48ULL);
    const bool overlapsSalSystemTable =
        rangesOverlap(address, size, EFI_SAL_SYSTEM_TABLE_ADDR, sal::kSalSystemTableSize);
    const bool overlapsRsdp =
        rangesOverlap(address, size, EFI_RSDP_ADDR, acpi::kRsdpSizeAcpi2);
    const bool overlapsRsdt =
        rangesOverlap(address, size, EFI_RSDT_ADDR, acpi::kRsdtSize);
    const bool overlapsXsdt =
        rangesOverlap(address, size, EFI_XSDT_ADDR, acpi::kXsdtSize);
    const bool overlapsMadt =
        rangesOverlap(address, size, EFI_MADT_ADDR, acpi::kMadtSize);
    const bool overlapsFadt =
        rangesOverlap(address, size, EFI_FADT_ADDR, acpi::kFadtV3Size);
    const bool overlapsFacs =
        rangesOverlap(address, size, EFI_FACS_ADDR, acpi::kFacsSize);
    const bool overlapsDsdt =
        rangesOverlap(address, size, EFI_DSDT_ADDR, acpi::kDsdtSize);
    if (!overlapsLoadedImage && !overlapsFilePath && !overlapsSimpleFs &&
        !overlapsOpenVolumeDescriptor && !overlapsLocalBuffer &&
        !overlapsConfigurationTable && !overlapsSalSystemTable &&
        !overlapsRsdp && !overlapsRsdt && !overlapsXsdt && !overlapsMadt &&
        !overlapsFadt && !overlapsFacs && !overlapsDsdt) {
        return;
    }

    std::ostringstream trace;
    trace << "phase=" << phase
          << " ip=0x" << std::hex << cpu.GetIP()
          << " slot=" << std::dec << slot
          << " type=" << instructionAccessTypeName(instr.GetType())
          << " disasm=\"" << instr.GetDisassembly() << "\""
          << " address=0x" << std::hex << address
          << " size=0x" << size
          << " reg=r" << std::dec << registerNumber
          << " value=0x" << std::hex << registerValue
          << " bytes=" << readHexBytesPreview(memory, address, size)
          << " meaning=\"" << describeEfiHandoffAccessMeaning(address, size, memory) << "\"";
    if (instr.HasImmediate()) {
        trace << " imm=" << std::dec << static_cast<int64_t>(instr.GetImmediate()) << std::hex;
    }
    std::cout << "[EFI-HANDOFF-TRACE] " << trace.str() << std::endl;
    BootStageTrace::Event("EFI_HANDOFF_TRACE", trace.str());
}

uint64_t readCallerOutputRegister(const CPUState& cpu, size_t index) {
    const size_t reg = 32 + cpu.GetSOL() + index;
    return reg < NUM_GENERAL_REGISTERS ? cpu.GetGR(reg) : 0;
}

bool readEfiGuid(IMemory& memory, uint64_t address, EfiGuid& guid) {
    if (address == 0) {
        return false;
    }

    try {
        memory.Read(address, guid.data(), guid.size());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool readGuestU8(IMemory& memory, uint64_t address, uint8_t& value) {
    try {
        memory.Read(address, &value, sizeof(value));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool readGuestU16(IMemory& memory, uint64_t address, uint16_t& value) {
    try {
        memory.Read(address, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool readGuestU32(IMemory& memory, uint64_t address, uint32_t& value) {
    try {
        memory.Read(address, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool writeGuestU32(IMemory& memory, uint64_t address, uint32_t value) {
    try {
        memory.Write(address, reinterpret_cast<const uint8_t*>(&value), sizeof(value));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool readGuestU64(IMemory& memory, uint64_t address, uint64_t& value) {
    try {
        memory.Read(address, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool writeGuestU64(IMemory& memory, uint64_t address, uint64_t value) {
    try {
        memory.Write(address, reinterpret_cast<const uint8_t*>(&value), sizeof(value));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool transitionEfiSystemTableForExit(IMemory& memory, uint32_t& resultingCrc32) {
    resultingCrc32 = 0;
    const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
    if (EFI_HANDOFF_REGION_BASE > totalSize ||
        ia64::kEfiSystemTableMinimumSize > totalSize - EFI_HANDOFF_REGION_BASE) {
        return false;
    }

    std::array<uint8_t, ia64::kEfiSystemTableMinimumSize> bytes{};
    try {
        memory.Read(EFI_HANDOFF_REGION_BASE, bytes.data(), bytes.size());
    } catch (const std::exception&) {
        return false;
    }
    std::span<uint8_t> systemTable(bytes);
    if (!ia64::prepareEfiSystemTableForExit(systemTable)) {
        return false;
    }
    resultingCrc32 = ia64::readEfiLe32(
        std::span<const uint8_t>(systemTable.data(), systemTable.size()),
        ia64::kEfiSystemTableCrc32Offset);
    try {
        memory.Write(EFI_HANDOFF_REGION_BASE, bytes.data(), bytes.size());
    } catch (const std::exception&) {
        resultingCrc32 = 0;
        return false;
    }
    return true;
}

bool guestRangeWithinReportedMemory(const IMemory& memory,
                                    uint64_t address,
                                    uint64_t size,
                                    bool& known) {
    const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
    if (totalSize == 0) {
        known = false;
        return false;
    }

    known = true;
    if (size == 0) {
        return address <= totalSize;
    }
    return address < totalSize && size <= totalSize - address;
}

bool guestRangeHasPermission(const IMemory& memory,
                             uint64_t address,
                             uint64_t size,
                             MemoryAccessType accessType,
                             bool& known) {
    const Memory* concreteMemory = dynamic_cast<const Memory*>(&memory);
    if (concreteMemory == nullptr) {
        known = false;
        return false;
    }

    bool boundsKnown = false;
    if (!guestRangeWithinReportedMemory(memory, address, size, boundsKnown) || !boundsKnown) {
        known = boundsKnown;
        return false;
    }

    known = true;
    const MMU& mmu = concreteMemory->GetMMU();
    const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
    if (size == 0) {
        if (address == totalSize) {
            return true;
        }
        return mmu.CheckPermission(address, accessType);
    }

    const uint64_t pageSize = static_cast<uint64_t>(mmu.GetPageSize());
    const uint64_t rangeEnd = address + size;
    for (uint64_t page = address; page < rangeEnd; ) {
        if (!mmu.CheckPermission(page, accessType)) {
            return false;
        }

        uint64_t nextPage = ((page / pageSize) + 1ULL) * pageSize;
        if (nextPage <= page) {
            break;
        }
        page = std::min(nextPage, rangeEnd);
    }
    return true;
}

std::string describeGuestRangeAccess(const IMemory& memory,
                                     uint64_t address,
                                     uint64_t size) {
    if (address == 0) {
        return "null";
    }

    std::ostringstream oss;
    bool boundsKnown = false;
    const bool inBounds = guestRangeWithinReportedMemory(memory, address, size, boundsKnown);
    oss << "bounds=";
    if (!boundsKnown) {
        oss << "unknown";
    } else {
        oss << (inBounds ? "in" : "oob");
    }

    bool readKnown = false;
    bool writeKnown = false;
    const bool readable = guestRangeHasPermission(memory, address, size, MemoryAccessType::READ, readKnown);
    const bool writable = guestRangeHasPermission(memory, address, size, MemoryAccessType::WRITE, writeKnown);

    oss << " read=";
    if (!readKnown) {
        oss << "unknown";
    } else {
        oss << (readable ? "yes" : "no");
    }

    oss << " write=";
    if (!writeKnown) {
        oss << "unknown";
    } else {
        oss << (writable ? "yes" : "no");
    }

    return oss.str();
}

std::string formatEfiGuid(const EfiGuid& guid) {
    std::ostringstream oss;
    oss << std::hex;
    for (size_t i = 0; i < guid.size(); ++i) {
        if (i != 0) {
            oss << ':';
        }
        const int value = guid[i];
        if (value < 0x10) {
            oss << '0';
        }
        oss << value;
    }
    return oss.str();
}

bool isZeroEfiGuid(const EfiGuid& guid) {
    for (uint8_t byte : guid) {
        if (byte != 0) {
            return false;
        }
    }
    return true;
}

std::string readHexBytesPreview(IMemory& memory, uint64_t address, size_t count) {
    if (address == 0 || count == 0) {
        return {};
    }

    std::ostringstream oss;
    oss << std::hex;
    for (size_t i = 0; i < count; ++i) {
        uint8_t byte = 0;
        try {
            memory.Read(address + i, &byte, sizeof(byte));
        } catch (const std::exception&) {
            if (i == 0) {
                return "<unreadable>";
            }
            oss << " ...";
            break;
        }
        if (i != 0) {
            oss << ' ';
        }
        const int value = byte;
        if (value < 0x10) {
            oss << '0';
        }
        oss << value;
    }
    return oss.str();
}

bool readLittleEndian(IMemory& memory, uint64_t address, size_t width,
                      uint64_t& value) {
    if (width == 0 || width > sizeof(value)) return false;
    uint8_t bytes[sizeof(value)] = {};
    try {
        memory.Read(address, bytes, width);
    } catch (const std::exception&) {
        return false;
    }
    value = 0;
    for (size_t i = 0; i < width; ++i) {
        value |= static_cast<uint64_t>(bytes[i]) << (i * 8U);
    }
    return true;
}

std::string readGuestCString(IMemory& memory, uint64_t address, size_t limit,
                            bool& terminated) {
    std::ostringstream text;
    terminated = false;
    if (address == 0) return "<null>";
    for (size_t i = 0; i < limit; ++i) {
        uint64_t byte = 0;
        if (!readLittleEndian(memory, address + i, 1, byte)) return "<unreadable>";
        if (byte == 0) {
            terminated = true;
            return text.str();
        }
        const unsigned char value = static_cast<unsigned char>(byte);
        if (value >= 0x20 && value <= 0x7e && value != '\\' && value != '"') {
            text << static_cast<char>(value);
        } else {
            text << "\\x" << std::hex << std::setw(2) << std::setfill('0')
                 << static_cast<unsigned>(value) << std::dec;
        }
    }
    return text.str();
}

void appendFullHandoffCpuSnapshot(std::ostream& out, const CPUState& cpu) {
    const RSEState& rse = cpu.GetRSEState();
    out << " psr=" << BootStageTrace::Hex(cpu.GetPSR())
        << " cpl=" << ((cpu.GetPSR() >> 32U) & 0x3ULL)
        << " cfm=" << BootStageTrace::Hex(cpu.GetCFM())
        << " pfs=" << BootStageTrace::Hex(cpu.GetPFS())
        << " rsc=" << BootStageTrace::Hex(cpu.GetRSC())
        << " bsp=" << BootStageTrace::Hex(cpu.GetBSP())
        << " bspstore=" << BootStageTrace::Hex(cpu.GetBSPSTORE())
        << " rnat=" << BootStageTrace::Hex(cpu.GetRNAT())
        << " bspLoad=" << BootStageTrace::Hex(cpu.GetRSELoadPointer())
        << " rseRing={bof:" << static_cast<unsigned>(rse.bof)
        << ",store:" << static_cast<unsigned>(rse.storeReg)
        << ",load:" << static_cast<unsigned>(rse.loadReg)
        << ",sof:" << static_cast<unsigned>(rse.sof)
        << ",sol:" << static_cast<unsigned>(rse.sol)
        << ",sor:" << static_cast<unsigned>(rse.sor) << "}"
        << " ip=" << BootStageTrace::Hex(cpu.GetIP())
        << " r12=" << BootStageTrace::Hex(cpu.GetGR(12))
        << " gr=[";
    for (size_t reg = 0; reg < NUM_GENERAL_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << 'r' << reg << '=' << BootStageTrace::Hex(cpu.GetGR(reg));
    }
    out << "] physicalGR=[";
    for (size_t reg = 0; reg < NUM_PHYSICAL_GENERAL_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << 'r' << reg << '=' << BootStageTrace::Hex(cpu.GetGRPhysical(reg));
    }
    out << "] nat=[";
    for (size_t reg = 0; reg < NUM_PHYSICAL_GENERAL_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << (cpu.GetGRNaTPhysical(reg) ? '1' : '0');
    }
    out << "] pr=[";
    for (size_t reg = 0; reg < NUM_PREDICATE_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << (cpu.GetPR(reg) ? '1' : '0');
    }
    out << "] br=[";
    for (size_t reg = 0; reg < NUM_BRANCH_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << 'b' << reg << '=' << BootStageTrace::Hex(cpu.GetBR(reg));
    }
    out << "] rr=[";
    for (size_t reg = 0; reg < NUM_REGION_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << 'r' << reg << '=' << BootStageTrace::Hex(cpu.GetRR(reg));
    }
    out << "] cr=[";
    for (size_t reg = 0; reg < NUM_CONTROL_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << 'c' << reg << '=' << BootStageTrace::Hex(cpu.GetCR(reg));
    }
    out << "] ar=[";
    for (size_t reg = 0; reg < NUM_APPLICATION_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << 'a' << reg << '=' << BootStageTrace::Hex(cpu.GetAR(reg));
    }
    out << "] rsePartitions=[";
    for (size_t reg = 0; reg < NUM_STACKED_GENERAL_REGISTERS; ++reg) {
        if (reg != 0) out << ',';
        out << static_cast<unsigned>(rse.physicalPartition[reg]);
    }
    out << "] itr=[";
    bool first = true;
    for (size_t reg = 0; reg < NUM_TRANSLATION_REGISTERS; ++reg) {
        const TranslationRegisterState& entry = cpu.GetITR(reg);
        if (!entry.valid) continue;
        if (!first) out << ',';
        first = false;
        out << reg << ':' << BootStageTrace::Hex(entry.physicalAddress) << '/'
            << BootStageTrace::Hex(entry.virtualAddress) << '/'
            << BootStageTrace::Hex(entry.itir) << '/'
            << BootStageTrace::Hex(entry.regionValue);
    }
    out << "] dtr=[";
    first = true;
    for (size_t reg = 0; reg < NUM_TRANSLATION_REGISTERS; ++reg) {
        const TranslationRegisterState& entry = cpu.GetDTR(reg);
        if (!entry.valid) continue;
        if (!first) out << ',';
        first = false;
        out << reg << ':' << BootStageTrace::Hex(entry.physicalAddress) << '/'
            << BootStageTrace::Hex(entry.virtualAddress) << '/'
            << BootStageTrace::Hex(entry.itir) << '/'
            << BootStageTrace::Hex(entry.regionValue);
    }
    out << "] itlb=[";
    first = true;
    for (size_t reg = 0; reg < NUM_INSTRUCTION_TLB_ENTRIES; ++reg) {
        const TranslationRegisterState& entry = cpu.GetITLB(reg);
        if (!entry.valid) continue;
        if (!first) out << ',';
        first = false;
        out << reg << ':' << BootStageTrace::Hex(entry.physicalAddress) << '/'
            << BootStageTrace::Hex(entry.virtualAddress) << '/'
            << BootStageTrace::Hex(entry.itir) << '/'
            << BootStageTrace::Hex(entry.regionValue);
    }
    out << "] dtlb=[";
    first = true;
    for (size_t reg = 0; reg < NUM_DATA_TLB_ENTRIES; ++reg) {
        const TranslationRegisterState& entry = cpu.GetDTLB(reg);
        if (!entry.valid) continue;
        if (!first) out << ',';
        first = false;
        out << reg << ':' << BootStageTrace::Hex(entry.physicalAddress) << '/'
            << BootStageTrace::Hex(entry.virtualAddress) << '/'
            << BootStageTrace::Hex(entry.itir) << '/'
            << BootStageTrace::Hex(entry.regionValue);
    }
    out << ']';
}

void appendCpuRegisterDeltas(std::ostream& out, const CPUState& before,
                             const CPUState& after) {
    out << " grDelta=[";
    bool first = true;
    for (size_t reg = 0; reg < NUM_GENERAL_REGISTERS; ++reg) {
        const uint64_t oldValue = before.GetGR(reg);
        const uint64_t newValue = after.GetGR(reg);
        const bool oldNaT = before.GetGRNaT(reg);
        const bool newNaT = after.GetGRNaT(reg);
        if (oldValue == newValue && oldNaT == newNaT) continue;
        if (!first) out << ',';
        first = false;
        out << 'r' << reg << ':' << BootStageTrace::Hex(oldValue) << "->"
            << BootStageTrace::Hex(newValue) << ":nat=" << (oldNaT ? 1 : 0)
            << "->" << (newNaT ? 1 : 0);
    }
    out << "] brDelta=[";
    first = true;
    for (size_t reg = 0; reg < NUM_BRANCH_REGISTERS; ++reg) {
        const uint64_t oldValue = before.GetBR(reg);
        const uint64_t newValue = after.GetBR(reg);
        if (oldValue == newValue) continue;
        if (!first) out << ',';
        first = false;
        out << 'b' << reg << ':' << BootStageTrace::Hex(oldValue) << "->"
            << BootStageTrace::Hex(newValue);
    }
    out << "] prDelta=[";
    first = true;
    for (size_t reg = 0; reg < NUM_PREDICATE_REGISTERS; ++reg) {
        const bool oldValue = before.GetPR(reg);
        const bool newValue = after.GetPR(reg);
        if (oldValue == newValue) continue;
        if (!first) out << ',';
        first = false;
        out << 'p' << reg << ':' << (oldValue ? 1 : 0) << "->" << (newValue ? 1 : 0);
    }
    out << "] rrDelta=[";
    first = true;
    for (size_t reg = 0; reg < NUM_REGION_REGISTERS; ++reg) {
        const uint64_t oldValue = before.GetRR(reg);
        const uint64_t newValue = after.GetRR(reg);
        if (oldValue == newValue) continue;
        if (!first) out << ',';
        first = false;
        out << 'r' << reg << ':' << BootStageTrace::Hex(oldValue) << "->"
            << BootStageTrace::Hex(newValue);
    }
    out << "] crDelta=[";
    first = true;
    for (size_t reg = 0; reg < NUM_CONTROL_REGISTERS; ++reg) {
        const uint64_t oldValue = before.GetCR(reg);
        const uint64_t newValue = after.GetCR(reg);
        if (oldValue == newValue) continue;
        if (!first) out << ',';
        first = false;
        out << 'c' << reg << ':' << BootStageTrace::Hex(oldValue) << "->"
            << BootStageTrace::Hex(newValue);
    }
    out << "] arDelta=[";
    first = true;
    for (size_t reg = 0; reg < NUM_APPLICATION_REGISTERS; ++reg) {
        const uint64_t oldValue = before.GetAR(reg);
        const uint64_t newValue = after.GetAR(reg);
        if (oldValue == newValue) continue;
        if (!first) out << ',';
        first = false;
        out << 'a' << reg << ':' << BootStageTrace::Hex(oldValue) << "->"
            << BootStageTrace::Hex(newValue);
    }
    out << "] rseDelta={cfm:" << BootStageTrace::Hex(before.GetCFM()) << "->"
        << BootStageTrace::Hex(after.GetCFM())
        << ",pfs:" << BootStageTrace::Hex(before.GetPFS()) << "->"
        << BootStageTrace::Hex(after.GetPFS())
        << ",rsc:" << BootStageTrace::Hex(before.GetRSC()) << "->"
        << BootStageTrace::Hex(after.GetRSC())
        << ",bsp:" << BootStageTrace::Hex(before.GetBSP()) << "->"
        << BootStageTrace::Hex(after.GetBSP())
        << ",bspstore:" << BootStageTrace::Hex(before.GetBSPSTORE()) << "->"
        << BootStageTrace::Hex(after.GetBSPSTORE())
        << ",rnat:" << BootStageTrace::Hex(before.GetRNAT()) << "->"
        << BootStageTrace::Hex(after.GetRNAT())
        << ",bspLoad:" << BootStageTrace::Hex(before.GetRSELoadPointer()) << "->"
        << BootStageTrace::Hex(after.GetRSELoadPointer()) << '}';
}

void appendLinuxBootParamSnapshot(std::ostream& out, IMemory& memory,
                                 const CPUState& cpu) {
    constexpr uint64_t bootParamSize = 80;
    constexpr uint64_t efiSystemTableSize = 120;
    const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
    const uint64_t address = cpu.GetGR(28);
    out << " r28=" << BootStageTrace::Hex(address)
        << " r28PhysicalRange=";
    if (address == 0 || address > totalSize || bootParamSize > totalSize - address) {
        out << "outside-guest-memory";
        return;
    }

    uint64_t commandLine = 0, systemTable = 0, memoryMap = 0, memoryMapSize = 0;
    uint64_t descriptorSize = 0, descriptorVersion = 0, fpswa = 0;
    uint64_t initrdStart = 0, initrdSize = 0;
    uint64_t consoleColumns = 0, consoleRows = 0, consoleX = 0, consoleY = 0;
    const bool decoded =
        readLittleEndian(memory, address + 0, 8, commandLine) &&
        readLittleEndian(memory, address + 8, 8, systemTable) &&
        readLittleEndian(memory, address + 16, 8, memoryMap) &&
        readLittleEndian(memory, address + 24, 8, memoryMapSize) &&
        readLittleEndian(memory, address + 32, 8, descriptorSize) &&
        readLittleEndian(memory, address + 40, 4, descriptorVersion) &&
        readLittleEndian(memory, address + 44, 2, consoleColumns) &&
        readLittleEndian(memory, address + 46, 2, consoleRows) &&
        readLittleEndian(memory, address + 48, 2, consoleX) &&
        readLittleEndian(memory, address + 50, 2, consoleY) &&
        readLittleEndian(memory, address + 56, 8, fpswa) &&
        readLittleEndian(memory, address + 64, 8, initrdStart) &&
        readLittleEndian(memory, address + 72, 8, initrdSize);
    if (!decoded) {
        out << "unreadable";
        return;
    }

    bool commandLineTerminated = false;
    const std::string commandLineText = readGuestCString(
        memory, commandLine, 2048, commandLineTerminated);
    out << "physical bytes=" << readHexBytesPreview(memory, address, bootParamSize)
        << " command_line=" << BootStageTrace::Hex(commandLine)
        << " command_line_nul=" << (commandLineTerminated ? "yes" : "no")
        << " command_line_text=\"" << commandLineText << '"'
        << " efi_systab=" << BootStageTrace::Hex(systemTable)
        << " efi_memmap=" << BootStageTrace::Hex(memoryMap)
        << " efi_memmap_size=" << BootStageTrace::Hex(memoryMapSize)
        << " efi_memdesc_size=" << BootStageTrace::Hex(descriptorSize)
        << " efi_memdesc_version=" << descriptorVersion
        << " console_info={cols:" << consoleColumns << ",rows:" << consoleRows
        << ",x:" << consoleX << ",y:" << consoleY << '}'
        << " fpswa=" << BootStageTrace::Hex(fpswa)
        << " fpswa_bytes=" << readHexBytesPreview(memory, fpswa, fpswa == 0 ? 0 : 16)
        << " initrd_start=" << BootStageTrace::Hex(initrdStart)
        << " initrd_size=" << BootStageTrace::Hex(initrdSize);

    if (systemTable != 0 && systemTable <= totalSize &&
        efiSystemTableSize <= totalSize - systemTable) {
        uint64_t revision = 0, headerSize = 0, crc = 0;
        readLittleEndian(memory, systemTable + 8, 4, revision);
        readLittleEndian(memory, systemTable + 12, 4, headerSize);
        readLittleEndian(memory, systemTable + 16, 4, crc);
        uint64_t consoleOut = 0, runtimeServices = 0, bootServices = 0;
        readLittleEndian(memory, systemTable + 64, 8, consoleOut);
        readLittleEndian(memory, systemTable + 88, 8, runtimeServices);
        readLittleEndian(memory, systemTable + 96, 8, bootServices);
        out << " system_table_header={signature:" << readHexBytesPreview(memory, systemTable, 8)
            << ",revision:" << BootStageTrace::Hex(revision)
            << ",header_size:" << BootStageTrace::Hex(headerSize)
            << ",crc32:" << BootStageTrace::Hex(crc)
            << "} system_table_console_out=" << BootStageTrace::Hex(consoleOut)
            << " runtime_services=" << BootStageTrace::Hex(runtimeServices)
            << " boot_services=" << BootStageTrace::Hex(bootServices)
            << " system_table_bytes=" << readHexBytesPreview(memory, systemTable, efiSystemTableSize);
    } else {
        out << " system_table_range=outside-guest-memory";
    }

    if (memoryMapSize != 0 && descriptorSize >= 40 &&
        memoryMapSize % descriptorSize == 0 &&
        memoryMapSize <= 1024 * 1024 && memoryMap <= totalSize &&
        memoryMapSize <= totalSize - memoryMap) {
        const uint64_t descriptorCount = memoryMapSize / descriptorSize;
        out << " memory_map_descriptors=[";
        for (uint64_t index = 0; index < descriptorCount; ++index) {
            const uint64_t descriptor = memoryMap + index * descriptorSize;
            uint64_t type = 0, physicalStart = 0, virtualStart = 0;
            uint64_t pages = 0, attributes = 0;
            if (!readLittleEndian(memory, descriptor, 4, type) ||
                !readLittleEndian(memory, descriptor + 8, 8, physicalStart) ||
                !readLittleEndian(memory, descriptor + 16, 8, virtualStart) ||
                !readLittleEndian(memory, descriptor + 24, 8, pages) ||
                !readLittleEndian(memory, descriptor + 32, 8, attributes)) {
                out << "unreadable";
                break;
            }
            if (index != 0) out << ';';
            out << "{type:" << type << ",physical:" << BootStageTrace::Hex(physicalStart)
                << ",virtual:" << BootStageTrace::Hex(virtualStart)
                << ",pages:" << BootStageTrace::Hex(pages)
                << ",attributes:" << BootStageTrace::Hex(attributes) << '}';
        }
        out << ']';
    } else {
        out << " memory_map_range=invalid-or-unreadable";
    }
}

void writeHandoffKernelAllocation(IMemory& memory) {
    const std::string path = environmentValue("GUIDEXOS_IA64_HANDOFF_KERNEL_DUMP_PATH");
    if (path.empty()) return;
    constexpr uint64_t base = 0x04000000ULL;
    constexpr uint64_t size = 0x00D76000ULL;
    const uint64_t totalSize = static_cast<uint64_t>(memory.GetTotalSize());
    if (base > totalSize || size > totalSize - base) {
        std::cerr << "[IA64-HANDOFF] kernel-allocation dump rejected: range outside guest RAM\n";
        return;
    }
    std::error_code error;
    if (std::filesystem::exists(path, error) || error) {
        std::cerr << "[IA64-HANDOFF] kernel-allocation dump refused existing or inaccessible path=\""
                  << path << "\"\n";
        return;
    }
    const uint8_t* raw = memory.GetRawData();
    if (!raw) {
        std::cerr << "[IA64-HANDOFF] kernel-allocation dump unavailable: raw guest RAM is absent\n";
        return;
    }
    std::ofstream output(path, std::ios::binary);
    if (!output) {
        std::cerr << "[IA64-HANDOFF] kernel-allocation dump open failed path=\""
                  << path << "\"\n";
        return;
    }
    output.write(reinterpret_cast<const char*>(raw + base),
                 static_cast<std::streamsize>(size));
    output.flush();
    if (!output) {
        std::cerr << "[IA64-HANDOFF] kernel-allocation dump write failed path=\""
                  << path << "\"\n";
        return;
    }
    std::cout << "[IA64-HANDOFF] kernel-allocation-snapshot path=\"" << path
              << "\" base=" << BootStageTrace::Hex(base)
              << " size=" << BootStageTrace::Hex(size) << std::endl;
}

std::string readHexBytesPreviewRaw(const IMemory& memory, uint64_t address, size_t count) {
    if (address == 0 || count == 0) {
        return {};
    }

    const uint8_t* raw = memory.GetRawData();
    if (!raw) {
        return "<unreadable>";
    }

    const uint64_t totalSize = memory.GetTotalSize();
    if (address >= totalSize) {
        return "<unreadable>";
    }

    const uint64_t limit = std::min<uint64_t>(count, totalSize - address);
    std::ostringstream oss;
    oss << std::hex;
    for (uint64_t i = 0; i < limit; ++i) {
        if (i != 0) {
            oss << ' ';
        }
        const int value = raw[static_cast<size_t>(address + i)];
        if (value < 0x10) {
            oss << '0';
        }
        oss << value;
    }
    if (limit < count) {
        if (limit != 0) {
            oss << ' ';
        }
        oss << "...";
    }
    return oss.str();
}

void emitGuestHexDumpTrace(const char* eventName,
                           IMemory& memory,
                           uint64_t start,
                           size_t count) {
    constexpr size_t kBytesPerLine = 16;
    for (size_t offset = 0; offset < count; offset += kBytesPerLine) {
        const size_t lineSize = std::min(kBytesPerLine, count - offset);
        BootStageTrace::Event(eventName,
                              "address=" + BootStageTrace::Hex(start + offset) +
                              " bytes=" + readHexBytesPreview(memory, start + offset, lineSize));
    }
}

std::string readUtf16CodeUnitPreview(IMemory& memory, uint64_t address, size_t count) {
    if (address == 0 || count == 0) {
        return {};
    }

    std::ostringstream oss;
    oss << std::hex;
    for (size_t i = 0; i < count; ++i) {
        uint16_t ch = 0;
        try {
            memory.Read(address + i * sizeof(ch),
                        reinterpret_cast<uint8_t*>(&ch),
                        sizeof(ch));
        } catch (const std::exception&) {
            if (i == 0) {
                return "<unreadable>";
            }
            oss << " ...";
            break;
        }
        if (i != 0) {
            oss << ' ';
        }
        if (ch < 0x1000) {
            oss << '0';
        }
        if (ch < 0x100) {
            oss << '0';
        }
        if (ch < 0x10) {
            oss << '0';
        }
        oss << ch;
        if (ch == 0) {
            break;
        }
    }
    return oss.str();
}

std::string readUtf16Preview(IMemory& memory, uint64_t address) {
    if (address == 0) {
        return {};
    }

    std::string preview;
    for (size_t i = 0; i < 80; ++i) {
        uint16_t ch = 0;
        try {
            memory.Read(address + i * sizeof(ch),
                        reinterpret_cast<uint8_t*>(&ch),
                        sizeof(ch));
        } catch (const std::exception&) {
            if (preview.empty()) {
                preview = "<unreadable>";
            }
            break;
        }

        if (ch == 0) {
            break;
        }
        if (ch == '\r') {
            preview += "\\r";
        } else if (ch == '\n') {
            preview += "\\n";
        } else if (ch >= 0x20 && ch <= 0x7E) {
            preview.push_back(static_cast<char>(ch));
        } else {
            preview.push_back('?');
        }
    }

    return preview;
}

std::string describeEfiDevicePath(IMemory& memory, uint64_t address) {
    if (address == 0) {
        return "null";
    }

    std::ostringstream oss;
    oss << "0x" << std::hex << address << " nodes=[";
    uint64_t nodeAddress = address;
    for (size_t nodeIndex = 0; nodeIndex < 8; ++nodeIndex) {
        uint8_t type = 0;
        uint8_t subtype = 0;
        uint16_t length = 0;
        if (!readGuestU8(memory, nodeAddress, type) ||
            !readGuestU8(memory, nodeAddress + 1, subtype) ||
            !readGuestU16(memory, nodeAddress + 2, length)) {
            if (nodeIndex != 0) {
                oss << " ";
            }
            oss << "<unreadable@0x" << nodeAddress << ">";
            break;
        }

        if (nodeIndex != 0) {
            oss << " ";
        }
        oss << "{type=0x" << static_cast<unsigned>(type)
            << ",sub=0x" << static_cast<unsigned>(subtype)
            << ",len=0x" << length;
        if (type == 0x04 && subtype == 0x04 && length >= 4) {
            const std::string filePath = readUtf16Preview(memory, nodeAddress + 4);
            if (!filePath.empty()) {
                oss << ",path=\"" << filePath << "\"";
            }
        }
        oss << "}";

        if (type == 0x7F && subtype == 0xFF) {
            break;
        }
        if (length < 4) {
            oss << " <bad-length>";
            break;
        }
        nodeAddress += length;
    }
    oss << "]";
    return oss.str();
}

std::string describeLoadedImageProtocol(IMemory& memory, uint64_t address) {
    uint32_t revision = 0;
    uint64_t parentHandle = 0;
    uint64_t systemTable = 0;
    uint64_t deviceHandle = 0;
    uint64_t filePath = 0;
    uint32_t loadOptionsSize = 0;
    uint64_t loadOptions = 0;
    uint64_t imageBase = 0;
    uint64_t imageSize = 0;
    uint32_t imageCodeType = 0;
    uint32_t imageDataType = 0;
    uint64_t unload = 0;
    uint64_t ext60 = 0;
    uint64_t ext68 = 0;

    const bool readable =
        readGuestU32(memory, address + 0x00, revision) &&
        readGuestU64(memory, address + 0x08, parentHandle) &&
        readGuestU64(memory, address + 0x10, systemTable) &&
        readGuestU64(memory, address + 0x18, deviceHandle) &&
        readGuestU64(memory, address + 0x20, filePath) &&
        readGuestU32(memory, address + 0x30, loadOptionsSize) &&
        readGuestU64(memory, address + 0x38, loadOptions) &&
        readGuestU64(memory, address + 0x40, imageBase) &&
        readGuestU64(memory, address + 0x48, imageSize) &&
        readGuestU32(memory, address + 0x50, imageCodeType) &&
        readGuestU32(memory, address + 0x54, imageDataType) &&
        readGuestU64(memory, address + 0x58, unload);

    if (!readable) {
        std::ostringstream oss;
        oss << "LoadedImage{addr=0x" << std::hex << address
            << " unreadable}";
        return oss.str();
    }

    readGuestU64(memory, address + 0x60, ext60);
    readGuestU64(memory, address + 0x68, ext68);

    std::ostringstream oss;
    oss << "LoadedImage{addr=0x" << std::hex << address
        << " Revision=0x" << revision
        << " ParentHandle=0x" << parentHandle
        << " SystemTable=0x" << systemTable
        << " DeviceHandle=0x" << deviceHandle
        << " FilePath=0x" << filePath
        << " FilePathBytes=" << readHexBytesPreview(memory, filePath, 32)
        << " LoadOptionsSize=0x" << loadOptionsSize
        << " LoadOptions=0x" << loadOptions
        << " ImageBase=0x" << imageBase
        << " ImageSize=0x" << imageSize
        << " CodeType=0x" << imageCodeType
        << " DataType=0x" << imageDataType
        << " Unload=0x" << unload
        << " Ext60=0x" << ext60
        << " Ext68=0x" << ext68
        << " FilePathNodes=" << describeEfiDevicePath(memory, filePath);
    if (loadOptions != 0 && loadOptionsSize != 0) {
        oss << " LoadOptionsUtf16=\"" << readUtf16Preview(memory, loadOptions) << "\""
            << " LoadOptionsRaw=" << readHexBytesPreview(memory, loadOptions,
                                                         std::min<size_t>(loadOptionsSize, 32));
    } else {
        oss << " LoadOptions=empty";
    }
    oss << "}";
    return oss.str();
}

std::string describeSimpleFileSystemProtocol(IMemory& memory, uint64_t address) {
    uint64_t revision = 0;
    uint64_t openVolume = 0;
    std::ostringstream oss;
    oss << "SimpleFS{addr=0x" << std::hex << address;
    if (readGuestU64(memory, address + 0x00, revision) &&
        readGuestU64(memory, address + 0x08, openVolume)) {
        oss << " Revision=0x" << revision
            << " OpenVolume=0x" << openVolume;
    } else {
        oss << " unreadable";
    }
    oss << "}";
    return oss.str();
}

bool mirrorTextToVmConsole(IMemory& memory, const std::string& text, uint64_t& consoleAddress) {
    consoleAddress = 0;
    if (text.empty()) {
        return false;
    }

    const size_t memorySize = memory.GetTotalSize();
    if (memorySize <= 0x200) {
        return false;
    }

    consoleAddress = static_cast<uint64_t>(memorySize - 0x200);
    try {
        uint64_t cursor = consoleAddress;
        for (char ch : text) {
            const char out = ch == '\0' ? '?' : ch;
            memory.Write(cursor, reinterpret_cast<const uint8_t*>(&out), sizeof(out));
            ++cursor;
        }
        if (text.back() != '\n') {
            const char newline = '\n';
            memory.Write(cursor, reinterpret_cast<const uint8_t*>(&newline), sizeof(newline));
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

const char* efiGlyphRows(char c) {
    switch (std::toupper(static_cast<unsigned char>(c))) {
        case 'A': return "01110" "10001" "10001" "11111" "10001" "10001" "10001";
        case 'B': return "11110" "10001" "10001" "11110" "10001" "10001" "11110";
        case 'C': return "01111" "10000" "10000" "10000" "10000" "10000" "01111";
        case 'D': return "11110" "10001" "10001" "10001" "10001" "10001" "11110";
        case 'E': return "11111" "10000" "10000" "11110" "10000" "10000" "11111";
        case 'F': return "11111" "10000" "10000" "11110" "10000" "10000" "10000";
        case 'G': return "01111" "10000" "10000" "10011" "10001" "10001" "01111";
        case 'H': return "10001" "10001" "10001" "11111" "10001" "10001" "10001";
        case 'I': return "11111" "00100" "00100" "00100" "00100" "00100" "11111";
        case 'J': return "00111" "00010" "00010" "00010" "10010" "10010" "01100";
        case 'K': return "10001" "10010" "10100" "11000" "10100" "10010" "10001";
        case 'L': return "10000" "10000" "10000" "10000" "10000" "10000" "11111";
        case 'M': return "10001" "11011" "10101" "10101" "10001" "10001" "10001";
        case 'N': return "10001" "11001" "10101" "10011" "10001" "10001" "10001";
        case 'O': return "01110" "10001" "10001" "10001" "10001" "10001" "01110";
        case 'P': return "11110" "10001" "10001" "11110" "10000" "10000" "10000";
        case 'Q': return "01110" "10001" "10001" "10001" "10101" "10010" "01101";
        case 'R': return "11110" "10001" "10001" "11110" "10100" "10010" "10001";
        case 'S': return "01111" "10000" "10000" "01110" "00001" "00001" "11110";
        case 'T': return "11111" "00100" "00100" "00100" "00100" "00100" "00100";
        case 'U': return "10001" "10001" "10001" "10001" "10001" "10001" "01110";
        case 'V': return "10001" "10001" "10001" "10001" "01010" "01010" "00100";
        case 'W': return "10001" "10001" "10001" "10101" "10101" "10101" "01010";
        case 'X': return "10001" "01010" "00100" "00100" "00100" "01010" "10001";
        case 'Y': return "10001" "01010" "00100" "00100" "00100" "00100" "00100";
        case 'Z': return "11111" "00001" "00010" "00100" "01000" "10000" "11111";
        case '0': return "01110" "10001" "10011" "10101" "11001" "10001" "01110";
        case '1': return "00100" "01100" "00100" "00100" "00100" "00100" "01110";
        case '2': return "01110" "10001" "00001" "00010" "00100" "01000" "11111";
        case '3': return "11110" "00001" "00001" "01110" "00001" "00001" "11110";
        case '4': return "00010" "00110" "01010" "10010" "11111" "00010" "00010";
        case '5': return "11111" "10000" "10000" "11110" "00001" "00001" "11110";
        case '6': return "01111" "10000" "10000" "11110" "10001" "10001" "01110";
        case '7': return "11111" "00001" "00010" "00100" "01000" "01000" "01000";
        case '8': return "01110" "10001" "10001" "01110" "10001" "10001" "01110";
        case '9': return "01110" "10001" "10001" "01111" "00001" "00001" "11110";
        case ':': return "00000" "00100" "00100" "00000" "00100" "00100" "00000";
        case '.': return "00000" "00000" "00000" "00000" "00000" "01100" "01100";
        case '-': return "00000" "00000" "00000" "11111" "00000" "00000" "00000";
        case '/': return "00001" "00010" "00010" "00100" "01000" "01000" "10000";
        case ' ': return "00000" "00000" "00000" "00000" "00000" "00000" "00000";
        default:  return "11111" "00001" "00010" "00100" "00100" "00000" "00100";
    }
}

bool mirrorTextToFramebuffer(IMemory& memory,
                             const std::string& text,
                             size_t lineIndex,
                             uint64_t& framebufferAddress) {
    framebufferAddress = 0xB8000000ULL;
    if (text.empty()) {
        return false;
    }

    constexpr size_t width = 640;
    constexpr size_t height = 480;
    constexpr size_t scale = 2;
    constexpr uint32_t bg = 0xFF101820U;
    constexpr uint32_t fg = 0xFF6EE7B7U;
    const size_t y = 168 + (lineIndex % 10) * 22;
    const std::string line = "EFI: " + text.substr(0, 70);

    auto writePixel = [&](size_t x, size_t py, uint32_t color) {
        if (x >= width || py >= height) {
            return;
        }
        const uint64_t address = framebufferAddress + ((py * width + x) * sizeof(color));
        memory.Write(address, reinterpret_cast<const uint8_t*>(&color), sizeof(color));
    };

    try {
        for (size_t py = y > 4 ? y - 4 : 0; py < y + 18 && py < height; ++py) {
            for (size_t x = 24; x < 616; ++x) {
                writePixel(x, py, bg);
            }
        }

        size_t cursorX = 32;
        for (char c : line) {
            const char* glyph = efiGlyphRows(c);
            for (size_t row = 0; row < 7; ++row) {
                for (size_t col = 0; col < 5; ++col) {
                    if (glyph[row * 5 + col] != '1') {
                        continue;
                    }
                    for (size_t sy = 0; sy < scale; ++sy) {
                        for (size_t sx = 0; sx < scale; ++sx) {
                            writePixel(cursorX + col * scale + sx,
                                       y + row * scale + sy,
                                       fg);
                        }
                    }
                }
            }
            cursorX += 6 * scale;
            if (cursorX >= 616) {
                break;
            }
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::string readUtf16AsciiString(IMemory& memory, uint64_t address) {
    if (address == 0) {
        return {};
    }

    std::string value;
    for (size_t i = 0; i < 64; ++i) {
        uint16_t ch = 0;
        try {
            memory.Read(address + i * sizeof(ch),
                        reinterpret_cast<uint8_t*>(&ch),
                        sizeof(ch));
        } catch (const std::exception&) {
            return {};
        }

        if (ch == 0) {
            return value;
        }
        if (ch < 0x20 || ch > 0x7E) {
            return {};
        }
        value.push_back(static_cast<char>(ch));
    }

    return value;
}

void appendLe16(std::vector<uint8_t>& data, uint16_t value) {
    data.push_back(static_cast<uint8_t>(value & 0xFF));
    data.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
}

void appendLe32(std::vector<uint8_t>& data, uint32_t value) {
    data.push_back(static_cast<uint8_t>(value & 0xFF));
    data.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    data.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    data.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

std::vector<uint8_t> makeBoot0000LoadOption() {
    static const uint16_t description[] = {
        'g','u','i','d','e','X','O','S',' ','I','A','-','6','4',' ','I','S','O',0
    };
    static const uint16_t bootPath[] = {
        '\\','E','F','I','\\','B','O','O','T','\\',
        'B','O','O','T','I','A','6','4','.','E','F','I',0
    };

    std::vector<uint8_t> path;
    path.push_back(0x04); // MEDIA_DEVICE_PATH
    path.push_back(0x04); // MEDIA_FILEPATH_DP
    appendLe16(path, static_cast<uint16_t>(4 + sizeof(bootPath)));
    const uint8_t* bootPathBytes = reinterpret_cast<const uint8_t*>(bootPath);
    path.insert(path.end(), bootPathBytes, bootPathBytes + sizeof(bootPath));
    path.push_back(0x7F); // END_DEVICE_PATH_TYPE
    path.push_back(0xFF); // END_ENTIRE_DEVICE_PATH_SUBTYPE
    appendLe16(path, 4);

    std::vector<uint8_t> option;
    appendLe32(option, 1U); // LOAD_OPTION_ACTIVE
    appendLe16(option, static_cast<uint16_t>(path.size()));
    const uint8_t* descBytes = reinterpret_cast<const uint8_t*>(description);
    option.insert(option.end(), descBytes, descBytes + sizeof(description));
    option.insert(option.end(), path.begin(), path.end());
    return option;
}

std::vector<uint8_t> makeAsciiVariableData(const char* value) {
    const size_t size = std::strlen(value) + 1;
    std::vector<uint8_t> data;
    data.reserve(size);
    for (size_t i = 0; i < size; ++i) {
        data.push_back(static_cast<uint8_t>(value[i]));
    }
    return data;
}

bool isLanguageVariableProbe(const std::string& variableNameText, uint64_t currentIP) {
    return variableNameText == "PlatformLang" ||
           variableNameText == "PlatformLangCodes" ||
           (variableNameText == "P" && currentIP == 0x1b00ULL);
}

uint64_t alignUp(uint64_t value, uint64_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

void finishCountedLoopTraceIfActive() {
    if (g_countedLoopTrace.active && g_countedLoopTrace.suppressed > 0) {
        std::cout << "[TRACE] suppressed " << g_countedLoopTrace.suppressed
                  << " counted-loop instruction trace lines for range 0x"
                  << std::hex << g_countedLoopTrace.start << "-0x"
                  << g_countedLoopTrace.end << std::dec << std::endl;
    }

    g_countedLoopTrace = CountedLoopTraceState();
}

// Architectural IA-64 external interrupt vector.  All external interrupts
// (timer, device, IPI) are delivered here; the handler reads CR.IVR to
// recover the specific device vector.  Linux's ivt.S lays the IVT out with
// 64-bundle (0x400) slots for vectors 0..19 and 16-bundle (0x100) slots for
// vectors 20..255, so vector 12 lands at offset 0x3000.
constexpr uint8_t IA64_EXTERNAL_INTERRUPT_VECTOR = 0x0C;
constexpr unsigned IA64_IVT_LONG_ENTRY_COUNT = 20;
constexpr uint64_t IA64_IVT_LONG_ENTRY_SIZE = 0x400;
constexpr uint64_t IA64_IVT_SHORT_ENTRY_BASE =
    IA64_IVT_LONG_ENTRY_COUNT * IA64_IVT_LONG_ENTRY_SIZE;
constexpr uint64_t IA64_IVT_SHORT_ENTRY_SIZE = 0x100;

uint64_t ia64IvtEntryOffset(uint8_t vector) {
    if (vector < IA64_IVT_LONG_ENTRY_COUNT) {
        return static_cast<uint64_t>(vector) * IA64_IVT_LONG_ENTRY_SIZE;
    }
    return IA64_IVT_SHORT_ENTRY_BASE +
           (static_cast<uint64_t>(vector) - IA64_IVT_LONG_ENTRY_COUNT) *
               IA64_IVT_SHORT_ENTRY_SIZE;
}

} // namespace

// ============================================================================
// IA64ISAState Implementation
// ============================================================================

IA64ISAState::IA64ISAState()
    : cpuState_()
    , currentBundle_()
    , currentSlot_(0)
    , bundleValid_(false)
    , predicateGroupSnapshot_()
    , pendingInterrupts_()
    , interruptVectorBase_(0) {
    predicateGroupSnapshot_.fill(false);
    predicateGroupSnapshot_[0] = true;
}

IA64ISAState::IA64ISAState(const CPUState& cpuState)
    : cpuState_(cpuState)
    , currentBundle_()
    , currentSlot_(0)
    , bundleValid_(false)
    , predicateGroupSnapshot_()
    , pendingInterrupts_()
    , interruptVectorBase_(0) {
    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        predicateGroupSnapshot_[i] = cpuState_.GetPR(i);
    }
}

std::unique_ptr<ISAState> IA64ISAState::clone() const {
    auto cloned = std::make_unique<IA64ISAState>(cpuState_);
    cloned->currentBundle_ = currentBundle_;
    cloned->currentSlot_ = currentSlot_;
    cloned->bundleValid_ = bundleValid_;
    cloned->predicateGroupSnapshot_ = predicateGroupSnapshot_;
    cloned->pendingInterrupts_ = pendingInterrupts_;
    cloned->interruptVectorBase_ = interruptVectorBase_;
    return cloned;
}

void IA64ISAState::serialize(uint8_t* buffer) const {
    if (!buffer) {
        throw std::invalid_argument("Null buffer in serialize");
    }
    
    size_t offset = 0;
    
    // Serialize CPUState registers
    // Physical general registers include the alternate PSR.bn bank.
    for (size_t i = 0; i < NUM_PHYSICAL_GENERAL_REGISTERS; ++i) {
        uint64_t val = cpuState_.GetGRPhysical(i);
        std::memcpy(buffer + offset, &val, sizeof(uint64_t));
        offset += sizeof(uint64_t);
    }

    // NaT is independent architectural state; SetGRPhysical on restore
    // clears it, so preserve one explicit byte for every physical GR.
    for (size_t i = 0; i < NUM_PHYSICAL_GENERAL_REGISTERS; ++i) {
        buffer[offset++] = cpuState_.GetGRNaTPhysical(i) ? 1 : 0;
    }
    
    // Predicate registers (64 * 1 byte, padded)
    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        uint8_t val = cpuState_.GetPRPhysical(i) ? 1 : 0;
        buffer[offset++] = val;
    }
    
    // Branch registers (8 * 8 bytes)
    for (size_t i = 0; i < NUM_BRANCH_REGISTERS; ++i) {
        uint64_t val = cpuState_.GetBR(i);
        std::memcpy(buffer + offset, &val, sizeof(uint64_t));
        offset += sizeof(uint64_t);
    }

    // Application registers (128 * 8 bytes) keep RSE-visible state intact
    for (size_t i = 0; i < NUM_APPLICATION_REGISTERS; ++i) {
        uint64_t val = cpuState_.GetAR(i);
        std::memcpy(buffer + offset, &val, sizeof(uint64_t));
        offset += sizeof(uint64_t);
    }

    const RSEState& rse = cpuState_.GetRSEState();
    std::memcpy(buffer + offset, &rse.bspLoad, sizeof(rse.bspLoad));
    offset += sizeof(rse.bspLoad);
    buffer[offset++] = rse.bof;
    buffer[offset++] = rse.storeReg;
    buffer[offset++] = rse.loadReg;
    for (RSERegisterPartition partition : rse.physicalPartition) {
        buffer[offset++] = static_cast<uint8_t>(partition);
    }
    
    // Special registers
    uint64_t ip = cpuState_.GetIP();
    std::memcpy(buffer + offset, &ip, sizeof(uint64_t));
    offset += sizeof(uint64_t);
    
    uint64_t cfm = cpuState_.GetCFM();
    std::memcpy(buffer + offset, &cfm, sizeof(uint64_t));
    offset += sizeof(uint64_t);
    
    uint64_t psr = cpuState_.GetPSR();
    std::memcpy(buffer + offset, &psr, sizeof(uint64_t));
    offset += sizeof(uint64_t);
    
    // Runtime state
    std::memcpy(buffer + offset, &currentSlot_, sizeof(size_t));
    offset += sizeof(size_t);
    
    uint8_t valid = bundleValid_ ? 1 : 0;
    buffer[offset++] = valid;

    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        buffer[offset++] = predicateGroupSnapshot_[i] ? 1 : 0;
    }
    
    std::memcpy(buffer + offset, &interruptVectorBase_, sizeof(uint64_t));
    offset += sizeof(uint64_t);
    
    // Pending interrupts
    size_t numInterrupts = pendingInterrupts_.size();
    std::memcpy(buffer + offset, &numInterrupts, sizeof(size_t));
    offset += sizeof(size_t);
    
    if (numInterrupts > 0) {
        std::memcpy(buffer + offset, pendingInterrupts_.data(), numInterrupts);
        offset += numInterrupts;
    }
}

void IA64ISAState::deserialize(const uint8_t* buffer) {
    if (!buffer) {
        throw std::invalid_argument("Null buffer in deserialize");
    }
    
    size_t offset = 0;
    
    // Deserialize CPUState registers
    // General registers
    for (size_t i = 0; i < NUM_PHYSICAL_GENERAL_REGISTERS; ++i) {
        uint64_t val;
        std::memcpy(&val, buffer + offset, sizeof(uint64_t));
        cpuState_.SetGRPhysical(i, val);
        offset += sizeof(uint64_t);
    }

    for (size_t i = 0; i < NUM_PHYSICAL_GENERAL_REGISTERS; ++i) {
        cpuState_.SetGRNaTPhysical(i, buffer[offset++] != 0);
    }
    
    // Predicate registers
    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        uint8_t val = buffer[offset++];
        cpuState_.SetPRPhysical(i, val != 0);
    }
    
    // Branch registers
    for (size_t i = 0; i < NUM_BRANCH_REGISTERS; ++i) {
        uint64_t val;
        std::memcpy(&val, buffer + offset, sizeof(uint64_t));
        cpuState_.SetBR(i, val);
        offset += sizeof(uint64_t);
    }

    // Application registers
    for (size_t i = 0; i < NUM_APPLICATION_REGISTERS; ++i) {
        uint64_t val;
        std::memcpy(&val, buffer + offset, sizeof(uint64_t));
        cpuState_.SetAR(i, val);
        offset += sizeof(uint64_t);
    }

    RSEState rse = cpuState_.GetRSEState();
    std::memcpy(&rse.bspLoad, buffer + offset, sizeof(rse.bspLoad));
    offset += sizeof(rse.bspLoad);
    rse.bof = buffer[offset++];
    rse.storeReg = buffer[offset++];
    rse.loadReg = buffer[offset++];
    if (rse.bof >= NUM_STACKED_GENERAL_REGISTERS ||
        rse.storeReg >= NUM_STACKED_GENERAL_REGISTERS ||
        rse.loadReg >= NUM_STACKED_GENERAL_REGISTERS) {
        throw std::invalid_argument("Invalid RSE ring position in ISA state");
    }
    for (RSERegisterPartition& partition : rse.physicalPartition) {
        const uint8_t encodedPartition = buffer[offset++];
        if (encodedPartition > static_cast<uint8_t>(RSERegisterPartition::CURRENT)) {
            throw std::invalid_argument("Invalid RSE partition in ISA state");
        }
        partition = static_cast<RSERegisterPartition>(encodedPartition);
    }
    cpuState_.SetRSEStateForCheckpoint(rse);
    
    // Special registers
    uint64_t ip;
    std::memcpy(&ip, buffer + offset, sizeof(uint64_t));
    cpuState_.SetIP(ip);
    offset += sizeof(uint64_t);
    
    uint64_t cfm;
    std::memcpy(&cfm, buffer + offset, sizeof(uint64_t));
    cpuState_.SetCFM(cfm);
    offset += sizeof(uint64_t);
    
    uint64_t psr;
    std::memcpy(&psr, buffer + offset, sizeof(uint64_t));
    cpuState_.SetPSR(psr);
    offset += sizeof(uint64_t);
    
    // Runtime state
    std::memcpy(&currentSlot_, buffer + offset, sizeof(size_t));
    offset += sizeof(size_t);
    
    uint8_t valid = buffer[offset++];
    bundleValid_ = (valid != 0);

    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        predicateGroupSnapshot_[i] = buffer[offset++] != 0;
    }
    
    std::memcpy(&interruptVectorBase_, buffer + offset, sizeof(uint64_t));
    offset += sizeof(uint64_t);
    
    // Pending interrupts
    size_t numInterrupts;
    std::memcpy(&numInterrupts, buffer + offset, sizeof(size_t));
    offset += sizeof(size_t);
    
    pendingInterrupts_.clear();
    if (numInterrupts > 0) {
        pendingInterrupts_.resize(numInterrupts);
        std::memcpy(pendingInterrupts_.data(), buffer + offset, numInterrupts);
        offset += numInterrupts;
    }
}

size_t IA64ISAState::getStateSize() const {
    size_t size = 0;
    
    // CPUState
    size += NUM_PHYSICAL_GENERAL_REGISTERS * sizeof(uint64_t);  // Physical GRs
    size += NUM_PHYSICAL_GENERAL_REGISTERS;          // Physical GR NaT bits
    size += NUM_PREDICATE_REGISTERS;                   // PRs (padded to bytes)
    size += NUM_BRANCH_REGISTERS * sizeof(uint64_t);   // BRs
    size += NUM_APPLICATION_REGISTERS * sizeof(uint64_t); // ARs
    size += sizeof(uint64_t);               // RSE.BspLoad
    size += 3;                               // RSE.BOF/store/load ring indices
    size += NUM_STACKED_GENERAL_REGISTERS;  // physical RSE partition
    size += 3 * sizeof(uint64_t);                      // IP, CFM, PSR
    
    // Runtime state
    size += sizeof(size_t);      // currentSlot_
    size += 1;                   // bundleValid_
    size += NUM_PREDICATE_REGISTERS; // predicate group snapshot
    size += sizeof(uint64_t);    // interruptVectorBase_
    size += sizeof(size_t);      // pendingInterrupts_ count
    size += pendingInterrupts_.size();  // interrupt data
    
    return size;
}

std::string IA64ISAState::toString() const {
    std::stringstream ss;
    
    ss << "IA-64 CPU State:\n";
    ss << "  IP: 0x" << std::hex << cpuState_.GetIP() << std::dec << "\n";
    ss << "  CFM: 0x" << std::hex << cpuState_.GetCFM() << std::dec << "\n";
    ss << "  RSE: rsc=0x" << std::hex << cpuState_.GetRSC()
       << " bsp=0x" << cpuState_.GetBSP()
       << " bspstore=0x" << cpuState_.GetBSPSTORE()
       << " rnat=0x" << cpuState_.GetRNAT()
       << " pfs=0x" << cpuState_.GetPFS() << std::dec << "\n";
    ss << "  PSR: 0x" << std::hex << cpuState_.GetPSR() << std::dec << "\n";
    
    ss << "  General Registers:\n";
    for (size_t i = 0; i < 8; ++i) {
        ss << "    GR" << i << ": 0x" << std::hex << cpuState_.GetGR(i) << std::dec << "\n";
    }
    
    ss << "  Bundle State:\n";
    ss << "    Slot: " << currentSlot_ << "\n";
    ss << "    Valid: " << (bundleValid_ ? "yes" : "no") << "\n";
    
    ss << "  Interrupts:\n";
    ss << "    Pending: " << pendingInterrupts_.size() << "\n";
    ss << "    Vector Base: 0x" << std::hex << interruptVectorBase_ << std::dec << "\n";
    
    return ss.str();
}

void IA64ISAState::reset() {
    cpuState_.Reset();
    currentBundle_ = Bundle();
    currentSlot_ = 0;
    bundleValid_ = false;
    predicateGroupSnapshot_.fill(false);
    predicateGroupSnapshot_[0] = true;
    pendingInterrupts_.clear();
    interruptVectorBase_ = 0;
}

// ============================================================================
// IA64ISAPlugin Implementation
// ============================================================================

IA64ISAPlugin::IA64ISAPlugin(IDecoder& decoder)
    : decoder_(decoder)
    , state_()
    , syscallDispatcher_(nullptr)
    , profiler_(nullptr)
    , cachedInstruction_()
    , hasCachedInstruction_(false)
    , efiCurrentTpl_(4)
    , lastEfiDescriptorFieldAddress_(0)
    , efiProtocolAttachments_()
    , efiNextSyntheticHandle_(0x42ULL)
    , efiTextOutputCalls_(0)
    , efiTextOutputMirrored_(0)
    , efiTextOutputFramebuffer_(0)
    , efiOpenVolumeCalls_(0)
    , efiSimpleFsProtocolReturns_(0)
    , efiGenericSuccessCalls_(0)
    , efiGenericUnsupportedCalls_(0)
    , efiZeroGuidProtocolCalls_(0)
    , efiHandleProtocolCalls_(0)
    , efiLocateHandleCalls_(0)
    , efiLocateProtocolCalls_(0)
    , efiGetMemoryMapCalls_(0)
    , efiExitBootServicesCalls_(0)
    , efiAllocatePoolCalls_(0)
    , efiAllocatePagesCalls_(0)
    , efiFreePagesCalls_(0)
    , efiFreePoolCalls_(0)
    , efiCopyMemCalls_(0)
    , efiLoadImageCalls_(0)
    , efiStartImageCalls_(0)
    , efiSetMemCalls_(0)
    , efiFileOpenCalls_(0)
    , efiFileReadCalls_(0)
    , efiFileGetInfoCalls_(0)
    , efiFileCloseCalls_(0)
    , efiFileSetPositionCalls_(0)
    , efiFileGetPositionCalls_(0)
    , efiReadKeyStrokeCalls_(0)
    , efiReadKeyStrokeExCalls_(0)
    , efiReadKeyStrokeNotReadyCalls_(0)
    , efiReadKeyStrokeSuccessCalls_(0)
    , efiReadKeyStrokeExNotReadyCalls_(0)
    , efiReadKeyStrokeExSuccessCalls_(0)
    , efiWaitForEventCalls_(0)
    , efiCheckEventCalls_(0)
    , efiFirstSuccessfulFileOpen_(0)
    , efiTotalFileBytesRead_(0)
    , descriptorCallCount_(0)
    , gpSwitchCount_(0)
    , suspiciousGpCount_(0)
    , unknownRegionCallCount_(0)
    , recoveredLoadStoreCount_(0)
    , postSimpleFsTraceBudget_(0)
    , postSimpleFsTraceActive_(false)
    , postSimpleFsProtocolAddress_(0)
    , lastEfiCallName_()
    , lastEfiCallIP_(0)
    , lastDescriptorAddress_(0)
    , lastDescriptorCode_(0)
    , lastDescriptorGp_(0)
    , lastBranchTargets_()
    , recentInstructionSequenceRepeatCount_(0)
    , efiFileHandles_()
    , efiMemoryMap_()
    , efiPageAllocations_()
    , efiPoolAllocations_()
    , efiMemoryMapKey_(1)
    , efiMemoryMapMemorySize_(0)
    , efiMemoryMapInitialized_(false)
    , efiBootImage_()
    , efiBootFat_(nullptr)
    , efiBootImageFromVmManager_(false)
    , efiHandoffLayoutMemorySize_(0)
    , efiHandoffLayoutInitialized_(false)
    , pendingRegisterConfigEntryTarget_(0)
    , pendingRegisterConfigEntryCallsite_(0)
    , pendingRegisterConfigEntryArmed_(false)
    , efiHandoffBoundaryPending_(false)
    , efiHandoffBoundary_()
    , efiHandoffCheckpointConsumed_(false) {
    resetEfiProtocolAttachments();
}

IA64ISAPlugin::IA64ISAPlugin(IDecoder& decoder, 
                             SyscallDispatcher* syscallDispatcher,
                             Profiler* profiler)
    : decoder_(decoder)
    , state_()
    , syscallDispatcher_(syscallDispatcher)
    , profiler_(profiler)
    , cachedInstruction_()
    , hasCachedInstruction_(false)
    , efiCurrentTpl_(4)
    , lastEfiDescriptorFieldAddress_(0)
    , efiProtocolAttachments_()
    , efiNextSyntheticHandle_(0x42ULL)
    , efiTextOutputCalls_(0)
    , efiTextOutputMirrored_(0)
    , efiTextOutputFramebuffer_(0)
    , efiOpenVolumeCalls_(0)
    , efiSimpleFsProtocolReturns_(0)
    , efiGenericSuccessCalls_(0)
    , efiGenericUnsupportedCalls_(0)
    , efiZeroGuidProtocolCalls_(0)
    , efiHandleProtocolCalls_(0)
    , efiLocateHandleCalls_(0)
    , efiLocateProtocolCalls_(0)
    , efiGetMemoryMapCalls_(0)
    , efiExitBootServicesCalls_(0)
    , efiAllocatePoolCalls_(0)
    , efiAllocatePagesCalls_(0)
    , efiFreePagesCalls_(0)
    , efiFreePoolCalls_(0)
    , efiCopyMemCalls_(0)
    , efiLoadImageCalls_(0)
    , efiStartImageCalls_(0)
    , efiSetMemCalls_(0)
    , efiFileOpenCalls_(0)
    , efiFileReadCalls_(0)
    , efiFileGetInfoCalls_(0)
    , efiFileCloseCalls_(0)
    , efiFileSetPositionCalls_(0)
    , efiFileGetPositionCalls_(0)
    , efiReadKeyStrokeCalls_(0)
    , efiReadKeyStrokeExCalls_(0)
    , efiReadKeyStrokeNotReadyCalls_(0)
    , efiReadKeyStrokeSuccessCalls_(0)
    , efiReadKeyStrokeExNotReadyCalls_(0)
    , efiReadKeyStrokeExSuccessCalls_(0)
    , efiWaitForEventCalls_(0)
    , efiCheckEventCalls_(0)
    , efiFirstSuccessfulFileOpen_(0)
    , efiTotalFileBytesRead_(0)
    , descriptorCallCount_(0)
    , gpSwitchCount_(0)
    , suspiciousGpCount_(0)
    , unknownRegionCallCount_(0)
    , recoveredLoadStoreCount_(0)
    , postSimpleFsTraceBudget_(0)
    , postSimpleFsTraceActive_(false)
    , postSimpleFsProtocolAddress_(0)
    , lastEfiCallName_()
    , lastEfiCallIP_(0)
    , lastDescriptorAddress_(0)
    , lastDescriptorCode_(0)
    , lastDescriptorGp_(0)
    , lastBranchTargets_()
    , recentInstructionSequenceRepeatCount_(0)
    , efiFileHandles_()
    , efiMemoryMap_()
    , efiPageAllocations_()
    , efiPoolAllocations_()
    , efiMemoryMapKey_(1)
    , efiMemoryMapMemorySize_(0)
    , efiMemoryMapInitialized_(false)
    , efiBootImage_()
    , efiBootFat_(nullptr)
    , efiBootImageFromVmManager_(false)
    , efiHandoffLayoutMemorySize_(0)
    , efiHandoffLayoutInitialized_(false)
    , pendingRegisterConfigEntryTarget_(0)
    , pendingRegisterConfigEntryCallsite_(0)
    , pendingRegisterConfigEntryArmed_(false)
    , efiHandoffBoundaryPending_(false)
    , efiHandoffBoundary_()
    , efiHandoffCheckpointConsumed_(false) {
    resetEfiProtocolAttachments();
}

void IA64ISAPlugin::setBootImageBackingStore(std::vector<uint8_t> bootImage) {
    efiBootImage_ = std::move(bootImage);
    efiBootImageFromVmManager_ = true;
    efiBootFat_.reset();

    // The backing store is normally published before the first EFI map is
    // built.  If VMManager supplies it after the initial image has already
    // been allocated, keep the live page-allocation bookkeeping intact and
    // overlay the fixed media range in the existing map instead of throwing
    // away the initial image's ownership record.
    if (efiMemoryMapInitialized_ && !efiBootImage_.empty()) {
        const uint64_t alignedSize =
            (static_cast<uint64_t>(efiBootImage_.size()) + EFI_PAGE_SIZE - 1ULL) &
            ~(EFI_PAGE_SIZE - 1ULL);
        const uint64_t pages = alignedSize / EFI_PAGE_SIZE;
        if (pages != 0 &&
            EFI_BOOT_IMAGE_GUEST_BASE <= UINT64_MAX - alignedSize &&
            replaceEfiMemoryMapRange(EFI_BOOT_IMAGE_GUEST_BASE,
                                     pages,
                                     EFI_MEMORY_BOOT_SERVICES_CODE)) {
            ++efiMemoryMapKey_;
        }
        return;
    }

    efiMemoryMapInitialized_ = false;
    efiMemoryMap_.clear();
    efiPageAllocations_.clear();
    efiPoolAllocations_.clear();
    efiMemoryMapKey_ = 1;
}

bool IA64ISAPlugin::loadInitialEfiImage(IMemory& memory,
                                        const std::vector<uint8_t>& image,
                                        InitialEfiImageInfo& result) {
    result = InitialEfiImageInfo{};
    if (image.empty() || !ensureEfiHandoffLayout(memory)) {
        return false;
    }

    guideXOS::PEParser parser;
    try {
        if (!parser.parse(image.data(), image.size()) ||
            !parser.isIA64() || !parser.isEFI()) {
            return false;
        }
    } catch (const std::exception&) {
        return false;
    }

    const guideXOS::PEImageInfo parsedInfo = parser.getImageInfo();
    if (parsedInfo.sizeOfImage == 0 ||
        parsedInfo.sizeOfImage > UINT64_MAX - (EFI_PAGE_SIZE - 1ULL)) {
        return false;
    }
    const uint64_t numberOfPages =
        (static_cast<uint64_t>(parsedInfo.sizeOfImage) + EFI_PAGE_SIZE - 1ULL) /
        EFI_PAGE_SIZE;
    const uint64_t allocationBytes = numberOfPages * EFI_PAGE_SIZE;
    const uint64_t imageBase = allocateEfiImagePages(
        memory, numberOfPages, EFI_MEMORY_LOADER_CODE);
    if (imageBase == 0) {
        return false;
    }

    auto rollback = [&]() {
        releaseEfiImagePages(imageBase, numberOfPages);
        result = InitialEfiImageInfo{};
    };

    std::vector<uint8_t> imageBytes;
    uint64_t loadAddress = imageBase;
    uint64_t entryPoint = 0;
    try {
        if (!parser.loadImage(imageBytes, loadAddress, entryPoint) ||
            imageBytes.empty() || imageBytes.size() > allocationBytes ||
            entryPoint < imageBase ||
            entryPoint >= imageBase + imageBytes.size()) {
            rollback();
            return false;
        }

        std::vector<uint8_t> zero(static_cast<size_t>(allocationBytes), 0);
        memory.Write(imageBase, zero.data(), zero.size());
        memory.Write(imageBase, imageBytes.data(), imageBytes.size());

        auto write64 = [&](uint64_t offset, uint64_t value) {
            return writeGuestU64(memory, EFI_LOADED_IMAGE_PROTOCOL_ADDR + offset, value);
        };
        auto write32 = [&](uint64_t offset, uint32_t value) {
            return writeGuestU32(memory, EFI_LOADED_IMAGE_PROTOCOL_ADDR + offset, value);
        };
        if (!write32(0x00, 0x1000U) ||
            !write64(0x08, 0) ||
            !write64(0x10, EFI_HANDOFF_REGION_BASE) ||
            !write64(0x18, EFI_IMAGE_DEVICE_HANDLE) ||
            !write64(0x20, EFI_LOADED_IMAGE_FILE_PATH_ADDR) ||
            !write32(0x30, 0U) ||
            !write64(0x38, 0) ||
            !write64(0x40, imageBase) ||
            !write64(0x48, static_cast<uint64_t>(imageBytes.size())) ||
            !write32(0x50, EFI_MEMORY_LOADER_CODE) ||
            !write32(0x54, EFI_MEMORY_LOADER_DATA) ||
            !write64(0x58, 0)) {
            rollback();
            return false;
        }

        // Publish the initial image's own device path as part of the same
        // LoadedImage object.  VMManager may refresh this fixed handoff
        // region later while constructing the broader firmware table, but the
        // architectural image load is already coherent if it is used alone.
        static constexpr uint16_t loadedImagePath[] = {
            '\\','E','F','I','\\','B','O','O','T','\\',
            'B','O','O','T','I','A','6','4','.','E','F','I',0
        };
        const uint16_t filePathNodeLength =
            static_cast<uint16_t>(4 + sizeof(loadedImagePath));
        const uint8_t filePathNodeType = 0x04U;
        const uint8_t filePathNodeSubType = 0x04U;
        const uint8_t endNodeType = 0x7FU;
        const uint8_t endNodeSubType = 0xFFU;
        const uint16_t endNodeLength = 0x04U;
        memory.Write(EFI_LOADED_IMAGE_FILE_PATH_ADDR + 0x00,
                     &filePathNodeType, sizeof(filePathNodeType));
        memory.Write(EFI_LOADED_IMAGE_FILE_PATH_ADDR + 0x01,
                     &filePathNodeSubType, sizeof(filePathNodeSubType));
        memory.Write(EFI_LOADED_IMAGE_FILE_PATH_ADDR + 0x02,
                     reinterpret_cast<const uint8_t*>(&filePathNodeLength),
                     sizeof(filePathNodeLength));
        memory.Write(EFI_LOADED_IMAGE_FILE_PATH_ADDR + 0x04,
                     reinterpret_cast<const uint8_t*>(loadedImagePath),
                     sizeof(loadedImagePath));
        const uint64_t filePathEndNode =
            EFI_LOADED_IMAGE_FILE_PATH_ADDR + filePathNodeLength;
        memory.Write(filePathEndNode + 0x00, &endNodeType, sizeof(endNodeType));
        memory.Write(filePathEndNode + 0x01, &endNodeSubType, sizeof(endNodeSubType));
        memory.Write(filePathEndNode + 0x02,
                     reinterpret_cast<const uint8_t*>(&endNodeLength),
                     sizeof(endNodeLength));

        efiLoadedImages_[EFI_IMAGE_HANDLE] = EfiLoadedImage{
            EFI_IMAGE_HANDLE,
            EFI_LOADED_IMAGE_PROTOCOL_ADDR,
            0,
            EFI_IMAGE_DEVICE_HANDLE,
            imageBase,
            static_cast<uint64_t>(imageBytes.size()),
            entryPoint,
            parser.getImageInfo().hasGlobalPointer
                ? parser.getImageInfo().globalPointer : 0,
            EFI_LOADED_IMAGE_FILE_PATH_ADDR};
    } catch (const std::exception&) {
        rollback();
        return false;
    }

    result.preferredImageBase = parsedInfo.imageBase;
    result.imageBase = imageBase;
    result.imageSize = static_cast<uint64_t>(imageBytes.size());
    result.entryPoint = entryPoint;
    result.addressOfEntryPoint = parsedInfo.addressOfEntryPoint;
    result.relocationDirectoryRva = parser.getImageInfo().relocationDirectoryRva;
    result.relocationDirectorySize = parser.getImageInfo().relocationDirectorySize;
    result.relocationBlocksProcessed = parser.getImageInfo().relocationBlocksProcessed;
    result.relocationsApplied = parser.getImageInfo().relocationsApplied;
    result.relocationErrors = parser.getImageInfo().relocationErrors;
    result.relocationTypesEncountered = parser.getImageInfo().relocationTypesEncountered;
    result.globalPointer = parser.getImageInfo().hasGlobalPointer
        ? parser.getImageInfo().globalPointer : 0;
    result.hasGlobalPointer = parser.getImageInfo().hasGlobalPointer;

    std::cout << "[EFI-INITIAL-IMAGE] base=0x" << std::hex << result.imageBase
              << " end=0x" << (result.imageBase + result.imageSize)
              << " preferred=0x" << result.preferredImageBase
              << " pages=0x" << std::dec << numberOfPages
              << " type=" << EFI_MEMORY_LOADER_CODE
              << " entry=0x" << std::hex << result.entryPoint
              << " entryRva=0x" << result.addressOfEntryPoint
              << " relocationDelta=0x"
              << (static_cast<int64_t>(result.imageBase) -
                  static_cast<int64_t>(result.preferredImageBase))
              << " relocations=" << std::dec << result.relocationsApplied
              << " relocationErrors=" << result.relocationErrors
              << std::endl;
    BootStageTrace::Stage(
        80,
        "Initial EFI image allocated",
        "base=" + BootStageTrace::Hex(result.imageBase) +
        " size=" + BootStageTrace::Hex(result.imageSize) +
        " entry=" + BootStageTrace::Hex(result.entryPoint) +
        " entryRva=" + BootStageTrace::Hex(result.addressOfEntryPoint) +
        " relocationDelta=" + BootStageTrace::Hex(
            result.imageBase - result.preferredImageBase) +
        " relocations=" + std::to_string(result.relocationsApplied));
    return true;
}

bool IA64ISAPlugin::reserveEfiMemoryRange(uint64_t physicalStart,
                                          uint64_t size,
                                          uint32_t memoryType) {
    constexpr uint64_t pageSize = EFI_PAGE_SIZE;
    if (size == 0 || physicalStart > UINT64_MAX - size) {
        return false;
    }

    const uint64_t alignedStart = physicalStart & ~(pageSize - 1ULL);
    const uint64_t requestedEnd = physicalStart + size;
    if (requestedEnd > UINT64_MAX - (pageSize - 1ULL)) {
        return false;
    }
    const uint64_t alignedEnd = (requestedEnd + pageSize - 1ULL) & ~(pageSize - 1ULL);
    if (alignedStart >= alignedEnd) {
        return false;
    }

    // Reservations are registered while the firmware layout is being built,
    // before EFI exposes or mutates the first memory map. Refusing a late
    // registration avoids silently invalidating an already-issued MapKey.
    if (efiMemoryMapInitialized_) {
        return false;
    }

    const uint64_t numberOfPages = (alignedEnd - alignedStart) / pageSize;
    for (const EfiMemoryReservation& reservation : efiMemoryReservations_) {
        if (reservation.type == memoryType &&
            reservation.physicalStart == alignedStart &&
            reservation.numberOfPages == numberOfPages) {
            return true;
        }
    }
    efiMemoryReservations_.push_back({memoryType, alignedStart, numberOfPages});
    return true;
}

bool IA64ISAPlugin::enqueueEfiInputKey(uint16_t scanCode,
                                      uint16_t unicodeChar,
                                      uint32_t shiftState,
                                      uint8_t toggleState) {
    if (efiInputQueue_.size() >= kEfiInputQueueCapacity) {
        return false;
    }
    efiInputQueue_.push_back({scanCode, unicodeChar, shiftState, toggleState});
    return true;
}

void IA64ISAPlugin::recordPlacementTelemetry(const CPUState& cpu) {
    const uint64_t destination = cpu.GetGR(45);
    const uint64_t source = cpu.GetGR(46);
    const uint64_t length = cpu.GetGR(47);

    struct LoadSegment {
        uint64_t physicalBase;
        uint64_t physicalEnd;
        uint64_t elfBase;
        int index;
    };
    static constexpr LoadSegment segments[] = {
        {0x04000000ULL, 0x04b48eb0ULL, 0x0010000ULL, 0},
        {0x04b80000ULL, 0x04b83440ULL, 0x0b60000ULL, 1},
        {0x04bc0000ULL, 0x04cbdbc0ULL, 0x0b70000ULL, 2},
    };

    EfiTraceSummary::PlacementEvent event;
    event.step = placementStepCount_;
    event.destination = destination;
    event.source = source;
    event.length = length;
    event.cumulativeFileBackedBytes = placementFileBackedBytes_ + length;
    for (const auto& segment : segments) {
        if (destination >= segment.physicalBase && destination < segment.physicalEnd) {
            event.segmentIndex = segment.index;
            event.elfOffset = segment.elfBase + (destination - segment.physicalBase);
            break;
        }
    }

    placementFileBackedBytes_ = event.cumulativeFileBackedBytes;
    placementEvents_.push_back(event);
    std::cerr << "[IA64-PLACEMENT] step=" << event.step
              << " destination=0x" << std::hex << event.destination
              << " source=0x" << event.source
              << " length=0x" << event.length
              << " cumulative=0x" << event.cumulativeFileBackedBytes;
    if (event.segmentIndex >= 0) {
        std::cerr << " segment=" << std::dec << event.segmentIndex
                  << " elfOffset=0x" << std::hex << event.elfOffset;
    } else {
        std::cerr << " segment=unknown";
    }
    std::cerr << std::dec << std::endl;
}

IA64ISAPlugin::EfiTraceSummary IA64ISAPlugin::getEfiTraceSummary() const {
    EfiTraceSummary summary;
    summary.textOutputCalls = efiTextOutputCalls_;
    summary.openVolumeCalls = efiOpenVolumeCalls_;
    summary.fileOpenCalls = efiFileOpenCalls_;
    summary.fileReadCalls = efiFileReadCalls_;
    summary.fileGetInfoCalls = efiFileGetInfoCalls_;
    summary.fileCloseCalls = efiFileCloseCalls_;
    summary.fileGetPositionCalls = efiFileGetPositionCalls_;
    summary.fileSetPositionCalls = efiFileSetPositionCalls_;
    summary.getMemoryMapCalls = efiGetMemoryMapCalls_;
    summary.allocatePoolCalls = efiAllocatePoolCalls_;
    summary.freePoolCalls = efiFreePoolCalls_;
    summary.allocatePagesCalls = efiAllocatePagesCalls_;
    summary.freePagesCalls = efiFreePagesCalls_;
    summary.loadImageCalls = efiLoadImageCalls_;
    summary.startImageCalls = efiStartImageCalls_;
    summary.exitBootServicesCalls = efiExitBootServicesCalls_;
    summary.readKeyStrokeCalls = efiReadKeyStrokeCalls_;
    summary.readKeyStrokeNotReadyCalls = efiReadKeyStrokeNotReadyCalls_;
    summary.readKeyStrokeSuccessCalls = efiReadKeyStrokeSuccessCalls_;
    summary.waitForEventCalls = efiWaitForEventCalls_;
    summary.checkEventCalls = efiCheckEventCalls_;
    summary.totalFileBytesRead = efiTotalFileBytesRead_;
    summary.memoryMapKey = efiMemoryMapKey_;
    for (const auto& [handleAddress, handle] : efiFileHandles_) {
        (void)handleAddress;
        if (!handle.isDirectory) {
            summary.openFilePaths.push_back(handle.path);
            summary.openFilePositions.push_back(handle.position);
            summary.openFileSizes.push_back(handle.data.size());
        }
    }
    summary.placementEvents = placementEvents_;
    return summary;
}

bool IA64ISAPlugin::ensureEfiHandoffLayout(IMemory& memory) {
    const uint64_t memorySize = static_cast<uint64_t>(memory.GetTotalSize());
    if (efiHandoffLayoutInitialized_ && memorySize == efiHandoffLayoutMemorySize_) {
        return true;
    }

    if (memorySize == 0) {
        resetEfiHandoffLayoutGlobals();
        resetEfiProtocolAttachments();
        efiHandoffLayoutMemorySize_ = 0;
        efiHandoffLayoutInitialized_ = true;
        efiMemoryMapInitialized_ = false;
        efiPoolAllocations_.clear();
        return true;
    }

    EfiHandoffLayout layout{};
    if (!tryComputeEfiHandoffLayout(memorySize, layout)) {
        resetEfiHandoffLayoutGlobals();
        resetEfiProtocolAttachments();
        efiHandoffLayoutMemorySize_ = memorySize;
        efiHandoffLayoutInitialized_ = true;
        efiMemoryMapInitialized_ = false;
        efiPoolAllocations_.clear();
        std::cerr << "[EFI-MILESTONE] Unable to place IA-64 EFI handoff region safely; "
                  << "falling back to default fixed layout"
                  << " guestMemorySize=0x" << std::hex << memorySize
                  << " requestedRegionSpan=0x" << kEfiHandoffRegionSpan
                  << " defaultBase=0x" << EFI_DEFAULT_HANDOFF_REGION_BASE
                  << std::dec << std::endl;
        return true;
    }

    applyEfiHandoffLayoutBase(layout.base);
    resetEfiProtocolAttachments();
    efiHandoffLayoutMemorySize_ = memorySize;
    efiHandoffLayoutInitialized_ = true;
    efiMemoryMapInitialized_ = false;
    std::cout << "[EFI-MILESTONE] IA-64 EFI handoff layout configured"
              << " guestMemorySize=0x" << std::hex << memorySize
              << " base=0x" << EFI_HANDOFF_REGION_BASE
              << " end=0x" << EFI_HANDOFF_REGION_END
              << " loadedImage=0x" << EFI_LOADED_IMAGE_PROTOCOL_ADDR
              << " filePath=0x" << EFI_LOADED_IMAGE_FILE_PATH_ADDR
              << std::dec << std::endl;
    return true;
}

void IA64ISAPlugin::resetEfiProtocolAttachments() {
    efiProtocolAttachments_.clear();
    efiLoadedImages_.clear();
    efiProtocolAttachments_.push_back({
        EFI_IMAGE_HANDLE, EFI_LOADED_IMAGE_PROTOCOL_GUID, EFI_LOADED_IMAGE_PROTOCOL_ADDR});
    efiProtocolAttachments_.push_back({
        EFI_IMAGE_DEVICE_HANDLE, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR});
    efiProtocolAttachments_.push_back({
        EFI_CONSOLE_INPUT_HANDLE, EFI_SIMPLE_TEXT_INPUT_PROTOCOL_GUID,
        EFI_SIMPLE_TEXT_INPUT_PROTOCOL_ADDR});
    efiProtocolAttachments_.push_back({
        EFI_CONSOLE_INPUT_HANDLE, EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_GUID,
        EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_ADDR});
    efiNextSyntheticHandle_ = 0x42ULL;
}

void IA64ISAPlugin::reset() {
    state_.reset();
    interruptInService_ = false;
    inServiceVector_ = IA64_SPURIOUS_INT_VECTOR;
    timerCompareLatched_ = false;
    intervalTimerConfigured_ = false;
    interruptTelemetry_ = IA64InterruptTelemetry();
    lastInterruptTransactionValid_ = false;
    hasCachedInstruction_ = false;
    recentInstructions_.clear();
    recentTrackedRegisterWrites_.clear();
    lastTrackedRegisterWrites_.clear();
    recentInstructionSequenceRepeatCount_ = 0;
    pluginStepOrdinal_ = 0;
    handoffInstructionTraceTarget_ = 0;
    handoffInstructionTraceRemaining_ = 0;
    handoffInstructionTraceActive_ = false;
    placementStepCount_ = 0;
    placementFileBackedBytes_ = 0;
    placementEvents_.clear();
    resetEfiHandoffLayoutGlobals();
    efiCurrentTpl_ = 4;
    lastEfiDescriptorFieldAddress_ = 0;
    resetEfiProtocolAttachments();
    efiTextOutputCalls_ = 0;
    efiTextOutputMirrored_ = 0;
    efiTextOutputFramebuffer_ = 0;
    efiOpenVolumeCalls_ = 0;
    efiSimpleFsProtocolReturns_ = 0;
    efiGenericSuccessCalls_ = 0;
    efiGenericUnsupportedCalls_ = 0;
    efiZeroGuidProtocolCalls_ = 0;
    efiHandleProtocolCalls_ = 0;
    efiLocateHandleCalls_ = 0;
    efiLocateProtocolCalls_ = 0;
    efiGetMemoryMapCalls_ = 0;
    efiExitBootServicesCalls_ = 0;
    efiAllocatePoolCalls_ = 0;
    efiAllocatePagesCalls_ = 0;
    efiFreePagesCalls_ = 0;
    efiFreePoolCalls_ = 0;
    efiCopyMemCalls_ = 0;
    efiLoadImageCalls_ = 0;
    efiStartImageCalls_ = 0;
    efiSetMemCalls_ = 0;
    efiFileOpenCalls_ = 0;
    efiFileReadCalls_ = 0;
    efiFileGetInfoCalls_ = 0;
    efiFileCloseCalls_ = 0;
    efiFileSetPositionCalls_ = 0;
    efiFileGetPositionCalls_ = 0;
    efiReadKeyStrokeCalls_ = 0;
    efiReadKeyStrokeExCalls_ = 0;
    efiReadKeyStrokeNotReadyCalls_ = 0;
    efiReadKeyStrokeSuccessCalls_ = 0;
    efiReadKeyStrokeExNotReadyCalls_ = 0;
    efiReadKeyStrokeExSuccessCalls_ = 0;
    efiWaitForEventCalls_ = 0;
    efiCheckEventCalls_ = 0;
    efiFirstSuccessfulFileOpen_ = 0;
    efiTotalFileBytesRead_ = 0;
    descriptorCallCount_ = 0;
    gpSwitchCount_ = 0;
    suspiciousGpCount_ = 0;
    unknownRegionCallCount_ = 0;
    recoveredLoadStoreCount_ = 0;
    postSimpleFsTraceBudget_ = 0;
    postSimpleFsTraceActive_ = false;
    postSimpleFsProtocolAddress_ = 0;
    lastEfiCallName_.clear();
    lastEfiCallIP_ = 0;
    lastDescriptorAddress_ = 0;
    lastDescriptorCode_ = 0;
    lastDescriptorGp_ = 0;
    lastBranchTargets_.clear();
    recentInstructionSequenceRepeatCount_ = 0;
    efiFileHandles_.clear();
    efiFileReadTrace_.clear();
    efiInputQueue_.clear();
    efiMemoryMap_.clear();
    efiMemoryReservations_.clear();
    efiPageAllocations_.clear();
    efiPoolAllocations_.clear();
    efiMemoryMapKey_ = 1;
    efiMemoryMapMemorySize_ = 0;
    efiMemoryMapInitialized_ = false;
    efiBootImage_.clear();
    efiBootFat_.reset();
    efiBootImageFromVmManager_ = false;
    efiHandoffLayoutMemorySize_ = 0;
    efiHandoffLayoutInitialized_ = false;
    pendingRegisterConfigEntryTarget_ = 0;
    pendingRegisterConfigEntryCallsite_ = 0;
    pendingRegisterConfigEntryArmed_ = false;
    efiHandoffBoundaryPending_ = false;
    efiHandoffBoundary_ = EfiHandoffCheckpointBoundary();
    efiHandoffCheckpointConsumed_ = false;
}

ISADecodeResult IA64ISAPlugin::decode(IMemory& memory) {
    ISADecodeResult result;
    
    try {
        // Fetch bundle if needed
        if (!state_.bundleValid_ || state_.currentSlot_ >= state_.currentBundle_.instructions.size()) {
            fetchBundle(memory);
            // RFI invalidates the cached bundle but restores IPSR.RI into the
            // execution cursor. Preserve a valid nonzero restart slot across
            // that refetch; only normalize an exhausted/out-of-range cursor.
            if (state_.currentSlot_ >= state_.currentBundle_.instructions.size()) {
                state_.currentSlot_ = 0;
            }
        }
        
        // Check if we have instructions
        if (state_.currentBundle_.instructions.empty()) {
            result.valid = false;
            result.instructionAddress = state_.getCPUState().GetIP();
            result.instructionLength = 0;
            result.disassembly = "<invalid bundle>";
            result.internalData = nullptr;
            return result;
        }
        
        // Get current instruction from bundle
        const InstructionEx& instr = state_.currentBundle_.instructions[state_.currentSlot_];
        
        // Cache the instruction for execute()
        cachedInstruction_ = instr;
        hasCachedInstruction_ = true;
        
        // Fill in result
        result.valid = true;
        result.instructionAddress = state_.getCPUState().GetIP();
        result.instructionLength = 16;  // IA-64 bundles are 16 bytes (we advance by bundle)
        if (shouldEmitInstructionTrace() || isProfilingEnabled()) {
            result.disassembly = instr.GetDisassembly();
        }
        result.internalData = &cachedInstruction_;
        if (BootStageTrace::StageNeeded(110)) {
            std::ostringstream ctx;
            ctx << "ip=" << BootStageTrace::Hex(result.instructionAddress)
                << " slot=" << state_.currentSlot_
                << " type=" << static_cast<int>(instr.GetType())
                << " raw=" << BootStageTrace::Hex(instr.GetRawBits())
                << " disasm=\"" << result.disassembly << "\" "
                << cpuSummary(state_.getCPUState());
            BootStageTrace::Stage(110, "First instruction decoded", ctx.str());
        }
        
    } catch (const std::exception& e) {
        result.valid = false;
        result.instructionAddress = state_.getCPUState().GetIP();
        result.instructionLength = 0;
        result.disassembly = std::string("<decode error: ") + e.what() + ">";
        result.internalData = nullptr;
        BootStageTrace::EventOnce(
            "FIRST_FAULT_TRAP",
            "kind=decode ip=" + BootStageTrace::Hex(result.instructionAddress) +
            " reason=\"" + std::string(e.what()) + "\" " + cpuSummary(state_.getCPUState()));
    }
    
    return result;
}

size_t IA64ISAPlugin::getInstructionLength(IMemory& memory, uint64_t address) {
    // IA-64 bundles are always 16 bytes (128 bits)
    // Individual instructions within bundles are 41 bits each
    // For this interface, we return the bundle size
    return 16;
}

ISAExecutionResult IA64ISAPlugin::execute(IMemory& memory, const ISADecodeResult& decodeResult) {
    if (!decodeResult.valid) {
        return ISAExecutionResult::EXCEPTION;
    }
    
    if (!hasCachedInstruction_) {
        std::cerr << "Warning: execute() called without prior decode()\n";
        return ISAExecutionResult::EXCEPTION;
    }

    const uint64_t instructionPsrBefore = state_.getCPUState().GetPSR();
    const uint64_t instructionBundleIP =
        canonicalizeKernelInstructionPointer(decodeResult.instructionAddress) & ~0xFULL;
    const auto recordSuccessfulInstructionAddress = [&]() {
        // IIPA records the last successful bundle when PSR.ic was set before
        // execution. It is an architectural control register and is already
        // covered by CPUState checkpoint serialization.
        if ((instructionPsrBefore & IA64_PSR_IC) != 0) {
            state_.getCPUState().SetCR(IA64_CR_IIPA, instructionBundleIP);
        }
    };

    const bool instructionTrace = shouldEmitInstructionTrace();
    if (shouldEmitPlacementTelemetry()) {
        ++placementStepCount_;
        const uint64_t callSite = decodeResult.instructionAddress +
                                  static_cast<uint64_t>(state_.currentSlot_) * 6ULL;
        if (callSite == 0x23fbcULL) {
            recordPlacementTelemetry(state_.getCPUState());
        }
    }

    try {
        // Profile instruction execution
        if (isProfilingEnabled()) {
            profiler_->recordInstructionExecution(
                decodeResult.instructionAddress, 
                decodeResult.disassembly
            );
        }
        
        if (g_countedLoopTrace.active &&
            (decodeResult.instructionAddress < g_countedLoopTrace.start ||
             decodeResult.instructionAddress > g_countedLoopTrace.end)) {
            finishCountedLoopTraceIfActive();
        }

        const bool suppressCountedLoopTrace =
            g_countedLoopTrace.active &&
            decodeResult.instructionAddress >= g_countedLoopTrace.start &&
            decodeResult.instructionAddress <= g_countedLoopTrace.end &&
            state_.getCPUState().GetAR(65) > 1;

        if (instructionTrace) {
            if (suppressCountedLoopTrace) {
                ++g_countedLoopTrace.suppressed;
            } else {
                std::cout << "[IP=0x" << std::hex << decodeResult.instructionAddress << std::dec
                          << ", Slot=" << state_.currentSlot_ << "] "
                          << decodeResult.disassembly << std::endl;
            }
        }

        if (instructionTrace && decodeResult.instructionAddress == 0x36CC0ULL) {
            const uint8_t templateField = static_cast<uint8_t>(state_.currentBundle_.templateType);
            std::cout << "[IA64-BUNDLE] ip=" << formatHex(decodeResult.instructionAddress)
                      << " template=" << formatHex(static_cast<uint64_t>(templateField))
                      << std::endl;
            for (size_t i = 0; i < state_.currentBundle_.instructions.size(); ++i) {
                const InstructionEx& bundleInstr = state_.currentBundle_.instructions[i];
                std::cout << "[IA64-BUNDLE] slot=" << i
                          << " raw=" << formatHex(bundleInstr.GetRawBits())
                          << " type=" << static_cast<int>(bundleInstr.GetType())
                          << " disasm=" << bundleInstr.GetDisassembly()
                          << std::endl;
            }
        }
        const bool tracePostSimpleFsPath =
            shouldEmitBootPathTrace() &&
            ((decodeResult.instructionAddress >= 0x1D40ULL &&
              decodeResult.instructionAddress <= 0x1F80ULL) ||
             (decodeResult.instructionAddress >= 0x33C80ULL &&
              decodeResult.instructionAddress <= 0x34D90ULL) ||
             (postSimpleFsTraceActive_ && postSimpleFsTraceBudget_ > 0));
        if (tracePostSimpleFsPath) {
            const CPUState& cpu = state_.getCPUState();
            const uint8_t tracePredicate = cachedInstruction_.GetPredicate();
            const bool traceLivePredicate =
                (tracePredicate == 0) || cpu.GetPR(tracePredicate);
            const uint64_t traceBranchTargetValue = cachedInstruction_.HasBranchTarget()
                ? cachedInstruction_.GetBranchTarget()
                : 0;
            const uint64_t traceBranchRegisterValue = isBranchRegisterTargetInstruction(cachedInstruction_.GetType())
                ? cpu.GetBR(cachedInstruction_.GetSrc1())
                : 0;
            const bool traceBranchInstruction =
                cachedInstruction_.GetType() == InstructionType::BR_COND ||
                cachedInstruction_.GetType() == InstructionType::BR_CALL ||
                cachedInstruction_.GetType() == InstructionType::BR_RET ||
                cachedInstruction_.GetType() == InstructionType::BR_CLOOP;
            const bool traceBranchWouldTake =
                (cachedInstruction_.GetType() == InstructionType::BR_COND ||
                 cachedInstruction_.GetType() == InstructionType::BR_CALL ||
                 cachedInstruction_.GetType() == InstructionType::BR_RET) ?
                    traceLivePredicate :
                (cachedInstruction_.GetType() == InstructionType::BR_CLOOP ?
                    (traceLivePredicate && cpu.GetAR(65) != 0) :
                    false);
            auto appendRegisterTag = [&](std::ostream& trace, uint64_t value) {
                if (value == EFI_LOADED_IMAGE_PROTOCOL_ADDR) {
                    trace << " [LoadedImage]";
                } else if (value == EFI_LOADED_IMAGE_FILE_PATH_ADDR) {
                    trace << " [LoadedImage.FilePath]";
                } else if (value == EFI_LOADED_IMAGE_LOAD_OPTIONS_ADDR) {
                    trace << " [LoadedImage.LoadOptions]";
                } else if (value == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR) {
                    trace << " [SimpleFileSystem]";
                } else if (value == EFI_ROOT_FILE_PROTOCOL_ADDR) {
                    trace << " [RootFileProtocol]";
                } else if (value == EFI_OPEN_VOLUME_STUB_DESC_ADDR) {
                    trace << " [OpenVolumeDescriptor]";
                }
            };
            auto emitBootOpenContinuationSnapshot = [&]() {
                std::ostringstream snapshot;
                snapshot << "ip=0x" << std::hex << decodeResult.instructionAddress
                         << " slot=" << std::dec << state_.currentSlot_
                         << " disasm=\"" << decodeResult.disassembly << "\""
                         << " r8=0x" << std::hex << cpu.GetGR(8)
                         << " gp(r1)=0x" << cpu.GetGR(1)
                         << " sp=0x" << cpu.GetGR(12)
                         << " b0=0x" << cpu.GetBR(0)
                         << " predicates=" << predicateWindowSummary(cpu)
                         << " r32-r39=" << generalRegisterWindowSummary(cpu, 32, 8)
                         << " outparam[0x1ff93010]="
                         << readHexBytesPreview(memory, 0x1FF93010ULL, 0x10ULL)
                         << " simpleFs[0x1fdb1000]="
                         << readHexBytesPreview(memory, 0x1FDB1000ULL, 0x10ULL)
                         << " simpleFsOpenVolumeField[0x1fdb1008]="
                         << readHexBytesPreview(memory, 0x1FDB1008ULL, 0x8ULL)
                         << " openVolumeTarget[0x1fdb0cc0]="
                         << readHexBytesPreview(memory, 0x1FDB0CC0ULL, 0x10ULL)
                         << " symbolicOutparam=" << readHexBytesPreview(memory, EFI_POST_SIMPLEFS_OUT_WATCH_ADDR, 0x10ULL)
                         << " symbolicSimpleFs=" << readHexBytesPreview(memory, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 0x10ULL)
                         << " symbolicOpenVolumeDescriptor=" << readHexBytesPreview(memory, EFI_OPEN_VOLUME_STUB_DESC_ADDR, 0x10ULL);
                std::cout << "[EFI-POST-SIMPLEFS-ENTRY] " << snapshot.str() << std::endl;
                BootStageTrace::Event("EFI_POST_SIMPLEFS_ENTRY", snapshot.str());
            };
            std::cout << "[EFI-POST-SIMPLEFS] pre ip=0x" << std::hex
                      << decodeResult.instructionAddress
                      << " slot=" << std::dec << state_.currentSlot_
                      << " disasm=\"" << decodeResult.disassembly << "\""
                      << " windowActive=" << (postSimpleFsTraceActive_ ? "true" : "false")
                      << " windowRemaining=" << postSimpleFsTraceBudget_
                      << " pred=p" << static_cast<int>(tracePredicate)
                      << " livePred=" << (traceLivePredicate ? "true" : "false")
                      << " branchInstruction=" << (traceBranchInstruction ? "true" : "false")
                      << " branchWouldTake=" << (traceBranchWouldTake ? "true" : "false")
                      << " branchTargetHint=" << BootStageTrace::Hex(traceBranchTargetValue)
                      << " sp=" << BootStageTrace::Hex(cpu.GetGR(12))
                      << " r15=" << BootStageTrace::Hex(cpu.GetGR(15))
                      << " p0=" << cpu.GetPR(0)
                      << " p1=" << cpu.GetPR(1)
                      << " p2=" << cpu.GetPR(2)
                      << " p3=" << cpu.GetPR(3)
                      << " p4=" << cpu.GetPR(4)
                      << " p5=" << cpu.GetPR(5)
                      << " p6=" << cpu.GetPR(6)
                      << " p7=" << cpu.GetPR(7)
                      << std::hex
                      << " r1=0x" << cpu.GetGR(1)
                      << " r8=0x" << cpu.GetGR(8)
                      << " r16=0x" << cpu.GetGR(16)
                      << " r17=0x" << cpu.GetGR(17)
                      << " r18=0x" << cpu.GetGR(18)
                      << " r20=0x" << cpu.GetGR(20)
                      << " r32=0x" << cpu.GetGR(32)
                      << " r33=0x" << cpu.GetGR(33)
                      << " r34=0x" << cpu.GetGR(34)
                      << " r35=0x" << cpu.GetGR(35)
                      << " r36=0x" << cpu.GetGR(36)
                      << " r37=0x" << cpu.GetGR(37)
                      << " r38=0x" << cpu.GetGR(38)
                      << " r39=0x" << cpu.GetGR(39)
                      << " outparam[0x1ff93010]=" << readHexBytesPreview(memory, 0x1FF93010ULL, 0x10ULL)
                      << " simpleFs[0x1fdb1000]=" << readHexBytesPreview(memory, 0x1FDB1000ULL, 0x10ULL)
                      << " simpleFsOpenVolumeField[0x1fdb1008]=" << readHexBytesPreview(memory, 0x1FDB1008ULL, 0x8ULL)
                      << " openVolumeTarget[0x1fdb0cc0]=" << readHexBytesPreview(memory, 0x1FDB0CC0ULL, 0x10ULL)
                      << " branchRegisterValue=" << BootStageTrace::Hex(traceBranchRegisterValue)
                      << " stackAtSp=" << readHexBytesPreview(memory, cpu.GetGR(12), 32)
                      << " stackAtR16=" << readHexBytesPreview(memory, cpu.GetGR(16), 32)
                      << " simpleFsOutWatch=" << readHexBytesPreview(memory, EFI_POST_SIMPLEFS_OUT_WATCH_ADDR, 16)
                      << " r61=0x" << cpu.GetGR(61)
                      << " b0=0x" << cpu.GetBR(0)
                      << " r32Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(32));
            std::cout << " r33Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(33));
            std::cout << " r34Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(34));
            std::cout << " r35Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(35));
            std::cout << " r36Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(36));
            std::cout << " r37Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(37));
            std::cout << " r38Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(38));
            std::cout << " r39Tag=";
            appendRegisterTag(std::cout, cpu.GetGR(39));
            std::cout
                      << " mem[r16]=" << readHexBytesPreview(memory, cpu.GetGR(16), 8)
                      << " mem[r32]=" << readHexBytesPreview(memory, cpu.GetGR(32), 16)
                      << " mem[r36]=" << readHexBytesPreview(memory, cpu.GetGR(36), 16)
                      << " mem[r38]=" << readHexBytesPreview(memory, cpu.GetGR(38), 8)
                      << " simpleFs=" << describeEfiHandoffAccessMeaning(
                             postSimpleFsProtocolAddress_, 0x10ULL, memory)
                      << " simpleFsBytes=" << readHexBytesPreview(
                             memory, postSimpleFsProtocolAddress_, 0x10)
                      << " simpleFsOpenVolumeBytes=" << readHexBytesPreview(
                             memory, postSimpleFsProtocolAddress_ + 0x8ULL, 8)
                      << " lastEfiCall=\"" << lastEfiCallName_ << "\""
                      << " lastEfiIP=0x" << lastEfiCallIP_
                      << std::dec << std::endl;
            if (decodeResult.instructionAddress == 0x1D40ULL) {
                if (!postSimpleFsTraceActive_ || postSimpleFsTraceBudget_ < 200) {
                    postSimpleFsTraceActive_ = true;
                    postSimpleFsTraceBudget_ = 200;
                    postSimpleFsProtocolAddress_ = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR;
                }
                emitBootOpenContinuationSnapshot();
            }
        }

        const bool traceRtSetMemPath =
            shouldEmitBootPathTrace() &&
            decodeResult.instructionAddress >= 0x34840ULL &&
            decodeResult.instructionAddress <= 0x34890ULL;
        if (traceRtSetMemPath) {
            static bool rtSetMemEntryLogged = false;
            if (!rtSetMemEntryLogged) {
                rtSetMemEntryLogged = true;
                const CPUState& cpu = state_.getCPUState();
                const uint64_t destination = cpu.GetGR(32);
                const uint64_t length = cpu.GetGR(33);
                const size_t previewLength =
                    static_cast<size_t>(std::min<uint64_t>(length, 16ULL));
                std::ostringstream trace;
                trace << "entryIP=" << BootStageTrace::Hex(decodeResult.instructionAddress)
                      << " slot=" << state_.currentSlot_
                      << " firstLoopIP=0x34880"
                      << " disasm=\"" << decodeResult.disassembly << "\""
                      << " dest=" << BootStageTrace::Hex(destination)
                      << " length=" << BootStageTrace::Hex(length)
                      << " fill=0x00"
                      << " range={" << describeGuestRangeAccess(memory, destination, length) << "}"
                      << " previewBefore=" << readHexBytesPreview(memory, destination, previewLength);
                std::cout << "[EFI-RTSETMEM] " << trace.str() << std::endl;
                BootStageTrace::EventOnce("EFI_RTSETMEM_ENTRY", trace.str());
            }
        }

        const bool traceBootLoopPath =
            (decodeResult.instructionAddress >= 0x36D60ULL &&
             decodeResult.instructionAddress <= 0x36ED0ULL);
        static bool bootLoopScanActive = false;
        static uint64_t bootLoopScanLastIP = 0;
        static size_t bootLoopScanLastSlot = 0;
        if (traceBootLoopPath) {
            const CPUState& cpu = state_.getCPUState();
            const uint8_t tracePredicate = cachedInstruction_.GetPredicate();
            const bool traceLivePredicate =
                (tracePredicate == 0) || cpu.GetPR(tracePredicate);
            std::ostringstream ctx;
            ctx << "ip=0x" << std::hex << decodeResult.instructionAddress
                << " slot=" << std::dec << state_.currentSlot_
                << " pred=p" << static_cast<int>(tracePredicate)
                << " livePred=" << (traceLivePredicate ? "true" : "false")
                << " p6=" << cpu.GetPR(6)
                << " p7=" << cpu.GetPR(7)
                << std::hex
                << " r19=0x" << cpu.GetGR(19)
                << " r20=0x" << cpu.GetGR(20)
                << " r21=0x" << cpu.GetGR(21)
                << " r22=0x" << cpu.GetGR(22)
                << " r23=0x" << cpu.GetGR(23)
                << " r24=0x" << cpu.GetGR(24)
                << " r25=0x" << cpu.GetGR(25)
                << " r33=0x" << cpu.GetGR(33)
                << " b0=0x" << cpu.GetBR(0)
                << " lastEfiCall=\"" << lastEfiCallName_ << "\""
                << " lastEfiIP=0x" << lastEfiCallIP_;
            if (!bootLoopScanActive) {
                bootLoopScanActive = true;
                std::ostringstream begin;
                begin << "startIP=" << BootStageTrace::Hex(decodeResult.instructionAddress)
                      << " slot=" << state_.currentSlot_
                      << " pred=p" << static_cast<int>(tracePredicate)
                      << " livePred=" << (traceLivePredicate ? "true" : "false")
                      << " r19=0x" << std::hex << cpu.GetGR(19)
                      << " r20=0x" << cpu.GetGR(20)
                      << " r21=0x" << cpu.GetGR(21)
                      << " r22=0x" << cpu.GetGR(22)
                      << " r23=0x" << cpu.GetGR(23)
                      << " r24=0x" << cpu.GetGR(24)
                      << " r25=0x" << cpu.GetGR(25)
                      << " r33=0x" << cpu.GetGR(33)
                      << " b0=0x" << cpu.GetBR(0)
                      << " lastEfiCall=\"" << lastEfiCallName_ << "\""
                      << " lastEfiIP=0x" << lastEfiCallIP_;
                BootStageTrace::Event("EFI_DYNAMIC_SCAN_BEGIN", begin.str());
            }
            bootLoopScanLastIP = decodeResult.instructionAddress;
            bootLoopScanLastSlot = state_.currentSlot_;
            BootStageTrace::EventOnce("EFI_DYNAMIC_SCAN_HOT_PATH", ctx.str());
        } else if (bootLoopScanActive) {
            bootLoopScanActive = false;
            std::ostringstream end;
            end << "endIP=" << BootStageTrace::Hex(bootLoopScanLastIP)
                << " endSlot=" << bootLoopScanLastSlot
                << " nextIP=" << BootStageTrace::Hex(decodeResult.instructionAddress)
                << " nextSlot=" << state_.currentSlot_;
            BootStageTrace::Event("EFI_DYNAMIC_SCAN_END", end.str());
        }

        if (cachedInstruction_.GetType() == InstructionType::UNKNOWN) {
            const std::string unknownSlot = FormatIA64UnknownSlot(
                decodeResult.instructionAddress,
                state_.currentSlot_,
                state_.currentBundle_.templateType,
                cachedInstruction_.GetUnit(),
                cachedInstruction_.GetRawBits(),
                false);
            BootStageTrace::EventOnce("FIRST_UNIMPLEMENTED_INSTRUCTION", unknownSlot);
            std::cerr << unknownSlot << std::endl;
            hasCachedInstruction_ = false;
            return ISAExecutionResult::EXCEPTION;
        }
        
        if (cachedInstruction_.GetType() == InstructionType::BREAK) {
            CPUState& cpu = state_.getCPUState();
            const uint8_t predicate = cachedInstruction_.GetPredicate();
            const bool predicateTrue = predicate == 0 ||
                state_.predicateGroupSnapshot_[predicate];
            if (predicateTrue) {
                // PSR.ic controls interruption-resource collection, not
                // whether the Break Instruction fault is taken.
                const uint64_t immediate = cachedInstruction_.HasImmediate()
                    ? cachedInstruction_.GetImmediate()
                    : 0;
                if (cachedInstruction_.GetUnit() == UnitType::I_UNIT &&
                    immediate == 0x100000) {
                    std::ostringstream decodeTrace;
                    decodeTrace << "ip=" << BootStageTrace::Hex(decodeResult.instructionAddress)
                                << " template=" << static_cast<unsigned>(
                                       state_.currentBundle_.templateType)
                                << " bundle=" << readHexBytesPreview(
                                       memory, decodeResult.instructionAddress, 16)
                                << " slot=" << state_.currentSlot_
                                << " unit=I"
                                << " raw41=" << BootStageTrace::Hex(
                                       cachedInstruction_.GetRawBits())
                                << " predicate=p" << static_cast<unsigned>(predicate)
                                << " predicate_true=" << (predicateTrue ? 1 : 0)
                                << " decoded_immediate=" << BootStageTrace::Hex(immediate);
                    BootStageTrace::EventOnce(
                        "IA64_BREAK_INSTRUCTION_DECODE", decodeTrace.str());
                }
                // Keep the optional host syscall compatibility hook distinct
                // from guest I-unit break.i.  I19 is always delivered through
                // the guest Break Instruction vector, including Linux's
                // break.i 0x100000.  The legacy host hook is limited to an
                // explicit dispatcher attached to the X-unit compatibility
                // form; it is not architectural exception delivery.
                if (immediate == 0x100000 &&
                    cachedInstruction_.GetUnit() == UnitType::X_UNIT &&
                    (cpu.GetPSR() & IA64_PSR_IC) != 0 &&
                    syscallDispatcher_ != nullptr) {
                    syscallDispatcher_->DispatchSyscall(cpu, memory);
                    recordSuccessfulInstructionAddress();

                    // System calls use the established direct dispatch path.
                    state_.currentSlot_++;
                    if (state_.currentSlot_ >= state_.currentBundle_.instructions.size()) {
                        cpu.SetIP(cpu.GetIP() + 16);
                        state_.bundleValid_ = false;
                    }
                    hasCachedInstruction_ = false;
                    return ISAExecutionResult::SYSCALL;
                }

                enterBreakInstructionFault(immediate);
                return ISAExecutionResult::CONTINUE;
            }
        }

        if (cachedInstruction_.GetType() == InstructionType::RFI) {
            CPUState& cpu = state_.getCPUState();
            const uint64_t interruptedIP = cpu.GetIP();
            const uint64_t restoredIP = cpu.GetCR(19);
            const uint64_t restoredPSR = cpu.GetCR(16);
            if (executeInstruction(memory, cachedInstruction_, true)) {
                hasCachedInstruction_ = false;
                return ISAExecutionResult::CONTINUE;
            }
            recordSuccessfulInstructionAddress();
            const uint64_t normalizedIP = normalizeRfiEntryIP(cpu.GetIP());
            const size_t restoredSlot = static_cast<size_t>((restoredPSR >> 41) & 0x3ULL);
            cpu.SetIP(normalizedIP);
            state_.currentSlot_ = restoredSlot;
            state_.bundleValid_ = false;
            capturePredicateGroupSnapshot();
            std::ostringstream rfiTrace;
            rfiTrace << "callerIP=" << BootStageTrace::Hex(interruptedIP)
                     << " rawIIP=" << BootStageTrace::Hex(restoredIP)
                     << " normalizedIP=" << BootStageTrace::Hex(normalizedIP)
                     << " restoredPSR=" << BootStageTrace::Hex(restoredPSR)
                     << " restoredSlot=" << restoredSlot
                     << " cfm=" << BootStageTrace::Hex(cpu.GetCFM());
            BootStageTrace::Event("IA64_RFI", rfiTrace.str());
            hasCachedInstruction_ = false;
            return ISAExecutionResult::CONTINUE;
        }
        
        // Check for branch instructions
        bool isBranch = false;
        bool handledFirmwareCallStub = false;
        bool moduloLoopStateExecuted = false;
        ModuloLoopResult moduloLoopResult{};
        uint64_t branchTarget = 0;
        const uint64_t gpBeforeBranch = state_.getCPUState().GetGR(1);
        const bool gpNatBeforeBranch = state_.getCPUState().GetGRNaT(1);
        const uint64_t r8BeforeBranch = state_.getCPUState().GetGR(8);
        const uint64_t r38BeforeBranch = state_.getCPUState().GetGR(38);
        const bool traceHandoffBranchRegisters =
            configuredBranchTraceTarget() != 0 &&
            (cachedInstruction_.GetType() == InstructionType::BR_CALL ||
             cachedInstruction_.GetType() == InstructionType::BR_RET);
        constexpr std::array<uint8_t, 6> branchHandoffRegisters = {
            12, 13, 28, 29, 30, 31
        };
        std::array<uint64_t, branchHandoffRegisters.size()> branchHandoffValuesBefore{};
        std::array<bool, branchHandoffRegisters.size()> branchHandoffNatBefore{};
        if (traceHandoffBranchRegisters) {
            for (size_t i = 0; i < branchHandoffRegisters.size(); ++i) {
                branchHandoffValuesBefore[i] =
                    state_.getCPUState().GetGR(branchHandoffRegisters[i]);
                branchHandoffNatBefore[i] =
                    state_.getCPUState().GetGRNaT(branchHandoffRegisters[i]);
            }
        }
        std::array<uint64_t, 8> branchRegistersBefore{};
        for (size_t i = 0; i < branchRegistersBefore.size(); ++i) {
            branchRegistersBefore[i] = state_.getCPUState().GetBR(i);
        }
        std::array<uint64_t, 8> callArgumentRegistersBefore{};
        for (size_t i = 0; i < callArgumentRegistersBefore.size(); ++i) {
            callArgumentRegistersBefore[i] = state_.getCPUState().GetGR(32 + i);
        }
        std::array<bool, 8> callArgumentNatBefore{};
        if (traceHandoffBranchRegisters) {
            for (size_t i = 0; i < callArgumentNatBefore.size(); ++i) {
                callArgumentNatBefore[i] = state_.getCPUState().GetGRNaT(32 + i);
            }
        }
        const uint8_t predicate = cachedInstruction_.GetPredicate();
        const bool snapshotPredicateTrue = (predicate == 0) || state_.predicateGroupSnapshot_[predicate];
        const bool livePredicateTrue = (predicate == 0) || state_.getCPUState().GetPR(predicate);
        const uint64_t currentIP = state_.getCPUState().GetIP();
        const uint64_t branchTargetValue = cachedInstruction_.HasBranchTarget()
            ? cachedInstruction_.GetBranchTarget()
            : 0;
        const uint64_t branchRegisterValue = isBranchRegisterTargetInstruction(cachedInstruction_.GetType())
            ? state_.getCPUState().GetBR(cachedInstruction_.GetSrc1())
            : 0;
        const auto emitPalTrace = [&](const char* phase,
                                      uint64_t target,
                                      uint64_t normalizedTarget) {
            if (!shouldEmitPalTrace()) {
                return;
            }
            static uint64_t palTraceCount = 0;
            if (palTraceCount >= 256) {
                return;
            }
            ++palTraceCount;
            const CPUState& traceCPU = state_.getCPUState();
            const char* branchKind = "other";
            if (cachedInstruction_.GetType() == InstructionType::BR_COND) {
                branchKind = "br.cond";
            } else if (cachedInstruction_.GetType() == InstructionType::BR_CALL) {
                branchKind = "br.call";
            } else if (cachedInstruction_.GetType() == InstructionType::BR_RET) {
                branchKind = "br.ret";
            }
            std::ostringstream trace;
            trace << "phase=" << phase
                  << " cycle=" << traceCPU.GetAR(44)
                  << " ip=" << BootStageTrace::Hex(currentIP)
                  << " slot=" << state_.currentSlot_
                  << " kind=" << branchKind
                  << " template=" << static_cast<unsigned>(state_.currentBundle_.templateType)
                  << " raw41=" << BootStageTrace::Hex(cachedInstruction_.GetRawBits())
                  << " disasm=\"" << decodeResult.disassembly << "\""
                  << " pred=p" << static_cast<unsigned>(predicate)
                  << " predTrue=" << (livePredicateTrue ? 1 : 0)
                  << " targetSource="
                  << (cachedInstruction_.HasBranchTarget() ? "encoded" : "branch-register")
                  << " target=" << BootStageTrace::Hex(target)
                  << " normalized=" << BootStageTrace::Hex(normalizedTarget)
                  << " branchReg=" << static_cast<unsigned>(cachedInstruction_.GetSrc1())
                  << " branchRegValue=" << BootStageTrace::Hex(branchRegisterValue)
                  << " b0Before=" << BootStageTrace::Hex(branchRegistersBefore[0])
                  << " b0=" << BootStageTrace::Hex(traceCPU.GetBR(0))
                  << " b1=" << BootStageTrace::Hex(traceCPU.GetBR(1))
                  << " b2=" << BootStageTrace::Hex(traceCPU.GetBR(2))
                  << " b3=" << BootStageTrace::Hex(traceCPU.GetBR(3))
                  << " b4=" << BootStageTrace::Hex(traceCPU.GetBR(4))
                  << " b5=" << BootStageTrace::Hex(traceCPU.GetBR(5))
                  << " b6=" << BootStageTrace::Hex(traceCPU.GetBR(6))
                  << " b7=" << BootStageTrace::Hex(traceCPU.GetBR(7))
                  << " r1=" << BootStageTrace::Hex(traceCPU.GetGR(1))
                  << " r8=" << BootStageTrace::Hex(traceCPU.GetGR(8))
                  << " r9=" << BootStageTrace::Hex(traceCPU.GetGR(9))
                  << " r10=" << BootStageTrace::Hex(traceCPU.GetGR(10))
                  << " r11=" << BootStageTrace::Hex(traceCPU.GetGR(11))
                  << " r12=" << BootStageTrace::Hex(traceCPU.GetGR(12))
                  << " r14=" << BootStageTrace::Hex(traceCPU.GetGR(14))
                  << " r28=" << BootStageTrace::Hex(traceCPU.GetGR(28))
                  << " r29=" << BootStageTrace::Hex(traceCPU.GetGR(29))
                  << " r30=" << BootStageTrace::Hex(traceCPU.GetGR(30))
                  << " r31=" << BootStageTrace::Hex(traceCPU.GetGR(31))
                  << " r33=" << BootStageTrace::Hex(traceCPU.GetGR(33))
                  << " gp=" << BootStageTrace::Hex(traceCPU.GetGR(1))
                  << " cfm=" << BootStageTrace::Hex(traceCPU.GetCFM())
                  << " pfs=" << BootStageTrace::Hex(traceCPU.GetPFS())
                  << " bsp=" << BootStageTrace::Hex(traceCPU.GetBSP())
                  << " bspstore=" << BootStageTrace::Hex(traceCPU.GetBSPSTORE())
                  << " rnat=" << BootStageTrace::Hex(traceCPU.GetRNAT())
                  << " palEntry=" << BootStageTrace::Hex(EFI_PAL_PROCEDURE_CODE_ADDR)
                  << " handoffBase=" << BootStageTrace::Hex(EFI_HANDOFF_REGION_BASE);
            std::cout << "[IA64-PAL-TRACE] " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_PAL_TRACE", trace.str());
        };
        // Some boot code reaches a counted loop form through the conservative
        // br.call decoder. Treat a short backward br.call b5 as ar.lc-driven.
        const bool callLooksLikeCountedLoop =
            cachedInstruction_.GetType() == InstructionType::BR_CALL &&
            cachedInstruction_.GetDst() == 5 &&
            cachedInstruction_.HasBranchTarget() &&
            branchTargetValue <= currentIP &&
            (currentIP - branchTargetValue) <= 0x100;
        const bool moduloLoopBranch =
            cachedInstruction_.GetType() == InstructionType::BR_CTOP ||
            cachedInstruction_.GetType() == InstructionType::BR_CEXIT;
        const bool branchInstruction =
            cachedInstruction_.GetType() == InstructionType::BR_COND ||
            cachedInstruction_.GetType() == InstructionType::BR_CALL ||
            cachedInstruction_.GetType() == InstructionType::BR_RET ||
            cachedInstruction_.GetType() == InstructionType::BR_CLOOP ||
            moduloLoopBranch;
        const bool traceA5d = shouldEmitA5dTrace() && isA5dTraceIP(currentIP);
        if (traceA5d) {
            const CPUState& traceCPU = state_.getCPUState();
            std::ostringstream trace;
            trace << "cycle=" << traceCPU.GetAR(44)
                  << " ip=" << BootStageTrace::Hex(currentIP)
                  << " canonicalVMA=" << BootStageTrace::Hex(
                         currentIP >= 0x04000000ULL
                             ? 0xA000000100000000ULL + currentIP - 0x04000000ULL
                             : currentIP)
                  << " slot=" << state_.currentSlot_
                  << " disasm=\"" << decodeResult.disassembly << "\""
                  << " pred=p" << static_cast<unsigned>(predicate)
                  << " livePred=" << (livePredicateTrue ? 1 : 0)
                  << " p6=" << traceCPU.GetPR(6) << " p7=" << traceCPU.GetPR(7)
                  << " r8=" << BootStageTrace::Hex(traceCPU.GetGR(8))
                  << " r32=" << BootStageTrace::Hex(traceCPU.GetGR(32))
                  << " r33=" << BootStageTrace::Hex(traceCPU.GetGR(33))
                  << " r35=" << BootStageTrace::Hex(traceCPU.GetGR(35))
                  << " r38=" << BootStageTrace::Hex(traceCPU.GetGR(38))
                  << " lc=" << BootStageTrace::Hex(traceCPU.GetAR(65))
                  << " ec=" << BootStageTrace::Hex(traceCPU.GetAR(66));
            if (cachedInstruction_.GetType() == InstructionType::POPCNT) {
                trace << " popcntInput=" << BootStageTrace::Hex(traceCPU.GetGR(cachedInstruction_.GetSrc1()))
                      << " popcntDst=r" << static_cast<unsigned>(cachedInstruction_.GetDst());
            }
            std::cout << "[IA64-A5D] pre " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_A5D_PRE", trace.str());
        }
        switch (cachedInstruction_.GetType()) {
            case InstructionType::CHK_A_NC:
            case InstructionType::CHK_A_CLR:
                // Model an ALAT with zero entries. Every advanced-load check
                // misses, so the compiler's recovery path reloads the value.
                if (snapshotPredicateTrue && cachedInstruction_.HasBranchTarget()) {
                    branchTarget = cachedInstruction_.GetBranchTarget();
                    isBranch = true;
                }
                break;
            case InstructionType::BR_COND:
                if (livePredicateTrue) {
                    branchTarget = cachedInstruction_.HasBranchTarget()
                        ? cachedInstruction_.GetBranchTarget()
                        : branchRegisterValue;
                    if (normalizeBranchEntryIP(branchTarget) == EFI_PAL_PROCEDURE_CODE_ADDR &&
                        isStaticRegisterPalProcedure(
                            state_.getCPUState().GetGR(28))) {
                        CPUState& cpu = state_.getCPUState();
                        const uint64_t b0AtEntry = cpu.GetBR(0);
                        const uint64_t function = cpu.GetGR(28);
                        const uint64_t arg1 = cpu.GetGR(29);
                        const uint64_t arg2 = cpu.GetGR(30);
                        const uint64_t arg3 = cpu.GetGR(31);
                        emitPalTrace("pal-entry", branchTarget,
                                     normalizeBranchEntryIP(branchTarget));
                        ++gPalDispatchCount;
                        const sal::SalCallResult result =
                            sal::dispatchPalCall(function, arg1, arg2, arg3);
                        const int64_t status = result.status;
                        const uint64_t v0 = result.v0;
                        const uint64_t v1 = result.v1;
                        const uint64_t v2 = result.v2;
                        cpu.SetGR(8, static_cast<uint64_t>(status));
                        cpu.SetGR(9, v0);
                        cpu.SetGR(10, v1);
                        cpu.SetGR(11, v2);
                        branchTarget = cpu.GetBR(0);
                        emitPalTrace("pal-call", branchTarget,
                                     normalizeBranchEntryIP(branchTarget));
                        handledFirmwareCallStub = true;
                        isBranch = true;
                        std::cout << "[IA64-PAL] function=0x" << std::hex << function
                                  << " args=[0x" << arg1 << ",0x" << arg2
                                  << ",0x" << arg3 << "] status=" << std::dec
                                  << status << " v0=0x" << std::hex << v0
                                  << " v1=0x" << v1 << " v2=0x" << v2
                                  << " return=0x" << branchTarget << std::dec << std::endl;
                        std::ostringstream palTrace;
                        palTrace << "callsiteIP=" << BootStageTrace::Hex(currentIP)
                                 << " slot=" << state_.currentSlot_
                                 << " raw41=" << BootStageTrace::Hex(cachedInstruction_.GetRawBits())
                                 << " disasm=\"" << decodeResult.disassembly << "\""
                                 << " b0Before=" << BootStageTrace::Hex(b0AtEntry)
                                 << " b0AtEntry=" << BootStageTrace::Hex(b0AtEntry)
                                 << " b0AtExit=" << BootStageTrace::Hex(cpu.GetBR(0))
                                 << " gp=" << BootStageTrace::Hex(cpu.GetGR(1))
                                 << " cfm=" << BootStageTrace::Hex(cpu.GetCFM())
                                 << " pfs=" << BootStageTrace::Hex(cpu.GetPFS())
                                 << " bsp=" << BootStageTrace::Hex(cpu.GetBSP())
                                 << " bspstore=" << BootStageTrace::Hex(cpu.GetBSPSTORE())
                                 << " rnat=" << BootStageTrace::Hex(cpu.GetRNAT())
                                 << " function=" << BootStageTrace::Hex(function)
                                 << " args=[" << BootStageTrace::Hex(arg1) << ","
                                 << BootStageTrace::Hex(arg2) << ","
                                 << BootStageTrace::Hex(arg3) << "] status=" << status
                                 << " v0=" << BootStageTrace::Hex(v0)
                                 << " v1=" << BootStageTrace::Hex(v1)
                                 << " v2=" << BootStageTrace::Hex(v2)
                                 << " return=" << BootStageTrace::Hex(branchTarget);
                        BootStageTrace::Event("IA64_PAL_CALL", palTrace.str());
                    }
                    // The IA-64 EFI bootloader uses a small low-address thunk for
                    // Boot Services calls that decodes as br.cond b6, but it is
                    // followed by an EFI function that returns through b0. Link
                    // only this thunk-to-stub pattern so normal indirect branches
                    // keep their plain branch semantics.
                    if (!cachedInstruction_.HasBranchTarget() &&
                        cachedInstruction_.GetSrc1() == 6 &&
                        currentIP >= 0x1900 && currentIP < 0x1A00 &&
                        branchTarget >= EFI_HANDOFF_REGION_BASE &&
                        branchTarget < EFI_HANDOFF_REGION_BASE + 0x1000ULL) {
                        state_.getCPUState().SetBR(0, currentIP + 16);
                        std::cout << "[IA64-BR] thunk br.cond b6 resolved via b6="
                                  << formatHex(branchTarget)
                                  << " callerIP=" << formatHex(currentIP)
                                  << std::endl;
                    }
                    isBranch = true;
                }
                break;
                
            case InstructionType::BR_CALL:
                if (callLooksLikeCountedLoop) {
                    if (livePredicateTrue && state_.getCPUState().GetAR(65) != 0) {
                        branchTarget = cachedInstruction_.GetBranchTarget();
                        isBranch = true;
                    }
                } else if (livePredicateTrue) {
                    branchTarget = cachedInstruction_.HasBranchTarget()
                        ? cachedInstruction_.GetBranchTarget()
                        : branchRegisterValue;
                    const uint64_t originalBranchTarget = branchTarget;
                    const bool targetIsPalEntry =
                        normalizeBranchEntryIP(branchTarget) ==
                        EFI_PAL_PROCEDURE_CODE_ADDR;
                    if (!cachedInstruction_.HasBranchTarget() && !targetIsPalEntry) {
                        ++descriptorCallCount_;
                        const CPUState& cpu = state_.getCPUState();
                        const uint64_t oldGp = cpu.GetGR(1);
                        uint64_t descriptorCode = 0;
                        uint64_t descriptorGp = 0;
                        bool descriptorReadable = false;
                        bool resolvedViaDescriptor = false;
                        bool resolvedViaKnownStub = false;
                        uint64_t descriptorAddress = branchTarget;
                        // Resolve only from the actual branch target. Speculatively
                        // treating unrelated registers as function descriptors can
                        // mask bad control-flow values and create repeat loops.
                        if (branchTarget != 0) {
                            try {
                                if (tryResolveIa64FunctionDescriptor(memory, branchTarget,
                                                                     descriptorCode,
                                                                     descriptorGp)) {
                                    descriptorReadable = true;
                                    resolvedViaDescriptor = true;
                                    descriptorAddress = branchTarget;
                                    branchTarget = descriptorCode;
                                }
                            } catch (const std::exception&) {
                            }
                        }
                        if (!descriptorReadable) {
                            const uint64_t knownDescriptor = efiDescriptorForCodePointer(branchTarget);
                            if (knownDescriptor != 0) {
                                try {
                                    memory.Read(knownDescriptor, reinterpret_cast<uint8_t*>(&descriptorCode), sizeof(descriptorCode));
                                    memory.Read(knownDescriptor + 8, reinterpret_cast<uint8_t*>(&descriptorGp), sizeof(descriptorGp));
                                    descriptorAddress = knownDescriptor;
                                    descriptorReadable = true;
                                    resolvedViaKnownStub = true;
                                } catch (const std::exception&) {
                                    descriptorAddress = knownDescriptor;
                                    descriptorCode = 0;
                                    descriptorGp = 0;
                                }
                            }
                        }
                        if (descriptorReadable && descriptorGp != 0 && descriptorGp != oldGp) {
                            ++gpSwitchCount_;
                            state_.getCPUState().SetGR(1, descriptorGp);
                        }
                        // The function-descriptor GP belongs in r1. r38 is an
                        // ordinary stacked register and may be a live outgoing
                        // argument for the call being resolved.
                        if (descriptorReadable &&
                            descriptorGp >= memory.GetTotalSize() &&
                            descriptorGp < EFI_HANDOFF_REGION_BASE) {
                            ++suspiciousGpCount_;
                        }
                        const bool knownFirmwareTarget =
                            branchTarget >= EFI_HANDOFF_REGION_BASE && branchTarget < EFI_HANDOFF_REGION_END;
                        if (!knownFirmwareTarget && branchTarget >= memory.GetTotalSize()) {
                            ++unknownRegionCallCount_;
                        }
                        lastDescriptorAddress_ = descriptorAddress;
                        lastDescriptorCode_ = branchTarget;
                        lastDescriptorGp_ = descriptorReadable ? descriptorGp : 0;
                        const bool verboseIndirectCall =
                            descriptorCallCount_ <= 24 ||
                            !descriptorReadable ||
                            (descriptorCallCount_ % 128 == 0);
                        if (verboseIndirectCall && !shouldSuppressVerboseTrace()) {
                            std::cout << "[IA64-DESC] indirect br.call callerIP=0x" << std::hex << currentIP
                                      << " srcBR=b" << std::dec << static_cast<int>(cachedInstruction_.GetSrc1())
                                      << " srcValue=0x" << std::hex << branchRegisterValue
                                      << " target=0x" << originalBranchTarget
                                      << " interpretedAs=";
                            if (resolvedViaDescriptor) {
                                std::cout << "descriptor";
                            } else if (resolvedViaKnownStub) {
                                std::cout << "known-stub-code";
                            } else if (branchTarget == 0) {
                                std::cout << "null";
                            } else {
                                std::cout << "invalid";
                            }
                            std::cout << " descriptor=0x" << descriptorAddress
                                      << " readable=" << (descriptorReadable ? "yes" : "no")
                                      << " descriptorCode=0x" << (descriptorReadable ? descriptorCode : 0)
                                      << " resolvedCode=0x" << branchTarget
                                      << " descriptorGp=0x" << descriptorGp
                                      << " oldR1=0x" << oldGp
                                      << " newR1=0x" << state_.getCPUState().GetGR(1)
                                      << " returnBR=b" << static_cast<int>(cachedInstruction_.GetDst())
                                      << " region=";
                            if (descriptorAddress >= EFI_HANDOFF_REGION_BASE && descriptorAddress < EFI_HANDOFF_REGION_END) {
                                std::cout << "efi-table";
                            } else if (descriptorAddress >= 0x100000ULL && descriptorAddress < 0x200000ULL) {
                                std::cout << "mirrored-section";
                            } else if (descriptorAddress < memory.GetTotalSize()) {
                                std::cout << "image-or-guest";
                            } else {
                                std::cout << "unknown";
                            }
                            std::cout << ' ' << cpuSummary(state_.getCPUState());
                            std::cout << std::dec << std::endl;
                        }
                    }
                    if (normalizeBranchEntryIP(branchTarget) == 0xEA00ULL) {
                        std::ostringstream ea00;
                        ea00 << "path=diagnostic-string-helper"
                             << " callerIP=0x" << std::hex << currentIP
                             << " slot=" << std::dec << state_.currentSlot_
                             << " kind=call"
                             << " srcBR=b" << static_cast<int>(cachedInstruction_.GetSrc1())
                             << " dstBR=b" << static_cast<int>(cachedInstruction_.GetDst())
                             << " target=0x" << std::hex << branchTarget
                             << " normalized=0x" << normalizeBranchEntryIP(branchTarget)
                             << " predicate=p" << std::dec << static_cast<int>(predicate)
                             << " livePredicate=" << (livePredicateTrue ? "true" : "false")
                             << " r8_before=0x" << std::hex << r8BeforeBranch
                             << " r8_after=0x" << state_.getCPUState().GetGR(8)
                             << " oldR1=0x" << gpBeforeBranch
                             << " newR1=0x" << state_.getCPUState().GetGR(1)
                             << " cfm=0x" << state_.getCPUState().GetCFM()
                             << " pfs=0x" << state_.getCPUState().GetPFS()
                             << " sof=" << std::dec << static_cast<int>(state_.getCPUState().GetSOF())
                             << " sol=" << static_cast<int>(state_.getCPUState().GetSOL())
                             << " sor=" << static_cast<int>(state_.getCPUState().GetSOR())
                             << " r32=0x" << std::hex << callArgumentRegistersBefore[0]
                             << " r33=0x" << callArgumentRegistersBefore[1]
                             << " r34=0x" << callArgumentRegistersBefore[2]
                             << " r35=0x" << callArgumentRegistersBefore[3]
                             << " r36=0x" << callArgumentRegistersBefore[4]
                             << " r37=0x" << callArgumentRegistersBefore[5]
                             << " r38=0x" << callArgumentRegistersBefore[6]
                             << " r39=0x" << callArgumentRegistersBefore[7]
                             << " oldBRs=[";
                        for (size_t i = 0; i < branchRegistersBefore.size(); ++i) {
                            if (i != 0) {
                                ea00 << ',';
                            }
                            ea00 << 'b' << i << "=0x" << std::hex << branchRegistersBefore[i];
                        }
                        ea00 << "] newBRs=[";
                        for (size_t i = 0; i < branchRegistersBefore.size(); ++i) {
                            if (i != 0) {
                                ea00 << ',';
                            }
                            ea00 << 'b' << i << "=0x" << std::hex << state_.getCPUState().GetBR(i);
                        }
                        ea00 << "]"
                             << " utf16@0x3d048=\"" << readUtf16Preview(memory, 0x3d048ULL) << "\""
                             << " utf16@0x3d050=\"" << readUtf16Preview(memory, 0x3d050ULL) << "\""
                             << " utf16@0x3d068=\"" << readUtf16Preview(memory, 0x3d068ULL) << "\""
                             << " utf16@0x3d080=\"" << readUtf16Preview(memory, 0x3d080ULL) << "\""
                             << " utf16@0x3d0b0=\"" << readUtf16Preview(memory, 0x3d0b0ULL) << "\""
                             << " pathClass=error/diagnostic"
                             << " disasm=\"" << decodeResult.disassembly << "\" "
                             << cpuSummary(state_.getCPUState());
                        BootStageTrace::Event("IA64_EA00_CALL", ea00.str());
                    }
                    const bool genericBootServiceStub =
                        (branchTarget == EFI_SUCCESS_STUB_CODE_ADDR ||
                         branchTarget == EFI_UNSUPPORTED_STUB_CODE_ADDR ||
                         isZeroFilledEfiHandoffBundle(memory, branchTarget)) &&
                        isEfiBootServicesFieldAddress(lastEfiDescriptorFieldAddress_);
                    const bool rejectedPostExitBootServiceCall =
                        !areEfiBootServicesAvailable(efiExitBootServicesCalls_ != 0) &&
                        (isBootServiceOrBootProtocolStubCode(branchTarget) ||
                         genericBootServiceStub);
                    if (targetIsPalEntry) {
                        CPUState& cpu = state_.getCPUState();
                        const uint64_t function = cpu.GetGR(28);
                        const uint64_t stackedIndex =
                            readCallerOutputRegister(cpu, 0);
                        const bool stackedProcedure =
                            isStackedRegisterPalProcedure(function);
                        if (stackedProcedure) {
                            ++gPalDispatchCount;
                            const uint64_t arg1 =
                                readCallerOutputRegister(cpu, 1);
                            const uint64_t arg2 =
                                readCallerOutputRegister(cpu, 2);
                            const uint64_t arg3 =
                                readCallerOutputRegister(cpu, 3);
                            const sal::SalCallResult result =
                                function == stackedIndex
                                    ? sal::dispatchPalCall(function, arg1, arg2, arg3)
                                    : sal::SalCallResult{
                                          sal::kPalStatusInvalidArgument, 0, 0, 0};
                            const uint64_t returnAddress = currentIP + 16;
                            cpu.SetGR(8, static_cast<uint64_t>(result.status));
                            cpu.SetGR(9, result.v0);
                            cpu.SetGR(10, result.v1);
                            cpu.SetGR(11, result.v2);
                            cpu.SetBR(cachedInstruction_.GetDst(), returnAddress);
                            branchTarget = returnAddress;
                            handledFirmwareCallStub = true;
                            isBranch = true;

                            std::cout << "[IA64-PAL] convention=stacked function=0x"
                                      << std::hex << function
                                      << " stackedIndex=0x" << stackedIndex
                                      << " args=[0x" << arg1 << ",0x" << arg2
                                      << ",0x" << arg3 << "] status=" << std::dec
                                      << result.status << " v0=0x" << std::hex
                                      << result.v0 << " v1=0x" << result.v1
                                      << " v2=0x" << result.v2
                                      << " target=0x" << originalBranchTarget
                                      << " return=0x" << returnAddress << std::dec
                                      << std::endl;

                            std::ostringstream palTrace;
                            palTrace << "convention=stacked"
                                     << " callsiteIP=" << BootStageTrace::Hex(currentIP)
                                     << " slot=" << state_.currentSlot_
                                     << " raw41=" << BootStageTrace::Hex(cachedInstruction_.GetRawBits())
                                     << " disasm=\"" << decodeResult.disassembly << "\""
                                     << " target=" << BootStageTrace::Hex(originalBranchTarget)
                                     << " normalizedTarget="
                                     << BootStageTrace::Hex(normalizeBranchEntryIP(originalBranchTarget))
                                     << " return=" << BootStageTrace::Hex(returnAddress)
                                     << " gp=" << BootStageTrace::Hex(cpu.GetGR(1))
                                     << " psr=" << BootStageTrace::Hex(cpu.GetPSR())
                                     << " cfm=" << BootStageTrace::Hex(cpu.GetCFM())
                                     << " pfs=" << BootStageTrace::Hex(cpu.GetPFS())
                                     << " bsp=" << BootStageTrace::Hex(cpu.GetBSP())
                                     << " bspstore=" << BootStageTrace::Hex(cpu.GetBSPSTORE())
                                     << " rnat=" << BootStageTrace::Hex(cpu.GetRNAT())
                                     << " function=" << BootStageTrace::Hex(function)
                                     << " stackedIndex=" << BootStageTrace::Hex(stackedIndex)
                                     << " args=[" << BootStageTrace::Hex(arg1) << ","
                                     << BootStageTrace::Hex(arg2) << ","
                                     << BootStageTrace::Hex(arg3) << "] status="
                                     << result.status
                                     << " v0=" << BootStageTrace::Hex(result.v0)
                                     << " v1=" << BootStageTrace::Hex(result.v1)
                                     << " v2=" << BootStageTrace::Hex(result.v2);
                            BootStageTrace::Event("IA64_PAL_CALL", palTrace.str());
                        }
                    }
                    if (!handledFirmwareCallStub && !cachedInstruction_.HasBranchTarget() &&
                        normalizeBranchEntryIP(branchTarget) == EFI_SAL_PROCEDURE_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t function = readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t arg1 = readCallerOutputRegister(state_.getCPUState(), 1);
                        const uint64_t arg2 = readCallerOutputRegister(state_.getCPUState(), 2);
                        const uint64_t arg3 = readCallerOutputRegister(state_.getCPUState(), 3);
                        const uint64_t arg4 = readCallerOutputRegister(state_.getCPUState(), 4);
                        const uint64_t arg5 = readCallerOutputRegister(state_.getCPUState(), 5);
                        const uint64_t arg6 = readCallerOutputRegister(state_.getCPUState(), 6);
                        const uint64_t arg7 = readCallerOutputRegister(state_.getCPUState(), 7);
                        const sal::SalCallResult result = sal::dispatchSalCall(function, arg1);
                        const int64_t status = result.status;
                        const uint64_t v0 = result.v0;
                        const uint64_t v1 = result.v1;
                        const uint64_t v2 = result.v2;
                        state_.getCPUState().SetGR(8, static_cast<uint64_t>(status));
                        state_.getCPUState().SetGR(9, v0);
                        state_.getCPUState().SetGR(10, v1);
                        state_.getCPUState().SetGR(11, v2);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        std::cout << "[IA64-SAL] function=0x" << std::hex << function
                                  << " args=[0x" << arg1 << ",0x" << arg2 << ",0x" << arg3
                                  << ",0x" << arg4 << ",0x" << arg5 << ",0x" << arg6
                                  << ",0x" << arg7 << "] status=" << std::dec << status
                                  << " v0=0x" << std::hex << v0 << " v1=0x" << v1
                                  << " v2=0x" << v2 << std::dec << std::endl;
                        std::ostringstream salTrace;
                        salTrace << "function=" << BootStageTrace::Hex(function)
                                 << " args=[" << BootStageTrace::Hex(arg1) << ","
                                 << BootStageTrace::Hex(arg2) << ","
                                 << BootStageTrace::Hex(arg3) << ","
                                 << BootStageTrace::Hex(arg4) << ","
                                 << BootStageTrace::Hex(arg5) << ","
                                 << BootStageTrace::Hex(arg6) << ","
                                 << BootStageTrace::Hex(arg7) << "] status=" << status
                                 << " v0=" << BootStageTrace::Hex(v0)
                                 << " v1=" << BootStageTrace::Hex(v1)
                                 << " v2=" << BootStageTrace::Hex(v2);
                        BootStageTrace::Event("IA64_SAL_CALL", salTrace.str());
                    } else if (rejectedPostExitBootServiceCall) {
                        handledFirmwareCallStub = true;
                        const uint64_t descriptor = lastDescriptorAddress_ != 0
                            ? lastDescriptorAddress_
                            : efiDescriptorForCodePointer(branchTarget);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_UNSUPPORTED);
                        std::cout << "[EFI-LIFECYCLE] rejected Boot Service after successful ExitBootServices"
                                  << " ip=" << BootStageTrace::Hex(currentIP)
                                  << " code=" << BootStageTrace::Hex(originalBranchTarget)
                                  << " descriptor=" << BootStageTrace::Hex(descriptor)
                                  << " lastField=" << BootStageTrace::Hex(lastEfiDescriptorFieldAddress_)
                                  << " status=EFI_UNSUPPORTED" << std::endl;
                        logEfiServiceCall(memory, "EFI.PostExitBootServices", currentIP,
                                          descriptor, originalBranchTarget,
                                          EFI_STATUS_UNSUPPORTED);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                                   branchTarget == EFI_INPUT_RESET_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        resetEfiConsoleInput();
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_SUCCESS);
                        logEfiServiceCall(memory, "SimpleTextInput.Reset", currentIP,
                                          EFI_INPUT_RESET_STUB_DESC_ADDR, originalBranchTarget,
                                          EFI_STATUS_SUCCESS);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                               branchTarget == EFI_INPUT_READ_KEY_STROKE_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiReadKeyStroke(memory, false);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "SimpleTextInput.ReadKeyStroke", currentIP,
                                          EFI_INPUT_READ_KEY_STROKE_STUB_DESC_ADDR, originalBranchTarget,
                                          status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                               branchTarget == EFI_INPUT_READ_KEY_STROKE_EX_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiReadKeyStroke(memory, true);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "SimpleTextInputEx.ReadKeyStrokeEx", currentIP,
                                          EFI_INPUT_READ_KEY_STROKE_EX_STUB_DESC_ADDR, originalBranchTarget,
                                          status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                               branchTarget == EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_OUT_OF_RESOURCES);
                        logEfiServiceCall(memory, "SimpleTextInputEx.RegisterKeyNotify", currentIP,
                                          EFI_INPUT_REGISTER_KEY_NOTIFY_STUB_DESC_ADDR, originalBranchTarget,
                                          EFI_STATUS_OUT_OF_RESOURCES);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                               branchTarget == EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_INVALID_PARAMETER);
                        logEfiServiceCall(memory, "SimpleTextInputEx.UnregisterKeyNotify", currentIP,
                                          EFI_INPUT_UNREGISTER_KEY_NOTIFY_STUB_DESC_ADDR, originalBranchTarget,
                                          EFI_STATUS_INVALID_PARAMETER);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                               branchTarget == EFI_WAIT_FOR_EVENT_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiWaitForEvent(memory, false);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "BootServices.WaitForEvent", currentIP,
                                          EFI_WAIT_FOR_EVENT_STUB_DESC_ADDR, originalBranchTarget,
                                          status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                               branchTarget == EFI_CHECK_EVENT_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiWaitForEvent(memory, true);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "BootServices.CheckEvent", currentIP,
                                          EFI_CHECK_EVENT_STUB_DESC_ADDR, originalBranchTarget,
                                          status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_ALLOCATE_POOL_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint32_t memoryType = static_cast<uint32_t>(
                            readCallerOutputRegister(state_.getCPUState(), 0));
                        const uint64_t size = readCallerOutputRegister(state_.getCPUState(), 1);
                        const uint64_t bufferOut = readCallerOutputRegister(state_.getCPUState(), 2);
                        ++efiAllocatePoolCalls_;
                        const bool validOutput = bufferOut != 0;
                        const uint64_t allocation = isValidEfiPoolType(memoryType) && validOutput
                            ? allocateEfiPool(memory, size, memoryType)
                            : 0;
                        const uint64_t status = !isValidEfiPoolType(memoryType)
                            ? EFI_STATUS_INVALID_PARAMETER
                            : !validOutput
                                ? EFI_STATUS_INVALID_PARAMETER
                            : (allocation != 0 && bufferOut != 0
                                   ? EFI_STATUS_SUCCESS
                                   : EFI_STATUS_OUT_OF_RESOURCES);
                        if (status == EFI_STATUS_SUCCESS) {
                            memory.Write(bufferOut,
                                         reinterpret_cast<const uint8_t*>(&allocation),
                                         sizeof(allocation));
                            state_.getCPUState().SetGR(8, status);
                            std::cout << "[EFI-STUB] BootServices.AllocatePool size=0x"
                                      << std::hex << size << " -> 0x" << allocation
                                      << " via out=0x" << bufferOut << std::dec << std::endl;
                        } else {
                            state_.getCPUState().SetGR(8, status);
                            std::cout << "[EFI-STUB] BootServices.AllocatePool failed size=0x"
                                      << std::hex << size << " out=0x" << bufferOut
                                      << std::dec << std::endl;
                        }
                        logEfiServiceCall(memory, "BootServices.AllocatePool", currentIP,
                                          EFI_ALLOCATE_POOL_STUB_DESC_ADDR, originalBranchTarget,
                                          state_.getCPUState().GetGR(8));
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_GET_VARIABLE_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t variableName = readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t vendorGuid = readCallerOutputRegister(state_.getCPUState(), 1);
                        const uint64_t attributesOut = readCallerOutputRegister(state_.getCPUState(), 2);
                        const uint64_t dataSizeOut = readCallerOutputRegister(state_.getCPUState(), 3);
                        const uint64_t dataOut = readCallerOutputRegister(state_.getCPUState(), 4);
                        const std::string variableNameText = readUtf16AsciiString(memory, variableName);
                        const std::string variableNamePreview = readUtf16Preview(memory, variableName);
                        const std::string variableNameCodeUnits =
                            readUtf16CodeUnitPreview(memory, variableName, 16);
                        EfiGuid guid = {};
                        const bool hasGuid = readEfiGuid(memory, vendorGuid, guid);
                        const std::string guidBytes =
                            readHexBytesPreview(memory, vendorGuid, guid.size());

                        std::vector<uint8_t> variableData;
                        if (variableNameText == "BootCurrent") {
                            appendLe16(variableData, 0);
                        } else if (variableNameText == "Boot0000") {
                            variableData = makeBoot0000LoadOption();
                        } else if (isLanguageVariableProbe(variableNameText, currentIP)) {
                            variableData = makeAsciiVariableData("en-US");
                        }

                        uint64_t providedSize = 0;
                        const bool providedSizeReadable =
                            dataSizeOut != 0 && readGuestU64(memory, dataSizeOut, providedSize);
                        uint32_t attributesBefore = 0;
                        const bool attributesReadable =
                            attributesOut != 0 && readGuestU32(memory, attributesOut, attributesBefore);
                        const uint64_t requiredSize = static_cast<uint64_t>(variableData.size());
                        bool wroteDataSize = false;
                        bool wroteAttributes = false;
                        bool wroteData = false;

                        uint64_t status = EFI_STATUS_NOT_FOUND;
                        if (!variableData.empty() && dataSizeOut != 0) {
                            memory.Write(dataSizeOut,
                                         reinterpret_cast<const uint8_t*>(&requiredSize),
                                         sizeof(requiredSize));
                            wroteDataSize = true;
                            if (attributesOut != 0) {
                                const uint32_t attributes = 0x7U; // NV | BS | RT
                                memory.Write(attributesOut,
                                             reinterpret_cast<const uint8_t*>(&attributes),
                                             sizeof(attributes));
                                wroteAttributes = true;
                            }
                            if (dataOut != 0 && providedSizeReadable && providedSize >= requiredSize) {
                                memory.Write(dataOut, variableData.data(), variableData.size());
                                wroteData = true;
                                status = EFI_STATUS_SUCCESS;
                            } else {
                                status = EFI_STATUS_BUFFER_TOO_SMALL;
                            }
                        }
                        // UEFI updates DataSize for EFI_BUFFER_TOO_SMALL probes, but an
                        // absent variable should not clobber the caller's probe state.
                        uint64_t sizeAfter = 0;
                        const bool sizeAfterReadable =
                            dataSizeOut != 0 && readGuestU64(memory, dataSizeOut, sizeAfter);
                        uint32_t attributesAfter = 0;
                        const bool attributesAfterReadable =
                            attributesOut != 0 && readGuestU32(memory, attributesOut, attributesAfter);
                        const uint64_t dataAccessSize =
                            requiredSize != 0 ? requiredSize : std::min<uint64_t>(providedSize, 16ULL);

                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        std::cout << "[EFI-STUB] RuntimeServices.GetVariable"
                                  << " callerIP=0x" << std::hex << currentIP
                                  << " slot=" << std::dec << state_.currentSlot_
                                  << " namePtr=0x" << std::hex << variableName
                                  << " nameAscii=\"" << variableNameText << "\""
                                  << " nameUtf16=\"" << variableNamePreview << "\""
                                  << " nameCodeUnits=[" << variableNameCodeUnits << "]"
                                  << " guidPtr=0x" << vendorGuid
                                  << " guidBytes=[" << guidBytes << "]";
                        if (hasGuid) {
                            std::cout << " guid=[" << formatEfiGuid(guid) << "]";
                        } else {
                            std::cout << " guid=<unreadable>";
                        }
                        std::cout << " attrOut=0x" << attributesOut
                                  << " attrAccess={" << describeGuestRangeAccess(
                                         memory, attributesOut, sizeof(uint32_t)) << "}";
                        if (attributesReadable) {
                            std::cout << " attrBefore=0x" << std::hex << attributesBefore;
                        }
                        if (attributesAfterReadable) {
                            std::cout << " attrAfter=0x" << std::hex << attributesAfter;
                        }
                        std::cout << " sizeOut=0x" << dataSizeOut
                                  << " sizeAccess={" << describeGuestRangeAccess(
                                         memory, dataSizeOut, sizeof(uint64_t)) << "}";
                        if (providedSizeReadable) {
                            std::cout << " sizeBefore=0x" << std::hex << providedSize;
                        } else if (dataSizeOut != 0) {
                            std::cout << " sizeBefore=<unreadable>";
                        }
                        if (sizeAfterReadable) {
                            std::cout << " sizeAfter=0x" << std::hex << sizeAfter;
                        }
                        std::cout << " dataOut=0x" << dataOut
                                  << " dataAccess={" << describeGuestRangeAccess(
                                         memory, dataOut, dataAccessSize) << "}"
                                  << " required=0x" << requiredSize
                                  << " wroteSize=" << (wroteDataSize ? "yes" : "no")
                                  << " wroteAttr=" << (wroteAttributes ? "yes" : "no")
                                  << " wroteData=" << (wroteData ? "yes" : "no")
                                  << " status=0x" << status
                                  << " (" << efiStatusName(status) << ")"
                                  << std::dec << std::endl;
                        logEfiServiceCall(memory, "RuntimeServices.GetVariable", currentIP,
                                          EFI_GET_VARIABLE_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_HANDLE_PROTOCOL_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        ++efiHandleProtocolCalls_;
                        const uint64_t handle = readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t protocolGuid = readCallerOutputRegister(state_.getCPUState(), 1);
                        const uint64_t interfaceOut = readCallerOutputRegister(state_.getCPUState(), 2);
                        EfiGuid guid = {};
                        bool hasGuid = readEfiGuid(memory, protocolGuid, guid);
                        bool repairedZeroGuid = false;
                        const char* repairedGuidName = nullptr;
                        if (hasGuid && isZeroEfiGuid(guid) && protocolGuid != 0) {
                            const EfiGuid* expectedGuid = nullptr;
                            if (currentIP == 0x2EFD0ULL || currentIP == 0x1A50ULL) {
                                expectedGuid = &EFI_LOADED_IMAGE_PROTOCOL_GUID;
                                repairedGuidName = "LoadedImageProtocol";
                            } else if (currentIP == 0x1CC0ULL) {
                                expectedGuid = &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
                                repairedGuidName = "SimpleFileSystemProtocol";
                            }
                            if (expectedGuid != nullptr) {
                                try {
                                    memory.Write(protocolGuid, expectedGuid->data(), expectedGuid->size());
                                    guid = *expectedGuid;
                                    repairedZeroGuid = true;
                                } catch (const std::exception&) {
                                    hasGuid = readEfiGuid(memory, protocolGuid, guid);
                                }
                            }
                        }
                        const bool zeroGuid = hasGuid && isZeroEfiGuid(guid);
                        if (zeroGuid) {
                            ++efiZeroGuidProtocolCalls_;
                        }
                        uint64_t protocolAddress = 0;
                        const char* protocolName = nullptr;
                        if (hasGuid) {
                            for (const EfiProtocolAttachment& attachment : efiProtocolAttachments_) {
                                if (attachment.handle == handle && attachment.protocol == guid) {
                                    protocolAddress = attachment.interfaceAddress;
                                    protocolName = "InstalledProtocol";
                                    break;
                                }
                            }
                        }
                        if (protocolAddress == 0 && handle == EFI_IMAGE_HANDLE &&
                            hasGuid && guid == EFI_LOADED_IMAGE_PROTOCOL_GUID) {
                            protocolAddress = EFI_LOADED_IMAGE_PROTOCOL_ADDR;
                            protocolName = "LoadedImageProtocol";
                        } else if (protocolAddress == 0 && hasGuid && guid == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID) {
                            protocolAddress = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR;
                            protocolName = "SimpleFileSystemProtocol";
                        } else if (protocolAddress == 0 && handle == EFI_CONSOLE_INPUT_HANDLE &&
                                   hasGuid && guid == EFI_SIMPLE_TEXT_INPUT_PROTOCOL_GUID) {
                            protocolAddress = EFI_SIMPLE_TEXT_INPUT_PROTOCOL_ADDR;
                            protocolName = "SimpleTextInputProtocol";
                        } else if (protocolAddress == 0 && handle == EFI_CONSOLE_INPUT_HANDLE &&
                                   hasGuid && guid == EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_GUID) {
                            protocolAddress = EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_ADDR;
                            protocolName = "SimpleTextInputExProtocol";
                        } else if (zeroGuid) {
                            if (currentIP == 0x2EFD0ULL || currentIP == 0x1A50ULL) {
                                protocolAddress = EFI_LOADED_IMAGE_PROTOCOL_ADDR;
                                protocolName = "LoadedImageProtocol(zero-guid fallback)";
                            } else if (currentIP == 0x1CC0ULL) {
                                protocolAddress = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR;
                                protocolName = "SimpleFileSystemProtocol(zero-guid fallback)";
                            }
                        }
                        if (protocolAddress == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR) {
                            ++efiSimpleFsProtocolReturns_;
                        }

                        if (interfaceOut != 0 && protocolAddress != 0) {
                            memory.Write(interfaceOut,
                                         reinterpret_cast<const uint8_t*>(&protocolAddress),
                                         sizeof(protocolAddress));
                            if (protocolAddress == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR) {
                                uint64_t adjacentLoadedImage = 0;
                                const uint64_t adjacentLoadedImageSlot = interfaceOut + sizeof(uint64_t);
                                const bool haveAdjacentLoadedImage =
                                    readGuestU64(memory, adjacentLoadedImageSlot, adjacentLoadedImage);
                                if (!haveAdjacentLoadedImage ||
                                    adjacentLoadedImage == 0 ||
                                    adjacentLoadedImage == EFI_LOADED_IMAGE_PROTOCOL_ADDR) {
                                    adjacentLoadedImage = EFI_LOADED_IMAGE_PROTOCOL_ADDR;
                                    memory.Write(adjacentLoadedImageSlot,
                                                 reinterpret_cast<const uint8_t*>(&adjacentLoadedImage),
                                                 sizeof(adjacentLoadedImage));
                                    std::cout << "[EFI-STUB] SimpleFS.HandleProtocol restored adjacent LoadedImage context"
                                              << " slot=0x" << std::hex << adjacentLoadedImageSlot
                                              << " value=0x" << adjacentLoadedImage
                                              << " interfaceOut=0x" << interfaceOut
                                              << std::dec << std::endl;
                                    BootStageTrace::Event("EFI_SIMPLEFS_CONTEXT_RESTORED",
                                        "slot=" + BootStageTrace::Hex(adjacentLoadedImageSlot) +
                                        " value=" + BootStageTrace::Hex(adjacentLoadedImage) +
                                        " interfaceOut=" + BootStageTrace::Hex(interfaceOut));
                                }
                            }
                        } else if (interfaceOut != 0) {
                            const uint64_t nullInterface = 0;
                            memory.Write(interfaceOut,
                                         reinterpret_cast<const uint8_t*>(&nullInterface),
                                         sizeof(nullInterface));
                        }
                        uint64_t interfaceOutValue = 0;
                        const bool hasInterfaceOutValue =
                            interfaceOut != 0 && readGuestU64(memory, interfaceOut, interfaceOutValue);
                        const uint64_t efiStatus = protocolAddress != 0
                            ? EFI_STATUS_SUCCESS
                            : EFI_STATUS_NOT_FOUND;
                        const bool statusIsSuccess = efiStatus == EFI_STATUS_SUCCESS;
                        const bool statusIsError = efiStatus != EFI_STATUS_SUCCESS;
                        const bool statusCmpEqZero = efiStatus == 0;
                        const bool statusCmpLtZero = static_cast<int64_t>(efiStatus) < 0;
                        const bool interfaceOutMatchesExpected =
                            hasInterfaceOutValue && interfaceOutValue == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR;
                        const bool detailedHandleProtocolTrace = currentIP == 0x1CC0ULL;
                        if (detailedHandleProtocolTrace) {
                            std::cout << "[EFI-HP-CALL] callsite=0x" << std::hex << currentIP
                                      << " slot=" << std::dec << state_.currentSlot_
                                      << " callBR=b" << static_cast<int>(cachedInstruction_.GetSrc1())
                                      << " target=0x" << std::hex << originalBranchTarget
                                      << " preB0=0x" << branchRegistersBefore[0]
                                      << " b6=0x" << branchRegisterValue
                                      << " gp=0x" << state_.getCPUState().GetGR(1)
                                      << " sp=0x" << state_.getCPUState().GetGR(12)
                                      << " r8=0x" << state_.getCPUState().GetGR(8)
                                      << " predicates=" << predicateWindowSummary(state_.getCPUState())
                                      << " r32-r39=" << generalRegisterWindowSummary(state_.getCPUState(), 32, 8)
                                      << " interfaceOut=0x" << interfaceOut
                                      << " interfaceOutReadable=" << (hasInterfaceOutValue ? "true" : "false")
                                      << " interfaceOutValue=" << BootStageTrace::Hex(interfaceOutValue)
                                      << " interfaceOutBytes=" << readHexBytesPreview(memory, interfaceOut, 16)
                                      << " simpleFs=" << describeSimpleFileSystemProtocol(memory, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR)
                                      << std::dec << std::endl;
                        }
                        if (protocolAddress == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR &&
                            statusIsSuccess) {
                            postSimpleFsTraceBudget_ = 60;
                            postSimpleFsTraceActive_ = true;
                            postSimpleFsProtocolAddress_ = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR;
                        }
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, efiStatus);
                        std::cout << "[EFI-STUB] BootServices.HandleProtocol guid=0x"
                                  << std::hex << protocolGuid;
                        if (hasGuid) {
                            std::cout << " [" << formatEfiGuid(guid) << "]";
                        } else {
                            std::cout << " [unreadable]";
                        }
                        if (protocolAddress != 0) {
                            std::cout << " returned " << protocolName << "=0x"
                                      << protocolAddress << " via out=0x" << interfaceOut;
                        } else {
                            std::cout << " -> EFI_NOT_FOUND via out=0x" << interfaceOut;
                        }
                        if (interfaceOut != 0) {
                            std::cout << " outValue=";
                            if (hasInterfaceOutValue) {
                                std::cout << "0x" << interfaceOutValue;
                            } else {
                                std::cout << "unreadable";
                            }
                            std::cout << " outBytes="
                                      << readHexBytesPreview(memory, interfaceOut, 16);
                        }
                        std::cout << " handle=0x" << handle
                                  << " slot=" << std::dec << state_.currentSlot_
                                  << " callsite=0x" << std::hex << currentIP
                                  << " returnAddress=0x" << originalBranchTarget
                                  << " r8=0x" << state_.getCPUState().GetGR(8)
                                  << " argRegs=[r32=0x" << readCallerOutputRegister(state_.getCPUState(), 0)
                                  << ",r33=0x" << readCallerOutputRegister(state_.getCPUState(), 1)
                                  << ",r34=0x" << readCallerOutputRegister(state_.getCPUState(), 2)
                                  << ",r35=0x" << readCallerOutputRegister(state_.getCPUState(), 3)
                                  << ",r36=0x" << readCallerOutputRegister(state_.getCPUState(), 4)
                                  << ",r37=0x" << readCallerOutputRegister(state_.getCPUState(), 5)
                                  << "]"
                                  << std::dec
                                  << " statusIsSuccess=" << (statusIsSuccess ? "true" : "false")
                                  << " statusIsError=" << (statusIsError ? "true" : "false")
                                  << " statusCmpEqZero=" << (statusCmpEqZero ? "true" : "false")
                                  << " statusCmpLtZero=" << (statusCmpLtZero ? "true" : "false")
                                  << " interfaceOutReadable=" << (hasInterfaceOutValue ? "true" : "false")
                                  << " interfaceOutMatchesExpected="
                                  << (interfaceOutMatchesExpected ? "true" : "false");
                        if (zeroGuid) {
                            const uint64_t currentGp = state_.getCPUState().GetGR(1);
                            const int64_t guidMinusGp =
                                static_cast<int64_t>(protocolGuid) - static_cast<int64_t>(currentGp);
                            std::cout << " ZERO_PROTOCOL_GUID"
                                      << " gp=0x" << currentGp
                                      << " guidMinusGp=" << std::dec << guidMinusGp << std::hex
                                      << " guidBytes="
                                      << readHexBytesPreview(memory, protocolGuid, guid.size())
                                      << " nextBytes="
                                      << readHexBytesPreview(memory, protocolGuid + guid.size(), guid.size());
                        } else if (repairedZeroGuid) {
                            std::cout << " repairedZeroGuidAs=" << repairedGuidName;
                        }
                        if (protocolAddress == EFI_LOADED_IMAGE_PROTOCOL_ADDR) {
                            std::cout << " " << describeLoadedImageProtocol(memory, protocolAddress);
                        } else if (protocolAddress == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR) {
                            std::cout << " " << describeSimpleFileSystemProtocol(memory, protocolAddress)
                                      << " latestLoadedImage="
                                      << describeLoadedImageProtocol(memory, EFI_LOADED_IMAGE_PROTOCOL_ADDR)
                                      << " expectedSimpleFsTable=0x" << EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR
                                      << " simpleFsTableBytes32="
                                      << readHexBytesPreview(memory, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 32)
                                      << " expectedOpenVolumeDescriptor=0x" << EFI_OPEN_VOLUME_STUB_DESC_ADDR
                                      << " openVolumeDescriptorBytes32="
                                      << readHexBytesPreview(memory, EFI_OPEN_VOLUME_STUB_DESC_ADDR, 32)
                                      << " lastIndirectDescriptor=0x" << lastDescriptorAddress_
                                      << " lastIndirectDescriptorBytes32="
                                      << readHexBytesPreview(memory, lastDescriptorAddress_, 32);
                        }
                        std::cout << std::dec << std::endl;
                        logEfiServiceCall(memory, "BootServices.HandleProtocol", currentIP,
                                          EFI_HANDLE_PROTOCOL_STUB_DESC_ADDR, originalBranchTarget,
                                          state_.getCPUState().GetGR(8));
                        if (detailedHandleProtocolTrace) {
                            std::cout << "[EFI-HP-RET] normalizedNextIP=0x" << std::hex
                                      << normalizeBranchEntryIP(branchTarget)
                                      << " rawNextIP=0x" << branchTarget
                                      << " b0_before=0x" << branchRegistersBefore[0]
                                      << " b0_after=0x" << state_.getCPUState().GetBR(0)
                                      << " b6=0x" << branchRegistersBefore[6]
                                      << " gp=0x" << state_.getCPUState().GetGR(1)
                                      << " sp=0x" << state_.getCPUState().GetGR(12)
                                      << " r8=0x" << state_.getCPUState().GetGR(8)
                                      << " predicates=" << predicateWindowSummary(state_.getCPUState())
                                      << " r32-r39=" << generalRegisterWindowSummary(state_.getCPUState(), 32, 8)
                                      << " interfaceOut=0x" << interfaceOut
                                      << " interfaceOutValue=" << BootStageTrace::Hex(interfaceOutValue)
                                      << " interfaceOutBytes=" << readHexBytesPreview(memory, interfaceOut, 16)
                                      << " simpleFs=" << describeSimpleFileSystemProtocol(memory, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR)
                                      << " nextTraceBundles=20"
                                      << std::dec << std::endl;
                        }
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_OPEN_VOLUME_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        ++efiOpenVolumeCalls_;
                        if (efiOpenVolumeCalls_ == 1) {
                            std::cout << "[EFI-MILESTONE] first OpenVolume call callerIP=0x"
                                      << std::hex << currentIP << std::dec << std::endl;
                        }
                        uint64_t openVolumeSignature = 0;
                        uint64_t openVolumeBase = 0;
                        uint64_t openVolumeSize = 0;
                        auto* memoryObject = dynamic_cast<Memory*>(&memory);
                        memory.Read(EFI_BOOT_IMAGE_METADATA_ADDR,
                                    reinterpret_cast<uint8_t*>(&openVolumeSignature),
                                    sizeof(openVolumeSignature));
                        memory.Read(EFI_BOOT_IMAGE_METADATA_ADDR + 8,
                                    reinterpret_cast<uint8_t*>(&openVolumeBase),
                                    sizeof(openVolumeBase));
                        memory.Read(EFI_BOOT_IMAGE_METADATA_ADDR + 16,
                                    reinterpret_cast<uint8_t*>(&openVolumeSize),
                                    sizeof(openVolumeSize));
                        std::cout << "[EFI-FILE] OpenVolume metadata snapshot metadata=0x"
                                  << std::hex << EFI_BOOT_IMAGE_METADATA_ADDR
                                  << " this=0x" << reinterpret_cast<uintptr_t>(this)
                                  << " memoryRef=0x" << reinterpret_cast<uintptr_t>(&memory)
                                  << " memoryObj=0x" << reinterpret_cast<uintptr_t>(memoryObject)
                                  << " handoffProvided=" << (efiBootImageFromVmManager_ ? "yes" : "no")
                                  << " cachedBytes=0x" << efiBootImage_.size()
                                  << " signature=0x" << openVolumeSignature
                                  << " base=0x" << openVolumeBase
                                  << " size=0x" << openVolumeSize
                                  << std::dec << std::endl;
                        const uint64_t rootOut = readCallerOutputRegister(state_.getCPUState(), 1);
                        if (rootOut != 0) {
                            memory.Write(rootOut,
                                         reinterpret_cast<const uint8_t*>(&EFI_ROOT_FILE_PROTOCOL_ADDR),
                                         sizeof(EFI_ROOT_FILE_PROTOCOL_ADDR));
                        }
                        installFileProtocolTable(memory, EFI_ROOT_FILE_PROTOCOL_ADDR);
                        EfiFileHandle rootHandle;
                        rootHandle.protocolAddress = EFI_ROOT_FILE_PROTOCOL_ADDR;
                        rootHandle.path = "";
                        rootHandle.isDirectory = true;
                        if (ensureEfiBootFat(memory)) {
                            efiBootFat_->listDirectory("/", rootHandle.directoryEntries);
                        }
                        efiFileHandles_[EFI_ROOT_FILE_PROTOCOL_ADDR] = rootHandle;
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, rootOut != 0
                            ? EFI_STATUS_SUCCESS
                            : EFI_STATUS_UNSUPPORTED);
                        std::cout << "[EFI-STUB] SimpleFileSystem.OpenVolume rootOut=0x"
                                  << std::hex << rootOut;
                        if (rootOut != 0) {
                            std::cout << " -> FileProtocol=0x" << EFI_ROOT_FILE_PROTOCOL_ADDR;
                        } else {
                            std::cout << " -> EFI_UNSUPPORTED";
                        }
                        std::cout << std::dec << std::endl;
                        logEfiServiceCall(memory, "SimpleFS.OpenVolume", currentIP,
                                          EFI_OPEN_VOLUME_STUB_DESC_ADDR, originalBranchTarget,
                                          state_.getCPUState().GetGR(8));
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_FILE_OPEN_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiFileOpen(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "FileProtocol.Open", currentIP,
                                          EFI_FILE_OPEN_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_FILE_READ_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiFileRead(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "FileProtocol.Read", currentIP,
                                          EFI_FILE_READ_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_FILE_GET_INFO_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiFileGetInfo(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "FileProtocol.GetInfo", currentIP,
                                          EFI_FILE_GET_INFO_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_FILE_CLOSE_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiFileClose(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "FileProtocol.Close", currentIP,
                                          EFI_FILE_CLOSE_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_FILE_GET_POSITION_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiFileGetPosition(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "FileProtocol.GetPosition", currentIP,
                                          EFI_FILE_GET_POSITION_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_FILE_SET_POSITION_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiFileSetPosition(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "FileProtocol.SetPosition", currentIP,
                                          EFI_FILE_SET_POSITION_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_LOCATE_HANDLE_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiLocateHandle(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "BootServices.LocateHandle", currentIP,
                                          EFI_LOCATE_HANDLE_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_LOCATE_PROTOCOL_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiLocateProtocol(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "BootServices.LocateProtocol", currentIP,
                                          EFI_LOCATE_PROTOCOL_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_GET_MEMORY_MAP_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t status = handleEfiGetMemoryMap(memory);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "BootServices.GetMemoryMap", currentIP,
                                          EFI_GET_MEMORY_MAP_STUB_DESC_ADDR, originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_EXIT_BOOT_SERVICES_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t imageHandle =
                            readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t suppliedMapKey =
                            readCallerOutputRegister(state_.getCPUState(), 1);
                        const bool memoryMapAvailable =
                            efiMemoryMapInitialized_ && !efiMemoryMap_.empty() &&
                            efiGetMemoryMapCalls_ != 0;
                        const bool requestAccepted =
                            isEfiExitBootServicesRequestValid(
                                imageHandle, EFI_IMAGE_HANDLE, suppliedMapKey,
                                efiMemoryMapKey_, memoryMapAvailable,
                                efiExitBootServicesCalls_ != 0);
                        uint32_t systemTableCrc32 = 0;
                        const bool systemTableTransitioned = requestAccepted &&
                            transitionEfiSystemTableForExit(memory, systemTableCrc32);
                        const bool accepted = requestAccepted && systemTableTransitioned;
                        const uint64_t status = accepted
                            ? EFI_STATUS_SUCCESS
                            : requestAccepted
                                ? EFI_STATUS_DEVICE_ERROR
                                : EFI_STATUS_INVALID_PARAMETER;
                        if (accepted) {
                            ++efiExitBootServicesCalls_;
                        }
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        std::cout << "[EFI-MILESTONE] ExitBootServices image=0x"
                                  << std::hex << imageHandle
                                  << " suppliedKey=0x" << suppliedMapKey
                                  << " currentKey=0x" << efiMemoryMapKey_
                                  << " mapAvailable=" << std::boolalpha << memoryMapAvailable
                                  << " requestValid=" << requestAccepted
                                  << " systemTableTransitioned=" << systemTableTransitioned
                                  << " systemTableCrc32=0x" << systemTableCrc32
                                  << " accepted=" << accepted
                                  << " status=" << efiStatusName(status)
                                  << std::dec << std::noboolalpha << std::endl;
                        logEfiServiceCall(memory, "BootServices.ExitBootServices", currentIP,
                                          EFI_EXIT_BOOT_SERVICES_STUB_DESC_ADDR, originalBranchTarget,
                                          status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        (branchTarget == EFI_LOAD_IMAGE_STUB_CODE_ADDR ||
                         branchTarget == EFI_START_IMAGE_STUB_CODE_ADDR)) {
                        handledFirmwareCallStub = true;
                        const bool loadImage = branchTarget == EFI_LOAD_IMAGE_STUB_CODE_ADDR;
                        if (loadImage) {
                            ++efiLoadImageCalls_;
                        } else {
                            ++efiStartImageCalls_;
                        }
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        const uint64_t status = loadImage
                            ? handleEfiLoadImage(memory)
                            : EFI_STATUS_UNSUPPORTED;
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, loadImage ? "BootServices.LoadImage" : "BootServices.StartImage", currentIP,
                                          loadImage ? EFI_LOAD_IMAGE_STUB_DESC_ADDR : EFI_START_IMAGE_STUB_DESC_ADDR,
                                          originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_TEXT_OUTPUT_STRING_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t stringAddress = readCallerOutputRegister(state_.getCPUState(), 1);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_SUCCESS);
                        ++efiTextOutputCalls_;
                        const bool emitVerboseTextOutputTrace =
                            !shouldSuppressVerboseTrace();
                        if (emitVerboseTextOutputTrace) {
                            std::cout << "[EFI-STUB] SimpleTextOut.OutputString this=0x"
                                      << std::hex << thisProtocol
                                      << " string=0x" << stringAddress;
                        }
                        const std::string preview = readUtf16Preview(memory, stringAddress);
                        if (emitVerboseTextOutputTrace && !preview.empty()) {
                            std::cout << " \"" << preview << "\"";
                        }
                        if (emitVerboseTextOutputTrace) {
                            std::cout << " utf16="
                                      << readUtf16CodeUnitPreview(memory, stringAddress, 16);
                        }
                        uint64_t consoleAddress = 0;
                        if (mirrorTextToVmConsole(memory, preview, consoleAddress)) {
                            ++efiTextOutputMirrored_;
                            if (emitVerboseTextOutputTrace) {
                                std::cout << " mirroredToConsole=0x" << consoleAddress;
                            }
                        } else if (emitVerboseTextOutputTrace) {
                            std::cout << " consoleMirror=unavailable";
                        }
                        uint64_t framebufferAddress = 0;
                        if (mirrorTextToFramebuffer(memory, preview, efiTextOutputCalls_, framebufferAddress)) {
                            ++efiTextOutputFramebuffer_;
                            if (emitVerboseTextOutputTrace) {
                                std::cout << " mirroredToFramebuffer=0x" << framebufferAddress;
                            }
                        } else if (emitVerboseTextOutputTrace) {
                            std::cout << " framebufferMirror=unavailable";
                        }
                        {
                            std::ostringstream ctx;
                            ctx << "path=SimpleTextOut.OutputString"
                                << " this=" << BootStageTrace::Hex(thisProtocol)
                                << " stringAddress=" << BootStageTrace::Hex(stringAddress)
                                << " text=\"" << preview << "\""
                                << " consoleMirror=" << BootStageTrace::Hex(consoleAddress)
                                << " framebufferMirror=" << BootStageTrace::Hex(framebufferAddress)
                                << " calls=" << efiTextOutputCalls_;
                            BootStageTrace::Stage(140, "First console/GOP/serial output observed", ctx.str());
                            BootStageTrace::Event("VISIBLE_OUTPUT", ctx.str());
                        }
                        if (emitVerboseTextOutputTrace) {
                            std::cout << " -> EFI_SUCCESS" << std::dec << std::endl;
                        }
                        logEfiServiceCall(memory, "SimpleTextOut.OutputString", currentIP,
                                          EFI_TEXT_OUTPUT_STRING_STUB_DESC_ADDR, originalBranchTarget,
                                          EFI_STATUS_SUCCESS);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_TEXT_OUTPUT_QUERY_MODE_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t modeNumber = readCallerOutputRegister(state_.getCPUState(), 1);
                        const uint64_t columnsAddress = readCallerOutputRegister(state_.getCPUState(), 2);
                        const uint64_t rowsAddress = readCallerOutputRegister(state_.getCPUState(), 3);
                        constexpr uint64_t kTextModeColumns = 80;
                        constexpr uint64_t kTextModeRows = 25;
                        const uint64_t memorySize = static_cast<uint64_t>(memory.GetTotalSize());
                        const auto validOutput = [memorySize](uint64_t address) {
                            return address != 0 && address <= memorySize &&
                                   sizeof(uint64_t) <= memorySize - address;
                        };
                        uint64_t status = EFI_STATUS_SUCCESS;
                        if (thisProtocol != EFI_TEXT_OUTPUT_PROTOCOL_ADDR || modeNumber != 0 ||
                            !validOutput(columnsAddress) || !validOutput(rowsAddress)) {
                            status = modeNumber == 0 ? EFI_STATUS_INVALID_PARAMETER : EFI_STATUS_UNSUPPORTED;
                        } else {
                            try {
                                memory.Write(columnsAddress,
                                             reinterpret_cast<const uint8_t*>(&kTextModeColumns),
                                             sizeof(kTextModeColumns));
                                memory.Write(rowsAddress,
                                             reinterpret_cast<const uint8_t*>(&kTextModeRows),
                                             sizeof(kTextModeRows));
                            } catch (const std::exception&) {
                                status = EFI_STATUS_INVALID_PARAMETER;
                            }
                        }
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, status);
                        logEfiServiceCall(memory, "SimpleTextOut.QueryMode", currentIP,
                                          EFI_TEXT_OUTPUT_QUERY_MODE_STUB_DESC_ADDR,
                                          originalBranchTarget, status);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_SET_MEM_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        ++efiSetMemCalls_;
                        const uint64_t buffer = readCallerOutputRegister(state_.getCPUState(), 0);
                        const uint64_t size = readCallerOutputRegister(state_.getCPUState(), 1);
                        const uint8_t value = static_cast<uint8_t>(
                            readCallerOutputRegister(state_.getCPUState(), 2));
                        const uint64_t memorySize = static_cast<uint64_t>(memory.GetTotalSize());
                        const bool validRange = size == 0 ||
                            (memorySize != 0 && buffer != 0 && buffer < memorySize &&
                             size <= memorySize - buffer);
                        bool writeSucceeded = validRange;
                        if (validRange && size != 0) {
                            std::array<uint8_t, 0x1000> fill{};
                            fill.fill(value);
                            uint64_t written = 0;
                            while (written < size) {
                                const size_t chunk = static_cast<size_t>(
                                    std::min<uint64_t>(fill.size(), size - written));
                                try {
                                    memory.Write(buffer + written, fill.data(), chunk);
                                } catch (const std::exception& exception) {
                                    writeSucceeded = false;
                                    std::cerr << "[EFI-STUB] BootServices.SetMem rejected write"
                                              << " Buffer=0x" << std::hex << buffer
                                              << " Size=0x" << size
                                              << " Value=0x" << static_cast<unsigned>(value)
                                              << " offset=0x" << written
                                              << " reason=\"" << exception.what() << "\""
                                              << std::dec << std::endl;
                                    break;
                                }
                                written += chunk;
                            }
                        }
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        std::cout << "[EFI-STUB] BootServices.SetMem Buffer=0x"
                                  << std::hex << buffer
                                  << " Size=0x" << size
                                  << " Value=0x" << static_cast<unsigned>(value)
                                  << " valid=" << (validRange ? "yes" : "no")
                                  << " completed=" << (writeSucceeded ? "yes" : "no")
                                  << " memorySize=0x" << memorySize
                                  << std::dec << std::endl;
                        logEfiVoidServiceCall(memory, "BootServices.SetMem", currentIP,
                                              EFI_SET_MEM_STUB_DESC_ADDR, originalBranchTarget);
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_SUCCESS_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const bool freePoolCall =
                            efiBootServiceKindForField(lastEfiDescriptorFieldAddress_) ==
                                EfiBootServiceKind::FreePool ||
                            state_.getCPUState().GetGR(9) == EFI_BOOT_SERVICES_ADDR + 0x48;
                        if (freePoolCall) {
                            const uint64_t status = handleEfiFreePool(memory);
                            branchTarget = currentIP + 16;
                            state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                            state_.getCPUState().SetGR(8, status);
                            logEfiServiceCall(memory, "BootServices.FreePool", currentIP,
                                              EFI_SUCCESS_STUB_DESC_ADDR, originalBranchTarget,
                                              status);
                        } else {
                        ++efiGenericSuccessCalls_;
                        const CPUState& cpu = state_.getCPUState();
                        // `r8` is the EFI return status here, not a descriptor pointer.
                        // Use the actual stub code target to describe/log the call.
                        const uint64_t descriptorCandidate =
                            efiDescriptorForCodePointer(originalBranchTarget);
                        const uint64_t slotCandidate = cpu.GetGR(9);
                        const uint64_t receiverCandidate = readCallerOutputRegister(cpu, 0);
                        const uint64_t r14Candidate = cpu.GetGR(14);
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_SUCCESS);
                        std::cout << "[EFI-STUB] generic success service callsite=0x"
                                  << std::hex << currentIP
                                  << " target=0x" << originalBranchTarget
                                  << " descriptorCandidate=0x" << descriptorCandidate;
                        std::string description = describeEfiDescriptor(descriptorCandidate);
                        if (!description.empty()) {
                            std::cout << " [" << description << "]";
                        }
                        std::cout << " slotCandidate[r9]=0x" << slotCandidate;
                        description = describeEfiTableSlot(slotCandidate);
                        if (!description.empty()) {
                            std::cout << " [" << description << "]";
                        }
                        std::cout << " receiver[r32]=0x" << receiverCandidate;
                        description = describeEfiTableSlot(receiverCandidate);
                        if (!description.empty()) {
                            std::cout << " [" << description << "]";
                        }
                        std::cout << " r14=0x" << r14Candidate;
                        description = describeEfiTableSlot(r14Candidate);
                        if (!description.empty()) {
                            std::cout << " [" << description << "]";
                        }
                        std::cout << " -> EFI_SUCCESS" << std::dec << std::endl;
                        logEfiServiceCall(memory, "EFI.GenericSuccess", currentIP,
                                          descriptorCandidate, originalBranchTarget,
                                          EFI_STATUS_SUCCESS);
                        }
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        isZeroFilledEfiHandoffBundle(memory, branchTarget)) {
                        handledFirmwareCallStub = true;
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        state_.getCPUState().SetGR(8, EFI_STATUS_SUCCESS);
                        std::cout << "[EFI-STUB] indirect br.call target 0x"
                                  << std::hex << originalBranchTarget
                                  << " is zero-filled handoff memory; returning EFI_SUCCESS"
                                  << std::dec << std::endl;
                    } else if (!cachedInstruction_.HasBranchTarget() &&
                        branchTarget == EFI_UNSUPPORTED_STUB_CODE_ADDR) {
                        handledFirmwareCallStub = true;
                        const uint64_t tableSlotCandidate = state_.getCPUState().GetGR(37);
                        // A synthetic handoff may reuse one generic
                        // unsupported plabel for several Boot Services
                        // fields.  The authentic IA-64 ABI does not pass the
                        // table field as an argument: GR37 is only the
                        // caller's sixth output argument.  Prefer the field
                        // address observed when the descriptor was loaded,
                        // and retain the old explicit field value as a test
                        // and legacy-call fallback.
                        const uint64_t loadedFieldCandidate =
                            isEfiBootServicesFieldAddress(lastEfiDescriptorFieldAddress_)
                                ? lastEfiDescriptorFieldAddress_
                                : 0;
                        const uint64_t dispatchField = loadedFieldCandidate != 0
                            ? loadedFieldCandidate
                            : (isEfiBootServicesFieldAddress(tableSlotCandidate)
                                   ? tableSlotCandidate
                                   : 0);
                        const EfiBootServiceKind dispatchKind =
                            efiBootServiceKindForField(dispatchField);
                        const bool allocatePagesSlot =
                            dispatchKind == EfiBootServiceKind::AllocatePages;
                        branchTarget = currentIP + 16;
                        state_.getCPUState().SetBR(cachedInstruction_.GetDst(), branchTarget);
                        if (allocatePagesSlot) {
                            const uint64_t status = handleEfiAllocatePages(memory);
                            state_.getCPUState().SetGR(8, status);
                            std::cout << "[EFI-STUB] firmware service target 0x"
                                      << std::hex << originalBranchTarget
                                      << " slot=0x" << dispatchField
                                      << " [BootServices.AllocatePages] -> status=0x"
                                      << status << std::dec << std::endl;
                            logEfiServiceCall(memory, "BootServices.AllocatePages", currentIP,
                                              EFI_UNSUPPORTED_STUB_DESC_ADDR, originalBranchTarget,
                                              status);
                        } else {
                            const bool freePagesSlot =
                                dispatchKind == EfiBootServiceKind::FreePages;
                            const bool raiseTplSlot =
                                dispatchKind == EfiBootServiceKind::RaiseTPL;
                            const bool restoreTplSlot =
                                dispatchKind == EfiBootServiceKind::RestoreTPL ||
                                currentIP == 0x2E620ULL;
                            const bool installProtocolSlot =
                                dispatchKind == EfiBootServiceKind::InstallProtocolInterface ||
                                currentIP == 0x2E480ULL;
                            if (raiseTplSlot) {
                                const uint64_t newTpl =
                                    readCallerOutputRegister(state_.getCPUState(), 0);
                                const uint64_t previousTpl = efiCurrentTpl_;
                                efiCurrentTpl_ = newTpl;
                                state_.getCPUState().SetGR(8, previousTpl);
                                std::cout << "[EFI-STUB] BootServices.RaiseTPL NewTpl=0x"
                                          << std::hex << newTpl
                                          << " PreviousTpl=0x" << previousTpl
                                          << std::dec << std::endl;
                                logEfiServiceCall(memory, "BootServices.RaiseTPL", currentIP,
                                                  EFI_UNSUPPORTED_STUB_DESC_ADDR, originalBranchTarget,
                                                  previousTpl);
                            } else if (restoreTplSlot) {
                                const uint64_t oldTpl =
                                    readCallerOutputRegister(state_.getCPUState(), 0);
                                efiCurrentTpl_ = oldTpl;
                                logEfiVoidServiceCall(memory, "BootServices.RestoreTPL", currentIP,
                                                      EFI_UNSUPPORTED_STUB_DESC_ADDR, originalBranchTarget);
                            } else if (installProtocolSlot) {
                                const uint64_t status = handleEfiInstallProtocolInterface(memory);
                                state_.getCPUState().SetGR(8, status);
                                logEfiServiceCall(memory, "BootServices.InstallProtocolInterface", currentIP,
                                                  EFI_UNSUPPORTED_STUB_DESC_ADDR, originalBranchTarget,
                                                  status);
                                std::cout << "[EFI-STUB] BootServices.InstallProtocolInterface"
                                          << " -> status=0x" << std::hex << status
                                          << " (" << efiStatusName(status) << ")"
                                          << std::dec << std::endl;
                            } else {
                                ++efiGenericUnsupportedCalls_;
                                if (dispatchKind == EfiBootServiceKind::FreePages) {
                                    ++efiFreePagesCalls_;
                                }
                                if (dispatchKind == EfiBootServiceKind::CopyMem) {
                                    ++efiCopyMemCalls_;
                                }
                                state_.getCPUState().SetGR(8, EFI_STATUS_UNSUPPORTED);
                            }
                            if (!raiseTplSlot && !restoreTplSlot && !installProtocolSlot) {
                                const char* serviceName =
                                    efiBootServiceKindName(dispatchKind);
                                const std::string serviceLogName = serviceName != nullptr
                                    ? std::string("BootServices.") + serviceName + " (unsupported)"
                                    : "EFI.Unsupported";
                                std::cout << "[EFI-STUB] unsupported firmware service target 0x"
                                          << std::hex << originalBranchTarget
                                          << " slot=0x" << dispatchField
                                          << (freePagesSlot ? " [BootServices.FreePages]" : "")
                                          << " -> EFI_UNSUPPORTED" << std::dec << std::endl;
                                logEfiServiceCall(memory, serviceLogName.c_str(),
                                                  currentIP,
                                                  EFI_UNSUPPORTED_STUB_DESC_ADDR, originalBranchTarget,
                                                  EFI_STATUS_UNSUPPORTED);
                            }
                        }
                    } else {
                        const bool traceRegisterConfigCallsite =
                            shouldEmitGpRelativeDataDiag() &&
                            isRegisterConfigCallsite(currentIP);
                        std::array<uint64_t, 6> registerConfigOutgoingArgs{};
                        if (traceRegisterConfigCallsite) {
                            for (size_t i = 0; i < registerConfigOutgoingArgs.size(); ++i) {
                                registerConfigOutgoingArgs[i] =
                                    readCallerOutputRegister(state_.getCPUState(), i);
                            }
                        }
                        if (traceRegisterConfigCallsite) {
                            const CPUState& callCpu = state_.getCPUState();
                            std::ostringstream trace;
                            trace << "[REGCFG-CALL]"
                                  << " callsite=0x" << std::hex << currentIP
                                  << " r1=0x" << callCpu.GetGR(1)
                                  << " outgoing=["
                                  << "r32=0x" << registerConfigOutgoingArgs[0]
                                  << ",r33=0x" << registerConfigOutgoingArgs[1]
                                  << ",r34=0x" << registerConfigOutgoingArgs[2]
                                  << ",r35=0x" << registerConfigOutgoingArgs[3]
                                  << ",r36=0x" << registerConfigOutgoingArgs[4]
                                  << ",r37=0x" << registerConfigOutgoingArgs[5]
                                  << "]"
                                  << " callee=["
                                  << "r32=0x" << callCpu.GetGR(32)
                                  << ",r33=0x" << callCpu.GetGR(33)
                                  << ",r34=0x" << callCpu.GetGR(34)
                                  << "]"
                                  << " arg0Bytes=" << (isLikelyGuestPointer(memory, registerConfigOutgoingArgs[0])
                                                      ? readHexBytesPreviewRaw(memory, registerConfigOutgoingArgs[0], 32)
                                                      : std::string())
                                  << " arg1Bytes=" << (isLikelyGuestPointer(memory, registerConfigOutgoingArgs[1])
                                                      ? readHexBytesPreviewRaw(memory, registerConfigOutgoingArgs[1], 32)
                                                      : std::string())
                                  << " arg2Bytes=" << (isLikelyGuestPointer(memory, registerConfigOutgoingArgs[2])
                                                      ? readHexBytesPreviewRaw(memory, registerConfigOutgoingArgs[2], 32)
                                                      : std::string())
                                  << " arg3Bytes=" << (isLikelyGuestPointer(memory, registerConfigOutgoingArgs[3])
                                                      ? readHexBytesPreviewRaw(memory, registerConfigOutgoingArgs[3], 32)
                                                      : std::string())
                                  << " arg4Bytes=" << (isLikelyGuestPointer(memory, registerConfigOutgoingArgs[4])
                                                      ? readHexBytesPreviewRaw(memory, registerConfigOutgoingArgs[4], 32)
                                                      : std::string())
                                  << " arg5Bytes=" << (isLikelyGuestPointer(memory, registerConfigOutgoingArgs[5])
                                                      ? readHexBytesPreviewRaw(memory, registerConfigOutgoingArgs[5], 32)
                                                      : std::string())
                                  << std::dec;
                            std::cout << trace.str() << std::endl;
                            pendingRegisterConfigEntryTarget_ = normalizeBranchEntryIP(branchTarget);
                            pendingRegisterConfigEntryCallsite_ = currentIP;
                            pendingRegisterConfigEntryArmed_ = true;
                        }
                    }
                    isBranch = true;
                }
                break;
                
            case InstructionType::BR_RET:
                if (livePredicateTrue) {
                    branchTarget = branchRegisterValue;
                    isBranch = true;
                }
                break;

            case InstructionType::BR_CLOOP:
                if (livePredicateTrue && cachedInstruction_.HasBranchTarget() &&
                    state_.getCPUState().GetAR(65) != 0) {
                    branchTarget = cachedInstruction_.GetBranchTarget();
                    isBranch = true;
                }
                break;

            case InstructionType::BR_CTOP:
                {
                    moduloLoopResult = state_.getCPUState().ExecuteBrCTop();
                    moduloLoopStateExecuted = true;
                    if (moduloLoopResult.branchTaken && cachedInstruction_.HasBranchTarget()) {
                        branchTarget = cachedInstruction_.GetBranchTarget();
                        isBranch = true;
                    }
                }
                break;

            case InstructionType::BR_CEXIT:
                {
                    moduloLoopResult = state_.getCPUState().ExecuteBrCExit();
                    moduloLoopStateExecuted = true;
                    if (moduloLoopResult.branchTaken && cachedInstruction_.HasBranchTarget()) {
                        branchTarget = cachedInstruction_.GetBranchTarget();
                        isBranch = true;
                    }
                }
                break;
                
            default:
                break;
        }

        if (moduloLoopStateExecuted) {
            static uint64_t moduloLoopTraceCount = 0;
            const uint64_t traceIndex = moduloLoopTraceCount++;
            if (traceIndex < 128 || (traceIndex % 4096) == 0) {
                std::ostringstream trace;
                trace << "ip=" << BootStageTrace::Hex(currentIP)
                      << " slot=" << state_.currentSlot_
                      << " template=" << static_cast<unsigned>(state_.currentBundle_.templateType)
                      << " raw41=" << BootStageTrace::Hex(cachedInstruction_.GetRawBits())
                      << " qp=p" << static_cast<unsigned>(cachedInstruction_.GetPredicate())
                      << " iteration=" << traceIndex
                      << " lc=" << BootStageTrace::Hex(moduloLoopResult.lcBefore)
                      << "->" << BootStageTrace::Hex(moduloLoopResult.lcAfter)
                      << " ec=" << BootStageTrace::Hex(moduloLoopResult.ecBefore)
                      << "->" << BootStageTrace::Hex(moduloLoopResult.ecAfter)
                      << " rrb.gr=" << BootStageTrace::Hex((moduloLoopResult.cfmBefore >> 18) & 0x7F)
                      << "->" << BootStageTrace::Hex((moduloLoopResult.cfmAfter >> 18) & 0x7F)
                      << " rrb.fr=" << BootStageTrace::Hex((moduloLoopResult.cfmBefore >> 25) & 0x7F)
                      << "->" << BootStageTrace::Hex((moduloLoopResult.cfmAfter >> 25) & 0x7F)
                      << " rrb.pr=" << BootStageTrace::Hex((moduloLoopResult.cfmBefore >> 32) & 0x3F)
                      << "->" << BootStageTrace::Hex((moduloLoopResult.cfmAfter >> 32) & 0x3F)
                      << " pr63=" << (moduloLoopResult.pr63Before ? 1 : 0)
                      << "->" << (moduloLoopResult.pr63After ? 1 : 0)
                      << " pr.mask=" << BootStageTrace::Hex(moduloLoopResult.prMaskBefore)
                      << "->" << BootStageTrace::Hex(moduloLoopResult.prMaskAfter)
                      << " rotated=" << (moduloLoopResult.rotated ? 1 : 0)
                      << " branch=" << (moduloLoopResult.branchTaken ? "taken" : "fallthrough")
                      << " target=" << BootStageTrace::Hex(branchTarget);
                std::cout << "[IA64-BRCTOP] " << trace.str() << std::endl;
                BootStageTrace::Event("IA64_BRCTOP", trace.str());
            }
        }

        if (traceA5d && branchInstruction && !isBranch) {
            // A false-predicate conditional branch does not enter the normal
            // branch path, but its skipped decision is essential evidence at
            // the A5D sentinel.  Log the statically decoded target and the
            // post-instruction predicates so the trace distinguishes
            // fall-through from an omitted/incorrect branch.
            const CPUState& traceCPU = state_.getCPUState();
            std::ostringstream trace;
            trace << "cycle=" << traceCPU.GetAR(44)
                  << " ip=" << BootStageTrace::Hex(currentIP)
                  << " slot=" << state_.currentSlot_
                  << " kind=skipped"
                  << " target=" << BootStageTrace::Hex(branchTargetValue)
                  << " rawTarget=" << BootStageTrace::Hex(branchTargetValue)
                  << " pred=p" << static_cast<unsigned>(predicate)
                  << " livePred=" << (livePredicateTrue ? 1 : 0)
                  << " p6=" << traceCPU.GetPR(6) << " p7=" << traceCPU.GetPR(7)
                  << " r33=" << BootStageTrace::Hex(traceCPU.GetGR(33))
                  << " r38=" << BootStageTrace::Hex(traceCPU.GetGR(38));
            std::cout << "[IA64-A5D] branch-skip " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_A5D_BRANCH_SKIP", trace.str());
        }

        // Direct calls/branches can also land on IA-64 function descriptors.
        // Resolve those before stub dispatch so imported EFI entry points jump
        // to code rather than executing the descriptor payload as a bundle.
        if (isBranch && branchTarget != 0) {
            uint64_t resolvedCode = 0;
            uint64_t resolvedGp = 0;
            if (tryResolveIa64FunctionDescriptor(memory, branchTarget, resolvedCode, resolvedGp) &&
                resolvedCode != branchTarget) {
                const uint64_t oldGp = state_.getCPUState().GetGR(1);
                if (resolvedGp != 0 && resolvedGp != oldGp) {
                    ++gpSwitchCount_;
                    state_.getCPUState().SetGR(1, resolvedGp);
                }
                lastDescriptorAddress_ = branchTarget;
                lastDescriptorCode_ = resolvedCode;
                lastDescriptorGp_ = resolvedGp;
                std::cout << "[IA64-DESC] direct branch target descriptor=0x" << std::hex
                          << branchTarget
                          << " resolvedCode=0x" << resolvedCode
                          << " descriptorGp=0x" << resolvedGp
                          << " oldR1=0x" << oldGp
                          << " newR1=0x" << state_.getCPUState().GetGR(1)
                          << std::dec << std::endl;
                branchTarget = resolvedCode;
            }
        }

        // Descriptor resolution mirrors the callee GP into r38 for ordinary
        // IA-64 calls. Synthetic EFI services execute and return within this
        // dispatcher, so the caller-visible r38 must survive the service call.
        // The caller may use r38 as an outer return link after it restores r1.
        if (handledFirmwareCallStub &&
            cachedInstruction_.GetType() == InstructionType::BR_CALL) {
            state_.getCPUState().SetGR(38, r38BeforeBranch);
        }
        
        // Keep non-branch predicate execution on the instruction-group snapshot,
        // while branches use the current predicate state for boot-critical flow.
        if (moduloLoopBranch ||
            (branchInstruction && livePredicateTrue) ||
            (!branchInstruction && snapshotPredicateTrue)) {
            if (moduloLoopStateExecuted) {
                // br.ctop/br.cexit already performed the complete modulo-loop
                // state transition while forming the branch decision.
            } else if (callLooksLikeCountedLoop) {
                if (state_.getCPUState().GetAR(65) != 0) {
                    state_.getCPUState().SetAR(65, state_.getCPUState().GetAR(65) - 1);
                }
            } else {
                if (!handledFirmwareCallStub) {
                    if (executeInstruction(memory, cachedInstruction_, true)) {
                        hasCachedInstruction_ = false;
                        return ISAExecutionResult::CONTINUE;
                    }
                }
            }
        } else if (!branchInstruction) {
            // Predicate writes are observed from the instruction-group snapshot,
            // but nullified .unc compares and reciprocal estimates still have
            // architectural predicate-output effects.
            cachedInstruction_.ApplyNullification(state_.getCPUState());
        }

        if (traceA5d && cachedInstruction_.GetType() == InstructionType::POPCNT) {
            const CPUState& traceCPU = state_.getCPUState();
            std::ostringstream trace;
            trace << "cycle=" << traceCPU.GetAR(44)
                  << " ip=" << BootStageTrace::Hex(currentIP)
                  << " slot=" << state_.currentSlot_
                  << " input=" << BootStageTrace::Hex(traceCPU.GetGR(cachedInstruction_.GetSrc1()))
                  << " result=" << BootStageTrace::Hex(traceCPU.GetGR(cachedInstruction_.GetDst()))
                  << " dst=r" << static_cast<unsigned>(cachedInstruction_.GetDst())
                  << " pred=p" << static_cast<unsigned>(predicate)
                  << " livePred=" << (livePredicateTrue ? 1 : 0)
                  << " p6=" << traceCPU.GetPR(6) << " p7=" << traceCPU.GetPR(7)
                  << " r33=" << BootStageTrace::Hex(traceCPU.GetGR(33))
                  << " r38=" << BootStageTrace::Hex(traceCPU.GetGR(38));
            std::cout << "[IA64-A5D] popcnt " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_A5D_POPCNT", trace.str());
        }

        // Handle branch after execution
        if (isBranch) {
            if (BootStageTrace::StageNeeded(120)) {
                const char* branchKind = "branch";
                if (cachedInstruction_.GetType() == InstructionType::BR_CALL) {
                    branchKind = "call";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_RET) {
                    branchKind = "return";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_COND) {
                    branchKind = "conditional";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_CLOOP) {
                    branchKind = "counted-loop";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_CTOP) {
                    branchKind = "modulo-counted-top";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_CEXIT) {
                    branchKind = "modulo-counted-exit";
                }
                std::ostringstream ctx;
                ctx << "kind=" << branchKind
                    << " callerIP=" << BootStageTrace::Hex(currentIP)
                    << " slot=" << state_.currentSlot_
                    << " srcBR=b" << static_cast<int>(cachedInstruction_.GetSrc1())
                    << " srcValue=" << BootStageTrace::Hex(branchRegisterValue)
                    << " dstBR=b" << static_cast<int>(cachedInstruction_.GetDst())
                    << " target=" << BootStageTrace::Hex(branchTarget)
                    << " normalized=" << BootStageTrace::Hex(normalizeBranchEntryIP(branchTarget))
                    << " predicate=p" << static_cast<int>(predicate)
                    << " livePredicate=" << (livePredicateTrue ? "true" : "false")
                    << " oldR1=" << BootStageTrace::Hex(gpBeforeBranch)
                    << " newR1=" << BootStageTrace::Hex(state_.getCPUState().GetGR(1))
                    << " oldBRs=[";
                for (size_t i = 0; i < branchRegistersBefore.size(); ++i) {
                    if (i != 0) {
                        ctx << ',';
                    }
                    ctx << 'b' << i << '=' << BootStageTrace::Hex(branchRegistersBefore[i]);
                }
                ctx << "] newBRs=[";
                for (size_t i = 0; i < branchRegistersBefore.size(); ++i) {
                    if (i != 0) {
                        ctx << ',';
                    }
                    ctx << 'b' << i << '=' << BootStageTrace::Hex(state_.getCPUState().GetBR(i));
                }
                ctx << "]"
                    << " disasm=\"" << decodeResult.disassembly << "\" "
                    << cpuSummary(state_.getCPUState());
                BootStageTrace::Stage(120, "First branch/call observed", ctx.str());
                if (cachedInstruction_.GetType() == InstructionType::BR_CALL) {
                    BootStageTrace::EventOnce("FIRST_CALL_OBSERVED", ctx.str());
                }
            }
            if (cachedInstruction_.GetType() == InstructionType::BR_RET &&
                livePredicateTrue && branchTarget == 0) {
                std::cout << "[EFI-STUB] top-level br.ret b0 reached zero return address; halting EFI app"
                          << std::endl;
                std::cout << "[EFI-MILESTONE] EFI app returned before kernel handoff; "
                          << "ConsoleOut.OutputString calls=" << efiTextOutputCalls_
                          << ", mirroredToVmConsole=" << efiTextOutputMirrored_
                          << ", mirroredToFramebuffer=" << efiTextOutputFramebuffer_
                          << ", SimpleFS.OpenVolume calls=" << efiOpenVolumeCalls_
                          << ", SimpleFS.HandleProtocol returns=" << efiSimpleFsProtocolReturns_
                          << ", genericSuccessServices=" << efiGenericSuccessCalls_
                          << ", genericUnsupportedServices=" << efiGenericUnsupportedCalls_
                          << ", zeroGuidHandleProtocolCalls=" << efiZeroGuidProtocolCalls_
                          << ", HandleProtocol=" << efiHandleProtocolCalls_
                          << ", LocateHandle=" << efiLocateHandleCalls_
                          << ", LocateProtocol=" << efiLocateProtocolCalls_
                          << ", GetMemoryMap=" << efiGetMemoryMapCalls_
                          << ", ExitBootServices=" << efiExitBootServicesCalls_
                          << ", AllocatePool=" << efiAllocatePoolCalls_
                          << ", AllocatePages=" << efiAllocatePagesCalls_
                          << ", FreePages=" << efiFreePagesCalls_
                          << ", FreePool=" << efiFreePoolCalls_
                          << ", CopyMem=" << efiCopyMemCalls_
                          << ", LoadImage=" << efiLoadImageCalls_
                          << ", StartImage=" << efiStartImageCalls_
                          << ", SetMem=" << efiSetMemCalls_
                          << ", File.Open=" << efiFileOpenCalls_
                          << ", File.Read=" << efiFileReadCalls_
                          << ", File.GetInfo=" << efiFileGetInfoCalls_
                          << ", File.Close=" << efiFileCloseCalls_
                          << ", File.SetPosition=" << efiFileSetPositionCalls_
                          << ", File.GetPosition=" << efiFileGetPositionCalls_
                          << ", ReadKeyStroke=" << efiReadKeyStrokeCalls_
                          << " (EFI_NOT_READY=" << efiReadKeyStrokeNotReadyCalls_
                          << ", EFI_SUCCESS=" << efiReadKeyStrokeSuccessCalls_ << ")"
                          << ", ReadKeyStrokeEx=" << efiReadKeyStrokeExCalls_
                          << " (EFI_NOT_READY=" << efiReadKeyStrokeExNotReadyCalls_
                          << ", EFI_SUCCESS=" << efiReadKeyStrokeExSuccessCalls_ << ")"
                          << ", WaitForEvent=" << efiWaitForEventCalls_
                          << ", CheckEvent=" << efiCheckEventCalls_
                          << ", totalFileBytesRead=0x" << std::hex << efiTotalFileBytesRead_ << std::dec
                          << ", descriptorCalls=" << descriptorCallCount_
                          << ", gpSwitches=" << gpSwitchCount_
                          << ", suspiciousGP=" << suspiciousGpCount_
                          << ", unknownRegionCalls=" << unknownRegionCallCount_
                          << ", recoveredLoadStores=" << recoveredLoadStoreCount_
                          << ". Missing next milestone: kernel handoff; if OpenVolume remains 0, "
                          << "the loader is returning before firmware file/block I/O begins; "
                          << "if SimpleFS.HandleProtocol is nonzero while OpenVolume is zero, "
                          << "the fork is after protocol lookup and before volume open, usually "
                          << "LoadedImage FilePath/LoadOptions or device-path parsing; "
                          << "if zeroGuidHandleProtocolCalls is nonzero, protocol GUID data/addressing "
                          << "is suspect before device-path/file I/O."
                          << std::endl;
                recordSuccessfulInstructionAddress();
                state_.bundleValid_ = false;
                hasCachedInstruction_ = false;
                return ISAExecutionResult::HALT;
            }
            if (traceHandoffBranchRegisters) {
                const auto recordBranchChange = [&](size_t reg,
                                                    uint64_t valueBefore,
                                                    bool natBefore) {
                    const uint64_t valueAfter = state_.getCPUState().GetGR(reg);
                    const bool natAfter = state_.getCPUState().GetGRNaT(reg);
                    if (valueAfter != valueBefore || natAfter != natBefore) {
                        recordTrackedRegisterWrite(reg, valueAfter, currentIP,
                                                   state_.currentSlot_,
                                                   cachedInstruction_.GetDisassembly());
                    }
                };
                recordBranchChange(1, gpBeforeBranch, gpNatBeforeBranch);
                for (size_t i = 0; i < callArgumentRegistersBefore.size(); ++i) {
                    recordBranchChange(32 + i, callArgumentRegistersBefore[i],
                                       callArgumentNatBefore[i]);
                }
                for (size_t i = 0; i < branchHandoffRegisters.size(); ++i) {
                    recordBranchChange(branchHandoffRegisters[i],
                                       branchHandoffValuesBefore[i],
                                       branchHandoffNatBefore[i]);
                }
            }
            const uint64_t branchEntryIP = normalizeBranchEntryIP(branchTarget);
            if (branchEntryIP == 0x10) {
                emitPalTrace("target-0x10", branchTarget, branchEntryIP);
            }
            rememberBranchTarget(branchEntryIP);
            if (traceA5d) {
                const CPUState& traceCPU = state_.getCPUState();
                std::ostringstream trace;
                trace << "cycle=" << traceCPU.GetAR(44)
                      << " ip=" << BootStageTrace::Hex(currentIP)
                      << " slot=" << state_.currentSlot_
                      << " kind=\"" << (cachedInstruction_.GetType() == InstructionType::BR_RET ? "br.ret" :
                                           cachedInstruction_.GetType() == InstructionType::BR_CALL ? "br.call" : "branch")
                      << "\" target=" << BootStageTrace::Hex(branchEntryIP)
                      << " rawTarget=" << BootStageTrace::Hex(branchTarget)
                      << " pred=p" << static_cast<unsigned>(predicate)
                      << " p6=" << traceCPU.GetPR(6) << " p7=" << traceCPU.GetPR(7)
                      << " r33=" << BootStageTrace::Hex(traceCPU.GetGR(33))
                      << " r38=" << BootStageTrace::Hex(traceCPU.GetGR(38));
                std::cout << "[IA64-A5D] branch " << trace.str() << std::endl;
                BootStageTrace::Event("IA64_A5D_BRANCH", trace.str());
            }
            bool traceKernelHandoff = false;
            size_t traceKernelHandoffSourceSlot = 0;
            if (efiExitBootServicesCalls_ > 0 &&
                branchEntryIP < memory.GetTotalSize() &&
                (branchEntryIP < EFI_HANDOFF_REGION_BASE || branchEntryIP >= EFI_HANDOFF_REGION_END) &&
                branchEntryIP >= 0x100000ULL) {
                const bool traceEntry = configuredBranchTraceTarget() != 0 &&
                                        branchEntryIP == configuredBranchTraceTarget();
                traceKernelHandoff = traceEntry;
                traceKernelHandoffSourceSlot = state_.currentSlot_;
                {
                    std::ostringstream ctx;
                    ctx << "callerIP=" << BootStageTrace::Hex(currentIP)
                        << " target=" << BootStageTrace::Hex(branchEntryIP)
                        << " rawTarget=" << BootStageTrace::Hex(branchTarget)
                        << " lastEfiCall=\"" << lastEfiCallName_ << "\" "
                        << cpuSummary(state_.getCPUState());
                    BootStageTrace::Stage(180, "Kernel handoff attempted", ctx.str());
                }
                if (!shouldSuppressVerboseTrace() || traceEntry) {
                    std::cout << "[EFI-MILESTONE] branch/call to non-firmware kernel entry candidate ip=0x"
                              << std::hex << currentIP << " target=0x" << branchEntryIP
                              << " lastEfiCall=" << lastEfiCallName_ << std::dec << std::endl;
                }
                if (traceEntry) {
                    const CPUState& entryCPU = state_.getCPUState();
                    std::ostringstream handoff;
                    handoff << "phase=pre-branch"
                            << " guestAR_ITC=" << BootStageTrace::Hex(entryCPU.GetAR(44))
                            << " replayRelativePluginStep=" << pluginStepOrdinal_
                            << " callerIP=" << BootStageTrace::Hex(currentIP)
                            << " callerSlot=" << state_.currentSlot_
                            << " target=" << BootStageTrace::Hex(branchEntryIP)
                            << " rawTarget=" << BootStageTrace::Hex(branchTarget)
                            << " branchRegister=b"
                            << static_cast<unsigned>(cachedInstruction_.GetSrc1())
                            << " branchRegisterValue=" << BootStageTrace::Hex(branchRegisterValue)
                            << " raw41=" << BootStageTrace::Hex(cachedInstruction_.GetRawBits())
                            << " bundleTemplate="
                            << static_cast<unsigned>(static_cast<uint8_t>(state_.currentBundle_.templateType))
                            << " bundleBytes=" << readHexBytesPreview(memory, currentIP, 16)
                            << " disasm=\"" << cachedInstruction_.GetDisassembly() << '"'
                            << " predicate=p" << static_cast<unsigned>(predicate)
                            << " predicateTrue=" << (livePredicateTrue ? "yes" : "no")
                            << " kind=" << (cachedInstruction_.GetType() == InstructionType::BR_CALL
                                                 ? "br.call"
                                                 : (cachedInstruction_.GetType() == InstructionType::BR_RET
                                                        ? "br.ret"
                                                        : "branch"))
                            << " pendingInterrupt=" << (hasPendingInterrupt() ? "yes" : "no")
                            << " inServiceInterrupt=" << (hasInServiceInterrupt() ? "yes" : "no")
                            << " inServiceVector=0x"
                            << std::hex << static_cast<unsigned>(getInServiceVector()) << std::dec;
                    appendFullHandoffCpuSnapshot(handoff, entryCPU);
                    std::cout << "[IA64-HANDOFF] " << handoff.str() << std::endl;
                    std::cout << "[IA64-HANDOFF-MEM] ";
                    appendLinuxBootParamSnapshot(std::cout, memory, entryCPU);
                    std::cout << std::endl;
                    std::cout << "[IA64-HANDOFF] recentELILORegisterWrites=[";
                    for (size_t index = 0; index < recentTrackedRegisterWrites_.size(); ++index) {
                        const RecentRegisterWriteTrace& write = recentTrackedRegisterWrites_[index];
                        if (index != 0) std::cout << ';';
                        std::cout << "r" << write.reg << '=' << BootStageTrace::Hex(write.value)
                                  << ":nat=" << (write.nat ? 1 : 0)
                                  << "@" << BootStageTrace::Hex(write.ip)
                                  << ':' << write.slot << "(\"" << write.disasm << "\")";
                    }
                    std::cout << "]" << std::endl;
                    std::cout << "[IA64-HANDOFF] lastELILORegisterChanges={";
                    bool firstWriter = true;
                    for (const auto& [reg, write] : lastTrackedRegisterWrites_) {
                        if (!firstWriter) std::cout << ';';
                        firstWriter = false;
                        std::cout << "r" << reg << '=' << BootStageTrace::Hex(write.value)
                                  << ":nat=" << (write.nat ? 1 : 0)
                                  << "@" << BootStageTrace::Hex(write.ip)
                                  << ':' << write.slot << "(\"" << write.disasm << "\")";
                    }
                    std::cout << "}" << std::endl;
                    handoffInstructionTraceTarget_ = branchEntryIP;
                    handoffInstructionTraceRemaining_ = configuredBranchTraceInstructionCount();
                    handoffInstructionTraceActive_ = handoffInstructionTraceRemaining_ != 0;
                    writeHandoffKernelAllocation(memory);
                }
                if (!efiHandoffBoundaryPending_) {
                    efiHandoffBoundaryPending_ = true;
                    efiHandoffBoundary_.valid = true;
                    efiHandoffBoundary_.callerIP = currentIP;
                    efiHandoffBoundary_.callerSlot = state_.currentSlot_;
                    efiHandoffBoundary_.rawTarget = branchTarget;
                    efiHandoffBoundary_.targetIP = branchEntryIP;
                    efiHandoffBoundary_.targetSlot = 0;
                }
            }
            if (callLooksLikeCountedLoop) {
                g_countedLoopTrace.active = true;
                g_countedLoopTrace.start = branchEntryIP;
                g_countedLoopTrace.end = currentIP;
            }
            const size_t memorySize = memory.GetTotalSize();
            const bool branchIntoSyntheticEfi =
                branchEntryIP >= EFI_HANDOFF_REGION_BASE && branchEntryIP < EFI_HANDOFF_REGION_END;
            const CPUState& cpu = state_.getCPUState();
            if (memorySize != 0 &&
                !branchIntoSyntheticEfi &&
                (branchEntryIP >= memorySize || branchEntryIP + 16 > memorySize)) {
                const char* branchKind = "branch";
                if (cachedInstruction_.GetType() == InstructionType::BR_CALL) {
                    branchKind = "br.call";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_RET) {
                    branchKind = "br.ret";
                } else if (cachedInstruction_.GetType() == InstructionType::BR_COND) {
                    branchKind = "br.cond";
                }
                std::cerr << "[EFI-MILESTONE] IA-64 control-flow target outside guest memory before kernel handoff"
                          << " ip=0x" << std::hex << currentIP
                          << " slot=" << std::dec << state_.currentSlot_
                          << " kind=" << branchKind
                           << " branchTarget=0x" << std::hex << branchTarget
                           << " normalized=0x" << branchEntryIP
                           << " guestSize=0x" << memorySize
                           << " gp(r1)=0x" << cpu.GetGR(1)
                           << " r2=0x" << cpu.GetGR(2)
                           << " r8=0x" << cpu.GetGR(8)
                           << " r14=0x" << cpu.GetGR(14)
                           << " r33=0x" << cpu.GetGR(33)
                           << " br0=0x" << cpu.GetBR(0)
                           << " br6=0x" << cpu.GetBR(6)
                          << ". Missing next milestone: kernel handoff; suspect corrupt IA-64"
                          << " function-descriptor/control-flow data from PE/COFF loading, relocations,"
                          << " or GP-relative addressing rather than ConsoleOut/GOP."
                          << std::dec << "\n";
                state_.bundleValid_ = false;
                hasCachedInstruction_ = false;
                return ISAExecutionResult::EXCEPTION;
            }
            if (!branchIntoSyntheticEfi && memorySize != 0 && branchEntryIP >= memorySize) {
                std::cerr << "[FETCH-FAULT] IA-64 branch target left mapped guest memory"
                          << " ip=0x" << std::hex << currentIP
                          << " target=0x" << branchTarget
                          << " normalized=0x" << branchEntryIP
                          << " guestSize=0x" << memorySize
                          << " br0=0x" << cpu.GetBR(0)
                          << " br6=0x" << cpu.GetBR(6)
                          << std::dec << std::endl;
                state_.bundleValid_ = false;
                hasCachedInstruction_ = false;
                return ISAExecutionResult::EXCEPTION;
            }
            recordSuccessfulInstructionAddress();
            state_.getCPUState().SetIP(branchEntryIP);
            state_.bundleValid_ = false;
            state_.currentSlot_ = 0;
            capturePredicateGroupSnapshot();
            if (traceKernelHandoff) {
                std::ostringstream committed;
                committed << "phase=post-branch-commit"
                          << " guestAR_ITC=" << BootStageTrace::Hex(state_.getCPUState().GetAR(44))
                          << " replayRelativePluginStep=" << pluginStepOrdinal_
                          << " sourceIP=" << BootStageTrace::Hex(currentIP)
                          << " sourceSlot=" << traceKernelHandoffSourceSlot
                          << " targetIP=" << BootStageTrace::Hex(state_.getCPUState().GetIP())
                          << " targetSlot=" << state_.currentSlot_
                          << " bundleValid=" << (state_.bundleValid_ ? "yes" : "no")
                          << " pendingInterrupt=" << (hasPendingInterrupt() ? "yes" : "no")
                          << " inServiceInterrupt=" << (hasInServiceInterrupt() ? "yes" : "no");
                appendFullHandoffCpuSnapshot(committed, state_.getCPUState());
                std::cout << "[IA64-HANDOFF] " << committed.str() << std::endl;
            }
            hasCachedInstruction_ = false;
            return ISAExecutionResult::CONTINUE;
        }

        if (callLooksLikeCountedLoop) {
            finishCountedLoopTraceIfActive();
        }
        
        // Advance to next instruction (non-branch)
        recordSuccessfulInstructionAddress();
        const size_t executedSlot = state_.currentSlot_;
        state_.currentSlot_++;
        if (executedSlot < state_.currentBundle_.stopAfterSlot.size() &&
            state_.currentBundle_.stopAfterSlot[executedSlot]) {
            capturePredicateGroupSnapshot();
        }
        if (state_.currentSlot_ >= state_.currentBundle_.instructions.size()) {
            state_.getCPUState().SetIP(state_.getCPUState().GetIP() + 16);
            state_.currentSlot_ = 0;
            state_.bundleValid_ = false;
            capturePredicateGroupSnapshot();
        }
        
        hasCachedInstruction_ = false;
        return ISAExecutionResult::CONTINUE;
        
    } catch (const std::exception& e) {
        std::cerr << "Execution error: " << e.what() << "\n";
        BootStageTrace::EventOnce(
            "FIRST_FAULT_TRAP",
            "kind=execute ip=" + BootStageTrace::Hex(state_.getCPUState().GetIP()) +
            " reason=\"" + std::string(e.what()) + "\" " + cpuSummary(state_.getCPUState()));
        hasCachedInstruction_ = false;
        return ISAExecutionResult::EXCEPTION;
    }
}

ISAExecutionResult IA64ISAPlugin::step(IMemory& memory) {
    if (!ensureEfiHandoffLayout(memory)) {
        state_.bundleValid_ = false;
        hasCachedInstruction_ = false;
        return ISAExecutionResult::HALT;
    }
    ++pluginStepOrdinal_;

    // Service interrupts first. An external interrupt may itself defer an
    // incomplete return fill until the handler returns through rfi.
    const bool interruptDelivered = servicePendingInterrupt();
    CPUState& cpu = state_.getCPUState();
    if (!interruptDelivered && cpu.GetBSPSTORE() > cpu.GetBSP() &&
        cpu.GetIP() == cpu.GetCR(IA64_CR_IIP)) {
        const uint64_t targetIP = cpu.GetIP();
        const uint64_t targetPsr = cpu.GetPSR();
        try {
            ResumeIncompleteRseReturnFrame(cpu, memory);
        } catch (const IA64TranslationFault& fault) {
            enterTranslationFault(fault, true, true, targetIP, targetPsr);
            return ISAExecutionResult::CONTINUE;
        }
    }

    const bool traceKernelInstruction = handoffInstructionTraceActive_;
    std::unique_ptr<CPUState> handoffInstructionBefore;
    const uint64_t handoffInstructionStep = traceKernelInstruction
        ? (configuredBranchTraceInstructionCount() - handoffInstructionTraceRemaining_ + 1ULL)
        : 0ULL;
    if (traceKernelInstruction) {
        handoffInstructionBefore = std::make_unique<CPUState>(cpu);
    }
    
    // Decode and execute
    const uint64_t ipBeforeDecode = state_.getCPUState().GetIP();
    const size_t slotBeforeDecode = state_.currentSlot_;
    auto decodeResult = decode(memory);
    const uint64_t ipAfterDecode = state_.getCPUState().GetIP();
    static uint64_t decodeTraceGeneration = 0;
    static uint64_t decodeTraceCount = 0;
    if (decodeTraceGeneration != gPalDispatchCount) {
        decodeTraceGeneration = gPalDispatchCount;
        decodeTraceCount = 0;
    }
    if (shouldEmitPalTrace() && gPalDispatchCount != 0 && ipAfterDecode != ipBeforeDecode) {
        if (decodeTraceCount < 256) {
            ++decodeTraceCount;
            std::ostringstream trace;
            trace << "phase=decode-ip-change"
                  << " cycle=" << state_.getCPUState().GetAR(44)
                  << " before=" << BootStageTrace::Hex(ipBeforeDecode)
                  << " after=" << BootStageTrace::Hex(ipAfterDecode)
                  << " slotBefore=" << slotBeforeDecode
                  << " slotAfter=" << state_.currentSlot_
                  << " valid=" << (decodeResult.valid ? 1 : 0)
                  << " raw41=" << BootStageTrace::Hex(
                         decodeResult.valid ? cachedInstruction_.GetRawBits() : 0)
                  << " disasm=\"" << decodeResult.disassembly << "\" "
                  << cpuSummary(state_.getCPUState());
            std::cout << "[IA64-PAL-TRACE] " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_PAL_TRACE", trace.str());
        }
    }
    if (!decodeResult.valid) {
        if (traceKernelInstruction && handoffInstructionBefore) {
            std::cout << "[IA64-LINUX-INSTRUCTION] ordinal=" << handoffInstructionStep
                      << " retired=no decode=invalid result=EXCEPTION"
                      << " replayRelativePluginStep=" << pluginStepOrdinal_
                      << " guestAR_ITC=" << BootStageTrace::Hex(cpu.GetAR(44))
                      << " ip=" << BootStageTrace::Hex(cpu.GetIP())
                      << " slot=" << slotBeforeDecode
                      << " reason=decode-failed" << std::endl;
            handoffInstructionTraceActive_ = false;
        }
        return ISAExecutionResult::EXCEPTION;
    }
    
    const size_t slotBeforeExecute = state_.currentSlot_;
    const InstructionType typeBeforeExecute = cachedInstruction_.GetType();
    const uint64_t rawBeforeExecute = cachedInstruction_.GetRawBits();
    const uint64_t encodedTargetBeforeExecute = cachedInstruction_.HasBranchTarget()
        ? cachedInstruction_.GetBranchTarget()
        : 0;
    const uint64_t branchRegisterBeforeExecute =
        isBranchRegisterTargetInstruction(typeBeforeExecute)
            ? state_.getCPUState().GetBR(cachedInstruction_.GetSrc1())
            : 0;
    const uint64_t handoffCycleBefore = traceKernelInstruction
        ? state_.getCPUState().GetAR(44)
        : 0ULL;
    const uint8_t handoffPredicate = traceKernelInstruction
        ? cachedInstruction_.GetPredicate()
        : 0;
    const std::string handoffBundleBytes = traceKernelInstruction
        ? readHexBytesPreview(memory, ipAfterDecode, 16)
        : std::string();
    const unsigned handoffBundleTemplate = traceKernelInstruction
        ? static_cast<unsigned>(static_cast<uint8_t>(state_.currentBundle_.templateType))
        : 0U;
    const uint64_t handoffRseWindowAddress = traceKernelInstruction &&
        handoffInstructionBefore->GetBSPSTORE() >= 64
            ? handoffInstructionBefore->GetBSPSTORE() - 64
            : (traceKernelInstruction ? handoffInstructionBefore->GetBSPSTORE() : 0ULL);
    const bool handoffRseWindowReadable = traceKernelInstruction &&
        handoffRseWindowAddress <= memory.GetTotalSize() &&
        128 <= memory.GetTotalSize() - handoffRseWindowAddress;
    const std::string handoffRseWindowBefore = handoffRseWindowReadable
        ? readHexBytesPreview(memory, handoffRseWindowAddress, 128)
        : std::string("<outside-guest-memory>");
    const ISAExecutionResult result = execute(memory, decodeResult);
    const uint64_t ipAfterExecute = state_.getCPUState().GetIP();
    if (traceKernelInstruction && handoffInstructionBefore) {
        const bool retired = decodeResult.valid && result == ISAExecutionResult::CONTINUE;
        std::ostringstream trace;
        trace << "ordinal=" << handoffInstructionStep
              << " handoffTargetIP=" << BootStageTrace::Hex(handoffInstructionTraceTarget_)
              << " retired=" << (retired ? "yes" : "no")
              << " result=" << static_cast<int>(result)
              << " replayRelativePluginStep=" << pluginStepOrdinal_
              << " guestAR_ITC_before=" << BootStageTrace::Hex(handoffCycleBefore)
              << " guestAR_ITC_after=" << BootStageTrace::Hex(state_.getCPUState().GetAR(44))
              << " ip=" << BootStageTrace::Hex(ipAfterDecode)
              << " slot=" << slotBeforeExecute
              << " ip_after=" << BootStageTrace::Hex(ipAfterExecute)
              << " slot_after=" << state_.currentSlot_
              << " bundleTemplate=" << handoffBundleTemplate
              << " bundleBytes=" << handoffBundleBytes
              << " raw41=" << BootStageTrace::Hex(rawBeforeExecute)
              << " predicate=p" << static_cast<unsigned>(handoffPredicate)
              << " predicateValue=" << (handoffInstructionBefore->GetPR(handoffPredicate) ? 1 : 0)
              << " disasm=\"" << decodeResult.disassembly << '"'
              << " psr_before=" << BootStageTrace::Hex(handoffInstructionBefore->GetPSR())
              << " psr_after=" << BootStageTrace::Hex(state_.getCPUState().GetPSR())
              << " cfm_before=" << BootStageTrace::Hex(handoffInstructionBefore->GetCFM())
              << " cfm_after=" << BootStageTrace::Hex(state_.getCPUState().GetCFM())
              << " r1_before=" << BootStageTrace::Hex(handoffInstructionBefore->GetGR(1))
              << " r12_before=" << BootStageTrace::Hex(handoffInstructionBefore->GetGR(12))
              << " r28_before=" << BootStageTrace::Hex(handoffInstructionBefore->GetGR(28));
        appendCpuRegisterDeltas(trace, *handoffInstructionBefore, state_.getCPUState());
        if (handoffRseWindowReadable) {
            trace << " rseWindow={address:" << BootStageTrace::Hex(handoffRseWindowAddress)
                  << ",before:" << handoffRseWindowBefore
                  << ",after:" << readHexBytesPreview(memory, handoffRseWindowAddress, 128)
                  << '}';
        } else {
            trace << " rseWindow=" << handoffRseWindowBefore;
        }
        std::cout << "[IA64-LINUX-INSTRUCTION] " << trace.str() << std::endl;
        if (retired && handoffInstructionTraceRemaining_ > 0) {
            --handoffInstructionTraceRemaining_;
        }
        if (!retired || handoffInstructionTraceRemaining_ == 0) {
            handoffInstructionTraceActive_ = false;
        }
    }
    static uint64_t executeTraceGeneration = 0;
    static uint64_t executeTraceCount = 0;
    if (executeTraceGeneration != gPalDispatchCount) {
        executeTraceGeneration = gPalDispatchCount;
        executeTraceCount = 0;
    }
    if (shouldEmitPalTrace() && gPalDispatchCount != 0 && ipAfterExecute != ipAfterDecode) {
        if (executeTraceCount < 256) {
            ++executeTraceCount;
            std::ostringstream trace;
            trace << "phase=execute-ip-change"
                  << " cycle=" << state_.getCPUState().GetAR(44)
                  << " before=" << BootStageTrace::Hex(ipAfterDecode)
                  << " after=" << BootStageTrace::Hex(ipAfterExecute)
                  << " slot=" << slotBeforeExecute
                  << " type=" << static_cast<int>(typeBeforeExecute)
                  << " raw41=" << BootStageTrace::Hex(rawBeforeExecute)
                  << " encodedTarget=" << BootStageTrace::Hex(encodedTargetBeforeExecute)
                  << " branchReg=" << static_cast<unsigned>(cachedInstruction_.GetSrc1())
                  << " branchRegValue=" << BootStageTrace::Hex(branchRegisterBeforeExecute)
                  << " disasm=\"" << (decodeResult.disassembly.empty()
                                          ? cachedInstruction_.GetDisassembly()
                                          : decodeResult.disassembly) << "\" "
                  << cpuSummary(state_.getCPUState());
            std::cout << "[IA64-PAL-TRACE] " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_PAL_TRACE", trace.str());
        }
    }
    return result;
}

void IA64ISAPlugin::setState(const ISAState& state) {
    const IA64ISAState* ia64State = dynamic_cast<const IA64ISAState*>(&state);
    if (!ia64State) {
        throw std::invalid_argument("State is not IA64ISAState");
    }
    
    state_ = *ia64State;
    interruptInService_ = false;
    inServiceVector_ = IA64_SPURIOUS_INT_VECTOR;
    timerCompareLatched_ = false;
    intervalTimerConfigured_ = false;
    interruptTelemetry_ = IA64InterruptTelemetry();
    lastInterruptTransactionValid_ = false;
    hasCachedInstruction_ = false;
    resetEfiProtocolAttachments();
    efiTextOutputCalls_ = 0;
    efiTextOutputMirrored_ = 0;
    efiTextOutputFramebuffer_ = 0;
    efiOpenVolumeCalls_ = 0;
    efiSimpleFsProtocolReturns_ = 0;
    efiGenericSuccessCalls_ = 0;
    efiGenericUnsupportedCalls_ = 0;
    efiZeroGuidProtocolCalls_ = 0;
    efiHandleProtocolCalls_ = 0;
    efiLocateHandleCalls_ = 0;
    efiLocateProtocolCalls_ = 0;
    efiGetMemoryMapCalls_ = 0;
    efiExitBootServicesCalls_ = 0;
    efiAllocatePoolCalls_ = 0;
    efiAllocatePagesCalls_ = 0;
    efiFreePagesCalls_ = 0;
    efiFreePoolCalls_ = 0;
    efiCopyMemCalls_ = 0;
    efiLoadImageCalls_ = 0;
    efiStartImageCalls_ = 0;
    efiSetMemCalls_ = 0;
    efiFileOpenCalls_ = 0;
    efiFileReadCalls_ = 0;
    efiFileGetInfoCalls_ = 0;
    efiFileCloseCalls_ = 0;
    efiFileSetPositionCalls_ = 0;
    efiFileGetPositionCalls_ = 0;
    efiReadKeyStrokeCalls_ = 0;
    efiReadKeyStrokeExCalls_ = 0;
    efiReadKeyStrokeNotReadyCalls_ = 0;
    efiReadKeyStrokeSuccessCalls_ = 0;
    efiReadKeyStrokeExNotReadyCalls_ = 0;
    efiReadKeyStrokeExSuccessCalls_ = 0;
    efiWaitForEventCalls_ = 0;
    efiCheckEventCalls_ = 0;
    efiFirstSuccessfulFileOpen_ = 0;
    efiTotalFileBytesRead_ = 0;
    descriptorCallCount_ = 0;
    gpSwitchCount_ = 0;
    suspiciousGpCount_ = 0;
    unknownRegionCallCount_ = 0;
    recoveredLoadStoreCount_ = 0;
    postSimpleFsTraceBudget_ = 0;
    postSimpleFsTraceActive_ = false;
    postSimpleFsProtocolAddress_ = 0;
    lastEfiCallName_.clear();
    lastEfiCallIP_ = 0;
    lastDescriptorAddress_ = 0;
    lastDescriptorCode_ = 0;
    lastDescriptorGp_ = 0;
    lastBranchTargets_.clear();
    recentInstructionSequenceRepeatCount_ = 0;
    efiFileHandles_.clear();
    efiFileReadTrace_.clear();
    efiInputQueue_.clear();
    efiMemoryMap_.clear();
    efiPageAllocations_.clear();
    efiPoolAllocations_.clear();
    efiMemoryMapKey_ = 1;
    efiMemoryMapMemorySize_ = 0;
    efiMemoryMapInitialized_ = false;
    efiBootImage_.clear();
    efiBootFat_.reset();
    efiBootImageFromVmManager_ = false;
}

namespace {

struct CheckpointBlobWriter {
    std::vector<uint8_t> data;

    void u8(uint8_t value) { data.push_back(value); }
    void u32(uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) {
            data.push_back(static_cast<uint8_t>((value >> shift) & 0xFFU));
        }
    }
    void u64(uint64_t value) {
        for (unsigned shift = 0; shift < 64; shift += 8) {
            data.push_back(static_cast<uint8_t>((value >> shift) & 0xFFU));
        }
    }
    void raw(const uint8_t* bytes, size_t size) {
        data.insert(data.end(), bytes, bytes + size);
    }
    void bytes(const std::vector<uint8_t>& value) {
        u64(static_cast<uint64_t>(value.size()));
        raw(value.data(), value.size());
    }
    void string(const std::string& value) {
        u64(static_cast<uint64_t>(value.size()));
        raw(reinterpret_cast<const uint8_t*>(value.data()), value.size());
    }
};

class CheckpointBlobReader {
public:
    explicit CheckpointBlobReader(const std::vector<uint8_t>& data)
        : data_(data), offset_(0), valid_(true) {}

    bool valid() const { return valid_ && offset_ <= data_.size(); }
    size_t remaining() const { return valid() ? data_.size() - offset_ : 0; }
    uint8_t u8() {
        if (remaining() < 1) { valid_ = false; return 0; }
        return data_[offset_++];
    }
    uint32_t u32() {
        if (remaining() < 4) { valid_ = false; return 0; }
        uint32_t value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            value |= static_cast<uint32_t>(data_[offset_++]) << shift;
        }
        return value;
    }
    uint64_t u64() {
        if (remaining() < 8) { valid_ = false; return 0; }
        uint64_t value = 0;
        for (unsigned shift = 0; shift < 64; shift += 8) {
            value |= static_cast<uint64_t>(data_[offset_++]) << shift;
        }
        return value;
    }
    std::vector<uint8_t> bytes(size_t maximum) {
        const uint64_t count = u64();
        if (!valid_ || count > maximum || count > remaining()) {
            valid_ = false;
            return {};
        }
        std::vector<uint8_t> result(data_.begin() + static_cast<std::ptrdiff_t>(offset_),
                                    data_.begin() + static_cast<std::ptrdiff_t>(offset_ + count));
        offset_ += static_cast<size_t>(count);
        return result;
    }
    std::string string(size_t maximum) {
        const uint64_t count = u64();
        if (!valid_ || count > maximum || count > remaining()) {
            valid_ = false;
            return {};
        }
        std::string result(reinterpret_cast<const char*>(data_.data() + offset_),
                           static_cast<size_t>(count));
        offset_ += static_cast<size_t>(count);
        return result;
    }

private:
    const std::vector<uint8_t>& data_;
    size_t offset_;
    bool valid_;
};

constexpr uint32_t kIA64CheckpointBlobVersion = 7;
constexpr size_t kMaxCheckpointVectorEntries = 1'000'000;
constexpr size_t kMaxCheckpointStringBytes = 1'048'576;
constexpr size_t kMaxCheckpointBlobBytes = 64 * 1024 * 1024;

template <typename T>
bool checkpointSizeFromU64(uint64_t value, T& result) {
    if (value > static_cast<uint64_t>(std::numeric_limits<T>::max())) return false;
    result = static_cast<T>(value);
    return true;
}

} // namespace

IA64ISAPlugin::EfiHandoffCheckpointBoundary
IA64ISAPlugin::consumeEfiHandoffCheckpointBoundary() {
    const EfiHandoffCheckpointBoundary result = efiHandoffBoundary_;
    efiHandoffBoundaryPending_ = false;
    efiHandoffBoundary_ = EfiHandoffCheckpointBoundary();
    if (result.valid) efiHandoffCheckpointConsumed_ = true;
    return result;
}

std::vector<uint8_t> IA64ISAPlugin::serializeCheckpointState() const {
    if (!efiHandoffCheckpointConsumed_ || hasCachedInstruction_ ||
        state_.bundleValid_ || state_.currentSlot_ != 0) {
        return {};
    }

    CheckpointBlobWriter writer;
    writer.raw(reinterpret_cast<const uint8_t*>("IA64"), 4);
    writer.u32(kIA64CheckpointBlobVersion);

    const CPUState& cpu = state_.getCPUState();
    for (size_t i = 0; i < NUM_PHYSICAL_GENERAL_REGISTERS; ++i) {
        writer.u64(cpu.GetGRPhysical(i));
        writer.u8(cpu.GetGRNaTPhysical(i) ? 1 : 0);
    }
    for (size_t i = 0; i < NUM_FLOAT_REGISTERS; ++i) {
        uint8_t value[16] = {};
        cpu.GetFRPhysical(i, value);
        writer.raw(value, sizeof(value));
    }
    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        writer.u8(cpu.GetPRPhysical(i) ? 1 : 0);
    }
    for (size_t i = 0; i < NUM_BRANCH_REGISTERS; ++i) writer.u64(cpu.GetBR(i));
    for (size_t i = 0; i < NUM_REGION_REGISTERS; ++i) writer.u64(cpu.GetRR(i));
    for (size_t i = 0; i < NUM_CONTROL_REGISTERS; ++i) writer.u64(cpu.GetCR(i));
    for (size_t set = 0; set < 2; ++set) {
        for (size_t i = 0; i < NUM_TRANSLATION_REGISTERS; ++i) {
            const TranslationRegisterState& tr = set == 0 ? cpu.GetITR(i) : cpu.GetDTR(i);
            writer.u64(tr.physicalAddress);
            writer.u64(tr.virtualAddress);
            writer.u64(tr.itir);
            writer.u64(tr.regionValue);
            writer.u8(tr.valid ? 1 : 0);
        }
    }
    for (size_t i = 0; i < NUM_INSTRUCTION_TLB_ENTRIES; ++i) {
        const TranslationRegisterState& tr = cpu.GetITLB(i);
        writer.u64(tr.physicalAddress);
        writer.u64(tr.virtualAddress);
        writer.u64(tr.itir);
        writer.u64(tr.regionValue);
        writer.u8(tr.valid ? 1 : 0);
    }
    for (size_t i = 0; i < NUM_DATA_TLB_ENTRIES; ++i) {
        const TranslationRegisterState& tr = cpu.GetDTLB(i);
        writer.u64(tr.physicalAddress);
        writer.u64(tr.virtualAddress);
        writer.u64(tr.itir);
        writer.u64(tr.regionValue);
        writer.u8(tr.valid ? 1 : 0);
    }
    writer.u64(static_cast<uint64_t>(cpu.GetITLBReplacementIndex()));
    writer.u64(static_cast<uint64_t>(cpu.GetDTLBReplacementIndex()));
    for (size_t i = 0; i < NUM_APPLICATION_REGISTERS; ++i) writer.u64(cpu.GetAR(i));
    const RSEState& rse = cpu.GetRSEState();
    writer.u64(rse.cfm);
    writer.u64(rse.rsc);
    writer.u64(rse.bsp);
    writer.u64(rse.bspstore);
    writer.u64(rse.rnat);
    writer.u64(rse.pfs);
    writer.u8(rse.sof);
    writer.u8(rse.sol);
    writer.u8(rse.sor);
    writer.u64(rse.bspLoad);
    writer.u8(rse.bof);
    writer.u8(rse.storeReg);
    writer.u8(rse.loadReg);
    for (RSERegisterPartition partition : rse.physicalPartition) {
        writer.u8(static_cast<uint8_t>(partition));
    }
    writer.u64(cpu.GetIP());
    writer.u64(cpu.GetCFM());
    writer.u64(cpu.GetPSR());
    for (size_t i = 0; i < NUM_CPUID_REGISTERS; ++i) writer.u64(cpu.GetCPUID(i));

    writer.u64(static_cast<uint64_t>(state_.currentSlot_));
    writer.u8(state_.bundleValid_ ? 1 : 0);
    for (bool predicate : state_.predicateGroupSnapshot_) writer.u8(predicate ? 1 : 0);
    writer.u64(state_.interruptVectorBase_);
    writer.bytes(state_.pendingInterrupts_);

    writer.u64(efiCurrentTpl_);
    writer.u64(static_cast<uint64_t>(efiExitBootServicesCalls_));
    writer.u64(efiTotalFileBytesRead_);
    writer.string(lastEfiCallName_);
    writer.u64(lastEfiCallIP_);
    writer.u64(lastDescriptorAddress_);
    writer.u64(lastDescriptorCode_);
    writer.u64(lastDescriptorGp_);
    writer.u64(efiHandoffLayoutMemorySize_);
    writer.u8(efiHandoffLayoutInitialized_ ? 1 : 0);
    writer.u64(static_cast<uint64_t>(efiInputQueue_.size()));
    for (const EfiInputKey& key : efiInputQueue_) {
        writer.u32(key.scanCode);
        writer.u32(key.unicodeChar);
        writer.u32(key.shiftState);
        writer.u32(key.toggleState);
    }

    // The state above is the architectural core.  The remainder is the
    // mutable EFI/plugin machine state.  It is deliberately encoded in a
    // fixed order so a post-ExitBootServices restore cannot accidentally
    // depend on host object layout or unordered-container iteration order.
    writer.u64(lastEfiDescriptorFieldAddress_);
    writer.u64(efiNextSyntheticHandle_);
    const auto writeSize = [&writer](size_t value) { writer.u64(static_cast<uint64_t>(value)); };
    writeSize(efiTextOutputCalls_); writeSize(efiTextOutputMirrored_); writeSize(efiTextOutputFramebuffer_);
    writeSize(efiOpenVolumeCalls_); writeSize(efiSimpleFsProtocolReturns_);
    writeSize(efiGenericSuccessCalls_); writeSize(efiGenericUnsupportedCalls_);
    writeSize(efiZeroGuidProtocolCalls_); writeSize(efiHandleProtocolCalls_);
    writeSize(efiLocateHandleCalls_); writeSize(efiLocateProtocolCalls_);
    writeSize(efiGetMemoryMapCalls_); writeSize(efiExitBootServicesCalls_);
    writeSize(efiAllocatePoolCalls_); writeSize(efiAllocatePagesCalls_);
    writeSize(efiFreePagesCalls_); writeSize(efiFreePoolCalls_); writeSize(efiCopyMemCalls_);
    writeSize(efiLoadImageCalls_); writeSize(efiStartImageCalls_); writeSize(efiSetMemCalls_);
    writeSize(efiFileOpenCalls_); writeSize(efiFileReadCalls_); writeSize(efiFileGetInfoCalls_);
    writeSize(efiFileCloseCalls_); writeSize(efiFileSetPositionCalls_); writeSize(efiFileGetPositionCalls_);
    writeSize(efiReadKeyStrokeCalls_); writeSize(efiReadKeyStrokeExCalls_);
    writeSize(efiReadKeyStrokeNotReadyCalls_); writeSize(efiReadKeyStrokeSuccessCalls_);
    writeSize(efiReadKeyStrokeExNotReadyCalls_); writeSize(efiReadKeyStrokeExSuccessCalls_);
    writeSize(efiWaitForEventCalls_); writeSize(efiCheckEventCalls_); writeSize(efiFirstSuccessfulFileOpen_);
    writer.u64(efiTotalFileBytesRead_); writeSize(descriptorCallCount_); writeSize(gpSwitchCount_);
    writeSize(suspiciousGpCount_); writeSize(unknownRegionCallCount_); writeSize(recoveredLoadStoreCount_);
    writeSize(postSimpleFsTraceBudget_); writer.u8(postSimpleFsTraceActive_ ? 1 : 0);
    writer.u64(postSimpleFsProtocolAddress_);
    writer.string(lastEfiCallName_); writer.u64(lastEfiCallIP_);
    writer.u64(lastDescriptorAddress_); writer.u64(lastDescriptorCode_); writer.u64(lastDescriptorGp_);

    writeSize(lastBranchTargets_.size());
    for (uint64_t target : lastBranchTargets_) writer.u64(target);
    writeSize(recentInstructions_.size());
    for (const RecentInstructionTrace& entry : recentInstructions_) {
        writer.u64(entry.ip); writeSize(entry.slot); writer.string(entry.disasm);
    }
    writeSize(recentTrackedRegisterWrites_.size());
    for (const RecentRegisterWriteTrace& entry : recentTrackedRegisterWrites_) {
        writeSize(entry.reg); writer.u64(entry.value); writer.u64(entry.ip);
        writeSize(entry.slot); writer.string(entry.disasm);
    }
    writeSize(recentInstructionSequenceRepeatCount_);
    writer.u64(placementStepCount_); writer.u64(placementFileBackedBytes_);
    writeSize(placementEvents_.size());
    for (const EfiTraceSummary::PlacementEvent& event : placementEvents_) {
        writer.u64(event.step); writer.u64(event.destination); writer.u64(event.source);
        writer.u64(event.length); writer.u64(event.cumulativeFileBackedBytes);
        writer.u64(event.elfOffset); writer.u64(static_cast<uint64_t>(static_cast<int64_t>(event.segmentIndex)));
    }

    writeSize(efiProtocolAttachments_.size());
    for (const EfiProtocolAttachment& attachment : efiProtocolAttachments_) {
        writer.u64(attachment.handle); writer.raw(attachment.protocol.data(), attachment.protocol.size());
        writer.u64(attachment.interfaceAddress);
    }

    writeSize(efiFileHandles_.size());
    for (const auto& [handleAddress, handle] : efiFileHandles_) {
        writer.u64(handleAddress); writer.u64(handle.protocolAddress); writer.string(handle.path);
        writer.u8(handle.isDirectory ? 1 : 0); writer.bytes(handle.data);
        writeSize(handle.directoryEntries.size());
        for (const guideXOS::FATFileInfo& entry : handle.directoryEntries) {
            writer.string(entry.name); writer.u8(entry.isDirectory ? 1 : 0);
            writer.u32(entry.size); writer.u32(entry.firstCluster); writer.u8(entry.attributes);
        }
        writeSize(handle.directoryIndex); writer.u64(handle.position);
    }

    writeSize(efiMemoryMap_.size());
    for (const EfiMemoryDescriptor& descriptor : efiMemoryMap_) {
        writer.u32(descriptor.type); writer.u64(descriptor.physicalStart);
        writer.u64(descriptor.numberOfPages); writer.u64(descriptor.attributes);
    }
    writeSize(efiMemoryReservations_.size());
    for (const EfiMemoryReservation& reservation : efiMemoryReservations_) {
        writer.u32(reservation.type); writer.u64(reservation.physicalStart); writer.u64(reservation.numberOfPages);
    }
    writeSize(efiPageAllocations_.size());
    for (const EfiPageAllocation& allocation : efiPageAllocations_) {
        writer.u64(allocation.physicalStart); writer.u64(allocation.numberOfPages); writer.u32(allocation.type);
    }
    writeSize(efiPoolAllocations_.size());
    for (const EfiPoolAllocation& allocation : efiPoolAllocations_) {
        writer.u64(allocation.physicalStart); writer.u64(allocation.numberOfPages); writer.u32(allocation.type);
    }
    writeSize(efiLoadedImages_.size());
    for (const auto& [key, image] : efiLoadedImages_) {
        writer.u64(key); writer.u64(image.handle); writer.u64(image.protocolAddress);
        writer.u64(image.parentHandle); writer.u64(image.deviceHandle); writer.u64(image.imageBase);
        writer.u64(image.imageSize); writer.u64(image.entryPoint); writer.u64(image.globalPointer);
        writer.u64(image.filePath);
    }
    writer.u64(efiMemoryMapKey_); writer.u64(efiMemoryMapMemorySize_);
    writer.u8(efiMemoryMapInitialized_ ? 1 : 0); writer.bytes(efiBootImage_);
    writer.u8(efiBootImageFromVmManager_ ? 1 : 0);
    writer.u64(efiHandoffLayoutMemorySize_); writer.u8(efiHandoffLayoutInitialized_ ? 1 : 0);
    writer.u64(pendingRegisterConfigEntryTarget_); writer.u64(pendingRegisterConfigEntryCallsite_);
    writer.u8(pendingRegisterConfigEntryArmed_ ? 1 : 0);
    writer.u8(efiHandoffBoundaryPending_ ? 1 : 0);
    writer.u8(efiHandoffBoundary_.valid ? 1 : 0); writer.u64(efiHandoffBoundary_.callerIP);
    writeSize(efiHandoffBoundary_.callerSlot); writer.u64(efiHandoffBoundary_.rawTarget);
    writer.u64(efiHandoffBoundary_.targetIP); writeSize(efiHandoffBoundary_.targetSlot);
    writer.u8(efiHandoffCheckpointConsumed_ ? 1 : 0);
    writer.u8(hasCachedInstruction_ ? 1 : 0);
    writer.u8(interruptInService_ ? 1 : 0);
    writer.u8(inServiceVector_);
    writer.u8(timerCompareLatched_ ? 1 : 0);
    writer.u8(intervalTimerConfigured_ ? 1 : 0);

    return std::move(writer.data);
}

bool IA64ISAPlugin::deserializeCheckpointState(const std::vector<uint8_t>& data) {
    try {
        if (data.size() > kMaxCheckpointBlobBytes) return false;
        CheckpointBlobReader reader(data);
        for (const char expected : std::string("IA64")) {
            if (reader.u8() != static_cast<uint8_t>(expected)) return false;
        }
        const uint32_t checkpointBlobVersion = reader.u32();
        // Versions 2–5 do not contain RSE.BspLoad or the physical register
        // partition. Those values cannot be reconstructed from the old
        // ownerless call-frame snapshots or guest memory without guessing.
        if (checkpointBlobVersion != kIA64CheckpointBlobVersion) return false;

        CPUState restoredCPU;
        const size_t serializedGRCount = checkpointBlobVersion >= 5
            ? NUM_PHYSICAL_GENERAL_REGISTERS : NUM_GENERAL_REGISTERS;
        for (size_t i = 0; i < serializedGRCount; ++i) {
            restoredCPU.SetGRPhysical(i, reader.u64());
            restoredCPU.SetGRNaTPhysical(i, reader.u8() != 0);
        }
        if (checkpointBlobVersion < 5) {
            // Legacy checkpoints stored one value for each logical GR.  Seed
            // both static banks from that value so either saved BN setting
            // resumes with the state the pre-banking emulator exposed.
            for (size_t i = 16; i < NUM_STATIC_GR; ++i) {
                restoredCPU.SetGRPhysical(NUM_GENERAL_REGISTERS + (i - 16),
                                          restoredCPU.GetGRPhysical(i));
                restoredCPU.SetGRNaTPhysical(NUM_GENERAL_REGISTERS + (i - 16),
                                              restoredCPU.GetGRNaTPhysical(i));
            }
        }
        for (size_t i = 0; i < NUM_FLOAT_REGISTERS; ++i) {
            uint8_t value[16] = {};
            for (uint8_t& byte : value) byte = reader.u8();
            restoredCPU.SetFRPhysical(i, value);
        }
        for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) restoredCPU.SetPRPhysical(i, reader.u8() != 0);
        for (size_t i = 0; i < NUM_BRANCH_REGISTERS; ++i) restoredCPU.SetBR(i, reader.u64());
        for (size_t i = 0; i < NUM_REGION_REGISTERS; ++i) restoredCPU.SetRR(i, reader.u64());
        for (size_t i = 0; i < NUM_CONTROL_REGISTERS; ++i) restoredCPU.SetCR(i, reader.u64());
        for (size_t set = 0; set < 2; ++set) {
            for (size_t i = 0; i < NUM_TRANSLATION_REGISTERS; ++i) {
                TranslationRegisterState tr;
                tr.physicalAddress = reader.u64();
                tr.virtualAddress = reader.u64();
                tr.itir = reader.u64();
                tr.regionValue = reader.u64();
                tr.valid = reader.u8() != 0;
                if (set == 0) restoredCPU.SetITRStateForCheckpoint(i, tr);
                else restoredCPU.SetDTRStateForCheckpoint(i, tr);
            }
        }
        if (checkpointBlobVersion >= 4) {
            for (size_t i = 0; i < NUM_INSTRUCTION_TLB_ENTRIES; ++i) {
                TranslationRegisterState entry;
                entry.physicalAddress = reader.u64();
                entry.virtualAddress = reader.u64();
                entry.itir = reader.u64();
                entry.regionValue = reader.u64();
                entry.valid = reader.u8() != 0;
                restoredCPU.SetITLBStateForCheckpoint(i, entry);
            }
            for (size_t i = 0; i < NUM_DATA_TLB_ENTRIES; ++i) {
                TranslationRegisterState entry;
                entry.physicalAddress = reader.u64();
                entry.virtualAddress = reader.u64();
                entry.itir = reader.u64();
                entry.regionValue = reader.u64();
                entry.valid = reader.u8() != 0;
                restoredCPU.SetDTLBStateForCheckpoint(i, entry);
            }
            const uint64_t itlbReplacementIndex = reader.u64();
            const uint64_t dtlbReplacementIndex = reader.u64();
            if (itlbReplacementIndex >= NUM_INSTRUCTION_TLB_ENTRIES ||
                dtlbReplacementIndex >= NUM_DATA_TLB_ENTRIES) {
                return false;
            }
            restoredCPU.SetITLBReplacementIndexForCheckpoint(
                static_cast<size_t>(itlbReplacementIndex));
            restoredCPU.SetDTLBReplacementIndexForCheckpoint(
                static_cast<size_t>(dtlbReplacementIndex));
        }
        for (size_t i = 0; i < NUM_APPLICATION_REGISTERS; ++i) restoredCPU.SetAR(i, reader.u64());
        RSEState rse;
        rse.cfm = reader.u64();
        rse.rsc = reader.u64();
        rse.bsp = reader.u64();
        rse.bspstore = reader.u64();
        rse.rnat = reader.u64();
        rse.pfs = reader.u64();
        rse.sof = reader.u8();
        rse.sol = reader.u8();
        rse.sor = reader.u8();
        rse.bspLoad = reader.u64();
        rse.bof = reader.u8();
        rse.storeReg = reader.u8();
        rse.loadReg = reader.u8();
        if (rse.bof >= NUM_STACKED_GENERAL_REGISTERS ||
            rse.storeReg >= NUM_STACKED_GENERAL_REGISTERS ||
            rse.loadReg >= NUM_STACKED_GENERAL_REGISTERS) return false;
        for (RSERegisterPartition& partition : rse.physicalPartition) {
            const uint8_t encodedPartition = reader.u8();
            if (encodedPartition > static_cast<uint8_t>(RSERegisterPartition::CURRENT)) {
                return false;
            }
            partition = static_cast<RSERegisterPartition>(encodedPartition);
        }
        const uint64_t ip = reader.u64();
        const uint64_t cfm = reader.u64();
        const uint64_t psr = reader.u64();
        const uint8_t cfmSof = static_cast<uint8_t>(cfm & 0x7FU);
        const uint8_t cfmSol = static_cast<uint8_t>((cfm >> 7) & 0x7FU);
        const uint8_t cfmSor = static_cast<uint8_t>((cfm >> 14) & 0x0FU);
        if (rse.cfm != cfm || rse.sof != cfmSof || rse.sol != cfmSol ||
            rse.sor != cfmSor || cfmSof > NUM_STACKED_GENERAL_REGISTERS ||
            cfmSol > cfmSof || rse.rsc != restoredCPU.GetRSC() ||
            rse.bsp != restoredCPU.GetBSP() ||
            rse.bspstore != restoredCPU.GetBSPSTORE() ||
            rse.rnat != restoredCPU.GetRNAT() || rse.pfs != restoredCPU.GetPFS()) {
            return false;
        }
        restoredCPU.SetIP(ip);
        restoredCPU.SetCFM(cfm);
        if (checkpointBlobVersion < 5) {
            // Legacy checkpoints did not model the PSR.bn static-register bank.
            // The pre-banking emulator exposed a single GR16-GR31 file; the
            // architecturally selected bank for non-interrupt (firmware,
            // bootloader and kernel) execution is bank 1, which is also the
            // bank the kernel's startup rfi selects.  Resume the single-file
            // context in bank 1 so the bootloader's static-register writes and
            // the kernel's bank-1 reads observe the same registers.
            restoredCPU.SetPSR(psr | IA64_PSR_BN_MASK);
        } else {
            restoredCPU.SetPSR(psr);
        }
        restoredCPU.SetRSEStateForCheckpoint(rse);
        if (checkpointBlobVersion >= 3) {
            for (size_t i = 0; i < NUM_CPUID_REGISTERS; ++i) {
                restoredCPU.SetCPUIDForCheckpoint(i, reader.u64());
            }
        }

        const uint64_t currentSlot = reader.u64();
        const bool bundleValid = reader.u8() != 0;
        std::array<bool, NUM_PREDICATE_REGISTERS> predicateSnapshot{};
        for (bool& predicate : predicateSnapshot) predicate = reader.u8() != 0;
        const uint64_t interruptVectorBase = reader.u64();
        const std::vector<uint8_t> pendingInterrupts = reader.bytes(kMaxCheckpointVectorEntries);

        const uint64_t restoredTpl = reader.u64();
        const uint64_t restoredExitCount = reader.u64();
        const uint64_t restoredFileBytes = reader.u64();
        const std::string restoredLastCall = reader.string(kMaxCheckpointStringBytes);
        const uint64_t restoredLastCallIP = reader.u64();
        const uint64_t restoredDescriptorAddress = reader.u64();
        const uint64_t restoredDescriptorCode = reader.u64();
        const uint64_t restoredDescriptorGp = reader.u64();
        const uint64_t restoredHandoffMemorySize = reader.u64();
        const bool restoredHandoffInitialized = reader.u8() != 0;
        const uint64_t inputCount = reader.u64();
        if (!reader.valid() || inputCount > kMaxCheckpointVectorEntries) return false;
        std::deque<EfiInputKey> restoredInputQueue;
        for (uint64_t i = 0; i < inputCount; ++i) {
            EfiInputKey key;
            key.scanCode = static_cast<uint16_t>(reader.u32());
            key.unicodeChar = static_cast<uint16_t>(reader.u32());
            key.shiftState = reader.u32();
            key.toggleState = static_cast<uint8_t>(reader.u32());
            restoredInputQueue.push_back(key);
        }

        auto readFlag = [&reader](bool& value) {
            const uint8_t raw = reader.u8();
            if (!reader.valid() || raw > 1) return false;
            value = raw != 0;
            return true;
        };
        auto readSize = [&reader](size_t& value) {
            const uint64_t raw = reader.u64();
            return reader.valid() && checkpointSizeFromU64(raw, value);
        };
        auto readCount = [&reader, &readSize](size_t& value) {
            return readSize(value) && value <= kMaxCheckpointVectorEntries;
        };

        const uint64_t restoredDescriptorFieldAddress = reader.u64();
        const uint64_t restoredNextSyntheticHandle = reader.u64();
        std::array<size_t, 36> restoredCounters{};
        for (size_t& counter : restoredCounters) {
            if (!readSize(counter)) return false;
        }
        const uint64_t restoredTotalFileBytes = reader.u64();
        size_t restoredDescriptorCalls = 0;
        size_t restoredGpSwitches = 0;
        size_t restoredSuspiciousGp = 0;
        size_t restoredUnknownRegion = 0;
        size_t restoredRecoveredLoads = 0;
        size_t restoredPostTraceBudget = 0;
        if (!readSize(restoredDescriptorCalls) || !readSize(restoredGpSwitches) ||
            !readSize(restoredSuspiciousGp) || !readSize(restoredUnknownRegion) ||
            !readSize(restoredRecoveredLoads) || !readSize(restoredPostTraceBudget)) return false;
        bool restoredPostTraceActive = false;
        if (!readFlag(restoredPostTraceActive)) return false;
        const uint64_t restoredPostSimpleFsAddress = reader.u64();
        const std::string restoredLastEfiCallName = reader.string(kMaxCheckpointStringBytes);
        const uint64_t restoredLastEfiCallIP = reader.u64();
        const uint64_t restoredLastDescriptorAddress = reader.u64();
        const uint64_t restoredLastDescriptorCode = reader.u64();
        const uint64_t restoredLastDescriptorGp = reader.u64();

        size_t branchTargetCount = 0;
        if (!readCount(branchTargetCount)) return false;
        std::vector<uint64_t> restoredBranchTargets;
        restoredBranchTargets.reserve(branchTargetCount);
        for (size_t i = 0; i < branchTargetCount; ++i) restoredBranchTargets.push_back(reader.u64());

        size_t recentInstructionCount = 0;
        if (!readCount(recentInstructionCount)) return false;
        std::deque<RecentInstructionTrace> restoredRecentInstructions;
        for (size_t i = 0; i < recentInstructionCount; ++i) {
            RecentInstructionTrace entry;
            entry.ip = reader.u64();
            if (!readSize(entry.slot)) return false;
            entry.disasm = reader.string(kMaxCheckpointStringBytes);
            restoredRecentInstructions.push_back(std::move(entry));
        }
        size_t recentWriteCount = 0;
        if (!readCount(recentWriteCount)) return false;
        std::deque<RecentRegisterWriteTrace> restoredRecentWrites;
        for (size_t i = 0; i < recentWriteCount; ++i) {
            RecentRegisterWriteTrace entry;
            if (!readSize(entry.reg)) return false;
            entry.value = reader.u64(); entry.ip = reader.u64();
            if (!readSize(entry.slot)) return false;
            entry.disasm = reader.string(kMaxCheckpointStringBytes);
            restoredRecentWrites.push_back(std::move(entry));
        }
        size_t restoredRepeatCount = 0;
        if (!readSize(restoredRepeatCount)) return false;
        const uint64_t restoredPlacementSteps = reader.u64();
        const uint64_t restoredPlacementBytes = reader.u64();
        size_t placementEventCount = 0;
        if (!readCount(placementEventCount)) return false;
        std::vector<EfiTraceSummary::PlacementEvent> restoredPlacementEvents;
        restoredPlacementEvents.reserve(placementEventCount);
        for (size_t i = 0; i < placementEventCount; ++i) {
            EfiTraceSummary::PlacementEvent event;
            event.step = reader.u64(); event.destination = reader.u64(); event.source = reader.u64();
            event.length = reader.u64(); event.cumulativeFileBackedBytes = reader.u64();
            event.elfOffset = reader.u64();
            const uint64_t segment = reader.u64();
            if (segment > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) &&
                segment < static_cast<uint64_t>(-std::numeric_limits<int32_t>::max() - 1LL)) return false;
            event.segmentIndex = static_cast<int>(static_cast<int64_t>(segment));
            restoredPlacementEvents.push_back(event);
        }

        size_t protocolCount = 0;
        if (!readCount(protocolCount)) return false;
        std::vector<EfiProtocolAttachment> restoredProtocolAttachments;
        restoredProtocolAttachments.reserve(protocolCount);
        for (size_t i = 0; i < protocolCount; ++i) {
            EfiProtocolAttachment attachment;
            attachment.handle = reader.u64();
            for (uint8_t& byte : attachment.protocol) byte = reader.u8();
            attachment.interfaceAddress = reader.u64();
            restoredProtocolAttachments.push_back(attachment);
        }

        size_t fileHandleCount = 0;
        if (!readCount(fileHandleCount)) return false;
        std::map<uint64_t, EfiFileHandle> restoredFileHandles;
        for (size_t i = 0; i < fileHandleCount; ++i) {
            const uint64_t key = reader.u64();
            EfiFileHandle handle;
            handle.protocolAddress = reader.u64();
            handle.path = reader.string(kMaxCheckpointStringBytes);
            if (!readFlag(handle.isDirectory)) return false;
            handle.data = reader.bytes(kMaxCheckpointBlobBytes);
            size_t directoryEntryCount = 0;
            if (!readCount(directoryEntryCount)) return false;
            handle.directoryEntries.reserve(directoryEntryCount);
            for (size_t n = 0; n < directoryEntryCount; ++n) {
                guideXOS::FATFileInfo entry;
                entry.name = reader.string(kMaxCheckpointStringBytes);
                if (!readFlag(entry.isDirectory)) return false;
                entry.size = reader.u32(); entry.firstCluster = reader.u32(); entry.attributes = reader.u8();
                handle.directoryEntries.push_back(std::move(entry));
            }
            if (!readSize(handle.directoryIndex)) return false;
            handle.position = reader.u64();
            if (!reader.valid() || !restoredFileHandles.emplace(key, std::move(handle)).second) return false;
        }

        size_t memoryMapCount = 0;
        if (!readCount(memoryMapCount)) return false;
        std::vector<EfiMemoryDescriptor> restoredMemoryMap;
        restoredMemoryMap.reserve(memoryMapCount);
        for (size_t i = 0; i < memoryMapCount; ++i) {
            EfiMemoryDescriptor descriptor;
            descriptor.type = reader.u32(); descriptor.physicalStart = reader.u64();
            descriptor.numberOfPages = reader.u64(); descriptor.attributes = reader.u64();
            restoredMemoryMap.push_back(descriptor);
        }
        size_t reservationCount = 0;
        if (!readCount(reservationCount)) return false;
        std::vector<EfiMemoryReservation> restoredReservations;
        restoredReservations.reserve(reservationCount);
        for (size_t i = 0; i < reservationCount; ++i) {
            EfiMemoryReservation reservation;
            reservation.type = reader.u32(); reservation.physicalStart = reader.u64();
            reservation.numberOfPages = reader.u64(); restoredReservations.push_back(reservation);
        }
        size_t pageAllocationCount = 0;
        if (!readCount(pageAllocationCount)) return false;
        std::vector<EfiPageAllocation> restoredPageAllocations;
        restoredPageAllocations.reserve(pageAllocationCount);
        for (size_t i = 0; i < pageAllocationCount; ++i) {
            EfiPageAllocation allocation;
            allocation.physicalStart = reader.u64(); allocation.numberOfPages = reader.u64();
            allocation.type = reader.u32(); restoredPageAllocations.push_back(allocation);
        }
        size_t poolAllocationCount = 0;
        if (!readCount(poolAllocationCount)) return false;
        std::vector<EfiPoolAllocation> restoredPoolAllocations;
        restoredPoolAllocations.reserve(poolAllocationCount);
        for (size_t i = 0; i < poolAllocationCount; ++i) {
            EfiPoolAllocation allocation;
            allocation.physicalStart = reader.u64(); allocation.numberOfPages = reader.u64();
            allocation.type = reader.u32(); restoredPoolAllocations.push_back(allocation);
        }
        size_t loadedImageCount = 0;
        if (!readCount(loadedImageCount)) return false;
        std::map<uint64_t, EfiLoadedImage> restoredLoadedImages;
        for (size_t i = 0; i < loadedImageCount; ++i) {
            const uint64_t key = reader.u64();
            EfiLoadedImage image;
            image.handle = reader.u64(); image.protocolAddress = reader.u64(); image.parentHandle = reader.u64();
            image.deviceHandle = reader.u64(); image.imageBase = reader.u64(); image.imageSize = reader.u64();
            image.entryPoint = reader.u64(); image.globalPointer = reader.u64(); image.filePath = reader.u64();
            if (!reader.valid() || !restoredLoadedImages.emplace(key, image).second) return false;
        }
        const uint64_t restoredMemoryMapKey = reader.u64();
        const uint64_t restoredMemoryMapMemorySize = reader.u64();
        bool restoredMemoryMapInitialized = false;
        if (!readFlag(restoredMemoryMapInitialized)) return false;
        const std::vector<uint8_t> restoredBootImage = reader.bytes(kMaxCheckpointBlobBytes);
        bool restoredBootImageFromManager = false;
        if (!readFlag(restoredBootImageFromManager)) return false;
        const uint64_t restoredHandoffLayoutSize = reader.u64();
        bool restoredHandoffLayoutInitialized = false;
        if (!readFlag(restoredHandoffLayoutInitialized)) return false;
        const uint64_t restoredRegisterConfigTarget = reader.u64();
        const uint64_t restoredRegisterConfigCallsite = reader.u64();
        bool restoredRegisterConfigArmed = false;
        if (!readFlag(restoredRegisterConfigArmed)) return false;
        bool restoredBoundaryPending = false;
        bool restoredBoundaryValid = false;
        if (!readFlag(restoredBoundaryPending) || !readFlag(restoredBoundaryValid)) return false;
        EfiHandoffCheckpointBoundary restoredBoundary;
        restoredBoundary.valid = restoredBoundaryValid;
        restoredBoundary.callerIP = reader.u64();
        if (!readSize(restoredBoundary.callerSlot)) return false;
        restoredBoundary.rawTarget = reader.u64(); restoredBoundary.targetIP = reader.u64();
        if (!readSize(restoredBoundary.targetSlot)) return false;
        bool restoredCheckpointConsumed = false;
        bool restoredHasCachedInstruction = false;
        if (!readFlag(restoredCheckpointConsumed) || !readFlag(restoredHasCachedInstruction) ||
            restoredHasCachedInstruction || !reader.valid() ||
            bundleValid || currentSlot != 0) return false;
        bool restoredInterruptInService = false;
        uint8_t restoredInServiceVector = IA64_SPURIOUS_INT_VECTOR;
        bool restoredTimerCompareLatched = false;
        bool restoredIntervalTimerConfigured = false;
        // The original checkpoint predates local interrupt-controller state.
        // Treat the trailing fields as optional so the authentic SAL
        // checkpoint remains loadable without rewriting it.
        if (reader.remaining() != 0) {
            if (!readFlag(restoredInterruptInService)) return false;
            restoredInServiceVector = reader.u8();
            if (!readFlag(restoredTimerCompareLatched)) return false;
            if (reader.remaining() != 0 && !readFlag(restoredIntervalTimerConfigured)) return false;
        }
        if (!reader.valid() || reader.remaining() != 0) return false;

        state_.getCPUState() = restoredCPU;
        state_.currentBundle_ = Bundle();
        state_.currentSlot_ = 0;
        state_.bundleValid_ = false;
        state_.predicateGroupSnapshot_ = predicateSnapshot;
        state_.interruptVectorBase_ = interruptVectorBase;
        state_.pendingInterrupts_ = pendingInterrupts;
        efiCurrentTpl_ = restoredTpl;
        efiExitBootServicesCalls_ = static_cast<size_t>(restoredExitCount);
        efiTotalFileBytesRead_ = restoredFileBytes;
        lastEfiCallName_ = restoredLastCall;
        lastEfiCallIP_ = restoredLastCallIP;
        lastDescriptorAddress_ = restoredDescriptorAddress;
        lastDescriptorCode_ = restoredDescriptorCode;
        lastDescriptorGp_ = restoredDescriptorGp;
        efiHandoffLayoutMemorySize_ = restoredHandoffMemorySize;
        efiHandoffLayoutInitialized_ = restoredHandoffInitialized;
        efiInputQueue_ = std::move(restoredInputQueue);
        hasCachedInstruction_ = false;
        lastEfiDescriptorFieldAddress_ = restoredDescriptorFieldAddress;
        efiNextSyntheticHandle_ = restoredNextSyntheticHandle;
        size_t counterIndex = 0;
        efiTextOutputCalls_ = restoredCounters[counterIndex++];
        efiTextOutputMirrored_ = restoredCounters[counterIndex++];
        efiTextOutputFramebuffer_ = restoredCounters[counterIndex++];
        efiOpenVolumeCalls_ = restoredCounters[counterIndex++];
        efiSimpleFsProtocolReturns_ = restoredCounters[counterIndex++];
        efiGenericSuccessCalls_ = restoredCounters[counterIndex++];
        efiGenericUnsupportedCalls_ = restoredCounters[counterIndex++];
        efiZeroGuidProtocolCalls_ = restoredCounters[counterIndex++];
        efiHandleProtocolCalls_ = restoredCounters[counterIndex++];
        efiLocateHandleCalls_ = restoredCounters[counterIndex++];
        efiLocateProtocolCalls_ = restoredCounters[counterIndex++];
        efiGetMemoryMapCalls_ = restoredCounters[counterIndex++];
        efiExitBootServicesCalls_ = restoredCounters[counterIndex++];
        efiAllocatePoolCalls_ = restoredCounters[counterIndex++];
        efiAllocatePagesCalls_ = restoredCounters[counterIndex++];
        efiFreePagesCalls_ = restoredCounters[counterIndex++];
        efiFreePoolCalls_ = restoredCounters[counterIndex++];
        efiCopyMemCalls_ = restoredCounters[counterIndex++];
        efiLoadImageCalls_ = restoredCounters[counterIndex++];
        efiStartImageCalls_ = restoredCounters[counterIndex++];
        efiSetMemCalls_ = restoredCounters[counterIndex++];
        efiFileOpenCalls_ = restoredCounters[counterIndex++];
        efiFileReadCalls_ = restoredCounters[counterIndex++];
        efiFileGetInfoCalls_ = restoredCounters[counterIndex++];
        efiFileCloseCalls_ = restoredCounters[counterIndex++];
        efiFileSetPositionCalls_ = restoredCounters[counterIndex++];
        efiFileGetPositionCalls_ = restoredCounters[counterIndex++];
        efiReadKeyStrokeCalls_ = restoredCounters[counterIndex++];
        efiReadKeyStrokeExCalls_ = restoredCounters[counterIndex++];
        efiReadKeyStrokeNotReadyCalls_ = restoredCounters[counterIndex++];
        efiReadKeyStrokeSuccessCalls_ = restoredCounters[counterIndex++];
        efiReadKeyStrokeExNotReadyCalls_ = restoredCounters[counterIndex++];
        efiReadKeyStrokeExSuccessCalls_ = restoredCounters[counterIndex++];
        efiWaitForEventCalls_ = restoredCounters[counterIndex++];
        efiCheckEventCalls_ = restoredCounters[counterIndex++];
        efiFirstSuccessfulFileOpen_ = restoredCounters[counterIndex++];
        efiTotalFileBytesRead_ = restoredTotalFileBytes;
        descriptorCallCount_ = restoredDescriptorCalls; gpSwitchCount_ = restoredGpSwitches;
        suspiciousGpCount_ = restoredSuspiciousGp; unknownRegionCallCount_ = restoredUnknownRegion;
        recoveredLoadStoreCount_ = restoredRecoveredLoads; postSimpleFsTraceBudget_ = restoredPostTraceBudget;
        postSimpleFsTraceActive_ = restoredPostTraceActive; postSimpleFsProtocolAddress_ = restoredPostSimpleFsAddress;
        lastEfiCallName_ = restoredLastEfiCallName; lastEfiCallIP_ = restoredLastEfiCallIP;
        lastDescriptorAddress_ = restoredLastDescriptorAddress; lastDescriptorCode_ = restoredLastDescriptorCode;
        lastDescriptorGp_ = restoredLastDescriptorGp; lastBranchTargets_ = std::move(restoredBranchTargets);
        recentInstructions_ = std::move(restoredRecentInstructions);
        recentTrackedRegisterWrites_ = std::move(restoredRecentWrites);
        recentInstructionSequenceRepeatCount_ = restoredRepeatCount;
        placementStepCount_ = restoredPlacementSteps; placementFileBackedBytes_ = restoredPlacementBytes;
        placementEvents_ = std::move(restoredPlacementEvents);
        efiProtocolAttachments_ = std::move(restoredProtocolAttachments);
        efiFileHandles_ = std::move(restoredFileHandles); efiMemoryMap_ = std::move(restoredMemoryMap);
        efiMemoryReservations_ = std::move(restoredReservations); efiPageAllocations_ = std::move(restoredPageAllocations);
        efiPoolAllocations_ = std::move(restoredPoolAllocations); efiLoadedImages_ = std::move(restoredLoadedImages);
        efiMemoryMapKey_ = restoredMemoryMapKey; efiMemoryMapMemorySize_ = restoredMemoryMapMemorySize;
        efiMemoryMapInitialized_ = restoredMemoryMapInitialized; efiBootImage_ = restoredBootImage;
        efiBootFat_.reset(); efiBootImageFromVmManager_ = restoredBootImageFromManager;
        efiHandoffLayoutMemorySize_ = restoredHandoffLayoutSize; efiHandoffLayoutInitialized_ = restoredHandoffLayoutInitialized;
        // The checkpoint stores the layout's memory-size decision, while the
        // derived handoff addresses are process-global.  Rebuild those
        // globals before the next instruction can compare a guest branch
        // target with the PAL/SAL entry points.
        if (efiHandoffLayoutInitialized_) {
            EfiHandoffLayout restoredLayout{};
            if (tryComputeEfiHandoffLayout(efiHandoffLayoutMemorySize_, restoredLayout)) {
                applyEfiHandoffLayoutBase(restoredLayout.base);
            } else {
                resetEfiHandoffLayoutGlobals();
            }
        }
        pendingRegisterConfigEntryTarget_ = restoredRegisterConfigTarget;
        pendingRegisterConfigEntryCallsite_ = restoredRegisterConfigCallsite;
        pendingRegisterConfigEntryArmed_ = restoredRegisterConfigArmed;
        efiHandoffBoundaryPending_ = restoredBoundaryPending; efiHandoffBoundary_ = restoredBoundary;
        efiHandoffCheckpointConsumed_ = restoredCheckpointConsumed;
        interruptInService_ = restoredInterruptInService;
        inServiceVector_ = restoredInServiceVector;
        timerCompareLatched_ = restoredTimerCompareLatched;
        intervalTimerConfigured_ = restoredIntervalTimerConfigured ||
                                   restoredCPU.GetCR(IA64_CR_ITM) != 0;
        interruptTelemetry_ = IA64InterruptTelemetry();
        efiFileReadTrace_.clear();
        return true;
    } catch (...) {
        return false;
    }
}

std::vector<uint8_t> IA64ISAPlugin::serialize_state() const {
    size_t stateSize = state_.getStateSize();
    std::vector<uint8_t> data(stateSize);
    state_.serialize(data.data());
    return data;
}

bool IA64ISAPlugin::deserialize_state(const std::vector<uint8_t>& data) {
    try {
        if (data.size() < state_.getStateSize()) {
            return false;
        }
        
        state_.deserialize(data.data());
        hasCachedInstruction_ = false;
        efiFileReadTrace_.clear();
        return true;
    } catch (...) {
        return false;
    }
}

std::string IA64ISAPlugin::dumpState() const {
    return state_.toString();
}

std::string IA64ISAPlugin::disassemble(IMemory& memory, uint64_t address) {
    try {
        uint8_t bundleData[16];
        memory.Read(address, bundleData, 16);
        
        Bundle bundle = decoder_.DecodeBundleAt(bundleData, address);
        
        std::stringstream ss;
        ss << "Bundle at 0x" << std::hex << address << std::dec << ":\n";
        for (size_t i = 0; i < bundle.instructions.size(); ++i) {
            ss << "  [" << i << "] " << bundle.instructions[i].GetDisassembly() << "\n";
        }
        
        return ss.str();
    } catch (const std::exception& e) {
        return std::string("<disassembly error: ") + e.what() + ">";
    }
}

bool IA64ISAPlugin::hasFeature(const std::string& feature) const {
    // IA-64 features
    if (feature == "predication") return true;
    if (feature == "register_rotation") return true;
    if (feature == "register_stack") return true;
    if (feature == "bundles") return true;
    if (feature == "epic") return true;
    if (feature == "speculation") return false;  // Not yet implemented
    if (feature == "advanced_loads") return false;  // Not yet implemented
    
    return false;
}

// ============================================================================
// IA-64 Specific Methods
// ============================================================================

uint64_t IA64ISAPlugin::readGR(size_t index) const {
    if (index >= NUM_GENERAL_REGISTERS) {
        throw std::out_of_range("General register index out of range");
    }
    
    return state_.getCPUState().GetGR(index);
}

void IA64ISAPlugin::writeGR(size_t index, uint64_t value) {
    if (index >= NUM_GENERAL_REGISTERS) {
        throw std::out_of_range("General register index out of range");
    }
    
    // GR0 is hardwired to zero
    if (index == 0) {
        return;
    }
    
    state_.getCPUState().SetGR(index, value);
}

bool IA64ISAPlugin::readPR(size_t index) const {
    if (index >= NUM_PREDICATE_REGISTERS) {
        throw std::out_of_range("Predicate register index out of range");
    }
    
    return state_.getCPUState().GetPR(index);
}

void IA64ISAPlugin::writePR(size_t index, bool value) {
    if (index >= NUM_PREDICATE_REGISTERS) {
        throw std::out_of_range("Predicate register index out of range");
    }
    
    // PR0 is hardwired to true
    if (index == 0) {
        return;
    }
    
    state_.getCPUState().SetPR(index, value);
}

uint64_t IA64ISAPlugin::readBR(size_t index) const {
    return state_.getCPUState().GetBR(index);
}

void IA64ISAPlugin::writeBR(size_t index, uint64_t value) {
    state_.getCPUState().SetBR(index, value);
}

uint64_t IA64ISAPlugin::getCFM() const {
    return state_.getCPUState().GetCFM();
}

void IA64ISAPlugin::setCFM(uint64_t value) {
    state_.getCPUState().SetCFM(value);
}

void IA64ISAPlugin::queueInterrupt(uint8_t vector) {
    if (vector <= IA64_SPURIOUS_INT_VECTOR) {
        return;
    }
    state_.pendingInterrupts_.push_back(vector);
    ++interruptTelemetry_.queuedInterrupts;
}

bool IA64ISAPlugin::hasPendingInterrupt() const {
    return !state_.pendingInterrupts_.empty();
}

void IA64ISAPlugin::setInterruptsEnabled(bool enabled) {
    // Set/clear interrupt enable bit in PSR
    uint64_t psr = state_.getCPUState().GetPSR();
    if (enabled) {
        psr |= (1ULL << 14);  // PSR.i bit
    } else {
        psr &= ~(1ULL << 14);
    }
    state_.getCPUState().SetPSR(psr);
}

bool IA64ISAPlugin::areInterruptsEnabled() const {
    uint64_t psr = state_.getCPUState().GetPSR();
    return (psr & (1ULL << 14)) != 0;  // PSR.i bit
}

void IA64ISAPlugin::setInterruptVectorBase(uint64_t baseAddress) {
    state_.interruptVectorBase_ = baseAddress;
}

uint64_t IA64ISAPlugin::getInterruptVectorBase() const {
    return state_.interruptVectorBase_;
}

void IA64ISAPlugin::advanceITC(uint64_t ticks) {
    state_.getCPUState().AdvanceITC(ticks);
    updateIntervalTimer();
}

uint64_t IA64ISAPlugin::readControlRegister(size_t selector) {
    CPUState& cpu = state_.getCPUState();
    if (selector < interruptTelemetry_.indirectControlRegisterReadHistogram.size()) {
        ++interruptTelemetry_.indirectControlRegisterReadHistogram[selector];
    }
    if (isIA64IrrSelector(selector)) {
        uint64_t irr = 0;
        const size_t bank = ia64IrrBankForSelector(selector);
        for (const uint8_t vector : state_.pendingInterrupts_) {
            if ((static_cast<size_t>(vector) >> 6) == bank) {
                irr |= 1ULL << (vector & 63U);
            }
        }
        ++interruptTelemetry_.irrReads;
        if (interruptTelemetry_.irrReads == 2) {
            interruptTelemetry_.secondIrrReadSeen = true;
            interruptTelemetry_.secondIrrReadValue = irr;
        }
        return irr;
    }
    if (selector != IA64_CR_IVR) {
        if (selector >= NUM_CONTROL_REGISTERS) {
            throw std::out_of_range("IA-64 control-register selector out of range");
        }
        return cpu.GetCR(selector);
    }

    ++interruptTelemetry_.ivrReads;
    uint8_t vector = IA64_SPURIOUS_INT_VECTOR;
    if (interruptInService_) {
        // The IVT entry reads IVR to recover the vector that caused entry.
        // Once EOI clears in-service state, a later read selects the next
        // eligible pending vector or returns the architectural spurious code.
        vector = inServiceVector_;
        const auto pending = std::find(state_.pendingInterrupts_.begin(),
                                       state_.pendingInterrupts_.end(), vector);
        if (pending != state_.pendingInterrupts_.end()) {
            state_.pendingInterrupts_.erase(pending);
        }
    } else {
        const int pendingIndex = findHighestEligibleInterrupt();
        if (pendingIndex >= 0) {
            vector = state_.pendingInterrupts_[static_cast<size_t>(pendingIndex)];
            state_.pendingInterrupts_.erase(
                state_.pendingInterrupts_.begin() + pendingIndex);
            interruptInService_ = true;
            inServiceVector_ = vector;
        } else {
            ++interruptTelemetry_.spuriousIvrReads;
        }
    }

    ++interruptTelemetry_.ivrVectorHistogram[vector];
    noteInterruptTransaction(vector);
    const uint64_t timerVector = cpu.GetCR(IA64_CR_ITV) & 0xFFULL;
    if (vector == timerVector && vector != IA64_SPURIOUS_INT_VECTOR) {
        ++interruptTelemetry_.timerVectorReads;
    } else if (vector != IA64_SPURIOUS_INT_VECTOR) {
        ++interruptTelemetry_.otherVectorReads;
    }
    return vector;
}

void IA64ISAPlugin::writeControlRegister(size_t selector, uint64_t value) {
    if (selector >= NUM_CONTROL_REGISTERS) {
        throw std::out_of_range("IA-64 control-register selector out of range");
    }

    CPUState& cpu = state_.getCPUState();
    if (selector < interruptTelemetry_.indirectControlRegisterWriteHistogram.size()) {
        ++interruptTelemetry_.indirectControlRegisterWriteHistogram[selector];
    }
    if (isIA64IrrSelector(selector)) {
        throw std::runtime_error("IA-64 Illegal Operation fault: write to read-only CR.IRR");
    }
    switch (selector) {
        case IA64_CR_EOI:
            cpu.SetCR(selector, value);
            ++interruptTelemetry_.eoiWrites;
            if (interruptInService_) {
                ++interruptTelemetry_.interruptReturns;
                if (inServiceVector_ == (cpu.GetCR(IA64_CR_ITV) & 0xFFULL) &&
                    interruptTelemetry_.firstTimerEoiIP == 0) {
                    interruptTelemetry_.firstTimerEoiIP = cpu.GetIP();
                }
                interruptInService_ = false;
                inServiceVector_ = IA64_SPURIOUS_INT_VECTOR;
            }
            break;
        case IA64_CR_TPR:
            cpu.SetCR(selector, value);
            ++interruptTelemetry_.tprWrites;
            break;
        case IA64_CR_ITV:
            cpu.SetCR(selector, value);
            ++interruptTelemetry_.itvWrites;
            if (!interruptTelemetry_.firstItvWriteSeen) {
                interruptTelemetry_.firstItvWriteSeen = true;
                interruptTelemetry_.firstItvWriteIP = cpu.GetIP();
                interruptTelemetry_.firstItvValue = value;
            }
            updateIntervalTimer();
            break;
        case IA64_CR_ITM:
            cpu.SetCR(selector, value);
            ++interruptTelemetry_.itmWrites;
            timerCompareLatched_ = false;
            intervalTimerConfigured_ = true;
            if (!interruptTelemetry_.firstItmWriteSeen) {
                interruptTelemetry_.firstItmWriteSeen = true;
                interruptTelemetry_.firstItmWriteIP = cpu.GetIP();
                interruptTelemetry_.firstItmValue = value;
                interruptTelemetry_.firstItmProgrammingITC = cpu.GetAR(44);
            } else if (interruptTelemetry_.firstTimerFiringSeen &&
                       interruptTelemetry_.firstReplacementITM == 0) {
                interruptTelemetry_.firstReplacementITM = value;
            }
            updateIntervalTimer();
            break;
        default:
            cpu.SetCR(selector, value);
            break;
    }
}

bool IA64ISAPlugin::tryDeliverPendingInterrupt() {
    return servicePendingInterrupt();
}

bool IA64ISAPlugin::isInterruptEligible(uint8_t vector) const {
    if (vector <= IA64_SPURIOUS_INT_VECTOR) return false;
    const uint64_t tpr = state_.getCPUState().GetCR(IA64_CR_TPR);
    // TPR's priority-class field is bits 7:4.  The low nibble is not a
    // Boolean mask; vectors in a higher class remain deliverable.
    return (vector >> 4) > ((tpr >> 4) & 0x0FULL);
}

int IA64ISAPlugin::findHighestEligibleInterrupt() const {
    int best = -1;
    uint8_t bestVector = IA64_SPURIOUS_INT_VECTOR;
    for (size_t index = 0; index < state_.pendingInterrupts_.size(); ++index) {
        const uint8_t vector = state_.pendingInterrupts_[index];
        if (!isInterruptEligible(vector)) continue;
        if (best < 0 || vector > bestVector) {
            best = static_cast<int>(index);
            bestVector = vector;
        }
    }
    return best;
}

void IA64ISAPlugin::updateIntervalTimer() {
    CPUState& cpu = state_.getCPUState();
    const uint64_t itv = cpu.GetCR(IA64_CR_ITV);
    const uint64_t itm = cpu.GetCR(IA64_CR_ITM);
    const uint64_t itc = cpu.GetAR(44);
    if (!intervalTimerConfigured_ || timerCompareLatched_ ||
        (itv & IA64_ITV_MASK) != 0 ||
        static_cast<int64_t>(itc - itm) < 0) {
        return;
    }

    const uint8_t vector = static_cast<uint8_t>(itv & 0xFFULL);
    if (vector <= IA64_SPURIOUS_INT_VECTOR) return;
    timerCompareLatched_ = true;
    state_.pendingInterrupts_.push_back(vector);
    ++interruptTelemetry_.queuedInterrupts;
    ++interruptTelemetry_.timerCompareEvents;
    if (!interruptTelemetry_.firstTimerFiringSeen) {
        interruptTelemetry_.firstTimerFiringSeen = true;
        interruptTelemetry_.firstTimerFiringITC = itc;
        interruptTelemetry_.firstTimerVector = vector;
        const uint64_t iva = cpu.GetCR(IA64_CR_IVA);
        interruptTelemetry_.firstTimerHandlerIP =
            (iva != 0 ? iva : state_.interruptVectorBase_) +
            ia64IvtEntryOffset(IA64_EXTERNAL_INTERRUPT_VECTOR);
    }
}

void IA64ISAPlugin::noteInterruptTransaction(uint8_t vector) {
    const CPUState& cpu = state_.getCPUState();
    const uint64_t tpr = cpu.GetCR(IA64_CR_TPR);
    const uint64_t itv = cpu.GetCR(IA64_CR_ITV);
    const uint64_t itm = cpu.GetCR(IA64_CR_ITM);
    if (lastInterruptTransactionValid_ &&
        lastInterruptTransactionIP_ == cpu.GetIP() &&
        lastInterruptTransactionVector_ == vector &&
        lastInterruptTransactionTPR_ == tpr &&
        lastInterruptTransactionITV_ == itv &&
        lastInterruptTransactionITM_ == itm) {
        ++interruptTelemetry_.transactionRepeats;
    }
    lastInterruptTransactionIP_ = cpu.GetIP();
    lastInterruptTransactionVector_ = vector;
    lastInterruptTransactionTPR_ = tpr;
    lastInterruptTransactionITV_ = itv;
    lastInterruptTransactionITM_ = itm;
    lastInterruptTransactionValid_ = true;
}

bool IA64ISAPlugin::isAtBundleBoundary() const {
    return state_.currentSlot_ == 0 && !state_.bundleValid_;
}

size_t IA64ISAPlugin::getCurrentSlot() const {
    return state_.currentSlot_;
}

bool IA64ISAPlugin::isProfilingEnabled() const {
    return profiler_ != nullptr && profiler_->isEnabled();
}

// ============================================================================
// Internal Helper Methods
// ============================================================================

void IA64ISAPlugin::fetchBundle(IMemory& memory) {
    uint64_t ip = state_.getCPUState().GetIP();
    uint8_t bundleData[16];
    
    try {
        memory.Read(ip, bundleData, 16);

        uint64_t descriptorCode = 0;
        uint64_t descriptorGp = 0;
        // IA-64 function descriptors are resolved by indirect call/branch
        // handling.  The synthetic EFI handoff region also contains real
        // executable bundles, so probing a bundle address as a descriptor
        // would reinterpret its first instruction bits as an IP.  In
        // particular, the PAL stub begins with a zero-immediate instruction
        // whose low word is 0x10; treating that bundle as a descriptor sends
        // the architectural IP to 0x10 before the stub can execute.
        const uint64_t normalizedBundleIP = normalizeBranchEntryIP(ip);
        const bool isSyntheticEfiBundle =
            normalizedBundleIP >= EFI_HANDOFF_REGION_BASE &&
            normalizedBundleIP < EFI_HANDOFF_REGION_END;
        if (!isSyntheticEfiBundle &&
            tryResolveIa64FunctionDescriptor(memory, ip, descriptorCode, descriptorGp) &&
            descriptorCode != ip) {
            const uint64_t oldGp = state_.getCPUState().GetGR(1);
            if (descriptorGp != 0 && descriptorGp != oldGp) {
                state_.getCPUState().SetGR(1, descriptorGp);
            }
            state_.getCPUState().SetIP(descriptorCode);
            ip = descriptorCode;
            memory.Read(ip, bundleData, 16);
            std::cout << "[IA64-DESC] fetch bundle descriptor ip=0x" << std::hex
                      << state_.getCPUState().GetIP()
                      << " resolvedCode=0x" << descriptorCode
                      << " descriptorGp=0x" << descriptorGp
                      << " oldR1=0x" << oldGp
                      << " newR1=0x" << state_.getCPUState().GetGR(1)
                      << std::dec << std::endl;
        }

        state_.currentBundle_ = decoder_.DecodeBundleAt(bundleData, ip);
        state_.bundleValid_ = true;
        capturePredicateGroupSnapshot();
        if (BootStageTrace::StageNeeded(100)) {
            std::ostringstream ctx;
            ctx << "bundleIP=" << BootStageTrace::Hex(ip)
                << " template=" << BootStageTrace::Hex(static_cast<uint64_t>(state_.currentBundle_.templateType))
                << " instructionCount=" << state_.currentBundle_.instructions.size()
                << " bytes=" << readHexBytesPreview(memory, ip, 16)
                << " " << cpuSummary(state_.getCPUState());
            BootStageTrace::Stage(100, "First bundle fetched", ctx.str());
        }
    } catch (const std::exception& e) {
        const auto& cpu = state_.getCPUState();
        BootStageTrace::EventOnce(
            "FIRST_FAULT_TRAP",
            "kind=bundle_fetch ip=" + BootStageTrace::Hex(ip) +
            " reason=\"" + std::string(e.what()) + "\" " + cpuSummary(cpu));
        std::cerr << "[EFI-MILESTONE] Fatal IA-64 bundle fetch outside guest memory"
                  << " ip=0x" << std::hex << ip
                  << " br0=0x" << cpu.GetBR(0)
                  << " gp(r1)=0x" << cpu.GetGR(1)
                  << " r2=0x" << cpu.GetGR(2)
                  << " r8=0x" << cpu.GetGR(8)
                  << " slot=" << std::dec << state_.currentSlot_
                  << " reason=\"" << e.what() << "\". "
                  << "Halting instead of reusing the previous decoded bundle; "
                  << "suspect corrupted IA-64 control-flow data/function descriptor before kernel handoff.\n";
        state_.currentBundle_ = Bundle();
        state_.bundleValid_ = false;
    }
}

void IA64ISAPlugin::capturePredicateGroupSnapshot() {
    for (size_t i = 0; i < NUM_PREDICATE_REGISTERS; ++i) {
        state_.predicateGroupSnapshot_[i] = state_.getCPUState().GetPR(i);
    }
}

void IA64ISAPlugin::rememberBranchTarget(uint64_t target) {
    lastBranchTargets_.push_back(target);
    if (lastBranchTargets_.size() > 5) {
        lastBranchTargets_.erase(lastBranchTargets_.begin());
    }
}

void IA64ISAPlugin::recordRecentInstruction(uint64_t ip, size_t slot, const std::string& disasm) {
    recentInstructions_.push_back(RecentInstructionTrace{ip, slot, disasm});
    if (recentInstructions_.size() > 16) {
        recentInstructions_.pop_front();
    }

    constexpr size_t loopWindow = 6;
    if (recentInstructions_.size() >= loopWindow * 2) {
        const size_t start = recentInstructions_.size() - loopWindow * 2;
        bool repeated = true;
        for (size_t i = 0; i < loopWindow; ++i) {
            const auto& previous = recentInstructions_[start + i];
            const auto& current = recentInstructions_[start + loopWindow + i];
            if (previous.ip != current.ip ||
                previous.slot != current.slot ||
                previous.disasm != current.disasm) {
                repeated = false;
                break;
            }
        }

        if (repeated) {
            ++recentInstructionSequenceRepeatCount_;
            if (recentInstructionSequenceRepeatCount_ == 1 ||
                (recentInstructionSequenceRepeatCount_ % 32) == 0) {
                const auto& first = recentInstructions_[recentInstructions_.size() - loopWindow];
                const auto& last = recentInstructions_.back();
                std::cout << "[IA64-LOOP] repeated instruction window count="
                          << recentInstructionSequenceRepeatCount_
                          << " startIP=0x" << std::hex << first.ip
                          << " endIP=0x" << last.ip
                          << " sequence=";
                for (size_t i = recentInstructions_.size() - loopWindow; i < recentInstructions_.size(); ++i) {
                    const auto& entry = recentInstructions_[i];
                    if (i != recentInstructions_.size() - loopWindow) {
                        std::cout << " | ";
                    }
                    std::cout << "[ip=0x" << std::hex << entry.ip
                              << " slot=" << std::dec << entry.slot
                              << " \"" << entry.disasm << "\"]";
                }
                std::cout << std::dec << std::endl;
            }
        } else {
            recentInstructionSequenceRepeatCount_ = 0;
        }
    }
}

void IA64ISAPlugin::recordTrackedRegisterWrite(size_t reg, uint64_t value, uint64_t ip, size_t slot, const std::string& disasm) {
    if (reg != 1 && reg != 12 && reg != 13 && reg != 16 && reg != 17 && reg != 18 &&
        reg != 19 && reg != 21 && reg != 22 && reg != 28 &&
        reg != 29 && reg != 30 && reg != 31 && reg != 32 && reg != 33 &&
        reg != 34 && reg != 35 && reg != 36 && reg != 37 && reg != 38 &&
        reg != 39) {
        return;
    }

    const bool nat = reg < NUM_GENERAL_REGISTERS &&
                     state_.getCPUState().GetGRNaT(reg);
    const RecentRegisterWriteTrace write{reg, value, nat, ip, slot, disasm};
    recentTrackedRegisterWrites_.push_back(write);
    lastTrackedRegisterWrites_[reg] = write;
    if (recentTrackedRegisterWrites_.size() > 64) {
        recentTrackedRegisterWrites_.pop_front();
    }
}

void IA64ISAPlugin::dumpRecentFaultContext(const CPUState& cpu, uint64_t ip, size_t slot, const InstructionEx& instr, uint64_t baseBefore) const {
    std::cerr << "[IA64-FAULT-HISTORY] ip=0x" << std::hex << ip
              << " slot=" << std::dec << slot
              << " disasm=\"" << instr.GetDisassembly() << "\""
              << " baseBefore=0x" << std::hex << baseBefore
              << " r1=0x" << cpu.GetGR(1)
              << " r12=0x" << cpu.GetGR(12)
              << " r14=0x" << cpu.GetGR(14)
              << " r16=0x" << cpu.GetGR(16)
              << " r17=0x" << cpu.GetGR(17)
              << " r18=0x" << cpu.GetGR(18)
              << " r19=0x" << cpu.GetGR(19)
              << " r21=0x" << cpu.GetGR(21)
              << " r22=0x" << cpu.GetGR(22)
              << " r32=0x" << cpu.GetGR(32)
              << " r33=0x" << cpu.GetGR(33)
              << " r34=0x" << cpu.GetGR(34)
              << " r35=0x" << cpu.GetGR(35)
              << " p6=" << cpu.GetPR(6)
              << " p7=" << cpu.GetPR(7)
              << " ar.k7=0x" << cpu.GetAR(7)
              << " cr.ifa=0x" << cpu.GetCR(20)
              << " cr.itir=0x" << cpu.GetCR(21)
              << " psr=0x" << cpu.GetPSR()
              << std::dec << "\n";

    std::cerr << "[IA64-FAULT-HISTORY] recent-instructions:";
    if (recentInstructions_.empty()) {
        std::cerr << " <empty>";
    } else {
        for (const auto& entry : recentInstructions_) {
            std::cerr << " [ip=0x" << std::hex << entry.ip
                      << " slot=" << std::dec << entry.slot
                      << " \"" << entry.disasm << "\"]";
        }
    }
    std::cerr << std::dec << "\n";

    std::cerr << "[IA64-FAULT-HISTORY] recent-translation-register-writes:";
    if (recentTrackedRegisterWrites_.empty()) {
        std::cerr << " <empty>";
    } else {
        for (const auto& entry : recentTrackedRegisterWrites_) {
            std::cerr << " [r" << std::dec << entry.reg
                      << "=0x" << std::hex << entry.value
                      << " ip=0x" << entry.ip
                      << " slot=" << std::dec << entry.slot
                      << " \"" << entry.disasm << "\"]";
        }
    }
    std::cerr << std::dec << "\n";

    for (size_t i = 0; i < NUM_TRANSLATION_REGISTERS; ++i) {
        const TranslationRegisterState& tr = cpu.GetDTR(i);
        if (!tr.valid) continue;
        std::cerr << "[IA64-FAULT-HISTORY] dtr=" << i
                  << " va=0x" << std::hex << tr.virtualAddress
                  << " tte=0x" << tr.physicalAddress
                  << " itir=0x" << tr.itir
                  << " rr=0x" << tr.regionValue << std::dec << "\n";
    }

    std::ostringstream history;
    history << "ip=" << BootStageTrace::Hex(ip)
            << " slot=" << slot
            << " disasm=\"" << instr.GetDisassembly() << "\""
            << " baseBefore=" << BootStageTrace::Hex(baseBefore)
            << " r1=" << BootStageTrace::Hex(cpu.GetGR(1))
            << " r12=" << BootStageTrace::Hex(cpu.GetGR(12))
            << " recent-translation-register-writes=";
    if (recentTrackedRegisterWrites_.empty()) {
        history << "<empty>";
    } else {
        history << "[";
        for (size_t i = 0; i < recentTrackedRegisterWrites_.size(); ++i) {
            if (i != 0) {
                history << ", ";
            }
            const auto& entry = recentTrackedRegisterWrites_[i];
            history << "r" << entry.reg
                    << "=0x" << std::hex << entry.value
                    << " ip=0x" << entry.ip
                    << " slot=" << std::dec << entry.slot
                    << " \"" << entry.disasm << "\"";
        }
        history << "]";
    }
    BootStageTrace::EventOnce("FIRST_FAULT_REGISTER_HISTORY", history.str());
}

uint64_t IA64ISAPlugin::allocateEfiPool(IMemory& memory,
                                        uint64_t size,
                                        uint32_t memoryType,
                                        uint64_t alignment) {
    if (size == 0 || !isValidEfiPoolType(memoryType)) {
        return 0;
    }
    const uint64_t requestedAlignment = alignment == 0 ? 16 : alignment;
    if ((requestedAlignment & (requestedAlignment - 1ULL)) != 0 ||
        requestedAlignment > EFI_PAGE_SIZE ||
        size > UINT64_MAX - (EFI_PAGE_SIZE - 1ULL)) {
        return 0;
    }
    if (!ensureEfiMemoryMap(memory)) {
        return 0;
    }

    const uint64_t numberOfPages =
        (size + EFI_PAGE_SIZE - 1ULL) / EFI_PAGE_SIZE;
    if (numberOfPages == 0 || numberOfPages > UINT64_MAX / EFI_PAGE_SIZE ||
        numberOfPages > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) /
                            EFI_PAGE_SIZE) {
        return 0;
    }
    const uint64_t allocationBytes = numberOfPages * EFI_PAGE_SIZE;

    size_t selectedDescriptor = efiMemoryMap_.size();
    uint64_t allocation = 0;
    for (size_t reverse = efiMemoryMap_.size(); reverse > 0; --reverse) {
        const size_t index = reverse - 1;
        const EfiMemoryDescriptor& descriptor = efiMemoryMap_[index];
        if (descriptor.type != EFI_MEMORY_CONVENTIONAL ||
            descriptor.numberOfPages < numberOfPages) {
            continue;
        }
        const uint64_t descriptorEnd = descriptor.physicalStart +
                                       descriptor.numberOfPages * EFI_PAGE_SIZE;
        allocation = descriptorEnd - allocationBytes;
        if ((allocation & (requestedAlignment - 1ULL)) != 0) {
            allocation &= ~(requestedAlignment - 1ULL);
            if (allocation < descriptor.physicalStart ||
                allocationBytes > descriptorEnd - allocation) {
                continue;
            }
        }
        selectedDescriptor = index;
        break;
    }
    if (selectedDescriptor == efiMemoryMap_.size()) {
        return 0;
    }

    try {
        efiPoolAllocations_.reserve(efiPoolAllocations_.size() + 1);
        std::vector<uint8_t> zero(static_cast<size_t>(allocationBytes), 0);
        memory.Write(allocation, zero.data(), zero.size());
    } catch (const std::bad_alloc&) {
        return 0;
    } catch (const std::exception&) {
        return 0;
    }

    if (!replaceEfiMemoryMapRange(allocation, numberOfPages, memoryType)) {
        return 0;
    }
    efiPoolAllocations_.push_back({allocation, numberOfPages, memoryType});
    ++efiMemoryMapKey_;
    std::cout << "[EFI-POOL] AllocatePool type=" << memoryType
              << " size=0x" << std::hex << size
              << " pages=0x" << numberOfPages
              << " base=0x" << allocation
              << " end=0x" << (allocation + allocationBytes)
              << " mapKey=" << std::dec << efiMemoryMapKey_ << std::endl;
    return allocation;
}

uint64_t IA64ISAPlugin::allocateEfiImagePages(IMemory& memory,
                                              uint64_t numberOfPages,
                                              uint32_t memoryType) {
    if (numberOfPages == 0 || numberOfPages > UINT64_MAX / EFI_PAGE_SIZE ||
        memoryType >= EFI_MAX_MEMORY_TYPE ||
        memoryType == EFI_MEMORY_CONVENTIONAL ||
        memoryType == EFI_MEMORY_PERSISTENT ||
        memoryType == EFI_MEMORY_UNACCEPTED ||
        !ensureEfiMemoryMap(memory)) {
        return 0;
    }

    const uint64_t allocationBytes = numberOfPages * EFI_PAGE_SIZE;
    for (size_t reverse = efiMemoryMap_.size(); reverse > 0; --reverse) {
        const size_t index = reverse - 1;
        const EfiMemoryDescriptor& descriptor = efiMemoryMap_[index];
        if (descriptor.type != EFI_MEMORY_CONVENTIONAL ||
            descriptor.numberOfPages < numberOfPages) {
            continue;
        }

        const uint64_t descriptorEnd = descriptor.physicalStart +
            descriptor.numberOfPages * EFI_PAGE_SIZE;
        const uint64_t allocation = descriptorEnd - allocationBytes;
        if (!replaceEfiMemoryMapRange(allocation, numberOfPages, memoryType)) {
            return 0;
        }
        try {
            efiPageAllocations_.reserve(efiPageAllocations_.size() + 1);
            efiPageAllocations_.push_back({allocation, numberOfPages, memoryType});
        } catch (const std::bad_alloc&) {
            // Restore the map if bookkeeping could not be published.
            replaceEfiMemoryMapRange(allocation, numberOfPages,
                                     EFI_MEMORY_CONVENTIONAL);
            return 0;
        }
        ++efiMemoryMapKey_;
        return allocation;
    }
    return 0;
}

bool IA64ISAPlugin::releaseEfiImagePages(uint64_t physicalStart,
                                         uint64_t numberOfPages) {
    const auto allocation = std::find_if(
        efiPageAllocations_.begin(), efiPageAllocations_.end(),
        [physicalStart, numberOfPages](const EfiPageAllocation& entry) {
            return entry.physicalStart == physicalStart &&
                   entry.numberOfPages == numberOfPages;
        });
    if (allocation == efiPageAllocations_.end() ||
        !replaceEfiMemoryMapRange(physicalStart, numberOfPages,
                                  EFI_MEMORY_CONVENTIONAL)) {
        return false;
    }
    efiPageAllocations_.erase(allocation);
    ++efiMemoryMapKey_;
    return true;
}

uint64_t IA64ISAPlugin::handleEfiLoadImage(IMemory& memory) {
    const CPUState& cpu = state_.getCPUState();
    const uint64_t bootPolicy = readCallerOutputRegister(cpu, 0);
    const uint64_t parentHandle = readCallerOutputRegister(cpu, 1);
    const uint64_t devicePath = readCallerOutputRegister(cpu, 2);
    const uint64_t sourceBuffer = readCallerOutputRegister(cpu, 3);
    const uint64_t sourceSize = readCallerOutputRegister(cpu, 4);
    const uint64_t imageHandleOut = readCallerOutputRegister(cpu, 5);

    (void)bootPolicy; // EFI_BOOLEAN is accepted as any nonzero value.

    const bool parentKnown = parentHandle == EFI_IMAGE_HANDLE ||
        efiLoadedImages_.find(parentHandle) != efiLoadedImages_.end();
    bool outputBoundsKnown = false;
    if (!parentKnown || imageHandleOut == 0 ||
        !guestRangeWithinReportedMemory(memory, imageHandleOut,
                                        sizeof(uint64_t), outputBoundsKnown) ||
        (outputBoundsKnown && imageHandleOut + sizeof(uint64_t) >
                              static_cast<uint64_t>(memory.GetTotalSize()))) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    if (sourceBuffer == 0 && sourceSize != 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (sourceBuffer != 0 && sourceSize == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (devicePath == 0 && sourceBuffer == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    std::vector<uint8_t> devicePathBytes;
    std::string devicePathText;
    if (devicePath != 0) {
        uint64_t nodeAddress = devicePath;
        bool foundEnd = false;
        bool foundFilePath = false;
        for (size_t nodeIndex = 0; nodeIndex < 256; ++nodeIndex) {
            uint8_t header[4] = {};
            if (!guestRangeWithinReportedMemory(memory, nodeAddress, sizeof(header),
                                                outputBoundsKnown) ||
                !readGuestU8(memory, nodeAddress, header[0]) ||
                !readGuestU8(memory, nodeAddress + 1, header[1]) ||
                !readGuestU8(memory, nodeAddress + 2, header[2]) ||
                !readGuestU8(memory, nodeAddress + 3, header[3])) {
                return EFI_STATUS_INVALID_PARAMETER;
            }
            const uint16_t nodeLength = static_cast<uint16_t>(header[2]) |
                                         (static_cast<uint16_t>(header[3]) << 8);
            if (nodeLength < 4 || nodeLength > 0x1000) {
                return EFI_STATUS_INVALID_PARAMETER;
            }
            if (!guestRangeWithinReportedMemory(memory, nodeAddress, nodeLength,
                                                outputBoundsKnown) ||
                (nodeAddress > UINT64_MAX - nodeLength)) {
                return EFI_STATUS_INVALID_PARAMETER;
            }

            std::vector<uint8_t> node(nodeLength, 0);
            try {
                memory.Read(nodeAddress, node.data(), node.size());
                devicePathBytes.insert(devicePathBytes.end(), node.begin(), node.end());
            } catch (const std::exception&) {
                return EFI_STATUS_INVALID_PARAMETER;
            }

            if (header[0] == 0x7F && header[1] == 0xFF) {
                if (nodeLength != 4) {
                    return EFI_STATUS_INVALID_PARAMETER;
                }
                foundEnd = true;
                break;
            }
            if (header[0] == 0x04 && header[1] == 0x04) {
                if (((nodeLength - 4) & 1U) != 0) {
                    return EFI_STATUS_INVALID_PARAMETER;
                }
                std::string path;
                for (size_t offset = 4; offset + 1 < node.size(); offset += 2) {
                    const uint16_t codeUnit = static_cast<uint16_t>(node[offset]) |
                                              (static_cast<uint16_t>(node[offset + 1]) << 8);
                    if (codeUnit == 0) {
                        break;
                    }
                    path.push_back(codeUnit <= 0x7F ? static_cast<char>(codeUnit) : '?');
                }
                devicePathText = std::move(path);
                foundFilePath = true;
            }
            nodeAddress += nodeLength;
        }
        if (!foundEnd || !foundFilePath || devicePathBytes.empty()) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
    }

    std::vector<uint8_t> sourceBytes;
    std::string resolvedPath;
    if (sourceBuffer != 0) {
        if (sourceSize > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        bool sourceBoundsKnown = false;
        if (!guestRangeWithinReportedMemory(memory, sourceBuffer, sourceSize,
                                            sourceBoundsKnown) ||
            (sourceBoundsKnown && sourceBuffer + sourceSize >
                                  static_cast<uint64_t>(memory.GetTotalSize()))) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        sourceBytes.resize(static_cast<size_t>(sourceSize));
        try {
            memory.Read(sourceBuffer, sourceBytes.data(), sourceBytes.size());
        } catch (const std::exception&) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
    } else {
        resolvedPath = normalizeEfiPath(devicePathText);
        if (!ensureEfiBootFat(memory)) {
            return EFI_STATUS_NO_MEDIA;
        }
        guideXOS::FATFileInfo fileInfo{};
        if (!efiBootFat_->findFile(resolvedPath, fileInfo) || fileInfo.isDirectory ||
            !efiBootFat_->readFile(fileInfo, sourceBytes)) {
            std::cout << "[EFI-LOADIMAGE] path=\\" << devicePathText
                      << " normalized=\\" << resolvedPath
                      << " -> EFI_NOT_FOUND" << std::endl;
            return EFI_STATUS_NOT_FOUND;
        }
    }

    guideXOS::PEParser parser;
    try {
        if (sourceBytes.empty() || !parser.parse(sourceBytes.data(), sourceBytes.size())) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
    } catch (const std::bad_alloc&) {
        return EFI_STATUS_OUT_OF_RESOURCES;
    } catch (const std::exception&) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (!parser.isIA64() || !parser.isEFI()) {
        return EFI_STATUS_UNSUPPORTED;
    }

    const guideXOS::PEImageInfo parsedInfo = parser.getImageInfo();
    if (parsedInfo.sizeOfImage == 0 ||
        parsedInfo.sizeOfImage > UINT64_MAX - (EFI_PAGE_SIZE - 1ULL)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    const uint64_t numberOfPages =
        (static_cast<uint64_t>(parsedInfo.sizeOfImage) + EFI_PAGE_SIZE - 1ULL) /
        EFI_PAGE_SIZE;
    const uint64_t imageBase = allocateEfiImagePages(
        memory, numberOfPages, EFI_MEMORY_LOADER_CODE);
    if (imageBase == 0) {
        return EFI_STATUS_OUT_OF_RESOURCES;
    }

    auto releasePool = [&](uint64_t address) {
        const auto allocation = std::find_if(
            efiPoolAllocations_.begin(), efiPoolAllocations_.end(),
            [address](const EfiPoolAllocation& entry) {
                return entry.physicalStart == address;
            });
        if (allocation != efiPoolAllocations_.end() &&
            replaceEfiMemoryMapRange(allocation->physicalStart,
                                     allocation->numberOfPages,
                                     EFI_MEMORY_CONVENTIONAL)) {
            efiPoolAllocations_.erase(allocation);
            ++efiMemoryMapKey_;
        }
    };

    std::vector<uint8_t> imageBytes;
    uint64_t loadAddress = imageBase;
    uint64_t entryPoint = 0;
    try {
        if (!parser.loadImage(imageBytes, loadAddress, entryPoint) ||
            imageBytes.empty() || imageBytes.size() > numberOfPages * EFI_PAGE_SIZE ||
            entryPoint < imageBase ||
            entryPoint >= imageBase + imageBytes.size()) {
            releaseEfiImagePages(imageBase, numberOfPages);
            return imageBytes.size() > numberOfPages * EFI_PAGE_SIZE
                ? EFI_STATUS_OUT_OF_RESOURCES
                : EFI_STATUS_INVALID_PARAMETER;
        }
        std::vector<uint8_t> zero(static_cast<size_t>(numberOfPages * EFI_PAGE_SIZE), 0);
        memory.Write(imageBase, zero.data(), zero.size());
        memory.Write(imageBase, imageBytes.data(), imageBytes.size());
    } catch (const std::bad_alloc&) {
        releaseEfiImagePages(imageBase, numberOfPages);
        return EFI_STATUS_OUT_OF_RESOURCES;
    } catch (const std::exception&) {
        releaseEfiImagePages(imageBase, numberOfPages);
        return EFI_STATUS_INVALID_PARAMETER;
    }

    const uint64_t protocolAddress = allocateEfiPool(
        memory, 0x60, EFI_MEMORY_BOOT_SERVICES_DATA);
    if (protocolAddress == 0) {
        releaseEfiImagePages(imageBase, numberOfPages);
        return EFI_STATUS_OUT_OF_RESOURCES;
    }

    uint64_t childHandle = efiNextSyntheticHandle_;
    while (childHandle == 0 || childHandle == EFI_IMAGE_HANDLE ||
           std::any_of(efiProtocolAttachments_.begin(), efiProtocolAttachments_.end(),
                       [childHandle](const EfiProtocolAttachment& attachment) {
                           return attachment.handle == childHandle;
                       })) {
        ++childHandle;
    }
    efiNextSyntheticHandle_ = childHandle + 1;

    auto rollback = [&]() {
        efiLoadedImages_.erase(childHandle);
        efiProtocolAttachments_.erase(
            std::remove_if(efiProtocolAttachments_.begin(), efiProtocolAttachments_.end(),
                           [childHandle](const EfiProtocolAttachment& attachment) {
                               return attachment.handle == childHandle;
                           }),
            efiProtocolAttachments_.end());
        releasePool(protocolAddress);
        releaseEfiImagePages(imageBase, numberOfPages);
    };

    try {
        auto write64 = [&](uint64_t offset, uint64_t value) {
            return writeGuestU64(memory, protocolAddress + offset, value);
        };
        auto write32 = [&](uint64_t offset, uint32_t value) {
            return writeGuestU32(memory, protocolAddress + offset, value);
        };
        if (!write32(0x00, 0x1000U) ||
            !write64(0x08, parentHandle) ||
            !write64(0x10, EFI_HANDOFF_REGION_BASE) ||
            !write64(0x18, EFI_IMAGE_DEVICE_HANDLE) ||
            !write64(0x20, devicePath != 0 ? devicePath : 0) ||
            !write32(0x30, 0U) ||
            !write64(0x38, 0) ||
            !write64(0x40, imageBase) ||
            !write64(0x48, static_cast<uint64_t>(imageBytes.size())) ||
            !write32(0x50, EFI_MEMORY_LOADER_CODE) ||
            !write32(0x54, EFI_MEMORY_LOADER_DATA) ||
            !write64(0x58, 0)) {
            rollback();
            return EFI_STATUS_INVALID_PARAMETER;
        }

        efiProtocolAttachments_.reserve(efiProtocolAttachments_.size() + 1);
        efiLoadedImages_.emplace(childHandle, EfiLoadedImage{
            childHandle, protocolAddress, parentHandle, EFI_IMAGE_DEVICE_HANDLE,
            imageBase, static_cast<uint64_t>(imageBytes.size()), entryPoint,
            parser.getImageInfo().hasGlobalPointer
                ? parser.getImageInfo().globalPointer : 0,
            devicePath});
        efiProtocolAttachments_.push_back({
            childHandle, EFI_LOADED_IMAGE_PROTOCOL_GUID, protocolAddress});
        if (!writeGuestU64(memory, imageHandleOut, childHandle)) {
            rollback();
            return EFI_STATUS_INVALID_PARAMETER;
        }
    } catch (const std::bad_alloc&) {
        rollback();
        return EFI_STATUS_OUT_OF_RESOURCES;
    } catch (const std::exception&) {
        rollback();
        return EFI_STATUS_INVALID_PARAMETER;
    }

    std::cout << "[EFI-LOADIMAGE] path="
              << (resolvedPath.empty() ? "<source-buffer>" : resolvedPath)
              << " handle=0x" << std::hex << childHandle
              << " image=0x" << imageBase
              << "-0x" << (imageBase + imageBytes.size())
              << " entry=0x" << entryPoint
              << " status=EFI_SUCCESS" << std::dec << std::endl;
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiFreePool(IMemory& memory) {
    ++efiFreePoolCalls_;
    const uint64_t buffer = readCallerOutputRegister(state_.getCPUState(), 0);
    if (buffer == 0 || !ensureEfiMemoryMap(memory)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    const auto allocation = std::find_if(
        efiPoolAllocations_.begin(), efiPoolAllocations_.end(),
        [buffer](const EfiPoolAllocation& entry) {
            return entry.physicalStart == buffer;
        });
    if (allocation == efiPoolAllocations_.end()) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (!replaceEfiMemoryMapRange(allocation->physicalStart,
                                  allocation->numberOfPages,
                                  EFI_MEMORY_CONVENTIONAL)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    const uint64_t freedBytes = allocation->numberOfPages * EFI_PAGE_SIZE;
    std::cout << "[EFI-POOL] FreePool base=0x" << std::hex
              << allocation->physicalStart << " end=0x"
              << (allocation->physicalStart + freedBytes)
              << " mapKey=" << std::dec << (efiMemoryMapKey_ + 1ULL)
              << std::endl;
    efiPoolAllocations_.erase(allocation);
    ++efiMemoryMapKey_;
    return EFI_STATUS_SUCCESS;
}

void IA64ISAPlugin::logEfiServiceCall(IMemory& memory,
                                      const char* serviceName,
                                      uint64_t callerIP,
                                      uint64_t descriptorAddress,
                                      uint64_t codePointer,
                                      uint64_t status) {
    CPUState& cpu = state_.getCPUState();
    lastEfiCallName_ = serviceName ? serviceName : "unknown";
    lastEfiCallIP_ = callerIP;
    lastDescriptorAddress_ = descriptorAddress;
    lastDescriptorCode_ = codePointer;
    lastDescriptorGp_ = cpu.GetGR(1);
    std::string descriptor = describeEfiDescriptor(descriptorAddress);
    if (descriptor.empty()) {
        descriptor = describeEfiTableSlot(descriptorAddress);
    }
    const bool quietConsoleInputCall =
        lastEfiCallName_.find("SimpleTextInput") == 0 ||
        lastEfiCallName_ == "BootServices.WaitForEvent" ||
        lastEfiCallName_ == "BootServices.CheckEvent";
    if (!quietConsoleInputCall) {
        std::ostringstream ctx;
        ctx << "service=\"" << lastEfiCallName_ << "\""
            << " cycle=" << BootStageTrace::Hex(cpu.GetAR(44))
            << " callerIP=" << BootStageTrace::Hex(callerIP)
            << " descriptor=" << BootStageTrace::Hex(descriptorAddress)
            << " code=" << BootStageTrace::Hex(codePointer)
            << " gp=" << BootStageTrace::Hex(cpu.GetGR(1))
            << " args=[" << BootStageTrace::Hex(readCallerOutputRegister(cpu, 0))
            << "," << BootStageTrace::Hex(readCallerOutputRegister(cpu, 1))
            << "," << BootStageTrace::Hex(readCallerOutputRegister(cpu, 2))
            << "," << BootStageTrace::Hex(readCallerOutputRegister(cpu, 3))
            << "," << BootStageTrace::Hex(readCallerOutputRegister(cpu, 4))
            << "," << BootStageTrace::Hex(readCallerOutputRegister(cpu, 5))
            << "] status=" << BootStageTrace::Hex(status)
            << " statusName=\"" << efiStatusName(status) << "\"";
        if (!descriptor.empty()) {
            ctx << " descriptorName=\"" << descriptor << "\"";
        }
        BootStageTrace::Stage(130, "First EFI service call observed", ctx.str());
        BootStageTrace::Event("EFI_CALL", ctx.str());
        if (lastEfiCallName_ == "BootServices.GetMemoryMap") {
            BootStageTrace::Stage(160, "GetMemoryMap observed", ctx.str());
        } else if (lastEfiCallName_ == "BootServices.ExitBootServices") {
            BootStageTrace::Stage(170, "ExitBootServices attempted", ctx.str());
        }
    }
    if (quietConsoleInputCall || shouldSuppressVerboseTrace()) {
        return;
    }
    std::cout << "[EFI-CALL] service=" << lastEfiCallName_
              << " cycle=0x" << std::hex << cpu.GetAR(44)
              << " callerIP=0x" << std::hex << callerIP
              << " descriptor=0x" << descriptorAddress
              << " code=0x" << codePointer
              << " gp(r1)=0x" << cpu.GetGR(1)
              << " args=[0x" << readCallerOutputRegister(cpu, 0)
              << ",0x" << readCallerOutputRegister(cpu, 1)
              << ",0x" << readCallerOutputRegister(cpu, 2)
              << ",0x" << readCallerOutputRegister(cpu, 3)
              << ",0x" << readCallerOutputRegister(cpu, 4)
              << ",0x" << readCallerOutputRegister(cpu, 5)
              << "] status=0x" << status << " (" << efiStatusName(status) << ")";
    if (!descriptor.empty()) {
        std::cout << " descriptorName=\"" << descriptor << "\"";
    }
    std::cout << " descriptorBytes=" << readHexBytesPreview(memory, descriptorAddress, 16)
              << std::dec << std::endl;
}

void IA64ISAPlugin::logEfiVoidServiceCall(IMemory& memory,
                                          const char* serviceName,
                                          uint64_t callerIP,
                                          uint64_t descriptorAddress,
                                          uint64_t codePointer) {
    CPUState& cpu = state_.getCPUState();
    lastEfiCallName_ = serviceName ? serviceName : "unknown";
    lastEfiCallIP_ = callerIP;
    lastDescriptorAddress_ = descriptorAddress;
    lastDescriptorCode_ = codePointer;
    lastDescriptorGp_ = cpu.GetGR(1);
    std::string descriptor = describeEfiDescriptor(descriptorAddress);
    if (descriptor.empty()) {
        descriptor = describeEfiTableSlot(descriptorAddress);
    }
    if (shouldSuppressVerboseTrace()) {
        return;
    }
    std::cout << "[EFI-CALL] service=" << lastEfiCallName_
              << " callerIP=0x" << std::hex << callerIP
              << " descriptor=0x" << descriptorAddress
              << " code=0x" << codePointer
              << " gp(r1)=0x" << cpu.GetGR(1)
              << " args=[0x" << readCallerOutputRegister(cpu, 0)
              << ",0x" << readCallerOutputRegister(cpu, 1)
              << ",0x" << readCallerOutputRegister(cpu, 2)
              << ",0x" << readCallerOutputRegister(cpu, 3)
              << ",0x" << readCallerOutputRegister(cpu, 4)
              << ",0x" << readCallerOutputRegister(cpu, 5)
              << "] return=void";
    if (!descriptor.empty()) {
        std::cout << " descriptorName=\"" << descriptor << "\"";
    }
    std::cout << " descriptorBytes=" << readHexBytesPreview(memory, descriptorAddress, 16)
              << std::dec << std::endl;
}

bool IA64ISAPlugin::ensureEfiBootFat(IMemory& memory) {
    if (efiBootFat_ && efiBootFat_->isValid()) {
        return true;
    }

    auto* memoryObject = dynamic_cast<Memory*>(&memory);
    const bool hasExplicitHandoff = efiBootImageFromVmManager_ && !efiBootImage_.empty();
    std::cout << "[EFI-FILE] boot image handoff probe"
              << " this=0x" << std::hex << reinterpret_cast<uintptr_t>(this)
              << " memoryRef=0x" << reinterpret_cast<uintptr_t>(&memory)
              << " memoryObj=0x" << reinterpret_cast<uintptr_t>(memoryObject)
              << " totalSize=0x" << memory.GetTotalSize()
              << " explicitHandoff=" << (hasExplicitHandoff ? "yes" : "no")
              << " cachedBytes=0x" << efiBootImage_.size()
              << " metadata=0x" << EFI_BOOT_IMAGE_METADATA_ADDR
              << std::dec << std::endl;

    if (hasExplicitHandoff) {
        efiBootFat_ = std::make_unique<guideXOS::FATParser>();
        if (!efiBootFat_->parse(efiBootImage_.data(), efiBootImage_.size())) {
            std::cout << "[EFI-FILE] explicit boot image handoff FAT parse failed"
                      << " this=0x" << std::hex << reinterpret_cast<uintptr_t>(this)
                      << " bytes=0x" << efiBootImage_.size()
                      << " metadata=0x" << EFI_BOOT_IMAGE_METADATA_ADDR
                      << std::dec << std::endl;
            efiBootFat_.reset();
            return false;
        }

        std::cout << "[EFI-MILESTONE] EFI FileProtocol backing FAT boot image is available"
                  << " source=vmmanager-handoff"
                  << " this=0x" << std::hex << reinterpret_cast<uintptr_t>(this)
                  << " bytes=0x" << efiBootImage_.size()
                  << std::dec << std::endl;
        return true;
    }

    uint64_t signature = 0;
    uint64_t base = 0;
    uint64_t size = 0;
    bool metadataReadable = true;
    try {
        memory.Read(EFI_BOOT_IMAGE_METADATA_ADDR, reinterpret_cast<uint8_t*>(&signature), sizeof(signature));
        memory.Read(EFI_BOOT_IMAGE_METADATA_ADDR + 8, reinterpret_cast<uint8_t*>(&base), sizeof(base));
        memory.Read(EFI_BOOT_IMAGE_METADATA_ADDR + 16, reinterpret_cast<uint8_t*>(&size), sizeof(size));
    } catch (const std::exception&) {
        metadataReadable = false;
        std::cout << "[EFI-FILE] boot image metadata unreadable metadata=0x"
                  << std::hex << EFI_BOOT_IMAGE_METADATA_ADDR << std::dec << std::endl;
        return false;
    }
    if (signature != EFI_BOOT_IMAGE_METADATA_SIGNATURE || base == 0 || size == 0 || size > 64ULL * 1024ULL * 1024ULL) {
        std::cout << "[EFI-FILE] boot image metadata invalid metadata=0x"
                  << std::hex << EFI_BOOT_IMAGE_METADATA_ADDR
                  << " signature=0x" << signature
                  << " base=0x" << base
                  << " size=0x" << size
                  << " readable=" << (metadataReadable ? "yes" : "no")
                  << std::dec << std::endl;
        return false;
    }

    efiBootImage_.assign(static_cast<size_t>(size), 0);
    try {
        memory.Read(base, efiBootImage_.data(), efiBootImage_.size());
    } catch (const std::exception&) {
        std::cout << "[EFI-FILE] boot image backing store unreadable base=0x"
                  << std::hex << base
                  << " size=0x" << size
                  << " metadata=0x" << EFI_BOOT_IMAGE_METADATA_ADDR
                  << std::dec << std::endl;
        efiBootImage_.clear();
        return false;
    }
    efiBootImageFromVmManager_ = false;

    efiBootFat_ = std::make_unique<guideXOS::FATParser>();
    if (!efiBootFat_->parse(efiBootImage_.data(), efiBootImage_.size())) {
        std::cout << "[EFI-FILE] boot image metadata present but FAT parse failed base=0x"
                  << std::hex << base << " size=0x" << size << std::dec << std::endl;
        efiBootFat_.reset();
        return false;
    }

    std::cout << "[EFI-MILESTONE] EFI FileProtocol backing FAT boot image is available"
              << " source=guest-memory"
              << " this=0x" << std::hex << reinterpret_cast<uintptr_t>(this)
              << " base=0x" << std::hex << base
              << " size=0x" << size << std::dec << std::endl;
    return true;
}

void IA64ISAPlugin::installFileProtocolTable(IMemory& memory, uint64_t protocolAddress) {
    auto write64 = [&](uint64_t offset, uint64_t value) {
        memory.Write(protocolAddress + offset, reinterpret_cast<const uint8_t*>(&value), sizeof(value));
    };
    write64(0x00, 0x00010000ULL);
    write64(0x08, EFI_FILE_OPEN_STUB_DESC_ADDR);
    write64(0x10, EFI_FILE_CLOSE_STUB_DESC_ADDR);
    write64(0x18, EFI_UNSUPPORTED_STUB_DESC_ADDR);
    write64(0x20, EFI_FILE_READ_STUB_DESC_ADDR);
    write64(0x28, EFI_UNSUPPORTED_STUB_DESC_ADDR);
    write64(0x30, EFI_FILE_GET_POSITION_STUB_DESC_ADDR);
    write64(0x38, EFI_FILE_SET_POSITION_STUB_DESC_ADDR);
    write64(0x40, EFI_FILE_GET_INFO_STUB_DESC_ADDR);
    write64(0x48, EFI_UNSUPPORTED_STUB_DESC_ADDR);
    write64(0x50, EFI_SUCCESS_STUB_DESC_ADDR);
}

uint64_t IA64ISAPlugin::handleEfiFileOpen(IMemory& memory) {
    ++efiFileOpenCalls_;
    const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t newHandleOut = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t fileNameAddress = readCallerOutputRegister(state_.getCPUState(), 2);
    const uint64_t openMode = readCallerOutputRegister(state_.getCPUState(), 3);
    const uint64_t attributes = readCallerOutputRegister(state_.getCPUState(), 4);
    const std::string fileName = readUtf16AsciiString(memory, fileNameAddress);
    std::cout << "[EFI-MILESTONE] possible kernel/config filename requested path=\""
              << fileName << "\" parent=0x" << std::hex << thisProtocol
              << " mode=0x" << openMode << " attrs=0x" << attributes << std::dec << std::endl;

    if (newHandleOut == 0 || (openMode & ~1ULL) != 0) {
        return (openMode & ~1ULL) != 0 ? EFI_STATUS_WRITE_PROTECTED : EFI_STATUS_INVALID_PARAMETER;
    }
    if (!ensureEfiBootFat(memory)) {
        const uint64_t nullHandle = 0;
        memory.Write(newHandleOut, reinterpret_cast<const uint8_t*>(&nullHandle), sizeof(nullHandle));
        std::cout << "[EFI-FILE] FileProtocol.Open returning EFI_NO_MEDIA"
                  << " path=\"" << fileName << "\""
                  << " parent=0x" << std::hex << thisProtocol
                  << " newHandleOut=0x" << newHandleOut
                  << " metadata=0x" << EFI_BOOT_IMAGE_METADATA_ADDR
                  << std::dec << std::endl;
        return EFI_STATUS_NO_MEDIA;
    }

    auto parentIt = efiFileHandles_.find(thisProtocol);
    const std::string parentPath = parentIt != efiFileHandles_.end() ? parentIt->second.path : std::string();
    const std::string path = joinEfiPath(parentPath, fileName);

    guideXOS::FATFileInfo info{};
    std::vector<uint8_t> data;
    std::vector<guideXOS::FATFileInfo> entries;
    bool isDirectory = false;
    bool found = false;
    if (path.empty()) {
        found = efiBootFat_->listDirectory("/", entries);
        isDirectory = true;
    } else if (efiBootFat_->findFile(path, info)) {
        isDirectory = info.isDirectory;
        found = isDirectory
            ? efiBootFat_->listDirectory(path, entries)
            : efiBootFat_->readFile(info, data);
    }
    if (!found) {
        const uint64_t nullHandle = 0;
        memory.Write(newHandleOut, reinterpret_cast<const uint8_t*>(&nullHandle), sizeof(nullHandle));
        std::cout << "[EFI-FILE] Open path=\"" << path << "\" -> EFI_NOT_FOUND" << std::endl;
        return EFI_STATUS_NOT_FOUND;
    }

    const uint64_t handleAddress = allocateEfiPool(
        memory, 0x60, EFI_MEMORY_BOOT_SERVICES_DATA);
    if (handleAddress == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    installFileProtocolTable(memory, handleAddress);
    memory.Write(newHandleOut, reinterpret_cast<const uint8_t*>(&handleAddress), sizeof(handleAddress));

    EfiFileHandle handle;
    handle.protocolAddress = handleAddress;
    handle.path = path;
    handle.isDirectory = isDirectory;
    handle.data = std::move(data);
    handle.directoryEntries = std::move(entries);
    efiFileHandles_[handleAddress] = std::move(handle);

    if (efiFirstSuccessfulFileOpen_ == 0) {
        efiFirstSuccessfulFileOpen_ = efiFileOpenCalls_;
        std::cout << "[EFI-MILESTONE] first successful file Open path=\"" << path
                  << "\" handle=0x" << std::hex << handleAddress << std::dec << std::endl;
    }
    std::cout << "[EFI-FILE] Open path=\"" << path << "\" -> handle=0x"
              << std::hex << handleAddress << std::dec
              << (isDirectory ? " [DIR]" : " [FILE]")
              << " size=" << efiFileHandles_[handleAddress].data.size()
              << " -> EFI_SUCCESS" << std::endl;
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiFileRead(IMemory& memory) {
    ++efiFileReadCalls_;
    const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t bufferSizeAddress = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t bufferAddress = readCallerOutputRegister(state_.getCPUState(), 2);
    EfiFileReadTraceRecord record;
    record.cycle = state_.getCPUState().GetAR(44);
    record.callerIP = state_.getCPUState().GetIP();
    record.handle = thisProtocol;
    record.bufferAddress = bufferAddress;
    auto handleIt = efiFileHandles_.find(thisProtocol);
    EfiFileHandle* handle = handleIt == efiFileHandles_.end() ? nullptr : &handleIt->second;

    const auto guestRangeValid = [&memory](uint64_t address, uint64_t size) {
        if (address > std::numeric_limits<uint64_t>::max() - size) {
            return false;
        }
        const uint64_t guestSize = static_cast<uint64_t>(memory.GetTotalSize());
        return guestSize == 0 || (address <= guestSize && size <= guestSize - address);
    };
    const auto finish = [this, &record, handle](uint64_t status) {
        record.filePositionAfter = handle == nullptr
            ? record.filePositionBefore
            : (handle->isDirectory
                   ? static_cast<uint64_t>(handle->directoryIndex)
                   : handle->position);
        record.status = status;
        if (record.actualBytes == 0 && status == EFI_STATUS_SUCCESS) {
            record.guestBufferVerified = true;
        }
        std::cout << "[EFI-FILE] Read cycle=0x" << std::hex << record.cycle
                  << " callerIP=0x" << record.callerIP
                  << " handle=0x" << record.handle
                  << " path=\"" << record.path << "\""
                  << " sourceOffset=0x" << record.filePositionBefore
                  << " requested=0x" << record.requestedBytes
                  << " buffer=0x" << record.bufferAddress
                  << " actual=0x" << record.actualBytes
                  << " positionAfter=0x" << record.filePositionAfter
                  << std::dec << " status=0x" << std::hex << status
                  << " (" << efiStatusName(status) << ")"
                  << " guestBufferVerified=" << std::boolalpha << record.guestBufferVerified
                  << std::noboolalpha << std::endl;
        efiFileReadTrace_.push_back(std::move(record));
        return status;
    };

    if (handle == nullptr) {
        return finish(EFI_STATUS_INVALID_PARAMETER);
    }
    if (handle->isDirectory) {
        record.isDirectory = true;
        record.path = handle->path;
        record.filePositionBefore = static_cast<uint64_t>(handle->directoryIndex);
    } else {
        record.path = handle->path;
        record.filePositionBefore = handle->position;
    }
    if (bufferSizeAddress == 0 ||
        !guestRangeValid(bufferSizeAddress, sizeof(uint64_t))) {
        return finish(EFI_STATUS_INVALID_PARAMETER);
    }

    uint64_t requested = 0;
    try {
        memory.Read(bufferSizeAddress, reinterpret_cast<uint8_t*>(&requested), sizeof(requested));
    } catch (const std::exception&) {
        return finish(EFI_STATUS_INVALID_PARAMETER);
    }
    record.requestedBytes = requested;

    const auto writeBufferSize = [&](uint64_t value) {
        try {
            memory.Write(bufferSizeAddress, reinterpret_cast<const uint8_t*>(&value), sizeof(value));
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };

    if (handle->isDirectory) {
        if (handle->directoryIndex >= handle->directoryEntries.size()) {
            return finish(writeBufferSize(0)
                              ? EFI_STATUS_SUCCESS
                              : EFI_STATUS_INVALID_PARAMETER);
        }
        const auto& entry = handle->directoryEntries[handle->directoryIndex];
        const std::vector<uint8_t> info =
            makeEfiFileInfoBuffer(entry.name, entry.size, entry.isDirectory);
        const uint64_t required = static_cast<uint64_t>(info.size());
        if (requested < required) {
            return finish(writeBufferSize(required)
                              ? EFI_STATUS_BUFFER_TOO_SMALL
                              : EFI_STATUS_INVALID_PARAMETER);
        }
        if (bufferAddress == 0) {
            return finish(EFI_STATUS_INVALID_PARAMETER);
        }
        if (!guestRangeValid(bufferAddress, required)) {
            return finish(EFI_STATUS_INVALID_PARAMETER);
        }
        try {
            memory.Write(bufferAddress, info.data(), info.size());
            record.guestBytes.resize(info.size());
            memory.Read(bufferAddress, record.guestBytes.data(), record.guestBytes.size());
        } catch (const std::exception&) {
            record.guestBytes.clear();
            return finish(EFI_STATUS_DEVICE_ERROR);
        }
        if (record.guestBytes != info) {
            return finish(EFI_STATUS_DEVICE_ERROR);
        }
        if (!writeBufferSize(required)) {
            return finish(EFI_STATUS_INVALID_PARAMETER);
        }
        record.actualBytes = required;
        record.guestBufferVerified = true;
        ++handle->directoryIndex;
        return finish(EFI_STATUS_SUCCESS);
    }

    if (requested != 0 && bufferAddress == 0) {
        return finish(EFI_STATUS_INVALID_PARAMETER);
    }
    if (handle->position > handle->data.size()) {
        return finish(EFI_STATUS_DEVICE_ERROR);
    }

    const uint64_t remaining = static_cast<uint64_t>(handle->data.size()) - handle->position;
    const uint64_t actual = std::min(requested, remaining);
    if (actual > 0) {
        if (!guestRangeValid(bufferAddress, actual)) {
            return finish(EFI_STATUS_INVALID_PARAMETER);
        }
        try {
            memory.Write(bufferAddress,
                         handle->data.data() + static_cast<size_t>(handle->position),
                         static_cast<size_t>(actual));
            record.guestBytes.resize(static_cast<size_t>(actual));
            memory.Read(bufferAddress, record.guestBytes.data(), record.guestBytes.size());
        } catch (const std::exception&) {
            record.guestBytes.clear();
            return finish(EFI_STATUS_DEVICE_ERROR);
        }
        const auto* expected = handle->data.data() + static_cast<size_t>(handle->position);
        record.guestBufferVerified =
            std::equal(record.guestBytes.begin(), record.guestBytes.end(), expected);
        if (!record.guestBufferVerified) {
            return finish(EFI_STATUS_DEVICE_ERROR);
        }
    }
    if (!writeBufferSize(actual)) {
        return finish(EFI_STATUS_INVALID_PARAMETER);
    }

    record.actualBytes = actual;
    handle->position += actual;
    efiTotalFileBytesRead_ += actual;
    if (actual > 0) {
        std::cout << "[EFI-MILESTONE] first Read over 0 bytes path=\"" << handle->path
                  << "\" bytes=0x" << std::hex << actual
                  << " totalFileBytes=0x" << efiTotalFileBytesRead_ << std::dec << std::endl;
        std::ostringstream ctx;
        ctx << "service=FileProtocol.Read"
            << " cycle=" << BootStageTrace::Hex(record.cycle)
            << " callerIP=" << BootStageTrace::Hex(record.callerIP)
            << " handle=" << BootStageTrace::Hex(thisProtocol)
            << " path=\"" << handle->path << "\""
            << " buffer=" << BootStageTrace::Hex(bufferAddress)
            << " requested=" << BootStageTrace::Hex(requested)
            << " actual=" << BootStageTrace::Hex(actual)
            << " filePositionBefore=" << BootStageTrace::Hex(record.filePositionBefore)
            << " filePositionAfter=" << BootStageTrace::Hex(handle->position)
            << " totalFileBytes=" << BootStageTrace::Hex(efiTotalFileBytesRead_);
        BootStageTrace::Stage(150, "First disk read after EFI entry observed", ctx.str());
        BootStageTrace::Event("EFI_FILE_READ", ctx.str());
    }
    return finish(EFI_STATUS_SUCCESS);
}

uint64_t IA64ISAPlugin::handleEfiFileGetInfo(IMemory& memory) {
    ++efiFileGetInfoCalls_;
    const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t infoTypeAddress = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t bufferSizeAddress = readCallerOutputRegister(state_.getCPUState(), 2);
    const uint64_t bufferAddress = readCallerOutputRegister(state_.getCPUState(), 3);
    if (bufferSizeAddress == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    EfiGuid guid{};
    const bool hasGuid = readEfiGuid(memory, infoTypeAddress, guid);
    auto it = efiFileHandles_.find(thisProtocol);
    if (it == efiFileHandles_.end() || !hasGuid) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    const EfiFileHandle& handle = it->second;
    std::vector<uint8_t> info;
    if (guid == EFI_FILE_INFO_GUID) {
        const std::string name = handle.path.empty() ? std::string("\\") : handle.path.substr(handle.path.find_last_of("/\\") + 1);
        info = makeEfiFileInfoBuffer(name, static_cast<uint64_t>(handle.data.size()), handle.isDirectory);
    } else if (guid == EFI_FILE_SYSTEM_INFO_GUID) {
        info = makeEfiFileSystemInfoBuffer(static_cast<uint64_t>(efiBootImage_.size()));
    } else {
        return EFI_STATUS_UNSUPPORTED;
    }
    uint64_t provided = 0;
    memory.Read(bufferSizeAddress, reinterpret_cast<uint8_t*>(&provided), sizeof(provided));
    const uint64_t required = static_cast<uint64_t>(info.size());
    memory.Write(bufferSizeAddress, reinterpret_cast<const uint8_t*>(&required), sizeof(required));
    const auto traceGetInfo = [&](uint64_t status) {
        std::ostringstream trace;
        trace << "path=\"" << handle.path << "\" guid=";
        for (uint8_t byte : guid) {
            trace << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<unsigned>(byte);
        }
        trace << " requested=0x" << std::hex << provided
              << " required=0x" << required
              << " status=0x" << status << " (" << efiStatusName(status) << ')';
        std::cout << "[EFI-GETINFO] " << trace.str() << std::endl;
    };
    if (bufferAddress == 0 || provided < required) {
        traceGetInfo(EFI_STATUS_BUFFER_TOO_SMALL);
        return EFI_STATUS_BUFFER_TOO_SMALL;
    }
    memory.Write(bufferAddress, info.data(), info.size());
    traceGetInfo(EFI_STATUS_SUCCESS);
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiFileClose(IMemory& memory) {
    (void)memory;
    ++efiFileCloseCalls_;
    const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
    if (thisProtocol != EFI_ROOT_FILE_PROTOCOL_ADDR) {
        efiFileHandles_.erase(thisProtocol);
    }
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiFileGetPosition(IMemory& memory) {
    ++efiFileGetPositionCalls_;
    const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t positionOut = readCallerOutputRegister(state_.getCPUState(), 1);
    auto it = efiFileHandles_.find(thisProtocol);
    if (it == efiFileHandles_.end() || positionOut == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    memory.Write(positionOut, reinterpret_cast<const uint8_t*>(&it->second.position), sizeof(uint64_t));
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiFileSetPosition(IMemory& memory) {
    (void)memory;
    ++efiFileSetPositionCalls_;
    const uint64_t thisProtocol = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t position = readCallerOutputRegister(state_.getCPUState(), 1);
    auto it = efiFileHandles_.find(thisProtocol);
    if (it == efiFileHandles_.end()) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (position == 0xFFFFFFFFFFFFFFFFULL) {
        it->second.position = static_cast<uint64_t>(it->second.data.size());
    } else {
        it->second.position = std::min<uint64_t>(position, static_cast<uint64_t>(it->second.data.size()));
    }
    return EFI_STATUS_SUCCESS;
}

void IA64ISAPlugin::resetEfiConsoleInput() {
    efiInputQueue_.clear();
}

uint64_t IA64ISAPlugin::handleEfiReadKeyStroke(IMemory& memory, bool extended) {
    if (extended) {
        ++efiReadKeyStrokeExCalls_;
    } else {
        ++efiReadKeyStrokeCalls_;
    }

    const uint64_t keyDataOut = readCallerOutputRegister(state_.getCPUState(), 1);
    if (keyDataOut == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (efiInputQueue_.empty()) {
        if (extended) {
            ++efiReadKeyStrokeExNotReadyCalls_;
        } else {
            ++efiReadKeyStrokeNotReadyCalls_;
        }
        return EFI_STATUS_NOT_READY;
    }

    const EfiInputKey key = efiInputQueue_.front();
    std::array<uint8_t, 12> keyData{};
    const auto put16 = [&keyData](size_t offset, uint16_t value) {
        keyData[offset] = static_cast<uint8_t>(value & 0xffU);
        keyData[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xffU);
    };
    put16(0, key.scanCode);
    put16(2, key.unicodeChar);
    const uint32_t shiftState = key.shiftState;
    for (size_t byte = 0; byte < sizeof(shiftState); ++byte) {
        keyData[4 + byte] = static_cast<uint8_t>((shiftState >> (byte * 8)) & 0xffU);
    }
    keyData[8] = key.toggleState;
    const size_t writeSize = extended ? keyData.size() : 4;
    if (keyDataOut > std::numeric_limits<uint64_t>::max() - writeSize) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    const uint64_t guestMemorySize = static_cast<uint64_t>(memory.GetTotalSize());
    if (guestMemorySize != 0 &&
        (keyDataOut > guestMemorySize || writeSize > guestMemorySize - keyDataOut)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    try {
        memory.Write(keyDataOut, keyData.data(), writeSize);
    } catch (const std::exception&) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    efiInputQueue_.pop_front();
    if (extended) {
        ++efiReadKeyStrokeExSuccessCalls_;
    } else {
        ++efiReadKeyStrokeSuccessCalls_;
    }
    std::cerr << "[EFI-INPUT] ReadKeyStroke delivered scan=0x" << std::hex
              << key.scanCode << " unicode=0x" << key.unicodeChar
              << " callerIP=0x" << state_.getCPUState().GetIP()
              << " extended=" << std::boolalpha << extended << std::noboolalpha
              << std::dec << std::endl;
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiWaitForEvent(IMemory& memory, bool checkOnly) {
    if (checkOnly) {
        ++efiCheckEventCalls_;
    } else {
        ++efiWaitForEventCalls_;
    }

    const uint64_t firstArgument = readCallerOutputRegister(state_.getCPUState(), 0);
    if (checkOnly) {
        if (firstArgument == 0) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        if (firstArgument != EFI_CONSOLE_INPUT_EVENT_ADDR) {
            return EFI_STATUS_UNSUPPORTED;
        }
        return efiInputQueue_.empty() ? EFI_STATUS_NOT_READY : EFI_STATUS_SUCCESS;
    }

    const uint64_t numberOfEvents = firstArgument;
    const uint64_t events = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t indexOut = readCallerOutputRegister(state_.getCPUState(), 2);
    if (numberOfEvents == 0 || events == 0 || indexOut == 0 || numberOfEvents > 64) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    for (uint64_t index = 0; index < numberOfEvents; ++index) {
        uint64_t event = 0;
        if (!readGuestU64(memory, events + index * sizeof(uint64_t), event)) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        if (event != EFI_CONSOLE_INPUT_EVENT_ADDR) {
            continue;
        }
        if (efiInputQueue_.empty()) {
            // The emulator has no blocking host-event primitive. EFI_NOT_READY
            // provides a coherent polling result without inventing a signal.
            return EFI_STATUS_NOT_READY;
        }
        try {
            memory.Write(indexOut,
                         reinterpret_cast<const uint8_t*>(&index), sizeof(index));
        } catch (const std::exception&) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        return EFI_STATUS_SUCCESS;
    }
    return EFI_STATUS_UNSUPPORTED;
}

uint64_t IA64ISAPlugin::handleEfiInstallProtocolInterface(IMemory& memory) {
    const uint64_t handlePointer = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t protocolPointer = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t interfaceType = readCallerOutputRegister(state_.getCPUState(), 2);
    const uint64_t interfacePointer = readCallerOutputRegister(state_.getCPUState(), 3);

    if (handlePointer == 0 || protocolPointer == 0 || interfaceType != 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    uint64_t inputHandle = 0;
    EfiGuid protocolGuid{};
    if (!readGuestU64(memory, handlePointer, inputHandle) ||
        !readEfiGuid(memory, protocolPointer, protocolGuid)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    const auto handleExists = [&](uint64_t handle) {
        return std::any_of(efiProtocolAttachments_.begin(), efiProtocolAttachments_.end(),
                           [handle](const EfiProtocolAttachment& attachment) {
                               return attachment.handle == handle;
                           });
    };
    const auto duplicateProtocol = [&](uint64_t handle) {
        return std::any_of(efiProtocolAttachments_.begin(), efiProtocolAttachments_.end(),
                           [&](const EfiProtocolAttachment& attachment) {
                               return attachment.handle == handle &&
                                      attachment.protocol == protocolGuid;
                           });
    };

    uint64_t outputHandle = inputHandle;
    if (inputHandle == 0) {
        while (efiNextSyntheticHandle_ == EFI_IMAGE_HANDLE ||
               efiNextSyntheticHandle_ == EFI_IMAGE_DEVICE_HANDLE ||
               efiNextSyntheticHandle_ == EFI_CONSOLE_INPUT_HANDLE ||
               handleExists(efiNextSyntheticHandle_)) {
            if (efiNextSyntheticHandle_ == UINT64_MAX) {
                return EFI_STATUS_OUT_OF_RESOURCES;
            }
            ++efiNextSyntheticHandle_;
        }
        outputHandle = efiNextSyntheticHandle_++;
    } else if (!handleExists(inputHandle) || duplicateProtocol(inputHandle)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    efiProtocolAttachments_.push_back({outputHandle, protocolGuid, interfacePointer});
    if (!writeGuestU64(memory, handlePointer, outputHandle)) {
        efiProtocolAttachments_.pop_back();
        return EFI_STATUS_INVALID_PARAMETER;
    }
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiLocateHandle(IMemory& memory) {
    ++efiLocateHandleCalls_;
    const uint64_t searchType = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t protocolGuidAddress = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t searchKey = readCallerOutputRegister(state_.getCPUState(), 2);
    const uint64_t bufferSizeAddress = readCallerOutputRegister(state_.getCPUState(), 3);
    const uint64_t bufferAddress = readCallerOutputRegister(state_.getCPUState(), 4);

    if (searchType != EFI_LOCATE_SEARCH_ALL_HANDLES &&
        searchType != EFI_LOCATE_SEARCH_BY_REGISTER_NOTIFY &&
        searchType != EFI_LOCATE_SEARCH_BY_PROTOCOL) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (searchType == EFI_LOCATE_SEARCH_BY_REGISTER_NOTIFY && searchKey == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (searchType == EFI_LOCATE_SEARCH_BY_PROTOCOL && protocolGuidAddress == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    std::vector<uint64_t> matchingHandles;
    size_t matchingCount = 0;
    if (searchType == EFI_LOCATE_SEARCH_ALL_HANDLES) {
        for (const EfiProtocolAttachment& attachment : efiProtocolAttachments_) {
            bool alreadyPresent = false;
            for (size_t index = 0; index < matchingCount; ++index) {
                if (matchingHandles[index] == attachment.handle) {
                    alreadyPresent = true;
                    break;
                }
            }
            if (!alreadyPresent) {
                matchingHandles.push_back(attachment.handle);
                ++matchingCount;
            }
        }
    } else if (searchType == EFI_LOCATE_SEARCH_BY_PROTOCOL) {
        EfiGuid requestedGuid{};
        if (!readEfiGuid(memory, protocolGuidAddress, requestedGuid)) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        for (const EfiProtocolAttachment& attachment : efiProtocolAttachments_) {
            if (attachment.protocol == requestedGuid) {
                matchingHandles.push_back(attachment.handle);
                ++matchingCount;
            }
        }
    }

    if (matchingCount == 0) {
        return EFI_STATUS_NOT_FOUND;
    }
    if (bufferSizeAddress == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }

    uint64_t providedSize = 0;
    if (!readGuestU64(memory, bufferSizeAddress, providedSize)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    const uint64_t requiredSize = static_cast<uint64_t>(matchingCount) * sizeof(uint64_t);
    if (!writeGuestU64(memory, bufferSizeAddress, requiredSize)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (providedSize < requiredSize) {
        return EFI_STATUS_BUFFER_TOO_SMALL;
    }
    if (bufferAddress == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    for (size_t index = 0; index < matchingCount; ++index) {
        if (!writeGuestU64(memory, bufferAddress + index * sizeof(uint64_t),
                           matchingHandles[index])) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
    }
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiLocateProtocol(IMemory& memory) {
    ++efiLocateProtocolCalls_;
    const uint64_t protocolGuid = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t interfaceOut = readCallerOutputRegister(state_.getCPUState(), 2);
    if (interfaceOut == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    EfiGuid guid{};
    const bool hasGuid = readEfiGuid(memory, protocolGuid, guid);
    uint64_t protocolAddress = 0;
    if (hasGuid) {
        for (const EfiProtocolAttachment& attachment : efiProtocolAttachments_) {
            if (attachment.protocol == guid) {
                protocolAddress = attachment.interfaceAddress;
                break;
            }
        }
    }
    if (protocolAddress == 0 && hasGuid && guid == EFI_LOADED_IMAGE_PROTOCOL_GUID) {
        protocolAddress = EFI_LOADED_IMAGE_PROTOCOL_ADDR;
    } else if (protocolAddress == 0 && hasGuid && guid == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID) {
        protocolAddress = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR;
    } else if (protocolAddress == 0 && hasGuid && guid == EFI_SIMPLE_TEXT_INPUT_PROTOCOL_GUID) {
        protocolAddress = EFI_SIMPLE_TEXT_INPUT_PROTOCOL_ADDR;
    } else if (protocolAddress == 0 && hasGuid && guid == EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_GUID) {
        protocolAddress = EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_ADDR;
    }
    memory.Write(interfaceOut, reinterpret_cast<const uint8_t*>(&protocolAddress), sizeof(protocolAddress));
    return protocolAddress != 0 ? EFI_STATUS_SUCCESS : EFI_STATUS_NOT_FOUND;
}

bool IA64ISAPlugin::ensureEfiMemoryMap(IMemory& memory) {
    const uint64_t memorySize = static_cast<uint64_t>(memory.GetTotalSize());
    if (efiMemoryMapInitialized_ && efiMemoryMapMemorySize_ == memorySize) {
        return true;
    }

    efiMemoryMap_.clear();
    efiPageAllocations_.clear();
    efiPoolAllocations_.clear();
    efiMemoryMapKey_ = 1;
    efiMemoryMapMemorySize_ = memorySize;
    efiMemoryMapInitialized_ = true;

    if (memorySize < EFI_PAGE_SIZE) {
        return false;
    }

    // The model is page based, so bytes in a partial final page are not
    // advertised as physical pages.
    const uint64_t physicalEnd = memorySize & ~(EFI_PAGE_SIZE - 1ULL);
    const uint64_t conventionalAttributes = EFI_MEMORY_ATTRIBUTES;

    auto appendDescriptor = [&](uint32_t type,
                                uint64_t physicalStart,
                                uint64_t numberOfPages,
                                uint64_t attributes) {
        if (numberOfPages == 0) {
            return;
        }
        if (!efiMemoryMap_.empty()) {
            EfiMemoryDescriptor& previous = efiMemoryMap_.back();
            const uint64_t previousBytes = previous.numberOfPages * EFI_PAGE_SIZE;
            const uint64_t previousEnd = previous.physicalStart + previousBytes;
            if (previous.type == type &&
                previous.attributes == attributes &&
                previousEnd == physicalStart) {
                previous.numberOfPages += numberOfPages;
                return;
            }
        }
        efiMemoryMap_.push_back({type, physicalStart, numberOfPages, attributes});
    };

    // Start with all page-aligned RAM conventional, then overlay each
    // firmware-owned range. This keeps the reservation logic generic and
    // makes later allocations a descriptor split rather than a second map.
    appendDescriptor(EFI_MEMORY_CONVENTIONAL, 0, physicalEnd / EFI_PAGE_SIZE,
                     conventionalAttributes);

    auto markRange = [&](uint64_t requestedStart, uint64_t requestedEnd, uint32_t type) {
        const uint64_t start = std::min(efiAlignDown(requestedStart, EFI_PAGE_SIZE), physicalEnd);
        const uint64_t end = std::min(efiAlignUp(requestedEnd, EFI_PAGE_SIZE), physicalEnd);
        if (start >= end) {
            return;
        }

        std::vector<EfiMemoryDescriptor> replacement;
        replacement.reserve(efiMemoryMap_.size() + 2);
        for (const EfiMemoryDescriptor& descriptor : efiMemoryMap_) {
            const uint64_t descriptorEnd = descriptor.physicalStart +
                                           descriptor.numberOfPages * EFI_PAGE_SIZE;
            if (descriptorEnd <= start || descriptor.physicalStart >= end) {
                replacement.push_back(descriptor);
                continue;
            }

            if (descriptor.physicalStart < start) {
                replacement.push_back({
                    descriptor.type,
                    descriptor.physicalStart,
                    (start - descriptor.physicalStart) / EFI_PAGE_SIZE,
                    descriptor.attributes
                });
            }

            const uint64_t markedStart = std::max(descriptor.physicalStart, start);
            const uint64_t markedEnd = std::min(descriptorEnd, end);
            replacement.push_back({
                type,
                markedStart,
                (markedEnd - markedStart) / EFI_PAGE_SIZE,
                descriptor.attributes
            });

            if (markedEnd < descriptorEnd) {
                replacement.push_back({
                    descriptor.type,
                    markedEnd,
                    (descriptorEnd - markedEnd) / EFI_PAGE_SIZE,
                    descriptor.attributes
                });
            }
        }

        efiMemoryMap_.clear();
        for (const EfiMemoryDescriptor& descriptor : replacement) {
            appendDescriptor(descriptor.type,
                             descriptor.physicalStart,
                             descriptor.numberOfPages,
                             descriptor.attributes);
        }
    };

    // Keep the low firmware/loader area out of the allocator even when the
    // PE image occupies only part of it.
    markRange(0, std::min<uint64_t>(kEfiLowMemoryFloor, physicalEnd),
              EFI_MEMORY_RESERVED);

    uint64_t loadedImageBase = 0;
    uint64_t loadedImageSize = 0;
    if (readGuestU64(memory, EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x40, loadedImageBase) &&
        readGuestU64(memory, EFI_LOADED_IMAGE_PROTOCOL_ADDR + 0x48, loadedImageSize) &&
        loadedImageSize != 0 &&
        loadedImageBase <= UINT64_MAX - loadedImageSize) {
        markRange(loadedImageBase, loadedImageBase + loadedImageSize,
                  EFI_MEMORY_LOADER_CODE);
    }

    uint64_t bootImageSignature = 0;
    uint64_t bootImageBase = 0;
    uint64_t bootImageSize = 0;
    const bool hasBootImageMetadata =
        readGuestU64(memory, EFI_BOOT_IMAGE_METADATA_ADDR, bootImageSignature) &&
        readGuestU64(memory, EFI_BOOT_IMAGE_METADATA_ADDR + 8, bootImageBase) &&
        readGuestU64(memory, EFI_BOOT_IMAGE_METADATA_ADDR + 16, bootImageSize) &&
        bootImageSignature == EFI_BOOT_IMAGE_METADATA_SIGNATURE;
    if (!hasBootImageMetadata && efiBootImageFromVmManager_ && !efiBootImage_.empty()) {
        bootImageBase = EFI_BOOT_IMAGE_GUEST_BASE;
        bootImageSize = static_cast<uint64_t>(efiBootImage_.size());
    }
    if (bootImageSize != 0 && bootImageBase <= UINT64_MAX - bootImageSize) {
        markRange(bootImageBase, bootImageBase + bootImageSize,
                  EFI_MEMORY_BOOT_SERVICES_CODE);
    }

    for (const EfiMemoryReservation& reservation : efiMemoryReservations_) {
        const uint64_t reservationEnd = reservation.physicalStart +
                                         reservation.numberOfPages * EFI_PAGE_SIZE;
        markRange(reservation.physicalStart, reservationEnd, reservation.type);
    }

    // The complete synthetic handoff is firmware-owned. It contains the
    // SystemTable, BootServices/RuntimeServices tables, descriptors/thunks,
    // metadata, and protocol structures. Pool allocations come from the
    // remaining conventional-memory descriptors below this region.
    markRange(EFI_HANDOFF_REGION_BASE, EFI_HANDOFF_REGION_END,
              EFI_MEMORY_BOOT_SERVICES_DATA);

    EfiHandoffLayout acpiLayout{};
    if (!tryComputeEfiHandoffLayout(memorySize, acpiLayout) ||
        acpiLayout.base != EFI_HANDOFF_REGION_BASE ||
        !reserveIa64AcpiFirmwareMemory(efiMemoryMap_, physicalEnd,
                                       acpiLayout, EFI_MEMORY_ATTRIBUTES)) {
        return false;
    }

    ia64::EfiMemoryDescriptor palCodeDescriptor{};
    if (!ia64::makeEfiPalCodeDescriptor(
            EFI_PAL_PROCEDURE_CODE_ADDR,
            EFI_HANDOFF_REGION_BASE,
            EFI_HANDOFF_REGION_END,
            ia64::kEfiMemoryWriteBack,
            palCodeDescriptor) ||
        palCodeDescriptor.physicalStart >
            UINT64_MAX - ia64::kEfiPalMemoryPageSize ||
        !ia64::overlayEfiMemoryMapRange(
            efiMemoryMap_, physicalEnd,
            palCodeDescriptor.physicalStart,
            palCodeDescriptor.physicalStart + ia64::kEfiPalMemoryPageSize,
            palCodeDescriptor.type,
            palCodeDescriptor.attributes)) {
        return false;
    }

    const uint64_t stackTop = efiAlignDown(
        memorySize > kEfiStackGuard ? memorySize - kEfiStackGuard : 0,
        16ULL);
    const uint64_t stackBase = stackTop > kEfiStackSize ? stackTop - kEfiStackSize : 0;
    markRange(stackBase, stackTop, EFI_MEMORY_LOADER_DATA);
    markRange(stackTop, memorySize, EFI_MEMORY_RESERVED);

    std::cout << "[EFI-MEMORY-MAP] initialized memory=0x" << std::hex << memorySize
              << " descriptors=" << std::dec << efiMemoryMap_.size()
              << " key=" << efiMemoryMapKey_ << std::endl;
    for (const EfiMemoryDescriptor& descriptor : efiMemoryMap_) {
        std::cout << "[EFI-MEMORY-MAP] type=" << descriptor.type
                  << " start=0x" << std::hex << descriptor.physicalStart
                  << " pages=0x" << descriptor.numberOfPages
                  << " end=0x" << (descriptor.physicalStart +
                                     descriptor.numberOfPages * EFI_PAGE_SIZE)
                  << " attributes=0x" << descriptor.attributes
                  << std::dec << std::endl;
    }
    return true;
}

bool IA64ISAPlugin::replaceEfiMemoryMapRange(uint64_t physicalStart,
                                             uint64_t numberOfPages,
                                             uint32_t type) {
    if (numberOfPages == 0 || numberOfPages > UINT64_MAX / EFI_PAGE_SIZE ||
        physicalStart > UINT64_MAX - numberOfPages * EFI_PAGE_SIZE) {
        return false;
    }
    const uint64_t rangeEnd = physicalStart + numberOfPages * EFI_PAGE_SIZE;
    std::vector<EfiMemoryDescriptor> replacement;
    replacement.reserve(efiMemoryMap_.size() + 2);
    uint64_t coveredPages = 0;

    for (const EfiMemoryDescriptor& descriptor : efiMemoryMap_) {
        const uint64_t descriptorBytes = descriptor.numberOfPages * EFI_PAGE_SIZE;
        const uint64_t descriptorEnd = descriptor.physicalStart + descriptorBytes;
        if (descriptorEnd <= physicalStart || descriptor.physicalStart >= rangeEnd) {
            replacement.push_back(descriptor);
            continue;
        }

        const uint64_t markedStart = std::max(descriptor.physicalStart, physicalStart);
        const uint64_t markedEnd = std::min(descriptorEnd, rangeEnd);
        coveredPages += (markedEnd - markedStart) / EFI_PAGE_SIZE;

        if (descriptor.physicalStart < markedStart) {
            replacement.push_back({
                descriptor.type,
                descriptor.physicalStart,
                (markedStart - descriptor.physicalStart) / EFI_PAGE_SIZE,
                descriptor.attributes
            });
        }
        replacement.push_back({
            type,
            markedStart,
            (markedEnd - markedStart) / EFI_PAGE_SIZE,
            descriptor.attributes
        });
        if (markedEnd < descriptorEnd) {
            replacement.push_back({
                descriptor.type,
                markedEnd,
                (descriptorEnd - markedEnd) / EFI_PAGE_SIZE,
                descriptor.attributes
            });
        }
    }

    if (coveredPages != numberOfPages) {
        return false;
    }

    try {
        efiMemoryMap_.reserve(replacement.size());
        std::vector<EfiMemoryDescriptor> merged;
        merged.reserve(replacement.size());
        for (const EfiMemoryDescriptor& descriptor : replacement) {
            if (!merged.empty()) {
                EfiMemoryDescriptor& previous = merged.back();
                const uint64_t previousEnd = previous.physicalStart +
                                             previous.numberOfPages * EFI_PAGE_SIZE;
                if (previous.type == descriptor.type &&
                    previous.attributes == descriptor.attributes &&
                    previousEnd == descriptor.physicalStart) {
                    previous.numberOfPages += descriptor.numberOfPages;
                    continue;
                }
            }
            merged.push_back(descriptor);
        }
        efiMemoryMap_.swap(merged);
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

uint64_t IA64ISAPlugin::handleEfiAllocatePages(IMemory& memory) {
    ++efiAllocatePagesCalls_;
    const CPUState& cpu = state_.getCPUState();
    const RSEState& rse = cpu.GetRSEState();

    const uint32_t allocationType = static_cast<uint32_t>(
        readCallerOutputRegister(state_.getCPUState(), 0));
    const uint32_t memoryType = static_cast<uint32_t>(
        readCallerOutputRegister(state_.getCPUState(), 1));
    const uint64_t numberOfPages = readCallerOutputRegister(state_.getCPUState(), 2);
    const uint64_t memoryAddress = readCallerOutputRegister(state_.getCPUState(), 3);

    uint64_t inputMemory = 0;
    const bool inputReadable = memoryAddress != 0 &&
        readGuestU64(memory, memoryAddress, inputMemory);
    bool boundsKnown = false;
    const bool inputInBounds = memoryAddress != 0 &&
        guestRangeWithinReportedMemory(memory, memoryAddress, sizeof(uint64_t), boundsKnown);
    bool writeKnown = false;
    const bool inputWritable = memoryAddress != 0 &&
        guestRangeHasPermission(memory, memoryAddress, sizeof(uint64_t),
                                MemoryAccessType::WRITE, writeKnown);
    std::cout << "[EFI-ALLOCATEPAGES] cycle=0x" << std::hex << cpu.GetAR(44)
              << " callerIP=0x" << cpu.GetIP()
              << " stack=0x" << cpu.GetGR(12)
              << " bsp=0x" << rse.bsp
              << " bspstore=0x" << rse.bspstore
              << " rnat=0x" << rse.rnat
              << std::dec << " type=" << allocationType
              << " memoryType=" << memoryType
              << " pages=" << numberOfPages
              << " Memory=0x" << std::hex << memoryAddress
              << " input=0x" << inputMemory
              << " inputReadable=" << (inputReadable ? "yes" : "no")
              << " inputAccess="
              << describeGuestRangeAccess(memory, memoryAddress, sizeof(uint64_t))
              << std::dec << std::endl;

    if (memoryAddress == 0 || !inputReadable || (boundsKnown && !inputInBounds) ||
        (writeKnown && !inputWritable)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (allocationType > EFI_ALLOCATE_ADDRESS) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    // Conventional memory is the source pool, not a valid requested type;
    // Persistent and Unaccepted memory have their own allocation rules.
    if (memoryType >= EFI_MAX_MEMORY_TYPE ||
        memoryType == EFI_MEMORY_CONVENTIONAL ||
        memoryType == EFI_MEMORY_PERSISTENT ||
        memoryType == EFI_MEMORY_UNACCEPTED) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (numberOfPages == 0 || numberOfPages > UINT64_MAX / EFI_PAGE_SIZE) {
        return EFI_STATUS_NOT_FOUND;
    }

    if (!ensureEfiMemoryMap(memory)) {
        return EFI_STATUS_OUT_OF_RESOURCES;
    }

    const uint64_t allocationBytes = numberOfPages * EFI_PAGE_SIZE;
    uint64_t requestedBase = inputMemory;
    uint64_t selectedBase = 0;
    size_t selectedDescriptor = efiMemoryMap_.size();

    auto descriptorEnd = [](const EfiMemoryDescriptor& descriptor) {
        return descriptor.physicalStart + descriptor.numberOfPages * EFI_PAGE_SIZE;
    };
    auto alignedDown = [](uint64_t value) {
        return value & ~(EFI_PAGE_SIZE - 1ULL);
    };

    if (allocationType == EFI_ALLOCATE_ADDRESS &&
        (requestedBase & (EFI_PAGE_SIZE - 1ULL)) != 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (allocationType == EFI_ALLOCATE_ADDRESS &&
        requestedBase > UINT64_MAX - allocationBytes) {
        return EFI_STATUS_NOT_FOUND;
    }

    // All policies are deterministic. Any/Max choose the highest fitting
    // page range; Address requires the exact requested range.
    for (size_t reverse = efiMemoryMap_.size(); reverse > 0; --reverse) {
        const size_t index = reverse - 1;
        const EfiMemoryDescriptor& descriptor = efiMemoryMap_[index];
        if (descriptor.type != EFI_MEMORY_CONVENTIONAL) {
            continue;
        }
        const uint64_t rangeEnd = descriptorEnd(descriptor);
        if (allocationType == EFI_ALLOCATE_ADDRESS) {
            if (requestedBase >= descriptor.physicalStart &&
                requestedBase <= rangeEnd &&
                allocationBytes <= rangeEnd - requestedBase) {
                selectedBase = requestedBase;
                selectedDescriptor = index;
                break;
            }
            continue;
        }

        uint64_t allowedEnd = rangeEnd - 1ULL;
        if (allocationType == EFI_ALLOCATE_MAX_ADDRESS) {
            allowedEnd = std::min(allowedEnd, inputMemory);
        }
        if (allowedEnd < descriptor.physicalStart ||
            allowedEnd - descriptor.physicalStart + 1ULL < allocationBytes) {
            continue;
        }
        const uint64_t candidate = alignedDown(allowedEnd - allocationBytes + 1ULL);
        if (candidate < descriptor.physicalStart ||
            candidate > rangeEnd ||
            allocationBytes > rangeEnd - candidate) {
            continue;
        }
        selectedBase = candidate;
        selectedDescriptor = index;
        break;
    }

    if (selectedDescriptor == efiMemoryMap_.size()) {
        return EFI_STATUS_NOT_FOUND;
    }

    const EfiMemoryDescriptor selected = efiMemoryMap_[selectedDescriptor];
    const uint64_t selectedEnd = selectedBase + allocationBytes;
    if (selectedEnd < selectedBase) {
        return EFI_STATUS_NOT_FOUND;
    }

    std::vector<EfiMemoryDescriptor> replacement;
    replacement.reserve(efiMemoryMap_.size() + 2);
    for (size_t index = 0; index < efiMemoryMap_.size(); ++index) {
        const EfiMemoryDescriptor& descriptor = efiMemoryMap_[index];
        if (index != selectedDescriptor) {
            replacement.push_back(descriptor);
            continue;
        }
        const uint64_t descriptorEndValue = descriptorEnd(descriptor);
        if (selectedBase > descriptor.physicalStart) {
            replacement.push_back({
                descriptor.type,
                descriptor.physicalStart,
                (selectedBase - descriptor.physicalStart) / EFI_PAGE_SIZE,
                descriptor.attributes
            });
        }
        replacement.push_back({memoryType, selectedBase, numberOfPages,
                               descriptor.attributes});
        if (selectedEnd < descriptorEndValue) {
            replacement.push_back({
                descriptor.type,
                selectedEnd,
                (descriptorEndValue - selectedEnd) / EFI_PAGE_SIZE,
                descriptor.attributes
            });
        }
    }

    try {
        // Reserve before publishing the guest output. Once these capacities
        // exist, the descriptor split and allocation bookkeeping below are
        // non-throwing, keeping the map and MapKey atomic from the caller's
        // perspective.
        efiMemoryMap_.reserve(replacement.size());
        efiPageAllocations_.reserve(efiPageAllocations_.size() + 1);
        if (!writeGuestU64(memory, memoryAddress, selectedBase)) {
            return EFI_STATUS_INVALID_PARAMETER;
        }
        efiMemoryMap_.clear();
        for (const EfiMemoryDescriptor& descriptor : replacement) {
            if (!efiMemoryMap_.empty()) {
                EfiMemoryDescriptor& previous = efiMemoryMap_.back();
                const uint64_t previousEnd = previous.physicalStart +
                                             previous.numberOfPages * EFI_PAGE_SIZE;
                if (previous.type == descriptor.type &&
                    previous.attributes == descriptor.attributes &&
                    previousEnd == descriptor.physicalStart) {
                    previous.numberOfPages += descriptor.numberOfPages;
                    continue;
                }
            }
            efiMemoryMap_.push_back(descriptor);
        }
        efiPageAllocations_.push_back({selectedBase, numberOfPages, memoryType});
        ++efiMemoryMapKey_;
    } catch (const std::bad_alloc&) {
        return EFI_STATUS_OUT_OF_RESOURCES;
    }

    uint64_t outputMemory = 0;
    readGuestU64(memory, memoryAddress, outputMemory);
    std::cout << "[EFI-ALLOCATEPAGES] success base=0x" << std::hex << selectedBase
              << " end=0x" << (selectedEnd - 1ULL)
              << " type=" << std::dec << memoryType
              << " pages=" << numberOfPages
              << " mapKey=" << efiMemoryMapKey_
              << " output=0x" << std::hex << outputMemory << std::dec << std::endl;
    return EFI_STATUS_SUCCESS;
}

uint64_t IA64ISAPlugin::handleEfiGetMemoryMap(IMemory& memory) {
    ++efiGetMemoryMapCalls_;
    const uint64_t memoryMapSizeAddress = readCallerOutputRegister(state_.getCPUState(), 0);
    const uint64_t memoryMapAddress = readCallerOutputRegister(state_.getCPUState(), 1);
    const uint64_t mapKeyAddress = readCallerOutputRegister(state_.getCPUState(), 2);
    const uint64_t descriptorSizeAddress = readCallerOutputRegister(state_.getCPUState(), 3);
    const uint64_t descriptorVersionAddress = readCallerOutputRegister(state_.getCPUState(), 4);
    if (memoryMapSizeAddress == 0) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (!ensureEfiMemoryMap(memory)) {
        return EFI_STATUS_OUT_OF_RESOURCES;
    }
    // EFI_MEMORY_DESCRIPTOR is 40 bytes: Type + padding, PhysicalStart,
    // VirtualStart, NumberOfPages, and Attribute.
    constexpr uint64_t descriptorSize = 40;
    constexpr uint32_t descriptorVersion = 1;
    const uint64_t requiredSize = descriptorSize * static_cast<uint64_t>(efiMemoryMap_.size());
    uint64_t provided = 0;
    if (!readGuestU64(memory, memoryMapSizeAddress, provided) ||
        !writeGuestU64(memory, memoryMapSizeAddress, requiredSize)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (descriptorSizeAddress != 0 && !writeGuestU64(memory, descriptorSizeAddress, descriptorSize)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (descriptorVersionAddress != 0 &&
        !writeGuestU32(memory, descriptorVersionAddress, descriptorVersion)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (mapKeyAddress != 0 && !writeGuestU64(memory, mapKeyAddress, efiMemoryMapKey_)) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    if (memoryMapAddress == 0 || provided < requiredSize) {
        return EFI_STATUS_BUFFER_TOO_SMALL;
    }

    auto writeU32 = [&](uint64_t address, uint32_t value) {
        memory.Write(address, reinterpret_cast<const uint8_t*>(&value), sizeof(value));
    };
    try {
        for (size_t index = 0; index < efiMemoryMap_.size(); ++index) {
            const uint64_t address = memoryMapAddress + descriptorSize * index;
            const EfiMemoryDescriptor& descriptor = efiMemoryMap_[index];
            writeU32(address + 0x00, descriptor.type);
            writeU32(address + 0x04, 0);
            if (!writeGuestU64(memory, address + 0x08, descriptor.physicalStart) ||
                !writeGuestU64(memory, address + 0x10, 0) ||
                !writeGuestU64(memory, address + 0x18, descriptor.numberOfPages) ||
                !writeGuestU64(memory, address + 0x20, descriptor.attributes)) {
                return EFI_STATUS_INVALID_PARAMETER;
            }
        }
    } catch (const std::exception&) {
        return EFI_STATUS_INVALID_PARAMETER;
    }
    std::cout << "[EFI-MILESTONE] GetMemoryMap returned descriptors="
              << efiMemoryMap_.size() << " size=0x"
              << std::hex << requiredSize << " key=" << efiMemoryMapKey_
              << std::dec << std::endl;
    return EFI_STATUS_SUCCESS;
}

void IA64ISAPlugin::enterInstructionFault(const IA64InstructionFault& fault) {
    const IA64InstructionFaultKind kind = fault.GetKind();
    CPUState& cpu = state_.getCPUState();
    const uint64_t psr = cpu.GetPSR();
    const uint64_t slot = state_.currentSlot_ & 3U;
    const uint64_t bundle = canonicalizeKernelInstructionPointer(cpu.GetIP()) & ~0xFULL;
    const uint64_t savedPsr = (psr & ~(3ULL << 41)) | (slot << 41);
    const bool nat = kind == IA64InstructionFaultKind::RegisterNaTConsumption;
    const bool unaligned = kind == IA64InstructionFaultKind::UnalignedData;
    const uint64_t code = kind == IA64InstructionFaultKind::ReservedRegisterField ? 0x30ULL : 0;
    const bool collect = (psr & IA64_PSR_IC) != 0;
    if (collect) {
        cpu.SetCR(IA64_CR_IIP, bundle);
        cpu.SetCR(IA64_CR_IPSR, savedPsr);
        if (unaligned) cpu.SetCR(20, fault.GetAddress());
        cpu.SetCR(23, cpu.GetCR(23) & ~(1ULL << 63));
    }
    cpu.SetCR(IA64_CR_ISR, (slot << 41) | code |
        (collect ? 0 : (1ULL << 39)) |
        (unaligned ? (1ULL << (fault.IsWrite() ? 33 : 34)) : 0));
    // IVA entry preserves these fields, resets the others, and takes
    // be/pp from DCR. In particular the handler runs at CPL 0.
    constexpr uint64_t preserved = (1ULL << 2) | (1ULL << 4) | (1ULL << 5) |
        (1ULL << 15) | (1ULL << 17) | (1ULL << 27) | (1ULL << 35) | (1ULL << 36);
    const uint64_t dcr = cpu.GetCR(0);
    cpu.SetPSR((psr & preserved) | (dcr & 2ULL) | ((dcr & 1ULL) << 21));
    const uint64_t base = cpu.GetCR(IA64_CR_IVA) != 0
        ? cpu.GetCR(IA64_CR_IVA) : state_.interruptVectorBase_;
    cpu.SetIP(normalizeKernelEntryIP(base + (unaligned ? 0x5A00ULL : nat ? 0x5600ULL : 0x5400ULL)));
    state_.currentSlot_ = 0;
    state_.bundleValid_ = false;
    capturePredicateGroupSnapshot();
    hasCachedInstruction_ = false;
}

void IA64ISAPlugin::enterBreakInstructionFault(uint64_t immediate) {
    CPUState& cpu = state_.getCPUState();
    const uint64_t interruptedPsr = cpu.GetPSR();
    const bool interruptionCollection = (interruptedPsr & IA64_PSR_IC) != 0;
    const size_t interruptedSlot = state_.currentSlot_ & 0x3U;
    const uint64_t savedPsr =
        (interruptedPsr & ~(3ULL << 41)) |
        (static_cast<uint64_t>(interruptedSlot) << 41);
    const uint64_t faultingBundle =
        canonicalizeKernelInstructionPointer(cpu.GetIP()) & ~0xFULL;

    if (interruptionCollection) {
        cpu.SetCR(IA64_CR_IIP, faultingBundle);
        cpu.SetCR(IA64_CR_IPSR, savedPsr);
        cpu.SetCR(IA64_CR_IIM, immediate & 0x1FFFFFULL);
        cpu.SetCR(23, cpu.GetCR(23) & ~(1ULL << 63));
    }
    // ISR.ei identifies the excepting slot.  ISR.ni is set when PSR.ic was
    // clear; interruption resources other than ISR are then preserved.
    cpu.SetCR(IA64_CR_ISR,
              (static_cast<uint64_t>(interruptedSlot) << 41) |
                  (interruptionCollection ? 0 : (1ULL << 39)));

    constexpr uint64_t preservedPsrFields = (1ULL << 2) | (1ULL << 4) |
        (1ULL << 5) | (1ULL << 15) | (1ULL << 17) | (1ULL << 27) |
        (1ULL << 35) | (1ULL << 36);
    const uint64_t dcr = cpu.GetCR(0);
    cpu.SetPSR((interruptedPsr & preservedPsrFields) |
               (dcr & 2ULL) | ((dcr & 1ULL) << 21));

    const uint64_t vectorBase = cpu.GetCR(IA64_CR_IVA) != 0
        ? cpu.GetCR(IA64_CR_IVA)
        : state_.interruptVectorBase_;
    const uint64_t handlerAddress = normalizeKernelEntryIP(
        vectorBase + IA64_BREAK_INSTRUCTION_VECTOR_OFFSET);
    cpu.SetIP(handlerAddress);
    state_.currentSlot_ = 0;
    state_.bundleValid_ = false;
    capturePredicateGroupSnapshot();
    hasCachedInstruction_ = false;

    std::ostringstream trace;
    trace << "ip=" << BootStageTrace::Hex(faultingBundle)
          << " vector=" << BootStageTrace::Hex(IA64_BREAK_INSTRUCTION_VECTOR_OFFSET)
          << " handler=" << BootStageTrace::Hex(handlerAddress)
          << " collected=" << (interruptionCollection ? 1 : 0)
          << " iip=" << BootStageTrace::Hex(cpu.GetCR(IA64_CR_IIP))
          << " iipa=" << BootStageTrace::Hex(cpu.GetCR(IA64_CR_IIPA))
          << " ipsr=" << BootStageTrace::Hex(cpu.GetCR(IA64_CR_IPSR))
          << " iim=" << BootStageTrace::Hex(immediate & 0x1FFFFFULL)
          << " isr=" << BootStageTrace::Hex(cpu.GetCR(IA64_CR_ISR))
          << " psr=" << BootStageTrace::Hex(cpu.GetPSR())
          << " slot=" << interruptedSlot;
    BootStageTrace::Event("IA64_BREAK_INSTRUCTION_FAULT", trace.str());
}

void IA64ISAPlugin::enterTranslationFault(
    const IA64TranslationFault& fault,
    bool mandatoryRseTransfer,
    bool incompleteTargetFrame,
    uint64_t faultingInstructionIP,
    uint64_t interruptedPsr) {
    CPUState& cpu = state_.getCPUState();
    const uint64_t faultVa = fault.GetVirtualAddress();
    const uint64_t rr = cpu.GetRR((faultVa >> 61) & 0x7ULL);
    const uint64_t rid = (rr >> 8) & 0xFFFFFFULL;
    const uint64_t pageShift = (rr >> 2) & 0x3FULL;
    const bool nestedTlbMiss =
        fault.GetKind() == IA64TranslationFaultKind::NESTED_TLB_MISS;
    if (!nestedTlbMiss) {
        uint64_t isr = 0;
        switch (fault.GetAccessType()) {
            case MemoryAccessType::READ: isr = 1ULL << 34; break;
            case MemoryAccessType::WRITE: isr = 1ULL << 33; break;
            case MemoryAccessType::EXECUTE: isr = 1ULL << 32; break;
            case MemoryAccessType::NON_ACCESS: isr = 1ULL << 35; break;
        }
        // ISR.rs marks a mandatory RSE transfer. ISR.ir records the
        // incomplete-current-frame condition created by a br.ret/rfi fill.
        if (mandatoryRseTransfer) isr |= 1ULL << 37;
        if (incompleteTargetFrame) isr |= 1ULL << 38;

        cpu.SetCR(19, faultingInstructionIP & ~0xFULL);
        cpu.SetCR(16, interruptedPsr);
        cpu.SetCR(17, isr);
        cpu.SetCR(20, faultVa);
        cpu.SetCR(21, (rid << 8) | (pageShift << 2));
        cpu.SetCR(25, fault.GetHashAddress());
        if ((interruptedPsr & (1ULL << 13)) != 0) {
            cpu.SetCR(23, cpu.GetCR(23) & ~(1ULL << 63));
        }
    }

    cpu.SetPSR(interruptedPsr & ~((1ULL << 13) | (1ULL << 14) |
                                  (3ULL << 41) | IA64_PSR_BN_MASK));
    const uint64_t vectorBase = cpu.GetCR(2) != 0
        ? cpu.GetCR(2) : state_.interruptVectorBase_;
    const uint64_t rawHandler = normalizeKernelEntryIP(
        vectorBase + fault.GetVectorOffset());
    cpu.SetIP(rawHandler);
    state_.currentSlot_ = 0;
    state_.bundleValid_ = false;
    capturePredicateGroupSnapshot();
    hasCachedInstruction_ = false;

    std::ostringstream trace;
    trace << "ip=" << BootStageTrace::Hex(faultingInstructionIP)
          << " vector=" << BootStageTrace::Hex(fault.GetVectorOffset())
          << " handler=" << BootStageTrace::Hex(rawHandler)
          << " va=" << BootStageTrace::Hex(faultVa)
          << " iha=" << BootStageTrace::Hex(fault.GetHashAddress())
          << " rr=" << BootStageTrace::Hex(rr)
          << " pta=" << BootStageTrace::Hex(cpu.GetCR(8))
          << " kind=" << static_cast<unsigned>(fault.GetKind())
          << " access=" << static_cast<unsigned>(fault.GetAccessType())
          << " rse=" << (mandatoryRseTransfer ? 1 : 0)
          << " incomplete=" << (incompleteTargetFrame ? 1 : 0)
          << " reason=\"" << fault.what() << '\"';
    BootStageTrace::Event("IA64_TRANSLATION_FAULT", trace.str());
    std::cerr << "[IA64-TRANSLATION-FAULT] " << trace.str() << std::endl;
}

bool IA64ISAPlugin::executeInstruction(IMemory& memory, const InstructionEx& instr, bool ignorePredicate) {
    try {
        CPUState& cpu = state_.getCPUState();
        const uint64_t currentIP = cpu.GetIP();
        const bool instructionTrace = shouldEmitInstructionTrace();
        const bool bootPathTrace = shouldEmitBootPathTrace();
        const bool handoffTraceTargetConfigured = configuredBranchTraceTarget() != 0;
        constexpr std::array<uint8_t, 15> handoffRegisters = {
            1, 12, 13, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39
        };
        const uint8_t destinationRegister = instr.GetDst();
        const bool isHandoffRegister =
            destinationRegister == 1 || destinationRegister == 12 ||
            destinationRegister == 13 ||
            (destinationRegister >= 28 && destinationRegister <= 39);
        const uint64_t destinationValueBefore = isHandoffRegister
            ? cpu.GetGR(destinationRegister) : 0;
        const bool destinationNatBefore = isHandoffRegister
            ? cpu.GetGRNaT(destinationRegister) : false;
        const bool traceRegisterWindowChange = handoffTraceTargetConfigured &&
            (instr.GetType() == InstructionType::ALLOC ||
             instr.GetType() == InstructionType::COVER ||
             instr.GetType() == InstructionType::FLUSHRS ||
             instr.GetType() == InstructionType::LOADRS);
        const bool traceRegisterBankChange = handoffTraceTargetConfigured &&
            (instr.GetType() == InstructionType::RSM ||
             instr.GetType() == InstructionType::SSM ||
             instr.GetType() == InstructionType::MOV_TO_PSR ||
             instr.GetType() == InstructionType::RFI);
        std::array<uint64_t, handoffRegisters.size()> handoffValuesBefore{};
        std::array<bool, handoffRegisters.size()> handoffNatBefore{};
        if (traceRegisterWindowChange || traceRegisterBankChange) {
            for (size_t index = 0; index < handoffRegisters.size(); ++index) {
                handoffValuesBefore[index] = cpu.GetGR(handoffRegisters[index]);
                handoffNatBefore[index] = cpu.GetGRNaT(handoffRegisters[index]);
            }
        }
        const uint64_t tpaInput = instr.GetType() == InstructionType::TPA
            ? cpu.GetGR(instr.GetSrc1()) : 0;
        const bool traceScanLoop =
            bootPathTrace && currentIP >= 0x36D90ULL && currentIP <= 0x36F10ULL;
        static uint64_t scanLoopTraceCount = 0;
        const bool emitScanLoopTrace =
            traceScanLoop && (scanLoopTraceCount < 64 || (scanLoopTraceCount % 256) == 0);
        if (emitScanLoopTrace) {
            logScanLoopState("pre", cpu, state_.currentSlot_, instr);
        }
        if (instructionTrace || bootPathTrace) {
            recordRecentInstruction(cpu.GetIP(), state_.currentSlot_, instr.GetDisassembly());
        }
        const bool traceBootStringPath =
            shouldEmitBootPathTrace() &&
            (currentIP == 0x1DD0ULL ||
             currentIP == 0x1DE0ULL ||
             currentIP == 0x33CA0ULL ||
             currentIP == 0x33CB0ULL ||
             currentIP == 0x34D40ULL ||
             currentIP == 0x34D50ULL ||
             currentIP == 0x34D90ULL);
        if (traceBootStringPath) {
            const uint8_t tracePredicate = cachedInstruction_.GetPredicate();
            const bool traceLivePredicate =
                (tracePredicate == 0) || state_.getCPUState().GetPR(tracePredicate);
            const uint64_t traceBranchTargetValue = cachedInstruction_.HasBranchTarget()
                ? cachedInstruction_.GetBranchTarget()
                : 0;
            const uint64_t traceBranchRegisterValue = isBranchRegisterTargetInstruction(cachedInstruction_.GetType())
                ? state_.getCPUState().GetBR(cachedInstruction_.GetSrc1())
                : 0;
            const bool traceBranchInstruction =
                cachedInstruction_.GetType() == InstructionType::BR_COND ||
                cachedInstruction_.GetType() == InstructionType::BR_CALL ||
                cachedInstruction_.GetType() == InstructionType::BR_RET ||
                cachedInstruction_.GetType() == InstructionType::BR_CLOOP;
            const bool traceBranchWouldTake =
                (cachedInstruction_.GetType() == InstructionType::BR_COND ||
                 cachedInstruction_.GetType() == InstructionType::BR_CALL ||
                 cachedInstruction_.GetType() == InstructionType::BR_RET) ?
                    traceLivePredicate :
                (cachedInstruction_.GetType() == InstructionType::BR_CLOOP ?
                    (traceLivePredicate && state_.getCPUState().GetAR(65) != 0) :
                    false);
            auto appendRegisterTag = [&](std::ostream& trace, uint64_t value) {
                if (value == EFI_LOADED_IMAGE_PROTOCOL_ADDR) {
                    trace << " [LoadedImage]";
                } else if (value == EFI_LOADED_IMAGE_FILE_PATH_ADDR) {
                    trace << " [LoadedImage.FilePath]";
                } else if (value == EFI_LOADED_IMAGE_LOAD_OPTIONS_ADDR) {
                    trace << " [LoadedImage.LoadOptions]";
                } else if (value == EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR) {
                    trace << " [SimpleFileSystem]";
                } else if (value == EFI_ROOT_FILE_PROTOCOL_ADDR) {
                    trace << " [RootFileProtocol]";
                } else if (value == EFI_OPEN_VOLUME_STUB_DESC_ADDR) {
                    trace << " [OpenVolumeDescriptor]";
                }
            };
            std::ostringstream trace;
            trace << "ip=" << BootStageTrace::Hex(currentIP)
                  << " slot=" << state_.currentSlot_
                  << " disasm=\"" << cachedInstruction_.GetDisassembly() << "\""
                  << " pred=p" << static_cast<int>(tracePredicate)
                  << " livePred=" << (traceLivePredicate ? "true" : "false")
                  << " branchInstruction=" << (traceBranchInstruction ? "true" : "false")
                  << " branchWouldTake=" << (traceBranchWouldTake ? "true" : "false")
                  << " branchTargetHint=0x" << BootStageTrace::Hex(traceBranchTargetValue)
                  << " branchRegisterValue=0x" << BootStageTrace::Hex(traceBranchRegisterValue)
                  << " sp=0x" << BootStageTrace::Hex(cpu.GetGR(12))
                  << " r15=0x" << BootStageTrace::Hex(cpu.GetGR(15))
                  << " r1=" << BootStageTrace::Hex(cpu.GetGR(1))
                  << " r8=" << BootStageTrace::Hex(cpu.GetGR(8))
                  << " r32=" << BootStageTrace::Hex(cpu.GetGR(32))
                  << " r33=" << BootStageTrace::Hex(cpu.GetGR(33))
                  << " r34=" << BootStageTrace::Hex(cpu.GetGR(34))
                  << " r35=" << BootStageTrace::Hex(cpu.GetGR(35))
                  << " r18=" << BootStageTrace::Hex(cpu.GetGR(18))
                  << " r20=" << BootStageTrace::Hex(cpu.GetGR(20))
                  << " r36=" << BootStageTrace::Hex(cpu.GetGR(36))
                  << " r37=" << BootStageTrace::Hex(cpu.GetGR(37))
                  << " r38=" << BootStageTrace::Hex(cpu.GetGR(38))
                  << " r39=" << BootStageTrace::Hex(cpu.GetGR(39))
                  << " mem[r32]=" << readHexBytesPreview(memory, cpu.GetGR(32), 32)
                  << " loadedImage=" << describeLoadedImageProtocol(memory, EFI_LOADED_IMAGE_PROTOCOL_ADDR)
                  << " loadOptions=" << readHexBytesPreview(memory, EFI_LOADED_IMAGE_LOAD_OPTIONS_TRACE_ADDR, 16)
                  << " imageBaseBytes=" << readHexBytesPreview(memory, 0x5E000ULL, 0x80)
                  << " r32Tag=";
            appendRegisterTag(trace, cpu.GetGR(32));
            trace << " r33Tag=";
            appendRegisterTag(trace, cpu.GetGR(33));
            trace << " r34Tag=";
            appendRegisterTag(trace, cpu.GetGR(34));
            trace << " r35Tag=";
            appendRegisterTag(trace, cpu.GetGR(35));
            trace << " r36Tag=";
            appendRegisterTag(trace, cpu.GetGR(36));
            trace << " r37Tag=";
            appendRegisterTag(trace, cpu.GetGR(37));
            trace << " r38Tag=";
            appendRegisterTag(trace, cpu.GetGR(38));
            trace << " r39Tag=";
            appendRegisterTag(trace, cpu.GetGR(39));
            std::cout << "[EFI-STRING-TRACE] " << trace.str() << std::endl;
            BootStageTrace::Event("EFI_STRING_TRACE", trace.str());
        }
        static constexpr size_t EFI_POST_SIMPLEFS_OUT_WATCH_SIZE = 0x10;
        const size_t loadSize = loadSizeForInstruction(instr.GetType());
        const uint64_t loadAddress = loadSize != 0 ? cpu.GetGR(instr.GetSrc1()) : 0;
        const size_t storeSize = storeSizeForInstruction(instr.GetType());
        const uint64_t storeAddress = storeSize != 0 ? cpu.GetGR(instr.GetDst()) : 0;
        uint64_t guestRelocationImageBase = 0;
        uint64_t guestRelocationImageSize = 0;
        const auto initialImage = efiLoadedImages_.find(EFI_IMAGE_HANDLE);
        if (initialImage != efiLoadedImages_.end()) {
            guestRelocationImageBase = initialImage->second.imageBase;
            guestRelocationImageSize = initialImage->second.imageSize;
        }
        const uint64_t guestRelocationIP =
            currentIP >= guestRelocationImageBase
                ? currentIP - guestRelocationImageBase : UINT64_MAX;
        const bool guestRelocationStore =
            shouldEmitGuestRelocationTrace() &&
            instr.GetType() == InstructionType::ST8 &&
            storeSize == sizeof(uint64_t) &&
            guestRelocationImageBase != 0 &&
            guestRelocationIP >= 0x36D60ULL &&
            guestRelocationIP <= 0x36F10ULL;
        const bool guestRelocationTargetInImage =
            guestRelocationStore &&
            storeAddress >= guestRelocationImageBase &&
            guestRelocationImageSize >= sizeof(uint64_t) &&
            storeAddress - guestRelocationImageBase <=
                guestRelocationImageSize - sizeof(uint64_t);
        const char* guestRelocationType = "OTHER";
        if (guestRelocationIP == 0x36EA0ULL) {
            guestRelocationType = "REL64LSB";
        } else if (guestRelocationIP == 0x36EB0ULL ||
                   guestRelocationIP == 0x36EE0ULL ||
                   guestRelocationIP == 0x36F00ULL) {
            guestRelocationType = "FPTR64LSB";
        }
        uint64_t guestRelocationOldValue = 0;
        const bool guestRelocationOldValueReadable =
            guestRelocationStore && readGuestU64(memory, storeAddress, guestRelocationOldValue);
        if (loadSize == sizeof(uint64_t) && instr.GetType() == InstructionType::LD8 &&
            ((loadAddress >= EFI_RUNTIME_SERVICES_ADDR + 0x18ULL &&
              loadAddress < EFI_RUNTIME_SERVICES_ADDR + 0x88ULL) ||
             (loadAddress >= EFI_BOOT_SERVICES_ADDR + 0x18ULL &&
              loadAddress < EFI_BOOT_SERVICES_ADDR + 0x180ULL))) {
            lastEfiDescriptorFieldAddress_ = loadAddress;
        }
        const bool emitLegacyEfiAccessTrace = !shouldSuppressVerboseTrace();
        const bool traceBootLocalLoad =
            emitLegacyEfiAccessTrace && loadSize != 0 &&
            rangesOverlap(loadAddress, loadSize, 0x5E000ULL, 0x80ULL);
        const bool traceBootLocalStore =
            emitLegacyEfiAccessTrace && storeSize != 0 &&
            rangesOverlap(storeAddress, storeSize, 0x5E000ULL, 0x80ULL);
        const bool traceEfiHandoffLoad =
            emitLegacyEfiAccessTrace && loadSize != 0 &&
            (rangesOverlap(loadAddress, loadSize, EFI_LOADED_IMAGE_PROTOCOL_ADDR, 0x70ULL) ||
             rangesOverlap(loadAddress, loadSize, EFI_LOADED_IMAGE_FILE_PATH_ADDR, 0x40ULL) ||
             rangesOverlap(loadAddress, loadSize, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 0x10ULL) ||
             rangesOverlap(loadAddress, loadSize, EFI_OPEN_VOLUME_STUB_DESC_ADDR, 0x20ULL) ||
             rangesOverlap(loadAddress, loadSize, EFI_CONFIGURATION_TABLE_ADDR, 48ULL) ||
             rangesOverlap(loadAddress, loadSize, EFI_SAL_SYSTEM_TABLE_ADDR,
                           sal::kSalSystemTableSize) ||
             rangesOverlap(loadAddress, loadSize, EFI_RSDP_ADDR, acpi::kRsdpSizeAcpi2) ||
             rangesOverlap(loadAddress, loadSize, EFI_RSDT_ADDR, acpi::kRsdtSize) ||
             rangesOverlap(loadAddress, loadSize, EFI_XSDT_ADDR, acpi::kXsdtSize) ||
             rangesOverlap(loadAddress, loadSize, EFI_MADT_ADDR, acpi::kMadtSize) ||
             rangesOverlap(loadAddress, loadSize, EFI_FADT_ADDR, acpi::kFadtV3Size) ||
             rangesOverlap(loadAddress, loadSize, EFI_FACS_ADDR, acpi::kFacsSize) ||
             rangesOverlap(loadAddress, loadSize, EFI_DSDT_ADDR, acpi::kDsdtSize));
        const bool traceEfiHandoffStore =
            emitLegacyEfiAccessTrace && storeSize != 0 &&
            (rangesOverlap(storeAddress, storeSize, EFI_LOADED_IMAGE_PROTOCOL_ADDR, 0x70ULL) ||
             rangesOverlap(storeAddress, storeSize, EFI_LOADED_IMAGE_FILE_PATH_ADDR, 0x40ULL) ||
             rangesOverlap(storeAddress, storeSize, EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_ADDR, 0x10ULL) ||
             rangesOverlap(storeAddress, storeSize, EFI_OPEN_VOLUME_STUB_DESC_ADDR, 0x20ULL) ||
             rangesOverlap(storeAddress, storeSize, EFI_CONFIGURATION_TABLE_ADDR, 48ULL) ||
             rangesOverlap(storeAddress, storeSize, EFI_SAL_SYSTEM_TABLE_ADDR,
                           sal::kSalSystemTableSize) ||
             rangesOverlap(storeAddress, storeSize, EFI_RSDP_ADDR, acpi::kRsdpSizeAcpi2) ||
             rangesOverlap(storeAddress, storeSize, EFI_RSDT_ADDR, acpi::kRsdtSize) ||
             rangesOverlap(storeAddress, storeSize, EFI_XSDT_ADDR, acpi::kXsdtSize) ||
             rangesOverlap(storeAddress, storeSize, EFI_MADT_ADDR, acpi::kMadtSize) ||
             rangesOverlap(storeAddress, storeSize, EFI_FADT_ADDR, acpi::kFadtV3Size) ||
             rangesOverlap(storeAddress, storeSize, EFI_FACS_ADDR, acpi::kFacsSize) ||
             rangesOverlap(storeAddress, storeSize, EFI_DSDT_ADDR, acpi::kDsdtSize));
        if (traceBootLocalLoad) {
            logBootLocalAccess("pre-read", cpu, state_.currentSlot_, instr,
                               loadAddress, loadSize, instr.GetDst(),
                               cpu.GetGR(instr.GetDst()), memory);
        }
        if (traceBootLocalStore) {
            logBootLocalAccess("pre-write", cpu, state_.currentSlot_, instr,
                               storeAddress, storeSize, instr.GetSrc1(),
                               cpu.GetGR(instr.GetSrc1()), memory);
        }
        if (traceEfiHandoffLoad) {
            logEfiHandoffAccess("pre-read", cpu, state_.currentSlot_, instr,
                                loadAddress, loadSize, instr.GetDst(),
                                cpu.GetGR(instr.GetDst()), memory);
        }
        if (traceEfiHandoffStore) {
            logEfiHandoffAccess("pre-write", cpu, state_.currentSlot_, instr,
                                storeAddress, storeSize, instr.GetSrc1(),
                                cpu.GetGR(instr.GetSrc1()), memory);
        }
        const bool traceDiagOutRead =
            loadSize != 0 &&
            rangesOverlap(loadAddress, loadSize, 0x1FF93010ULL, 0x10ULL);
        const bool traceDiagSimpleFsRead =
            loadSize != 0 &&
            rangesOverlap(loadAddress, loadSize, 0x1FDB1000ULL, 0x10ULL);
        const bool traceDiagSimpleFsOpenVolumeRead =
            loadSize != 0 &&
            rangesOverlap(loadAddress, loadSize, 0x1FDB1008ULL, 0x8ULL);
        const bool traceDiagOpenVolumeTargetRead =
            loadSize != 0 &&
            rangesOverlap(loadAddress, loadSize, 0x1FDB0CC0ULL, 0x10ULL);
        const bool traceDiagOutStore =
            storeSize != 0 &&
            rangesOverlap(storeAddress, storeSize, 0x1FF93010ULL, 0x10ULL);
        const bool traceDiagSimpleFsStore =
            storeSize != 0 &&
            rangesOverlap(storeAddress, storeSize, 0x1FDB1000ULL, 0x10ULL);
        const bool traceDiagSimpleFsOpenVolumeStore =
            storeSize != 0 &&
            rangesOverlap(storeAddress, storeSize, 0x1FDB1008ULL, 0x8ULL);
        const bool traceDiagOpenVolumeTargetStore =
            storeSize != 0 &&
            rangesOverlap(storeAddress, storeSize, 0x1FDB0CC0ULL, 0x10ULL);
        const bool traceDiagAnyAccess =
            emitLegacyEfiAccessTrace &&
            (traceDiagOutRead || traceDiagSimpleFsRead || traceDiagSimpleFsOpenVolumeRead ||
             traceDiagOpenVolumeTargetRead || traceDiagOutStore || traceDiagSimpleFsStore ||
             traceDiagSimpleFsOpenVolumeStore || traceDiagOpenVolumeTargetStore);
        if (traceDiagAnyAccess) {
            std::cout << "[EFI-BOOT-WATCH] phase=pre"
                      << " ip=0x" << std::hex << cpu.GetIP()
                      << " slot=" << std::dec << state_.currentSlot_
                      << " disasm=\"" << instr.GetDisassembly() << "\""
                      << " kind=" << (loadSize != 0 ? "read" : "write")
                      << " address=0x" << std::hex
                      << (loadSize != 0 ? loadAddress : storeAddress)
                      << " size=0x" << (loadSize != 0 ? loadSize : storeSize)
                      << " reg=r" << std::dec
                      << static_cast<int>(loadSize != 0 ? instr.GetDst() : instr.GetSrc1())
                      << " value=0x" << std::hex
                      << (loadSize != 0 ? cpu.GetGR(instr.GetDst()) : cpu.GetGR(instr.GetSrc1()))
                      << " predicates=" << predicateWindowSummary(cpu)
                      << " r1=0x" << cpu.GetGR(1)
                      << " r8=0x" << cpu.GetGR(8)
                      << " r32-r39=" << generalRegisterWindowSummary(cpu, 32, 8)
                      << " bytes=" << readHexBytesPreview(memory, loadSize != 0 ? loadAddress : storeAddress,
                                                           loadSize != 0 ? loadSize : storeSize)
                      << " outparam=" << readHexBytesPreview(memory, 0x1FF93010ULL, 0x10ULL)
                      << " simpleFs=" << readHexBytesPreview(memory, 0x1FDB1000ULL, 0x10ULL)
                      << " simpleFsOpenVolumeField=" << readHexBytesPreview(memory, 0x1FDB1008ULL, 0x8ULL)
                      << " openVolumeTarget=" << readHexBytesPreview(memory, 0x1FDB0CC0ULL, 0x10ULL)
                      << std::dec << std::endl;
            BootStageTrace::Event("EFI_BOOT_WATCH",
                std::string("phase=pre ip=") + BootStageTrace::Hex(cpu.GetIP()) +
                " slot=" + std::to_string(state_.currentSlot_) +
                " disasm=\"" + instr.GetDisassembly() + "\"" +
                " address=" + BootStageTrace::Hex(loadSize != 0 ? loadAddress : storeAddress) +
                " size=" + BootStageTrace::Hex(static_cast<uint64_t>(loadSize != 0 ? loadSize : storeSize)));
        }
        const bool watchPostSimpleFsOutStore =
            storeSize != 0 &&
            rangesOverlap(storeAddress, storeSize,
                          EFI_POST_SIMPLEFS_OUT_WATCH_ADDR,
                          EFI_POST_SIMPLEFS_OUT_WATCH_SIZE);
        if (watchPostSimpleFsOutStore) {
            std::cout << "[EFI-OUT-WATCH] pre store ip=0x" << std::hex << cpu.GetIP()
                      << " slot=" << std::dec << state_.currentSlot_
                      << " type=\"" << instr.GetDisassembly() << "\""
                      << " target=0x" << std::hex << storeAddress
                      << " size=0x" << storeSize
                      << " baseReg=r" << std::dec << static_cast<int>(instr.GetSrc1())
                      << " dstReg=r" << static_cast<int>(instr.GetDst())
                      << " src2Reg=r" << static_cast<int>(instr.GetSrc2())
                      << std::hex
                      << " r1=0x" << cpu.GetGR(1)
                      << " r12=0x" << cpu.GetGR(12)
                      << " r32=0x" << cpu.GetGR(32)
                      << " r36=0x" << cpu.GetGR(36)
                      << " r37=0x" << cpu.GetGR(37)
                      << " r65=0x" << cpu.GetGR(65)
                      << " r66=0x" << cpu.GetGR(66)
                      << " watchBytes="
                      << readHexBytesPreview(memory, EFI_POST_SIMPLEFS_OUT_WATCH_ADDR,
                                             EFI_POST_SIMPLEFS_OUT_WATCH_SIZE)
                      << " lastEfiCall=\"" << lastEfiCallName_ << "\""
                      << " lastEfiIP=0x" << lastEfiCallIP_
                      << std::dec << std::endl;
        }
        const uint64_t loadedImageSlotCandidate = cpu.GetGR(36);
        uint64_t loadedImageSlotValue = 0;
        const bool postSimpleFsLoadedImageLoad =
            cpu.GetIP() == 0x1D70ULL &&
            state_.currentSlot_ == 0 &&
            instr.GetType() == InstructionType::LD8 &&
            instr.GetDst() == 20 &&
            instr.GetSrc1() == 36 &&
            lastEfiCallName_ == "BootServices.HandleProtocol" &&
            loadedImageSlotCandidate == EFI_POST_SIMPLEFS_OUT_WATCH_ADDR + sizeof(uint64_t) &&
            readGuestU64(memory, loadedImageSlotCandidate, loadedImageSlotValue) &&
            loadedImageSlotValue == 0;
        if (postSimpleFsLoadedImageLoad) {
            loadedImageSlotValue = EFI_LOADED_IMAGE_PROTOCOL_ADDR;
            memory.Write(loadedImageSlotCandidate,
                         reinterpret_cast<const uint8_t*>(&loadedImageSlotValue),
                         sizeof(loadedImageSlotValue));
            std::cout << "[EFI-STUB] restored LoadedImage before post-SimpleFS dereference"
                      << " ip=0x" << std::hex << cpu.GetIP()
                      << " slot=" << std::dec << state_.currentSlot_
                      << " address=0x" << std::hex << loadedImageSlotCandidate
                      << " value=0x" << loadedImageSlotValue
                      << " lastEfiIP=0x" << lastEfiCallIP_
                      << std::dec << std::endl;
            BootStageTrace::Event("EFI_POST_SIMPLEFS_LOADED_IMAGE_RESTORED",
                "ip=" + BootStageTrace::Hex(cpu.GetIP()) +
                " slot=" + std::to_string(state_.currentSlot_) +
                " address=" + BootStageTrace::Hex(loadedImageSlotCandidate) +
                " value=" + BootStageTrace::Hex(loadedImageSlotValue) +
                " lastEfiCall=\"" + lastEfiCallName_ + "\"" +
                " lastEfiIP=" + BootStageTrace::Hex(lastEfiCallIP_));
        }
        if (shouldEmitGpRelativeDataDiag() &&
            pendingRegisterConfigEntryArmed_ &&
            cpu.GetIP() == pendingRegisterConfigEntryTarget_) {
            const uint64_t gp = cpu.GetGR(1);
            const uint64_t computedListHead0 = gp - kRegisterConfigComputedListHead0Delta;
            const uint64_t computedListHead1 = gp - kRegisterConfigComputedListHead1Delta;
            std::ostringstream trace;
            trace << "[REGCFG-ENTRY]"
                  << " entry=0x" << std::hex << cpu.GetIP()
                  << " fromCallsite=0x" << pendingRegisterConfigEntryCallsite_
                  << " r1=0x" << gp
                  << " r32=0x" << cpu.GetGR(32)
                  << " r33=0x" << cpu.GetGR(33)
                  << " r34=0x" << cpu.GetGR(34)
                  << " computedListHead0=0x" << computedListHead0
                  << " computedListHead0Bytes=" << readHexBytesPreviewRaw(memory, computedListHead0, 16)
                  << " expectedListHead0=0x" << kRegisterConfigExpectedListHead0
                  << " expectedListHead0Bytes=" << readHexBytesPreviewRaw(memory, kRegisterConfigExpectedListHead0, 16)
                  << " computedListHead1=0x" << computedListHead1
                  << " computedListHead1Bytes=" << readHexBytesPreviewRaw(memory, computedListHead1, 16)
                  << " expectedListHead1=0x" << kRegisterConfigExpectedListHead1
                  << " expectedListHead1Bytes=" << readHexBytesPreviewRaw(memory, kRegisterConfigExpectedListHead1, 16)
                  << std::dec;
            std::cout << trace.str() << std::endl;
            pendingRegisterConfigEntryArmed_ = false;
            pendingRegisterConfigEntryTarget_ = 0;
            pendingRegisterConfigEntryCallsite_ = 0;
        }
        // The generic InstructionEx executor intentionally treats indirect
        // control registers as storage for decoder/unit tests.  The IA-64
        // plugin must route the live guest's interrupt/timer registers through
        // their architectural side effects instead.
        if (instr.GetType() == InstructionType::MOV_FROM_CR) {
            const uint64_t value = readControlRegister(instr.GetSrc1());
            if (isIA64IrrSelector(instr.GetSrc1()) &&
                !interruptTelemetry_.firstIrrReadSeen) {
                interruptTelemetry_.firstIrrReadSeen = true;
                interruptTelemetry_.firstIrrReadIP = cpu.GetIP();
                interruptTelemetry_.firstIrrReadSlot = state_.currentSlot_;
                interruptTelemetry_.firstIrrReadRawBits = instr.GetRawBits();
                interruptTelemetry_.firstIrrReadSelector = instr.GetSrc1();
                interruptTelemetry_.firstIrrReadDestination =
                    static_cast<uint8_t>(instr.GetDst());
                interruptTelemetry_.firstIrrReadValue = value;
            }
            cpu.SetGR(instr.GetDst(), value);
        } else if (instr.GetType() == InstructionType::MOV_TO_CR) {
            writeControlRegister(instr.GetDst(), cpu.GetGR(instr.GetSrc1()));
        } else {
            instr.Execute(state_.getCPUState(), memory, ignorePredicate);
        }
        static uint64_t timeLoopTraceCount = 0;
        if (shouldEmitIa64TimeLoopTrace() &&
            currentIP >= 0x40391A0ULL && currentIP <= 0x40392B0ULL &&
            timeLoopTraceCount < 192) {
            ++timeLoopTraceCount;
            std::cerr << "[IA64-TIME-LOOP-STATE] index=" << timeLoopTraceCount - 1
                      << " ip=0x" << std::hex << currentIP
                      << " slot=" << std::dec << state_.currentSlot_
                      << " raw=0x" << std::hex << instr.GetRawBits()
                      << " disasm=\"" << instr.GetDisassembly() << '"'
                      << " psr=0x" << cpu.GetPSR()
                      << " cfm=0x" << cpu.GetCFM()
                      << " r1=0x" << cpu.GetGR(1)
                      << " r2=0x" << cpu.GetGR(2)
                      << " r8=0x" << cpu.GetGR(8)
                      << " r9=0x" << cpu.GetGR(9)
                      << " r14=0x" << cpu.GetGR(14)
                      << " r15=0x" << cpu.GetGR(15)
                      << " r16=0x" << cpu.GetGR(16)
                      << " r18=0x" << cpu.GetGR(18)
                      << " r32=0x" << cpu.GetGR(32)
                      << " r33=0x" << cpu.GetGR(33)
                      << " r34=0x" << cpu.GetGR(34)
                      << " r35=0x" << cpu.GetGR(35)
                      << " r36=0x" << cpu.GetGR(36)
                      << " r41=0x" << cpu.GetGR(41)
                      << " r42=0x" << cpu.GetGR(42)
                      << " r43=0x" << cpu.GetGR(43)
                      << " r47=0x" << cpu.GetGR(47)
                      << " r48=0x" << cpu.GetGR(48)
                      << " r49=0x" << cpu.GetGR(49)
                      << " itc=0x" << cpu.GetAR(44)
                      << " itv=0x" << cpu.GetCR(IA64_CR_ITV)
                      << " itm=0x" << cpu.GetCR(IA64_CR_ITM)
                      << std::dec << std::endl;
        }
        if (instructionTrace && instr.GetType() == InstructionType::TPA) {
            std::cout << "[IA64-TPA] ip=0x" << std::hex << currentIP
                      << " va=0x" << tpaInput
                      << " pa=0x" << cpu.GetGR(instr.GetDst())
                      << " rr=0x" << cpu.GetRR((tpaInput >> 61) & 0x7ULL)
                      << " pta=0x" << cpu.GetCR(8)
                      << std::dec << std::endl;
        }
        if (guestRelocationStore) {
            uint64_t guestRelocationNewValue = 0;
            const bool newValueReadable =
                readGuestU64(memory, storeAddress, guestRelocationNewValue);
            std::ostringstream trace;
            trace << "cycle=0x" << std::hex << cpu.GetAR(44)
                  << " ip=0x" << currentIP
                  << " slot=" << std::dec << state_.currentSlot_
                  << " target=0x" << std::hex << storeAddress
                  << " targetRva=0x" << (guestRelocationTargetInImage
                      ? storeAddress - guestRelocationImageBase : UINT64_MAX)
                  << " old=" << (guestRelocationOldValueReadable
                      ? BootStageTrace::Hex(guestRelocationOldValue) : "unreadable")
                  << " new=" << (newValueReadable
                      ? BootStageTrace::Hex(guestRelocationNewValue) : "unreadable")
                  << " type=" << guestRelocationType
                  << " instr=\"" << instr.GetDisassembly() << "\"";
            std::cout << "[IA64-GUEST-RELOC] " << trace.str() << std::endl;
            BootStageTrace::Event("IA64_GUEST_RELOC_WRITE", trace.str());
        }
        if (traceBootLocalLoad) {
            logBootLocalAccess("post-read", state_.getCPUState(), state_.currentSlot_, instr,
                               loadAddress, loadSize, instr.GetDst(),
                               state_.getCPUState().GetGR(instr.GetDst()), memory);
        }
        if (traceBootLocalStore) {
            logBootLocalAccess("post-write", state_.getCPUState(), state_.currentSlot_, instr,
                               storeAddress, storeSize, instr.GetSrc1(),
                               state_.getCPUState().GetGR(instr.GetSrc1()), memory);
        }
        if (traceEfiHandoffLoad) {
            logEfiHandoffAccess("post-read", state_.getCPUState(), state_.currentSlot_, instr,
                                loadAddress, loadSize, instr.GetDst(),
                                state_.getCPUState().GetGR(instr.GetDst()), memory);
        }
        if (traceEfiHandoffStore) {
            logEfiHandoffAccess("post-write", state_.getCPUState(), state_.currentSlot_, instr,
                                storeAddress, storeSize, instr.GetSrc1(),
                                state_.getCPUState().GetGR(instr.GetSrc1()), memory);
        }
        if (traceDiagAnyAccess) {
            const CPUState& postCpu = state_.getCPUState();
            std::cout << "[EFI-BOOT-WATCH] phase=post"
                      << " ip=0x" << std::hex << postCpu.GetIP()
                      << " slot=" << std::dec << state_.currentSlot_
                      << " disasm=\"" << instr.GetDisassembly() << "\""
                      << " kind=" << (loadSize != 0 ? "read" : "write")
                      << " address=0x" << std::hex
                      << (loadSize != 0 ? loadAddress : storeAddress)
                      << " size=0x" << (loadSize != 0 ? loadSize : storeSize)
                      << " reg=r" << std::dec
                      << static_cast<int>(loadSize != 0 ? instr.GetDst() : instr.GetSrc1())
                      << " value=0x" << std::hex
                      << (loadSize != 0 ? postCpu.GetGR(instr.GetDst()) : postCpu.GetGR(instr.GetSrc1()))
                      << " bytes=" << readHexBytesPreview(memory, loadSize != 0 ? loadAddress : storeAddress,
                                                           loadSize != 0 ? loadSize : storeSize)
                      << " outparam=" << readHexBytesPreview(memory, 0x1FF93010ULL, 0x10ULL)
                      << " simpleFs=" << readHexBytesPreview(memory, 0x1FDB1000ULL, 0x10ULL)
                      << " simpleFsOpenVolumeField=" << readHexBytesPreview(memory, 0x1FDB1008ULL, 0x8ULL)
                      << " openVolumeTarget=" << readHexBytesPreview(memory, 0x1FDB0CC0ULL, 0x10ULL)
                      << std::dec << std::endl;
        }
        if (traceScanLoop && emitScanLoopTrace) {
            logScanLoopState("post", state_.getCPUState(), state_.currentSlot_, instr);
            ++scanLoopTraceCount;
        } else if (traceScanLoop) {
            ++scanLoopTraceCount;
        }
        if (handoffTraceTargetConfigured) {
            if (traceRegisterWindowChange || traceRegisterBankChange) {
                for (size_t index = 0; index < handoffRegisters.size(); ++index) {
                    const size_t reg = handoffRegisters[index];
                    const uint64_t valueAfter = cpu.GetGR(reg);
                    const bool natAfter = cpu.GetGRNaT(reg);
                    if (valueAfter != handoffValuesBefore[index] ||
                        natAfter != handoffNatBefore[index]) {
                        recordTrackedRegisterWrite(reg, valueAfter, currentIP,
                                                   state_.currentSlot_,
                                                   instr.GetDisassembly());
                    }
                }
            } else if (isHandoffRegister) {
                const uint64_t destinationValueAfter = cpu.GetGR(destinationRegister);
                const bool destinationNatAfter = cpu.GetGRNaT(destinationRegister);
                if (destinationValueAfter != destinationValueBefore ||
                    destinationNatAfter != destinationNatBefore) {
                    recordTrackedRegisterWrite(destinationRegister,
                                               destinationValueAfter, currentIP,
                                               state_.currentSlot_,
                                               instr.GetDisassembly());
                }
            }
        }
        const bool isTranslationWalkRegister =
            destinationRegister == 16 || destinationRegister == 17 ||
            destinationRegister == 18 || destinationRegister == 19 ||
            destinationRegister == 21 || destinationRegister == 22;
        if ((instructionTrace || bootPathTrace) && isTranslationWalkRegister) {
            recordTrackedRegisterWrite(destinationRegister,
                                       state_.getCPUState().GetGR(destinationRegister),
                                       currentIP, state_.currentSlot_,
                                       instr.GetDisassembly());
        }
        if (watchPostSimpleFsOutStore) {
            std::cout << "[EFI-OUT-WATCH] post store ip=0x" << std::hex << cpu.GetIP()
                      << " slot=" << std::dec << state_.currentSlot_
                      << " type=\"" << instr.GetDisassembly() << "\""
                      << " target=0x" << std::hex << storeAddress
                      << " watchBytes="
                      << readHexBytesPreview(memory, EFI_POST_SIMPLEFS_OUT_WATCH_ADDR,
                                             EFI_POST_SIMPLEFS_OUT_WATCH_SIZE)
                      << std::dec << std::endl;
        }
        if (postSimpleFsTraceActive_ && postSimpleFsTraceBudget_ > 0) {
            --postSimpleFsTraceBudget_;
            if (postSimpleFsTraceBudget_ == 0) {
                postSimpleFsTraceActive_ = false;
            }
        }
        if (instructionTrace && isAdvancedLoadCheckInstruction(instr.GetType())) {
            std::cout << "[ALAT] " << instr.GetDisassembly()
                      << " misses in the zero-entry ALAT" << std::endl;
        }
    } catch (const IA64InstructionFault& fault) {
        enterInstructionFault(fault);
        return true;
    } catch (const IA64TranslationFault& fault) {
        CPUState& cpu = state_.getCPUState();
        const uint64_t interruptedPsr = cpu.GetPSR();
        uint64_t faultingInstructionIP =
            canonicalizeKernelInstructionPointer(cpu.GetIP()) & ~0xFULL;
        const InstructionType faultingType = instr.GetType();
        const bool mandatoryRseTransfer =
            faultingType == InstructionType::ALLOC ||
            faultingType == InstructionType::FLUSHRS ||
            faultingType == InstructionType::LOADRS ||
            faultingType == InstructionType::BR_RET;
        bool incompleteTargetFrame = false;
        uint64_t interruptedPsrForFault =
            (interruptedPsr & ~(3ULL << 41)) |
            ((static_cast<uint64_t>(state_.currentSlot_) & 0x3ULL) << 41);
        if (faultingType == InstructionType::BR_RET) {
            faultingInstructionIP = normalizeBranchEntryIP(
                cpu.GetBR(instr.GetSrc1())) & ~0xFULL;
            interruptedPsrForFault &= ~(3ULL << 41); // br.ret target starts at RI 0
            incompleteTargetFrame = cpu.GetBSPSTORE() > cpu.GetBSP();
        }
        enterTranslationFault(fault, mandatoryRseTransfer,
                              incompleteTargetFrame, faultingInstructionIP,
                              interruptedPsrForFault);
        return true;
    } catch (const std::exception& e) {
        CPUState& cpu = state_.getCPUState();
        const uint64_t ip = cpu.GetIP();
        const uint64_t baseBefore = cpu.GetGR(instr.GetSrc1());
        {
            std::ostringstream ctx;
            ctx << "kind=instruction_execute"
                << " ip=" << BootStageTrace::Hex(ip)
                << " slot=" << state_.currentSlot_
                << " targetAddress=" << BootStageTrace::Hex(baseBefore)
                << " disasm=\"" << instr.GetDisassembly() << "\""
                << " reason=\"" << e.what() << "\" "
                << cpuSummary(cpu);
            BootStageTrace::EventOnce("FIRST_FAULT_TRAP", ctx.str());
            BootStageTrace::EventOnce("FIRST_MEMORY_ACCESS_OUTSIDE_NORMAL_RANGE", ctx.str());
        }

        std::cerr << "Error executing instruction at IP=0x" << std::hex << ip
                  << " Slot=" << std::dec << state_.currentSlot_
                  << " raw=0x" << std::hex << instr.GetRawBits()
                  << " disasm=\"" << instr.GetDisassembly() << "\": "
                  << e.what() << std::dec << "\n";
        ++recoveredLoadStoreCount_;
        std::cerr << "[IA64-MEM-RECOVERY] ip=0x" << std::hex << ip
                  << " type=\"" << instr.GetDisassembly() << "\""
                  << " targetAddress=0x" << baseBefore
                  << " targetRegister=r" << std::dec << static_cast<int>(instr.GetDst())
                  << " gp(r1)=0x" << std::hex << cpu.GetGR(1)
                  << " lastEfiCall=\"" << lastEfiCallName_ << "\""
                  << " lastEfiIP=0x" << lastEfiCallIP_
                  << " lastDescriptor=0x" << lastDescriptorAddress_
                  << " lastDescriptorCode=0x" << lastDescriptorCode_
                  << " lastDescriptorGp=0x" << lastDescriptorGp_
                  << " branchHistory=[";
        for (size_t i = 0; i < lastBranchTargets_.size(); ++i) {
            if (i != 0) {
                std::cerr << ",";
            }
            std::cerr << "0x" << lastBranchTargets_[i];
        }
        std::cerr << "] addressHint=";
        if ((baseBefore & 0x00FF000000000000ULL) != 0 &&
            ((baseBefore & 0xFFFFULL) >= 0x20 || ((baseBefore >> 16) & 0xFFFFULL) >= 0x20)) {
            std::cerr << "looks-like-packed-utf16";
        } else if (baseBefore < cpu.GetGR(1) + 0x100000ULL && baseBefore + 0x100000ULL > cpu.GetGR(1)) {
            std::cerr << "gp-relative-near";
        } else if (baseBefore >= EFI_HANDOFF_REGION_BASE && baseBefore < EFI_HANDOFF_REGION_END) {
            std::cerr << "efi-table-or-pool-relative";
        } else if (baseBefore >= 0x100000ULL && baseBefore < 0x200000ULL) {
            std::cerr << "mirrored-section-relative";
        } else if (baseBefore < memory.GetTotalSize()) {
            std::cerr << "image-or-guest-relative";
        } else {
            std::cerr << "totally-invalid";
        }
        std::cerr << " strictRecovery=" << (IA64_STRICT_RECOVERY ? "on" : "off")
                  << std::dec << "\n";
        dumpRecentFaultContext(cpu, ip, state_.currentSlot_, instr, baseBefore);
        if (IA64_STRICT_RECOVERY) {
            throw;
        }

        if (isLoadInstruction(instr.GetType())) {
            if (ip >= 0x6700 && ip < 0x6840) {
                const uint64_t gp = cpu.GetGR(1);
                const uint64_t r33 = cpu.GetGR(33);
                const int64_t r33MinusGp =
                    static_cast<int64_t>(r33) - static_cast<int64_t>(gp);
                const bool r33InDiagnosticMirror = r33 >= 0x100000ULL && r33 < 0x200000ULL;
                const uint64_t r33MirrorRva = r33InDiagnosticMirror ? r33 - 0x100000ULL : 0;
                std::cerr << "[EFI-MILESTONE] IA-64 function-descriptor data load failed before"
                          << " SimpleFS.OpenVolume/kernel handoff"
                          << " ip=0x" << std::hex << ip
                          << " slot=" << std::dec << state_.currentSlot_
                          << " dst=r" << static_cast<int>(instr.GetDst())
                          << " srcBase=r" << static_cast<int>(instr.GetSrc1())
                          << " baseBefore=0x" << std::hex << baseBefore
                          << " gp(r1)=0x" << gp
                          << " r2=0x" << cpu.GetGR(2)
                          << " r8=0x" << cpu.GetGR(8)
                          << " r14=0x" << cpu.GetGR(14)
                          << " r33=0x" << r33
                          << " r33MinusGp=" << std::dec << r33MinusGp << std::hex
                          << " r35=0x" << cpu.GetGR(35)
                          << " br0=0x" << cpu.GetBR(0)
                          << " br6=0x" << cpu.GetBR(6);
                if (r33InDiagnosticMirror) {
                    std::cerr << " r33MirrorRva=0x" << r33MirrorRva;
                    if (r33MirrorRva >= 0x1000ULL && r33MirrorRva < 0x37110ULL) {
                        std::cerr << " r33MirrorSectionHint=.text";
                    } else if (r33MirrorRva >= 0x38000ULL && r33MirrorRva < 0x38540ULL) {
                        std::cerr << " r33MirrorSectionHint=.sdata";
                    } else if (r33MirrorRva >= 0x39000ULL && r33MirrorRva < 0x56390ULL) {
                        std::cerr << " r33MirrorSectionHint=.data";
                    }
                }
                std::cerr << " r33Bytes=" << readHexBytesPreview(memory, r33, 16);
                std::cerr << ". r14 was loaded from r33 and is now the corrupt descriptor pointer;"
                          << " suspect PE/COFF relocation or GP-relative data placement."
                          << std::dec << "\n";
                throw;
            }
            cpu.SetGR(instr.GetDst(), 0);
            bool sanitizedBase = false;
            if (instr.HasImmediate()) {
                cpu.SetGR(instr.GetSrc1(), static_cast<uint64_t>(static_cast<int64_t>(instr.GetImmediate())));
                sanitizedBase = true;
            } else if (instr.GetSrc2() != 0) {
                cpu.SetGR(instr.GetSrc1(), cpu.GetGR(instr.GetSrc2()));
                sanitizedBase = true;
            } else if (instr.GetSrc1() != instr.GetDst()) {
                cpu.SetGR(instr.GetSrc1(), 0);
                sanitizedBase = true;
            }

            std::cerr << "Recovered failed IA-64 load by zeroing r"
                      << static_cast<int>(instr.GetDst())
                      << (sanitizedBase ? ", sanitizing the base register, and continuing.\n"
                                        : " and continuing.\n");
        } else {
            std::cerr << "Treating as NOP and continuing...\n";
        }
    }
    return false;
}

size_t IA64ISAPlugin::applyRegisterRotation(size_t logicalReg, char regType) const {
    switch (regType) {
        case 'G':  // General register
            if (logicalReg < 32) {
                return logicalReg;
            } else {
                uint8_t rrb = getGRRotationBase();
                size_t rotatingSize = static_cast<size_t>(state_.getCPUState().GetSOR()) * 8;
                if (rotatingSize == 0 || logicalReg >= 32 + rotatingSize) {
                    return logicalReg;
                }
                size_t offset = (logicalReg - 32 + rrb) % rotatingSize;
                return 32 + offset;
            }
            
        case 'F':  // Floating-point register
            if (logicalReg < 32) {
                return logicalReg;
            } else {
                uint8_t rrb = getFRRotationBase();
                size_t rotatingSize = 96;
                size_t offset = (logicalReg - 32 + rrb) % rotatingSize;
                return 32 + offset;
            }
            
        case 'P':  // Predicate register
            if (logicalReg < 16) {
                return logicalReg;
            } else {
                uint8_t rrb = getPRRotationBase();
                size_t rotatingSize = 48;
                size_t offset = (logicalReg - 16 + rrb) % rotatingSize;
                return 16 + offset;
            }
            
        default:
            return logicalReg;
    }
}

bool IA64ISAPlugin::checkPredicate(size_t predicateReg) const {
    if (predicateReg >= NUM_PREDICATE_REGISTERS) {
        throw std::out_of_range("Predicate register out of range");
    }
    
    return state_.getCPUState().GetPR(predicateReg);
}

bool IA64ISAPlugin::servicePendingInterrupt() {
    if (interruptInService_ || !hasPendingInterrupt()) return false;
    if (!areInterruptsEnabled()) {
        ++interruptTelemetry_.blockedByPsr;
        return false;
    }

    const int pendingIndex = findHighestEligibleInterrupt();
    if (pendingIndex < 0) {
        ++interruptTelemetry_.blockedByTpr;
        return false;
    }

    CPUState& cpu = state_.getCPUState();
    const uint8_t vector = state_.pendingInterrupts_[static_cast<size_t>(pendingIndex)];
    // Acceptance/entry does not consume the request.  CR.IRR remains
    // asserted until software reads CR.IVR, which is the architectural
    // destructive operation for this pending vector.
    interruptInService_ = true;
    inServiceVector_ = vector;
    // currentSlot_ is the next instruction to execute. PSR.RI is not kept in
    // sync with this private cursor, so collect it explicitly when entering
    // the interrupt frame. Normal bundle retirement resets the private cursor
    // to slot zero after advancing IP to the next bundle address.
    size_t restartSlot = state_.currentSlot_;
    if (restartSlot >= 3) {
        restartSlot = 0;
        state_.currentSlot_ = 0;
    }
    const uint64_t interruptedPsr =
        (cpu.GetPSR() & ~IA64_PSR_RI_MASK) |
        (static_cast<uint64_t>(restartSlot) << IA64_PSR_RI_SHIFT);
    const uint64_t interruptedIP = cpu.GetIP();
    cpu.SetCR(IA64_CR_IIP, interruptedIP);
    cpu.SetCR(IA64_CR_IPSR, interruptedPsr);
    if ((interruptedPsr & IA64_PSR_IC) != 0) {
        cpu.SetCR(23, cpu.GetCR(23) & ~(1ULL << 63));
    }
    cpu.SetPSR(interruptedPsr & ~(IA64_PSR_I | IA64_PSR_IC |
                                  IA64_PSR_RI_MASK | IA64_PSR_BN_MASK));
    const uint64_t iva = cpu.GetCR(IA64_CR_IVA);
    // External interrupts enter through the architectural external interrupt
    // vector, not the CR.IVR device vector.  Using the device vector here
    // previously jumped into the zero-filled tail of the IVT.  CR.IVA holds
    // the kernel virtual base while this emulator executes the kernel image
    // through its physical load address, so normalize the entry the same way
    // ordinary branch targets are normalized.
    const uint64_t handlerAddress = normalizeKernelEntryIP(
        (iva != 0 ? iva : state_.interruptVectorBase_) +
        ia64IvtEntryOffset(IA64_EXTERNAL_INTERRUPT_VECTOR));
    cpu.SetIP(handlerAddress);
    state_.bundleValid_ = false;
    state_.currentSlot_ = 0;
    ++interruptTelemetry_.interruptEntries;
    ++interruptTelemetry_.deliveredVectorHistogram[vector];
    return true;
}

uint8_t IA64ISAPlugin::getGRRotationBase() const {
    return state_.getCPUState().GetRRB_GR();
}

uint8_t IA64ISAPlugin::getFRRotationBase() const {
    return state_.getCPUState().GetRRB_FR();
}

uint8_t IA64ISAPlugin::getPRRotationBase() const {
    return state_.getCPUState().GetRRB_PR();
}

// ============================================================================
// Factory Functions
// ============================================================================

std::unique_ptr<IISA> createIA64ISA(IDecoder& decoder) {
    return std::make_unique<IA64ISAPlugin>(decoder);
}

std::unique_ptr<IISA> createIA64ISA(IDecoder& decoder,
                                     SyscallDispatcher* syscallDispatcher,
                                     Profiler* profiler) {
    return std::make_unique<IA64ISAPlugin>(decoder, syscallDispatcher, profiler);
}

} // namespace ia64
