#include "aarch64/AArch64DeviceSnapshot.h"
#include "aarch64/AArch64ISAPlugin.h"
#include "aarch64/AArch64ExecutionSnapshot.h"
#include "memory.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

using namespace aarch64;
namespace {
unsigned checks = 0, failures = 0;
void check(bool ok, const char* expression, int line) {
    ++checks;
    if (!ok) { ++failures; std::cerr << line << " " << expression << '\n'; }
}
#define CHECK(x) check(bool(x), #x, __LINE__)

AArch64DebugState configured() {
    AArch64DebugState d;
    CHECK(d.setBreakpoint(0, 0x1000, 0x1e7));
    CHECK(d.setBreakpoint(1, 0x12345678, 0x002001e3));
    CHECK(d.setWatchpoint(0, 0x2000, 0x1fff));
    CHECK(d.setWatchpoint(1, 0x3004, 0x0300006b));
    CHECK(d.setMdscr(0xf001));
    d.setLockState(false, true);
    CHECK(d.setClaims(0xa5));
    d.setDccData(0x11223344, 0x55667788);
    return d;
}

uint32_t fnv(const std::vector<uint8_t>& bytes, size_t first) {
    uint32_t h = 2166136261u;
    for (size_t i = first; i < bytes.size(); ++i) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

void put32(ia64::Memory& ram, uint64_t address, uint32_t word) {
    uint8_t b[4] = {uint8_t(word), uint8_t(word >> 8), uint8_t(word >> 16), uint8_t(word >> 24)};
    ram.Write(address, b, sizeof(b));
}

void testState() {
    CHECK(AArch64DebugState::kBreakpoints == 2);
    CHECK(AArch64DebugState::kWatchpoints == 2);
    CHECK(AArch64DebugState::kContextCapableIndex == 1);
    CHECK(AArch64DebugState::kMdscrMask == UINT64_C(0x6ce0f041));
    Cpu a, b;
    CHECK(a.debugState().isReset());
    CHECK(b.debugState().isReset());
    auto d = configured();
    CHECK(!d.setBreakpoint(2, 0, 0x1e0));
    CHECK(!d.setWatchpoint(size_t(-1), 0, 0));
    CHECK(!d.setBreakpoint(0, 0, 0));
    CHECK(!d.setWatchpoint(0, 1, 0));
    CHECK(!d.setWatchpoint(0, 0, 0x80000000u));
    CHECK(!d.setMdscr(UINT64_C(1) << 63));
    CHECK(!d.setClaims(256));
    bool threw = false;
    try { (void)d.breakpoint(2); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);
    CHECK(a.setDebugState(d));
    CHECK(b.debugState().isReset());
    Cpu copy(a);
    CHECK(copy.debugState().breakpoint(1).value == 0x12345678);
    a.reset(); a.reset();
    CHECK(a.debugState().isReset());
    CHECK(!copy.debugState().isReset());
    b = copy;
    copy.reset();
    CHECK(!b.debugState().isReset());
    CHECK(Cpu().debugState().isReset());
}

void testCheckpoint() {
    AArch64ISAPlugin a(0x1000, ExceptionLevel::EL1), b;
    const auto legacy = a.serialize_state();
    CHECK(legacy.size() == 400 && legacy[4] == 3);
    // Independently assembled v3 record with EL1h, PC=0x1000 and fixed SCTLR.
    std::vector<uint8_t> legacyGolden(400, 0);
    legacyGolden[0] = 0x31; legacyGolden[1] = 0x34;
    legacyGolden[2] = 0x36; legacyGolden[3] = 0x41; legacyGolden[4] = 3;
    legacyGolden[273] = 0x10; legacyGolden[280] = 5;
    for (size_t offset : {size_t(320), size_t(360)}) {
        legacyGolden[offset] = 0x20; legacyGolden[offset + 1] = 0x09;
        legacyGolden[offset + 2] = 0xf0; legacyGolden[offset + 3] = 0x30;
    }
    CHECK(legacy == legacyGolden);
    CHECK(a.cpu().setDebugState(configured()));
    const auto bytes = a.serialize_state();
    CHECK(bytes.size() == 488 && bytes[4] == 4);
    const std::vector<uint8_t> golden = {
        0x58,0,0,0, 1,0,0,0, 2,0,0,0, 2,0,0,0,
        1,0xf0,0,0,0,0,0,0,
        0,0x10,0,0,0,0,0,0, 0xe7,1,0,0,
        0x78,0x56,0x34,0x12,0,0,0,0, 0xe3,1,0x20,0,
        0,0x20,0,0,0,0,0,0, 0xff,0x1f,0,0,
        4,0x30,0,0,0,0,0,0, 0x6b,0,0,3,
        2,0,0,0, 0xa5,0,0,0, 0x44,0x33,0x22,0x11, 0x88,0x77,0x66,0x55
    };
    CHECK(golden.size() == 88);
    if (bytes.size() == 488) {
        CHECK(std::equal(golden.begin(), golden.end(), bytes.begin() + 400));
        CHECK(fnv(bytes, 400) == 0xab7d6136u);
    }
    CHECK(b.deserialize_state(bytes));
    CHECK(b.serialize_state() == bytes);
    const auto before = b.serialize_state();
    for (size_t offset : std::vector<size_t>{4, 400, 404, 408, 412, 423, 435, 459, 472, 477}) {
        auto bad = bytes;
        if (offset == 4) bad[offset] = 99;
        else if (offset == 423 || offset == 435 || offset == 459 || offset == 472 || offset == 477)
            bad[offset] |= 0x80;
        else bad[offset] ^= 0x40;
        CHECK(!b.deserialize_state(bad));
        CHECK(b.serialize_state() == before);
    }
    auto shortRecord = bytes; shortRecord.pop_back();
    CHECK(!b.deserialize_state(shortRecord));
    auto longRecord = bytes; longRecord.push_back(0);
    CHECK(!b.deserialize_state(longRecord));
    CHECK(b.deserialize_state(legacyGolden));
    CHECK(b.cpu().debugState().isReset());
    CHECK(b.serialize_state() == legacy);
    CHECK(b.deserialize_state(bytes));
    b.reset();
    CHECK(b.cpu().debugState().isReset());
}

void testMachineAndExecution() {
    ia64::Memory ram(0x10000, false), otherRam(0x10000, false);
    AArch64ISAPlugin a(0x1000, ExceptionLevel::EL1), b;
    // STR X0,[X1]; LDR X2,[X1]; NOP; MSR MDSCR_EL1,X1.
    put32(ram, 0x1000, 0xf9000020); put32(ram, 0x1004, 0xf9400022);
    put32(ram, 0x1008, 0xd503201f); put32(ram, 0x100c, 0xd5100241);
    put32(ram, 0x1010, 0xd5380501); // MRS X1, ID_AA64DFR0_EL1
    auto d = configured();
    d.setLockState(false, false);
    d.setMdscr(0x7001); // Keep monitor events disabled during the memory fixture.
    CHECK(d.setBreakpoint(0, 0x1000, 0x1e7));
    CHECK(d.setWatchpoint(0, 0x2000, 0x1fff));
    CHECK(a.cpu().setDebugState(d));
    a.cpu().writeX(0, 0xabcdef); a.cpu().writeX(1, 0x2000);
    CHECK(a.cpu().step(ram) == Fault::None);
    CHECK(a.cpu().step(ram) == Fault::None);
    CHECK(a.cpu().readX(2) == 0xabcdef);
    CHECK(a.cpu().step(ram) == Fault::None);
    CHECK(a.cpu().pc() == 0x100c);
    const auto fault = a.cpu().step(ram);
    CHECK(fault == Fault::None && a.cpu().pc() == 0x1010);
    CHECK(a.cpu().debugState().mdscr() == 0x6000);
    a.cpu().setPc(0x1010);
    CHECK(a.cpu().step(ram) != Fault::None && a.cpu().pc() == 0x1010);
    a.cpu().setPc(0x100c);
    std::string error;
    std::vector<uint8_t> snapshot;
    CHECK(AArch64ExecutionSnapshot::capture(a, ram, snapshot, &error));
    AArch64SnapshotInfo info;
    CHECK(AArch64ExecutionSnapshot::validate(snapshot, &info, &error));
    CHECK(info.cpuCheckpointVersion == 4 && info.cpuCheckpointBytes == 488);
    auto malformed = snapshot;
    malformed[128 + 408] = 3;
    const auto before = b.serialize_state();
    CHECK(!AArch64ExecutionSnapshot::restore(b, otherRam, malformed, &error));
    CHECK(b.serialize_state() == before);
    CHECK(AArch64ExecutionSnapshot::restore(b, otherRam, snapshot, &error));
    CHECK(b.serialize_state() == a.serialize_state());
    AArch64DeviceRegistry devicesA, devicesB;
    CHECK(AArch64DeviceSnapshot::capture(a, ram, devicesA, snapshot, &error));
    CHECK(AArch64DeviceSnapshot::restore(b, otherRam, devicesB, snapshot, &error));
    CHECK(b.serialize_state() == a.serialize_state());
    CHECK(b.cpu().setDebugState(AArch64DebugState{}));
    CHECK(!a.cpu().debugState().isReset());
}
}
int main() {
    testState(); testCheckpoint(); testMachineAndExecution();
    std::cout << "AArch64 debug state checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
