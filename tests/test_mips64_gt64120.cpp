#include "Mips64MaltaBootstrap.h"
#include "Mips64FullSnapshot.h"
#include "VirtualMachine.h"
#include "memory.h"
#include "Mips64ISAPlugin.h"
#include <array>
#include <iostream>
#include <stdexcept>

using namespace ia64;
using namespace mips64;
namespace {
void checkAt(bool value, int line) {
    if (!value) throw std::runtime_error("GT64120 qualification failed at line " + std::to_string(line));
}
#define check(value) checkAt((value), __LINE__)
template<class F> void reject(F operation, PhysicalBusErrorCode code) {
    try { operation(); } catch (const PhysicalBusError& e) { check(e.code() == code); return; }
    throw std::runtime_error("expected bus rejection");
}
void test(Mips64Endianness endian) {
    MaltaBootstrapConfig config;
    config.endianness = endian;
    PhysicalAddressMap bus, otherBus;
    MaltaBootstrapBoard board(bus, config), other(otherBus, config);
    constexpr auto address = kMaltaGtBase + kGtPci0Command;
    static_assert(address == 0x1BE00C00);
    std::array<uint8_t, 4> bytes{};
    bus.Read(address, bytes.data(), 4);
    const auto reset = endian == Mips64Endianness::Little ? 0x10001U : 0U;
    check(board.Gt()->Command() == reset);
    for (uint32_t bit : {1U, 1U << 10, 1U << 11, 1U << 16}) {
        std::array<uint8_t, 4> pattern{};
        for (unsigned i = 0; i < 4; ++i) pattern[i] = uint8_t(bit >> (8*i));
        bus.Write(address, pattern.data(), 4);
        check(board.Gt()->Command() == bit);
        bus.Read(address, bytes.data(), 4);
        check(bytes == pattern && other.Gt()->Command() == reset);
    }
    bytes = {0,0,0,0};
    bus.Write(address, bytes.data(), 4);
    bus.Write(address, bytes.data(), 4);
    check(board.Gt()->Command() == 0);
    bytes[3] = 0x80;
    bus.Write(address, bytes.data(), 4);
    check(board.Gt()->Command() == 0);
    for (unsigned bit : {1U, 2U, 3U, 14U, 27U, 28U, 29U, 30U, 31U}) {
        const uint32_t value = uint32_t{1} << bit;
        for (unsigned i = 0; i < 4; ++i) bytes[i] = uint8_t(value >> (8*i));
        bus.Write(address, bytes.data(), 4);
        check(board.Gt()->Command() == 0);
        bus.Read(address, bytes.data(), 4);
        check(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0);
    }
    bytes = {0, 0x20, 0, 0};
    reject([&]{ bus.Write(address, bytes.data(), 4); }, PhysicalBusErrorCode::DeviceFailure);
    check(board.Gt()->Command() == 0);
    for (unsigned bit : {4U, 9U, 12U, 13U, 15U, 17U, 26U}) {
        const uint32_t value = uint32_t{1} << bit;
        for (unsigned i = 0; i < 4; ++i) bytes[i] = uint8_t(value >> (8*i));
        reject([&]{ bus.Write(address, bytes.data(), 4); }, PhysicalBusErrorCode::DeviceFailure);
        check(board.Gt()->Command() == 0);
    }
    reject([&]{ bus.Read(address + 4, bytes.data(), 4); }, PhysicalBusErrorCode::Unmapped);
    reject([&]{ bus.Write(address + 4, bytes.data(), 4); }, PhysicalBusErrorCode::Unmapped);
    reject([&]{ bus.Read(address + 1, bytes.data(), 4); }, PhysicalBusErrorCode::InvalidWidth);
    reject([&]{ bus.Write(address + 1, bytes.data(), 4); }, PhysicalBusErrorCode::InvalidWidth);
    std::array<uint8_t, 8> wideBytes{};
    for (size_t width : {size_t{1}, size_t{2}, size_t{8}}) {
        reject([&]{ bus.Read(address, wideBytes.data(), width); }, PhysicalBusErrorCode::InvalidWidth);
        reject([&]{ bus.Write(address, wideBytes.data(), width); }, PhysicalBusErrorCode::InvalidWidth);
    }
    reject([&]{ bus.Read(kMaltaGtBase + kMaltaGtSize, bytes.data(), 4); }, PhysicalBusErrorCode::Unmapped);
    reject([&]{ bus.RegisterMmio(kMaltaGtBase, 4, board.Gt(), {4}); }, PhysicalBusErrorCode::Overlap);
    bus.ResetDevices(); check(board.Gt()->Command() == reset);
    VirtualMachine vm(2 * 1024 * 1024, "MIPS64");
    vm.configureMips64MaltaBootstrap(config); check(vm.init());
    auto* b = vm.getMips64MaltaBootstrapBoard(); check(b != nullptr);
    auto before = vm.captureMips64FullSnapshot();
    std::string error;
    check(vm.restoreMips64FullSnapshot(before, &error));
    before = vm.captureMips64FullSnapshot();
    const std::array<uint8_t,4> pattern{1,0x0c,1,0};
    auto* map = dynamic_cast<Memory*>(&vm.getMemory()); check(map != nullptr);
    map->GetPhysicalAddressMap()->Write(address, pattern.data(), 4);
    auto after = vm.captureMips64FullSnapshot();
    check(after.gtPci0Command == 0x10c01);
    check(vm.restoreMips64FullSnapshot(before, &error));
    check(b->Gt()->Command() == reset);
    map->GetPhysicalAddressMap()->Write(address, pattern.data(), 4);
    auto replay = vm.captureMips64FullSnapshot();
    replay.console.generation = after.console.generation;
    check(replay.RefreshIntegrity() && replay.integrityChecksum == after.integrityChecksum);
    auto bad = after; bad.gtPci0Command |= 0x80000000U; check(bad.RefreshIntegrity());
    check(!vm.restoreMips64FullSnapshot(bad, &error));
    check(b->Gt()->Command() == 0x10c01);
    auto* context = vm.getCPUContext(0);
    auto* plugin = dynamic_cast<Mips64ISAPlugin*>(context->isaPlugin.get());
    check(plugin != nullptr);
    auto& cpu = plugin->core();
    const bool little = endian == Mips64Endianness::Little;
    const std::array<uint32_t, 2> instructions{0xac850000U, 0x8c860000U};
    std::array<uint8_t, 8> code{};
    for (unsigned n = 0; n < 2; ++n)
        for (unsigned i = 0; i < 4; ++i)
            code[n*4+i] = uint8_t(instructions[n] >> (8*(little ? i : 3-i)));
    map->GetPhysicalAddressMap()->Write(0x1000, code.data(), 4);
    map->GetPhysicalAddressMap()->Write(0x1004, code.data()+4, 4);
    const uint32_t raw = little ? 0x10c01U : 0x010c0100U;
    cpu.writeGpr(4, 0xffffffffbbe00c00ULL);
    cpu.writeGpr(5, raw);
    cpu.setPc(0xffffffff80001000ULL);
    check(vm.run(2) == 2);
    check(cpu.readGpr(6) == raw && b->Gt()->Command() == 0x10c01);
}
}
int main() {
    try { test(Mips64Endianness::Big); test(Mips64Endianness::Little); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::cout << "GT64120 qualification passed\n";
}
