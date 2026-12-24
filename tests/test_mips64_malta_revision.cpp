#include "Mips64ISAPlugin.h"
#include "Mips64MaltaBootstrap.h"
#include "Mips64FullSnapshot.h"
#include "VirtualMachine.h"
#include "memory.h"
#include "logger.h"

#include <windows.h>
#include <wincrypt.h>
#undef ERROR

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ia64;
using namespace mips64;

namespace {
unsigned failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::cerr << "FAIL " << __LINE__ << " " #x "\n"; } } while (false)

uint32_t word(const uint8_t* bytes, bool little) {
    uint32_t result = 0;
    for (unsigned i = 0; i < 4; ++i)
        result |= uint32_t(bytes[i]) << (8 * (little ? i : 3 - i));
    return result;
}

uint32_t readWord(PhysicalAddressMap& bus, uint64_t address, bool little) {
    std::array<uint8_t, 4> bytes{};
    bus.Read(address, bytes.data(), bytes.size());
    return word(bytes.data(), little);
}

template<class F> bool rejects(F operation, PhysicalBusErrorCode code) {
    try { operation(); } catch (const PhysicalBusError& error) {
        return error.code() == code;
    }
    return false;
}

Mips64Cpu& core(VirtualMachine& vm) {
    auto* context = vm.getCPUContext(0);
    auto* plugin = context ? dynamic_cast<Mips64ISAPlugin*>(context->isaPlugin.get()) : nullptr;
    if (!plugin) throw std::runtime_error("MIPS64 CPU unavailable");
    return plugin->core();
}

// Integrity covers the complete snapshot, including guest memory and devices.
// Only the host console invalidation epoch is normalized after validating both.
bool sameSnapshot(const Mips64FullVmSnapshot& a, Mips64FullVmSnapshot& b) {
    if (!a.ValidateIntegrity() || !b.ValidateIntegrity()) return false;
    b.console.generation = a.console.generation;
    return b.RefreshIntegrity() && a.integrityChecksum == b.integrityChecksum;
}

void testBus(bool little) {
    MaltaBootstrapConfig config;
    config.endianness = little ? Mips64Endianness::Little : Mips64Endianness::Big;
    config.useBuiltInDemoRom = false;
    config.bootRom.resize(64);
    for (size_t i = 0; i < config.bootRom.size(); ++i)
        config.bootRom[i] = static_cast<uint8_t>(i + 1);
    const std::array<uint8_t, 4> original = little
        ? std::array<uint8_t, 4>{0x08, 0x20, 0xc6, 0x34}
        : std::array<uint8_t, 4>{0x34, 0xc6, 0x20, 0x08};
    std::copy(original.begin(), original.end(), config.bootRom.begin() + 0x10);
    PhysicalAddressMap bus;
    MaltaBootstrapBoard board(bus, config);
    CHECK(readWord(bus, 0x1fc00010, little) == 0x00000420);
    CHECK(readWord(bus, 0x1e000010, little) == 0x34c62008);
    const uint32_t revision = readWord(bus, 0x1fc00010, little);
    CHECK((revision >> 24) == 0);
    CHECK(((revision >> 16) & 0xff) == 0);
    CHECK(((revision >> 10) & 0x3f) == 1);
    CHECK(((revision >> 8) & 3) == 0);
    CHECK(((revision >> 4) & 0xf) == 2);
    CHECK((revision & 0xf) == 0);
    std::array<uint8_t, 4> bytes{};
    bus.Read(0x1fc00010, bytes.data(), 4);
    const std::array<uint8_t, 4> expected = little
        ? std::array<uint8_t, 4>{0x20, 0x04, 0, 0}
        : std::array<uint8_t, 4>{0, 0, 0x04, 0x20};
    CHECK(bytes == expected);
    for (unsigned i = 0; i < 4; ++i) {
        uint8_t byte = 0;
        bus.Read(0x1fc00010 + i, &byte, 1);
        CHECK(byte == expected[i]);
    }
    CHECK(readWord(bus, 0x1fc0000c, little) == readWord(bus, 0x1e00000c, little));
    CHECK(readWord(bus, 0x1fc00014, little) == readWord(bus, 0x1e000014, little));
    CHECK(rejects([&] { bus.Write(0x1fc00010, bytes.data(), 4); },
                  PhysicalBusErrorCode::PermissionDenied));
    CHECK(rejects([&] { bus.Write(0x1e000010, bytes.data(), 4); },
                  PhysicalBusErrorCode::PermissionDenied));
    CHECK(rejects([&] { bus.RegisterRom(0x1fc00010, config.bootRom); },
                  PhysicalBusErrorCode::Overlap));
    bus.ResetDevices();
    CHECK(readWord(bus, 0x1fc00010, little) == 0x420);
    PhysicalAddressMap otherBus;
    MaltaBootstrapBoard other(otherBus, config);
    CHECK(readWord(otherBus, 0x1fc00010, little) == 0x420);
    CHECK(board.ResetRomImage() == other.ResetRomImage());
}

void testVm(bool little) {
    MaltaBootstrapConfig config;
    config.endianness = little ? Mips64Endianness::Little : Mips64Endianness::Big;
    VirtualMachine vm(2 * 1024 * 1024, "MIPS64");
    vm.configureMips64MaltaBootstrap(config);
    CHECK(vm.init());
    auto* board = vm.getMips64MaltaBootstrapBoard();
    if (!board) throw std::runtime_error("Malta board unavailable");
    Mips64Cpu& cpu = core(vm);
    const auto probe = cpu.probeAddress(0xffffffffbfc00010ULL, Mips64Access::Load);
    CHECK(probe.ok && probe.phys == 0x1fc00010);
    auto before = vm.captureMips64FullSnapshot();
    CHECK(before.ValidateIntegrity());
    CHECK(vm.run(1) == 1);
    CHECK(cpu.pc() == kMaltaResetVector + 4 && cpu.delayArmed());
    auto slot = vm.captureMips64FullSnapshot();
    CHECK(vm.run(1) == 1);
    CHECK(cpu.pc() == kMaltaResetVector + 0x20 && !cpu.delayArmed());
    CHECK(vm.run(510) == 510);
    CHECK(!board->ConsoleSink()->Bytes().empty());
    auto end = vm.captureMips64FullSnapshot();
    std::string error;
    CHECK(vm.restoreMips64FullSnapshot(slot, &error));
    CHECK(vm.run(511) == 511);
    auto replay = vm.captureMips64FullSnapshot();
    CHECK(sameSnapshot(end, replay));
    auto invalid = before;
    invalid.romContentHash ^= 1;
    CHECK(invalid.RefreshIntegrity());
    auto unchanged = vm.captureMips64FullSnapshot();
    CHECK(!vm.restoreMips64FullSnapshot(invalid, &error));
    auto after = vm.captureMips64FullSnapshot();
    CHECK(sameSnapshot(unchanged, after));
    CHECK(vm.restoreMips64FullSnapshot(before, &error));
}

void testSyntheticRead(bool little) {
    MaltaBootstrapConfig config;
    config.endianness = little ? Mips64Endianness::Little : Mips64Endianness::Big;
    config.useBuiltInDemoRom = false;
    config.bootRom.resize(0x30, 0);
    const auto put = [&](size_t offset, uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            config.bootRom[offset + i] = static_cast<uint8_t>(value >> (8 * (little ? i : 3 - i)));
    };
    put(0, 0x10000007);       // BEQ to offset 0x20
    put(0x20, 0x3c08bfc0);    // LUI t0,0xbfc0
    put(0x24, 0x35080010);    // ORI t0,t0,0x10
    put(0x28, 0x8d020000);    // LW v0,0(t0)
    VirtualMachine vm(2 * 1024 * 1024, "MIPS64");
    vm.configureMips64MaltaBootstrap(config);
    CHECK(vm.init());
    CHECK(vm.run(4) == 4);
    CHECK(core(vm).pc() == kMaltaResetVector + 0x28);
    auto before = vm.captureMips64FullSnapshot();
    CHECK(vm.run(1) == 1);
    CHECK(core(vm).readGpr(2) == 0x420);
    auto after = vm.captureMips64FullSnapshot();
    std::string error;
    CHECK(vm.restoreMips64FullSnapshot(before, &error));
    CHECK(vm.run(1) == 1);
    auto replay = vm.captureMips64FullSnapshot();
    CHECK(sameSnapshot(after, replay));
    CHECK(before.physicalMemory.reservationGenerations == after.physicalMemory.reservationGenerations);
    CHECK(before.physicalMemory.nextReservationGeneration == after.physicalMemory.nextReservationGeneration);
    CHECK(before.physicalMemory.regions[0].denseBytes == after.physicalMemory.regions[0].denseBytes);
}

std::string sha256(const std::vector<uint8_t>& bytes) {
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    std::array<BYTE, 32> digest{};
    DWORD length = static_cast<DWORD>(digest.size());
    bool ok = CryptAcquireContextA(&provider, nullptr, nullptr, PROV_RSA_AES,
                                   CRYPT_VERIFYCONTEXT) &&
              CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) &&
              CryptHashData(hash, bytes.data(), static_cast<DWORD>(bytes.size()), 0) &&
              CryptGetHashParam(hash, HP_HASHVAL, digest.data(), &length, 0);
    if (hash) CryptDestroyHash(hash);
    if (provider) CryptReleaseContext(provider, 0);
    if (!ok || length != digest.size()) throw std::runtime_error("SHA-256 failed");
    std::ostringstream out;
    for (auto byte : digest) out << std::hex << std::setw(2) << std::setfill('0') << unsigned(byte);
    return out.str();
}

std::string hex(uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(16) << std::setfill('0') << value;
    return out.str();
}

int traceLinux(const std::filesystem::path& imagePath, const std::filesystem::path& output) {
    if (std::filesystem::exists(output)) throw std::runtime_error("trace already exists");
    std::ifstream input(imagePath, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open ELF");
    std::vector<uint8_t> image{std::istreambuf_iterator<char>(input), {}};
    if (image.size() != 11013776 ||
        sha256(image) != "1b5f7753e74cfc2df3a7161ddb46fd8855aa9c7ae5c8292a71b8a837275e5ddc")
        throw std::runtime_error("OpenWrt ELF identity mismatch");
    Logger::getInstance().setLogLevel(LogLevel::ERROR);
    constexpr uint64_t ram = 256ULL * 1024 * 1024;
    constexpr uint64_t entry = 0xffffffff80917670ULL;
    VirtualMachine vm(ram, "MIPS64");
    MaltaBootstrapConfig config;
    config.endianness = Mips64Endianness::Big;
    config.guestRamSize = ram;
    config.prom.kernelImageName = imagePath.filename().string();
    config.prom.kernelCommandLine = "console=ttyS0,38400n8";
    std::string error;
    if (!vm.configureMips64MaltaElfHandoff(image.data(), image.size(), config, &error) ||
        !vm.init()) throw std::runtime_error("VM initialization failed: " + error);
    auto* board = vm.getMips64MaltaBootstrapBoard();
    auto* context = vm.getCPUContext(0);
    if (!board || !context) throw std::runtime_error("VM components unavailable");
    auto& cpu = core(vm);
    std::ofstream trace(output, std::ios::binary);
    if (!trace) throw std::runtime_error("cannot create trace");
    trace << "{\"type\":\"identity\",\"sha256\":\"" << sha256(image)
          << "\",\"ram_bytes\":" << ram << ",\"command_line\":\"console=ttyS0,38400n8\"}\n";
    const auto physicalWord = [&](uint64_t address) {
        std::array<uint8_t, 4> bytes{};
        vm.getMemory().Read(address, bytes.data(), bytes.size());
        return word(bytes.data(), false);
    };
    const uint32_t flashWord = physicalWord(0x1e000010);
    const uint32_t revisionWord = physicalWord(0x1fc00010);
    if (flashWord != 0x34c62008 || revisionWord != 0x420)
        throw std::runtime_error("unexpected production ROM mapping");
    trace << "{\"type\":\"rom_mapping\",\"flash_1e000010\":\"" << hex(flashWord)
          << "\",\"reset_1fc00010\":\"" << hex(revisionWord)
          << "\",\"reset_entry_word\":\"" << hex(physicalWord(0x1fc00000))
          << "\",\"relocated_first_word\":\"" << hex(physicalWord(0x1fc00020)) << "\"}\n";
    constexpr uint64_t budget = 350000;
    constexpr uint64_t revisionPc = 0xffffffff80b44cd4ULL;
    constexpr uint64_t extractPc = 0xffffffff80b44cd8ULL;
    constexpr uint64_t firstBranchPc = 0xffffffff80b44cdcULL;
    constexpr uint64_t secondBranchPc = 0xffffffff80b44dd8ULL;
    bool entrySeen = false, readSeen = false, extracted = false, firstBranch = false;
    bool oldLoopSeen = false, firstRevisionSeen = false;
    uint64_t criticalSteps = 0;
    uint64_t retiredAtRead = 0, afterRead = 0, stationary = 0, stationaryPc = 0;
    uint64_t mmioReads = 0, mmioWrites = 0, exceptions = 0, interrupts = 0;
    std::unique_ptr<Mips64FullVmSnapshot> preRead;
    std::unique_ptr<Mips64FullVmSnapshot> preGtStore;
    bool replayed = false;
    std::string stop = "instruction_budget";
    uint64_t attempts = 0;
    for (; attempts < budget; ++attempts) {
        const uint64_t pc = cpu.pc();
        const auto fetch = cpu.probeAddress(pc, Mips64Access::Fetch);
        if (!fetch.ok) { stop = "fetch_translation"; break; }
        std::array<uint8_t, 4> bytes{};
        try { vm.getMemory().Read(fetch.phys, bytes.data(), 4); }
        catch (const PhysicalBusError&) { stop = "fetch_bus"; break; }
        const uint32_t instruction = word(bytes.data(), false);
        const auto decoded = decodeInstruction(instruction);
        if (pc == 0xffffffff80b44da0ULL) {
            const uint64_t va = cpu.readGpr(decoded.rs) +
                static_cast<uint64_t>(static_cast<int64_t>(static_cast<int16_t>(decoded.imm)));
            const auto target = cpu.probeAddress(va, Mips64Access::Store);
            if (instruction != 0xac400c00U || decoded.rt != 0 || !target.ok ||
                va != 0x900000001be00c00ULL || target.phys != 0x1be00c00ULL)
                throw std::runtime_error("unexpected GT store");
            auto before = vm.captureMips64FullSnapshot();
            preGtStore = std::make_unique<Mips64FullVmSnapshot>(std::move(before));
            const auto retired = context->instructionsExecuted;
            const auto prior = board->Gt()->Command();
            if (vm.run(1) != 1 || context->instructionsExecuted != retired + 1 ||
                board->Gt()->Command() != 0 || cpu.pc() != pc + 4)
                throw std::runtime_error("GT store did not retire");
            auto after = vm.captureMips64FullSnapshot();
            ++mmioWrites;
            trace << "{\"type\":\"gt_pci0_command_store\",\"pc\":\"" << hex(pc)
                  << "\",\"word\":\"" << hex(instruction) << "\",\"va\":\"" << hex(va)
                  << "\",\"pa\":\"" << hex(target.phys) << "\",\"value\":0,\"command_before\":"
                  << prior << ",\"command_after\":" << board->Gt()->Command()
                  << ",\"retired_before\":" << retired << ",\"retired_after\":" << context->instructionsExecuted
                  << ",\"pc_after\":\"" << hex(cpu.pc()) << "\",\"count\":" << cpu.cp0Count()
                  << ",\"cycles\":" << vm.getCyclesExecuted() << ",\"status\":\"" << hex(cpu.cp0Status())
                  << "\",\"cause\":\"" << hex(cpu.cp0Cause()) << "\",\"epc\":\"" << hex(cpu.cp0Epc())
                  << "\",\"delay\":" << (cpu.delayArmed() ? "true" : "false") << "}\n";
            if (!vm.restoreMips64FullSnapshot(*preGtStore, &error) || vm.run(1) != 1)
                throw std::runtime_error("GT store replay failed: " + error);
            auto replay = vm.captureMips64FullSnapshot();
            if (!sameSnapshot(after, replay)) throw std::runtime_error("GT store replay mismatch");
            trace << "{\"type\":\"gt_store_replay\",\"matches\":true}\n";
            continue;
        }
        if (pc == entry && !entrySeen) {
            entrySeen = true;
            MaltaPromImage prom;
            if (!Mips64MaltaProm::BuildImage(config.prom, config.endianness, ram, prom, &error))
                throw std::runtime_error(error);
            std::vector<uint8_t> actual(prom.bytes.size());
            for (size_t i = 0; i < actual.size(); ++i)
                vm.getMemory().Read(prom.physicalAddress + i, &actual[i], 1);
            const auto entryProbe = cpu.probeAddress(entry, Mips64Access::Fetch);
            const bool args = cpu.readGpr(4) == prom.argumentCount &&
                cpu.readGpr(5) == prom.argumentTablePointer &&
                cpu.readGpr(6) == prom.environmentTablePointer && cpu.readGpr(7) == ram;
            bool tlbEmpty = true;
            for (unsigned i = 0; i < kTlbEntries; ++i) {
                Mips64TlbEntry item;
                if (!cpu.tlbEntry(i, item) || item.v0 || item.v1) tlbEmpty = false;
            }
            trace << "{\"type\":\"elf_entry\",\"retired\":" << context->instructionsExecuted
                  << ",\"pc\":\"" << hex(pc) << "\",\"pa\":\"" << hex(entryProbe.phys)
                  << "\",\"a0\":\"" << hex(cpu.readGpr(4)) << "\",\"a1\":\"" << hex(cpu.readGpr(5))
                  << "\",\"a2\":\"" << hex(cpu.readGpr(6)) << "\",\"a3\":\"" << hex(cpu.readGpr(7))
                  << "\",\"sp\":\"" << hex(cpu.readGpr(29)) << "\",\"status\":\"" << hex(cpu.cp0Status())
                  << "\",\"arguments_match\":" << (args ? "true" : "false")
                  << ",\"prom_matches\":" << (actual == prom.bytes ? "true" : "false")
                  << ",\"tlb_invalid\":" << (tlbEmpty ? "true" : "false")
                  << ",\"reservation_valid\":" << (cpu.reservationState().valid ? "true" : "false")
                  << ",\"error_epc\":\"" << hex(cpu.cp0ErrorEpc()) << "\"}\n";
            if (!args || actual != prom.bytes || !entryProbe.ok || !tlbEmpty ||
                cpu.reservationState().valid) throw std::runtime_error("handoff mismatch");
        }
        bool revisionLoad = false;
        if (decoded.op == Mips64Op::Lw || decoded.op == Mips64Op::Lwu ||
            decoded.op == Mips64Op::Lb || decoded.op == Mips64Op::Lbu ||
            decoded.op == Mips64Op::Lh || decoded.op == Mips64Op::Lhu ||
            decoded.op == Mips64Op::Ld || decoded.op == Mips64Op::Sw ||
            decoded.op == Mips64Op::Sb || decoded.op == Mips64Op::Sh ||
            decoded.op == Mips64Op::Sd) {
            const bool store = decoded.op == Mips64Op::Sw || decoded.op == Mips64Op::Sb ||
                               decoded.op == Mips64Op::Sh || decoded.op == Mips64Op::Sd;
            const uint64_t va = cpu.readGpr(decoded.rs) +
                static_cast<uint64_t>(static_cast<int64_t>(static_cast<int16_t>(decoded.imm)));
            const auto address = cpu.probeAddress(va, store ? Mips64Access::Store : Mips64Access::Load);
            if (address.ok && address.phys >= kMaltaFpgaBase && address.phys < kMaltaFpgaBase + 0x940) {
                if (store) ++mmioWrites; else ++mmioReads;
            }
            revisionLoad = !store && address.ok && address.phys == 0x1fc00010;
            if (revisionLoad && pc == revisionPc && !preRead && !replayed) {
                preRead = std::make_unique<Mips64FullVmSnapshot>(vm.captureMips64FullSnapshot());
                if (!preRead->ValidateIntegrity()) throw std::runtime_error("invalid pre-read snapshot");
                trace << "{\"type\":\"revision_read_before\",\"pc\":\"" << hex(pc)
                      << "\",\"va\":\"" << hex(va) << "\",\"pa\":\"" << hex(address.phys)
                      << "\",\"retired\":" << context->instructionsExecuted << "}\n";
            }
        }
        const uint64_t retired = context->instructionsExecuted;
        const bool armed = cpu.delayArmed();
        const uint64_t ran = vm.run(1);
        if (ran != 1 || context->instructionsExecuted != retired + 1 ||
            !context->cpu->didLastStepRetireInstruction()) {
            if (Mips64Cpu::faultEntersException(cpu.fault())) ++exceptions;
            else if (cpu.fault() == Mips64Fault::None && cpu.pc() != pc) ++interrupts;
            const uint64_t va = cpu.readGpr(decoded.rs) +
                static_cast<uint64_t>(static_cast<int64_t>(static_cast<int16_t>(decoded.imm)));
            const bool store = decoded.op == Mips64Op::Sw || decoded.op == Mips64Op::Sb ||
                               decoded.op == Mips64Op::Sh || decoded.op == Mips64Op::Sd;
            const Mips64Access access = store ? Mips64Access::Store : Mips64Access::Load;
            const auto address = cpu.probeAddress(va, access);
            size_t accessWidth = 0;
            switch (decoded.op) {
                case Mips64Op::Lb: case Mips64Op::Lbu: case Mips64Op::Sb: accessWidth = 1; break;
                case Mips64Op::Lh: case Mips64Op::Lhu: case Mips64Op::Sh: accessWidth = 2; break;
                case Mips64Op::Lw: case Mips64Op::Lwu: case Mips64Op::Sw: accessWidth = 4; break;
                case Mips64Op::Ld: case Mips64Op::Sd: accessWidth = 8; break;
                default: break;
            }
            const auto* memory = dynamic_cast<const Memory*>(&vm.getMemory());
            bool mapped = false;
            if (address.ok && memory && memory->GetPhysicalAddressMap()) {
                for (const auto& region : memory->GetPhysicalAddressMap()->Regions())
                    if (address.phys >= region.base && address.phys - region.base < region.size)
                        mapped = true;
            }
            trace << "{\"type\":\"execution_stop\",\"instruction_pc\":\"" << hex(pc)
                  << "\",\"instruction\":\"" << hex(instruction)
                  << "\",\"operation\":\"" << Mips64Cpu::opName(decoded.op)
                  << "\",\"access\":\"" << (store ? "store" : "load")
                  << "\",\"width_bytes\":" << accessWidth
                  << ",\"rs\":" << unsigned(decoded.rs)
                  << ",\"rt\":" << unsigned(decoded.rt)
                  << ",\"immediate\":" << decoded.imm
                  << ",\"base_value\":\"" << hex(cpu.readGpr(decoded.rs))
                  << "\",\"target_before\":\"" << hex(cpu.readGpr(decoded.rt))
                  << "\",\"base\":\"" << hex(cpu.readGpr(decoded.rs))
                  << "\",\"effective_va\":\"" << hex(va)
                  << "\",\"translation_ok\":" << (address.ok ? "true" : "false")
                  << ",\"physical\":\"" << hex(address.phys)
                  << "\",\"device\":\""
                  << ((address.ok && address.phys >= kMaltaGtBase &&
                       address.phys - kMaltaGtBase < kMaltaGtSize) ? "GT64120" : "unmapped")
                  << "\",\"register\":\""
                  << (address.ok && address.phys == kMaltaGtBase + 0x048
                          ? "GT_PCI0IOLD" : "unknown")
                  << "\",\"physical_mapped\":" << (mapped ? "true" : "false")
                  << ",\"fault\":\"" << Mips64Cpu::faultName(cpu.fault())
                  << "\",\"epc\":\"" << hex(cpu.cp0Epc())
                  << "\",\"retired_before\":" << retired
                  << ",\"retired_after\":" << context->instructionsExecuted
                  << ",\"retired\":"
                  << ((context->instructionsExecuted == retired &&
                       !context->cpu->didLastStepRetireInstruction()) ? "false" : "true")
                  << ",\"count\":" << cpu.cp0Count()
                  << ",\"cycles\":" << vm.getCyclesExecuted() << "}\n";
            if (pc == 0xffffffff80b44da8ULL &&
                (instruction != 0x8cc40048U || decoded.op != Mips64Op::Lw ||
                 decoded.rs != 6 || decoded.rt != 4 || decoded.imm != 0x48 ||
                 accessWidth != 4 || store || !address.ok || address.phys != 0x1be00048 ||
                 !Mips64Cpu::faultEntersException(cpu.fault()) ||
                 context->instructionsExecuted != retired ||
                 context->cpu->didLastStepRetireInstruction())) {
                throw std::runtime_error("authentic GT_PCI0IOLD frontier did not match the expected unretired LW");
            }
            stop = Mips64Cpu::faultEntersException(cpu.fault())
                ? "guest_exception" : "execution_fault";
            break;
        }
        if (revisionLoad && !firstRevisionSeen) {
            firstRevisionSeen = true;
            trace << "{\"type\":\"first_revision_read\",\"pc\":\"" << hex(pc)
                  << "\",\"word\":\"" << hex(cpu.readGpr(decoded.rt))
                  << "\",\"retired\":" << context->instructionsExecuted << "}\n";
        }
        if (pc == 0xffffffff80b44c78ULL || pc == 0xffffffff80b44c7cULL) {
            trace << "{\"type\":\"early_predicate\",\"pc\":\"" << hex(pc)
                  << "\",\"v0\":\"" << hex(cpu.readGpr(2))
                  << "\",\"delay_target\":\"" << hex(cpu.delayTarget()) << "\"}\n";
        }
        if (revisionLoad && pc == revisionPc && !readSeen) {
            readSeen = true;
            retiredAtRead = context->instructionsExecuted;
            trace << "{\"type\":\"revision_read\",\"pc\":\"" << hex(pc)
                  << "\",\"word\":\"" << hex(cpu.readGpr(decoded.rt))
                  << "\",\"retired\":" << retiredAtRead << "}\n";
        }
        if (readSeen && afterRead < 32) {
            trace << "{\"type\":\"revision_path\",\"pc\":\"" << hex(pc)
                  << "\",\"instruction\":\"" << hex(instruction)
                  << "\",\"v0\":\"" << hex(cpu.readGpr(2))
                  << "\",\"next_pc\":\"" << hex(cpu.pc())
                  << "\",\"delay_armed\":" << (cpu.delayArmed() ? "true" : "false")
                  << ",\"delay_target\":\"" << hex(cpu.delayTarget())
                  << "\",\"bne_taken\":";
            if (decoded.op == Mips64Op::Bne)
                trace << (cpu.delayTarget() != pc + 8 ? "true" : "false");
            else trace << "null";
            trace << "}\n";
        }
        if (readSeen) ++afterRead;
        if (pc == extractPc) extracted = true;
        if (pc == firstBranchPc) firstBranch = true;
        if (pc == 0xffffffff80b44ec8ULL) oldLoopSeen = true;
        if (pc == revisionPc || pc == secondBranchPc) {
            trace << "{\"type\":\"observed_predicate\",\"pc\":\"" << hex(pc)
                  << "\",\"next_pc\":\"" << hex(cpu.pc())
                  << "\",\"v0\":\"" << hex(cpu.readGpr(2))
                  << "\",\"delay_target\":\"" << hex(cpu.delayTarget()) << "\"}\n";
        }
        if (readSeen) ++criticalSteps;
        if (readSeen && !replayed && criticalSteps == 16) {
            auto end = vm.captureMips64FullSnapshot();
            if (!vm.restoreMips64FullSnapshot(*preRead, &error))
                throw std::runtime_error("pre-read restore failed: " + error);
            for (uint64_t n = 0; n < 16; ++n)
                if (vm.run(1) != 1) throw std::runtime_error("replay failed");
            auto replay = vm.captureMips64FullSnapshot();
            if (!sameSnapshot(end, replay)) throw std::runtime_error("replay state mismatch");
            trace << "{\"type\":\"snapshot_replay\",\"instructions\":16,\"guest_state_matches\":true,"
                     "\"console_epoch_normalized\":true}\n";
            replayed = true;
            preRead.reset();
        }
        if (instruction == 0x1000ffff && cpu.delayArmed() && cpu.delayTarget() == pc) {
            if (stationaryPc == pc) ++stationary;
            else { stationaryPc = pc; stationary = 1; }
            if (stationary >= 16) { stop = "stationary_beq_nop"; break; }
        } else if (!(armed && pc == stationaryPc + 4 && instruction == 0)) {
            stationary = 0;
        }
    }
    bool gtFrontierReplay = false;
    if (preGtStore && stop == "guest_exception" &&
        cpu.cp0Epc() == 0xffffffff80b44da8ULL && cpu.pc() == 0xffffffffbfc00380ULL) {
        Mips64FullVmSnapshot firstFrontier = vm.captureMips64FullSnapshot();
        if (!firstFrontier.ValidateIntegrity())
            throw std::runtime_error("invalid first GT_PCI0IOLD frontier snapshot");
        if (!vm.restoreMips64FullSnapshot(*preGtStore, &error))
            throw std::runtime_error("pre-store restore for full frontier replay failed: " + error);
        const uint64_t retiredBeforeReplay = context->instructionsExecuted;
        if (cpu.pc() != 0xffffffff80b44da0ULL || vm.run(1) != 1 ||
            context->instructionsExecuted != retiredBeforeReplay + 1 ||
            cpu.pc() != 0xffffffff80b44da4ULL)
            throw std::runtime_error("PCI0_CMD did not retire in full frontier replay");
        if (vm.run(1) != 1 || context->instructionsExecuted != retiredBeforeReplay + 2 ||
            cpu.pc() != 0xffffffff80b44da8ULL)
            throw std::runtime_error("accepted instruction after PCI0_CMD did not retire in replay");
        const uint64_t retiredBeforeRejectedRead = context->instructionsExecuted;
        const uint64_t rejectedReadAttempts = vm.run(1);
        if (cpu.cp0Epc() != 0xffffffff80b44da8ULL || cpu.pc() != 0xffffffffbfc00380ULL ||
            context->instructionsExecuted != retiredBeforeRejectedRead ||
            context->cpu->didLastStepRetireInstruction() ||
            !Mips64Cpu::faultEntersException(cpu.fault()))
            throw std::runtime_error("GT_PCI0IOLD replay did not stop as an unretired load exception");
        Mips64FullVmSnapshot replayFrontier = vm.captureMips64FullSnapshot();
        if (!sameSnapshot(firstFrontier, replayFrontier))
            throw std::runtime_error("full PCI0_CMD to GT_PCI0IOLD replay state mismatch");
        gtFrontierReplay = true;
        trace << "{\"type\":\"gt_frontier_replay\",\"matches\":true"
              << ",\"store_retired\":true,\"post_store_instruction_retired\":true"
              << ",\"unsupported_read_retired\":false"
              << ",\"unsupported_read_attempt_result\":" << rejectedReadAttempts
              << ",\"final_pc\":\"" << hex(cpu.pc())
              << "\",\"epc\":\"" << hex(cpu.cp0Epc())
              << "\",\"count\":" << cpu.cp0Count()
              << ",\"cycles\":" << vm.getCyclesExecuted() << "}\n";
    }
    const auto& console = board->ConsoleSink()->Bytes();
    trace << "{\"type\":\"frontier\",\"reason\":\"" << stop
          << "\",\"pc\":\"" << hex(cpu.pc()) << "\",\"retired\":" << context->instructionsExecuted
          << ",\"retired_after_revision\":" << (readSeen ? context->instructionsExecuted - retiredAtRead : 0)
          << ",\"entry_seen\":" << (entrySeen ? "true" : "false")
          << ",\"revision_seen\":" << (readSeen ? "true" : "false")
          << ",\"extraction_pc_seen\":" << (extracted ? "true" : "false")
          << ",\"first_branch_seen\":" << (firstBranch ? "true" : "false")
          << ",\"old_loop_seen\":" << (oldLoopSeen ? "true" : "false")
          << ",\"snapshot_replayed\":" << (replayed ? "true" : "false")
          << ",\"status\":\"" << hex(cpu.cp0Status()) << "\",\"cause\":\"" << hex(cpu.cp0Cause())
          << "\",\"epc\":\"" << hex(cpu.cp0Epc()) << "\",\"error_epc\":\"" << hex(cpu.cp0ErrorEpc())
          << "\",\"count\":" << cpu.cp0Count() << ",\"compare\":" << cpu.cp0Compare()
          << ",\"cycles\":" << vm.getCyclesExecuted() << ",\"exceptions\":" << exceptions
          << ",\"interrupts\":" << interrupts << ",\"mmio_reads\":" << mmioReads
          << ",\"mmio_writes\":" << mmioWrites << ",\"console_bytes\":" << console.size()
          << ",\"gt_frontier_replay\":" << (gtFrontierReplay ? "true" : "false")
          << ",\"linux_boot_verified\":false}\n";
    trace.close();
    std::cout << "Trace complete, " << stop << ", retired " << context->instructionsExecuted << "\n";
    return entrySeen && readSeen && replayed && gtFrontierReplay ? 0 : 1;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string(argv[1]) == "--trace")
            return traceLinux(argv[2], argv[3]);
        if (argc != 1) {
            std::cerr << "Usage: test_mips64_malta_revision [--trace ELF new.jsonl]\n";
            return 2;
        }
        for (bool little : {false, true}) { testBus(little); testVm(little); testSyntheticRead(little); }
        std::cout << "Malta revision failures " << failures << "\n";
        return failures ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
