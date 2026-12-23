// RISCV-33 shares the qualified launcher observer and adds filesystem evidence.
#if defined(RISCV33_FILESYSTEM_CONSOLE)
#define RISCV32_COMMAND_LAUNCHER 1
#include "riscv_linux_filesystem_observer.h"
#if defined(RISCV34_WRITABLE_FILESYSTEM)
#include "riscv_linux_writable_observer.h"
#endif
#if defined(RISCV35_FILE_METADATA)
#include "riscv_linux_metadata_observer.h"
#endif
#endif
#define main riscvPhase25ImageEntryMain
#include "test_riscv_linux_image_entry.cpp"
#undef main

#include "riscv/riscv_initramfs_contract.h"

#if defined(RISCV32_COMMAND_LAUNCHER)
#define RISCV28_EXECVE 1
#include "riscv_linux_command_launcher_observer.h"
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace {

constexpr uint64_t kInitramfsAddress = 0x81400000ULL;
#if defined(RISCV32_COMMAND_LAUNCHER)
#if defined(RISCV33_FILESYSTEM_CONSOLE)
constexpr uint64_t kRetirementCeiling = 130000000ULL;
#else
constexpr uint64_t kRetirementCeiling = 125000000ULL;
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
constexpr uint64_t kStepCeiling = 140000000ULL;
#else
constexpr uint64_t kStepCeiling = 140000000ULL;
#endif
constexpr uint64_t kChildExitCode = 42;
constexpr uint64_t kSecondChildExitCode = 42;
#if defined(RISCV33_FILESYSTEM_CONSOLE)
#if defined(RISCV35_FILE_METADATA)
constexpr char kPhaseName[] = "RISCV-35";
#elif defined(RISCV34_WRITABLE_FILESYSTEM)
constexpr char kPhaseName[] = "RISCV-34";
#else
constexpr char kPhaseName[] = "RISCV-33";
#endif
#else
constexpr char kPhaseName[] = "RISCV-32";
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
#if defined(RISCV35_FILE_METADATA)
constexpr char kArtifactPrefix[] = "riscv35-";
#elif defined(RISCV34_WRITABLE_FILESYSTEM)
constexpr char kArtifactPrefix[] = "riscv34-";
#else
constexpr char kArtifactPrefix[] = "riscv33-";
#endif
#else
constexpr char kArtifactPrefix[] = "riscv32-";
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
constexpr char kParentMarker[] = "guideXOS RISCV-33: launcher ready\n";
#else
constexpr char kParentMarker[] = "guideXOS RISCV-32: launcher ready\n";
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
constexpr char kPreExecMarker[] = "guideXOS RISCV-33: child before exec\n";
#else
constexpr char kPreExecMarker[] = "guideXOS RISCV-32: child before exec\n";
#endif
constexpr char kExecMarker[] = "guideXOS RISCV-29: first child ELF executed\n";
constexpr char kParentSuccessMarker[] = "child exited: 42\n";
constexpr char kExecPath[] = "/bin/child";
constexpr char kExecArgument[] = "execve-riscv29";
constexpr char kExecEnvironment[] = "GUIDEXOS_RISCV29=present";
#elif defined(RISCV29_REPEAT)
constexpr uint64_t kRetirementCeiling = 120000000ULL;
constexpr uint64_t kStepCeiling = 130000000ULL;
constexpr uint64_t kChildExitCode = 42;
constexpr uint64_t kSecondChildExitCode = 43;
constexpr char kPhaseName[] = "RISCV-29";
constexpr char kArtifactPrefix[] = "riscv29-";
constexpr char kParentMarker[] = "guideXOS RISCV-29: parent initialized\n";
constexpr char kPreExecMarker[] = "guideXOS RISCV-29: first child before exec\n";
constexpr char kSecondPreExecMarker[] =
    "guideXOS RISCV-29: second child before failed exec\n";
constexpr char kExecMarker[] = "guideXOS RISCV-29: first child ELF executed\n";
constexpr char kFirstReapedMarker[] =
    "guideXOS RISCV-29: first child reaped code=42\n";
constexpr char kRecoveryMarker[] =
    "guideXOS RISCV-29: failed execve recovered in original image\n";
constexpr char kSecondReapedMarker[] =
    "guideXOS RISCV-29: second child reaped code=43\n";
constexpr char kBothReapedMarker[] =
    "guideXOS RISCV-29: both children collected\n";
constexpr char kParentSuccessMarker[] =
    "guideXOS RISCV-29: both children collected\n";
constexpr char kExecPath[] = "/bin/child";
constexpr char kExecArgument[] = "execve-riscv29";
constexpr char kExecEnvironment[] = "GUIDEXOS_RISCV29=present";
constexpr char kFailedExecPath[] = "/bin/riscv29-missing";
constexpr char kFailedExecArgument[] = "expect-ENOENT";
constexpr char kFailedExecEnvironment[] = "GUIDEXOS_RISCV29_FAILURE=present";
#elif defined(RISCV28_EXECVE)
constexpr uint64_t kRetirementCeiling = 120000000ULL;
constexpr uint64_t kStepCeiling = 130000000ULL;
constexpr uint64_t kChildExitCode = 42;
constexpr uint64_t kSecondChildExitCode = 0;
constexpr char kPhaseName[] = "RISCV-28";
constexpr char kArtifactPrefix[] = "riscv28-";
constexpr char kParentMarker[] = "guideXOS RISCV-28: parent initialized\n";
constexpr char kPreExecMarker[] = "guideXOS RISCV-28: child before exec\n";
constexpr char kExecMarker[] = "guideXOS RISCV-28: new ELF argv/env ok pid=21\n";
constexpr char kParentSuccessMarker[] =
    "guideXOS RISCV-28: parent reaped status=42\n";
constexpr char kExecPath[] = "/bin/child";
constexpr char kExecArgument[] = "execve-riscv28";
constexpr char kExecEnvironment[] = "GUIDEXOS_RISCV28=present";
#else
constexpr uint64_t kRetirementCeiling = 140000000ULL;
constexpr uint64_t kStepCeiling = 150000000ULL;
constexpr uint64_t kChildExitCode = 37;
constexpr char kPhaseName[] = "RISCV-27";
constexpr char kArtifactPrefix[] = "riscv27-";
constexpr char kParentMarker[] = "guideXOS RISCV-27: parent initialized";
constexpr char kPreExecMarker[] = "guideXOS RISCV-27: child ran";
constexpr char kExecMarker[] = "";
constexpr char kParentSuccessMarker[] =
    "guideXOS RISCV-27: parent reaped status=37";
#endif
constexpr uint64_t kHandlerLifetimeCeiling = 6000000ULL;
constexpr uint64_t kSyscallLifetimeCeiling = 40000000ULL;
constexpr uint64_t kTrapCeiling = 100000ULL;
constexpr uint64_t kSbiCeiling = 100000ULL;
constexpr uint64_t kRepeatedStateCeiling = 200000ULL;
constexpr size_t kRetainedTrapLimit = 512;
constexpr size_t kRetainedSwitchLimit = 512;
constexpr size_t kRetainedKernelEventLimit = 2048;
constexpr size_t kRetainedTlbLimit = 128;
constexpr size_t kPrehistoryLimit = 64;
constexpr uint64_t kParentCowValue = 0x11223344ULL;
constexpr uint64_t kChildCowValue = 0x55667788ULL;

std::string UartConsoleText(std::string_view userText) {
    std::string transmitted;
    transmitted.reserve(userText.size() +
        static_cast<size_t>(std::count(userText.begin(), userText.end(), '\n')));
    for (const char character : userText) {
        if (character == '\n') transmitted.push_back('\r');
        transmitted.push_back(character);
    }
    return transmitted;
}
constexpr uint64_t kExpectedWaitStatus = kChildExitCode << 8;
constexpr char kSerialPath[] = "/dev/ttyS0";

struct SyscallEvent {
    uint64_t number = 0;
    uint64_t ecallPc = 0;
    uint64_t retiredAtEcall = 0;
    uint64_t taskPointer = 0;
    std::array<uint64_t, 6> args{};
    std::string path;
    std::string secondPath;
    std::vector<uint8_t> resultBytes;
    std::string userBuffer;
    uint64_t outputOffset = UINT64_MAX;
    uint64_t outputBytes = 0;
    uint64_t uartBytes = 0;
    uint64_t supervisorHandlerInstructions = 0;
    uint64_t dispatchPc = 0;
    std::string dispatchSymbol;
    uint64_t sretPc = 0;
    uint64_t returnPc = 0;
    uint64_t retiredAtReturn = 0;
    uint64_t returnValue = UINT64_MAX;
    uint64_t returnedTaskPointer = 0;
    bool trapDeliveredToSupervisor = false;
    bool returnedToUser = false;
    bool nonReturning = false;
    bool exitKernelPath = false;
    bool outputObserved = false;
    bool uartProvenanceValid = false;
    std::vector<std::string> argv;
    std::vector<std::string> envp;
    bool argvNullTerminated = false;
    bool envpNullTerminated = false;
    bool returnedToNewImage = false;
    uint64_t callerPid = UINT64_MAX;
    uint64_t callerParentPid = UINT64_MAX;
    uint64_t callerSp = 0;
    uint64_t callerTp = 0;
    uint64_t callerSatp = 0;
    size_t commandReadEventIndex = SIZE_MAX;
};

struct TaskEvidence {
    uint64_t taskPointer = 0;
    uint64_t pid = UINT64_MAX;
    uint64_t parentPid = UINT64_MAX;
    uint64_t firstUserPc = 0;
    uint64_t firstUserRaw = 0;
    uint64_t firstUserA0 = 0;
    uint64_t firstUserSp = 0;
    uint64_t firstUserTp = 0;
    uint64_t firstUserSatp = 0;
    uint64_t firstUserSstatus = 0;
    uint64_t lastUserPc = 0;
    uint64_t userInstructions = 0;
    bool firstUserCaptured = false;
    bool firstUserInstructionCaptured = false;
    bool cloneReturnZero = false;
    bool cloneReturnPositive = false;
    bool retFromForkObserved = false;
    bool forkReturnSretObserved = false;
    bool exitPathObserved = false;
    bool inForkReturnPath = false;
    uint64_t exitEcallPc = 0;
    uint64_t exitCode = UINT64_MAX;
    uint64_t exitPathPc = 0;
    uint64_t userInstructionsAfterExit = 0;
    uint64_t forkReturnHandlerInstructions = 0;
    uint64_t preExecUserInstructions = 0;
    uint64_t postExecUserInstructions = 0;
    uint64_t postExecFirstPc = 0;
    uint64_t postExecFirstRaw = 0;
    uint64_t postExecTaskPointer = 0;
    uint64_t postExecFirstSp = 0;
    uint64_t postExecFirstTp = 0;
    uint64_t postExecFirstSatp = 0;
    uint64_t postExecEntryAttempts = 0;
    uint64_t postExecRootPteAddress = 0;
    uint64_t postExecRootPte = 0;
    uint64_t postExecCodePhysical = 0;
    uint64_t postExecRetryPhysical = 0;
    bool postExecFetchOk = false;
    bool postExecFirstTranslationOk = false;
    bool postExecRetryTranslationCaptured = false;
    bool postExecRetryTranslationOk = false;
    bool postExecRootPteReadable = false;
    bool postExecStackReadable = false;
    std::vector<Sv39WalkLevel> postExecCodeWalk;
    std::vector<Sv39WalkLevel> postExecRetryCodeWalk;
    std::vector<Sv39WalkLevel> postExecStackWalk;
};

struct UserInstructionEvent {
    uint64_t retired = 0;
    uint64_t taskPointer = 0;
    uint64_t pid = UINT64_MAX;
    uint64_t pc = 0;
    uint32_t raw = 0;
    uint64_t sp = 0;
    uint64_t tp = 0;
    uint64_t satp = 0;
    std::string image;
};

struct TaskSwitchEvent {
    uint64_t entryPc = 0;
    uint64_t returnAddress = 0;
    uint64_t retired = 0;
    uint64_t previousTask = 0;
    uint64_t nextTask = 0;
    uint64_t tpBefore = 0;
    uint64_t spBefore = 0;
    uint64_t previousUserPc = 0;
    uint64_t nextPriorUserPc = 0;
    uint64_t tpAfter = 0;
    uint64_t spAfter = 0;
    uint64_t returnPc = 0;
    bool returned = false;
    bool whileParentWait4Active = false;
    bool parentWait4ActiveOnResume = false;
    bool childWasStillAlive = false;
};

struct TrapEvent {
    uint64_t pc = 0;
    uint64_t raw = 0;
    uint64_t retired = 0;
    uint64_t cause = 0;
    uint64_t tval = 0;
    uint64_t sepc = 0;
    uint64_t scause = 0;
    uint64_t sstatus = 0;
    uint64_t satp = 0;
    uint64_t taskPointer = 0;
    uint64_t a0 = 0;
    uint64_t a1 = 0;
    uint64_t a7 = 0;
    PrivilegeMode before = PrivilegeMode::User;
    PrivilegeMode after = PrivilegeMode::Supervisor;
    std::string instruction;
};

struct KernelEvent {
    std::string name;
    uint64_t pc = 0;
    uint64_t retired = 0;
    uint64_t taskPointer = 0;
    uint64_t a0 = 0;
    uint64_t a1 = 0;
    uint64_t a2 = 0;
    uint64_t returnAddress = 0;
};

struct CowFaultEvent {
    uint64_t pc = 0;
    uint64_t raw = 0;
    uint64_t retired = 0;
    uint64_t stval = 0;
    uint64_t taskPointer = 0;
    uint64_t satp = 0;
    uint64_t scause = 0;
    uint64_t sstatus = 0;
    PrivilegeMode origin = PrivilegeMode::User;
};

struct TlbEvent {
    uint64_t pc = 0;
    uint64_t raw = 0;
    uint64_t retired = 0;
    uint64_t taskPointer = 0;
    uint64_t satp = 0;
};

#if defined(RISCV32_COMMAND_LAUNCHER)
struct CommandInputPlan {
    std::string name;
    std::string bytes;
    size_t releaseAfterReadReturns = 0;
    size_t pauseAfterBytes = SIZE_MAX;
};

struct CommandReadExpectation {
    std::string name;
    std::string expectedBuffer;
    std::string expectedResponse;
    std::string parserSymbol;
    uint64_t launchOrdinal = 0;
    size_t inputBatch = 0;
    uint64_t syscallIndex = UINT64_MAX;
    uint64_t ecallPc = 0;
    uint64_t returnPc = 0;
    uint64_t returnValue = UINT64_MAX;
    uint64_t returnedRetired = 0;
    uint64_t parserPc = 0;
    uint64_t parserRetired = 0;
    uint64_t responseSyscallIndex = UINT64_MAX;
    uint64_t responseEcallPc = 0;
    uint64_t responseRetired = 0;
    uint64_t cloneSyscallIndex = UINT64_MAX;
    uint64_t cloneEcallPc = 0;
    uint64_t cloneRetired = 0;
    uint64_t clonePid = UINT64_MAX;
    uint64_t childTaskPointer = 0;
    uint64_t cloneCallsBefore = 0;
    uint64_t cloneCallsAfter = 0;
    std::string actualBuffer;
    std::string actualResponse;
    std::string transmittedResponse;
    bool parserObserved = false;
    bool readDispatchObserved = false;
    bool nttyReadObserved = false;
    bool scheduleObserved = false;
    bool wfiObserved = false;
    bool bufferExact = false;
    bool sentinelUnchanged = false;
    bool responseProvenanceValid = false;
    bool cloneAssociated = false;
    bool noClone = false;
};

struct CommandRxEvent {
    uint64_t sequence = 0;
    size_t batchIndex = 0;
    size_t byteIndex = 0;
    uint8_t byte = 0;
    uint64_t retired = 0;
    uint64_t stepCalls = 0;
    uint64_t pc = 0;
    PrivilegeMode privilege = PrivilegeMode::Machine;
    bool readyBefore = false;
    bool accepted = false;
    bool readyAfter = false;
    bool overrunAfter = false;
    bool plicAssertedAfter = false;
    bool plicPendingAfter = false;
    bool receiverConsumed = false;
    uint64_t consumeRetired = 0;
    uint64_t injectionMmioSequence = 0;
    uint64_t receiveMmioSequence = 0;
};

#if defined(RISCV33_FILESYSTEM_CONSOLE)
constexpr size_t kCommandReads = 10;
constexpr size_t kCommandBytes = 130;
std::vector<CommandInputPlan> MakeCommandInputPlan() {
    return {
        {"help", "help\n", 0, SIZE_MAX},
        {"partial-run", "run\n", 1, 3},
        {"ls", "ls /bin\n", 2, SIZE_MAX},
        {"partial-cat", "cat /etc/motd\n", 3, 3},
        {"unknown", "unknown\n", 4, SIZE_MAX},
        {"second-run", "run\n", 5, SIZE_MAX},
        {"reopen-cat", "cat /etc/motd\n", 6, SIZE_MAX},
        {"overlong", std::string("run") + std::string(61, 'x') + "run\n", 7, SIZE_MAX},
        {"quit", "quit\n", 9, SIZE_MAX},
    };
}
std::vector<CommandReadExpectation> MakeCommandReadExpectations() {
    const std::string overlong = std::string("run") + std::string(61, 'x') + "run\n";
    return {
        {"help", "help\n", "help\nls /bin\ncat /etc/motd\nrun\nquit\n", "riscv32_command_ping", 0, 0},
        {"partial-run", "run\n", "child exited: 42\n", "riscv32_command_run", 1, 1},
        {"ls", "ls /bin\n", "child\n", "riscv33_command_ls", 0, 2},
        {"partial-cat", "cat /etc/motd\n", "guideXOS RISC-V Linux filesystem ready\n", "riscv33_command_cat", 0, 3},
        {"unknown", "unknown\n", "unknown command\n", "riscv32_command_unknown", 0, 4},
        {"second-run", "run\n", "child exited: 42\n", "riscv32_command_run", 2, 5},
        {"reopen-cat", "cat /etc/motd\n", "guideXOS RISC-V Linux filesystem ready\n", "riscv33_command_cat", 0, 6},
        {"overlong-prefix", overlong.substr(0, 64), "", "", 0, 7},
        {"overlong-suffix", overlong.substr(64), "unknown command\n", "riscv32_command_unknown", 0, 7},
        {"quit", "quit\n", "quit acknowledged\n", "riscv32_command_quit", 0, 8},
    };
}
#else
constexpr size_t kCommandReads = 7;
constexpr size_t kCommandBytes = 97;
std::vector<CommandInputPlan> MakeCommandInputPlan() {
    return {
        {"ping", "ping\n", 0, SIZE_MAX},
        {"partial-run", "run\n", 1, 3},
        {"unknown", "unknown\n", 2, SIZE_MAX},
        {"overlong-run-prefix", std::string("run") + std::string(67, 'x') + "\n",
            3, SIZE_MAX},
        {"second-run", "run\n", 5, SIZE_MAX},
        {"quit", "quit\n", 6, SIZE_MAX},
    };
}

std::vector<CommandReadExpectation> MakeCommandReadExpectations() {
    const std::string overlong = std::string("run") + std::string(67, 'x') + "\n";
    return {
        {"ping", "ping\n", "pong\n", "riscv32_command_ping", 0, 0},
        {"partial-run", "run\n", "child exited: 42\n", "riscv32_command_run", 1, 1},
        {"unknown", "unknown\n", "unknown command\n", "riscv32_command_unknown", 0, 2},
        {"overlong-prefix", overlong.substr(0, 64), "", "", 0, 3},
        {"overlong-suffix", overlong.substr(64), "unknown command\n",
            "riscv32_command_unknown", 0, 3},
        {"second-run", "run\n", "child exited: 42\n", "riscv32_command_run", 2, 4},
        {"quit", "quit\n", "quit acknowledged\n", "riscv32_command_quit", 0, 5},
    };
}
#endif
#endif

struct PrehistoryEvent {
    uint64_t pc = 0;
    uint64_t raw = 0;
    uint64_t retired = 0;
    PrivilegeMode privilege = PrivilegeMode::Supervisor;
    StepOutcome outcome = StepOutcome::Ok;
};

uint64_t ProcessSymbol(const LinuxSymbols& symbols, std::string_view name) {
    const auto found = symbols.values.find(std::string(name));
    return found == symbols.values.end() ? 0 : found->second;
}

bool WriteText(const std::filesystem::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    return output.good();
}

std::filesystem::path ArtifactPath(const std::filesystem::path& directory,
                                   std::string_view suffix) {
    return directory / (std::string(kArtifactPrefix) + std::string(suffix));
}

bool ElfInstructionAt(const std::vector<uint8_t>& elf, uint64_t address,
                     uint32_t& instruction) {
    if (elf.size() < 64) return false;
    const uint64_t phoff = Le64(elf, 32);
    const uint16_t phentsize = Le16(elf, 54);
    const uint16_t phnum = Le16(elf, 56);
    if (phentsize < 56 || phoff > elf.size() ||
        static_cast<uint64_t>(phnum) > (elf.size() - phoff) / phentsize)
        return false;
    for (uint16_t index = 0; index < phnum; ++index) {
        const uint64_t header = phoff + static_cast<uint64_t>(index) * phentsize;
        if (Le32(elf, header) != 1 || (Le32(elf, header + 4) & 1U) == 0) continue;
        const uint64_t vaddr = Le64(elf, header + 16);
        const uint64_t filesz = Le64(elf, header + 32);
        if (address < vaddr || address - vaddr > filesz || filesz - (address - vaddr) < 4)
            continue;
        const uint64_t offset = Le64(elf, header + 8) + address - vaddr;
        if (offset > elf.size() || 4 > elf.size() - offset) return false;
        instruction = Le32(elf, offset);
        return true;
    }
    return false;
}

std::vector<RiscvInitramfsPmpRegion> ToInitramfsPmp(
    std::span<const RiscvLinuxPmpRegion> regions) {
    std::vector<RiscvInitramfsPmpRegion> result;
    result.reserve(regions.size());
    for (const auto& item : regions)
        result.push_back({item.lowerBound, item.upperBound,
                          item.config, item.active});
    return result;
}

bool ReadUserBytes(const RV64CPU& cpu, uint64_t address, size_t size,
                   std::vector<uint8_t>& bytes, uint64_t* physical = nullptr) {
    const auto translated = cpu.mmu()->inspectTranslationReadOnly(
        address, size, AccessType::Load, cpu.privilege(), false);
    if (!translated.ok) return false;
    bytes.assign(size, 0);
    if (!cpu.readPhysical(translated.paddr, bytes.data(), bytes.size())) return false;
    if (physical != nullptr) *physical = translated.paddr;
    return true;
}

uint64_t ReadUserU64(const RV64CPU& cpu, uint64_t address, bool& readable,
                     uint64_t* physical = nullptr) {
    std::vector<uint8_t> bytes;
    readable = ReadUserBytes(cpu, address, 8, bytes, physical);
    if (!readable) return 0;
    uint64_t value = 0;
    for (size_t index = 0; index < 8; ++index)
        value |= static_cast<uint64_t>(bytes[index]) << (index * 8U);
    return value;
}

uint64_t ReadUserU32(const RV64CPU& cpu, uint64_t address, bool& readable,
                     uint64_t* physical = nullptr) {
    std::vector<uint8_t> bytes;
    readable = ReadUserBytes(cpu, address, 4, bytes, physical);
    if (!readable) return 0;
    uint32_t value = 0;
    for (size_t index = 0; index < 4; ++index)
        value |= static_cast<uint32_t>(bytes[index]) << (index * 8U);
    return value;
}

struct RootPteAudit {
    uint64_t satp = 0;
    uint64_t rootPpn = 0;
    uint64_t rootTableAddress = 0;
    uint64_t vpn2 = 0;
    uint64_t pteAddress = 0;
    uint64_t pte = 0;
    bool readable = false;
};

std::string ReadUserCString(const RV64CPU& cpu, uint64_t address, size_t limit);

RootPteAudit CaptureRootPteAudit(const RV64CPU& cpu, uint64_t virtualAddress) {
    RootPteAudit audit;
    audit.satp = CsrOrZero(cpu, 0x180);
    audit.rootPpn = audit.satp & kSatpPpnMask;
    audit.rootTableAddress = audit.rootPpn << 12U;
    audit.vpn2 = (virtualAddress >> 30U) & 0x1FFU;
    audit.pteAddress = audit.rootTableAddress + audit.vpn2 * 8U;
    audit.pte = ReadGuestU64(cpu, audit.pteAddress, audit.readable);
    return audit;
}

std::vector<std::string> ReadUserStringVector(const RV64CPU& cpu,
                                              uint64_t arrayAddress,
                                              bool& nullTerminated) {
    std::vector<std::string> values;
    nullTerminated = false;
    for (size_t index = 0; index < 16; ++index) {
        bool readable = false;
        const uint64_t pointer = ReadUserU64(cpu, arrayAddress + index * 8U,
                                             readable);
        if (!readable) return values;
        if (pointer == 0) {
            nullTerminated = true;
            return values;
        }
        values.push_back(ReadUserCString(cpu, pointer, 256));
    }
    return values;
}

bool PageWalkLeafHas(const std::vector<Sv39WalkLevel>& walk, uint64_t flags) {
    if (walk.empty() || !walk.back().readable) return false;
    const uint64_t pte = walk.back().pte;
    return (pte & 1ULL) != 0 && (pte & 0xEULL) != 0 &&
        (pte & flags) == flags;
}

uint64_t ProcessStateFingerprint(const RV64CPU& cpu) {
    uint64_t hash = 1469598103934665603ULL;
    const auto add = [&hash](uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ULL;
    };
    add(cpu.getPC());
    add(static_cast<uint64_t>(cpu.privilege()));
    for (size_t index = 1; index < NUM_GENERAL_REGISTERS; ++index)
        add(cpu.readGR(index));
    for (const uint16_t csr : {uint16_t{0x100}, uint16_t{0x105}, uint16_t{0x141},
                               uint16_t{0x142}, uint16_t{0x143}, uint16_t{0x180},
                               uint16_t{0x300}, uint16_t{0x305}, uint16_t{0x341},
                               uint16_t{0x342}, uint16_t{0x343}})
        add(CsrOrZero(cpu, csr));
    return hash;
}

std::string ReadUserCString(const RV64CPU& cpu, uint64_t address, size_t limit) {
    std::string result;
    for (size_t index = 0; index < limit; ++index) {
        std::vector<uint8_t> byte;
        if (!ReadUserBytes(cpu, address + index, 1, byte)) return {};
        if (byte[0] == 0) return result;
        result.push_back(static_cast<char>(byte[0]));
    }
    return {};
}

uint64_t TaskPid(const std::unordered_map<uint64_t, TaskEvidence>& tasks,
                 uint64_t taskPointer) {
    const auto found = tasks.find(taskPointer);
    return found == tasks.end() ? UINT64_MAX : found->second.pid;
}

std::string WalkJson(const std::vector<Sv39WalkLevel>& walk) {
    std::ostringstream out;
    out << '[';
    for (size_t index = 0; index < walk.size(); ++index) {
        const auto& level = walk[index];
        out << (index == 0 ? "" : ",")
            << "{\"level\":" << level.level
            << ",\"table\":" << JsonQuote(Hex(level.tableAddress))
            << ",\"pteAddress\":" << JsonQuote(Hex(level.pteAddress))
            << ",\"pte\":" << JsonQuote(Hex(level.pte))
            << ",\"readable\":" << (level.readable ? "true" : "false") << '}';
    }
    out << ']';
    return out.str();
}

std::string StringArrayJson(const std::vector<std::string>& values) {
    std::ostringstream out;
    out << '[';
    for (size_t index = 0; index < values.size(); ++index)
        out << (index == 0 ? "" : ",") << JsonQuote(values[index]);
    out << ']';
    return out.str();
}

std::string U64HexArrayJson(const std::vector<uint64_t>& values) {
    std::ostringstream out;
    out << '[';
    for (size_t index = 0; index < values.size(); ++index)
        out << (index == 0 ? "" : ",") << JsonQuote(Hex(values[index]));
    out << ']';
    return out.str();
}

std::string SyscallsJson(const std::vector<SyscallEvent>& calls,
                         const std::unordered_map<uint64_t, TaskEvidence>& tasks) {
    std::ostringstream out;
    out << "{\n  \"schemaVersion\":1,\n  \"syscalls\":[\n";
    for (size_t index = 0; index < calls.size(); ++index) {
        const auto& call = calls[index];
        const auto signedValue = static_cast<int64_t>(call.returnValue);
        out << "    {\"number\":" << call.number
            << ",\"taskPointer\":" << JsonQuote(Hex(call.taskPointer))
            << ",\"pid\":";
        const uint64_t pid =
#if defined(RISCV32_COMMAND_LAUNCHER)
            call.callerPid;
#else
            TaskPid(tasks, call.taskPointer);
#endif
        if (pid == UINT64_MAX) out << "null";
        else out << pid;
        out << ",\"ecallPc\":" << JsonQuote(Hex(call.ecallPc))
            << ",\"retiredAtEcall\":" << call.retiredAtEcall
            << ",\"callerPid\":";
        if (call.callerPid == UINT64_MAX) out << "null";
        else out << call.callerPid;
        out << ",\"callerParentPid\":";
        if (call.callerParentPid == UINT64_MAX) out << "null";
        else out << call.callerParentPid;
        out << ",\"callerSp\":" << JsonQuote(Hex(call.callerSp))
            << ",\"callerTp\":" << JsonQuote(Hex(call.callerTp))
            << ",\"callerSatp\":" << JsonQuote(Hex(call.callerSatp))
            << ",\"arguments\":[";
        for (size_t argument = 0; argument < call.args.size(); ++argument)
            out << (argument == 0 ? "" : ",") << JsonQuote(Hex(call.args[argument]));
        out << "],\"path\":" << JsonQuote(call.path)
            << ",\"userBuffer\":" << JsonQuote(call.userBuffer)
            << ",\"argv\":[";
        for (size_t argument = 0; argument < call.argv.size(); ++argument)
            out << (argument == 0 ? "" : ",") << JsonQuote(call.argv[argument]);
        out << "],\"envp\":[";
        for (size_t variable = 0; variable < call.envp.size(); ++variable)
            out << (variable == 0 ? "" : ",") << JsonQuote(call.envp[variable]);
        out << "],\"argvNullTerminated\":"
            << (call.argvNullTerminated ? "true" : "false")
            << ",\"envpNullTerminated\":"
            << (call.envpNullTerminated ? "true" : "false")
            << ",\"returnedToNewImage\":"
            << (call.returnedToNewImage ? "true" : "false")
            << ",\"trapDeliveredToSupervisor\":"
            << (call.trapDeliveredToSupervisor ? "true" : "false")
            << ",\"dispatchSymbol\":" << JsonQuote(call.dispatchSymbol)
            << ",\"dispatchPc\":" << JsonQuote(Hex(call.dispatchPc))
            << ",\"returnedToUser\":" << (call.returnedToUser ? "true" : "false")
            << ",\"nonReturning\":" << (call.nonReturning ? "true" : "false")
            << ",\"exitKernelPath\":" << (call.exitKernelPath ? "true" : "false")
            << ",\"sretPc\":" << JsonQuote(Hex(call.sretPc))
            << ",\"returnPc\":" << JsonQuote(Hex(call.returnPc))
            << ",\"retiredAtReturn\":" << call.retiredAtReturn
            << ",\"returnValue\":" << JsonQuote(Hex(call.returnValue))
            << ",\"returnSigned\":";
        if (call.returnValue == UINT64_MAX) out << "null";
        else out << signedValue;
        out << ",\"returnedTaskPointer\":" << JsonQuote(Hex(call.returnedTaskPointer))
            << ",\"outputOffset\":";
        if (call.outputOffset == UINT64_MAX) out << "null";
        else out << call.outputOffset;
        out << ",\"outputBytes\":" << call.outputBytes
            << ",\"uartBytes\":" << call.uartBytes
            << ",\"outputObserved\":" << (call.outputObserved ? "true" : "false")
            << ",\"uartProvenanceValid\":"
            << (call.uartProvenanceValid ? "true" : "false") << "}"
            << (index + 1 == calls.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

std::string TrapsJson(const std::vector<TrapEvent>& traps,
                      const std::vector<TrapEvent>& lifecycleTraps) {
    std::ostringstream out;
    out << "{\n  \"schemaVersion\":1,\n  \"retained\":[\n";
    for (size_t index = 0; index < traps.size(); ++index) {
        const auto& trap = traps[index];
        out << "    {\"pc\":" << JsonQuote(Hex(trap.pc))
            << ",\"raw\":" << JsonQuote(Hex(trap.raw))
            << ",\"instruction\":" << JsonQuote(trap.instruction)
            << ",\"retired\":" << trap.retired
            << ",\"cause\":" << JsonQuote(Hex(trap.cause))
            << ",\"tval\":" << JsonQuote(Hex(trap.tval))
            << ",\"sepc\":" << JsonQuote(Hex(trap.sepc))
            << ",\"scause\":" << JsonQuote(Hex(trap.scause))
            << ",\"sstatus\":" << JsonQuote(Hex(trap.sstatus))
            << ",\"satp\":" << JsonQuote(Hex(trap.satp))
            << ",\"taskPointer\":" << JsonQuote(Hex(trap.taskPointer))
            << ",\"a0\":" << JsonQuote(Hex(trap.a0))
            << ",\"a1\":" << JsonQuote(Hex(trap.a1))
            << ",\"a7\":" << JsonQuote(Hex(trap.a7))
            << ",\"before\":" << JsonQuote(PrivilegeModeToString(trap.before))
            << ",\"after\":" << JsonQuote(PrivilegeModeToString(trap.after)) << "}"
            << (index + 1 == traps.size() ? "\n" : ",\n");
    }
    out << "  ],\n  \"lifecycleRetained\":[\n";
    for (size_t index = 0; index < lifecycleTraps.size(); ++index) {
        const auto& trap = lifecycleTraps[index];
        out << "    {\"pc\":" << JsonQuote(Hex(trap.pc))
            << ",\"raw\":" << JsonQuote(Hex(trap.raw))
            << ",\"instruction\":" << JsonQuote(trap.instruction)
            << ",\"retired\":" << trap.retired
            << ",\"cause\":" << JsonQuote(Hex(trap.cause))
            << ",\"tval\":" << JsonQuote(Hex(trap.tval))
            << ",\"sepc\":" << JsonQuote(Hex(trap.sepc))
            << ",\"scause\":" << JsonQuote(Hex(trap.scause))
            << ",\"sstatus\":" << JsonQuote(Hex(trap.sstatus))
            << ",\"satp\":" << JsonQuote(Hex(trap.satp))
            << ",\"taskPointer\":" << JsonQuote(Hex(trap.taskPointer))
            << ",\"a0\":" << JsonQuote(Hex(trap.a0))
            << ",\"a1\":" << JsonQuote(Hex(trap.a1))
            << ",\"a7\":" << JsonQuote(Hex(trap.a7))
            << ",\"before\":" << JsonQuote(PrivilegeModeToString(trap.before))
            << ",\"after\":" << JsonQuote(PrivilegeModeToString(trap.after)) << "}"
            << (index + 1 == lifecycleTraps.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

std::string SwitchesJson(const std::vector<TaskSwitchEvent>& switches,
                         const std::vector<TaskSwitchEvent>& lifecycleSwitches,
                         const std::unordered_map<uint64_t, TaskEvidence>& tasks) {
    std::ostringstream out;
    out << "{\n  \"schemaVersion\":1,\n  \"switches\":[\n";
    for (size_t index = 0; index < switches.size(); ++index) {
        const auto& item = switches[index];
        const uint64_t previousPid = TaskPid(tasks, item.previousTask);
        const uint64_t nextPid = TaskPid(tasks, item.nextTask);
        out << "    {\"entryPc\":" << JsonQuote(Hex(item.entryPc))
            << ",\"returnAddress\":" << JsonQuote(Hex(item.returnAddress))
            << ",\"returnPc\":" << JsonQuote(Hex(item.returnPc))
            << ",\"returned\":" << (item.returned ? "true" : "false")
            << ",\"retired\":" << item.retired
            << ",\"previousTask\":" << JsonQuote(Hex(item.previousTask))
            << ",\"previousPid\":";
        if (previousPid == UINT64_MAX) out << "null";
        else out << previousPid;
        out << ",\"nextTask\":" << JsonQuote(Hex(item.nextTask))
            << ",\"nextPid\":";
        if (nextPid == UINT64_MAX) out << "null";
        else out << nextPid;
        out << ",\"tpBefore\":" << JsonQuote(Hex(item.tpBefore))
            << ",\"tpAfter\":" << JsonQuote(Hex(item.tpAfter))
            << ",\"spBefore\":" << JsonQuote(Hex(item.spBefore))
            << ",\"spAfter\":" << JsonQuote(Hex(item.spAfter))
            << ",\"previousUserPc\":" << JsonQuote(Hex(item.previousUserPc))
            << ",\"nextPriorUserPc\":" << JsonQuote(Hex(item.nextPriorUserPc))
            << ",\"whileParentWait4Active\":"
            << (item.whileParentWait4Active ? "true" : "false")
            << ",\"parentWait4ActiveOnResume\":"
            << (item.parentWait4ActiveOnResume ? "true" : "false")
            << ",\"childWasStillAlive\":"
            << (item.childWasStillAlive ? "true" : "false") << "}"
            << (index + 1 == switches.size() ? "\n" : ",\n");
    }
    out << "  ],\n  \"lifecycleSwitches\":[\n";
    for (size_t index = 0; index < lifecycleSwitches.size(); ++index) {
        const auto& item = lifecycleSwitches[index];
        const uint64_t previousPid = TaskPid(tasks, item.previousTask);
        const uint64_t nextPid = TaskPid(tasks, item.nextTask);
        out << "    {\"entryPc\":" << JsonQuote(Hex(item.entryPc))
            << ",\"returnAddress\":" << JsonQuote(Hex(item.returnAddress))
            << ",\"returnPc\":" << JsonQuote(Hex(item.returnPc))
            << ",\"returned\":" << (item.returned ? "true" : "false")
            << ",\"retired\":" << item.retired
            << ",\"previousTask\":" << JsonQuote(Hex(item.previousTask))
            << ",\"previousPid\":";
        if (previousPid == UINT64_MAX) out << "null";
        else out << previousPid;
        out << ",\"nextTask\":" << JsonQuote(Hex(item.nextTask))
            << ",\"nextPid\":";
        if (nextPid == UINT64_MAX) out << "null";
        else out << nextPid;
        out << ",\"tpBefore\":" << JsonQuote(Hex(item.tpBefore))
            << ",\"tpAfter\":" << JsonQuote(Hex(item.tpAfter))
            << ",\"spBefore\":" << JsonQuote(Hex(item.spBefore))
            << ",\"spAfter\":" << JsonQuote(Hex(item.spAfter))
            << ",\"previousUserPc\":" << JsonQuote(Hex(item.previousUserPc))
            << ",\"nextPriorUserPc\":" << JsonQuote(Hex(item.nextPriorUserPc))
            << ",\"whileParentWait4Active\":"
            << (item.whileParentWait4Active ? "true" : "false")
            << ",\"childWasStillAlive\":"
            << (item.childWasStillAlive ? "true" : "false") << "}"
            << (index + 1 == lifecycleSwitches.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

std::string KernelEventsJson(const std::vector<KernelEvent>& events,
                             const std::vector<KernelEvent>& lifecycleEvents,
                             const std::map<std::string, uint64_t>& counts,
                             const std::unordered_map<uint64_t, TaskEvidence>& tasks) {
    std::ostringstream out;
    out << "{\n  \"schemaVersion\":1,\n  \"counts\":{";
    bool first = true;
    for (const auto& [name, count] : counts) {
        out << (first ? "" : ",") << JsonQuote(name) << ':' << count;
        first = false;
    }
    out << "},\n  \"retained\":[\n";
    for (size_t index = 0; index < events.size(); ++index) {
        const auto& event = events[index];
        const uint64_t pid = TaskPid(tasks, event.taskPointer);
        out << "    {\"name\":" << JsonQuote(event.name)
            << ",\"pc\":" << JsonQuote(Hex(event.pc))
            << ",\"retired\":" << event.retired
            << ",\"taskPointer\":" << JsonQuote(Hex(event.taskPointer))
            << ",\"pid\":";
        if (pid == UINT64_MAX) out << "null";
        else out << pid;
        out << ",\"a0\":" << JsonQuote(Hex(event.a0))
            << ",\"a1\":" << JsonQuote(Hex(event.a1))
            << ",\"a2\":" << JsonQuote(Hex(event.a2))
            << ",\"returnAddress\":" << JsonQuote(Hex(event.returnAddress)) << "}"
            << (index + 1 == events.size() ? "\n" : ",\n");
    }
    out << "  ],\n  \"lifecycleRetained\":[\n";
    for (size_t index = 0; index < lifecycleEvents.size(); ++index) {
        const auto& event = lifecycleEvents[index];
        const uint64_t pid = TaskPid(tasks, event.taskPointer);
        out << "    {\"name\":" << JsonQuote(event.name)
            << ",\"pc\":" << JsonQuote(Hex(event.pc))
            << ",\"retired\":" << event.retired
            << ",\"taskPointer\":" << JsonQuote(Hex(event.taskPointer))
            << ",\"pid\":";
        if (pid == UINT64_MAX) out << "null";
        else out << pid;
        out << ",\"a0\":" << JsonQuote(Hex(event.a0))
            << ",\"a1\":" << JsonQuote(Hex(event.a1))
            << ",\"a2\":" << JsonQuote(Hex(event.a2))
            << ",\"returnAddress\":" << JsonQuote(Hex(event.returnAddress)) << "}"
            << (index + 1 == lifecycleEvents.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

std::string TrapAccountingJson(const riscv_test::TrapAccounting& accounting,
                               uint64_t ordinarySupervisorInstructions,
                               uint64_t supervisorHandlerInstructions,
                               uint64_t largestSupervisorHandlerInstructions,
                               uint64_t cowStoreFaults) {
    const auto& counters = accounting.counters();
    std::ostringstream out;
    out << "{\n  \"schemaVersion\":1,\n  \"stepCalls\":" << counters.stepCalls
        << ",\n  \"nonRetiringTrapTransitions\":" << counters.nonRetiringTrapTransitions
        << ",\n  \"interruptTransitions\":" << counters.interruptTransitions
        << ",\n  \"retired\":{"
        << "\"U\":" << counters.userRetired
        << ",\"S\":" << counters.supervisorRetired
        << ",\"M\":" << counters.machineRetired << "}"
        << ",\n  \"ordinarySupervisorInstructions\":"
        << ordinarySupervisorInstructions
        << ",\n  \"supervisorHandlerInstructions\":"
        << supervisorHandlerInstructions
        << ",\n  \"largestSupervisorHandlerInstructionLifetime\":"
        << largestSupervisorHandlerInstructions
        << ",\n  \"machineHandlerInstructions\":"
        << counters.machineHandlerInstructions
        << ",\n  \"maxNestingDepth\":" << counters.maxNestingDepth
        << ",\n  \"sbiCalls\":" << counters.sbiCalls
        << ",\n  \"sbiEcalls\":" << counters.sbiCalls
        << ",\n  \"machineTimerInterrupts\":" << counters.machineTimerInterrupts
        << ",\n  \"supervisorTimerInterrupts\":" << counters.supervisorTimerInterrupts
        << ",\n  \"externalInterrupts\":" << counters.externalInterrupts
        << ",\n  \"supervisorSynchronousExceptions\":"
        << counters.supervisorSynchronousExceptions
        << ",\n  \"cowStorePageFaults\":" << cowStoreFaults
        << ",\n  \"sretInstructions\":" << counters.sretInstructions
        << ",\n  \"mretInstructions\":" << counters.mretInstructions
        << ",\n  \"droppedEvents\":" << counters.droppedEvents
        << ",\n  \"unmatchedReturns\":" << counters.unmatchedReturns
        << ",\n  \"privilegeMismatches\":" << counters.privilegeMismatches
        << ",\n  \"lifetimesUncertain\":"
        << (accounting.lifetimesUncertain() ? "true" : "false") << "\n}\n";
    return out.str();
}

std::string RunProcessLifecycle(int argc, char** argv) {
    if (argc != 11) {
        std::cerr << "usage: test_riscv_linux_" << (kChildExitCode == 42 ? "execve" : "process_lifecycle")
                  << " fw_jump.bin fw_jump.elf Image manifest.json config vmlinux initramfs.cpio init.elf platform.dtb artifact_dir\n";
        return "usage_error";
    }
    const std::vector<uint8_t> firmware = ReadFile(argv[1]);
    const std::vector<uint8_t> firmwareElf = ReadFile(argv[2]);
    const std::vector<uint8_t> image = ReadFile(argv[3]);
    const std::string linuxManifest = AsString(ReadFile(argv[4]));
    const std::vector<uint8_t> config = ReadFile(argv[5]);
    const std::vector<uint8_t> vmlinux = ReadFile(argv[6]);
    const std::vector<uint8_t> archive = ReadFile(argv[7]);
    const std::vector<uint8_t> independentElf = ReadFile(argv[8]);
    const std::vector<uint8_t> sourceFdt = ReadFile(argv[9]);
    const std::filesystem::path artifactDir(argv[10]);
    std::error_code fsError;
    std::filesystem::create_directories(artifactDir, fsError);
    Expect(!fsError, std::string(kPhaseName) + " evidence directory is available outside the repository");

    const auto fixtureManifestPath = std::filesystem::path(argv[7]).parent_path() /
        "initramfs-manifest.json";
    const std::string fixtureManifest = AsString(ReadFile(fixtureManifestPath.string()));
    const std::string archiveHash = JsonString(fixtureManifest, "archiveSha256");
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    const std::string elfHash = JsonString(fixtureManifest, "parentElfSha256");
#else
    const std::string elfHash = JsonString(fixtureManifest, "sha256");
#endif
    const auto sourceTree = ParseFdt(sourceFdt);
    std::string fdtFailure;
    const bool sourceFdtValid = LinuxValidatePlatformFdt(sourceFdt, false, &fdtFailure);
    const bool simpleBusValid = LinuxFdtString(sourceTree, "/soc", "compatible", "simple-bus");
    const auto kernelSymbols = ParseLinuxVmlinux(vmlinux);
    const auto userSymbols = ParseElfSymbolTable(independentElf);
    const std::string configText = AsString(config);
    const auto hasConfig = [&](std::string_view entry) {
        return configText.find(std::string(entry) + "\n") != std::string::npos;
    };
    Expect(!firmware.empty() && Sha256(firmware) == kFirmwareBinSha256,
           "pinned OpenSBI v1.8.1 firmware binary identity is unchanged");
    Expect(!firmwareElf.empty() && Sha256(firmwareElf) == kFirmwareElfSha256,
           "pinned OpenSBI ELF identity is unchanged");
    Expect(!image.empty() && Sha256(image) ==
               "60CCB1172FFBE4B49CBC4447E7CCB4B705B5D60A9E92D3F10CF02A0D46BBCA2C" &&
           JsonString(linuxManifest, "sourceCommit") ==
               "adc218676eef25575469234709c2d87185ca223a",
           "pinned upstream Linux v6.12 Image and source commit are unchanged");
    Expect(!vmlinux.empty() && Sha256(vmlinux) ==
               "49A047DD85BAC9E8DA49F89907DFDCC845B8C9C564F9D6EB63BA76F68768D093" &&
           !config.empty() && Sha256(config) ==
               "5DFC1DEC7885EA79D1C6CA14262F7FF305D02AC37E74F01EE260CDD7317082AB",
           "pinned vmlinux and kernel configuration identities are unchanged");
    Expect(hasConfig("CONFIG_BLK_DEV_INITRD=y") && hasConfig("CONFIG_BINFMT_ELF=y") &&
           hasConfig("CONFIG_MMU=y") && hasConfig("CONFIG_DEVTMPFS=y") &&
           hasConfig("CONFIG_DEVTMPFS_MOUNT=y") && hasConfig("CONFIG_CLONE_BACKWARDS=y"),
           "pinned kernel enables initramfs, ELF, MMU, devtmpfs, and RISC-V clone ABI");
    Expect(sourceFdtValid && simpleBusValid,
           std::string(kPhaseName) + " FDT preserves validated platform and /soc simple-bus correction: " + fdtFailure);
    Expect(kernelSymbols.valid && archiveHash.size() == 64 &&
           Sha256(independentElf) == Upper(elfHash) &&
           JsonString(fixtureManifest, "phase") == kPhaseName,
           "pinned kernel symbols and independent phase ELF/archive manifest validate");
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    Expect(fixtureManifest.find("\"execvePath\": \"/bin/child\"") != std::string::npos &&
           fixtureManifest.find("\"waitStatus\": 10752") != std::string::npos,
           "fixture manifest selects authentic execve and child exit status 42");
#else
    Expect(fixtureManifest.find("\"sharedAddressSpace\": false") != std::string::npos &&
           fixtureManifest.find("\"childExitCode\": 37") != std::string::npos,
           "fixture manifest selects fork-like clone and child status 37");
#endif

    const uint64_t fdtInitrdStart = LinuxReadRangeCell(
        Property(sourceTree, "/chosen", "linux,initrd-start"), 0);
    const uint64_t fdtInitrdEnd = LinuxReadRangeCell(
        Property(sourceTree, "/chosen", "linux,initrd-end"), 0);
    const bool initrdExact = fdtInitrdStart == kInitramfsAddress &&
        fdtInitrdEnd > fdtInitrdStart && fdtInitrdEnd - fdtInitrdStart == archive.size();
    Expect(initrdExact, "FDT encodes the exact phase initramfs physical range");

    const auto reservations = LinuxExpectedReservations();
    const auto expectedPmp = LinuxExpectedPmpRegions();
    const auto imageOptions = LinuxMakeImageOptions(sourceFdt, sourceTree,
                                                    reservations, expectedPmp);
    const auto imagePlan = planRiscvLinuxImage(image, imageOptions);
    Expect(imagePlan.ok(), "unchanged Linux Image satisfies its strict placement contract");
    const std::vector<RiscvInitramfsRange> protectedRanges{
        {"resident OpenSBI firmware slot", boot_contract::kFirmwareEntry,
         boot_contract::kFirmwareSlotEnd - boot_contract::kFirmwareEntry},
        {"Linux Image effective footprint", boot_contract::kLinuxImageEntry,
         imagePlan.ok() ? imagePlan.plan.effectiveSize : 1},
        {"FDT capacity", boot_contract::kLinuxFdtAddress,
         boot_contract::kLinuxFdtCapacity},
    };
    const auto expectedPmpInitramfs = ToInitramfsPmp(expectedPmp);
    RiscvInitramfsLoadOptions initramfsOptions;
    initramfsOptions.ramBase = boot_contract::kRamBase;
    initramfsOptions.ramSize = boot_contract::kRamSize;
    initramfsOptions.archiveAddress = kInitramfsAddress;
    initramfsOptions.expectedArchiveSha256 = archiveHash;
    initramfsOptions.protectedRanges = protectedRanges;
    initramfsOptions.pmpRegions = expectedPmpInitramfs;
    const auto archivePlan = planRiscvInitramfs(archive, initramfsOptions);
    const auto archiveInit = std::find_if(archivePlan.plan.entries.begin(),
        archivePlan.plan.entries.end(), [](const RiscvNewcEntry& entry) {
            return entry.name == "init";
        });
    const bool archiveElfMatches = archiveInit != archivePlan.plan.entries.end() &&
        archiveInit->data == independentElf;
    const auto archiveChild = std::find_if(archivePlan.plan.entries.begin(),
        archivePlan.plan.entries.end(), [](const RiscvNewcEntry& entry) {
            return entry.name == "bin/child";
        });
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    const auto childSymbols = archiveChild == archivePlan.plan.entries.end()
        ? std::map<std::string, uint64_t>{}
        : ParseElfSymbolTable(archiveChild->data);
    const std::string childElfHash = JsonString(fixtureManifest, "childElfSha256");
    const bool archiveChildMatches = archiveChild != archivePlan.plan.entries.end() &&
        Sha256(archiveChild->data) == Upper(childElfHash) &&
           !childSymbols.empty() && Le64(archiveChild->data, 24) == 0x20000;
    Expect(archivePlan.ok() && archiveElfMatches && archivePlan.plan.elfEntry == 0x10000 &&
           archiveChildMatches,
           "deterministic newc contains distinct static /init and /bin/child RV64 ELFs");
#if defined(RISCV32_COMMAND_LAUNCHER)
    Expect(childSymbols.contains("riscv29_child_exit_ecall") &&
           childSymbols.contains("riscv29_child_argv_validated"),
           "second ELF retains the repeatable RISCV-29 child proof sites");
#elif defined(RISCV29_REPEAT)
    Expect(childSymbols.contains("riscv29_child_exit_ecall"),
           "second ELF exposes its independent child-exit instruction site");
#else
    Expect(childSymbols.contains("riscv28_child_exit_ecall"),
           "second ELF exposes its independent child-exit instruction site");
#endif
#else
    const std::map<std::string, uint64_t> childSymbols{};
    const bool archiveChildMatches = archiveChild == archivePlan.plan.entries.end();
    Expect(archivePlan.ok() && archiveElfMatches && archivePlan.plan.elfEntry == 0x10000,
           "deterministic newc contains the independently built static ELF /init");
#endif
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    const bool lifecycleSymbolsValid =
#if defined(RISCV32_COMMAND_LAUNCHER)
        userSymbols.contains("riscv28_clone_ecall") &&
        userSymbols.contains("riscv28_clone_resume") &&
        userSymbols.contains("riscv28_child_cow_store") &&
        userSymbols.contains("riscv28_child_cow_verify") &&
        userSymbols.contains("riscv28_parent_cow_check") &&
        userSymbols.contains("riscv28_wait4_ecall") &&
        userSymbols.contains("riscv28_wait4_resume") &&
        userSymbols.contains("riscv28_execve_ecall") &&
        userSymbols.contains("riscv32_read_ecall") &&
        userSymbols.contains("riscv32_read_resume") &&
        userSymbols.contains("riscv32_command_ping") &&
        userSymbols.contains("riscv32_command_run") &&
        userSymbols.contains("riscv32_command_unknown") &&
        userSymbols.contains("riscv32_command_quit") &&
        userSymbols.contains("riscv32_clone_second_ecall") &&
        userSymbols.contains("riscv32_clone_second_resume") &&
        userSymbols.contains("riscv32_execve_second_ecall") &&
        userSymbols.contains("riscv32_wait_second_ecall") &&
        userSymbols.contains("riscv32_wait_second_resume") &&
        userSymbols.contains("riscv32_nochild_wait_ecall") &&
        userSymbols.contains("riscv32_first_wait_status_validated") &&
        userSymbols.contains("riscv32_second_wait_status_validated") &&
        userSymbols.contains("command_buffer") &&
        userSymbols.contains("command_buffer_sentinel") &&
        userSymbols.contains("cow_value") && userSymbols.contains("wait_status") &&
        userSymbols.contains("wait_status_second");
#elif defined(RISCV29_REPEAT)
        userSymbols.contains("riscv29_clone_first_ecall") &&
        userSymbols.contains("riscv29_clone_first_resume") &&
        userSymbols.contains("riscv29_clone_second_ecall") &&
        userSymbols.contains("riscv29_clone_second_resume") &&
        userSymbols.contains("riscv29_child_cow_store") &&
        userSymbols.contains("riscv29_child_cow_verify") &&
        userSymbols.contains("riscv29_wait_first_ecall") &&
        userSymbols.contains("riscv29_wait_first_resume") &&
        userSymbols.contains("riscv29_wait_second_ecall") &&
        userSymbols.contains("riscv29_wait_second_resume") &&
        userSymbols.contains("riscv29_execve_success_ecall") &&
        userSymbols.contains("riscv29_execve_failure_ecall") &&
        userSymbols.contains("riscv29_execve_failure_resume") &&
        userSymbols.contains("riscv29_private_sentinel") &&
        userSymbols.contains("riscv29_child_second_exit_ecall") &&
        userSymbols.contains("cow_value") && userSymbols.contains("wait_status_first") &&
        userSymbols.contains("wait_status_second");
#else
        userSymbols.contains("riscv28_clone_ecall") &&
        userSymbols.contains("riscv28_clone_resume") &&
        userSymbols.contains("riscv28_child_cow_store") &&
        userSymbols.contains("riscv28_child_cow_verify") &&
        userSymbols.contains("riscv28_parent_cow_check") &&
        userSymbols.contains("riscv28_wait4_ecall") &&
        userSymbols.contains("riscv28_wait4_resume") &&
        userSymbols.contains("riscv28_execve_ecall") &&
        userSymbols.contains("cow_value") && userSymbols.contains("wait_status");
#endif
    Expect(lifecycleSymbolsValid,
           "parent ELF exposes process, execve, wait, and writable status sites");
#else
    Expect(userSymbols.contains("riscv27_clone_ecall") &&
           userSymbols.contains("riscv27_clone_resume") &&
           userSymbols.contains("riscv27_child_cow_store") &&
           userSymbols.contains("riscv27_child_cow_verify") &&
           userSymbols.contains("riscv27_parent_cow_check") &&
           userSymbols.contains("riscv27_wait4_ecall") &&
           userSymbols.contains("riscv27_wait4_resume") &&
           userSymbols.contains("riscv27_child_exit_ecall") &&
           userSymbols.contains("cow_value") && userSymbols.contains("wait_status"),
           "static ELF exposes the guest instructions and writable COW/status objects");
#endif
    if (g_failures != 0 || !sourceFdtValid || !initrdExact || !imagePlan.ok() ||
        !archivePlan.ok() || !archiveElfMatches || !archiveChildMatches || !kernelSymbols.valid) {
        WriteText(ArtifactPath(artifactDir, "linux-frontier.json"),
            "{\"schemaVersion\":1,\"classification\":\"preflight_failure\"}\n");
        return "preflight_failure";
    }

    WriteText(ArtifactPath(artifactDir, "initramfs-manifest.json"), fixtureManifest);
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    const std::filesystem::path fixtureInputDir =
        std::filesystem::path(argv[7]).parent_path();
    WriteText(ArtifactPath(artifactDir, "parent-elf.json"),
        AsString(ReadFile((fixtureInputDir / "parent-elf.json").string())));
    WriteText(ArtifactPath(artifactDir, "child-elf.json"),
        AsString(ReadFile((fixtureInputDir / "child-elf.json").string())));
#endif
    RV64CPU cpu(PmpMachineProfile::StandardPmp16);
    std::vector<uint8_t> ram(static_cast<size_t>(boot_contract::kRamSize), 0);
    cpu.loadProgram(boot_contract::kRamBase, ram);
    const bool firmwareLoaded = cpu.writePhysical(boot_contract::kFirmwareEntry,
        firmware.data(), firmware.size());
    const bool fdtLoaded = cpu.writePhysical(boot_contract::kLinuxFdtAddress,
        sourceFdt.data(), sourceFdt.size());
    MachineUartMapping uart0Mapping{boot_contract::kDevices[0].start, true};
    MachineUartMapping uart1Mapping{boot_contract::kDevices[1].start, true};
    MachinePlicMapping plicMapping{boot_contract::kDevices[2].start, 96, true};
    MachineTimerMapping timer;
    timer.mtimeAddress = boot_contract::kDevices[3].start;
    timer.mtimecmpAddress = boot_contract::kDevices[4].start;
    const bool devicesConfigured = cpu.configureMachineUart(uart0Mapping) &&
        cpu.configureMachineUart1(uart1Mapping) && cpu.configureMachinePlic(plicMapping) &&
        cpu.configureMachineTimer(timer);
    const auto imageLoad = loadRiscvLinuxImage(image, cpu, imageOptions);
    const auto archiveLoad = loadRiscvInitramfs(archive, cpu, initramfsOptions);
    std::vector<uint8_t> archiveReadback(archive.size(), 0);
    const bool archiveRead = archiveLoad.ok() && cpu.readPhysical(
        archivePlan.plan.address, archiveReadback.data(), archiveReadback.size());
    const bool inputsLoaded = firmwareLoaded && fdtLoaded && devicesConfigured &&
        imageLoad.ok() && archiveLoad.ok() && archiveRead && archiveReadback == archive;
    Expect(inputsLoaded, "pinned firmware, Linux, platform, and archive load without mutation");
    if (!inputsLoaded) return "load_failure";
    Expect(cpu.sbiProvider() == nullptr && cpu.pmpMachineProfile() ==
           PmpMachineProfile::StandardPmp16,
           "Linux uses authentic guest OpenSBI with StandardPmp16 and no host SBI provider");

    cpu.setBreakpointHaltEnabled(false);
    cpu.setPC(boot_contract::kFirmwareEntry);
    cpu.writeGR(10, boot_contract::kLinuxBootHartId);
    cpu.writeGR(11, boot_contract::kLinuxFdtAddress);
    riscv_test::UartTxObserver uartObserver;
    uartObserver.reset(cpu);
    const FirmwareRun firmwareRun = RunOpenSbiToLinux(cpu, &uartObserver);
    const auto handoffFdt = ReadHandoffFdt(cpu);
    const auto handoffTree = ParseFdt(handoffFdt);
    std::string handoffFdtFailure;
    const bool handoffFdtValid = LinuxValidatePlatformFdt(
        handoffFdt, true, &handoffFdtFailure);
    const uint64_t handoffInitrdStart = LinuxReadRangeCell(
        Property(handoffTree, "/chosen", "linux,initrd-start"), 0);
    const uint64_t handoffInitrdEnd = LinuxReadRangeCell(
        Property(handoffTree, "/chosen", "linux,initrd-end"), 0);
    std::vector<std::string> pmpFailures;
    const bool pmpValid = ComparePmp(cpu, pmpFailures);
    Expect(firmwareRun.handoff && firmwareRun.mretCount > 0 &&
           cpu.privilege() == PrivilegeMode::Supervisor &&
           cpu.getPC() == boot_contract::kLinuxImageEntry &&
           cpu.readGR(10) == 0 && cpu.readGR(11) == boot_contract::kLinuxFdtAddress &&
           CsrOrZero(cpu, 0x180) == 0,
           "unchanged OpenSBI performs its authentic MRET into the pinned Linux entry");
    Expect(handoffFdtValid && handoffInitrdStart == kInitramfsAddress &&
           handoffInitrdEnd == kInitramfsAddress + archive.size(),
           "OpenSBI handoff FDT retains exact initrd bounds: " + handoffFdtFailure);
    Expect(pmpValid, "firmware leaves the established PMP policy intact");
    if (!firmwareRun.handoff || !handoffFdtValid || !pmpValid)
        return "firmware_handoff_failure";

    std::map<uint64_t, std::vector<std::string>> namesAtPc;
    const std::vector<std::string> observedSymbols{
        "early_init_dt_scan_nodes", "reserve_initrd_mem", "populate_rootfs",
        "unpack_to_rootfs", "kernel_execve", "start_thread", "do_trap_ecall_u",
        "__riscv_sys_getpid", "__riscv_sys_getppid", "__riscv_sys_openat",
        "__riscv_sys_read", "__riscv_sys_write", "__riscv_sys_sched_yield", "__riscv_sys_clone",
        "__riscv_sys_execve", "do_execve", "bprm_execve", "exec_binprm",
        "load_elf_binary", "begin_new_exec", "elf_map", "setup_arg_pages",
        "__riscv_sys_wait4", "__riscv_sys_exit", "kernel_clone", "copy_process",
        "copy_mm", "dup_mm", "copy_page_range", "ret_from_fork", "schedule",
        "__schedule", "context_switch", "__switch_to", "do_page_fault",
        "handle_mm_fault", "do_wp_page", "flush_tlb_page", "flush_tlb_mm",
        "do_wait", "kernel_wait4", "wait_consider_task", "do_exit",
        "exit_notify", "release_task", "n_tty_read", "n_tty_receive_buf_common",
        "tty_flip_buffer_push",
#if defined(RISCV29_REPEAT)
        "do_execveat_common", "do_open_execat", "filename_lookup",
        "path_lookupat", "lookup_fast", "lookup_slow", "kern_path",
        "getname_flags",
#endif
    };
    std::map<std::string, uint64_t> symbolAddresses;
    for (const auto& name : observedSymbols) {
        const uint64_t address = ProcessSymbol(kernelSymbols, name);
        if (address == 0) continue;
        namesAtPc[address].push_back(name);
        symbolAddresses[name] = address;
    }
    const uint64_t expectedInitrdReservationStart =
        archivePlan.plan.address & ~0xFFFULL;
    const uint64_t expectedInitrdReservationEnd =
        (archivePlan.plan.endExclusive + 0xFFFULL) & ~0xFFFULL;
    const uint64_t expectedInitrdReservationSize =
        expectedInitrdReservationEnd - expectedInitrdReservationStart;
#if defined(RISCV32_COMMAND_LAUNCHER)
    const uint64_t cloneEcallPc = userSymbols.at("riscv28_clone_ecall");
    const uint64_t cloneResumePc = userSymbols.at("riscv28_clone_resume");
    const uint64_t secondCloneEcallPc = userSymbols.at("riscv32_clone_second_ecall");
    const uint64_t secondCloneResumePc = userSymbols.at("riscv32_clone_second_resume");
    const uint64_t childCowStorePc = userSymbols.at("riscv28_child_cow_store");
    const uint64_t childCowVerifyPc = userSymbols.at("riscv28_child_cow_verify");
    const uint64_t parentCowCheckPc = userSymbols.at("riscv28_parent_cow_check");
    const uint64_t wait4EcallPc = userSymbols.at("riscv28_wait4_ecall");
    const uint64_t wait4ResumePc = userSymbols.at("riscv28_wait4_resume");
    const uint64_t secondWait4EcallPc = userSymbols.at("riscv32_wait_second_ecall");
    const uint64_t secondWait4ResumePc = userSymbols.at("riscv32_wait_second_resume");
    const uint64_t execveEcallPc = userSymbols.at("riscv28_execve_ecall");
    const uint64_t secondExecveEcallPc = userSymbols.at("riscv32_execve_second_ecall");
    const uint64_t childImageEntry = Le64(archiveChild->data, 24);
    const uint64_t childArgvValidatedPc = childSymbols.at("riscv29_child_argv_validated");
    const uint64_t childExitEcallPc = childSymbols.at("riscv29_child_exit_ecall");
    const uint64_t secondChildExitEcallPc = childExitEcallPc;
    const uint64_t secondWaitStatusVa = userSymbols.at("wait_status_second");
    const uint64_t noChildWaitEcallPc = userSymbols.at("riscv32_nochild_wait_ecall");
    const uint64_t readEcallPc = userSymbols.at("riscv32_read_ecall");
    const uint64_t readResumePc = userSymbols.at("riscv32_read_resume");
#if defined(RISCV33_FILESYSTEM_CONSOLE)
    const uint64_t fileSentinelVa = userSymbols.at("file_buffer_sentinel");
#endif
    const uint64_t readBufferVa = userSymbols.at("command_buffer");
    const uint64_t readBufferSentinelVa = userSymbols.at("command_buffer_sentinel");
#elif defined(RISCV29_REPEAT)
    const uint64_t cloneEcallPc = userSymbols.at("riscv29_clone_first_ecall");
    const uint64_t cloneResumePc = userSymbols.at("riscv29_clone_first_resume");
    const uint64_t secondCloneEcallPc = userSymbols.at("riscv29_clone_second_ecall");
    const uint64_t secondCloneResumePc = userSymbols.at("riscv29_clone_second_resume");
    const uint64_t childCowStorePc = userSymbols.at("riscv29_child_cow_store");
    const uint64_t childCowVerifyPc = userSymbols.at("riscv29_child_cow_verify");
    const uint64_t parentCowCheckPc = userSymbols.at("riscv29_parent_cow_check");
    const uint64_t wait4EcallPc = userSymbols.at("riscv29_wait_first_ecall");
    const uint64_t wait4ResumePc = userSymbols.at("riscv29_wait_first_resume");
    const uint64_t secondWait4EcallPc = userSymbols.at("riscv29_wait_second_ecall");
    const uint64_t secondWait4ResumePc = userSymbols.at("riscv29_wait_second_resume");
    const uint64_t secondWaitNoChildrenPc = userSymbols.at("riscv29_wait_no_children_ecall");
    const uint64_t execveEcallPc = userSymbols.at("riscv29_execve_success_ecall");
    const uint64_t failedExecveEcallPc = userSymbols.at("riscv29_execve_failure_ecall");
    const uint64_t failedExecveResumePc = userSymbols.at("riscv29_execve_failure_resume");
    const uint64_t recoveryStackStorePc =
        userSymbols.at("riscv29_recovery_stack_store");
    const uint64_t recoveryStackLoadPc = userSymbols.at("riscv29_recovery_stack_load");
    const uint64_t recoveryStackRestorePc =
        userSymbols.at("riscv29_recovery_stack_restore");
    const uint64_t privateSentinelStorePc =
        userSymbols.at("riscv29_private_sentinel_store");
    const uint64_t privateSentinelVerifyPc =
        userSymbols.at("riscv29_private_sentinel_verify");
    const uint64_t childImageEntry = Le64(archiveChild->data, 24);
    const uint64_t childArgvValidatedPc = childSymbols.at("riscv29_child_argv_validated");
    const uint64_t childExitEcallPc = childSymbols.at("riscv29_child_exit_ecall");
    const uint64_t secondChildExitEcallPc =
        userSymbols.at("riscv29_child_second_exit_ecall");
    const uint64_t privateSentinelVa = userSymbols.at("riscv29_private_sentinel");
    const uint64_t firstWaitStatusVa = userSymbols.at("wait_status_first");
    const uint64_t secondWaitStatusVa = userSymbols.at("wait_status_second");
#elif defined(RISCV28_EXECVE)
    const uint64_t cloneEcallPc = userSymbols.at("riscv28_clone_ecall");
    const uint64_t cloneResumePc = userSymbols.at("riscv28_clone_resume");
    const uint64_t childCowStorePc = userSymbols.at("riscv28_child_cow_store");
    const uint64_t childCowVerifyPc = userSymbols.at("riscv28_child_cow_verify");
    const uint64_t parentCowCheckPc = userSymbols.at("riscv28_parent_cow_check");
    const uint64_t wait4EcallPc = userSymbols.at("riscv28_wait4_ecall");
    const uint64_t wait4ResumePc = userSymbols.at("riscv28_wait4_resume");
    const uint64_t execveEcallPc = userSymbols.at("riscv28_execve_ecall");
    const uint64_t childImageEntry = Le64(archiveChild->data, 24);
    const uint64_t childArgvValidatedPc = childSymbols.at("riscv28_child_argv_validated");
    const uint64_t childExitEcallPc = childSymbols.at("riscv28_child_exit_ecall");
#else
    const uint64_t cloneEcallPc = userSymbols.at("riscv27_clone_ecall");
    const uint64_t cloneResumePc = userSymbols.at("riscv27_clone_resume");
    const uint64_t childCowStorePc = userSymbols.at("riscv27_child_cow_store");
    const uint64_t childCowVerifyPc = userSymbols.at("riscv27_child_cow_verify");
    const uint64_t parentCowCheckPc = userSymbols.at("riscv27_parent_cow_check");
    const uint64_t wait4EcallPc = userSymbols.at("riscv27_wait4_ecall");
    const uint64_t wait4ResumePc = userSymbols.at("riscv27_wait4_resume");
    const uint64_t childExitEcallPc = userSymbols.at("riscv27_child_exit_ecall");
#endif
    const uint64_t cowValueVa = userSymbols.at("cow_value");
#if defined(RISCV29_REPEAT)
    const uint64_t waitStatusVa = firstWaitStatusVa;
#else
    const uint64_t waitStatusVa = userSymbols.at("wait_status");
#endif

    std::vector<SyscallEvent> syscalls;
#if defined(RISCV32_COMMAND_LAUNCHER)
    const std::vector<CommandInputPlan> r32InputPlan = MakeCommandInputPlan();
    std::vector<CommandReadExpectation> r32ReadEvents = MakeCommandReadExpectations();
#if defined(RISCV33_FILESYSTEM_CONSOLE)
    const auto expectedMotdEntry = std::find_if(archivePlan.plan.entries.begin(),
        archivePlan.plan.entries.end(), [](const RiscvNewcEntry& e) { return e.name == "etc/motd"; });
    if (expectedMotdEntry != archivePlan.plan.entries.end()) {
        const std::string content(expectedMotdEntry->data.begin(), expectedMotdEntry->data.end());
        r32ReadEvents[3].expectedResponse = content;
        r32ReadEvents[6].expectedResponse = content;
    }
#endif
    std::vector<CommandRxEvent> r32RxEvents;
    size_t r32ReadCallsStarted = 0;
    size_t r32ReadCallsReturned = 0;
    size_t r32ActiveReadEvent = SIZE_MAX;
    size_t r32NextInputBatch = 0;
    size_t r32BatchByteIndex = 0;
    size_t r32InFlightRxEvent = SIZE_MAX;
    size_t r32LastParserReadEvent = SIZE_MAX;
    size_t r32MmioSequence = cpu.machineMmioEventSequence();
    uint64_t r32RxAccepted = 0;
    uint64_t r32RxRejected = 0;
    uint64_t r32RxRegisterReads = 0;
    uint64_t r32PlicClaims = 0;
    uint64_t r32PlicCompletions = 0;
    uint64_t r32SupervisorExternalIrqs = 0;
    uint64_t r32TimerInterrupts = 0;
    uint64_t r32SchedulerEntries = 0;
    uint64_t r32NttyReceiveCalls = 0;
    uint64_t r32TtyFlipBufferPushCalls = 0;
    uint64_t r32CloneCallCount = 0;
    uint64_t r32ReadEcallCount = 0;
    uint64_t r32PlicEvents = 0;
    uint64_t r32ConsoleBytes = 0;
    bool r32WaitingForRead = false;
    bool r32CurrentReadDispatchObserved = false;
    bool r32CurrentNttyReadObserved = false;
    bool r32CurrentScheduleObserved = false;
#if defined(RISCV33_FILESYSTEM_CONSOLE)
    bool r33PartialCatWait = false;
    bool r33PartialCatSafe = false;
    std::vector<riscv33_test::FsEvent> fsEvents;
#endif
    bool r32PartialPrefixWaitObserved = false;
    bool r32PartialPrefixUnprocessed = false;
    bool r32NoChildBeforeCompleteRun = true;
    bool r32NoUnexpectedClones = true;
    bool r32QuitAcknowledged = false;
    uint64_t r32FirstRunInputRetired = 0;
    uint64_t r32FirstRunParserRetired = 0;
    uint64_t r32FirstCloneRetired = 0;
    uint64_t r32SecondRunParserRetired = 0;
    uint64_t r32SecondCloneRetired = 0;
    uint64_t r32SecondWaitStatus = 0;
    bool r32SecondWaitStatusRead = false;
    bool r32FirstStatusBranchObserved = false;
    bool r32SecondStatusBranchObserved = false;
    uint64_t r32FirstStatusBranchRetired = 0;
    uint64_t r32SecondStatusBranchRetired = 0;
    bool r32ParentAliveAfterQuit = false;
#endif
    std::unordered_map<uint64_t, size_t> activeSyscallByTask;
    std::unordered_map<uint64_t, TaskEvidence> tasks;
    std::unordered_map<uint64_t, uint64_t> lastUserPcByTask;
    std::unordered_map<uint64_t, uint64_t> userTrapDepthByTask;
    std::unordered_map<uint64_t, uint64_t> supervisorTrapDepthByTask;
    std::vector<TaskSwitchEvent> switches;
    std::vector<TaskSwitchEvent> lifecycleSwitches;
    std::vector<TrapEvent> traps;
    std::vector<TrapEvent> lifecycleTraps;
    std::vector<KernelEvent> kernelEvents;
    std::vector<KernelEvent> lifecycleKernelEvents;
    std::map<std::string, uint64_t> kernelEventCounts;
    std::vector<CowFaultEvent> cowFaults;
    std::vector<TlbEvent> tlbEvents;
    std::deque<PrehistoryEvent> prehistory;
    std::array<uint64_t, 3> retiredByPrivilege{};
    riscv_test::TrapAccounting accounting;
    uint64_t retired = 0;
    uint64_t stepCalls = 0;
    uint64_t trapEvents = 0;
    uint64_t hostFaults = 0;
    uint64_t cowFaultCount = 0;
    uint64_t sfenceVmaCount = 0;
    uint64_t supervisorHandlerInstructions = 0;
    uint64_t ordinarySupervisorInstructions = 0;
    uint64_t largestSupervisorHandlerInstructions = 0;
    uint64_t cloneTaskPointer = 0;
    uint64_t currentTaskPointer = 0;
    uint64_t parentTaskPointer = 0;
    uint64_t childTaskPointer = 0;
    uint64_t secondChildTaskPointer = 0;
#if defined(RISCV32_COMMAND_LAUNCHER)
    std::vector<TaskEvidence> r32ReapedChildEvidence;
#endif
    uint64_t cloneChildResumeValue = UINT64_MAX;
    uint64_t secondCloneChildResumeValue = UINT64_MAX;
    uint64_t firstUserPc = 0;
    uint64_t firstUserRaw = 0;
    uint64_t firstUserRetired = 0;
    RootPteAudit firstUserRootAudit{};
    uint64_t firstUserTaskPointer = 0;
    uint64_t firstUserPrivilege = UINT64_MAX;
    uint64_t execveCallPc = 0;
    uint64_t execveTaskPointer = 0;
    uint64_t execveChildPidBefore = UINT64_MAX;
    uint64_t execveParentPidBefore = UINT64_MAX;
    uint64_t execveSatpBefore = 0;
    uint64_t execveOldResumePc = 0;
    uint64_t execveOldResumeRaw = 0;
    uint64_t execveOldResumePhysical = 0;
    bool execveOldResumeFetchOk = false;
    uint64_t failedExecveTaskPointer = 0;
    uint64_t failedExecveCallerPid = UINT64_MAX;
    uint64_t failedExecveParentPid = UINT64_MAX;
    uint64_t failedExecveCallerSp = 0;
    uint64_t failedExecveCallerTp = 0;
    uint64_t failedExecveCallerSatp = 0;
    uint64_t failedExecveCallerPc = 0;
    uint64_t failedExecveExpectedResumePc = 0;
    uint64_t failedExecveReturnSp = 0;
    uint64_t failedExecveReturnTp = 0;
    uint64_t failedExecveReturnSatp = 0;
    uint64_t failedExecveReturnValue = UINT64_MAX;
    uint64_t failedExecveReturnPc = 0;
    bool failedExecveReturnedToOriginalTask = false;
    bool failedExecveResumeObserved = false;
    uint64_t failedExecveResumeSp = 0;
    uint64_t failedExecveResumeA0 = UINT64_MAX;
    uint64_t failedExecveResumeRaw = 0;
    uint64_t failedExecveSentinelBefore = 0;
    uint64_t failedExecveSentinelAfter = 0;
    uint64_t failedExecveSentinelBeforePaddr = 0;
    uint64_t failedExecveSentinelAfterPaddr = 0;
    bool failedExecveSentinelBeforeReadable = false;
    bool failedExecveSentinelAfterReadable = false;
    uint64_t postExecArgc = UINT64_MAX;
    uint64_t postExecArgvAddress = 0;
    uint64_t postExecEnvpAddress = 0;
    std::vector<std::string> postExecArgv;
    std::vector<std::string> postExecEnvp;
    std::vector<uint64_t> postExecArgvPointers;
    std::vector<uint64_t> postExecEnvpPointers;
    bool postExecArgvValidatedObserved = false;
    bool postExecArgvNullTerminated = false;
    bool postExecEnvpNullTerminated = false;
#if defined(RISCV32_COMMAND_LAUNCHER)
    uint64_t r32SecondPostExecArgc = UINT64_MAX;
    bool r32SecondPostExecArgvValidated = false;
    bool r32SecondPostExecArgvNullTerminated = false;
    bool r32SecondPostExecEnvpNullTerminated = false;
    std::vector<std::string> r32SecondPostExecArgv;
    std::vector<std::string> r32SecondPostExecEnvp;
#endif
    bool oldImageResumeAfterExec = false;
    std::vector<UserInstructionEvent> userInstructionTrace;
    std::vector<Sv39WalkLevel> firstUserCodeWalk;
    std::vector<Sv39WalkLevel> firstUserStackWalk;
    uint64_t firstUserCodeEntryAttempts = 0;
    uint64_t firstUserTranslationPhysical = 0;
    uint64_t firstUserRetryPhysical = 0;
    bool firstUserTranslationOk = false;
    bool firstUserRetryTranslationCaptured = false;
    bool firstUserRetryTranslationOk = false;
    std::vector<Sv39WalkLevel> firstUserRetryCodeWalk;
    uint64_t initialCowValue = 0;
    uint64_t initialCowPaddr = 0;
    uint64_t childPreCowPaddr = 0;
    uint64_t childPostCowPaddr = 0;
    uint64_t parentPostWaitCowPaddr = 0;
    uint64_t childInitialValue = 0;
    uint64_t childReadbackValue = 0;
    uint64_t parentPostWaitValue = 0;
    uint64_t parentWaitStatus = 0;
    uint64_t parentSecondWaitStatus = 0;
    bool initialCowRead = false;
    bool childPreCowRead = false;
    bool childPostCowRead = false;
    bool parentPostWaitCowRead = false;
    bool waitStatusRead = false;
    bool secondWaitStatusRead = false;
    uint64_t secondParentSentinelInitial = 0;
    uint64_t secondParentSentinelInitialPaddr = 0;
    bool secondParentSentinelInitialReadable = false;
    uint64_t secondParentSentinel = 0;
    uint64_t secondParentSentinelPaddr = 0;
    bool secondParentSentinelReadable = false;
    uint64_t secondChildSentinelBefore = 0;
    uint64_t secondChildSentinelBeforePaddr = 0;
    bool secondChildSentinelBeforeReadable = false;
    bool secondChildSentinelStoreObserved = false;
    uint64_t secondChildSentinelAfter = 0;
    uint64_t secondChildSentinelAfterPaddr = 0;
    bool secondChildSentinelAfterReadable = false;
    bool secondChildSentinelInitiallyWritable = true;
    bool childStoreWriteAllowedBefore = true;
    std::vector<Sv39WalkLevel> childPreCowWalk;
    std::vector<Sv39WalkLevel> childPostCowWalk;
    std::vector<Sv39WalkLevel> parentPostWaitWalk;
    std::map<std::string, uint64_t> milestoneRetired;
    uint64_t linuxInitrdReservationStart = 0;
    uint64_t linuxInitrdReservationSize = 0;
    bool linuxInitrdReservationObserved = false;
    bool initramfsUnpacked = false;
    bool terminalPanic = false;
    bool stoppedOnArchitecturalFault = false;
    uint64_t frontierPc = 0;
    uint32_t frontierRaw = 0;
    std::string frontierInstruction;
    PrivilegeMode frontierPrivilege = cpu.privilege();
    std::string frontier = "retirement_ceiling";
    std::string frontierDetail = std::to_string(kRetirementCeiling / 1000000ULL) +
        " million post-handoff retirement ceiling";
    bool stopped = false;
    bool lifecycleEvidenceChanged = false;
    std::vector<size_t> pendingUartWrites;
    size_t lastObservedUartOutputSize = 0;
    size_t lastPanicScanSize = 0;
    size_t activeSwitchIndex = SIZE_MAX;
    size_t activeLifecycleSwitchIndex = SIZE_MAX;
    uint64_t activeContextSwitchReturnAddress = 0;
    uint64_t activeContextSwitchNextTask = 0;
    size_t repeatedStateCount = 0;
    uint64_t previousFingerprint = 0;
    Decoder decoder;
    const auto modeIndex = [](PrivilegeMode mode) -> size_t {
        return mode == PrivilegeMode::User ? 0U :
            mode == PrivilegeMode::Supervisor ? 1U : 2U;
    };
    while (retired < kRetirementCeiling && stepCalls < kStepCeiling) {
        const uint64_t pc = cpu.getPC();
        const PrivilegeMode before = cpu.privilege();
        const uint64_t architecturalTp = cpu.readGR(4);
        const uint64_t taskPointer = before == PrivilegeMode::User && currentTaskPointer != 0
            ? currentTaskPointer : architecturalTp;
        const uint64_t a0 = cpu.readGR(10);
        const uint64_t a1 = cpu.readGR(11);
        const uint64_t a2 = cpu.readGR(12);
        const uint64_t a3 = cpu.readGR(13);
        const uint64_t a4 = cpu.readGR(14);
        const uint64_t a7 = cpu.readGR(17);
        const uint64_t spBefore = cpu.readGR(2);
        const uint64_t satpBefore = CsrOrZero(cpu, 0x180);
        auto [taskIt, taskInserted] = tasks.try_emplace(taskPointer);
        auto& task = taskIt->second;
        if (taskInserted) task.taskPointer = taskPointer;

        if (before == PrivilegeMode::User) {
#if defined(RISCV32_COMMAND_LAUNCHER)
            if (taskPointer == parentTaskPointer && r32ReadCallsReturned != 0) {
                const size_t eventIndex = r32ReadCallsReturned - 1;
                if (eventIndex < r32ReadEvents.size()) {
                    auto& readEvent = r32ReadEvents[eventIndex];
                    if (readEvent.parserSymbol.size() != 0 &&
                        userSymbols.contains(readEvent.parserSymbol) &&
                        pc == userSymbols.at(readEvent.parserSymbol)) {
                        readEvent.parserPc = pc;
                        readEvent.parserRetired = retired;
                        readEvent.parserObserved = true;
                        readEvent.cloneCallsBefore = r32CloneCallCount;
                        r32LastParserReadEvent = eventIndex;
                        if (readEvent.launchOrdinal == 1)
                            r32FirstRunParserRetired = retired;
                        if (readEvent.launchOrdinal == 2)
                            r32SecondRunParserRetired = retired;
                    }
                    if (pc == userSymbols.at("riscv32_first_wait_status_validated")) {
                        r32FirstStatusBranchObserved = true;
                        r32FirstStatusBranchRetired = retired;
                    }
                    if (pc == userSymbols.at("riscv32_second_wait_status_validated")) {
                        r32SecondStatusBranchObserved = true;
                        r32SecondStatusBranchRetired = retired;
                    }
                }
            }
#endif
            if (!task.firstUserCaptured) {
                task.firstUserCaptured = true;
                task.firstUserPc = pc;
                task.firstUserA0 = a0;
                task.firstUserSp = cpu.readGR(2);
                task.firstUserTp = cpu.readGR(4);
                task.firstUserSatp = CsrOrZero(cpu, 0x180);
                task.firstUserSstatus = CsrOrZero(cpu, 0x100);
                if (firstUserPc == 0) {
                    firstUserPc = pc;
                    firstUserRetired = retired;
                    firstUserTaskPointer = taskPointer;
                    firstUserPrivilege = static_cast<uint64_t>(before);
                    firstUserRootAudit = CaptureRootPteAudit(cpu, pc);
                    firstUserCodeWalk = CapturePageWalk(cpu, pc);
                    const auto firstUserTranslation = cpu.mmu()->inspectTranslationReadOnly(
                        pc, 4, AccessType::Fetch, before, false);
                    firstUserTranslationOk = firstUserTranslation.ok;
                    firstUserTranslationPhysical = firstUserTranslation.ok
                        ? firstUserTranslation.paddr : 0;
                    if (task.firstUserSp >= 8)
                        firstUserStackWalk = CapturePageWalk(cpu, task.firstUserSp - 8);
                }
                if (pc == cloneResumePc && a0 == 0) {
                    childTaskPointer = taskPointer;
                    cloneChildResumeValue = a0;
                    task.cloneReturnZero = true;
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (!r32ReadEvents.empty() &&
                        r32ReadEvents[1].cloneAssociated)
                        r32ReadEvents[1].childTaskPointer = taskPointer;
#endif
                }
#if defined(RISCV29_REPEAT)
                if (pc == secondCloneResumePc && a0 == 0) {
                    secondChildTaskPointer = taskPointer;
                    secondCloneChildResumeValue = a0;
                    task.cloneReturnZero = true;
                }
#endif
#if defined(RISCV32_COMMAND_LAUNCHER)
                if (pc == secondCloneResumePc && a0 == 0) {
                    secondChildTaskPointer = taskPointer;
                    secondCloneChildResumeValue = a0;
                    task.cloneReturnZero = true;
                    if (r32ReadEvents.size() > 5 &&
                        r32ReadEvents[5].cloneAssociated)
                        r32ReadEvents[5].childTaskPointer = taskPointer;
                }
#endif
            }
            if (pc == cloneResumePc && a0 > 0) {
                cloneTaskPointer = taskPointer;
                parentTaskPointer = taskPointer;
                task.cloneReturnPositive = true;
            }
#if defined(RISCV29_REPEAT)
            if (pc == secondCloneResumePc && a0 > 0) {
                cloneTaskPointer = taskPointer;
                parentTaskPointer = taskPointer;
                task.cloneReturnPositive = true;
            }
            if (taskPointer == parentTaskPointer && pc == secondCloneEcallPc) {
                secondParentSentinelInitial = ReadUserU32(cpu, privateSentinelVa,
                    secondParentSentinelInitialReadable,
                    &secondParentSentinelInitialPaddr);
            }
            if (taskPointer == secondChildTaskPointer && pc == privateSentinelStorePc &&
                !secondChildSentinelStoreObserved) {
                secondChildSentinelBefore = ReadUserU32(cpu, privateSentinelVa,
                    secondChildSentinelBeforeReadable, &secondChildSentinelBeforePaddr);
                secondChildSentinelInitiallyWritable =
                    cpu.translateStore(privateSentinelVa, 4).ok;
                secondChildSentinelStoreObserved = true;
            }
            if (taskPointer == secondChildTaskPointer && pc == privateSentinelVerifyPc) {
                secondChildSentinelAfter = ReadUserU32(cpu, privateSentinelVa,
                    secondChildSentinelAfterReadable, &secondChildSentinelAfterPaddr);
            }
            if (taskPointer == secondChildTaskPointer && pc == failedExecveEcallPc) {
                failedExecveTaskPointer = taskPointer;
                failedExecveCallerPid = TaskPid(tasks, taskPointer);
                failedExecveParentPid = task.parentPid;
                failedExecveCallerSp = spBefore;
                failedExecveCallerTp = architecturalTp;
                failedExecveCallerSatp = satpBefore;
                failedExecveCallerPc = pc;
                failedExecveExpectedResumePc = pc + 4U;
                failedExecveSentinelBefore = ReadUserU32(cpu, privateSentinelVa,
                    failedExecveSentinelBeforeReadable, &failedExecveSentinelBeforePaddr);
            }
            if (taskPointer == secondChildTaskPointer && pc == failedExecveResumePc) {
                failedExecveResumeObserved = true;
                failedExecveResumeSp = spBefore;
                failedExecveResumeA0 = a0;
                failedExecveSentinelAfter = ReadUserU32(cpu, privateSentinelVa,
                    failedExecveSentinelAfterReadable, &failedExecveSentinelAfterPaddr);
                uint32_t resumeRaw = 0;
                if (ElfInstructionAt(independentElf, pc, resumeRaw))
                    failedExecveResumeRaw = resumeRaw;
                lifecycleEvidenceChanged = true;
            }
            if (taskPointer == parentTaskPointer && pc == secondWait4ResumePc) {
                parentSecondWaitStatus = ReadUserU32(cpu, secondWaitStatusVa,
                                                      secondWaitStatusRead);
                secondParentSentinel = ReadUserU32(cpu, privateSentinelVa,
                    secondParentSentinelReadable, &secondParentSentinelPaddr);
                lifecycleEvidenceChanged = true;
            }
#endif
#if defined(RISCV32_COMMAND_LAUNCHER)
            if (taskPointer == parentTaskPointer && pc == secondWait4ResumePc) {
                parentSecondWaitStatus = ReadUserU32(cpu, secondWaitStatusVa,
                                                      secondWaitStatusRead);
                r32SecondWaitStatus = parentSecondWaitStatus;
                r32SecondWaitStatusRead = secondWaitStatusRead;
            }
            if (pc == cloneEcallPc && r32FirstCloneRetired == 0) {
                r32FirstCloneRetired = retired;
                r32NoChildBeforeCompleteRun = r32FirstRunInputRetired != 0 &&
                    r32FirstRunParserRetired > r32FirstRunInputRetired &&
                    childTaskPointer == 0 && secondChildTaskPointer == 0 &&
                    r32CloneCallCount == 0;
            }
            if (pc == secondCloneEcallPc && r32SecondCloneRetired == 0)
                r32SecondCloneRetired = retired;
#endif
#if defined(RISCV32_COMMAND_LAUNCHER)
            if (pc == secondCloneResumePc && a0 > 0) {
                cloneTaskPointer = taskPointer;
                parentTaskPointer = taskPointer;
                task.cloneReturnPositive = true;
            }
#endif
            if (taskPointer == firstUserTaskPointer && firstUserPc != 0 &&
                pc == firstUserPc) {
                if (firstUserCodeEntryAttempts > 0 &&
                    !firstUserRetryTranslationCaptured) {
                    const auto retryTranslation = cpu.mmu()->inspectTranslationReadOnly(
                        pc, 4, AccessType::Fetch, before, false);
                    firstUserRetryTranslationCaptured = true;
                    firstUserRetryTranslationOk = retryTranslation.ok;
                    firstUserRetryPhysical = retryTranslation.ok
                        ? retryTranslation.paddr : 0;
                    firstUserRetryCodeWalk = CapturePageWalk(cpu, pc);
                }
                ++firstUserCodeEntryAttempts;
            }
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
            if (taskPointer == childTaskPointer && pc == childImageEntry &&
                task.postExecFirstPc == 0) {
                task.postExecFirstPc = pc;
                task.postExecTaskPointer = taskPointer;
                task.postExecFirstSp = cpu.readGR(2);
                task.postExecFirstTp = cpu.readGR(4);
                task.postExecFirstSatp = CsrOrZero(cpu, 0x180);
                const auto firstTranslation = cpu.mmu()->inspectTranslationReadOnly(
                    pc, 4, AccessType::Fetch, before, false);
                task.postExecFirstTranslationOk = firstTranslation.ok;
                task.postExecCodePhysical = firstTranslation.ok
                    ? firstTranslation.paddr : 0;
                const RootPteAudit rootAudit = CaptureRootPteAudit(cpu, pc);
                task.postExecRootPteAddress = rootAudit.pteAddress;
                task.postExecRootPte = rootAudit.pte;
                task.postExecRootPteReadable = rootAudit.readable;
                task.postExecCodeWalk = CapturePageWalk(cpu, pc);
                if (task.postExecFirstSp != 0)
                    task.postExecStackWalk = CapturePageWalk(cpu,
                                                             task.postExecFirstSp);
            }
#if defined(RISCV32_COMMAND_LAUNCHER)
            if (taskPointer == secondChildTaskPointer &&
                secondChildTaskPointer != childTaskPointer && pc == childImageEntry &&
                task.postExecFirstPc == 0) {
                task.postExecFirstPc = pc;
                task.postExecTaskPointer = taskPointer;
                task.postExecFirstSp = cpu.readGR(2);
                task.postExecFirstTp = cpu.readGR(4);
                task.postExecFirstSatp = CsrOrZero(cpu, 0x180);
                const auto translation = cpu.mmu()->inspectTranslationReadOnly(
                    pc, 4, AccessType::Fetch, before, false);
                task.postExecFirstTranslationOk = translation.ok;
                task.postExecCodePhysical = translation.ok ? translation.paddr : 0;
                task.postExecCodeWalk = CapturePageWalk(cpu, pc);
                const RootPteAudit rootAudit = CaptureRootPteAudit(cpu, pc);
                task.postExecRootPteAddress = rootAudit.pteAddress;
                task.postExecRootPte = rootAudit.pte;
                task.postExecRootPteReadable = rootAudit.readable;
                if (task.postExecFirstSp != 0)
                    task.postExecStackWalk = CapturePageWalk(cpu, task.postExecFirstSp);
            }
#endif
            if (taskPointer == childTaskPointer && pc == childImageEntry &&
                task.postExecFirstPc != 0) {
                if (task.postExecEntryAttempts > 0 &&
                    !task.postExecRetryTranslationCaptured) {
                    const auto retryTranslation = cpu.mmu()->inspectTranslationReadOnly(
                        pc, 4, AccessType::Fetch, before, false);
                    task.postExecRetryTranslationCaptured = true;
                    task.postExecRetryTranslationOk = retryTranslation.ok;
                    task.postExecRetryPhysical = retryTranslation.ok
                        ? retryTranslation.paddr : 0;
                    task.postExecRetryCodeWalk = CapturePageWalk(cpu, pc);
                }
                ++task.postExecEntryAttempts;
            }
            if (taskPointer == secondChildTaskPointer &&
                secondChildTaskPointer != childTaskPointer &&
                task.postExecFirstPc != 0 &&
                pc == childImageEntry) {
                if (task.postExecEntryAttempts > 0 &&
                    !task.postExecRetryTranslationCaptured) {
                    const auto retryTranslation = cpu.mmu()->inspectTranslationReadOnly(
                        pc, 4, AccessType::Fetch, before, false);
                    task.postExecRetryTranslationCaptured = true;
                    task.postExecRetryTranslationOk = retryTranslation.ok;
                    task.postExecRetryPhysical = retryTranslation.ok
                        ? retryTranslation.paddr : 0;
                    task.postExecRetryCodeWalk = CapturePageWalk(cpu, pc);
                }
                ++task.postExecEntryAttempts;
            }
            if (taskPointer == childTaskPointer && pc == childArgvValidatedPc &&
                postExecArgv.empty()) {
                postExecArgvValidatedObserved = true;
                bool argcReadable = false;
                postExecArgc = ReadUserU64(cpu, task.postExecFirstSp,
                                           argcReadable);
                const bool argvAddressReadable = task.postExecFirstSp <= UINT64_MAX - 8U;
                postExecArgvAddress = task.postExecFirstSp + 8U;
                if (argcReadable && argvAddressReadable &&
                    postExecArgc <= 8 && postExecArgc <= UINT64_MAX / 8U - 2U &&
                    task.postExecFirstSp <= UINT64_MAX - (postExecArgc + 2U) * 8U) {
                    postExecArgv = ReadUserStringVector(cpu, postExecArgvAddress,
                                                        postExecArgvNullTerminated);
                    postExecEnvpAddress = task.postExecFirstSp +
                        (postExecArgc + 2U) * 8U;
                    postExecEnvp = ReadUserStringVector(cpu, postExecEnvpAddress,
                                                        postExecEnvpNullTerminated);
                    postExecArgvPointers.clear();
                    postExecEnvpPointers.clear();
                    for (uint64_t index = 0; index <= postExecArgc; ++index) {
                        bool readable = false;
                        const uint64_t pointer = ReadUserU64(cpu,
                            postExecArgvAddress + index * 8U, readable);
                        if (!readable) break;
                        postExecArgvPointers.push_back(pointer);
                        if (pointer == 0) break;
                    }
                    for (size_t index = 0; index < 16; ++index) {
                        bool readable = false;
                        const uint64_t pointer = ReadUserU64(cpu,
                            postExecEnvpAddress + index * 8U, readable);
                        if (!readable) break;
                        postExecEnvpPointers.push_back(pointer);
                        if (pointer == 0) break;
                    }
                    task.postExecStackReadable = postExecArgvNullTerminated &&
                        postExecEnvpNullTerminated;
                }
            }
            if (taskPointer == childTaskPointer && task.postExecFirstPc != 0 &&
                pc == execveOldResumePc)
                oldImageResumeAfterExec = true;
#if defined(RISCV32_COMMAND_LAUNCHER)
            if (taskPointer == secondChildTaskPointer &&
                task.postExecFirstPc != 0 && pc == childArgvValidatedPc &&
                !r32SecondPostExecArgvValidated) {
                r32SecondPostExecArgvValidated = true;
                bool argcReadable = false;
                r32SecondPostExecArgc = ReadUserU64(cpu, task.postExecFirstSp,
                                                    argcReadable);
                if (argcReadable && r32SecondPostExecArgc <= 8 &&
                    task.postExecFirstSp <= UINT64_MAX -
                        (r32SecondPostExecArgc + 2U) * 8U) {
                    const uint64_t argvAddress = task.postExecFirstSp + 8U;
                    const uint64_t envpAddress = task.postExecFirstSp +
                        (r32SecondPostExecArgc + 2U) * 8U;
                    r32SecondPostExecArgv = ReadUserStringVector(cpu, argvAddress,
                        r32SecondPostExecArgvNullTerminated);
                    r32SecondPostExecEnvp = ReadUserStringVector(cpu, envpAddress,
                        r32SecondPostExecEnvpNullTerminated);
                    task.postExecStackReadable = r32SecondPostExecArgvNullTerminated &&
                        r32SecondPostExecEnvpNullTerminated;
                }
            }
#endif
#endif
            if (pc == cloneEcallPc) {
                bool readable = false;
                initialCowValue = ReadUserU64(cpu, cowValueVa, readable,
                                              &initialCowPaddr);
                initialCowRead = readable;
            }
            if (pc == childCowStorePc && taskPointer == childTaskPointer) {
                childInitialValue = ReadUserU64(cpu, cowValueVa, childPreCowRead,
                                                &childPreCowPaddr);
                childStoreWriteAllowedBefore = cpu.translateStore(cowValueVa, 8).ok;
                childPreCowWalk = CapturePageWalk(cpu, cowValueVa);
            }
            if (pc == childCowVerifyPc && taskPointer == childTaskPointer) {
                childReadbackValue = ReadUserU64(cpu, cowValueVa, childPostCowRead,
                                                 &childPostCowPaddr);
                childPostCowWalk = CapturePageWalk(cpu, cowValueVa);
            }
            if (pc == parentCowCheckPc && taskPointer == parentTaskPointer) {
                parentPostWaitValue = ReadUserU64(cpu, cowValueVa,
                    parentPostWaitCowRead, &parentPostWaitCowPaddr);
                parentPostWaitWalk = CapturePageWalk(cpu, cowValueVa);
                lifecycleEvidenceChanged = true;
            }
            if (pc == wait4ResumePc && taskPointer == parentTaskPointer) {
                parentWaitStatus = ReadUserU32(cpu, waitStatusVa, waitStatusRead);
                lifecycleEvidenceChanged = true;
            }
            lastUserPcByTask[taskPointer] = pc;
            task.lastUserPc = pc;
        }

        if (before == PrivilegeMode::Supervisor) {
            const uint64_t reservePc = ProcessSymbol(kernelSymbols, "memblock_reserve");
            if (pc == reservePc && a0 == expectedInitrdReservationStart &&
                a1 == expectedInitrdReservationSize) {
                linuxInitrdReservationObserved = true;
                linuxInitrdReservationStart = a0;
                linuxInitrdReservationSize = a1;
            }
            const auto names = namesAtPc.find(pc);
            if (names != namesAtPc.end()) {
                for (const auto& name : names->second) {
                    ++kernelEventCounts[name];
                    if (milestoneRetired.emplace(name, retired).second &&
                        (name == "populate_rootfs" || name == "unpack_to_rootfs"))
                        initramfsUnpacked = true;
                    if (name == "start_thread" && currentTaskPointer == 0) {
                        currentTaskPointer = taskPointer;
                        if (parentTaskPointer == 0) parentTaskPointer = taskPointer;
                    }
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (name == "n_tty_receive_buf_common") ++r32NttyReceiveCalls;
                    if (name == "tty_flip_buffer_push") ++r32TtyFlipBufferPushCalls;
                    if (name == "schedule" || name == "__schedule")
                        ++r32SchedulerEntries;
                    if (r32ActiveReadEvent < r32ReadEvents.size() &&
                        activeSyscallByTask.contains(taskPointer)) {
                        const auto& activeCall =
                            syscalls[activeSyscallByTask.at(taskPointer)];
                        if (taskPointer == parentTaskPointer && activeCall.number == 63 &&
                            !activeCall.returnedToUser) {
                            auto& readEvent = r32ReadEvents[r32ActiveReadEvent];
                            if (name == "__riscv_sys_read") {
                                readEvent.readDispatchObserved = true;
                                r32CurrentReadDispatchObserved = true;
                            } else if (name == "n_tty_read") {
                                readEvent.nttyReadObserved = true;
                                r32CurrentNttyReadObserved = true;
                            } else if (name == "schedule" || name == "__schedule") {
                                readEvent.scheduleObserved = true;
                                r32CurrentScheduleObserved = true;
                            }
                        }
                    }
#endif
                    if (kernelEvents.size() < kRetainedKernelEventLimit)
                        kernelEvents.push_back({name, pc, retired, taskPointer,
                            a0, a1, a2, cpu.readGR(1)});
                    const bool lifecycleKernelEvent = name == "start_thread" ||
                        name == "__riscv_sys_execve" || name == "do_execve" ||
                        name == "bprm_execve" || name == "exec_binprm" ||
                        name == "load_elf_binary" || name == "begin_new_exec" ||
                        name == "elf_map" || name == "setup_arg_pages" ||
                        name == "__riscv_sys_clone" || name == "kernel_clone" ||
                        name == "copy_process" || name == "copy_page_range" ||
                        name == "ret_from_fork" || name == "__riscv_sys_wait4" ||
                        name == "do_wait" || name == "do_page_fault" ||
                        name == "handle_mm_fault" || name == "filemap_fault" ||
                        name == "__riscv_sys_exit" ||
                        name == "do_exit" || name == "release_task";
#if defined(RISCV29_REPEAT)
                    const bool missingExecLookupEvent = name == "do_execveat_common" ||
                        name == "do_open_execat" || name == "lookup_fast" ||
                        name == "lookup_slow" || name == "kern_path" ||
                        name == "getname_flags";
#else
                    constexpr bool missingExecLookupEvent = false;
#endif
                    if ((lifecycleKernelEvent || missingExecLookupEvent) &&
                        lifecycleKernelEvents.size() < 512)
                        lifecycleKernelEvents.push_back({name, pc, retired, taskPointer,
                            a0, a1, a2, cpu.readGR(1)});
                    if ((name == "__riscv_sys_clone" || name == "__riscv_sys_execve" ||
                         name == "__riscv_sys_wait4" ||
                         name == "__riscv_sys_write" || name == "__riscv_sys_getpid" ||
                         name == "__riscv_sys_getppid" || name == "__riscv_sys_exit" ||
                         name == "__riscv_sys_sched_yield") &&
                        activeSyscallByTask.contains(taskPointer)) {
                        auto& call = syscalls[activeSyscallByTask.at(taskPointer)];
                        if (call.dispatchPc == 0) {
                            call.dispatchPc = pc;
                            call.dispatchSymbol = name;
                            lifecycleEvidenceChanged = true;
                        }
                    }
                    if (name == "copy_process" &&
                        activeSyscallByTask.contains(taskPointer)) {
                        const auto& call = syscalls[activeSyscallByTask.at(taskPointer)];
                        if (call.number == 220) cloneTaskPointer = taskPointer;
                    }
                    if (name == "ret_from_fork" && cloneTaskPointer != 0 &&
                        taskPointer != cloneTaskPointer
#if defined(RISCV32_COMMAND_LAUNCHER)
                        && (r32CloneCallCount == 1 || r32CloneCallCount == 2)
#elif defined(RISCV29_REPEAT)
                        && (taskPointer != childTaskPointer &&
                            taskPointer != secondChildTaskPointer)
#else
                        && childTaskPointer == 0
#endif
                        ) {
                        // The Linux RISC-V fork return path is task-specific; the
                        // guest later confirms this pointer with getpid/getppid.
                        // A newly forked task returns from __switch_to through its
                        // saved ret_from_fork address, not the caller's return
                        // address. Establish current identity here before its
                        // first U-mode SRET.
#if defined(RISCV32_COMMAND_LAUNCHER)
                        if (r32CloneCallCount == 1) {
                            childTaskPointer = taskPointer;
                        } else {
                            secondChildTaskPointer = taskPointer;
                            if (taskPointer == childTaskPointer) {
                                // Linux may recycle both the PID and task_struct
                                // address after the first child has been reaped.
                                // Start a fresh evidence generation for this fork.
                                task = TaskEvidence{};
                                task.taskPointer = taskPointer;
                            }
                        }
#elif defined(RISCV29_REPEAT)
                        if (childTaskPointer == 0) childTaskPointer = taskPointer;
                        else secondChildTaskPointer = taskPointer;
#else
                        childTaskPointer = taskPointer;
#endif
                        currentTaskPointer = taskPointer;
                        task.inForkReturnPath = true;
                        task.retFromForkObserved = true;
                        lifecycleEvidenceChanged = true;
                    }
                    if (name == "do_exit" && activeSyscallByTask.contains(taskPointer)) {
                        const size_t exitCallIndex = activeSyscallByTask.at(taskPointer);
                        auto& call = syscalls[exitCallIndex];
                        if (call.number == 93) {
                            call.nonReturning = true;
                            call.exitKernelPath = true;
                            task.exitPathObserved = true;
                            task.exitPathPc = pc;
                            lifecycleEvidenceChanged = true;
                            // exit has no SRET. Remove this task generation's
                            // active mapping so a later fork that reuses this
                            // task_struct cannot inherit the stale exit syscall.
                            activeSyscallByTask.erase(taskPointer);
                        }
                    }
                    if (name == "__switch_to") {
                        TaskSwitchEvent transition;
                        transition.entryPc = pc;
                        transition.returnAddress = cpu.readGR(1);
                        transition.retired = retired;
                        transition.previousTask = a0;
                        transition.nextTask = a1;
                        transition.tpBefore = taskPointer;
                        transition.spBefore = cpu.readGR(2);
                        transition.previousUserPc = lastUserPcByTask[a0];
                        transition.nextPriorUserPc = lastUserPcByTask[a1];
                        const auto active = activeSyscallByTask.find(a0);
                        if (active != activeSyscallByTask.end() &&
                            syscalls[active->second].number == 260 &&
                            !syscalls[active->second].returnedToUser) {
                            transition.whileParentWait4Active = true;
                            transition.childWasStillAlive = !tasks.contains(a1) ||
                                !tasks[a1].exitPathObserved;
                        }
                        const auto resumedWait = activeSyscallByTask.find(a1);
                        if (resumedWait != activeSyscallByTask.end() &&
                            syscalls[resumedWait->second].number == 260 &&
                            !syscalls[resumedWait->second].returnedToUser) {
                            transition.parentWait4ActiveOnResume = true;
                        }
                        if (switches.size() < kRetainedSwitchLimit) {
                            switches.push_back(transition);
                            activeSwitchIndex = switches.size() - 1;
                        }
                        if ((transition.whileParentWait4Active ||
                             transition.parentWait4ActiveOnResume) &&
                            lifecycleSwitches.size() < 128) {
                            lifecycleSwitches.push_back(transition);
                            activeLifecycleSwitchIndex = lifecycleSwitches.size() - 1;
                            lifecycleEvidenceChanged = true;
                        }
                        activeContextSwitchReturnAddress = transition.returnAddress;
                        activeContextSwitchNextTask = transition.nextTask;
                    }
                }
            }
        }

        std::string openPath;
        std::string secondPath;
        std::string syscallBuffer;
        std::vector<std::string> execArgv;
        std::vector<std::string> execEnvp;
        bool execArgvNullTerminated = false;
        bool execEnvpNullTerminated = false;
        if (before == PrivilegeMode::User && (a7 == 56 || a7 == 35
#if defined(RISCV35_FILE_METADATA)
            || a7 == 38 || a7 == 79 || a7 == 276
#endif
            )) {
            openPath = ReadUserCString(cpu, a1, 128);
#if defined(RISCV35_FILE_METADATA)
            if (a7 == 276) secondPath = ReadUserCString(cpu, a3, 128);
#endif
        } else if (before == PrivilegeMode::User && a7 == 64 && a2 <= 256) {
            std::vector<uint8_t> bytes;
            if (ReadUserBytes(cpu, a1, static_cast<size_t>(a2), bytes))
                syscallBuffer.assign(bytes.begin(), bytes.end());
#if defined(RISCV32_COMMAND_LAUNCHER)
        } else if (before == PrivilegeMode::User && a7 == 221 &&
                   (pc == execveEcallPc || pc == secondExecveEcallPc)) {
            openPath = ReadUserCString(cpu, a0, 128);
            execArgv = ReadUserStringVector(cpu, a1, execArgvNullTerminated);
            execEnvp = ReadUserStringVector(cpu, a2, execEnvpNullTerminated);
            if (pc == execveEcallPc && execveCallPc == 0) {
                execveCallPc = pc;
                execveTaskPointer = taskPointer;
                execveChildPidBefore = TaskPid(tasks, taskPointer);
                execveParentPidBefore = tasks[taskPointer].parentPid;
                execveSatpBefore = CsrOrZero(cpu, 0x180);
                execveOldResumePc = pc + 4U;
                const auto oldResumeTranslation = cpu.mmu()->inspectTranslationReadOnly(
                    execveOldResumePc, 4, AccessType::Fetch, PrivilegeMode::User, false);
                execveOldResumeFetchOk = oldResumeTranslation.ok;
                execveOldResumePhysical = oldResumeTranslation.ok
                    ? oldResumeTranslation.paddr : 0;
                std::vector<uint8_t> oldResumeBytes;
                if (ReadUserBytes(cpu, execveOldResumePc, 4, oldResumeBytes))
                    execveOldResumeRaw = static_cast<uint32_t>(oldResumeBytes[0]) |
                        (static_cast<uint32_t>(oldResumeBytes[1]) << 8U) |
                        (static_cast<uint32_t>(oldResumeBytes[2]) << 16U) |
                        (static_cast<uint32_t>(oldResumeBytes[3]) << 24U);
            }
#elif defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT)
        } else if (before == PrivilegeMode::User && a7 == 221 &&
                   pc == execveEcallPc && execveCallPc == 0) {
            openPath = ReadUserCString(cpu, a0, 128);
            execArgv = ReadUserStringVector(cpu, a1, execArgvNullTerminated);
            execEnvp = ReadUserStringVector(cpu, a2, execEnvpNullTerminated);
            execveCallPc = pc;
            execveTaskPointer = taskPointer;
            execveChildPidBefore = TaskPid(tasks, taskPointer);
            execveParentPidBefore = tasks[taskPointer].parentPid;
            execveSatpBefore = CsrOrZero(cpu, 0x180);
            execveOldResumePc = pc + 4U;
            const auto oldResumeTranslation = cpu.mmu()->inspectTranslationReadOnly(
                execveOldResumePc, 4, AccessType::Fetch, PrivilegeMode::User, false);
            execveOldResumeFetchOk = oldResumeTranslation.ok;
            execveOldResumePhysical = oldResumeTranslation.ok
                ? oldResumeTranslation.paddr : 0;
            std::vector<uint8_t> oldResumeBytes;
            if (ReadUserBytes(cpu, execveOldResumePc, 4, oldResumeBytes))
                execveOldResumeRaw = static_cast<uint32_t>(oldResumeBytes[0]) |
                    (static_cast<uint32_t>(oldResumeBytes[1]) << 8U) |
                    (static_cast<uint32_t>(oldResumeBytes[2]) << 16U) |
                    (static_cast<uint32_t>(oldResumeBytes[3]) << 24U);
#if defined(RISCV29_REPEAT)
        } else if (before == PrivilegeMode::User && a7 == 221 &&
                   pc == failedExecveEcallPc) {
            openPath = ReadUserCString(cpu, a0, 128);
            execArgv = ReadUserStringVector(cpu, a1, execArgvNullTerminated);
            execEnvp = ReadUserStringVector(cpu, a2, execEnvpNullTerminated);
#endif
#endif
        }
#if defined(RISCV32_COMMAND_LAUNCHER)
        if (r32NextInputBatch < r32InputPlan.size() &&
            r32ActiveReadEvent < r32ReadEvents.size() &&
            r32WaitingForRead && r32InFlightRxEvent == SIZE_MAX &&
            !cpu.machineUartReceiveDataReady() && parentTaskPointer != 0) {
            const auto activeRead = activeSyscallByTask.find(parentTaskPointer);
            const auto& plan = r32InputPlan[r32NextInputBatch];
            const bool correctReadActive = activeRead != activeSyscallByTask.end() &&
                activeRead->second < syscalls.size() &&
                syscalls[activeRead->second].number == 63 &&
                !syscalls[activeRead->second].returnedToUser &&
                r32ReadEvents[r32ActiveReadEvent].inputBatch == r32NextInputBatch &&
                r32CurrentReadDispatchObserved && r32CurrentNttyReadObserved &&
                r32CurrentScheduleObserved;
            const bool released = plan.releaseAfterReadReturns <= r32ReadCallsReturned;
            const bool waitingForPartialLf = plan.pauseAfterBytes != SIZE_MAX &&
                r32BatchByteIndex >= plan.pauseAfterBytes &&
                !
#if defined(RISCV33_FILESYSTEM_CONSOLE)
                (r32NextInputBatch == 3 ? r33PartialCatWait : r32PartialPrefixWaitObserved);
#else
                r32PartialPrefixWaitObserved;
#endif
            if (correctReadActive && released && !waitingForPartialLf &&
                r32BatchByteIndex < plan.bytes.size() && r32RxEvents.size() < 256) {
                CommandRxEvent event;
                event.sequence = r32RxEvents.size() + 1;
                event.batchIndex = r32NextInputBatch;
                event.byteIndex = r32BatchByteIndex;
                event.byte = static_cast<uint8_t>(plan.bytes[r32BatchByteIndex]);
                event.retired = retired;
                event.stepCalls = stepCalls;
                event.pc = cpu.getPC();
                event.privilege = cpu.privilege();
                event.readyBefore = cpu.machineUartReceiveDataReady();
                event.accepted = cpu.injectMachineUartReceiveByte(event.byte);
                event.readyAfter = cpu.machineUartReceiveDataReady();
                event.overrunAfter = cpu.machineUartReceiveOverrun();
                event.plicAssertedAfter = cpu.machinePlicSourceAsserted(10);
                event.plicPendingAfter = cpu.machinePlicSourcePending(10);
                event.injectionMmioSequence = cpu.machineMmioEventSequence();
                r32RxEvents.push_back(event);
                if (event.accepted) {
                    ++r32RxAccepted;
                    r32InFlightRxEvent = r32RxEvents.size() - 1;
                    if (r32NextInputBatch == 1 && event.byte == '\n' &&
                        r32FirstRunInputRetired == 0)
                        r32FirstRunInputRetired = retired;
                    ++r32BatchByteIndex;
                    r32WaitingForRead = false;
                    if (r32BatchByteIndex == plan.bytes.size()) {
                        ++r32NextInputBatch;
                        r32BatchByteIndex = 0;
                    }
                } else {
                    ++r32RxRejected;
                    frontier = "uart_rx_injection_rejected";
                    frontierDetail = "production UART rejected a byte from an empty receive register";
                    frontierPc = cpu.getPC();
                    frontierPrivilege = cpu.privilege();
                    break;
                }
            }
        }
#endif
        const StepResult step = cpu.step();
        ++stepCalls;
        const PrivilegeMode after = cpu.privilege();
        accounting.observe(before, step, after, cpu);
        if (step.outcome == StepOutcome::Ok) {
            ++retired;
            ++retiredByPrivilege[modeIndex(before)];
            if (before == PrivilegeMode::Supervisor) {
                bool inSupervisorHandler = task.inForkReturnPath ||
                    userTrapDepthByTask[taskPointer] != 0 ||
                    supervisorTrapDepthByTask[taskPointer] != 0;
                const auto active = activeSyscallByTask.find(taskPointer);
                if (active != activeSyscallByTask.end()) {
                    inSupervisorHandler = true;
                    auto& call = syscalls[active->second];
                    ++call.supervisorHandlerInstructions;
                    largestSupervisorHandlerInstructions = std::max(
                        largestSupervisorHandlerInstructions,
                        call.supervisorHandlerInstructions);
                }
                if (task.inForkReturnPath) {
                    ++task.forkReturnHandlerInstructions;
                    largestSupervisorHandlerInstructions = std::max(
                        largestSupervisorHandlerInstructions,
                        task.forkReturnHandlerInstructions);
                }
                if (inSupervisorHandler) ++supervisorHandlerInstructions;
                else ++ordinarySupervisorInstructions;
            }
            if (before == PrivilegeMode::User) {
                auto& evidence = tasks[taskPointer];
                ++evidence.userInstructions;
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
                std::string imageIdentity = "other_user";
                if (taskPointer == parentTaskPointer) {
                    imageIdentity = "parent_init";
#if defined(RISCV32_COMMAND_LAUNCHER)
                } else if (taskPointer == secondChildTaskPointer &&
                           secondChildTaskPointer != 0) {
                    if (evidence.postExecFirstPc != 0) {
                        imageIdentity = "second_child_post_exec";
                        ++evidence.postExecUserInstructions;
                        if (pc == childImageEntry && evidence.postExecFirstRaw == 0) {
                            evidence.postExecFirstRaw = step.insn.rawWord;
                            evidence.postExecFetchOk = step.outcome == StepOutcome::Ok;
                        }
                    } else {
                        imageIdentity = "second_child_pre_exec";
                    }
#endif
                } else if (taskPointer == childTaskPointer &&
                           evidence.postExecFirstPc != 0) {
                    imageIdentity = "child_post_exec";
                    ++evidence.postExecUserInstructions;
                    if (pc == childImageEntry && evidence.postExecFirstRaw == 0) {
                        evidence.postExecFirstRaw = step.insn.rawWord;
                        evidence.postExecFetchOk = step.outcome == StepOutcome::Ok;
                    }
                } else if (taskPointer == childTaskPointer) {
                    imageIdentity = "child_pre_exec";
                    ++evidence.preExecUserInstructions;
#if defined(RISCV29_REPEAT)
                } else if (taskPointer == secondChildTaskPointer) {
                    if (evidence.postExecFirstPc != 0) {
                        imageIdentity = "second_child_post_exec";
                        ++evidence.postExecUserInstructions;
                        if (pc == childImageEntry && evidence.postExecFirstRaw == 0) {
                            evidence.postExecFirstRaw = step.insn.rawWord;
                            evidence.postExecFetchOk = step.outcome == StepOutcome::Ok;
                        }
                    } else {
                        imageIdentity = "second_child_pre_exec";
                    }
#endif
                }
#else
                const std::string imageIdentity = taskPointer == parentTaskPointer
                    ? "parent" : taskPointer == childTaskPointer ? "child" : "other_user";
#endif
                if (userInstructionTrace.size() < 4096
#if defined(RISCV35_FILE_METADATA)
                    && !(userSymbols.contains("__riscv35_begin") && userSymbols.contains("__riscv35_end") &&
                         pc >= userSymbols.at("__riscv35_begin") && pc < userSymbols.at("__riscv35_end"))
#endif
                    ) {
                    userInstructionTrace.push_back({retired, taskPointer,
                        TaskPid(tasks, taskPointer), pc, step.insn.rawWord,
                        spBefore, architecturalTp, satpBefore, imageIdentity});
                }
                if (!evidence.firstUserInstructionCaptured) {
                    evidence.firstUserRaw = step.insn.rawWord;
                    evidence.firstUserInstructionCaptured = true;
                    if (firstUserPc == pc && firstUserRaw == 0)
                        firstUserRaw = step.insn.rawWord;
                }
                if (evidence.exitPathObserved) ++evidence.userInstructionsAfterExit;
            }
            if (before == PrivilegeMode::Supervisor &&
                step.insn.mnemonic == Mnemonic::SFENCE_VMA) {
                ++sfenceVmaCount;
                if (tlbEvents.size() < kRetainedTlbLimit)
                    tlbEvents.push_back({step.pc, step.insn.rawWord, retired,
                                         cpu.readGR(4), CsrOrZero(cpu, 0x180)});
            }
            if (activeSwitchIndex != SIZE_MAX &&
                activeSwitchIndex < switches.size() && before == PrivilegeMode::Supervisor &&
                pc == switches[activeSwitchIndex].returnAddress) {
                auto& transition = switches[activeSwitchIndex];
                transition.returned = true;
                transition.tpAfter = cpu.readGR(4);
                transition.spAfter = cpu.readGR(2);
                transition.returnPc = cpu.getPC();
                activeSwitchIndex = SIZE_MAX;
            }
            if (activeLifecycleSwitchIndex != SIZE_MAX &&
                activeLifecycleSwitchIndex < lifecycleSwitches.size() &&
                before == PrivilegeMode::Supervisor &&
                pc == lifecycleSwitches[activeLifecycleSwitchIndex].returnAddress) {
                auto& transition = lifecycleSwitches[activeLifecycleSwitchIndex];
                transition.returned = true;
                transition.tpAfter = cpu.readGR(4);
                transition.spAfter = cpu.readGR(2);
                transition.returnPc = cpu.getPC();
                activeLifecycleSwitchIndex = SIZE_MAX;
            }
            if (activeContextSwitchReturnAddress != 0 &&
                before == PrivilegeMode::Supervisor &&
                pc == activeContextSwitchReturnAddress) {
                currentTaskPointer = cpu.readGR(4);
                if (currentTaskPointer == 0)
                    currentTaskPointer = activeContextSwitchNextTask;
                activeContextSwitchReturnAddress = 0;
                activeContextSwitchNextTask = 0;
            }
            if (before == PrivilegeMode::Supervisor && step.insn.mnemonic == Mnemonic::SRET &&
                after == PrivilegeMode::User) {
                const uint64_t returningTask = currentTaskPointer != 0
                    ? currentTaskPointer : cpu.readGR(4);
                if (tasks.contains(returningTask)) {
                    if (tasks[returningTask].inForkReturnPath)
                        tasks[returningTask].forkReturnSretObserved = true;
                    tasks[returningTask].inForkReturnPath = false;
                }
                if (userTrapDepthByTask[returningTask] != 0)
                    --userTrapDepthByTask[returningTask];
                const auto active = activeSyscallByTask.find(returningTask);
                if (active != activeSyscallByTask.end()) {
                    auto& call = syscalls[active->second];
                    call.sretPc = step.pc;
                    call.returnPc = cpu.getPC();
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
                    call.returnedToNewImage = call.number == 221 &&
                        call.returnPc == childImageEntry;
#if defined(RISCV29_REPEAT)
                    if (call.number == 221 && call.taskPointer == secondChildTaskPointer &&
                        call.ecallPc == failedExecveEcallPc) {
                        failedExecveReturnSp = cpu.readGR(2);
                        failedExecveReturnTp = cpu.readGR(4);
                        failedExecveReturnSatp = CsrOrZero(cpu, 0x180);
                    }
#endif
#endif
                    call.retiredAtReturn = retired;
                    call.returnValue = cpu.readGR(10);
                    call.returnedTaskPointer = returningTask;
                    call.returnedToUser = true;
#if defined(RISCV35_FILE_METADATA)
                    if (userSymbols.contains("__riscv35_begin") && userSymbols.contains("__riscv35_end") &&
                        call.ecallPc >= userSymbols.at("__riscv35_begin") &&
                        call.ecallPc < userSymbols.at("__riscv35_end")) {
                        const int64_t result = static_cast<int64_t>(call.returnValue);
                        uint64_t address = 0;
                        size_t count = 0;
                        if (result == 0 && call.number == 80) { address = call.args[1]; count = 128; }
                        if (result == 0 && call.number == 79) { address = call.args[2]; count = 128; }
                        if (result == 0 && call.number == 59) { address = call.args[0]; count = 8; }
                        if (result > 0 && (call.number == 63 || call.number == 67) &&
                            static_cast<uint64_t>(result) <= call.args[2] && result <= 16) {
                            address = call.args[1]; count = static_cast<size_t>(result);
                        }
                        if (count) ReadUserBytes(cpu, address, count, call.resultBytes);
                        if (std::getenv("RISCV35_TRACE_PROGRESS")) {
                            std::cerr << "RISCV35 pid=" << call.callerPid
                                      << " syscall=" << call.number << " result=" << result
                                      << " path=" << call.path << " destination=" << call.secondPath
                                      << " bytes=" << call.resultBytes.size() << std::endl;
                        }
                    }
#endif
#if defined(RISCV34_WRITABLE_FILESYSTEM)
                    if (call.number == 63 && userSymbols.contains("riscv34_workload_begin") &&
                        userSymbols.contains("riscv34_workload_end") &&
                        call.ecallPc >= userSymbols.at("riscv34_workload_begin") &&
                        call.ecallPc < userSymbols.at("riscv34_workload_end") &&
                        static_cast<int64_t>(call.returnValue) > 0 && call.returnValue <= 16) {
                        std::vector<uint8_t> bytes;
                        if (ReadUserBytes(cpu, call.args[1], static_cast<size_t>(call.returnValue), bytes))
                            call.userBuffer.assign(bytes.begin(), bytes.end());
                    }
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
                    if (returningTask == parentTaskPointer &&
#if defined(RISCV35_FILE_METADATA)
                        !(userSymbols.contains("__riscv35_begin") && userSymbols.contains("__riscv35_end") &&
                          call.ecallPc >= userSymbols.at("__riscv35_begin") &&
                          call.ecallPc < userSymbols.at("__riscv35_end")) &&
#endif
#if defined(RISCV34_WRITABLE_FILESYSTEM)
                        !(userSymbols.contains("riscv34_workload_begin") &&
                          userSymbols.contains("riscv34_workload_end") &&
                          call.ecallPc >= userSymbols.at("riscv34_workload_begin") &&
                          call.ecallPc < userSymbols.at("riscv34_workload_end")) &&
#endif
                        (call.number == 56 || call.number == 57 || call.number == 61 ||
                         (call.number == 63 && call.ecallPc != readEcallPc))) {
                        riscv33_test::FsEvent event;
                        event.number = call.number;
                        event.pc = call.ecallPc;
                        event.retired = retired;
                        event.command = r32ReadCallsReturned == 0 ? SIZE_MAX : r32ReadCallsReturned - 1;
                        event.args = call.args;
                        event.result = static_cast<int64_t>(call.returnValue);
                        event.path = call.path;
                        if ((call.number == 61 || call.number == 63) && event.result > 0 &&
                            static_cast<uint64_t>(event.result) <= call.args[2] && event.result <= 256) {
                            std::vector<uint8_t> bytes;
                            event.readable = ReadUserBytes(cpu, call.args[1],
                                static_cast<size_t>(event.result), bytes);
                            if (event.readable) event.bytes.assign(bytes.begin(), bytes.end());
                        }
                        if (call.number == 63) {
                            std::vector<uint8_t> sentinel;
                            event.sentinelOk = ReadUserBytes(cpu, fileSentinelVa, 16, sentinel) &&
                                std::all_of(sentinel.begin(), sentinel.end(),
                                            [](uint8_t byte) { return byte == 0; });
                        }
                        if (fsEvents.size() < 128) fsEvents.push_back(std::move(event));
                    }
#endif
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (call.number == 260 && call.taskPointer == parentTaskPointer &&
                        call.args[0] > 0 && call.returnValue == call.args[0] &&
                        r32ReapedChildEvidence.size() < 2) {
                        const uint64_t reapedTaskPointer =
                            r32ReapedChildEvidence.empty() ? childTaskPointer :
                                                             secondChildTaskPointer;
                        if (reapedTaskPointer != 0 && tasks.contains(reapedTaskPointer) &&
                            tasks[reapedTaskPointer].exitPathObserved)
                            r32ReapedChildEvidence.push_back(tasks[reapedTaskPointer]);
                    }
#endif
#if defined(RISCV29_REPEAT)
                    if (call.number == 221 && call.taskPointer == secondChildTaskPointer &&
                        call.ecallPc == failedExecveEcallPc) {
                        failedExecveReturnPc = call.returnPc;
                        failedExecveReturnValue = call.returnValue;
                        failedExecveReturnedToOriginalTask =
                            call.returnedTaskPointer == failedExecveTaskPointer &&
                            call.returnPc == failedExecveExpectedResumePc &&
                            static_cast<int64_t>(call.returnValue) == -2;
                    }
#endif
                    if (call.number == 172) tasks[returningTask].pid = call.returnValue;
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (call.number == 172 && call.returnValue == 1 &&
                        parentTaskPointer == 0) {
                        // Identify PID 1 from its actual Linux getpid result
                        // before the first blocking command read. Clone return
                        // is too late to establish the launcher read owner.
                        parentTaskPointer = returningTask;
                        currentTaskPointer = returningTask;
                    }
#endif
                    if (call.number == 173)
                        tasks[returningTask].parentPid = call.returnValue;
                    if (call.number == 220 && call.returnValue > 0) {
                        parentTaskPointer = returningTask;
                        cloneTaskPointer = returningTask;
                        tasks[returningTask].cloneReturnPositive = true;
#if defined(RISCV32_COMMAND_LAUNCHER)
                        if (call.commandReadEventIndex < r32ReadEvents.size())
                            r32ReadEvents[call.commandReadEventIndex].clonePid =
                                call.returnValue;
#endif
                    }
                    if (call.number == 260 && call.args[0] > 0 &&
                        call.returnValue == call.args[0]) {
                        parentTaskPointer = returningTask;
                    }
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (call.number == 124 && call.returnValue == 0 &&
                        TaskPid(tasks, returningTask) == 1 && r32QuitAcknowledged) {
                        r32ParentAliveAfterQuit = true;
                        lifecycleEvidenceChanged = true;
                    }
#endif
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (call.number == 63 && call.ecallPc == readEcallPc && returningTask == parentTaskPointer &&
                        r32ActiveReadEvent < r32ReadEvents.size()) {
                        auto& readEvent = r32ReadEvents[r32ActiveReadEvent];
                        readEvent.returnPc = call.returnPc;
                        readEvent.returnValue = call.returnValue;
                        readEvent.returnedRetired = retired;
                        std::vector<uint8_t> bytes;
                        const size_t returnedBytes = static_cast<size_t>(
                            std::min<uint64_t>(call.returnValue, call.args[2]));
                        const bool readable = call.returnValue > 0 &&
                            ReadUserBytes(cpu, call.args[1], returnedBytes, bytes);
                        if (readable)
                            readEvent.actualBuffer.assign(bytes.begin(), bytes.end());
                        readEvent.bufferExact = readable &&
                            call.args[1] == readBufferVa && call.args[2] == 64 &&
                            call.returnValue == readEvent.expectedBuffer.size() &&
                            readEvent.actualBuffer == readEvent.expectedBuffer &&
                            call.returnPc == readResumePc;
                        std::vector<uint8_t> sentinel;
                        readEvent.sentinelUnchanged = ReadUserBytes(
                            cpu, readBufferSentinelVa, 16, sentinel) &&
                            sentinel.size() == 16 && std::all_of(sentinel.begin(),
                                sentinel.end(), [](uint8_t byte) { return byte == 0; });
                        ++r32ReadCallsReturned;
                        r32ActiveReadEvent = SIZE_MAX;
                        r32WaitingForRead = false;
                        r32CurrentReadDispatchObserved = false;
                        r32CurrentNttyReadObserved = false;
                        r32CurrentScheduleObserved = false;
                    }
#endif
                    activeSyscallByTask.erase(active);
                    lifecycleEvidenceChanged = true;
                }
            } else if (before == PrivilegeMode::Supervisor &&
                       step.insn.mnemonic == Mnemonic::SRET &&
                       after == PrivilegeMode::Supervisor &&
                       supervisorTrapDepthByTask[taskPointer] != 0) {
                --supervisorTrapDepthByTask[taskPointer];
            }
        } else if (step.outcome == StepOutcome::Trap) {
            ++trapEvents;
            if (step.trapTarget == PrivilegeMode::Supervisor) {
                if (before == PrivilegeMode::User) ++userTrapDepthByTask[taskPointer];
                else if (before == PrivilegeMode::Supervisor)
                    ++supervisorTrapDepthByTask[taskPointer];
            }
            if (before == PrivilegeMode::User &&
                step.trapCause == TrapCause::EcallFromU && syscalls.size() < 4096) {
                SyscallEvent call;
                call.number = a7;
                call.ecallPc = step.pc;
                call.retiredAtEcall = retired;
                call.taskPointer = taskPointer;
                call.args = {{a0, a1, a2, a3, a4, cpu.readGR(15)}};
                call.path = std::move(openPath);
#if defined(RISCV35_FILE_METADATA)
                call.secondPath = std::move(secondPath);
#endif
                call.userBuffer = std::move(syscallBuffer);
                call.argv = std::move(execArgv);
                call.envp = std::move(execEnvp);
                call.argvNullTerminated = execArgvNullTerminated;
                call.envpNullTerminated = execEnvpNullTerminated;
                call.callerPid = TaskPid(tasks, taskPointer);
                call.callerParentPid = task.parentPid;
                call.callerSp = spBefore;
                call.callerTp = architecturalTp;
                call.callerSatp = satpBefore;
                call.outputOffset = call.number == 64
                    ? cpu.machineUartOutput().size() : UINT64_MAX;
                call.trapDeliveredToSupervisor = step.trapTarget == PrivilegeMode::Supervisor &&
                    after == PrivilegeMode::Supervisor && CsrOrZero(cpu, 0x142) == 8 &&
                    CsrOrZero(cpu, 0x141) == step.pc;
                if (call.number == 64) call.outputBytes = call.args[2];
                const size_t index = syscalls.size();
#if defined(RISCV32_COMMAND_LAUNCHER)
                if (call.number == 63 && step.pc == readEcallPc && taskPointer == parentTaskPointer &&
                    r32ReadCallsStarted < r32ReadEvents.size()) {
                    r32ActiveReadEvent = r32ReadCallsStarted++;
                    auto& readEvent = r32ReadEvents[r32ActiveReadEvent];
                    readEvent.syscallIndex = index;
                    readEvent.ecallPc = step.pc;
                    readEvent.cloneCallsBefore = r32CloneCallCount;
                    ++r32ReadEcallCount;
                    if (step.pc != readEcallPc || call.args[1] != readBufferVa ||
                        call.args[2] != 64)
                        readEvent.bufferExact = false;
                    r32CurrentReadDispatchObserved = false;
                    r32CurrentNttyReadObserved = false;
                    r32CurrentScheduleObserved = false;
                }
                if (call.number == 220) {
                    ++r32CloneCallCount;
                    if (r32LastParserReadEvent < r32ReadEvents.size()) {
                        auto& readEvent = r32ReadEvents[r32LastParserReadEvent];
                        call.commandReadEventIndex = r32LastParserReadEvent;
                        readEvent.cloneSyscallIndex = index;
                        readEvent.cloneEcallPc = step.pc;
                        readEvent.cloneRetired = retired;
                        readEvent.cloneAssociated =
                            readEvent.launchOrdinal == (r32CloneCallCount == 1 ? 1U : 2U) &&
                            (step.pc == (r32CloneCallCount == 1 ? cloneEcallPc :
                                                                      secondCloneEcallPc));
                        if (!readEvent.cloneAssociated) r32NoUnexpectedClones = false;
                        if (r32CloneCallCount == 1) r32FirstCloneRetired = retired;
                        if (r32CloneCallCount == 2) r32SecondCloneRetired = retired;
                    } else {
                        r32NoUnexpectedClones = false;
                    }
                    if (r32CloneCallCount > 2) r32NoUnexpectedClones = false;
                    if (r32CloneCallCount == 1)
                        r32NoChildBeforeCompleteRun = r32NoChildBeforeCompleteRun &&
                            r32FirstRunInputRetired != 0 &&
                            r32FirstRunParserRetired > r32FirstRunInputRetired &&
                            childTaskPointer == 0 && secondChildTaskPointer == 0;
                }
                if (call.number == 64 && r32ReadCallsReturned != 0) {
                    const size_t eventIndex = r32ReadCallsReturned - 1;
                    if (eventIndex < r32ReadEvents.size() &&
                        r32ReadEvents[eventIndex].expectedResponse == call.userBuffer) {
                        call.commandReadEventIndex = eventIndex;
                        r32ReadEvents[eventIndex].responseSyscallIndex = index;
                        r32ReadEvents[eventIndex].responseEcallPc = step.pc;
                    }
                }
#endif
                syscalls.push_back(std::move(call));
                activeSyscallByTask[taskPointer] = index;
                if (a7 == 220 || a7 == 93 || a7 == 260 || a7 == 172 ||
                    a7 == 173 || a7 == 64 || a7 == 124 || a7 == 221)
                    lifecycleEvidenceChanged = true;
                if (syscalls[index].number == 64 && !syscalls[index].userBuffer.empty())
                    pendingUartWrites.push_back(index);
                if (a7 == 93) {
                    task.exitEcallPc = step.pc;
                    task.exitCode = a0;
                }
            }
            const uint64_t trapTval = CsrOrZero(cpu, 0x143);
            const bool lifecycleTrap =
                (before == PrivilegeMode::User &&
                 step.trapCause == TrapCause::EcallFromU &&
                 (a7 == 220 || a7 == 93 || a7 == 260
#if defined(RISCV29_REPEAT)
                  || a7 == 221
#endif
                 )) ||
                (step.trapCause == TrapCause::StorePageFault &&
                 (trapTval & ~0xFFFULL) == (cowValueVa & ~0xFFFULL))
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
                || (before == PrivilegeMode::User &&
                    step.trapCause == TrapCause::InstructionPageFault &&
                    ((taskPointer == firstUserTaskPointer && pc == firstUserPc) ||
                     (taskPointer == childTaskPointer && pc == childImageEntry)
#if defined(RISCV29_REPEAT)
                     || (taskPointer == secondChildTaskPointer && pc == secondCloneResumePc)
#elif defined(RISCV32_COMMAND_LAUNCHER)
                     || (taskPointer == secondChildTaskPointer && pc == childImageEntry)
#endif
                     ))
#endif
                ;
            if (traps.size() < kRetainedTrapLimit ||
                (lifecycleTrap && lifecycleTraps.size() < 128)) {
                TrapEvent trap;
                trap.pc = step.pc;
                trap.raw = step.insn.rawWord;
                trap.retired = retired;
                trap.cause = static_cast<uint64_t>(step.trapCause);
                trap.tval = trapTval;
                trap.sepc = CsrOrZero(cpu, 0x141);
                trap.scause = CsrOrZero(cpu, 0x142);
                trap.sstatus = CsrOrZero(cpu, 0x100);
                trap.satp = CsrOrZero(cpu, 0x180);
                trap.taskPointer = taskPointer;
                trap.a0 = a0;
                trap.a1 = a1;
                trap.a7 = a7;
                trap.before = before;
                trap.after = after;
                trap.instruction = decoder.Disassemble(step.insn);
                if (traps.size() < kRetainedTrapLimit) traps.push_back(trap);
                if (lifecycleTrap && lifecycleTraps.size() < 128)
                    lifecycleTraps.push_back(std::move(trap));
            }
            if (step.trapCause == TrapCause::StorePageFault &&
                (CsrOrZero(cpu, 0x143) & ~0xFFFULL) == (cowValueVa & ~0xFFFULL)) {
                ++cowFaultCount;
                if (cowFaults.size() < 64)
                    cowFaults.push_back({step.pc, step.insn.rawWord, retired,
                        CsrOrZero(cpu, 0x143), taskPointer, CsrOrZero(cpu, 0x180),
                        CsrOrZero(cpu, 0x142), CsrOrZero(cpu, 0x100), before});
            }
        } else if (step.outcome == StepOutcome::Waiting) {
#if defined(RISCV32_COMMAND_LAUNCHER)
            const bool expectedReadWait = before == PrivilegeMode::Supervisor &&
                // Linux has scheduled the idle task by the time its WFI
                // executes; the blocked read belongs to PID 1, not the
                // current idle task.
                parentTaskPointer != 0 &&
                r32ActiveReadEvent < r32ReadEvents.size() &&
                activeSyscallByTask.contains(parentTaskPointer) &&
                syscalls[activeSyscallByTask.at(parentTaskPointer)].number == 63 &&
                !syscalls[activeSyscallByTask.at(parentTaskPointer)].returnedToUser &&
                r32CurrentReadDispatchObserved && r32CurrentNttyReadObserved &&
                r32CurrentScheduleObserved;
            if (expectedReadWait) {
                auto& readEvent = r32ReadEvents[r32ActiveReadEvent];
                readEvent.wfiObserved = true;
                r32WaitingForRead = true;
                const auto& plan = r32InputPlan[readEvent.inputBatch];
#if defined(RISCV33_FILESYSTEM_CONSOLE)
                if (readEvent.inputBatch == 3 && plan.pauseAfterBytes == 3 &&
                    r32BatchByteIndex == 3 && r32InFlightRxEvent == SIZE_MAX &&
                    !readEvent.parserObserved && r32ReadCallsReturned == 3) {
                    r33PartialCatWait = true;
                    r33PartialCatSafe = r32CloneCallCount == 1;
                }
#endif
                if (readEvent.inputBatch == 1 && plan.pauseAfterBytes == 3 &&
                    r32BatchByteIndex == 3 && r32InFlightRxEvent == SIZE_MAX &&
                    !readEvent.parserObserved && r32ReadCallsReturned == 1) {
                    r32PartialPrefixWaitObserved = true;
                    r32PartialPrefixUnprocessed = childTaskPointer == 0 &&
                        secondChildTaskPointer == 0 && r32CloneCallCount == 0 &&
                        r32FirstRunParserRetired == 0;
                }
            } else {
                frontier = "persistent_wait";
                frontierDetail = "Linux entered WFI outside the observed PID 1 canonical read wait";
                frontierPc = step.pc;
                frontierPrivilege = before;
                break;
            }
#else
            frontier = "persistent_wait";
            frontierDetail = "Linux entered WFI without a locally enabled pending interrupt";
            frontierPc = step.pc;
            frontierPrivilege = before;
            break;
#endif
        } else if (step.outcome != StepOutcome::Trap) {
            ++hostFaults;
            frontier = "architectural_fault";
            frontierDetail = decoder.Disassemble(step.insn);
            frontierPc = step.pc;
            frontierRaw = step.insn.rawWord;
            frontierInstruction = frontierDetail;
            frontierPrivilege = before;
            stoppedOnArchitecturalFault = true;
            break;
        }

        uartObserver.observeAfterStep(cpu, step, before, retired);
#if defined(RISCV32_COMMAND_LAUNCHER)
        if (step.interruptTaken && step.interruptCause == 9)
            ++r32SupervisorExternalIrqs;
        else if (step.interruptTaken &&
                 (step.interruptCause == 5 || step.interruptCause == 7))
            ++r32TimerInterrupts;
        for (const auto& mmio : cpu.machineMmioTrace()) {
            if (mmio.sequence <= r32MmioSequence) continue;
            if (mmio.device == MachineMmioDevice::Plic) {
                ++r32PlicEvents;
                if (mmio.address == 0x0C201004ULL &&
                    mmio.operation == MachineMmioOperation::Read && mmio.value == 10)
                    ++r32PlicClaims;
                if (mmio.address == 0x0C201004ULL &&
                    mmio.operation == MachineMmioOperation::Write && mmio.value == 10)
                    ++r32PlicCompletions;
            }
            if (mmio.device == MachineMmioDevice::Uart &&
                mmio.operation == MachineMmioOperation::Read &&
                mmio.address == 0x10000000ULL) {
                ++r32RxRegisterReads;
                if (r32InFlightRxEvent < r32RxEvents.size()) {
                    auto& rx = r32RxEvents[r32InFlightRxEvent];
                    if (static_cast<uint8_t>(mmio.value) == rx.byte) {
                        rx.receiverConsumed = true;
                        rx.consumeRetired = retired;
                        rx.receiveMmioSequence = mmio.sequence;
                        r32InFlightRxEvent = SIZE_MAX;
                    }
                }
            }
        }
        r32MmioSequence = cpu.machineMmioEventSequence();
#endif
        const std::string& output = cpu.machineUartOutput();
        if (output.size() != lastObservedUartOutputSize) {
            lastObservedUartOutputSize = output.size();
            for (auto pending = pendingUartWrites.begin(); pending != pendingUartWrites.end();) {
                auto& call = syscalls[*pending];
                const std::string transmitted = UartConsoleText(call.userBuffer);
                const size_t found = call.outputOffset == UINT64_MAX ? std::string::npos :
                    output.find(transmitted, static_cast<size_t>(call.outputOffset));
                if (found != std::string::npos) {
                    call.outputOffset = found;
                    call.outputBytes = transmitted.size();
                    call.outputObserved = true;
                    lifecycleEvidenceChanged = true;
#if defined(RISCV32_COMMAND_LAUNCHER)
                    if (call.commandReadEventIndex < r32ReadEvents.size()
#if defined(RISCV35_FILE_METADATA)
                        && call.userBuffer != "guideXOS RISCV-35: metadata and rename ready\n"
#endif
#if defined(RISCV34_WRITABLE_FILESYSTEM)
                        && call.userBuffer != "guideXOS RISCV-34: writable fs ready\n"
#endif
                        ) {
                        auto& readEvent = r32ReadEvents[call.commandReadEventIndex];
                        readEvent.actualResponse = call.userBuffer;
                        readEvent.transmittedResponse = transmitted;
                        readEvent.responseRetired = retired;
                        readEvent.responseProvenanceValid =
                            call.userBuffer == readEvent.expectedResponse &&
                            transmitted == UartConsoleText(readEvent.expectedResponse);
                        if (readEvent.name == "quit" &&
                            readEvent.responseProvenanceValid) {
                            r32QuitAcknowledged = true;
                            lifecycleEvidenceChanged = true;
                        }
                    }
#endif
                    pending = pendingUartWrites.erase(pending);
                } else {
                    ++pending;
                }
            }
        }
#if defined(RISCV32_COMMAND_LAUNCHER)
        r32ConsoleBytes = output.size();
        if (r32ConsoleBytes > 32768 || r32RxEvents.size() > 256 ||
            r32ReadCallsStarted > 16 || syscalls.size() > 4096 ||
            switches.size() > kRetainedSwitchLimit ||
            lifecycleSwitches.size() > 128 || kernelEvents.size() > kRetainedKernelEventLimit) {
            frontier = "riscv32_observer_event_ceiling";
            frontierDetail = "bounded serial, read, syscall, scheduler, or console evidence cap was exceeded";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            break;
        }
#endif

        if (retired > 0) {
            const uint64_t fingerprint = ProcessStateFingerprint(cpu);
            if (fingerprint == previousFingerprint) ++repeatedStateCount;
            else {
                previousFingerprint = fingerprint;
                repeatedStateCount = 0;
            }
        }
        if (prehistory.size() == kPrehistoryLimit) prehistory.pop_front();
        prehistory.push_back({step.pc, step.insn.rawWord, retired, before, step.outcome});

        const std::string& console = cpu.machineUartOutput();
        constexpr std::string_view panicMarker = "Kernel panic - not syncing";
        const size_t panicScanStart = lastPanicScanSize > panicMarker.size() - 1
            ? lastPanicScanSize - (panicMarker.size() - 1) : 0;
        if (console.size() != lastPanicScanSize &&
            console.find(panicMarker, panicScanStart) != std::string::npos) {
            terminalPanic = true;
            frontier = "linux_terminal_panic";
            frontierDetail = "guest console contains Linux terminal panic";
            frontierPc = step.pc;
            frontierPrivilege = before;
            break;
        }
        lastPanicScanSize = console.size();
        if (largestSupervisorHandlerInstructions > kHandlerLifetimeCeiling) {
            frontier = "handler_lifetime_ceiling";
            frontierDetail = "one trap handler exceeded its bounded instruction lifetime";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            break;
        }
        if (trapEvents > kTrapCeiling || accounting.counters().sbiCalls > kSbiCeiling) {
            frontier = "trap_or_sbi_event_ceiling";
            frontierDetail = "bounded trap or SBI event total was exceeded";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            break;
        }
        if (repeatedStateCount > kRepeatedStateCeiling) {
            frontier = "identical_architectural_state_repetition";
            frontierDetail = "architectural state repeated beyond the bounded limit";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            break;
        }
        bool syscallExpired = false;
        for (const auto& [activeTask, callIndex] : activeSyscallByTask) {
            (void)activeTask;
            if (!syscalls[callIndex].nonReturning &&
                retired - syscalls[callIndex].retiredAtEcall > kSyscallLifetimeCeiling)
                syscallExpired = true;
        }
        if (syscallExpired) {
            frontier = "syscall_lifetime_ceiling";
            frontierDetail = "an active Linux syscall exceeded its bounded lifetime";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            break;
        }
#if defined(RISCV33_FILESYSTEM_CONSOLE)
        // Independent limits keep a stalled observer or guest from consuming
        // the entire retirement and evidence budget.
        if (retiredByPrivilege[0] > 100000 || retiredByPrivilege[1] > 125000000 ||
            retiredByPrivilege[2] > 8000000 || supervisorHandlerInstructions > 30000000 ||
            r32SchedulerEntries > 100000 || r32TimerInterrupts > 10000 ||
            r32SupervisorExternalIrqs > 10000 ||
            accounting.counters().machineTimerInterrupts > 10000 ||
            r32RxEvents.size() >= 256 || console.size() > 32768 ||
            syscalls.size() >= 4096 || fsEvents.size() >= 128 || r32PlicEvents > 4096) {
            frontier = "filesystem_harness_safety_boundary";
            frontierDetail = "a privilege, interrupt, scheduler, or evidence budget was exceeded";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            break;
        }
#endif

        if (lifecycleEvidenceChanged) {
        lifecycleEvidenceChanged = false;
        const auto hasReturned = [&](uint64_t number, uint64_t pid,
                                     uint64_t value) {
            return std::any_of(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == number &&
                        TaskPid(tasks, call.taskPointer) == pid &&
                        call.returnedToUser && call.returnValue == value;
                });
        };
        const bool parentSuccessOutput = std::any_of(syscalls.begin(), syscalls.end(),
            [&](const SyscallEvent& call) {
                return call.number == 64 && TaskPid(tasks, call.taskPointer) == 1 &&
                    call.userBuffer == kParentSuccessMarker && call.outputObserved;
            });
        if (parentSuccessOutput && hasReturned(172, 1, 1) &&
            hasReturned(124, 1, 0) && hasReturned(260, 1, UINT64_MAX - 9U)) {
            const auto waitResult = std::find_if(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == 260 && TaskPid(tasks, call.taskPointer) == 1 &&
                        call.args[0] > 0 && call.returnedToUser &&
                        call.returnValue == call.args[0];
                });
            const bool statusReady = waitResult != syscalls.end() && waitStatusRead &&
                parentWaitStatus == kExpectedWaitStatus &&
                riscv32_test::WaitStatusMatchesExitCode(
                    static_cast<uint32_t>(parentWaitStatus), 42);
            const bool childExited = childTaskPointer != 0 && tasks.contains(childTaskPointer) &&
                tasks[childTaskPointer].exitPathObserved &&
                tasks[childTaskPointer].exitCode == kChildExitCode;
#if defined(RISCV32_COMMAND_LAUNCHER)
            const auto secondExit = std::find_if(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == 93 && call.taskPointer == secondChildTaskPointer &&
                        call.args[0] == kSecondChildExitCode && call.nonReturning &&
                        call.exitKernelPath;
                });
            const auto secondWait = std::find_if(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == 260 && call.taskPointer == parentTaskPointer &&
                        call.args[0] > 0 && call.returnedToUser &&
                        call.returnValue == call.args[0] &&
                        call.args[1] == secondWaitStatusVa;
                });
            const bool secondStatusReady = secondWait != syscalls.end() &&
                r32SecondWaitStatusRead && r32SecondWaitStatus == 10752 &&
                riscv32_test::WaitStatusMatchesExitCode(
                    static_cast<uint32_t>(r32SecondWaitStatus), 42);
            const bool secondChildExited = secondChildTaskPointer != 0 &&
                tasks.contains(secondChildTaskPointer) &&
                tasks[secondChildTaskPointer].exitPathObserved &&
                tasks[secondChildTaskPointer].exitCode == kSecondChildExitCode &&
                tasks[secondChildTaskPointer].userInstructionsAfterExit == 0;
            const auto returnedReadsValid = std::all_of(r32ReadEvents.begin(),
                r32ReadEvents.end(), [](const CommandReadExpectation& event) {
                    return event.bufferExact && event.sentinelUnchanged &&
                        event.readDispatchObserved && event.nttyReadObserved;
                });
            const auto responsesValid = std::all_of(r32ReadEvents.begin(),
                r32ReadEvents.end(), [](const CommandReadExpectation& event) {
                    return event.expectedResponse.empty() ?
                        event.actualResponse.empty() :
                        event.responseProvenanceValid &&
                        event.actualResponse == event.expectedResponse;
                });
            const auto consumedRx = std::all_of(r32RxEvents.begin(),
                r32RxEvents.end(), [](const CommandRxEvent& event) {
                    return event.accepted && event.receiverConsumed &&
                        !event.readyBefore && event.readyAfter && !event.overrunAfter;
                });
            const auto noChildChecks = std::count_if(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == 260 && call.ecallPc == noChildWaitEcallPc &&
                        call.args[0] == UINT64_MAX && call.args[2] == 1 &&
                        call.returnedToUser && call.returnValue == UINT64_MAX - 9U;
                });
            const bool commandRunsValid = r32CloneCallCount == 2 &&
                r32NoUnexpectedClones && r32ReadEvents[1].cloneAssociated &&
                r32ReadEvents[5].cloneAssociated &&
                r32ReadEvents[1].cloneSyscallIndex < syscalls.size() &&
                r32ReadEvents[1].clonePid ==
                    syscalls[r32ReadEvents[1].cloneSyscallIndex].returnValue &&
                syscalls[r32ReadEvents[1].cloneSyscallIndex].callerPid == 1 &&
                r32ReadEvents[5].cloneSyscallIndex < syscalls.size() &&
                r32ReadEvents[5].clonePid ==
                    syscalls[r32ReadEvents[5].cloneSyscallIndex].returnValue &&
                syscalls[r32ReadEvents[5].cloneSyscallIndex].callerPid == 1 &&
                r32ReadEvents[1].childTaskPointer == childTaskPointer &&
                r32ReadEvents[5].childTaskPointer == secondChildTaskPointer &&
                r32FirstRunInputRetired < r32FirstRunParserRetired &&
                r32FirstRunParserRetired < r32FirstCloneRetired &&
                r32SecondRunParserRetired < r32SecondCloneRetired &&
                r32NoChildBeforeCompleteRun && r32PartialPrefixWaitObserved &&
                r32PartialPrefixUnprocessed && r32FirstStatusBranchObserved &&
                r32SecondStatusBranchObserved && secondStatusReady &&
                secondChildExited && noChildChecks == 2;
            const bool commandInputValid = r32ReadCallsStarted == kCommandReads &&
                r32ReadCallsReturned == kCommandReads && r32ReadEcallCount == kCommandReads &&
                returnedReadsValid && consumedRx && r32RxAccepted == kCommandBytes &&
                r32RxRejected == 0 && r32RxRegisterReads >= r32RxAccepted &&
                r32PlicClaims > 0 && r32PlicClaims == r32PlicCompletions &&
                r32SupervisorExternalIrqs > 0 && r32TimerInterrupts > 0 &&
                r32SchedulerEntries > 0 && r32PlicEvents <= 4096;
            const bool guestTranscriptComplete = r32ReadCallsStarted == kCommandReads &&
                r32ReadCallsReturned == kCommandReads && r32RxEvents.size() == kCommandBytes &&
                r32RxAccepted == kCommandBytes && r32RxRejected == 0 && consumedRx &&
                r32CloneCallCount == 2 && secondStatusReady && secondChildExited &&
                r32QuitAcknowledged && r32ParentAliveAfterQuit &&
                hasReturned(124, 1, 0);
            if (statusReady && childExited && guestTranscriptComplete) {
#elif defined(RISCV29_REPEAT)
            const auto secondExit = std::find_if(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == 93 && call.taskPointer == secondChildTaskPointer &&
                        call.args[0] == kSecondChildExitCode && call.nonReturning &&
                        call.exitKernelPath;
                });
            const auto secondWait = std::find_if(syscalls.begin(), syscalls.end(),
                [&](const SyscallEvent& call) {
                    return call.number == 260 && call.taskPointer == parentTaskPointer &&
                        call.args[0] > 0 && call.returnedToUser &&
                        call.returnValue == call.args[0] &&
                        call.args[1] == secondWaitStatusVa;
                });
            const bool secondStatusReady = secondWait != syscalls.end() &&
                secondWaitStatusRead && parentSecondWaitStatus ==
                    (kSecondChildExitCode << 8U);
            const bool secondChildExited = secondChildTaskPointer != 0 &&
                tasks.contains(secondChildTaskPointer) &&
                tasks[secondChildTaskPointer].exitPathObserved &&
                tasks[secondChildTaskPointer].exitCode == kSecondChildExitCode &&
                tasks[secondChildTaskPointer].userInstructionsAfterExit == 0;
            if (statusReady && childExited && secondStatusReady && secondChildExited &&
                secondExit != syscalls.end() && failedExecveReturnedToOriginalTask &&
                failedExecveResumeObserved && failedExecveResumeA0 == UINT64_MAX - 1U &&
                secondChildTaskPointer != childTaskPointer &&
                hasReturned(260, 1, UINT64_MAX - 9U)) {
#else
            if (statusReady && childExited) {
#endif
                frontier = "process_lifecycle_complete";
                frontierDetail = "parent reaped the required child process lifecycle evidence";
                frontierPc = cpu.getPC();
                frontierPrivilege = cpu.privilege();
                stopped = true;
                break;
            }
        }
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
        const bool execChildExited = childTaskPointer != 0 &&
            tasks.contains(childTaskPointer) && tasks[childTaskPointer].exitPathObserved;
        const bool execChildReaped = std::any_of(syscalls.begin(), syscalls.end(),
            [&](const SyscallEvent& call) {
                return call.number == 260 && TaskPid(tasks, call.taskPointer) == 1 &&
                    call.args[0] > 0 && call.returnedToUser &&
                    call.returnValue == call.args[0];
            });
        if (execChildExited && execChildReaped && waitStatusRead &&
            (tasks[childTaskPointer].exitCode != kChildExitCode ||
             parentWaitStatus != kExpectedWaitStatus)) {
            frontier = "execve_child_exit_or_wait_status_invalid";
            frontierDetail = "Linux reaped the child, but its exit code or user wait status differed";
            frontierPc = cpu.getPC();
            frontierPrivilege = cpu.privilege();
            stopped = true;
            break;
        }
#endif
        }
        if (stoppedOnArchitecturalFault
#if !defined(RISCV32_COMMAND_LAUNCHER)
            || step.outcome == StepOutcome::Waiting
#endif
            )
            break;
        if (step.outcome == StepOutcome::Trap && step.trapCause == TrapCause::EcallFromU &&
            before == PrivilegeMode::User && a7 == 220 &&
            step.pc == cloneEcallPc) {
            cloneTaskPointer = taskPointer;
        }
        if (retired >= kRetirementCeiling || stepCalls >= kStepCeiling) break;
    }

    if (!stopped && frontier == "retirement_ceiling" && retired < kRetirementCeiling)
        frontierDetail = "bounded CPU step ceiling reached";
    if (!stopped && frontier == "retirement_ceiling") {
        if (std::none_of(syscalls.begin(), syscalls.end(), [](const SyscallEvent& call) {
                return call.number == 220;
            })) frontier = "clone_not_reached";
        else if (std::none_of(syscalls.begin(), syscalls.end(), [](const SyscallEvent& call) {
                return call.number == 220 && call.returnedToUser &&
                    static_cast<int64_t>(call.returnValue) > 0;
            })) frontier = "clone_not_accepted";
        else if (childTaskPointer == 0 || !tasks.contains(childTaskPointer) ||
                 !tasks[childTaskPointer].cloneReturnZero)
            frontier = "child_not_resumed";
        else if (cowFaults.empty() || childReadbackValue != kChildCowValue ||
                 parentPostWaitValue != kParentCowValue)
            frontier = "copy_on_write_not_proven";
        else if (childTaskPointer == 0 || !tasks[childTaskPointer].exitPathObserved)
            frontier = "child_exit_not_observed";
        else if (std::none_of(syscalls.begin(), syscalls.end(), [](const SyscallEvent& call) {
                return call.number == 260 && call.returnedToUser &&
                    call.args[0] > 0 && call.returnValue == call.args[0];
            })) frontier = "parent_wait4_not_reaped";
    }

    if (frontierPc == 0) {
        frontierPc = cpu.getPC();
        frontierPrivilege = cpu.privilege();
        const auto translated = cpu.translateFetch(frontierPc, 4);
        std::array<uint8_t, 4> bytes{};
        if (translated.ok && cpu.readPhysical(translated.paddr, bytes.data(), bytes.size())) {
            frontierRaw = static_cast<uint32_t>(bytes[0]) |
                (static_cast<uint32_t>(bytes[1]) << 8) |
                (static_cast<uint32_t>(bytes[2]) << 16) |
                (static_cast<uint32_t>(bytes[3]) << 24);
            frontierInstruction = decoder.Disassemble(decoder.Decode(frontierRaw));
        }
    }

    for (auto& call : syscalls) {
        if (call.number != 64 || !call.outputObserved || call.outputBytes == 0) continue;
        uint64_t matchedBytes = 0;
        bool valid = true;
        for (const auto& event : uartObserver.observations()) {
            if (event.uartIndex != 0 || event.uartOutputOffset < call.outputOffset ||
                event.uartOutputOffset >= call.outputOffset + call.outputBytes) continue;
            ++matchedBytes;
            valid = valid && event.afterLinuxHandoff &&
                event.privilege == PrivilegeMode::Supervisor &&
                event.origin == riscv_test::UartTxOrigin::LinuxSupervisorAfterHandoff &&
                event.matchedMmioEvent && event.matchedStep &&
                event.mmioAddress == 0x10000000ULL;
        }
        call.uartBytes = matchedBytes;
        call.uartProvenanceValid = valid && matchedBytes == call.outputBytes;
    }

    const auto callExists = [&](uint64_t number, uint64_t pid) {
        return std::any_of(syscalls.begin(), syscalls.end(), [&](const auto& call) {
            return call.number == number &&
#if defined(RISCV32_COMMAND_LAUNCHER)
                call.callerPid == pid;
#else
                TaskPid(tasks, call.taskPointer) == pid;
#endif
        });
    };
    const auto callReturned = [&](uint64_t number, uint64_t pid, uint64_t value) {
        return std::any_of(syscalls.begin(), syscalls.end(), [&](const auto& call) {
            return call.number == number &&
#if defined(RISCV32_COMMAND_LAUNCHER)
                call.callerPid == pid &&
#else
                TaskPid(tasks, call.taskPointer) == pid &&
#endif
                call.returnedToUser && call.returnValue == value;
        });
    };
    const auto findCall = [&](uint64_t number, uint64_t pid,
                              uint64_t firstArg = UINT64_MAX) -> const SyscallEvent* {
        const auto found = std::find_if(syscalls.begin(), syscalls.end(),
            [&](const auto& call) {
                return call.number == number &&
#if defined(RISCV32_COMMAND_LAUNCHER)
                    call.callerPid == pid &&
#else
                    TaskPid(tasks, call.taskPointer) == pid &&
#endif
                    (firstArg == UINT64_MAX || call.args[0] == firstArg);
            });
        return found == syscalls.end() ? nullptr : &*found;
    };
    uint32_t expectedFirstUserRaw = 0;
    const uint64_t programHeaderOffset = Le64(independentElf, 32);
    const uint16_t programHeaderEntrySize = Le16(independentElf, 54);
    const uint16_t programHeaderCount = Le16(independentElf, 56);
    for (uint16_t index = 0; index < programHeaderCount; ++index) {
        const uint64_t header = programHeaderOffset +
            static_cast<uint64_t>(index) * programHeaderEntrySize;
        if (header + 56 > independentElf.size() || Le32(independentElf, header) != 1 ||
            (Le32(independentElf, header + 4) & 1U) == 0) continue;
        const uint64_t virtualAddress = Le64(independentElf, header + 16);
        const uint64_t fileSize = Le64(independentElf, header + 32);
        if (archivePlan.plan.elfEntry < virtualAddress ||
            archivePlan.plan.elfEntry >= virtualAddress + fileSize) continue;
        const uint64_t offset = Le64(independentElf, header + 8) +
            archivePlan.plan.elfEntry - virtualAddress;
        if (offset + 4 <= independentElf.size())
            expectedFirstUserRaw = Le32(independentElf, offset);
        break;
    }
    const SyscallEvent* cloneCall = findCall(220, 1);
#if defined(RISCV32_COMMAND_LAUNCHER)
    const uint64_t firstChildPid = cloneCall == nullptr ? UINT64_MAX : cloneCall->returnValue;
    const SyscallEvent* childExitCall = cloneCall == nullptr ? nullptr :
        findCall(93, firstChildPid);
#else
    const SyscallEvent* childExitCall = childTaskPointer == 0 ? nullptr :
        findCall(93, TaskPid(tasks, childTaskPointer));
#endif
    const SyscallEvent* waitedChildCall = cloneCall == nullptr ? nullptr :
        findCall(260, 1, cloneCall->returnValue);
    const bool parentFirstInstructionValid = firstUserPc == archivePlan.plan.elfEntry &&
        firstUserRaw != 0 && firstUserRaw == expectedFirstUserRaw &&
        firstUserRetired > 0 && tasks.contains(parentTaskPointer) &&
        tasks[parentTaskPointer].firstUserInstructionCaptured &&
        tasks[parentTaskPointer].firstUserRaw == expectedFirstUserRaw;
    const TaskEvidence emptyTaskEvidence{};
#if defined(RISCV32_COMMAND_LAUNCHER)
    const auto childEvidenceForRun = [&](size_t index, uint64_t taskPointer)
        -> const TaskEvidence& {
        if (index < r32ReapedChildEvidence.size())
            return r32ReapedChildEvidence[index];
        if (tasks.contains(taskPointer)) return tasks.at(taskPointer);
        return emptyTaskEvidence;
    };
    const TaskEvidence& firstChildFinalEvidence =
        childEvidenceForRun(0, childTaskPointer);
    const TaskEvidence& secondChildFinalEvidence =
        childEvidenceForRun(1, secondChildTaskPointer);
#else
    const TaskEvidence& firstChildFinalEvidence = tasks.contains(childTaskPointer)
        ? tasks.at(childTaskPointer) : emptyTaskEvidence;
#endif
    const bool cloneArgsValid = cloneCall != nullptr && cloneCall->ecallPc == cloneEcallPc &&
        cloneCall->args[0] == 17 && cloneCall->args[1] == 0 &&
        cloneCall->args[2] == 0 && cloneCall->args[3] == 0 && cloneCall->args[4] == 0 &&
        cloneCall->trapDeliveredToSupervisor && cloneCall->dispatchPc != 0 &&
        cloneCall->dispatchSymbol == "__riscv_sys_clone" &&
        cloneCall->returnedToUser && static_cast<int64_t>(cloneCall->returnValue) > 0 &&
        cloneTaskPointer == parentTaskPointer;
#if defined(RISCV32_COMMAND_LAUNCHER)
    const bool taskIdentitiesValid = parentTaskPointer != 0 && childTaskPointer != 0 &&
        parentTaskPointer != childTaskPointer && tasks.contains(parentTaskPointer) &&
        tasks.contains(childTaskPointer) && tasks[parentTaskPointer].pid == 1 &&
        firstChildFinalEvidence.pid > 1 && firstChildFinalEvidence.parentPid == 1 &&
        cloneCall != nullptr && cloneCall->returnValue == firstChildFinalEvidence.pid &&
        firstChildFinalEvidence.cloneReturnZero && cloneChildResumeValue == 0 &&
        firstChildFinalEvidence.firstUserPc == cloneResumePc &&
        firstChildFinalEvidence.firstUserA0 == 0;
    const bool taskRetirementValid = tasks.contains(parentTaskPointer) &&
        tasks.contains(childTaskPointer) &&
        tasks[parentTaskPointer].userInstructions > 0 &&
        firstChildFinalEvidence.userInstructions > 0;
#else
    const bool taskIdentitiesValid = parentTaskPointer != 0 && childTaskPointer != 0 &&
        parentTaskPointer != childTaskPointer && tasks.contains(parentTaskPointer) &&
        tasks.contains(childTaskPointer) && tasks[parentTaskPointer].pid == 1 &&
        tasks[childTaskPointer].pid > 1 && tasks[childTaskPointer].parentPid == 1 &&
        cloneCall != nullptr && cloneCall->returnValue == tasks[childTaskPointer].pid &&
        tasks[childTaskPointer].cloneReturnZero && cloneChildResumeValue == 0 &&
        tasks[childTaskPointer].firstUserPc == cloneResumePc &&
        tasks[childTaskPointer].firstUserA0 == 0;
    const bool taskRetirementValid = tasks.contains(parentTaskPointer) &&
        tasks.contains(childTaskPointer) &&
        tasks[parentTaskPointer].userInstructions > 0 &&
        tasks[childTaskPointer].userInstructions > 0;
#endif
    const bool cowValueSemantics = initialCowRead && initialCowValue == kParentCowValue &&
        childPreCowRead && childInitialValue == kParentCowValue && childPostCowRead &&
        childReadbackValue == kChildCowValue && parentPostWaitCowRead &&
        parentPostWaitValue == kParentCowValue;
    const bool cowPhysicalIsolation = initialCowPaddr != 0 && childPreCowPaddr != 0 &&
        childPostCowPaddr != 0 && parentPostWaitCowPaddr != 0 &&
        childPostCowPaddr != parentPostWaitCowPaddr;
    const auto markerWrite = [&](uint64_t pid, std::string_view marker) {
        return std::find_if(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 64 &&
#if defined(RISCV32_COMMAND_LAUNCHER)
                call.callerPid == pid &&
#else
                TaskPid(tasks, call.taskPointer) == pid &&
#endif
                call.userBuffer == marker && call.returnedToUser &&
                call.returnValue == marker.size() && call.outputObserved &&
                call.uartProvenanceValid;
        }) != syscalls.end();
    };
    const auto childCowFault = std::find_if(cowFaults.begin(), cowFaults.end(),
        [&](const CowFaultEvent& fault) {
            return fault.taskPointer == childTaskPointer && fault.stval == cowValueVa &&
                fault.pc == childCowStorePc && fault.origin == PrivilegeMode::User;
        });
    const bool cowFaultValid = childCowFault != cowFaults.end();
#if defined(RISCV32_COMMAND_LAUNCHER)
    const bool childExitValid = childExitCall != nullptr &&
        childExitCall->ecallPc == childExitEcallPc && childExitCall->args[0] == kChildExitCode &&
        childExitCall->trapDeliveredToSupervisor &&
        childExitCall->nonReturning && childExitCall->exitKernelPath &&
        firstChildFinalEvidence.exitPathObserved &&
        firstChildFinalEvidence.exitCode == kChildExitCode &&
        firstChildFinalEvidence.userInstructionsAfterExit == 0;
#else
    const bool childExitValid = childExitCall != nullptr &&
        childExitCall->ecallPc == childExitEcallPc && childExitCall->args[0] == kChildExitCode &&
        childExitCall->trapDeliveredToSupervisor &&
        childExitCall->nonReturning && childExitCall->exitKernelPath &&
        tasks[childTaskPointer].exitPathObserved &&
        tasks[childTaskPointer].exitCode == kChildExitCode &&
        tasks[childTaskPointer].userInstructionsAfterExit == 0;
#endif
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
#if defined(RISCV32_COMMAND_LAUNCHER)
    const SyscallEvent* execCall = childTaskPointer == 0 ? nullptr :
        findCall(221, firstChildPid);
#else
    const SyscallEvent* execCall = childTaskPointer == 0 ? nullptr :
        findCall(221, TaskPid(tasks, childTaskPointer));
#endif
    uint32_t expectedChildFirstRaw = 0;
    const bool childEntryFileBacked = archiveChild != archivePlan.plan.entries.end() &&
        ElfInstructionAt(archiveChild->data, childImageEntry, expectedChildFirstRaw);
    const auto instructionPageFault = [&](uint64_t taskPointer, uint64_t address) {
        return std::find_if(lifecycleTraps.begin(), lifecycleTraps.end(),
            [&](const TrapEvent& trap) {
                return trap.taskPointer == taskPointer && trap.pc == address &&
                    trap.tval == address &&
                    trap.cause == static_cast<uint64_t>(TrapCause::InstructionPageFault);
            });
    };
    const auto faultResolvedByLinux = [&](uint64_t taskPointer,
                                          const TrapEvent* fault,
                                          const UserInstructionEvent* retiredFetch) {
        if (fault == nullptr || retiredFetch == nullptr ||
            retiredFetch->retired <= fault->retired) return false;
        const auto kernelEventBetween = [&](std::string_view name) {
            return std::any_of(lifecycleKernelEvents.begin(), lifecycleKernelEvents.end(),
                [&](const KernelEvent& event) {
                    return event.name == name && event.taskPointer == taskPointer &&
                        event.retired > fault->retired &&
                        event.retired < retiredFetch->retired;
                });
        };
        return kernelEventBetween("do_page_fault") &&
            kernelEventBetween("handle_mm_fault");
    };
    const TrapEvent* initialCodeFault = nullptr;
    const UserInstructionEvent* initialCodeFetch = nullptr;
    if (firstUserTaskPointer != 0 && firstUserPc != 0) {
        const auto foundFault = instructionPageFault(firstUserTaskPointer, firstUserPc);
        if (foundFault != lifecycleTraps.end()) initialCodeFault = &*foundFault;
        const auto foundFetch = std::find_if(userInstructionTrace.begin(),
            userInstructionTrace.end(), [&](const UserInstructionEvent& event) {
                return event.taskPointer == firstUserTaskPointer &&
                    event.pc == firstUserPc && event.raw == firstUserRaw;
            });
        if (foundFetch != userInstructionTrace.end()) initialCodeFetch = &*foundFetch;
    }
    const bool initialCodeDemandFaultResolved =
        firstUserRetryTranslationCaptured && firstUserRetryTranslationOk &&
        firstUserRetryCodeWalk.size() == 3 &&
        faultResolvedByLinux(firstUserTaskPointer, initialCodeFault, initialCodeFetch);
    const TrapEvent* postExecCodeFault = nullptr;
    const UserInstructionEvent* postExecCodeFetch = nullptr;
    if (childTaskPointer != 0) {
        const auto foundFault = instructionPageFault(childTaskPointer, childImageEntry);
        if (foundFault != lifecycleTraps.end()) postExecCodeFault = &*foundFault;
        const auto foundFetch = std::find_if(userInstructionTrace.begin(),
            userInstructionTrace.end(), [&](const UserInstructionEvent& event) {
                return event.taskPointer == childTaskPointer &&
                    event.pc == childImageEntry && event.raw == expectedChildFirstRaw &&
                    event.image == "child_post_exec";
            });
        if (foundFetch != userInstructionTrace.end()) postExecCodeFetch = &*foundFetch;
    }
    const bool postExecCodeDemandFaultResolved = tasks.contains(childTaskPointer) &&
        firstChildFinalEvidence.postExecRetryTranslationCaptured &&
        firstChildFinalEvidence.postExecRetryTranslationOk &&
        firstChildFinalEvidence.postExecRetryCodeWalk.size() == 3 &&
        faultResolvedByLinux(childTaskPointer, postExecCodeFault, postExecCodeFetch);
    const bool pageWalkAuditValid = (firstUserTranslationOk ||
                                     initialCodeDemandFaultResolved) &&
        (tasks.contains(childTaskPointer) &&
         (firstChildFinalEvidence.postExecFirstTranslationOk ||
          postExecCodeDemandFaultResolved));
    const bool execveArgsValid = execCall != nullptr &&
        execCall->ecallPc == execveEcallPc &&
        execCall->taskPointer == childTaskPointer &&
        execCall->args[0] != 0 && execCall->args[1] != 0 && execCall->args[2] != 0 &&
        execCall->path == kExecPath &&
        execCall->argv == std::vector<std::string>{kExecPath, kExecArgument} &&
        execCall->envp == std::vector<std::string>{kExecEnvironment} &&
        execCall->argvNullTerminated && execCall->envpNullTerminated &&
        execCall->trapDeliveredToSupervisor && execCall->dispatchPc != 0 &&
        execCall->dispatchSymbol == "__riscv_sys_execve";
    uint32_t expectedOldResumeRaw = 0;
    const bool oldResumeFileBacked = execveOldResumeFetchOk &&
        ElfInstructionAt(independentElf, execveOldResumePc, expectedOldResumeRaw) &&
        execveOldResumeRaw == expectedOldResumeRaw;
#if defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    const bool expectedFirstChildPid = execveChildPidBefore > 1;
#else
    const bool expectedFirstChildPid = execveChildPidBefore == 21;
#endif
    const bool processIdentityPreserved = execCall != nullptr &&
        execveTaskPointer == childTaskPointer && execCall->taskPointer == childTaskPointer &&
        execCall->returnedTaskPointer == childTaskPointer &&
        expectedFirstChildPid &&
#if defined(RISCV32_COMMAND_LAUNCHER)
        execCall->callerPid == execveChildPidBefore &&
        firstChildFinalEvidence.pid == execveChildPidBefore &&
#else
        TaskPid(tasks, childTaskPointer) == execveChildPidBefore &&
#endif
        execveParentPidBefore == 1 &&
        firstChildFinalEvidence.parentPid == 1 &&
        std::any_of(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 173 && call.taskPointer == childTaskPointer &&
                call.retiredAtEcall > execCall->retiredAtReturn &&
                call.returnedToUser && call.returnValue == 1;
        });
    const bool processImageReplaced = execCall != nullptr && tasks.contains(childTaskPointer) &&
        childEntryFileBacked && oldResumeFileBacked &&
        childImageEntry != archivePlan.plan.elfEntry &&
        execCall->returnedToUser && execCall->returnedToNewImage &&
        execCall->returnPc == childImageEntry &&
        firstChildFinalEvidence.postExecTaskPointer == execCall->taskPointer &&
        firstChildFinalEvidence.postExecFirstPc == childImageEntry &&
        firstChildFinalEvidence.postExecFirstRaw == expectedChildFirstRaw &&
        firstChildFinalEvidence.postExecUserInstructions >= 8 &&
        firstChildFinalEvidence.postExecFetchOk && !oldImageResumeAfterExec;
    const bool argvStackValid = tasks.contains(childTaskPointer) &&
        firstChildFinalEvidence.postExecFirstSp != 0 &&
        (firstChildFinalEvidence.postExecFirstSp & 0xFULL) == 0 &&
        postExecArgvValidatedObserved &&
        postExecArgc == 2 && postExecArgv == std::vector<std::string>{kExecPath, kExecArgument} &&
        postExecEnvp == std::vector<std::string>{kExecEnvironment} &&
        postExecArgvPointers.size() == 3 && postExecArgvPointers[0] != 0 &&
        postExecArgvPointers[1] != 0 && postExecArgvPointers[2] == 0 &&
        postExecEnvpPointers.size() == 2 && postExecEnvpPointers[0] != 0 &&
        postExecEnvpPointers[1] == 0 &&
        postExecArgvNullTerminated && postExecEnvpNullTerminated &&
        firstChildFinalEvidence.postExecStackReadable;
    const bool postExecSyscallsValid = execCall != nullptr &&
        std::any_of(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 172 && call.taskPointer == childTaskPointer &&
                call.retiredAtEcall > execCall->retiredAtReturn && call.returnedToUser &&
                call.returnValue == execCall->callerPid;
        }) &&
        std::any_of(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 56 && call.taskPointer == childTaskPointer &&
                call.retiredAtEcall > execCall->retiredAtReturn &&
                call.path == kSerialPath && call.returnedToUser &&
                static_cast<int64_t>(call.returnValue) >= 0;
        }) && markerWrite(firstChildPid, kExecMarker) &&
        childExitValid;
    const auto childExecKernelEvent = [&](std::string_view name) {
        return std::any_of(lifecycleKernelEvents.begin(), lifecycleKernelEvents.end(),
            [&](const KernelEvent& event) {
                return event.name == name && event.taskPointer == childTaskPointer;
            });
    };
    const bool preExecElfInstructionRetired = execCall != nullptr &&
        std::any_of(userInstructionTrace.begin(), userInstructionTrace.end(),
            [&](const UserInstructionEvent& event) {
                uint32_t expectedRaw = 0;
                return event.taskPointer == childTaskPointer &&
                    event.image == "child_pre_exec" && event.raw != 0 &&
                    event.retired < execCall->retiredAtEcall &&
                    event.pc < execCall->ecallPc &&
                    ElfInstructionAt(independentElf, event.pc, expectedRaw) &&
                    event.raw == expectedRaw;
            });
    const bool execKernelPathValid = execCall != nullptr &&
        (childExecKernelEvent("load_elf_binary") || childExecKernelEvent("elf_map") ||
         childExecKernelEvent("setup_arg_pages")) &&
        childExecKernelEvent("start_thread") && preExecElfInstructionRetired;
    const bool execMarkerValid = markerWrite(firstChildPid, kExecMarker);
#else
    const bool execveArgsValid = true;
    const bool processIdentityPreserved = true;
    const bool processImageReplaced = true;
    const bool argvStackValid = true;
    const bool postExecSyscallsValid = true;
    const bool execKernelPathValid = true;
    const bool execMarkerValid = true;
    const bool pageWalkAuditValid = true;
#endif
    const bool wait4Valid = waitedChildCall != nullptr &&
        waitedChildCall->ecallPc == wait4EcallPc &&
        waitedChildCall->args[0] == cloneCall->returnValue &&
        waitedChildCall->args[1] == waitStatusVa && waitedChildCall->args[2] == 0 &&
        waitedChildCall->args[3] == 0 &&
        waitedChildCall->trapDeliveredToSupervisor &&
        waitedChildCall->dispatchPc != 0 &&
        waitedChildCall->dispatchSymbol == "__riscv_sys_wait4" &&
        waitedChildCall->returnedToUser &&
        waitedChildCall->returnValue == cloneCall->returnValue &&
        waitStatusRead && parentWaitStatus == kExpectedWaitStatus;
    const auto noChildWait = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 260 && TaskPid(tasks, call.taskPointer) == 1 &&
                call.args[0] == UINT64_MAX && call.args[2] == 1 &&
                call.returnedToUser && call.returnValue == UINT64_MAX - 9U;
        });
    const bool noChildRemains = noChildWait != syscalls.end();
    const bool waitBlockedOnRunnableChild = std::any_of(lifecycleSwitches.begin(), lifecycleSwitches.end(),
        [&](const TaskSwitchEvent& transition) {
            return transition.previousTask == parentTaskPointer &&
                transition.nextTask == childTaskPointer && transition.returned &&
                transition.whileParentWait4Active && transition.childWasStillAlive &&
                transition.tpBefore == parentTaskPointer && transition.tpAfter == childTaskPointer &&
                firstChildFinalEvidence.retFromForkObserved &&
                firstChildFinalEvidence.forkReturnSretObserved;
        });
    const bool switchedBackToParent = std::any_of(lifecycleSwitches.begin(), lifecycleSwitches.end(),
        [&](const TaskSwitchEvent& transition) {
            return transition.parentWait4ActiveOnResume &&
                transition.nextTask == parentTaskPointer && transition.returned &&
                transition.tpAfter == parentTaskPointer && childExitCall != nullptr &&
                transition.retired > childExitCall->retiredAtEcall &&
                waitedChildCall != nullptr &&
                transition.retired < waitedChildCall->retiredAtReturn;
        });
    const bool parentInitMarkerValid = markerWrite(1, kParentMarker);
    const bool childMarkerValid = childTaskPointer != 0 &&
        markerWrite(firstChildPid, kPreExecMarker);
    const bool parentSuccessMarkerValid = markerWrite(1, kParentSuccessMarker);
    const bool parentRemainedAlive = callReturned(172, 1, 1) &&
        std::any_of(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 124 && TaskPid(tasks, call.taskPointer) == 1 &&
                call.returnedToUser && call.returnValue == 0 &&
                call.retiredAtEcall > (waitedChildCall == nullptr ? 0 :
                                       waitedChildCall->retiredAtEcall);
        });
    const bool cloneKernelPathValid = kernelEventCounts["copy_process"] > 0 &&
        kernelEventCounts["copy_page_range"] > 0 && kernelEventCounts["ret_from_fork"] > 0 &&
        kernelEventCounts["__switch_to"] > 0 && tasks.contains(childTaskPointer) &&
        firstChildFinalEvidence.retFromForkObserved &&
        firstChildFinalEvidence.forkReturnSretObserved;
    const bool cowSv39Valid = !childPreCowWalk.empty() && !childPostCowWalk.empty() &&
        !parentPostWaitWalk.empty() && PageWalkLeafHas(childPreCowWalk, 0x10ULL | 0x2ULL) &&
        PageWalkLeafHas(childPostCowWalk, 0x10ULL | 0x4ULL | 0x2ULL) &&
        PageWalkLeafHas(parentPostWaitWalk, 0x10ULL | 0x4ULL | 0x2ULL) &&
        tasks.contains(parentTaskPointer) && tasks.contains(childTaskPointer) &&
        tasks[parentTaskPointer].firstUserSatp != firstChildFinalEvidence.firstUserSatp;
    const bool syscallsValid = callExists(172, 1) && callExists(56, 1) &&
        callExists(220, 1) && callExists(260, 1) && callExists(93,
#if defined(RISCV32_COMMAND_LAUNCHER)
            firstChildPid)
#else
            childTaskPointer == 0 ? UINT64_MAX : TaskPid(tasks, childTaskPointer))
#endif
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
        && callExists(221,
#if defined(RISCV32_COMMAND_LAUNCHER)
                      firstChildPid)
#else
                      childTaskPointer == 0 ? UINT64_MAX :
                          TaskPid(tasks, childTaskPointer))
#endif
#endif
        ;
#if defined(RISCV29_REPEAT)
    const uint64_t firstChildPid = TaskPid(tasks, childTaskPointer);
    const uint64_t secondChildPid = TaskPid(tasks, secondChildTaskPointer);
    const auto secondCloneCallIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 220 && call.taskPointer == parentTaskPointer &&
                call.ecallPc == secondCloneEcallPc;
        });
    const SyscallEvent* secondCloneCall = secondCloneCallIt == syscalls.end()
        ? nullptr : &*secondCloneCallIt;
    const auto failedExecCallIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 221 && call.taskPointer == secondChildTaskPointer &&
                call.ecallPc == failedExecveEcallPc;
        });
    const SyscallEvent* failedExecCall = failedExecCallIt == syscalls.end()
        ? nullptr : &*failedExecCallIt;
    const auto secondExitCallIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 93 && call.taskPointer == secondChildTaskPointer;
        });
    const SyscallEvent* secondExitCall = secondExitCallIt == syscalls.end()
        ? nullptr : &*secondExitCallIt;
    const auto secondWaitCallIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 260 && call.taskPointer == parentTaskPointer &&
                call.args[0] == secondChildPid;
        });
    const SyscallEvent* secondWaitCall = secondWaitCallIt == syscalls.end()
        ? nullptr : &*secondWaitCallIt;
    const bool secondCloneArgsValid = secondCloneCall != nullptr &&
        secondCloneCall->args[0] == 17 && secondCloneCall->args[1] == 0 &&
        secondCloneCall->args[2] == 0 && secondCloneCall->args[3] == 0 &&
        secondCloneCall->args[4] == 0 && secondCloneCall->trapDeliveredToSupervisor &&
        secondCloneCall->dispatchPc != 0 &&
        secondCloneCall->dispatchSymbol == "__riscv_sys_clone" &&
        secondCloneCall->returnedToUser &&
        static_cast<int64_t>(secondCloneCall->returnValue) > 0 &&
        secondCloneCall->returnValue == secondChildPid &&
        secondChildTaskPointer != 0 && secondCloneChildResumeValue == 0;
    const bool secondChildIdentityValid = secondChildTaskPointer != 0 &&
        secondChildTaskPointer != parentTaskPointer &&
        secondChildTaskPointer != childTaskPointer && secondChildPid > 1 &&
        secondChildPid != firstChildPid && tasks.contains(secondChildTaskPointer) &&
        tasks[secondChildTaskPointer].parentPid == 1 &&
        tasks[secondChildTaskPointer].firstUserPc == secondCloneResumePc &&
        tasks[secondChildTaskPointer].firstUserA0 == 0 &&
        tasks[secondChildTaskPointer].cloneReturnZero &&
        tasks[secondChildTaskPointer].retFromForkObserved &&
        tasks[secondChildTaskPointer].forkReturnSretObserved;
    const bool secondChildRetired = secondChildIdentityValid &&
        tasks[secondChildTaskPointer].userInstructions > 0;
    const bool failedExecArgsValid = failedExecCall != nullptr &&
        failedExecCall->path == kFailedExecPath &&
        failedExecCall->args[0] != 0 && failedExecCall->args[1] != 0 &&
        failedExecCall->args[2] != 0 &&
        failedExecCall->argv == std::vector<std::string>{
            kFailedExecPath, kFailedExecArgument} &&
        failedExecCall->envp == std::vector<std::string>{kFailedExecEnvironment} &&
        failedExecCall->argvNullTerminated && failedExecCall->envpNullTerminated &&
        failedExecCall->trapDeliveredToSupervisor && failedExecCall->dispatchPc != 0 &&
        failedExecCall->dispatchSymbol == "__riscv_sys_execve" &&
        failedExecveTaskPointer == secondChildTaskPointer &&
        failedExecveCallerPid == secondChildPid && failedExecveParentPid == 1 &&
        failedExecveCallerPc == failedExecveEcallPc;
    const auto secondExecKernelEvent = [&](std::string_view name) {
        return failedExecCall != nullptr && std::any_of(
            lifecycleKernelEvents.begin(), lifecycleKernelEvents.end(),
            [&](const KernelEvent& event) {
                return event.name == name && event.taskPointer == secondChildTaskPointer &&
                    event.retired > failedExecCall->retiredAtEcall &&
                    event.retired < failedExecCall->retiredAtReturn;
            });
    };
    const size_t secondExecLookupSteps = failedExecCall == nullptr ? 0 : std::count_if(
        lifecycleKernelEvents.begin(), lifecycleKernelEvents.end(),
        [&](const KernelEvent& event) {
            return event.name == "lookup_fast" &&
                event.taskPointer == secondChildTaskPointer &&
                event.retired > failedExecCall->retiredAtEcall &&
                event.retired < failedExecCall->retiredAtReturn;
        });
    const bool missingPathLookupObserved = secondExecKernelEvent("getname_flags") &&
        secondExecKernelEvent("do_open_execat") && secondExecLookupSteps >= 2;
    const bool noElfLoadForFailedExec = failedExecCall != nullptr &&
        std::none_of(lifecycleKernelEvents.begin(), lifecycleKernelEvents.end(),
            [&](const KernelEvent& event) {
                return event.taskPointer == secondChildTaskPointer &&
                    event.retired > failedExecCall->retiredAtEcall &&
                    event.retired < failedExecCall->retiredAtReturn &&
                    (event.name == "load_elf_binary" || event.name == "begin_new_exec" ||
                     event.name == "start_thread" || event.name == "elf_map" ||
                     event.name == "setup_arg_pages");
            });
    const bool failedExecErrorReturned = failedExecCall != nullptr &&
        failedExecCall->returnedToUser &&
        static_cast<int64_t>(failedExecCall->returnValue) == -2 &&
        failedExecCall->returnPc == failedExecveResumePc &&
        failedExecCall->returnedTaskPointer == secondChildTaskPointer &&
        failedExecveReturnedToOriginalTask && failedExecveReturnValue == UINT64_MAX - 1U &&
        failedExecveReturnPc == failedExecveExpectedResumePc &&
        failedExecveReturnSp == failedExecveCallerSp &&
        failedExecveReturnTp == failedExecveCallerTp &&
        failedExecveReturnSatp == failedExecveCallerSatp;
    const auto recoveryStackInstruction = [&](uint64_t address) {
        return std::find_if(userInstructionTrace.begin(), userInstructionTrace.end(),
            [&](const UserInstructionEvent& event) {
                return event.taskPointer == secondChildTaskPointer &&
                    event.pc == address && event.image == "second_child_original_image";
            });
    };
    const auto recoveryStackStore = recoveryStackInstruction(recoveryStackStorePc);
    const auto recoveryStackLoad = recoveryStackInstruction(recoveryStackLoadPc);
    const auto recoveryStackRestore = recoveryStackInstruction(recoveryStackRestorePc);
    uint32_t expectedStackStoreRaw = 0;
    uint32_t expectedStackLoadRaw = 0;
    uint32_t expectedStackRestoreRaw = 0;
    const bool failedExecStackUseValid = failedExecErrorReturned &&
        recoveryStackStore != userInstructionTrace.end() &&
        recoveryStackLoad != userInstructionTrace.end() &&
        recoveryStackRestore != userInstructionTrace.end() &&
        recoveryStackStore->sp != 0 && recoveryStackStore->sp + 16U == failedExecveCallerSp &&
        recoveryStackLoad->sp == recoveryStackStore->sp &&
        recoveryStackRestore->sp == recoveryStackStore->sp &&
        ElfInstructionAt(independentElf, recoveryStackStorePc, expectedStackStoreRaw) &&
        recoveryStackStore->raw == expectedStackStoreRaw &&
        ElfInstructionAt(independentElf, recoveryStackLoadPc, expectedStackLoadRaw) &&
        recoveryStackLoad->raw == expectedStackLoadRaw &&
        ElfInstructionAt(independentElf, recoveryStackRestorePc, expectedStackRestoreRaw) &&
        recoveryStackRestore->raw == expectedStackRestoreRaw;
    uint32_t expectedFailedResumeRaw = 0;
    const bool failedExecOriginalImageResumed = failedExecErrorReturned &&
        failedExecStackUseValid &&
        failedExecveResumeObserved && failedExecveResumeSp == failedExecveCallerSp &&
        failedExecveResumeA0 == UINT64_MAX - 1U &&
        ElfInstructionAt(independentElf, failedExecveResumePc, expectedFailedResumeRaw) &&
        failedExecveResumeRaw == expectedFailedResumeRaw &&
        std::any_of(userInstructionTrace.begin(), userInstructionTrace.end(),
            [&](const UserInstructionEvent& event) {
                return event.taskPointer == secondChildTaskPointer &&
                    event.pc == failedExecveResumePc &&
                    event.raw == expectedFailedResumeRaw &&
                    event.image == "second_child_original_image";
            }) &&
        std::none_of(userInstructionTrace.begin(), userInstructionTrace.end(),
            [&](const UserInstructionEvent& event) {
                return event.taskPointer == secondChildTaskPointer &&
                    event.pc == childImageEntry;
            });
    const bool failedExecIdentityPreserved = failedExecveTaskPointer == secondChildTaskPointer &&
        TaskPid(tasks, secondChildTaskPointer) == failedExecveCallerPid &&
        tasks[secondChildTaskPointer].parentPid == failedExecveParentPid &&
        failedExecveParentPid == 1 && failedExecveCallerSatp != 0 &&
        failedExecveReturnSatp == failedExecveCallerSatp;
    const auto secondChildGetpidAfterFailure = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 172 && call.taskPointer == secondChildTaskPointer &&
                call.retiredAtEcall > (failedExecCall == nullptr ? 0 :
                                        failedExecCall->retiredAtReturn) &&
                call.returnedToUser && call.returnValue == secondChildPid;
        });
    const auto secondChildGetppidAfterFailure = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 173 && call.taskPointer == secondChildTaskPointer &&
                call.retiredAtEcall > (failedExecCall == nullptr ? 0 :
                                        failedExecCall->retiredAtReturn) &&
                call.returnedToUser && call.returnValue == 1;
        });
    const auto secondChildRecoveryWrite = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 64 && call.taskPointer == secondChildTaskPointer &&
                call.userBuffer == kRecoveryMarker && call.returnedToUser &&
                call.returnValue == sizeof(kRecoveryMarker) - 1U && call.outputObserved &&
                call.uartProvenanceValid &&
                call.retiredAtEcall > (failedExecCall == nullptr ? 0 :
                                        failedExecCall->retiredAtReturn);
        });
    const bool secondChildSyscallsValid = secondChildGetpidAfterFailure != syscalls.end() &&
        secondChildGetppidAfterFailure != syscalls.end() &&
        secondChildRecoveryWrite != syscalls.end() &&
        markerWrite(secondChildPid, kSecondPreExecMarker);
    const bool secondSentinelPreserved = secondParentSentinelInitialReadable &&
        secondParentSentinelReadable && secondParentSentinelInitial == 0x29aabbcc &&
        secondParentSentinel == secondParentSentinelInitial &&
        secondChildSentinelBeforeReadable && secondChildSentinelBefore == 0x29aabbcc &&
        !secondChildSentinelInitiallyWritable && secondChildSentinelAfterReadable &&
        secondChildSentinelAfter == 0x29998877 && failedExecveSentinelBeforeReadable &&
        failedExecveSentinelBefore == 0x29998877 && failedExecveSentinelAfterReadable &&
        failedExecveSentinelAfter == failedExecveSentinelBefore &&
        failedExecveSentinelBeforePaddr == failedExecveSentinelAfterPaddr &&
        secondChildSentinelAfterPaddr != secondParentSentinelPaddr &&
        secondParentSentinelPaddr != 0 && secondChildSentinelAfterPaddr != 0;
    const auto secondSentinelCowFault = std::find_if(cowFaults.begin(), cowFaults.end(),
        [&](const CowFaultEvent& fault) {
            return fault.taskPointer == secondChildTaskPointer &&
                fault.stval == privateSentinelVa && fault.pc == privateSentinelStorePc &&
                fault.origin == PrivilegeMode::User;
        });
    const bool secondSentinelCowValid = secondSentinelCowFault != cowFaults.end();
    const bool secondChildExitValid = secondExitCall != nullptr &&
        secondExitCall->ecallPc == secondChildExitEcallPc &&
        secondExitCall->args[0] == kSecondChildExitCode &&
        secondExitCall->trapDeliveredToSupervisor && secondExitCall->nonReturning &&
        secondExitCall->exitKernelPath && tasks[secondChildTaskPointer].exitPathObserved &&
        tasks[secondChildTaskPointer].exitCode == kSecondChildExitCode &&
        tasks[secondChildTaskPointer].userInstructionsAfterExit == 0;
    const bool secondWait4Valid = secondWaitCall != nullptr &&
        secondCloneCall != nullptr &&
        secondWaitCall->ecallPc == secondWait4EcallPc &&
        secondWaitCall->args[0] == secondCloneCall->returnValue &&
        secondWaitCall->args[1] == secondWaitStatusVa && secondWaitCall->args[2] == 0 &&
        secondWaitCall->args[3] == 0 && secondWaitCall->trapDeliveredToSupervisor &&
        secondWaitCall->dispatchSymbol == "__riscv_sys_wait4" &&
        secondWaitCall->returnedToUser &&
        secondWaitCall->returnValue == secondCloneCall->returnValue &&
        secondWaitStatusRead && parentSecondWaitStatus ==
            (kSecondChildExitCode << 8U);
    const bool secondNoChildWaitValid = noChildWait != syscalls.end() &&
        noChildWait->ecallPc == secondWaitNoChildrenPc;
    const bool secondWaitBlocked = std::any_of(lifecycleSwitches.begin(),
        lifecycleSwitches.end(), [&](const TaskSwitchEvent& transition) {
            return transition.previousTask == parentTaskPointer &&
                transition.nextTask == secondChildTaskPointer &&
                transition.whileParentWait4Active && transition.childWasStillAlive &&
                transition.tpBefore == parentTaskPointer;
        });
    const bool secondSwitchedBack = std::any_of(lifecycleSwitches.begin(),
        lifecycleSwitches.end(), [&](const TaskSwitchEvent& transition) {
            return transition.previousTask == secondChildTaskPointer &&
                transition.nextTask == parentTaskPointer && transition.returned &&
                transition.tpBefore == secondChildTaskPointer &&
                transition.tpAfter == parentTaskPointer;
        });
    const bool observerEventCapsValid = traps.size() <= kRetainedTrapLimit &&
        switches.size() <= kRetainedSwitchLimit &&
        lifecycleSwitches.size() <= 128 && lifecycleTraps.size() <= 128 &&
        kernelEvents.size() <= kRetainedKernelEventLimit &&
        lifecycleKernelEvents.size() <= 512 && userInstructionTrace.size() <= 4096 &&
        cowFaults.size() <= 64 && tlbEvents.size() <= kRetainedTlbLimit;
    const bool processRepeatProof = secondCloneArgsValid && secondChildIdentityValid &&
        secondChildRetired && failedExecArgsValid && missingPathLookupObserved &&
        noElfLoadForFailedExec && failedExecErrorReturned &&
        failedExecOriginalImageResumed && failedExecIdentityPreserved &&
        secondChildSyscallsValid && secondSentinelPreserved && secondSentinelCowValid &&
        secondChildExitValid && secondWait4Valid && secondNoChildWaitValid &&
        secondWaitBlocked && secondSwitchedBack && observerEventCapsValid &&
        markerWrite(firstChildPid, kExecMarker) &&
        markerWrite(1, kFirstReapedMarker) && markerWrite(secondChildPid, kRecoveryMarker) &&
        markerWrite(1, kSecondReapedMarker) && markerWrite(1, kBothReapedMarker) &&
        parentRemainedAlive;
#elif defined(RISCV32_COMMAND_LAUNCHER)
    const auto secondCloneIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 220 && call.taskPointer == parentTaskPointer &&
                call.ecallPc == secondCloneEcallPc;
        });
    const SyscallEvent* secondCloneCall = secondCloneIt == syscalls.end()
        ? nullptr : &*secondCloneIt;
    const uint64_t secondChildPid = secondCloneCall == nullptr ? UINT64_MAX :
        secondCloneCall->returnValue;
    const auto secondExecIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 221 && call.taskPointer == secondChildTaskPointer &&
                call.ecallPc == secondExecveEcallPc;
        });
    const SyscallEvent* secondExecCall = secondExecIt == syscalls.end()
        ? nullptr : &*secondExecIt;
    const auto secondExitIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 93 && call.taskPointer == secondChildTaskPointer &&
                secondExecCall != nullptr &&
                call.retiredAtEcall > secondExecCall->retiredAtReturn;
        });
    const SyscallEvent* secondExitCall = secondExitIt == syscalls.end()
        ? nullptr : &*secondExitIt;
    const auto secondWaitIt = std::find_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 260 && call.taskPointer == parentTaskPointer &&
                call.args[0] == secondChildPid && call.ecallPc == secondWait4EcallPc;
        });
    const SyscallEvent* secondWaitCall = secondWaitIt == syscalls.end()
        ? nullptr : &*secondWaitIt;
    const bool secondCloneArgsValid = secondCloneCall != nullptr &&
        secondCloneCall->args[0] == 17 && secondCloneCall->args[1] == 0 &&
        secondCloneCall->args[2] == 0 && secondCloneCall->args[3] == 0 &&
        secondCloneCall->args[4] == 0 && secondCloneCall->trapDeliveredToSupervisor &&
        secondCloneCall->dispatchSymbol == "__riscv_sys_clone" &&
        secondCloneCall->returnedToUser && secondCloneCall->returnValue == secondChildPid &&
        secondChildTaskPointer != 0 && secondCloneChildResumeValue == 0;
    const bool secondChildIdentityValid = secondCloneArgsValid &&
        secondChildTaskPointer != parentTaskPointer &&
        secondChildPid > 1 && tasks.contains(secondChildTaskPointer) &&
        cloneCall != secondCloneCall && secondCloneCall->retiredAtEcall >
            cloneCall->retiredAtEcall &&
        r32ReadEvents[1].cloneSyscallIndex != UINT64_MAX &&
        r32ReadEvents[5].cloneSyscallIndex != UINT64_MAX &&
        r32ReadEvents[1].cloneSyscallIndex != r32ReadEvents[5].cloneSyscallIndex &&
        secondChildFinalEvidence.parentPid == 1 &&
        secondChildFinalEvidence.firstUserPc == secondCloneResumePc &&
        secondChildFinalEvidence.firstUserA0 == 0 &&
        secondChildFinalEvidence.cloneReturnZero &&
        secondChildFinalEvidence.retFromForkObserved &&
        secondChildFinalEvidence.forkReturnSretObserved;
    uint32_t secondChildExpectedRaw = 0;
    const bool secondChildEntryFileBacked = archiveChild != archivePlan.plan.entries.end() &&
        ElfInstructionAt(archiveChild->data, childImageEntry, secondChildExpectedRaw);
    const auto secondCodeFaultIt = std::find_if(lifecycleTraps.begin(),
        lifecycleTraps.end(), [&](const TrapEvent& trap) {
            return secondExecCall != nullptr &&
                trap.taskPointer == secondChildTaskPointer &&
                trap.pc == childImageEntry && trap.tval == childImageEntry &&
                trap.cause == static_cast<uint64_t>(TrapCause::InstructionPageFault) &&
                trap.retired > secondExecCall->retiredAtEcall;
        });
    const TrapEvent* secondCodeFault = secondCodeFaultIt == lifecycleTraps.end()
        ? nullptr : &*secondCodeFaultIt;
    const auto secondCodeFetchIt = std::find_if(userInstructionTrace.begin(),
        userInstructionTrace.end(), [&](const UserInstructionEvent& event) {
            return event.taskPointer == secondChildTaskPointer &&
                event.pc == childImageEntry && event.raw == secondChildExpectedRaw &&
                event.image == "second_child_post_exec" && secondExecCall != nullptr &&
                event.retired > secondExecCall->retiredAtReturn;
        });
    const UserInstructionEvent* secondCodeFetch =
        secondCodeFetchIt == userInstructionTrace.end() ? nullptr : &*secondCodeFetchIt;
    const bool secondCodeDemandFaultResolved = tasks.contains(secondChildTaskPointer) &&
        secondChildFinalEvidence.postExecRetryTranslationCaptured &&
        secondChildFinalEvidence.postExecRetryTranslationOk &&
        secondChildFinalEvidence.postExecRetryCodeWalk.size() == 3 &&
        faultResolvedByLinux(secondChildTaskPointer, secondCodeFault, secondCodeFetch);
    const bool secondPageWalkAuditValid = tasks.contains(secondChildTaskPointer) &&
        (secondChildFinalEvidence.postExecFirstTranslationOk ||
         secondCodeDemandFaultResolved) &&
        secondChildFinalEvidence.postExecRootPteReadable &&
        secondChildFinalEvidence.postExecStackWalk.size() == 3;
    const SyscallEvent* secondExecPathCall = findCall(221, secondChildPid);
    const bool secondExecArgsValid = secondExecPathCall != nullptr &&
        secondExecPathCall == secondExecCall && secondExecCall->args[0] != 0 &&
        secondExecCall->args[1] != 0 && secondExecCall->args[2] != 0 &&
        secondExecCall->path == kExecPath &&
        secondExecCall->argv == std::vector<std::string>{kExecPath, kExecArgument} &&
        secondExecCall->envp == std::vector<std::string>{kExecEnvironment} &&
        secondExecCall->argvNullTerminated && secondExecCall->envpNullTerminated &&
        secondExecCall->trapDeliveredToSupervisor && secondExecCall->dispatchPc != 0 &&
        secondExecCall->dispatchSymbol == "__riscv_sys_execve";
    const bool secondExecImageValid = secondExecArgsValid && secondChildEntryFileBacked &&
        secondExecCall->returnedToUser && secondExecCall->returnedToNewImage &&
        secondExecCall->returnedTaskPointer == secondChildTaskPointer &&
        secondExecCall->returnPc == childImageEntry &&
        secondChildFinalEvidence.postExecTaskPointer == secondChildTaskPointer &&
        secondChildFinalEvidence.postExecFirstPc == childImageEntry &&
        secondChildFinalEvidence.postExecFirstRaw == secondChildExpectedRaw &&
        secondChildFinalEvidence.postExecUserInstructions >= 8 &&
        secondChildFinalEvidence.postExecFetchOk;
    const bool secondArgvStackValid = tasks.contains(secondChildTaskPointer) &&
        secondChildFinalEvidence.postExecFirstSp != 0 &&
        (secondChildFinalEvidence.postExecFirstSp & 0xFULL) == 0 &&
        r32SecondPostExecArgvValidated && r32SecondPostExecArgc == 2 &&
        r32SecondPostExecArgv == std::vector<std::string>{kExecPath, kExecArgument} &&
        r32SecondPostExecEnvp == std::vector<std::string>{kExecEnvironment} &&
        r32SecondPostExecArgvNullTerminated && r32SecondPostExecEnvpNullTerminated &&
        secondChildFinalEvidence.postExecStackReadable;
    const auto secondChildKernelEvent = [&](std::string_view name) {
        return std::any_of(lifecycleKernelEvents.begin(), lifecycleKernelEvents.end(),
            [&](const KernelEvent& event) {
                return event.name == name && event.taskPointer == secondChildTaskPointer &&
                    secondExecCall != nullptr &&
                    event.retired > secondExecCall->retiredAtEcall &&
                    event.retired < secondExecCall->retiredAtReturn;
            });
    };
    const bool secondExecKernelPathValid = secondExecCall != nullptr &&
        (secondChildKernelEvent("load_elf_binary") || secondChildKernelEvent("elf_map") ||
         secondChildKernelEvent("setup_arg_pages")) &&
        secondChildKernelEvent("start_thread");
    const bool secondChildMarkerValid = secondExecCall != nullptr &&
        secondExitCall != nullptr && std::any_of(syscalls.begin(), syscalls.end(),
            [&](const SyscallEvent& call) {
                return call.number == 64 && call.taskPointer == secondChildTaskPointer &&
                    call.userBuffer == kExecMarker &&
                    call.retiredAtEcall > secondExecCall->retiredAtReturn &&
                    call.retiredAtEcall < secondExitCall->retiredAtEcall &&
                    call.returnedToUser && call.outputObserved && call.uartProvenanceValid;
            });
    const bool secondChildSyscallsValid = secondExecCall != nullptr &&
        std::any_of(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 172 && call.taskPointer == secondChildTaskPointer &&
                call.retiredAtEcall > secondExecCall->retiredAtReturn &&
                call.returnedToUser && call.returnValue == secondChildPid;
        }) && std::any_of(syscalls.begin(), syscalls.end(), [&](const SyscallEvent& call) {
            return call.number == 173 && call.taskPointer == secondChildTaskPointer &&
                call.retiredAtEcall > secondExecCall->retiredAtReturn &&
                call.returnedToUser && call.returnValue == 1;
        }) &&
        secondChildMarkerValid && secondExitCall != nullptr &&
        secondExitCall->ecallPc == secondChildExitEcallPc &&
        secondExitCall->args[0] == 42 && secondExitCall->trapDeliveredToSupervisor &&
        secondExitCall->nonReturning && secondExitCall->exitKernelPath &&
        secondChildFinalEvidence.exitPathObserved &&
        secondChildFinalEvidence.exitCode == 42 &&
        secondChildFinalEvidence.userInstructionsAfterExit == 0;
    const bool secondWait4Valid = secondWaitCall != nullptr &&
        secondCloneCall != nullptr && secondWaitCall->args[0] == secondCloneCall->returnValue &&
        secondWaitCall->args[1] == secondWaitStatusVa && secondWaitCall->args[2] == 0 &&
        secondWaitCall->args[3] == 0 && secondWaitCall->trapDeliveredToSupervisor &&
        secondWaitCall->dispatchSymbol == "__riscv_sys_wait4" &&
        secondWaitCall->returnedToUser && secondWaitCall->returnValue == secondChildPid &&
        r32SecondWaitStatusRead && r32SecondWaitStatus == 10752 &&
        riscv32_test::WaitStatusMatchesExitCode(
            static_cast<uint32_t>(r32SecondWaitStatus), 42);
    const bool secondWaitBlocked = std::any_of(lifecycleSwitches.begin(),
        lifecycleSwitches.end(), [&](const TaskSwitchEvent& transition) {
            return transition.previousTask == parentTaskPointer &&
                transition.nextTask == secondChildTaskPointer &&
                transition.whileParentWait4Active && transition.childWasStillAlive &&
                secondWaitCall != nullptr && secondExitCall != nullptr &&
                transition.retired > secondWaitCall->retiredAtEcall &&
                transition.retired < secondExitCall->retiredAtEcall;
        });
    const bool secondSwitchedBack = std::any_of(lifecycleSwitches.begin(),
        lifecycleSwitches.end(), [&](const TaskSwitchEvent& transition) {
            return transition.parentWait4ActiveOnResume &&
                transition.nextTask == parentTaskPointer && transition.returned &&
                transition.tpAfter == parentTaskPointer && secondExitCall != nullptr &&
                transition.retired > secondExitCall->retiredAtEcall &&
                secondWaitCall != nullptr && transition.retired < secondWaitCall->retiredAtReturn;
        });
    const auto childMarkerCount = std::count_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 64 && call.userBuffer == kExecMarker &&
                (call.taskPointer == childTaskPointer ||
                 call.taskPointer == secondChildTaskPointer) &&
                call.returnedToUser && call.outputObserved && call.uartProvenanceValid;
        });
    const auto parentResultCount = std::count_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 64 && call.taskPointer == parentTaskPointer &&
                call.userBuffer == kParentSuccessMarker && call.returnedToUser &&
                call.outputObserved && call.uartProvenanceValid;
        });
    const bool readEventsValid =
#if defined(RISCV33_FILESYSTEM_CONSOLE)
        r32ReadEvents.size() == kCommandReads &&
        r32ReadEvents[0].parserObserved && r32ReadEvents[1].parserObserved &&
        r32ReadEvents[2].parserObserved && r32ReadEvents[3].parserObserved &&
        r32ReadEvents[4].parserObserved && r32ReadEvents[5].parserObserved &&
        r32ReadEvents[6].parserObserved && !r32ReadEvents[7].parserObserved &&
        r32ReadEvents[8].parserObserved && r32ReadEvents[9].parserObserved &&
#else
        r32ReadEvents.size() == 7 &&
        r32ReadEvents[0].parserObserved && r32ReadEvents[1].parserObserved &&
        r32ReadEvents[2].parserObserved && !r32ReadEvents[3].parserObserved &&
        r32ReadEvents[4].parserObserved && r32ReadEvents[5].parserObserved &&
        r32ReadEvents[6].parserObserved &&
        r32ReadEvents[0].cloneSyscallIndex == UINT64_MAX &&
        r32ReadEvents[2].cloneSyscallIndex == UINT64_MAX &&
        r32ReadEvents[3].cloneSyscallIndex == UINT64_MAX &&
        r32ReadEvents[4].cloneSyscallIndex == UINT64_MAX &&
        r32ReadEvents[6].cloneSyscallIndex == UINT64_MAX &&
#endif
        std::all_of(r32ReadEvents.begin(), r32ReadEvents.end(),
            [](const CommandReadExpectation& event) {
                return event.bufferExact && event.sentinelUnchanged &&
                    event.readDispatchObserved && event.nttyReadObserved;
            });
    const bool responsesValid = std::all_of(r32ReadEvents.begin(), r32ReadEvents.end(),
        [&](const CommandReadExpectation& event) {
            if (event.expectedResponse.empty())
                return event.actualResponse.empty() &&
                    event.responseSyscallIndex == UINT64_MAX;
            if (event.responseSyscallIndex >= syscalls.size()) return false;
            const auto& call = syscalls[static_cast<size_t>(event.responseSyscallIndex)];
            const bool statusValidatedBeforeWrite = event.launchOrdinal == 0 ||
                (event.launchOrdinal == 1 && r32FirstStatusBranchObserved &&
                 event.responseRetired > r32FirstStatusBranchRetired) ||
                (event.launchOrdinal == 2 && r32SecondStatusBranchObserved &&
                 event.responseRetired > r32SecondStatusBranchRetired);
            return event.responseProvenanceValid &&
                event.actualResponse == event.expectedResponse &&
                event.transmittedResponse == UartConsoleText(event.expectedResponse) &&
                event.responseEcallPc == call.ecallPc && call.number == 64 &&
                call.commandReadEventIndex < r32ReadEvents.size() &&
                call.commandReadEventIndex == static_cast<size_t>(
                    &event - r32ReadEvents.data()) &&
                TaskPid(tasks, call.taskPointer) == 1 &&
                call.userBuffer == event.expectedResponse &&
                call.args[2] == event.expectedResponse.size() &&
                call.returnedToUser && call.returnValue == event.expectedResponse.size() &&
                call.outputObserved && call.uartProvenanceValid &&
                statusValidatedBeforeWrite;
        });
    const bool consumedRx = r32RxEvents.size() == kCommandBytes &&
        std::all_of(r32RxEvents.begin(), r32RxEvents.end(),
            [](const CommandRxEvent& event) {
                return event.accepted && event.receiverConsumed &&
                    !event.readyBefore && event.readyAfter && !event.overrunAfter;
            });
    const auto noChildChecks = std::count_if(syscalls.begin(), syscalls.end(),
        [&](const SyscallEvent& call) {
            return call.number == 260 && call.ecallPc == noChildWaitEcallPc &&
                call.args[0] == UINT64_MAX && call.args[2] == 1 &&
                call.returnedToUser && call.returnValue == UINT64_MAX - 9U;
        });
    const bool serialControlValid = r32ReadCallsStarted == kCommandReads &&
        r32ReadCallsReturned == kCommandReads && r32ReadEcallCount == kCommandReads && consumedRx &&
        r32RxAccepted == kCommandBytes && r32RxRejected == 0 && r32RxRegisterReads >= kCommandBytes &&
        r32PlicClaims > 0 && r32PlicClaims == r32PlicCompletions &&
        r32SupervisorExternalIrqs > 0 && r32TimerInterrupts > 0 &&
        r32SchedulerEntries > 0 && r32NttyReceiveCalls > 0 &&
        r32TtyFlipBufferPushCalls > 0 && r32ConsoleBytes <= 32768 &&
        r32PlicEvents <= 4096;
    const bool commandCausalityValid = r32NoChildBeforeCompleteRun &&
        r32PartialPrefixWaitObserved && r32PartialPrefixUnprocessed &&
        r32NoUnexpectedClones && r32CloneCallCount == 2 &&
        r32ReadEvents[1].cloneAssociated && r32ReadEvents[5].cloneAssociated &&
        r32ReadEvents[1].clonePid == firstChildPid &&
        r32ReadEvents[5].clonePid == secondChildPid &&
        r32ReadEvents[1].childTaskPointer == childTaskPointer &&
        r32ReadEvents[5].childTaskPointer == secondChildTaskPointer &&
        r32FirstRunInputRetired < r32FirstRunParserRetired &&
        r32FirstRunParserRetired < r32FirstCloneRetired &&
        r32SecondRunParserRetired < r32SecondCloneRetired && readEventsValid &&
        riscv32_test::WaitStatusMatchesExitCode(
            static_cast<uint32_t>(parentWaitStatus), 42) &&
        riscv32_test::WaitStatusMatchesExitCode(
            static_cast<uint32_t>(r32SecondWaitStatus), 42) &&
        noChildChecks == 2;
    const bool observerEventCapsValid = traps.size() <= kRetainedTrapLimit &&
        switches.size() <= kRetainedSwitchLimit && lifecycleSwitches.size() <= 128 &&
        lifecycleTraps.size() <= 128 && kernelEvents.size() <= kRetainedKernelEventLimit &&
        lifecycleKernelEvents.size() <= 512 && userInstructionTrace.size() <= 4096 &&
        cowFaults.size() <= 64 && tlbEvents.size() <= kRetainedTlbLimit &&
        syscalls.size() <= 4096 && r32ReadEvents.size() <= 16 &&
        r32RxEvents.size() <= 256;
    const bool processRepeatProof = secondChildIdentityValid && secondExecArgsValid &&
        secondExecImageValid && secondArgvStackValid && secondPageWalkAuditValid &&
        secondExecKernelPathValid &&
        secondChildSyscallsValid && secondWait4Valid && secondWaitBlocked &&
        secondSwitchedBack && serialControlValid && commandCausalityValid &&
        responsesValid && childMarkerCount == 2 && parentResultCount == 2 &&
        r32ReapedChildEvidence.size() == 2 &&
        firstChildFinalEvidence.parentPid == 1 &&
        firstChildFinalEvidence.exitPathObserved && firstChildFinalEvidence.exitCode == 42 &&
        firstChildFinalEvidence.userInstructionsAfterExit == 0 &&
        secondChildFinalEvidence.parentPid == 1 &&
        secondChildFinalEvidence.exitPathObserved && secondChildFinalEvidence.exitCode == 42 &&
        secondChildFinalEvidence.userInstructionsAfterExit == 0 &&
        r32QuitAcknowledged && r32ParentAliveAfterQuit && observerEventCapsValid;
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
    const auto motdEntry = std::find_if(archivePlan.plan.entries.begin(),
        archivePlan.plan.entries.end(), [](const RiscvNewcEntry& e) { return e.name == "etc/motd"; });
    const std::string expectedMotd = motdEntry == archivePlan.plan.entries.end() ? "" :
        std::string(motdEntry->data.begin(), motdEntry->data.end());
    const bool filesystemProof = riscv33_test::ValidateFilesystem(fsEvents, expectedMotd) &&
        r33PartialCatWait && r33PartialCatSafe;
#endif
#if defined(RISCV34_WRITABLE_FILESYSTEM)
    std::string writableEvidence;
    const bool writableProof = userSymbols.contains("riscv34_workload_begin") &&
        userSymbols.contains("riscv34_workload_end") &&
        riscv34_test::Validate(syscalls, userSymbols.at("riscv34_workload_begin"),
            userSymbols.at("riscv34_workload_end"), firstChildPid, writableEvidence);
    WriteText(ArtifactPath(artifactDir, "writable-filesystem-evidence.json"), writableEvidence);
#endif
#if defined(RISCV35_FILE_METADATA)
    std::string metadataEvidence;
    const bool metadataProof = userSymbols.contains("__riscv35_begin") &&
        userSymbols.contains("__riscv35_end") &&
        riscv35_test::Validate(syscalls, userSymbols.at("__riscv35_begin"),
            userSymbols.at("__riscv35_end"), firstChildPid, metadataEvidence);
    WriteText(ArtifactPath(artifactDir, "metadata-rename-evidence.json"), metadataEvidence);
#endif
    const bool fullProof =
#if defined(RISCV35_FILE_METADATA)
        metadataProof &&
#endif
#if defined(RISCV34_WRITABLE_FILESYSTEM)
        writableProof &&
#endif
#if defined(RISCV33_FILESYSTEM_CONSOLE)
        filesystemProof &&
#endif
        frontier == "process_lifecycle_complete" &&
        firmwareRun.handoff && initramfsUnpacked && linuxInitrdReservationObserved &&
        parentFirstInstructionValid && cloneArgsValid && taskIdentitiesValid &&
        taskRetirementValid && cloneKernelPathValid && cowValueSemantics &&
        cowPhysicalIsolation && cowFaultValid && cowSv39Valid && childExitValid &&
        execveArgsValid && processIdentityPreserved && processImageReplaced &&
        argvStackValid && postExecSyscallsValid && execKernelPathValid && execMarkerValid &&
        pageWalkAuditValid &&
        wait4Valid && noChildRemains && waitBlockedOnRunnableChild &&
        switchedBackToParent && parentInitMarkerValid && childMarkerValid &&
        parentSuccessMarkerValid && parentRemainedAlive && syscallsValid &&
#if defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
        processRepeatProof &&
#endif
        accounting.counters().privilegeMismatches == 0 &&
        accounting.counters().unmatchedReturns == 0 && !accounting.lifetimesUncertain() &&
        hostFaults == 0 &&
        cpu.sbiProvider() == nullptr;
    if (frontier == "process_lifecycle_complete" && !fullProof) {
        frontier = !cloneArgsValid ? "clone_abi_or_return_unproven" :
            !parentFirstInstructionValid ? "first_user_elf_entry_unproven" :
            !taskIdentitiesValid || !taskRetirementValid ? "child_identity_or_execution_unproven" :
            !cloneKernelPathValid ? "linux_fork_return_path_unproven" :
            !cowValueSemantics || !cowPhysicalIsolation || !cowFaultValid || !cowSv39Valid
                ? "copy_on_write_semantics_unproven" :
            !execveArgsValid ? "genuine_execve_arguments_or_dispatch_unproven" :
            !processIdentityPreserved ? "execve_process_identity_not_preserved" :
            !processImageReplaced ? "new_elf_image_execution_unproven" :
            !argvStackValid ? "linux_execve_argv_or_environment_stack_unproven" :
            !postExecSyscallsValid || !execMarkerValid ? "post_exec_userspace_syscalls_unproven" :
            !execKernelPathValid ? "linux_elf_loading_or_start_thread_path_unproven" :
            !pageWalkAuditValid ? "production_page_walk_or_demand_fault_resolution_unproven" :
            !waitBlockedOnRunnableChild || !switchedBackToParent
                ? "authentic_task_switch_unproven" :
            !childExitValid ? "linux_child_exit_unproven" :
            !wait4Valid || !noChildRemains ? "parent_wait4_reap_unproven" :
            !parentInitMarkerValid || !childMarkerValid || !parentSuccessMarkerValid
                ? "uart_guest_attribution_unproven" :
            !parentRemainedAlive ? "pid1_continuation_unproven" :
#if defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
            !processRepeatProof ? "repeated_process_or_execve_recovery_unproven" :
#endif
            "trap_accounting_or_host_sbi_integrity_unproven";
        frontierDetail = "lifecycle markers were observed, but one or more independent acceptance checks failed";
    }

    Expect(initramfsUnpacked && linuxInitrdReservationObserved,
           "Linux discovers, reserves, and unpacks the external deterministic initramfs");
    Expect(parentFirstInstructionValid,
           "PID 1 enters at the independent ELF entry and retires the matching ELF instruction in U-mode");
    Expect(cloneArgsValid,
           "U-mode clone syscall uses v6.12 RISC-V ABI and returns a positive child PID");
    Expect(taskIdentitiesValid,
           "child returns zero from the clone ECALL and guest getpid/getppid identify separate tasks");
    Expect(taskRetirementValid,
           "parent and child each retire genuine U-mode instructions in their own task context");
    Expect(cloneKernelPathValid,
           "Linux copy_process/copy_page_range, ret_from_fork, and __switch_to paths execute");
    Expect(cowValueSemantics && cowPhysicalIsolation && cowFaultValid && cowSv39Valid,
           "guest-visible memory stays independent across the observed Sv39 copy-on-write fault");
    Expect(waitBlockedOnRunnableChild && switchedBackToParent,
           "Linux switches parent to the live child during wait4 and later switches back");
    Expect(childExitValid,
           std::string("child issues exit(") + std::to_string(kChildExitCode) +
               "), enters Linux do_exit, and stops retiring user instructions");
    Expect(wait4Valid && noChildRemains,
           "parent wait4 returns the child PID, copies the encoded exit status into user memory, and finds no child left");
    Expect(parentInitMarkerValid && childMarkerValid && parentSuccessMarkerValid,
           "all three userspace markers are attributed to task syscalls and UART0 guest MMIO");
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    Expect(execveArgsValid,
           "child issues genuine execve(221) with mapped /bin/child, argv, envp, and Linux dispatch");
    Expect(processIdentityPreserved,
           "Linux preserves child PID, parent PID, and task pointer across successful exec");
    Expect(processImageReplaced,
           "execve returns to the distinct second ELF entry and retires its matching U-mode bytes");
    Expect(argvStackValid,
           "new ELF validates argc, argv, environment, null pointers, and aligned Linux entry stack");
    Expect(postExecSyscallsValid && execMarkerValid,
           "new ELF performs Linux getpid/openat/write/exit and emits guest UART output");
    Expect(execKernelPathValid,
           "Linux's resolved ELF load and RISC-V start_thread paths are observed for the child task");
    Expect(pageWalkAuditValid,
           "read-only production page walks resolve initial and exec ELF entries, including any Linux demand fault");
#if defined(RISCV29_REPEAT)
    Expect(secondCloneArgsValid && secondChildIdentityValid && secondChildRetired,
           "a distinct second clone returns a new PID and executes in its own Linux task context");
    Expect(markerWrite(secondChildPid, kSecondPreExecMarker),
           "the second child reaches the missing-executable recovery path in U-mode");
    Expect(failedExecArgsValid,
           "the second child issues execve(221) for the absent path with captured argv and envp");
    Expect(missingPathLookupObserved && noElfLoadForFailedExec,
           "Linux performs pathname lookup and rejects the absent executable before ELF loading");
    Expect(failedExecErrorReturned && failedExecOriginalImageResumed &&
           failedExecIdentityPreserved,
           "execve returns -ENOENT to the same task and resumes the original ELF at its next instruction");
    Expect(secondChildSyscallsValid,
           "the recovered child still reports its PID and parent PID and writes its recovery marker");
    Expect(secondSentinelPreserved && secondSentinelCowValid,
           "the second child COW write remains private across failed execve and parent reaping");
    Expect(secondChildExitValid && secondWait4Valid && secondNoChildWaitValid,
           "Linux exits and reaps the second child with status 43, then wait4 reports ECHILD");
    Expect(secondWaitBlocked && secondSwitchedBack,
           "Linux switches to the second live child during wait4 and later returns to PID 1");
    Expect(observerEventCapsValid,
           "bounded lifecycle observers retain no more than their configured event caps");
    Expect(processRepeatProof,
           "both repeated child lifecycles and the failed-exec recovery proof are complete");
#elif defined(RISCV32_COMMAND_LAUNCHER)
     Expect(secondCloneArgsValid && secondChildIdentityValid,
            "second UART run creates a distinct Linux child with a positive PID");
     Expect(secondExecArgsValid && secondExecImageValid && secondArgvStackValid &&
            secondPageWalkAuditValid && secondExecKernelPathValid,
            "second child completes real execve and executes the matching ELF entry and stack");
     Expect(secondChildSyscallsValid && secondWait4Valid && secondWaitBlocked &&
            secondSwitchedBack,
            "second child writes from U-mode, exits 42, and PID 1 collects wait status 10752");
     Expect(serialControlValid && commandCausalityValid && responsesValid,
            "UART bytes pass through Linux N_TTY, parser causality, two run launches, and guest TX");
     Expect(processRepeatProof,
            "ping, partial run, unknown, overlong run, repeated run, and quit controls all pass");
#endif
#endif
    Expect(parentRemainedAlive,
           "PID 1 remains alive and returns from a bounded sched_yield after reaping");
    Expect(accounting.counters().privilegeMismatches == 0 &&
           accounting.counters().unmatchedReturns == 0 &&
           !accounting.lifetimesUncertain() && hostFaults == 0,
           "bounded trap accounting confirms privilege integrity and no host architectural fault");
    Expect(fullProof,
           "bounded authentic Linux parent/child lifecycle reaches Outcome A; frontier=" + frontier);

    std::ostringstream processes;
    processes << "{\n  \"schemaVersion\":1,\n  \"parentTaskPointer\":"
        << JsonQuote(Hex(parentTaskPointer)) << ",\n  \"childTaskPointer\":"
        << JsonQuote(Hex(childTaskPointer)) << ",\n  \"parentPid\":"
        << TaskPid(tasks, parentTaskPointer) << ",\n  \"childPid\":"
#if defined(RISCV32_COMMAND_LAUNCHER)
        << firstChildPid << ",\n  \"childParentPid\":"
#else
        << TaskPid(tasks, childTaskPointer) << ",\n  \"childParentPid\":"
#endif
        << firstChildFinalEvidence.parentPid
        << ",\n  \"linuxInitrdReservationStart\":"
        << JsonQuote(Hex(linuxInitrdReservationStart))
        << ",\n  \"linuxInitrdReservationSize\":"
        << JsonQuote(Hex(linuxInitrdReservationSize))
        << ",\n  \"parentFirstUserPc\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserPc : 0))
        << ",\n  \"childFirstUserPc\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserPc))
        << ",\n  \"parentFirstUserRaw\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserRaw : 0))
        << ",\n  \"childFirstUserRaw\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserRaw))
        << ",\n  \"childCloneReturnValue\":" << JsonQuote(Hex(cloneChildResumeValue))
        << ",\n  \"parentCloneReturnValue\":"
        << JsonQuote(Hex(cloneCall == nullptr ? UINT64_MAX : cloneCall->returnValue))
        << ",\n  \"parentUserInstructions\":"
        << (tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].userInstructions : 0)
        << ",\n  \"childUserInstructions\":"
        << firstChildFinalEvidence.userInstructions
        << ",\n  \"parentFirstUserSp\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserSp : 0))
        << ",\n  \"childFirstUserSp\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserSp))
        << ",\n  \"parentFirstUserTp\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserTp : 0))
        << ",\n  \"childFirstUserTp\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserTp))
        << ",\n  \"parentFirstUserSatp\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserSatp : 0))
        << ",\n  \"childFirstUserSatp\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserSatp))
        << ",\n  \"parentFirstUserSstatus\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserSstatus : 0))
        << ",\n  \"childFirstUserSstatus\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserSstatus))
        << ",\n  \"childRetFromForkObserved\":"
        << (firstChildFinalEvidence.retFromForkObserved ? "true" : "false")
        << ",\n  \"childRetFromForkSretObserved\":"
        << (firstChildFinalEvidence.forkReturnSretObserved ? "true" : "false")
        << ",\n  \"childExitCode\":"
        << firstChildFinalEvidence.exitCode
        << ",\n  \"childExitPathPc\":"
        << JsonQuote(Hex(firstChildFinalEvidence.exitPathPc))
        << ",\n  \"childUserInstructionsAfterExit\":"
        << firstChildFinalEvidence.userInstructionsAfterExit
        << ",\n  \"waitStatusUserAddress\":" << JsonQuote(Hex(waitStatusVa))
        << ",\n  \"guestWaitStatus\":" << parentWaitStatus
        << ",\n  \"noChildRemaining\":" << (noChildRemains ? "true" : "false")
        << ",\n  \"firstUserPc\":" << JsonQuote(Hex(firstUserPc))
        << ",\n  \"firstUserRaw\":" << JsonQuote(Hex(firstUserRaw))
        << ",\n  \"expectedFirstUserRaw\":" << JsonQuote(Hex(expectedFirstUserRaw))
        << ",\n  \"parentFirstInstructionValid\":"
        << (parentFirstInstructionValid ? "true" : "false")
        << ",\n  \"firstUserFetchOk\":"
        << (tasks.contains(firstUserTaskPointer) &&
            tasks[firstUserTaskPointer].firstUserInstructionCaptured ? "true" : "false")
        << ",\n  \"firstUserStackOk\":"
        << (PageWalkLeafHas(firstUserStackWalk, 0x10ULL | 0x2ULL) ? "true" : "false")
        << ",\n  \"firstUserFetchEvidenceMethod\":\"production step retired the U-mode instruction\""
        << ",\n  \"pageWalkEvidenceMethod\":\"read-only production Sv39 walker\""
        << ",\n  \"firstUserCodeWalk\":" << WalkJson(firstUserCodeWalk)
        << ",\n  \"firstUserStackWalk\":" << WalkJson(firstUserStackWalk)
        << ",\n  \"firstUserRetiredAt\":" << firstUserRetired << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "linux-process-events.json"), processes.str());
    const std::string syscallsJson = SyscallsJson(syscalls, tasks);
    const std::string taskSwitchesJson =
        SwitchesJson(switches, lifecycleSwitches, tasks);
    WriteText(ArtifactPath(artifactDir, "linux-syscalls.json"), syscallsJson);
    WriteText(ArtifactPath(artifactDir, "linux-task-switches.json"), taskSwitchesJson);
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    WriteText(ArtifactPath(artifactDir, "syscalls.json"), syscallsJson);
    WriteText(ArtifactPath(artifactDir, "task-switches.json"), taskSwitchesJson);
    std::ostringstream userTraceJson;
    userTraceJson << "{\n  \"schemaVersion\":1,\n  \"events\":[";
    for (size_t index = 0; index < userInstructionTrace.size(); ++index) {
        const auto& event = userInstructionTrace[index];
        userTraceJson << (index == 0 ? "" : ",")
            << "{\"retired\":" << event.retired
            << ",\"taskPointer\":" << JsonQuote(Hex(event.taskPointer))
            << ",\"pid\":";
        if (event.pid == UINT64_MAX) userTraceJson << "null";
        else userTraceJson << event.pid;
        userTraceJson << ",\"image\":" << JsonQuote(event.image)
            << ",\"pc\":" << JsonQuote(Hex(event.pc))
            << ",\"raw\":" << JsonQuote(Hex(event.raw))
            << ",\"sp\":" << JsonQuote(Hex(event.sp))
            << ",\"tp\":" << JsonQuote(Hex(event.tp))
            << ",\"satp\":" << JsonQuote(Hex(event.satp)) << '}';
    }
    userTraceJson << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "user-instruction-trace.json"),
              userTraceJson.str());
#endif
    WriteText(ArtifactPath(artifactDir, "linux-kernel-events.json"),
              KernelEventsJson(kernelEvents, lifecycleKernelEvents, kernelEventCounts, tasks));
    WriteText(ArtifactPath(artifactDir, "linux-traps.json"), TrapsJson(traps, lifecycleTraps));
    WriteText(ArtifactPath(artifactDir, "linux-trap-accounting.json"),
              TrapAccountingJson(accounting, ordinarySupervisorInstructions,
                  supervisorHandlerInstructions, largestSupervisorHandlerInstructions,
                  cowFaultCount));

    std::ostringstream cloneJson;
    cloneJson << "{\n  \"schemaVersion\":1,\n  \"number\":220,\n  \"name\":\"clone\",\n  \"ecallPc\":"
        << JsonQuote(Hex(cloneCall == nullptr ? cloneEcallPc : cloneCall->ecallPc))
        << ",\n  \"arguments\":[17,0,0,0,0],\n  \"flags\":17,\n  \"flagsMeaning\":\"SIGCHLD\",\n  \"cloneBackwardsConfig\":true,\n  \"parentPid\":"
        << TaskPid(tasks, parentTaskPointer) << ",\n  \"childPid\":"
#if defined(RISCV32_COMMAND_LAUNCHER)
        << firstChildPid
#else
        << TaskPid(tasks, childTaskPointer)
#endif
        << ",\n  \"parentReturn\":"
        << JsonQuote(Hex(cloneCall == nullptr ? UINT64_MAX : cloneCall->returnValue))
        << ",\n  \"childReturn\":" << JsonQuote(Hex(cloneChildResumeValue))
        << ",\n  \"parentTaskPointer\":" << JsonQuote(Hex(parentTaskPointer))
        << ",\n  \"childTaskPointer\":" << JsonQuote(Hex(childTaskPointer))
        << ",\n  \"copyProcessEntries\":" << kernelEventCounts["copy_process"]
        << ",\n  \"copyMmEntries\":" << kernelEventCounts["copy_mm"]
        << ",\n  \"retFromForkEntries\":" << kernelEventCounts["ret_from_fork"]
        << ",\n  \"childFirstUserPc\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserPc))
        << ",\n  \"childFirstUserA0\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserA0))
        << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "linux-clone-evidence.json"), cloneJson.str());

    std::ostringstream cowJson;
    cowJson << "{\n  \"schemaVersion\":1,\n  \"address\":"
        << JsonQuote(Hex(cowValueVa)) << ",\n  \"parentInitialValue\":"
        << JsonQuote(Hex(initialCowValue)) << ",\n  \"parentInitialPhysical\":"
        << JsonQuote(Hex(initialCowPaddr)) << ",\n  \"childPreCowValue\":"
        << JsonQuote(Hex(childInitialValue)) << ",\n  \"childPreCowPhysical\":"
        << JsonQuote(Hex(childPreCowPaddr)) << ",\n  \"childStoreWasInitiallyWritable\":"
        << (childStoreWriteAllowedBefore ? "true" : "false")
        << ",\n  \"childPostCowValue\":" << JsonQuote(Hex(childReadbackValue))
        << ",\n  \"childPostCowPhysical\":" << JsonQuote(Hex(childPostCowPaddr))
        << ",\n  \"parentPostWaitValue\":" << JsonQuote(Hex(parentPostWaitValue))
        << ",\n  \"parentPostWaitPhysical\":" << JsonQuote(Hex(parentPostWaitCowPaddr))
        << ",\n  \"initialPhysicalShared\":"
        << (initialCowPaddr == childPreCowPaddr ? "true" : "false")
        << ",\n  \"postCowPhysicalSeparated\":"
        << (childPostCowPaddr != parentPostWaitCowPaddr ? "true" : "false")
        << ",\n  \"storeFaultCount\":" << cowFaultCount
        << ",\n  \"retainedStoreFaults\":" << cowFaults.size()
        << ",\n  \"sfenceVmaCount\":" << sfenceVmaCount
        << ",\n  \"retainedSfenceVma\":" << tlbEvents.size()
        << ",\n  \"childPreCowPageWalk\":" << WalkJson(childPreCowWalk)
        << ",\n  \"childPostCowPageWalk\":" << WalkJson(childPostCowWalk)
        << ",\n  \"parentPostWaitPageWalk\":" << WalkJson(parentPostWaitWalk)
        << ",\n  \"storeFaults\":[";
    for (size_t index = 0; index < cowFaults.size(); ++index) {
        const auto& event = cowFaults[index];
        cowJson << (index == 0 ? "" : ",") << "{\"pc\":" << JsonQuote(Hex(event.pc))
            << ",\"raw\":" << JsonQuote(Hex(event.raw))
            << ",\"retired\":" << event.retired
            << ",\"stval\":" << JsonQuote(Hex(event.stval))
            << ",\"taskPointer\":" << JsonQuote(Hex(event.taskPointer))
            << ",\"satp\":" << JsonQuote(Hex(event.satp))
            << ",\"scause\":" << JsonQuote(Hex(event.scause))
            << ",\"sstatus\":" << JsonQuote(Hex(event.sstatus))
            << ",\"originPrivilege\":"
            << JsonQuote(PrivilegeModeToString(event.origin)) << '}';
    }
    cowJson << "],\n  \"sfenceVma\":[";
    for (size_t index = 0; index < tlbEvents.size(); ++index) {
        const auto& event = tlbEvents[index];
        cowJson << (index == 0 ? "" : ",") << "{\"pc\":" << JsonQuote(Hex(event.pc))
            << ",\"raw\":" << JsonQuote(Hex(event.raw))
            << ",\"retired\":" << event.retired
            << ",\"taskPointer\":" << JsonQuote(Hex(event.taskPointer))
            << ",\"satp\":" << JsonQuote(Hex(event.satp)) << '}';
    }
    cowJson << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "linux-cow-evidence.json"), cowJson.str());

    const std::string console = cpu.machineUartOutput();
    const std::vector<uint8_t> consoleBytes(console.begin(), console.end());
    WriteBytes(ArtifactPath(artifactDir, "linux-console.bin"), consoleBytes);
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    WriteBytes(ArtifactPath(artifactDir, "console.bin"), consoleBytes);
#endif
    std::ostringstream consoleJson;
    consoleJson << "{\n  \"schemaVersion\":1,\n  \"consoleBytes\":"
        << console.size() << ",\n  \"parentInitialization\":"
        << (console.find(UartConsoleText(kParentMarker)) != std::string::npos ? "true" : "false")
        << ",\n  \"childExecution\":"
        << (console.find(UartConsoleText(kPreExecMarker)) != std::string::npos ? "true" : "false")
        << ",\n  \"parentReapSuccess\":"
        << (console.find(UartConsoleText(kParentSuccessMarker)) != std::string::npos ? "true" : "false")
        << ",\n  \"userspaceWrites\":[";
    bool firstWrite = true;
    for (const auto& call : syscalls) {
        if (call.number != 64) continue;
        if (!firstWrite) consoleJson << ',';
        firstWrite = false;
        consoleJson << "{\"pid\":";
        const uint64_t pid = TaskPid(tasks, call.taskPointer);
        if (pid == UINT64_MAX) consoleJson << "null";
        else consoleJson << pid;
        consoleJson << ",\"bytes\":" << call.outputBytes
            << ",\"offset\":";
        if (call.outputOffset == UINT64_MAX) consoleJson << "null";
        else consoleJson << call.outputOffset;
        consoleJson << ",\"marker\":" << JsonQuote(call.userBuffer)
            << ",\"uartBytes\":" << call.uartBytes
            << ",\"uartProvenanceValid\":"
            << (call.uartProvenanceValid ? "true" : "false") << '}';
    }
    consoleJson << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "linux-console-analysis.json"), consoleJson.str());
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    WriteText(ArtifactPath(artifactDir, "console-analysis.json"), consoleJson.str());
#endif

#if defined(RISCV32_COMMAND_LAUNCHER)
    const auto r32JsonBool = [](bool value) { return value ? "true" : "false"; };
    const auto r32JsonNumberOrNull = [](uint64_t value) {
        return value == UINT64_MAX ? std::string("null") : std::to_string(value);
    };
    const auto r32JsonHexOrNull = [](uint64_t value) {
        return value == UINT64_MAX ? std::string("null") : JsonQuote(Hex(value));
    };

    std::ostringstream stimulusJson;
    stimulusJson << "{\n  \"schemaVersion\":1,\n  \"transport\":\"RV64CPU::injectMachineUartReceiveByte\","
        << "\n  \"plans\":[";
    for (size_t index = 0; index < r32InputPlan.size(); ++index) {
        const auto& plan = r32InputPlan[index];
        stimulusJson << (index == 0 ? "" : ",") << "{\"batchIndex\":" << index
            << ",\"name\":" << JsonQuote(plan.name)
            << ",\"bytes\":" << JsonQuote(plan.bytes)
            << ",\"releaseAfterReadReturns\":" << plan.releaseAfterReadReturns
            << ",\"pauseAfterBytes\":";
        if (plan.pauseAfterBytes == SIZE_MAX) stimulusJson << "null";
        else stimulusJson << plan.pauseAfterBytes;
        stimulusJson << '}';
    }
    stimulusJson << "],\n  \"rxEvents\":[";
    for (size_t index = 0; index < r32RxEvents.size(); ++index) {
        const auto& event = r32RxEvents[index];
        const std::string batchName = event.batchIndex < r32InputPlan.size()
            ? r32InputPlan[event.batchIndex].name : std::string("unknown");
        stimulusJson << (index == 0 ? "" : ",") << "{\"sequence\":" << event.sequence
            << ",\"batchIndex\":" << event.batchIndex
            << ",\"batchName\":" << JsonQuote(batchName)
            << ",\"byteIndex\":" << event.byteIndex
            << ",\"byte\":" << JsonQuote(std::string(1, static_cast<char>(event.byte)))
            << ",\"byteHex\":" << JsonQuote(Hex(event.byte))
            << ",\"injectedAtRetired\":" << event.retired
            << ",\"stepCalls\":" << event.stepCalls
            << ",\"pc\":" << JsonQuote(Hex(event.pc))
            << ",\"privilege\":" << JsonQuote(PrivilegeModeToString(event.privilege))
            << ",\"readyBefore\":" << r32JsonBool(event.readyBefore)
            << ",\"accepted\":" << r32JsonBool(event.accepted)
            << ",\"readyAfter\":" << r32JsonBool(event.readyAfter)
            << ",\"overrunAfter\":" << r32JsonBool(event.overrunAfter)
            << ",\"plicAssertedAfter\":" << r32JsonBool(event.plicAssertedAfter)
            << ",\"plicPendingAfter\":" << r32JsonBool(event.plicPendingAfter)
            << ",\"receiverConsumed\":" << r32JsonBool(event.receiverConsumed)
            << ",\"consumedAtRetired\":" << event.consumeRetired
            << ",\"injectionMmioSequence\":" << event.injectionMmioSequence
            << ",\"receiveMmioSequence\":" << event.receiveMmioSequence << '}';
    }
    stimulusJson << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "serial-input-stimulus.json"), stimulusJson.str());

    std::ostringstream commandJson;
    commandJson << "{\n  \"schemaVersion\":1,\n  \"commands\":[";
    for (size_t index = 0; index < r32ReadEvents.size(); ++index) {
        const auto& event = r32ReadEvents[index];
        commandJson << (index == 0 ? "" : ",") << "{\"readEventIndex\":" << index
            << ",\"name\":" << JsonQuote(event.name)
            << ",\"inputBatch\":" << event.inputBatch
            << ",\"expectedBuffer\":" << JsonQuote(event.expectedBuffer)
            << ",\"actualBuffer\":" << JsonQuote(event.actualBuffer)
            << ",\"bufferExact\":" << r32JsonBool(event.bufferExact)
            << ",\"sentinelUnchanged\":" << r32JsonBool(event.sentinelUnchanged)
            << ",\"readSyscallIndex\":" << r32JsonNumberOrNull(event.syscallIndex)
            << ",\"readEcallPc\":" << r32JsonHexOrNull(event.ecallPc)
            << ",\"readReturnPc\":" << r32JsonHexOrNull(event.returnPc)
            << ",\"readReturnValue\":" << r32JsonNumberOrNull(event.returnValue)
            << ",\"readReturnedAtRetired\":" << event.returnedRetired
            << ",\"parserSymbol\":" << JsonQuote(event.parserSymbol)
            << ",\"parserObserved\":" << r32JsonBool(event.parserObserved)
            << ",\"parserPc\":" << r32JsonHexOrNull(event.parserPc)
            << ",\"parserRetired\":" << event.parserRetired
            << ",\"cloneCallsBefore\":" << event.cloneCallsBefore
            << ",\"cloneCallsAfter\":" << event.cloneCallsAfter
            << ",\"cloneAssociated\":" << r32JsonBool(event.cloneAssociated)
            << ",\"cloneSyscallIndex\":" << r32JsonNumberOrNull(event.cloneSyscallIndex)
            << ",\"cloneEcallPc\":" << r32JsonHexOrNull(event.cloneEcallPc)
            << ",\"cloneRetired\":" << event.cloneRetired
            << ",\"clonePid\":" << r32JsonNumberOrNull(event.clonePid)
            << ",\"childTaskPointer\":" << r32JsonHexOrNull(event.childTaskPointer)
            << ",\"noClone\":" << r32JsonBool(event.noClone)
            << ",\"responseSyscallIndex\":" << r32JsonNumberOrNull(event.responseSyscallIndex)
            << ",\"responseEcallPc\":" << r32JsonHexOrNull(event.responseEcallPc)
            << ",\"responseRetired\":" << event.responseRetired
            << ",\"expectedResponse\":" << JsonQuote(event.expectedResponse)
            << ",\"actualResponse\":" << JsonQuote(event.actualResponse)
            << ",\"transmittedResponse\":" << JsonQuote(event.transmittedResponse)
            << ",\"responseProvenanceValid\":" << r32JsonBool(event.responseProvenanceValid)
            << ",\"readDispatchObserved\":" << r32JsonBool(event.readDispatchObserved)
            << ",\"nttyReadObserved\":" << r32JsonBool(event.nttyReadObserved)
            << ",\"scheduleObserved\":" << r32JsonBool(event.scheduleObserved)
            << ",\"wfiObserved\":" << r32JsonBool(event.wfiObserved) << '}';
    }
    commandJson << "],\n  \"firstRunInputRetired\":" << r32FirstRunInputRetired
        << ",\n  \"firstRunParserRetired\":" << r32FirstRunParserRetired
        << ",\n  \"firstCloneRetired\":" << r32FirstCloneRetired
        << ",\n  \"secondRunParserRetired\":" << r32SecondRunParserRetired
        << ",\n  \"secondCloneRetired\":" << r32SecondCloneRetired
        << ",\n  \"noChildBeforeCompleteRun\":" << r32JsonBool(r32NoChildBeforeCompleteRun)
        << ",\n  \"partialPrefixWaitObserved\":" << r32JsonBool(r32PartialPrefixWaitObserved)
        << ",\n  \"partialPrefixUnprocessed\":" << r32JsonBool(r32PartialPrefixUnprocessed)
        << ",\n  \"unknownAndOverlongLinesDidNotClone\":" << r32JsonBool(r32NoUnexpectedClones)
        << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "command-events.json"), commandJson.str());

    std::ostringstream ttyJson;
    ttyJson << "{\n  \"schemaVersion\":1,\n  \"readCallsStarted\":" << r32ReadCallsStarted
        << ",\n  \"readCallsReturned\":" << r32ReadCallsReturned
        << ",\n  \"readEcallCount\":" << r32ReadEcallCount
        << ",\n  \"nttyReceiveCalls\":" << r32NttyReceiveCalls
        << ",\n  \"ttyFlipBufferPushCalls\":" << r32TtyFlipBufferPushCalls
        << ",\n  \"reads\":[";
    for (size_t index = 0; index < r32ReadEvents.size(); ++index) {
        const auto& event = r32ReadEvents[index];
        ttyJson << (index == 0 ? "" : ",") << "{\"index\":" << index
            << ",\"name\":" << JsonQuote(event.name)
            << ",\"returnedBuffer\":" << JsonQuote(event.actualBuffer)
            << ",\"returnedBytes\":" << event.returnValue
            << ",\"syscallIndex\":" << r32JsonNumberOrNull(event.syscallIndex)
            << ",\"ecallPc\":" << r32JsonHexOrNull(event.ecallPc)
            << ",\"returnPc\":" << r32JsonHexOrNull(event.returnPc)
            << ",\"returnRetired\":" << event.returnedRetired
            << ",\"bufferExact\":" << r32JsonBool(event.bufferExact)
            << ",\"sentinelUnchanged\":" << r32JsonBool(event.sentinelUnchanged)
            << ",\"readDispatchObserved\":" << r32JsonBool(event.readDispatchObserved)
            << ",\"nttyReadObserved\":" << r32JsonBool(event.nttyReadObserved)
            << ",\"scheduleObserved\":" << r32JsonBool(event.scheduleObserved)
            << ",\"wfiObserved\":" << r32JsonBool(event.wfiObserved) << '}';
    }
    ttyJson << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "tty-read-evidence.json"), ttyJson.str());

    std::ostringstream uartJson;
    uartJson << "{\n  \"schemaVersion\":1,\n  \"rxAccepted\":" << r32RxAccepted
        << ",\n  \"rxRejected\":" << r32RxRejected
        << ",\n  \"rxRegisterReads\":" << r32RxRegisterReads
        << ",\n  \"rxRegisterReadsBeyondInjectedBytes\":"
        << (r32RxRegisterReads >= r32RxAccepted ?
            r32RxRegisterReads - r32RxAccepted : 0)
        << ",\n  \"plicClaims\":" << r32PlicClaims
        << ",\n  \"plicCompletions\":" << r32PlicCompletions
        << ",\n  \"supervisorExternalIrqs\":" << r32SupervisorExternalIrqs
        << ",\n  \"txSyscalls\":[";
    bool firstTx = true;
    for (const auto& call : syscalls) {
        if (call.number != 64) continue;
        if (!firstTx) uartJson << ',';
        firstTx = false;
        uartJson << "{\"pid\":" << call.callerPid
            << ",\"taskPointer\":" << JsonQuote(Hex(call.taskPointer))
            << ",\"retired\":" << call.retiredAtEcall
            << ",\"ecallPc\":" << JsonQuote(Hex(call.ecallPc))
            << ",\"buffer\":" << JsonQuote(call.userBuffer)
            << ",\"returnValue\":" << call.returnValue
            << ",\"uartBytes\":" << call.uartBytes
            << ",\"provenanceValid\":" << r32JsonBool(call.uartProvenanceValid) << '}';
    }
    uartJson << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "uart-events.json"), uartJson.str());

    std::ostringstream lifecycleJson;
    lifecycleJson << "{\n  \"schemaVersion\":1,\n  \"launches\":[";
    const std::array<uint64_t, 2> launchTasks{childTaskPointer, secondChildTaskPointer};
    const std::array<const SyscallEvent*, 2> cloneCalls{cloneCall, secondCloneCall};
    const std::array<const SyscallEvent*, 2> execCalls{execCall, secondExecCall};
    const std::array<const SyscallEvent*, 2> waitCalls{waitedChildCall, secondWaitCall};
    const std::array<uint64_t, 2> waitStatuses{parentWaitStatus, parentSecondWaitStatus};
    const auto syscallIndex = [&](const SyscallEvent* call) -> uint64_t {
        return call == nullptr ? UINT64_MAX :
            static_cast<uint64_t>(call - syscalls.data());
    };
    for (size_t index = 0; index < launchTasks.size(); ++index) {
        const uint64_t taskPointer = launchTasks[index];
        const TaskEvidence* task = index < r32ReapedChildEvidence.size()
            ? &r32ReapedChildEvidence[index]
            : tasks.contains(taskPointer) ? &tasks.at(taskPointer) : nullptr;
        const auto* clone = cloneCalls[index];
        const auto* exec = execCalls[index];
        const auto* wait = waitCalls[index];
        lifecycleJson << (index == 0 ? "" : ",") << "{\"ordinal\":" << index + 1
            << ",\"taskPointer\":" << JsonQuote(Hex(taskPointer))
            << ",\"pid\":" << (index == 0 ? firstChildPid : secondChildPid)
            << ",\"parentPid\":" << (task == nullptr ? UINT64_MAX : task->parentPid)
            << ",\"cloneSyscallIndex\":" << syscallIndex(clone)
            << ",\"cloneEcallPc\":" << r32JsonHexOrNull(clone == nullptr ? UINT64_MAX : clone->ecallPc)
            << ",\"cloneRetired\":" << (clone == nullptr ? 0 : clone->retiredAtEcall)
            << ",\"cloneParentReturn\":" << r32JsonNumberOrNull(clone == nullptr ? UINT64_MAX : clone->returnValue)
            << ",\"cloneChildReturn\":" << r32JsonHexOrNull(index == 0 ? cloneChildResumeValue : secondCloneChildResumeValue)
            << ",\"execveSyscallIndex\":" << syscallIndex(exec)
            << ",\"execvePath\":" << JsonQuote(exec == nullptr ? std::string{} : exec->path)
            << ",\"execveEcallPc\":" << r32JsonHexOrNull(exec == nullptr ? UINT64_MAX : exec->ecallPc)
            << ",\"execveDispatchSymbol\":" << JsonQuote(exec == nullptr ? std::string{} : exec->dispatchSymbol)
            << ",\"firstUserPc\":" << r32JsonHexOrNull(task == nullptr ? UINT64_MAX : task->firstUserPc)
            << ",\"firstUserInstruction\":" << r32JsonHexOrNull(task == nullptr ? UINT64_MAX : task->firstUserRaw)
            << ",\"postExecFirstPc\":" << r32JsonHexOrNull(task == nullptr ? UINT64_MAX : task->postExecFirstPc)
            << ",\"postExecFirstInstruction\":" << r32JsonHexOrNull(task == nullptr ? UINT64_MAX : task->postExecFirstRaw)
            << ",\"postExecFirstTranslationOk\":" << r32JsonBool(task != nullptr && task->postExecFirstTranslationOk)
            << ",\"postExecRetryTranslationCaptured\":" << r32JsonBool(task != nullptr && task->postExecRetryTranslationCaptured)
            << ",\"postExecRetryTranslationOk\":" << r32JsonBool(task != nullptr && task->postExecRetryTranslationOk)
            << ",\"postExecRetryWalkLevels\":" << (task == nullptr ? 0 : task->postExecRetryCodeWalk.size())
            << ",\"postExecStackReadable\":" << r32JsonBool(task != nullptr && task->postExecStackReadable)
            << ",\"userInstructions\":" << (task == nullptr ? 0 : task->userInstructions)
            << ",\"exitObserved\":" << r32JsonBool(task != nullptr && task->exitPathObserved)
            << ",\"exitCode\":" << (task == nullptr ? UINT64_MAX : task->exitCode)
            << ",\"wait4SyscallIndex\":" << syscallIndex(wait)
            << ",\"wait4EcallPc\":" << r32JsonHexOrNull(wait == nullptr ? UINT64_MAX : wait->ecallPc)
            << ",\"wait4ReturnedPid\":" << r32JsonNumberOrNull(wait == nullptr ? UINT64_MAX : wait->returnValue)
            << ",\"waitStatus\":" << waitStatuses[index]
            << ",\"waitStatusAddress\":" << r32JsonHexOrNull(index == 0 ? waitStatusVa : secondWaitStatusVa)
            << ",\"waitStatusRead\":" << r32JsonBool(index == 0 ? waitStatusRead : secondWaitStatusRead)
            << ",\"normalExit42\":" << r32JsonBool(waitStatuses[index] == 10752 && task != nullptr && task->exitCode == 42)
            << '}';
    }
    lifecycleJson << "],\n  \"childElfSha256\":" << JsonQuote(Sha256(archiveChild->data))
        << ",\n  \"firstChildPid\":" << firstChildPid
        << ",\n  \"secondChildPid\":" << secondChildPid
        << ",\n  \"twoDistinctCloneEvents\":" << r32JsonBool(cloneCall != secondCloneCall &&
            cloneCall != nullptr && secondCloneCall != nullptr &&
            cloneCall->retiredAtEcall < secondCloneCall->retiredAtEcall)
        << ",\n  \"linuxReusedPidOrTaskPointer\":" << r32JsonBool(
            childTaskPointer == secondChildTaskPointer || firstChildPid == secondChildPid)
        << ",\n  \"reapedEvidenceSnapshots\":" << r32ReapedChildEvidence.size()
        << ",\n  \"checks\":{\"secondCloneArgsValid\":" << r32JsonBool(secondCloneArgsValid)
        << ",\"secondChildIdentityValid\":" << r32JsonBool(secondChildIdentityValid)
        << ",\"secondExecArgsValid\":" << r32JsonBool(secondExecArgsValid)
        << ",\"secondExecImageValid\":" << r32JsonBool(secondExecImageValid)
        << ",\"secondArgvStackValid\":" << r32JsonBool(secondArgvStackValid)
        << ",\"secondPageWalkAuditValid\":" << r32JsonBool(secondPageWalkAuditValid)
        << ",\"secondExecKernelPathValid\":" << r32JsonBool(secondExecKernelPathValid)
        << ",\"secondChildSyscallsValid\":" << r32JsonBool(secondChildSyscallsValid)
        << ",\"secondWait4Valid\":" << r32JsonBool(secondWait4Valid)
        << ",\"secondWaitBlocked\":" << r32JsonBool(secondWaitBlocked)
        << ",\"secondSwitchedBack\":" << r32JsonBool(secondSwitchedBack)
        << ",\"firstWaitBlocked\":" << r32JsonBool(waitBlockedOnRunnableChild)
        << ",\"firstSwitchedBack\":" << r32JsonBool(switchedBackToParent)
        << ",\"serialControlValid\":" << r32JsonBool(serialControlValid)
        << ",\"commandCausalityValid\":" << r32JsonBool(commandCausalityValid)
        << ",\"responsesValid\":" << r32JsonBool(responsesValid)
        << ",\"parentAliveAfterQuit\":" << r32JsonBool(r32ParentAliveAfterQuit)
        << ",\"rxAccepted\":" << r32RxAccepted
        << ",\"rxRejected\":" << r32RxRejected
        << ",\"rxRegisterReads\":" << r32RxRegisterReads
        << ",\"readCallsStarted\":" << r32ReadCallsStarted
        << ",\"readCallsReturned\":" << r32ReadCallsReturned
        << ",\"firstStatusBranchObserved\":" << r32JsonBool(r32FirstStatusBranchObserved)
        << ",\"secondStatusBranchObserved\":" << r32JsonBool(r32SecondStatusBranchObserved)
        << ",\"processRepeatProof\":" << r32JsonBool(processRepeatProof) << "}"
        << "\n}\n";
    const auto lifecycleText = lifecycleJson.str();
    WriteText(ArtifactPath(artifactDir, "clone-evidence.json"), lifecycleText);
    WriteText(ArtifactPath(artifactDir, "execve-evidence.json"), lifecycleText);
    WriteText(ArtifactPath(artifactDir, "child-execution.json"), lifecycleText);
    WriteText(ArtifactPath(artifactDir, "wait4-evidence.json"), lifecycleText);
#endif

    std::ostringstream summary;
    summary << "{\n  \"schemaVersion\":1,\n  \"phase\":" << JsonQuote(kPhaseName)
        << ",\n  \"outcome\":"
        << JsonQuote(fullProof ? "Outcome A" :
            (firmwareRun.handoff && firstUserPc != 0 ? "Outcome B" : "Outcome H"))
        << ",\n  \"branching\":\"real Linux clone/wait4\",\n  \"linuxImageSha256\":"
        << JsonQuote(Sha256(image)) << ",\n  \"vmlinuxSha256\":"
        << JsonQuote(Sha256(vmlinux)) << ",\n  \"configSha256\":"
        << JsonQuote(Sha256(config)) << ",\n  \"openSbiSha256\":"
        << JsonQuote(Sha256(firmware)) << ",\n  \"initramfsSha256\":"
        << JsonQuote(Sha256(archive)) << ",\n  \"initElfSha256\":"
        << JsonQuote(Sha256(independentElf)) << ",\n  \"handoffObserved\":"
        << (firmwareRun.handoff ? "true" : "false")
        << ",\n  \"fdtInitrdStart\":" << JsonQuote(Hex(fdtInitrdStart))
        << ",\n  \"fdtInitrdEnd\":" << JsonQuote(Hex(fdtInitrdEnd))
        << ",\n  \"archiveBytes\":" << archive.size()
        << ",\n  \"linuxInitrdReservationObserved\":"
        << (linuxInitrdReservationObserved ? "true" : "false")
        << ",\n  \"linuxInitrdReservationStart\":"
        << JsonQuote(Hex(linuxInitrdReservationStart))
        << ",\n  \"linuxInitrdReservationSize\":"
        << JsonQuote(Hex(linuxInitrdReservationSize))
        << ",\n  \"firmwareMretCount\":" << firmwareRun.mretCount
        << ",\n  \"postHandoffRetired\":" << retired
        << ",\n  \"retiredByPrivilege\":{"
        << "\"U\":" << retiredByPrivilege[0]
        << ",\"S\":" << retiredByPrivilege[1]
        << ",\"M\":" << retiredByPrivilege[2] << "}"
        << ",\n  \"stepCalls\":" << stepCalls
        << ",\n  \"trapEvents\":" << trapEvents
        << ",\n  \"firmwareMachineRetired\":" << firmwareRun.machineRetired
        << ",\n  \"cloneParentPid\":" << TaskPid(tasks, parentTaskPointer)
        << ",\n  \"cloneChildPid\":"
#if defined(RISCV32_COMMAND_LAUNCHER)
        << firstChildPid
#else
        << TaskPid(tasks, childTaskPointer)
#endif
        << ",\n  \"parentFirstUserPc\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserPc : 0))
        << ",\n  \"childFirstUserPc\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserPc))
        << ",\n  \"parentFirstUserRaw\":"
        << JsonQuote(Hex(tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].firstUserRaw : 0))
        << ",\n  \"childFirstUserRaw\":"
        << JsonQuote(Hex(firstChildFinalEvidence.firstUserRaw))
        << ",\n  \"parentUInstructions\":"
        << (tasks.contains(parentTaskPointer) ? tasks[parentTaskPointer].userInstructions : 0)
        << ",\n  \"childUInstructions\":"
        << firstChildFinalEvidence.userInstructions
        << ",\n  \"waitStatus\":" << parentWaitStatus
        << ",\n  \"parentCowValue\":" << JsonQuote(Hex(parentPostWaitValue))
        << ",\n  \"childCowValue\":" << JsonQuote(Hex(childReadbackValue))
        << ",\n  \"parentCowPhysical\":" << JsonQuote(Hex(parentPostWaitCowPaddr))
        << ",\n  \"childCowPhysical\":" << JsonQuote(Hex(childPostCowPaddr))
        << ",\n  \"parentAndChildPageTablesDistinct\":"
        << (tasks.contains(parentTaskPointer) && tasks.contains(childTaskPointer) &&
            tasks[parentTaskPointer].firstUserSatp != firstChildFinalEvidence.firstUserSatp
                ? "true" : "false")
        << ",\n  \"syscallCount\":" << syscalls.size()
        << ",\n  \"switchCount\":" << switches.size()
        << ",\n  \"cowStoreFaults\":" << cowFaultCount
        << ",\n  \"retainedCowFaultDetails\":" << cowFaults.size()
        << ",\n  \"sfenceVmaCount\":" << sfenceVmaCount
        << ",\n  \"retainedSfenceVmaDetails\":" << tlbEvents.size()
        << ",\n  \"hostSbiProviderPresent\":false"
        << ",\n  \"terminalPanic\":" << (terminalPanic ? "true" : "false")
        << ",\n  \"architecturalFault\":"
        << (stoppedOnArchitecturalFault ? "true" : "false")
        << ",\n  \"stopClassification\":" << JsonQuote(frontier)
        << ",\n  \"stopDetail\":" << JsonQuote(frontierDetail)
        << ",\n  \"stopPc\":" << JsonQuote(Hex(frontierPc))
        << ",\n  \"stopRaw\":" << JsonQuote(Hex(frontierRaw))
        << ",\n  \"stopInstruction\":" << JsonQuote(frontierInstruction)
        << ",\n  \"stopPrivilege\":" << JsonQuote(PrivilegeModeToString(frontierPrivilege))
        << ",\n  \"safetyCeiling\":" << kRetirementCeiling
        << ",\n  \"safetyStepCeiling\":" << kStepCeiling
        << ",\n  \"handlerLifetimeCeiling\":" << kHandlerLifetimeCeiling
        << ",\n  \"syscallLifetimeCeiling\":" << kSyscallLifetimeCeiling
        << ",\n  \"fullProof\":" << (fullProof ? "true" : "false") << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "linux-run-summary.json"), summary.str());
#if defined(RISCV33_FILESYSTEM_CONSOLE)
    WriteText(ArtifactPath(artifactDir, "filesystem-evidence.json"),
              riscv33_test::FilesystemJson(fsEvents, filesystemProof));
#endif

#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    const TaskEvidence* postExecEvidence = tasks.contains(childTaskPointer)
        ? &tasks.at(childTaskPointer) : nullptr;
    const auto jsonHexOrNull = [](uint64_t value) {
        return value == UINT64_MAX ? std::string("null") : JsonQuote(Hex(value));
    };
    std::ostringstream execveJson;
    execveJson << "{\n  \"schemaVersion\":1,\n  \"syscall\":\"execve\","
        << "\n  \"number\":221,\n  \"path\":"
        << JsonQuote(execCall == nullptr ? std::string{} : execCall->path)
        << ",\n  \"callerPc\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->ecallPc)
        << ",\n  \"callerPid\":"
        << (execveChildPidBefore == UINT64_MAX ? "null" :
            std::to_string(execveChildPidBefore))
        << ",\n  \"callerParentPid\":"
        << (execveParentPidBefore == UINT64_MAX ? "null" :
            std::to_string(execveParentPidBefore))
        << ",\n  \"taskPointer\":" << JsonQuote(Hex(execveTaskPointer))
        << ",\n  \"callerSp\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->callerSp)
        << ",\n  \"callerTp\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->callerTp)
        << ",\n  \"callerSatp\":" << JsonQuote(Hex(execveSatpBefore))
        << ",\n  \"pathnamePointer\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->args[0])
        << ",\n  \"argvPointer\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->args[1])
        << ",\n  \"envpPointer\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->args[2])
        << ",\n  \"argv\":"
        << StringArrayJson(execCall == nullptr ? std::vector<std::string>{} : execCall->argv)
        << ",\n  \"envp\":"
        << StringArrayJson(execCall == nullptr ? std::vector<std::string>{} : execCall->envp)
        << ",\n  \"argvNullTerminated\":"
        << (execCall != nullptr && execCall->argvNullTerminated ? "true" : "false")
        << ",\n  \"envpNullTerminated\":"
        << (execCall != nullptr && execCall->envpNullTerminated ? "true" : "false")
        << ",\n  \"dispatchSymbol\":"
        << JsonQuote(execCall == nullptr ? std::string{} : execCall->dispatchSymbol)
        << ",\n  \"dispatchPc\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->dispatchPc)
        << ",\n  \"returnedToNewImage\":"
        << (execCall != nullptr && execCall->returnedToNewImage ? "true" : "false")
        << ",\n  \"returnPc\":"
        << jsonHexOrNull(execCall == nullptr ? UINT64_MAX : execCall->returnPc)
        << ",\n  \"pidAfter\":"
        << (execCall == nullptr ? "null" : std::to_string(execCall->callerPid))
        << ",\n  \"newImagePc\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecFirstPc)
        << ",\n  \"newImageRaw\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecFirstRaw)
        << ",\n  \"expectedChildElfRaw\":" << JsonQuote(Hex(expectedChildFirstRaw))
        << ",\n  \"postExecUserInstructions\":"
        << (postExecEvidence == nullptr ? 0 : postExecEvidence->postExecUserInstructions)
        << ",\n  \"oldImageResumePc\":" << JsonQuote(Hex(execveOldResumePc))
        << ",\n  \"oldImageResumeRaw\":" << JsonQuote(Hex(execveOldResumeRaw))
        << ",\n  \"oldImageResumePhysical\":" << JsonQuote(Hex(execveOldResumePhysical))
        << ",\n  \"oldImageResumeTranslationOk\":"
        << (execveOldResumeFetchOk ? "true" : "false")
        << ",\n  \"oldImageContinuationResumed\":"
        << (oldImageResumeAfterExec ? "true" : "false")
        << ",\n  \"identityPreserved\":"
        << (processIdentityPreserved ? "true" : "false")
        << ",\n  \"imageReplaced\":"
        << (processImageReplaced ? "true" : "false") << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "execve-evidence.json"), execveJson.str());

    std::ostringstream transitionJson;
    transitionJson << "{\n  \"schemaVersion\":1,\n  \"oldImage\":\"/init\","
        << "\n  \"oldImageSha256\":" << JsonQuote(elfHash)
        << ",\n  \"oldEntry\":" << JsonQuote(Hex(archivePlan.plan.elfEntry))
        << ",\n  \"oldExecveCallerPc\":" << JsonQuote(Hex(execveCallPc))
        << ",\n  \"oldContinuationPc\":" << JsonQuote(Hex(execveOldResumePc))
        << ",\n  \"oldContinuationRaw\":" << JsonQuote(Hex(execveOldResumeRaw))
        << ",\n  \"newImage\":\"/bin/child\",\n  \"newImageSha256\":"
        << JsonQuote(childElfHash)
        << ",\n  \"newEntry\":" << JsonQuote(Hex(childImageEntry))
        << ",\n  \"newEntryExpectedRaw\":" << JsonQuote(Hex(expectedChildFirstRaw))
        << ",\n  \"newEntryObservedRaw\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecFirstRaw)
        << ",\n  \"sameTaskPointer\":"
        << (execCall != nullptr && postExecEvidence != nullptr &&
            execCall->taskPointer == postExecEvidence->postExecTaskPointer ? "true" : "false")
        << ",\n  \"pidBefore\":" << (execveChildPidBefore == UINT64_MAX ? "null" :
            std::to_string(execveChildPidBefore))
        << ",\n  \"pidAfter\":"
        << (TaskPid(tasks, childTaskPointer) == UINT64_MAX ? "null" :
            std::to_string(TaskPid(tasks, childTaskPointer)))
        << ",\n  \"parentPidBefore\":"
        << (execveParentPidBefore == UINT64_MAX ? "null" :
            std::to_string(execveParentPidBefore))
        << ",\n  \"parentPidAfter\":"
        << (postExecEvidence == nullptr ? "null" :
            std::to_string(postExecEvidence->parentPid))
        << ",\n  \"satpBefore\":" << JsonQuote(Hex(execveSatpBefore))
        << ",\n  \"satpAfter\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecFirstSatp)
        << ",\n  \"samePidAndParent\":"
        << (processIdentityPreserved ? "true" : "false")
        << ",\n  \"newImageInstructionRetired\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecFetchOk &&
            postExecEvidence->postExecFirstRaw == expectedChildFirstRaw ? "true" : "false")
        << ",\n  \"postExecUInstructions\":"
        << (postExecEvidence == nullptr ? 0 : postExecEvidence->postExecUserInstructions)
        << ",\n  \"oldContinuationResumed\":"
        << (oldImageResumeAfterExec ? "true" : "false") << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "process-image-transition.json"),
              transitionJson.str());

    std::ostringstream argvJson;
    argvJson << "{\n  \"schemaVersion\":1,\n  \"source\":\"Linux execve-built U-mode stack\","
        << "\n  \"entryAbi\":\"sp -> argc, argv[0..argc-1], NULL, envp[], NULL, auxv\","
        << "\n  \"newImageEntry\":" << JsonQuote(Hex(childImageEntry))
        << ",\n  \"sp\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecFirstSp)
        << ",\n  \"sp16ByteAligned\":"
        << (postExecEvidence != nullptr &&
            (postExecEvidence->postExecFirstSp & 0xFULL) == 0 ? "true" : "false")
        << ",\n  \"argc\":"
        << (postExecArgc == UINT64_MAX ? "null" : std::to_string(postExecArgc))
        << ",\n  \"argvAddress\":" << JsonQuote(Hex(postExecArgvAddress))
        << ",\n  \"argvPointers\":" << U64HexArrayJson(postExecArgvPointers)
        << ",\n  \"argv\":" << StringArrayJson(postExecArgv)
        << ",\n  \"argvNullTerminated\":"
        << (postExecArgvNullTerminated ? "true" : "false")
        << ",\n  \"envpAddress\":" << JsonQuote(Hex(postExecEnvpAddress))
        << ",\n  \"envpPointers\":" << U64HexArrayJson(postExecEnvpPointers)
        << ",\n  \"envp\":" << StringArrayJson(postExecEnvp)
        << ",\n  \"envpNullTerminated\":"
        << (postExecEnvpNullTerminated ? "true" : "false")
        << ",\n  \"guestArgvValidationSiteReached\":"
        << (postExecArgvValidatedObserved ? "true" : "false")
        << ",\n  \"guestArgvValidationSucceeded\":"
        << (argvStackValid ? "true" : "false")
        << ",\n  \"readMethod\":\"read-only production Sv39 translation\"\n}\n";
    WriteText(ArtifactPath(artifactDir, "argv-stack-evidence.json"), argvJson.str());

    std::ostringstream pageWalkJson;
    pageWalkJson << "{\n  \"schemaVersion\":1,"
        << "\n  \"sampler\":\"Sv39Mmu::inspectPageWalk and production walk/readPte\","
        << "\n  \"readOnly\":true,\n  \"writesAccessedDirtyBits\":false,"
        << "\n  \"rootProbeUse\":\"diagnostic comparison only; zero is not translation-failure proof\","
        << "\n  \"initialUserEntry\":{\n    \"taskPointer\":"
        << JsonQuote(Hex(firstUserTaskPointer))
        << ",\n    \"pid\":" << TaskPid(tasks, firstUserTaskPointer)
        << ",\n    \"privilegeCode\":" << firstUserPrivilege
        << ",\n    \"virtualAddress\":" << JsonQuote(Hex(firstUserPc))
        << ",\n    \"canonicalSv39Address\":"
        << (((firstUserPc >> 39U) == 0) || ((firstUserPc >> 39U) == 0x1FFFFFFULL)
            ? "true" : "false")
        << ",\n    \"vpnIndices\":["
        << ((firstUserPc >> 30U) & 0x1FFU) << ','
        << ((firstUserPc >> 21U) & 0x1FFU) << ','
        << ((firstUserPc >> 12U) & 0x1FFU) << ']'
        << ",\n    \"satp\":" << JsonQuote(Hex(firstUserRootAudit.satp))
        << ",\n    \"rootPpn\":" << JsonQuote(Hex(firstUserRootAudit.rootPpn))
        << ",\n    \"rootTableAddress\":" << JsonQuote(Hex(firstUserRootAudit.rootTableAddress))
        << ",\n    \"vpn2\":" << firstUserRootAudit.vpn2
        << ",\n    \"rootPteAddressMonitorProbe\":" << JsonQuote(Hex(firstUserRootAudit.pteAddress))
        << ",\n    \"rootPteMonitorProbe\":" << JsonQuote(Hex(firstUserRootAudit.pte))
        << ",\n    \"rootPteMonitorReadable\":"
        << (firstUserRootAudit.readable ? "true" : "false")
        << ",\n    \"monitorReadApi\":\"RV64CPU::readPhysical at captured explicit privilege\""
        << ",\n    \"productionPteReadApi\":\"Sv39Mmu::readPte via S-mode readPhysicalAccess\""
        << ",\n    \"monitorRootPteMatchesProduction\":"
        << (!firstUserCodeWalk.empty() && firstUserCodeWalk[0].readable &&
            firstUserRootAudit.readable &&
            firstUserCodeWalk[0].pte == firstUserRootAudit.pte ? "true" : "false")
        << ",\n    \"productionWalk\":" << WalkJson(firstUserCodeWalk)
        << ",\n    \"initialTranslationOk\":"
        << (firstUserTranslationOk ? "true" : "false")
        << ",\n    \"initialTranslationPhysical\":"
        << (firstUserTranslationOk ? JsonQuote(Hex(firstUserTranslationPhysical)) : "null")
        << ",\n    \"entryAttempts\":" << firstUserCodeEntryAttempts
        << ",\n    \"retryTranslationCaptured\":"
        << (firstUserRetryTranslationCaptured ? "true" : "false")
        << ",\n    \"retryTranslationOk\":"
        << (firstUserRetryTranslationOk ? "true" : "false")
        << ",\n    \"retryTranslationPhysical\":"
        << (firstUserRetryTranslationOk ? JsonQuote(Hex(firstUserRetryPhysical)) : "null")
        << ",\n    \"retryProductionWalk\":" << WalkJson(firstUserRetryCodeWalk)
        << ",\n    \"instructionPageFaultObserved\":"
        << (initialCodeFault != nullptr ? "true" : "false")
        << ",\n    \"linuxDemandFaultResolved\":"
        << (initialCodeDemandFaultResolved ? "true" : "false")
        << ",\n    \"stackWalk\":" << WalkJson(firstUserStackWalk)
        << ",\n    \"actualCpuStepRetired\":"
        << (tasks.contains(firstUserTaskPointer) &&
            tasks[firstUserTaskPointer].firstUserInstructionCaptured ? "true" : "false")
        << ",\n    \"actualRetiredRaw\":" << JsonQuote(Hex(firstUserRaw))
        << ",\n    \"elfExpectedRaw\":" << JsonQuote(Hex(expectedFirstUserRaw)) << "\n  },"
        << "\n  \"postExecChildEntry\":{\n    \"taskPointer\":"
        << JsonQuote(Hex(childTaskPointer))
        << ",\n    \"virtualAddress\":" << JsonQuote(Hex(childImageEntry))
        << ",\n    \"satp\":" << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                                      postExecEvidence->postExecFirstSatp)
        << ",\n    \"rootPteAddressMonitorProbe\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecRootPteAddress)
        << ",\n    \"rootPteMonitorProbe\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecRootPte)
        << ",\n    \"rootPteMonitorReadable\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecRootPteReadable
            ? "true" : "false")
        << ",\n    \"productionWalk\":"
        << (postExecEvidence == nullptr ? "[]" : WalkJson(postExecEvidence->postExecCodeWalk))
        << ",\n    \"initialTranslationOk\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecFirstTranslationOk
            ? "true" : "false")
        << ",\n    \"initialTranslationPhysical\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecFirstTranslationOk
            ? JsonQuote(Hex(postExecEvidence->postExecCodePhysical)) : "null")
        << ",\n    \"entryAttempts\":"
        << (postExecEvidence == nullptr ? 0 : postExecEvidence->postExecEntryAttempts)
        << ",\n    \"retryTranslationCaptured\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecRetryTranslationCaptured
            ? "true" : "false")
        << ",\n    \"retryTranslationOk\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecRetryTranslationOk
            ? "true" : "false")
        << ",\n    \"retryTranslationPhysical\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecRetryTranslationOk
            ? JsonQuote(Hex(postExecEvidence->postExecRetryPhysical)) : "null")
        << ",\n    \"retryProductionWalk\":"
        << (postExecEvidence == nullptr ? "[]" : WalkJson(postExecEvidence->postExecRetryCodeWalk))
        << ",\n    \"instructionPageFaultObserved\":"
        << (postExecCodeFault != nullptr ? "true" : "false")
        << ",\n    \"linuxDemandFaultResolved\":"
        << (postExecCodeDemandFaultResolved ? "true" : "false")
        << ",\n    \"stackWalk\":"
        << (postExecEvidence == nullptr ? "[]" : WalkJson(postExecEvidence->postExecStackWalk))
        << ",\n    \"actualCpuStepRetired\":"
        << (postExecEvidence != nullptr && postExecEvidence->postExecFetchOk ? "true" : "false")
        << ",\n    \"actualRetiredRaw\":"
        << jsonHexOrNull(postExecEvidence == nullptr ? UINT64_MAX :
                         postExecEvidence->postExecFirstRaw)
        << ",\n    \"elfExpectedRaw\":" << JsonQuote(Hex(expectedChildFirstRaw)) << "\n  }\n}\n";
    WriteText(ArtifactPath(artifactDir, "page-walk-audit.json"), pageWalkJson.str());
#if defined(RISCV29_REPEAT)
    WriteText(ArtifactPath(artifactDir, "execve-success.json"), execveJson.str());
    std::ostringstream repeatEvents;
    repeatEvents << "{\n  \"schemaVersion\":1,\n  \"phase\":\"RISCV-29\","
        << "\n  \"frontier\":" << JsonQuote(frontier)
        << ",\n  \"parentPid\":" << TaskPid(tasks, parentTaskPointer)
        << ",\n  \"parentTaskPointer\":" << JsonQuote(Hex(parentTaskPointer))
        << ",\n  \"firstChildPid\":" << firstChildPid
        << ",\n  \"firstChildTaskPointer\":" << JsonQuote(Hex(childTaskPointer))
        << ",\n  \"secondChildPid\":" << secondChildPid
        << ",\n  \"secondChildTaskPointer\":" << JsonQuote(Hex(secondChildTaskPointer))
        << ",\n  \"childTaskPointersDistinct\":"
        << (childTaskPointer != secondChildTaskPointer ? "true" : "false")
        << ",\n  \"firstCloneParentReturn\":"
        << jsonHexOrNull(cloneCall == nullptr ? UINT64_MAX : cloneCall->returnValue)
        << ",\n  \"secondCloneParentReturn\":"
        << jsonHexOrNull(secondCloneCall == nullptr ? UINT64_MAX : secondCloneCall->returnValue)
        << ",\n  \"firstChildExitCode\":"
        << (tasks.contains(childTaskPointer) ? tasks[childTaskPointer].exitCode : UINT64_MAX)
        << ",\n  \"secondChildExitCode\":"
        << (tasks.contains(secondChildTaskPointer) ?
            tasks[secondChildTaskPointer].exitCode : UINT64_MAX)
        << ",\n  \"firstWaitStatus\":" << parentWaitStatus
        << ",\n  \"secondWaitStatus\":" << parentSecondWaitStatus
        << ",\n  \"parentRemainedAlive\":" << (parentRemainedAlive ? "true" : "false")
        << ",\n  \"observerEventCapsValid\":"
        << (observerEventCapsValid ? "true" : "false")
        << ",\n  \"processRepeatProof\":" << (processRepeatProof ? "true" : "false")
        << ",\n  \"fullProof\":" << (fullProof ? "true" : "false") << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "process-events.json"), repeatEvents.str());

    std::ostringstream failedExecJson;
    failedExecJson << "{\n  \"schemaVersion\":1,\n  \"syscall\":\"execve\","
        << "\n  \"number\":221,\n  \"path\":"
        << JsonQuote(failedExecCall == nullptr ? std::string{} : failedExecCall->path)
        << ",\n  \"callerPc\":"
        << jsonHexOrNull(failedExecCall == nullptr ? UINT64_MAX : failedExecCall->ecallPc)
        << ",\n  \"taskPointer\":" << JsonQuote(Hex(failedExecveTaskPointer))
        << ",\n  \"callerPid\":" << failedExecveCallerPid
        << ",\n  \"callerParentPid\":" << failedExecveParentPid
        << ",\n  \"callerSp\":" << JsonQuote(Hex(failedExecveCallerSp))
        << ",\n  \"callerTp\":" << JsonQuote(Hex(failedExecveCallerTp))
        << ",\n  \"callerSatp\":" << JsonQuote(Hex(failedExecveCallerSatp))
        << ",\n  \"pathnamePointer\":"
        << jsonHexOrNull(failedExecCall == nullptr ? UINT64_MAX : failedExecCall->args[0])
        << ",\n  \"argvPointer\":"
        << jsonHexOrNull(failedExecCall == nullptr ? UINT64_MAX : failedExecCall->args[1])
        << ",\n  \"envpPointer\":"
        << jsonHexOrNull(failedExecCall == nullptr ? UINT64_MAX : failedExecCall->args[2])
        << ",\n  \"argv\":"
        << StringArrayJson(failedExecCall == nullptr ? std::vector<std::string>{} :
                           failedExecCall->argv)
        << ",\n  \"envp\":"
        << StringArrayJson(failedExecCall == nullptr ? std::vector<std::string>{} :
                           failedExecCall->envp)
        << ",\n  \"argvNullTerminated\":"
        << (failedExecCall != nullptr && failedExecCall->argvNullTerminated ? "true" : "false")
        << ",\n  \"envpNullTerminated\":"
        << (failedExecCall != nullptr && failedExecCall->envpNullTerminated ? "true" : "false")
        << ",\n  \"dispatchSymbol\":"
        << JsonQuote(failedExecCall == nullptr ? std::string{} : failedExecCall->dispatchSymbol)
        << ",\n  \"dispatchPc\":"
        << jsonHexOrNull(failedExecCall == nullptr ? UINT64_MAX : failedExecCall->dispatchPc)
        << ",\n  \"returnValueSigned\":"
        << (failedExecCall == nullptr ? 0 : static_cast<int64_t>(failedExecCall->returnValue))
        << ",\n  \"returnPc\":"
        << jsonHexOrNull(failedExecCall == nullptr ? UINT64_MAX : failedExecCall->returnPc)
        << ",\n  \"returnedTaskPointer\":"
        << JsonQuote(Hex(failedExecCall == nullptr ? 0 : failedExecCall->returnedTaskPointer))
        << ",\n  \"returnSp\":" << JsonQuote(Hex(failedExecveReturnSp))
        << ",\n  \"returnTp\":" << JsonQuote(Hex(failedExecveReturnTp))
        << ",\n  \"returnSatp\":" << JsonQuote(Hex(failedExecveReturnSatp))
        << ",\n  \"missingPathLookupObserved\":"
        << (missingPathLookupObserved ? "true" : "false")
        << ",\n  \"noElfLoadForFailedExec\":"
        << (noElfLoadForFailedExec ? "true" : "false")
        << ",\n  \"errorReturned\":" << (failedExecErrorReturned ? "true" : "false")
        << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "execve-failure.json"), failedExecJson.str());

    std::ostringstream recoveryJson;
    recoveryJson << "{\n  \"schemaVersion\":1,\n  \"sameTaskPointer\":"
        << (failedExecveTaskPointer == secondChildTaskPointer ? "true" : "false")
        << ",\n  \"pid\":" << failedExecveCallerPid
        << ",\n  \"parentPid\":" << failedExecveParentPid
        << ",\n  \"failureCallPc\":" << JsonQuote(Hex(failedExecveCallerPc))
        << ",\n  \"resumePc\":" << JsonQuote(Hex(failedExecveResumePc))
        << ",\n  \"resumeRaw\":" << JsonQuote(Hex(failedExecveResumeRaw))
        << ",\n  \"expectedElfRaw\":" << JsonQuote(Hex(expectedFailedResumeRaw))
        << ",\n  \"resumeA0Signed\":"
        << static_cast<int64_t>(failedExecveResumeA0)
        << ",\n  \"resumeSp\":" << JsonQuote(Hex(failedExecveResumeSp))
        << ",\n  \"originalImageTraceObserved\":"
        << (failedExecOriginalImageResumed ? "true" : "false")
        << ",\n  \"stackUsableAfterFailure\":"
        << (failedExecStackUseValid ? "true" : "false")
        << ",\n  \"identityPreserved\":"
        << (failedExecIdentityPreserved ? "true" : "false")
        << ",\n  \"getpidGetppidAndRecoveryWriteObserved\":"
        << (secondChildSyscallsValid ? "true" : "false")
        << ",\n  \"sentinelBefore\":" << JsonQuote(Hex(failedExecveSentinelBefore))
        << ",\n  \"sentinelAfter\":" << JsonQuote(Hex(failedExecveSentinelAfter))
        << ",\n  \"sentinelPreserved\":"
        << (failedExecveSentinelBefore == failedExecveSentinelAfter &&
            failedExecveSentinelAfterReadable ? "true" : "false")
        << ",\n  \"proof\":" << (failedExecOriginalImageResumed &&
            failedExecIdentityPreserved && secondChildSyscallsValid ? "true" : "false")
        << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "original-image-recovery.json"), recoveryJson.str());

    std::ostringstream memoryJson;
    memoryJson << "{\n  \"schemaVersion\":1,\n  \"address\":"
        << JsonQuote(Hex(privateSentinelVa))
        << ",\n  \"initialParentValue\":" << JsonQuote(Hex(secondParentSentinelInitial))
        << ",\n  \"parentAfterReapValue\":" << JsonQuote(Hex(secondParentSentinel))
        << ",\n  \"childBeforeStoreValue\":" << JsonQuote(Hex(secondChildSentinelBefore))
        << ",\n  \"childAfterStoreValue\":" << JsonQuote(Hex(secondChildSentinelAfter))
        << ",\n  \"failedExecBeforeValue\":" << JsonQuote(Hex(failedExecveSentinelBefore))
        << ",\n  \"failedExecAfterValue\":" << JsonQuote(Hex(failedExecveSentinelAfter))
        << ",\n  \"parentInitialPhysical\":"
        << JsonQuote(Hex(secondParentSentinelInitialPaddr))
        << ",\n  \"parentAfterReapPhysical\":"
        << JsonQuote(Hex(secondParentSentinelPaddr))
        << ",\n  \"childBeforeStorePhysical\":"
        << JsonQuote(Hex(secondChildSentinelBeforePaddr))
        << ",\n  \"childAfterStorePhysical\":"
        << JsonQuote(Hex(secondChildSentinelAfterPaddr))
        << ",\n  \"cowFaultObserved\":"
        << (secondSentinelCowFault != cowFaults.end() ? "true" : "false")
        << ",\n  \"cowFaultPc\":"
        << jsonHexOrNull(secondSentinelCowFault == cowFaults.end() ? UINT64_MAX :
                         secondSentinelCowFault->pc)
        << ",\n  \"cowFaultAddress\":"
        << jsonHexOrNull(secondSentinelCowFault == cowFaults.end() ? UINT64_MAX :
                         secondSentinelCowFault->stval)
        << ",\n  \"parentValuePreserved\":"
        << (secondParentSentinel == secondParentSentinelInitial ? "true" : "false")
        << ",\n  \"physicalIsolation\":"
        << (secondSentinelCowValid &&
            secondChildSentinelAfterPaddr != secondParentSentinelPaddr ? "true" : "false")
        << ",\n  \"failedExecMemoryPreserved\":"
        << (failedExecveSentinelAfter == failedExecveSentinelBefore ? "true" : "false")
        << ",\n  \"proof\":" << (secondSentinelPreserved && secondSentinelCowValid
            ? "true" : "false") << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "user-memory-evidence.json"), memoryJson.str());

    std::ostringstream waitJson;
    waitJson << "{\n  \"schemaVersion\":1,\n  \"firstWait\":{\n    \"childPid\":"
        << firstChildPid << ",\n    \"returnPid\":"
        << jsonHexOrNull(waitedChildCall == nullptr ? UINT64_MAX : waitedChildCall->returnValue)
        << ",\n    \"statusAddress\":" << JsonQuote(Hex(waitStatusVa))
        << ",\n    \"status\":" << parentWaitStatus
        << ",\n    \"valid\":" << (wait4Valid ? "true" : "false") << "\n  },"
        << "\n  \"secondWait\":{\n    \"childPid\":" << secondChildPid
        << ",\n    \"returnPid\":"
        << jsonHexOrNull(secondWaitCall == nullptr ? UINT64_MAX : secondWaitCall->returnValue)
        << ",\n    \"statusAddress\":" << JsonQuote(Hex(secondWaitStatusVa))
        << ",\n    \"status\":" << parentSecondWaitStatus
        << ",\n    \"valid\":" << (secondWait4Valid ? "true" : "false") << "\n  },"
        << "\n  \"noChildWait\":{\n    \"returnValueSigned\":"
        << (noChildWait == syscalls.end() ? 0 :
            static_cast<int64_t>(noChildWait->returnValue))
        << ",\n    \"valid\":" << (secondNoChildWaitValid ? "true" : "false")
        << "\n  },\n  \"secondWaitBlocked\":"
        << (secondWaitBlocked ? "true" : "false")
        << ",\n  \"switchedBackToParent\":"
        << (secondSwitchedBack ? "true" : "false")
        << ",\n  \"proof\":" << (secondWait4Valid && secondNoChildWaitValid &&
            secondWaitBlocked && secondSwitchedBack ? "true" : "false") << "\n}\n";
    WriteText(ArtifactPath(artifactDir, "wait4-evidence.json"), waitJson.str());
#endif
#endif

    std::ostringstream trapSummary;
    trapSummary << "{\n  \"schemaVersion\":1,\n  \"outcome\":"
        << JsonQuote(fullProof ? "complete" : frontier)
        << ",\n  \"firstCausativePc\":" << JsonQuote(Hex(frontierPc))
        << ",\n  \"rawInstruction\":" << JsonQuote(Hex(frontierRaw))
        << ",\n  \"instruction\":" << JsonQuote(frontierInstruction)
        << ",\n  \"privilege\":" << JsonQuote(PrivilegeModeToString(frontierPrivilege))
        << ",\n  \"retired\":" << retired
        << ",\n  \"retainedPrehistory\":[";
    size_t preIndex = 0;
    for (const auto& item : prehistory) {
        trapSummary << (preIndex++ == 0 ? "" : ",")
            << "{\"pc\":" << JsonQuote(Hex(item.pc))
            << ",\"raw\":" << JsonQuote(Hex(item.raw))
            << ",\"retired\":" << item.retired
            << ",\"privilege\":" << JsonQuote(PrivilegeModeToString(item.privilege))
            << ",\"outcome\":" << JsonQuote(StepOutcomeToString(item.outcome)) << '}';
    }
    trapSummary << "]\n}\n";
    WriteText(ArtifactPath(artifactDir, "linux-frontier.json"), trapSummary.str());
#if defined(RISCV28_EXECVE) || defined(RISCV29_REPEAT) || defined(RISCV32_COMMAND_LAUNCHER)
    WriteText(ArtifactPath(artifactDir, "frontier.json"), trapSummary.str());
#endif

    std::cout << kPhaseName << " checks=" << g_checks << " failures=" << g_failures
        << " retired=" << retired << " U=" << retiredByPrivilege[0]
        << " S=" << retiredByPrivilege[1] << " M=" << retiredByPrivilege[2]
        << " parentPID=" << TaskPid(tasks, parentTaskPointer)
        << " childPID=" << TaskPid(tasks, childTaskPointer)
        << " frontier=" << frontier << '\n';
    return fullProof && g_failures == 0 ? "Outcome A" : "partial_or_insufficient";
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 11) {
        std::cerr << "usage: test_riscv_linux_process_lifecycle fw_jump.bin fw_jump.elf Image manifest.json config vmlinux initramfs.cpio init.elf platform.dtb artifact_dir\n";
        return 2;
    }
    const std::string outcome = RunProcessLifecycle(argc, argv);
    return outcome == "Outcome A" ? 0 : 1;
}
