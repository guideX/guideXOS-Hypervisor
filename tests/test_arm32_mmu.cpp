#include "ARM32ISAPlugin.h"
#include "VirtualMachine.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using State = ia64::ARM32ISAState;
using Result = ia64::ISAExecutionResult;
int checks = 0;
int failures = 0;

void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) {
        ++failures;
        std::cerr << "[ARM32 MMU] " << message << '\n';
    }
}

void writeWord(ia64::IMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t bytes[] = {uint8_t(value), uint8_t(value >> 8),
                             uint8_t(value >> 16), uint8_t(value >> 24)};
    memory.Write(address, bytes, sizeof bytes);
}

uint32_t readWord(const ia64::IMemory& memory, uint32_t address) {
    uint8_t bytes[4]{};
    memory.Read(address, bytes, sizeof bytes);
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
           (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

uint32_t cp15(bool read, unsigned crn, unsigned crm, unsigned opc1 = 0,
              unsigned opc2 = 0, unsigned rt = 0, unsigned cond = 14) {
    return (cond << 28) | 0x0E000010U | (opc1 << 21) | (unsigned(read) << 20) |
           (crn << 16) | (rt << 12) | (15U << 8) | (opc2 << 5) | crm;
}

uint32_t section(uint32_t physicalBase, unsigned domain, unsigned ap,
                 bool executeNever = false) {
    return (physicalBase & 0xFFF00000U) | 0x00010000U | 0x00001000U |
           ((ap & 3U) << 10) | ((ap & 4U) << 13) | ((domain & 15U) << 5) |
           (executeNever ? 0x10U : 0U) | 2U;
}

void installBaseMap(ia64::IMemory& memory, uint32_t dataSection,
                    unsigned ap = 3, unsigned domain = 0, bool xn = false) {
    writeWord(memory, 0x4000, section(0, 0, 3));
    writeWord(memory, 0x4008, section(0, 0, 3));
    writeWord(memory, 0x400C, section(dataSection, domain, ap, xn));
}

void enable(State& state, uint32_t dacr = 1) {
    check(state.writeTTBR0(0x4000), "TTBR0 accepts aligned first-level table base");
    check(state.writeTTBR1(0x8000), "TTBR1 stores aligned but unselected base");
    check(state.writeTTBCR(0), "TTBCR N=0 selects TTBR0 for all VAs");
    check(state.writeDACR(dacr), "DACR stores supported domain modes");
    check(state.writeSCTLR(State::kSctlrFixed | State::kSctlrM), "SCTLR.M enables translation");
}

void testCP15State() {
    ia64::Memory memory(0x10000, false);
    ia64::ARM32ISAPlugin plugin;
    auto& state = static_cast<State&>(plugin.getState());
    auto run = [&](uint32_t instruction) {
        writeWord(memory, 0x100, instruction);
        state.setPC(0x100);
        return plugin.step(memory);
    };

    check(state.getTTBR0() == 0 && state.getTTBR1() == 0 && state.getTTBCR() == 0 &&
          state.getDACR() == 0 && (state.getSCTLR() & State::kSctlrM) == 0,
          "translation register reset values are deterministic and MMU is disabled");
    state.writeRegister(0, 0x4000);
    check(run(cp15(false, 2, 0, 0, 0)) == Result::CONTINUE && state.getTTBR0() == 0x4000,
          "guest MCR writes TTBR0");
    state.writeRegister(0, 0x8000);
    check(run(cp15(false, 2, 0, 0, 1)) == Result::CONTINUE && state.getTTBR1() == 0x8000,
          "guest MCR writes TTBR1");
    state.writeRegister(0, 0);
    check(run(cp15(false, 2, 0, 0, 2)) == Result::CONTINUE && state.getTTBCR() == 0,
          "guest MCR writes fixed TTBCR N=0");
    state.writeRegister(0, 0x00000005);
    check(run(cp15(false, 3, 0)) == Result::CONTINUE && state.getDACR() == 5,
          "guest MCR writes Client and no-access domains");
    check(run(cp15(true, 2, 0, 0, 0)) == Result::CONTINUE && state.readRegister(0) == 0x4000,
          "guest MRC reads TTBR0");
    check(run(cp15(true, 2, 0, 0, 1)) == Result::CONTINUE && state.readRegister(0) == 0x8000,
          "guest MRC reads TTBR1");
    check(run(cp15(true, 2, 0, 0, 2)) == Result::CONTINUE && state.readRegister(0) == 0,
          "guest MRC reads TTBCR");
    check(run(cp15(true, 3, 0)) == Result::CONTINUE && state.readRegister(0) == 5,
          "guest MRC reads DACR");

    for (const auto bad : std::array<std::array<unsigned, 2>, 4>{{
             {{2, 0}}, {{2, 1}}, {{2, 2}}, {{3, 0}}}}) {
        state.reset();
        uint32_t value = bad[0] == 2 && bad[1] < 2 ? 0x4001U :
                         bad[0] == 2 ? 1U : 2U;
        state.writeRegister(0, value);
        state.setPC(0x100);
        const auto before = plugin.serialize_state();
        check(run(cp15(false, bad[0], 0, 0, bad[1])) == Result::EXCEPTION &&
              plugin.serialize_state() == before,
              "unsupported TTBR alignment, TTBCR setting, or DACR mode is atomic");
    }

    state.reset();
    state.setCPSR(0x10);
    state.writeRegister(0, 0x4000);
    const auto before = plugin.serialize_state();
    check(run(cp15(false, 2, 0)) == Result::CONTINUE && state.getPC() == 4 &&
          state.getMode() == State::Mode::Undefined && state.getSPSR() == 0x10 &&
          state.getTTBR0() == 0, "User CP15 translation write takes Undefined exception");
    check(before != plugin.serialize_state(), "User CP15 rejection changes only exception state");
}

void testTranslatedAccessesAndFaults() {
    constexpr uint32_t vaData = 0x00310020;
    constexpr uint32_t paData = 0x00010020;
    constexpr uint32_t value = 0xA1B2C3D4;

    // MMU-disabled control: the same architectural load uses the VA directly.
    {
        ia64::Memory memory(0x40000, false);
        ia64::ARM32ISAPlugin plugin;
        auto& state = static_cast<State&>(plugin.getState());
        installBaseMap(memory, 0x10000, 3, 0, true);
        writeWord(memory, 0x100, 0xE5910000U);
        writeWord(memory, 0x2000, 0x11223344U);
        writeWord(memory, paData, value);
        state.writeTTBR0(0x4000);
        state.writeRegister(1, 0x2000);
        state.setPC(0x100);
        check(plugin.step(memory) == Result::CONTINUE && state.readRegister(0) == 0x11223344U,
              "MMU-disabled control ignores an installed translation table");
    }

    // A 1 MiB section maps instruction fetches and data to different physical
    // backing addresses. Guest-visible page table setup is covered below.
    {
        ia64::Memory memory(0x40000, false);
        ia64::ARM32ISAPlugin plugin;
        auto& state = static_cast<State&>(plugin.getState());
        installBaseMap(memory, 0x10000, 3, 0, true);
        writeWord(memory, 0x100, 0xE5910000U); // LDR r0,[r1]
        writeWord(memory, 0x104, 0xE5810000U); // STR r0,[r1]
        writeWord(memory, paData, value);
        enable(state);
        state.writeRegister(1, vaData);
        state.setPC(0x100);
        check(plugin.step(memory) == Result::CONTINUE && state.readRegister(0) == value &&
              state.getPC() == 0x104, "section walk forms the translated read physical address");
        state.writeRegister(1, vaData + 4);
        state.writeRegister(0, 0x55667788);
        check(plugin.step(memory) == Result::CONTINUE && readWord(memory, paData + 4) == 0x55667788,
              "section walk commits translated store at physical backing address");
    }

    // User AP and XN checks, with faulting writeback/register results intact.
    {
        ia64::Memory memory(0x40000, false);
        ia64::ARM32ISAPlugin plugin;
        auto& state = static_cast<State&>(plugin.getState());
        installBaseMap(memory, 0x10000, 2, 0, true); // PL1 RW, PL0 RO.
        writeWord(memory, 0x100, 0xE5910000U); // LDR r0,[r1]
        writeWord(memory, 0x104, 0xE5A10004U); // STR r0,[r1,#4]!
        writeWord(memory, 0x10, 0xE25EF004U); // Abort skip and return.
        writeWord(memory, paData, value);
        enable(state);
        state.setCPSR(0x10);
        state.writeRegister(1, vaData);
        state.setPC(0x100);
        check(plugin.step(memory) == Result::CONTINUE && state.readRegister(0) == value,
              "AP=2 permits User read");
        state.setPC(0x104);
        state.writeRegister(0, 0xDEADBEEF);
        check(plugin.step(memory) == Result::CONTINUE && state.getMode() == State::Mode::Abort &&
              state.getDFSR() == (0x800U | 13U) && state.getDFAR() == vaData + 4 &&
              state.readRegister(1) == vaData && readWord(memory, paData + 4) == 0,
              "User write Permission fault records WnR and suppresses data and writeback");
        check(plugin.step(memory) == Result::CONTINUE && state.getMode() == State::Mode::User &&
              state.getPC() == 0x108, "Data Abort handler returns past the faulting store");
    }

    // Domains: no-access faults, Client checks AP, Manager bypasses AP/XN.
    {
        ia64::Memory memory(0x40000, false);
        ia64::ARM32ISAPlugin plugin;
        auto& state = static_cast<State&>(plugin.getState());
        installBaseMap(memory, 0x10000, 0, 1, true); // AP=0, domain 1.
        writeWord(memory, 0x100, 0xE5910000U);
        writeWord(memory, 0x10, 0xE25EF004U);
        writeWord(memory, paData, value);
        enable(state, 1); // Domain 0 Client for code, domain 1 no-access for data.
        state.writeRegister(1, vaData);
        state.setPC(0x100);
        const auto domainResult = plugin.step(memory);
        check(domainResult == Result::CONTINUE && state.getDFSR() == 0x19 &&
              state.getDFAR() == vaData && state.getPC() == 0x10,
              "DACR no-access domain produces section Domain fault");
        state.reset();
        installBaseMap(memory, 0x10000, 0, 1, true);
        enable(state, 1U | (3U << 2)); // Domain 0 Client, domain 1 Manager.
        state.writeRegister(1, vaData);
        state.setPC(0x100);
        const auto managerResult = plugin.step(memory);
        check(managerResult == Result::CONTINUE && state.readRegister(0) == value,
              "Manager domain bypasses AP and XN checks");
    }

    // Translation, Domain and XN instruction-fetch faults take Prefetch Abort.
    // IFSR has no Domain field, even when the first-level descriptor has one.
    enum class FetchFault { Translation, ReservedWithoutPxn, Domain, Xn };
    for (const FetchFault fault : {FetchFault::Translation, FetchFault::ReservedWithoutPxn,
                                   FetchFault::Domain, FetchFault::Xn}) {
        ia64::Memory memory(0x40000, false);
        ia64::ARM32ISAPlugin plugin;
        auto& state = static_cast<State&>(plugin.getState());
        if (fault == FetchFault::Translation) writeWord(memory, 0x4000, 0);
        else if (fault == FetchFault::ReservedWithoutPxn) writeWord(memory, 0x4000, 3);
        else writeWord(memory, 0x4000, section(0, 1, 3, fault == FetchFault::Xn));
        writeWord(memory, 0x4008, section(0, 0, 3));
        writeWord(memory, 0x100, 0xE3A00001U);
        writeWord(memory, 0x0C, 0xE25EF004U);
        enable(state, fault == FetchFault::Xn ? 5U : 1U);
        state.writeVBAR(0x00200000);
        state.setPC(0x100);
        const uint32_t expected = (fault == FetchFault::Translation ||
                                   fault == FetchFault::ReservedWithoutPxn) ? 5U :
                                  fault == FetchFault::Domain ? 9U : 13U;
        check(plugin.step(memory) == Result::CONTINUE && state.getPC() == 0x0020000C &&
              state.getIFSR() == expected && state.getIFAR() == 0x100 &&
              state.readRegister(0) == 0,
              fault == FetchFault::Translation ? "fault descriptor causes first-level Prefetch Translation fault" :
              fault == FetchFault::ReservedWithoutPxn ? "reserved type 11 causes Translation fault without PXN support" :
              fault == FetchFault::Domain ? "no-access domain causes Prefetch Domain fault without IFSR domain bits" :
              "section XN causes Prefetch Permission fault without IFSR domain bits");
        check(plugin.step(memory) == Result::CONTINUE && state.getPC() == 0x100,
              "Prefetch Abort return retries faulting VA");
    }

    // A misaligned access is checked before the first-level walk. A valid
    // section with unsupported attributes is an emulator error, not a guest
    // fault, and backing errors do not update DFSR/DFAR.
    {
        ia64::Memory memory(0x40000, false);
        ia64::ARM32ISAPlugin plugin;
        auto& state = static_cast<State&>(plugin.getState());
        writeWord(memory, 0x4000, section(0, 0, 3)); // Keep the instruction fetch mapped.
        writeWord(memory, 0x100, 0xE5910000U);
        writeWord(memory, 0x10, 0xE25EF008U);
        enable(state);
        state.writeSCTLR(State::kSctlrFixed | State::kSctlrM | State::kSctlrA);
        state.writeRegister(1, 0x00500001); // Unmapped and misaligned.
        state.setPC(0x100);
        check(plugin.step(memory) == Result::CONTINUE && state.getDFSR() == 1 &&
              state.getDFAR() == 0x00500001,
              "SCTLR.A alignment fault precedes translation walk");

        state.reset();
        installBaseMap(memory, 0xF00000, 3, 0, true);
        writeWord(memory, 0x100, 0xE5910000U);
        enable(state);
        state.writeRegister(1, vaData);
        state.setPC(0x100);
        const auto before = plugin.serialize_state();
        check(plugin.step(memory) == Result::EXCEPTION && plugin.serialize_state() == before,
              "final physical backing failure does not become a guest translation abort");

        state.reset();
        installBaseMap(memory, 0x10000, 3, 0, true);
        // 01 is a valid coarse-table descriptor, excluded by this profile.
        writeWord(memory, 0x400C, 0x00005001);
        enable(state);
        writeWord(memory, 0x100, 0xE5910000U);
        state.writeRegister(1, vaData);
        state.setPC(0x100);
        const auto beforeUnsupported = plugin.serialize_state();
        check(plugin.step(memory) == Result::EXCEPTION &&
              plugin.serialize_state() == beforeUnsupported &&
              !plugin.lastSystemControlError().empty(),
              "coarse descriptor is an emulator unsupported case without guest fault state");

    }
}

class WalkAbortMemory final : public ia64::IMemory {
public:
    explicit WalkAbortMemory(size_t size) : bytes_(size) {}
    void Read(uint64_t address, uint8_t* dest, size_t size) const override {
        if (address == failAddress_) throw ia64::ARM32ExternalAbort();
        if (address + size > bytes_.size()) throw std::out_of_range("walk test read");
        std::copy_n(bytes_.data() + address, size, dest);
    }
    void Write(uint64_t address, const uint8_t* src, size_t size) override {
        if (address + size > bytes_.size()) throw std::out_of_range("walk test write");
        std::copy_n(src, size, bytes_.data() + address);
    }
    void loadBuffer(uint64_t address, const uint8_t* src, size_t size) override {
        Write(address, src, size);
    }
    void loadBuffer(uint64_t address, const std::vector<uint8_t>& src) override {
        Write(address, src.data(), src.size());
    }
    size_t GetTotalSize() const override { return bytes_.size(); }
    void Clear() override { std::fill(bytes_.begin(), bytes_.end(), 0); }
    const uint8_t* GetRawData() const override { return bytes_.data(); }
    uint32_t failAddress_ = 0x400C;
private:
    std::vector<uint8_t> bytes_;
};

void testWalkFailureClassification() {
    WalkAbortMemory memory(0x40000);
    ia64::ARM32ISAPlugin plugin;
    auto& state = static_cast<State&>(plugin.getState());
    installBaseMap(memory, 0x10000, 3, 0, true);
    writeWord(memory, 0x100, 0xE5910000U);
    writeWord(memory, 0x10, 0xE25EF008U);
    enable(state);
    state.writeRegister(1, 0x00310020);
    state.setPC(0x100);
    check(plugin.step(memory) == Result::CONTINUE && state.getMode() == State::Mode::Abort &&
          state.getDFSR() == 12 && state.getDFAR() == 0x00310020,
          "explicit translation-table bus abort is reported as level-one walk abort");
}

void testWalkEveryAccess() {
    ia64::Memory memory(0x00300000, false);
    ia64::ARM32ISAPlugin plugin;
    auto& state = static_cast<State&>(plugin.getState());
    installBaseMap(memory, 0x00100000, 3, 0, true);
    writeWord(memory, 0x100, 0xE5910000U); // LDR r0,[r1]
    writeWord(memory, 0x00110020, 0x11223344U);
    writeWord(memory, 0x00210020, 0xAABBCCDDU);
    enable(state);
    state.writeRegister(1, 0x00310020);
    state.setPC(0x100);
    check(plugin.step(memory) == Result::CONTINUE && state.readRegister(0) == 0x11223344U,
          "initial section descriptor maps to the first physical section");

    // Change the live descriptor without a TLBI. With no TLB in this profile,
    // the following access must observe the new physical section immediately.
    writeWord(memory, 0x400C, section(0x00200000, 0, 3, true));
    state.writeRegister(0, 0);
    state.setPC(0x100);
    check(plugin.step(memory) == Result::CONTINUE && state.readRegister(0) == 0xAABBCCDDU,
          "descriptor change is visible on the next walk without TLB invalidation");
}

std::vector<uint8_t> loadFixture() {
    std::ifstream stream(std::string(GUIDEXOS_ARM32_FIXTURE_DIR) + "/a32_mmu.bin",
                         std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

struct ReplayPoint {
    std::string name;
    std::vector<uint8_t> cpu;
    std::vector<uint8_t> memory;
};

std::vector<uint8_t> memoryBytes(const ia64::Memory& memory) {
    std::vector<uint8_t> bytes(memory.GetTotalSize());
    memory.Read(0, bytes.data(), bytes.size());
    return bytes;
}

bool completed(const State& state) {
    return state.readRegister(11) == 0x66 && state.getMode() == State::Mode::User;
}

bool executeToCompletion(ia64::VirtualMachine& vm, ia64::ARM32ISAPlugin& plugin,
                         unsigned maxSteps = 256) {
    auto& state = static_cast<State&>(plugin.getState());
    for (unsigned i = 0; i < maxSteps; ++i) {
        if (completed(state)) return true;
        if (!vm.step()) return false;
    }
    return completed(state);
}

void testProductionWorkloadAndSnapshots() {
    const auto code = loadFixture();
    check(code.size() > 0x1000, "independently assembled MMU fixture is present");
    if (code.size() <= 0x1000) return;

    for (uint32_t placement : {0x1000U, 0x2000U}) {
        ia64::VirtualMachine vm(0x40000, 1, "ARM32");
        check(vm.init(), "initialize production translation VM");
        auto& memory = dynamic_cast<ia64::Memory&>(vm.getMemory());
        if (placement == 0x1000) {
            memory.loadBuffer(0, code);
        } else {
            memory.loadBuffer(0, code.data(), 0x1000);
            memory.loadBuffer(placement, code.data() + 0x1000, code.size() - 0x1000);
        }
        writeWord(memory, 0x10020, 0xAABBCCDD);
        auto* context = vm.getCPUContext(0);
        auto* plugin = context ? dynamic_cast<ia64::ARM32ISAPlugin*>(context->isaPlugin.get()) : nullptr;
        check(plugin != nullptr, "registered production ARM32 plugin");
        if (!plugin) continue;
        auto& state = static_cast<State&>(plugin->getState());
        state.setPC(placement);

        std::vector<ReplayPoint> replay;
        replay.push_back({"MMU disabled before guest table setup",
                          plugin->serialize_state(), memoryBytes(memory)});
        bool capturedEnable = false, capturedSuccess = false;
        bool capturedFault = false, capturedDomainFault = false, capturedHandler = false;
        unsigned executedSteps = 0;
        for (unsigned step = 0; step < 256 && !completed(state); ++step) {
            const uint32_t pc = state.getPC();
            if (!capturedEnable && (state.getSCTLR() & State::kSctlrM)) {
                replay.push_back({"MMU enabled before first translated access",
                                  plugin->serialize_state(), memoryBytes(memory)});
                capturedEnable = true;
            }
            if (!capturedSuccess && pc == 0x0020000C && state.readRegister(4) == 0xAABBCCDD) {
                replay.push_back({"after successful non-identity translated load",
                                  plugin->serialize_state(), memoryBytes(memory)});
                capturedSuccess = true;
            }
            if (!capturedFault && state.getMode() == State::Mode::Abort && pc == 0x00200010) {
                replay.push_back({"after Permission Data Abort entry",
                                  plugin->serialize_state(), memoryBytes(memory)});
                capturedFault = true;
            }
            if (!capturedDomainFault && state.getMode() == State::Mode::Abort &&
                pc == 0x00200010 && state.getDFSR() == 0x19) {
                replay.push_back({"after nonzero-domain Data Abort entry",
                                  plugin->serialize_state(), memoryBytes(memory)});
                capturedDomainFault = true;
            }
            if (capturedFault && !capturedHandler && state.getMode() == State::Mode::Abort &&
                pc == 0x00200014) {
                replay.push_back({"inside Abort handler after DFSR read",
                                  plugin->serialize_state(), memoryBytes(memory)});
                capturedHandler = true;
            }
            if (!vm.step()) {
                check(false, "production VM executes translated guest instruction");
                break;
            }
            ++executedSteps;
        }
        check(completed(state), "guest-configured translation workload reaches signature at placement " +
              std::to_string(placement));
        check(executedSteps == 59,
              "production VM follows the 59-instruction independently observed QEMU workload");
        check(capturedEnable && capturedSuccess && capturedFault && capturedDomainFault &&
              capturedHandler,
              "capture MMU enabled, translated success, permission/domain aborts, and handler");
        check(state.getTTBR0() == 0x4000 && state.getTTBCR() == 0 && state.getDACR() == 1 &&
              (state.getSCTLR() & State::kSctlrM), "guest CP15 state matches the selected profile");
        check(readWord(memory, 0x4000) == 0x00011C02 &&
              readWord(memory, 0x4008) == 0x00011C02 &&
              readWord(memory, 0x400C) == 0x00021812 &&
              readWord(memory, 0x4010) == 0x00011C22,
              "guest stores configured the section table in physical guest-visible memory");
        check(readWord(memory, 0x10020) == 0xAABBCCDD &&
              readWord(memory, 0x10024) == 0xAABBCCDD,
              "virtual data access updated independently inspected physical backing");
        check(readWord(memory, 0x6000) == 0x80D && readWord(memory, 0x6004) == 0x00310024 &&
              readWord(memory, 0x6008) == 0x19 && readWord(memory, 0x600C) == 0x00400020 &&
              readWord(memory, 0x6010) == 5 && readWord(memory, 0x6014) == 0x00500020,
              "Abort handler observed Permission, Domain, and Translation fault classes");
        check(state.readRegister(11) == 0x66 && state.readRegister(10) == 0x6018 &&
              state.getMode() == State::Mode::User && state.readRegister(12) == 0xAABBCCDD,
              "workload has deterministic completion and privilege signature");

        for (const auto& point : replay) {
            ia64::VirtualMachine restoredVm(0x40000, 1, "ARM32");
            check(restoredVm.init(), "initialize fresh VM for MMU snapshot continuation");
            auto& restoredMemory = dynamic_cast<ia64::Memory&>(restoredVm.getMemory());
            restoredMemory.loadBuffer(0, point.memory);
            auto* restoredContext = restoredVm.getCPUContext(0);
            auto* restoredPlugin = restoredContext ?
                dynamic_cast<ia64::ARM32ISAPlugin*>(restoredContext->isaPlugin.get()) : nullptr;
            check(restoredPlugin != nullptr, "fresh VM owns ARM32 state for restore");
            if (!restoredPlugin) continue;
            check(restoredPlugin->deserialize_state(point.cpu), point.name + " snapshot restores");
            const bool originalDone = executeToCompletion(vm, *plugin);
            const bool restoredDone = executeToCompletion(restoredVm, *restoredPlugin);
            check(originalDone && restoredDone && plugin->serialize_state() ==
                  restoredPlugin->serialize_state() && memoryBytes(memory) ==
                  memoryBytes(restoredMemory), point.name + " continuation is deterministic");
        }
    }
}

} // namespace

int runArm32MMUTests() {
    testCP15State();
    testTranslatedAccessesAndFaults();
    testWalkFailureClassification();
    testWalkEveryAccess();
    testProductionWorkloadAndSnapshots();
    std::cout << "ARM32 MMU checks: " << checks << ", failures: " << failures << '\n';
    return failures ? 1 : 0;
}
