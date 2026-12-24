#include "ARM32ISAPlugin.h"
#include "VirtualMachine.h"
#include "IODevice.h"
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

void check(bool ok, const char* message) {
    ++checks;
    if (!ok) {
        ++failures;
        std::cerr << "[INTERRUPT] " << message << '\n';
    }
}

std::vector<uint8_t> fixture() {
    std::ifstream input(std::string(GUIDEXOS_ARM32_FIXTURE_DIR) + "/a32_irq_fiq.bin",
                        std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

ia64::ARM32ISAPlugin* plugin(ia64::VirtualMachine& vm) {
    auto* context = vm.getCPUContext(0);
    return context && context->isaPlugin
        ? dynamic_cast<ia64::ARM32ISAPlugin*>(context->isaPlugin.get()) : nullptr;
}

class HighVectorROM final : public ia64::IMemoryMappedDevice {
    std::array<uint8_t, 40> bytes_{};
public:
    explicit HighVectorROM(const std::vector<uint8_t>& code) {
        if (code.size() >= 40) std::copy_n(code.begin() + 24, 16, bytes_.begin() + 24);
    }
    uint64_t GetBaseAddress() const override { return 0xffff0000ULL; }
    size_t GetSize() const override { return bytes_.size(); }
    bool Read(uint64_t address, uint8_t* dest, size_t size) const override {
        if (!HandlesRange(address, size)) return false;
        std::copy_n(bytes_.data() + (address - GetBaseAddress()), size, dest);
        return true;
    }
    bool Write(uint64_t, const uint8_t*, size_t) override { return false; }
    bool AllowsARM32Fetch() const override { return true; }
};

void trace(const State& state, size_t index) {
    std::printf("TRACE {\"index\":%zu,\"pc\":%u,\"cpsr\":%u,\"spsr\":%u,"
                "\"irq_pending\":%s,\"fiq_pending\":%s,\"irq_deliveries\":%llu,"
                "\"fiq_deliveries\":%llu,\"last\":%u,\"r8\":%u}\n",
                index, state.getPC(), state.getCPSR(), state.hasSPSR() ? state.getSPSR() : 0,
                state.irqPending() ? "true" : "false", state.fiqPending() ? "true" : "false",
                static_cast<unsigned long long>(state.irqDeliveries()),
                static_cast<unsigned long long>(state.fiqDeliveries()),
                state.lastDeliveredInterrupt(), state.readRegister(8));
}

struct Workload {
    ia64::VirtualMachine vm;
    ia64::ARM32ISAPlugin* p = nullptr;
    State* s = nullptr;
    std::vector<uint8_t> code;
    HighVectorROM rom;
    Workload(uint32_t start, uint32_t vbar, bool high)
        : vm(65536, 1, "ARM32"), code(fixture()), rom(code) {
        check(vm.init(), "production VM initializes");
        if (high) dynamic_cast<ia64::Memory&>(vm.getMemory()).RegisterDevice(&rom);
        p = plugin(vm);
        check(p != nullptr, "production VM owns ARM32 plugin");
        if (!p) return;
        vm.getMemory().loadBuffer(start, code);
        s = static_cast<State*>(&p->getState());
        s->setPC(start);
        s->writeRegister(0, 0x13); // SVC, IRQ/FIQ unmasked.
        if (high) s->writeSCTLR(State::kSctlrFixed | State::kSctlrV);
        else s->writeVBAR(vbar);
    }
    bool step() { return vm.step(); }
};

void testMaskedIRQAndReturn() {
    Workload w(0, 0, false);
    if (!w.p) return;
    // Reset starts with I and F set. The request survives the mask and the
    // MSR instruction; the next sample boundary takes IRQ before MOV r1,#1.
    w.s->requestIRQ();
    check(w.step() && w.s->getPC() == 4 && w.s->getCPSR() == 0x113,
          "MSR unmask executes atomically while IRQ remains pending");
    check(w.s->irqAsserted() && w.s->irqPending() && !w.s->irqAcknowledged(),
          "masked request is asserted and pending");
    check(w.step() && w.s->getPC() == 0x18 && w.s->getMode() == State::Mode::Irq,
          "IRQ enters at boundary before the next instruction");
    check(w.s->getSPSR() == 0x113 && w.s->readRegister(14) == 8 &&
          (w.s->getCPSR() & 0x1c0U) == (0x100U | State::kCpsrI),
          "IRQ captures CPSR, sets I and banks LR");
    check(w.s->irqAsserted() && !w.s->irqPending() && w.s->irqAcknowledged() &&
          w.s->irqDeliveries() == 1 && w.s->lastDeliveredInterrupt() == 1,
          "IRQ acceptance acknowledges the request once");
    check(w.step() && w.s->getPC() == 0x1c && w.s->readRegister(7) == 0x17,
          "IRQ handler executes through production VM");
    check(w.step() && w.s->getPC() == 0x20 && w.s->readRegister(8) == 0xf1,
          "IRQ handler preserves ordinary R8 bank");
    check(w.step() && w.s->getPC() == 0x24 && w.s->readRegister(9) == 0x113,
          "IRQ handler reads its captured SPSR through MRS");
    check(w.step() && w.s->getPC() == 4 && w.s->getMode() == State::Mode::Supervisor &&
          w.s->getCPSR() == 0x113, "SUBS PC,LR,#4 returns to the interrupted instruction");
    check(w.step() && w.s->getPC() == 8 && w.s->readRegister(1) == 1,
          "interrupted instruction resumes exactly once");
    check(w.step() && w.s->getPC() == 12 && w.s->readRegister(2) == 2,
          "continuation advances after the resumed instruction");
    w.s->clearIRQ();
}

void testFIQBankAndPriority() {
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        w.s->writeRegister(8, 0x88);
        check(w.step(), "FIQ workload setup instruction executes");
        w.s->requestFIQ();
        check(w.step() && w.s->getPC() == 0x1c && w.s->getMode() == State::Mode::Fiq,
              "FIQ enters its vector at the boundary");
        check(w.s->getSPSR() == 0x113 && w.s->readRegister(14) == 8 &&
              (w.s->getCPSR() & 0x1c0U) == (0x100U | State::kCpsrI | State::kCpsrF),
              "FIQ captures status and sets both masks");
        check(w.step() && w.s->readRegister(8) == 0xf1 && w.s->getPC() == 0x20,
              "FIQ handler writes the FIQ R8 bank");
        check(w.step() && w.s->getPC() == 0x24 && w.s->readRegister(9) == 0x113,
              "FIQ handler reads its captured SPSR through MRS");
        check(w.step() && w.s->getMode() == State::Mode::Supervisor &&
              w.s->getPC() == 4 && w.s->readRegister(8) == 0x88,
              "FIQ return restores the non-FIQ R8 bank");
    }
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        check(w.step(), "priority workload setup instruction executes");
        w.s->requestIRQ();
        w.s->requestFIQ();
        check(w.step() && w.s->getMode() == State::Mode::Fiq && w.s->fiqDeliveries() == 1 &&
              w.s->irqPending() && w.s->irqDeliveries() == 0,
              "FIQ wins when both classes are eligible");
        check(w.step() && w.step() && w.step() && w.s->getMode() == State::Mode::Supervisor,
              "FIQ returns before pending IRQ is considered");
        check(w.step() && w.s->getMode() == State::Mode::Irq && w.s->irqDeliveries() == 1 &&
              w.s->lastDeliveredInterrupt() == 1,
              "pending IRQ is delivered at the boundary after FIQ return");
    }
}

void testMaskAndConditionRules() {
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        w.s->setCPSR(0x13); // Clear A/I/F before exception entry.
        w.s->requestIRQ();
        check(w.step() && w.s->getPC() == 0x18 && w.s->getSPSR() == 0x13 &&
              w.s->getCPSR() == (0x12U | State::kCpsrA | State::kCpsrI),
              "IRQ sets A and I when entry begins with both clear");
    }
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        w.s->setCPSR(0x13);
        w.s->requestFIQ();
        check(w.step() && w.s->getPC() == 0x1c && w.s->getSPSR() == 0x13 &&
              w.s->getCPSR() == (0x11U | State::kCpsrA | State::kCpsrI | State::kCpsrF),
              "FIQ sets A, I and F when entry begins with all clear");
    }
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        w.s->writeRegister(0, 0x53); // SVC, F masked, I unmasked.
        w.s->requestIRQ();
        w.s->requestFIQ();
        check(w.step() && w.s->getCPSR() == 0x153, "MSR can leave F masked");
        check(w.step() && w.s->getMode() == State::Mode::Irq && w.s->fiqPending(),
              "masked FIQ remains pending while eligible IRQ is delivered");
    }
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        w.s->setPC(0x100);
        w.s->setCPSR(0x40000013U); // Z=1, so MSRNE fails.
        w.s->writeRegister(4, 0x93);
        check(w.step() && w.s->getPC() == 0x104 && w.s->getCPSR() == 0x40000013U,
              "failed conditional MSR changes neither masks nor status");
        check(w.step() && w.s->getPC() == 0x108 && w.s->getCPSR() == 0x40000093U,
              "unconditional privileged MSR changes the I mask");
        check(w.step() && w.s->readRegister(5) == 0x40000093U,
              "MRS reads the CPSR interrupt mask");
        w.s->setPC(0x104);
        w.s->setCPSR(0x10); // User mode cannot modify control fields.
        w.s->writeRegister(4, 0x93);
        check(w.step() && w.s->getCPSR() == 0x10 && w.s->getPC() == 0x108,
              "User MSR cannot change I, F or mode");
    }
    {
        Workload w(0, 0, false);
        if (!w.p) return;
        w.s->setCPSR(0x13);
        check(w.step() && w.s->getPC() == 4 && w.s->irqDeliveries() == 0 &&
              w.s->fiqDeliveries() == 0, "no absent interrupt is delivered");
        w.s->requestFIQ();
        w.s->setCPSR(0x53);
        check(w.step() && w.s->fiqPending() && w.s->getPC() == 8,
              "FIQ remains pending under F mask");
        w.s->clearFIQ();
    }
}

void testNestedAndPendingAcrossReturn() {
    Workload w(0, 0, false);
    if (!w.p) return;
    check(w.step(), "nested workload setup instruction executes");
    w.s->requestIRQ();
    check(w.step() && w.s->getMode() == State::Mode::Irq, "outer IRQ is accepted");
    w.s->clearIRQ();
    w.s->requestFIQ();
    check(w.step() && w.s->getMode() == State::Mode::Fiq && w.s->getSPSR() == 0x192,
          "FIQ can preempt IRQ when F is clear");
    check(w.step() && w.step() && w.step() && w.s->getMode() == State::Mode::Irq && w.s->getPC() == 0x18,
          "FIQ return restores active IRQ handler");
    check(w.s->getSPSR() == 0x113, "nested FIQ preserves the IRQ SPSR bank");

    w.s->clearFIQ();
    w.s->requestIRQ(); // Pending while I is set in the restored IRQ mode.
    check(w.step() && w.s->getPC() == 0x1c && w.s->irqPending(),
          "IRQ request arriving in a masked handler remains pending");
    check(w.step() && w.step() && w.step() && w.s->getMode() == State::Mode::Supervisor &&
          w.s->getPC() == 4 && w.s->irqPending(),
          "handler return restores previous mask without losing request");
    check(w.step() && w.s->getMode() == State::Mode::Irq && w.s->irqDeliveries() == 2,
          "pending IRQ is delivered before resumed instruction after return");
}

void testVectorConfigurations() {
    {
        Workload w(0x2000, 0x2000, false);
        if (!w.p) return;
        w.s->requestIRQ();
        check(w.step() && w.s->getPC() == 0x2004, "relocated-vector setup executes");
        check(w.step() && w.s->getPC() == 0x2018 && w.s->readRegister(14) == 0x2008,
              "IRQ uses relocated VBAR plus 0x18");
    }
    {
        Workload w(0, 0, true);
        if (!w.p) return;
        w.s->requestFIQ();
        check(w.step() && w.s->getPC() == 4, "high-vector setup executes");
        check(w.step() && w.s->getPC() == 0xffff001cU && w.s->readRegister(14) == 8,
              "FIQ uses high vector base plus 0x1c");
        check(w.step() && w.s->getPC() == 0xffff0020U,
              "high-vector FIQ handler fetches through mapped device");
        check(w.step() && w.s->getPC() == 0xffff0024U && w.s->readRegister(9) == 0x113,
              "high-vector FIQ reads the saved status");
        check(w.step() && w.s->getPC() == 4 && w.s->getMode() == State::Mode::Supervisor,
              "high-vector FIQ returns through production instruction path");
    }
}

void testSnapshotMigrationAndContinuation() {
    Workload original(0, 0, false), restored(0, 0, false);
    if (!original.p || !restored.p) return;
    auto* source = original.s;
    auto* copy = static_cast<State*>(&restored.p->getState());
    const auto states = [&]() {
        std::vector<std::vector<uint8_t>> snapshots;
        snapshots.push_back(original.p->serialize_state()); // no request
        source->requestIRQ(); snapshots.push_back(original.p->serialize_state());
        source->clearIRQ(); source->requestFIQ(); snapshots.push_back(original.p->serialize_state());
        source->requestIRQ(); snapshots.push_back(original.p->serialize_state());
        source->clearIRQ(); source->clearFIQ();
        check(original.step(), "snapshot active-handler setup instruction executes");
        source->requestIRQ(); check(original.step(), "snapshot IRQ enters");
        snapshots.push_back(original.p->serialize_state()); // active IRQ handler
        source->clearIRQ(); source->requestFIQ();
        check(original.step(), "nested FIQ enters for active-handler snapshot");
        snapshots.push_back(original.p->serialize_state()); // active FIQ handler
        source->clearFIQ(); source->requestIRQ();
        check(original.step() && original.step() && original.step() && original.step() &&
              original.step() && original.step() && original.step(),
              "snapshot workload returns through nested exceptions");
        snapshots.push_back(original.p->serialize_state()); // request pending after return
        return snapshots;
    }();
    check(states.size() == 7, "all interrupt snapshot shapes collected");
    for (size_t i = 0; i < states.size(); ++i) {
        check(restored.p->deserialize_state(states[i]), "GXAR v5 snapshot restores transactionally");
        check(restored.p->serialize_state() == states[i], "GXAR v5 roundtrip is byte deterministic");
        if (i == 1) check(copy->irqPending() && copy->getCPSR() & State::kCpsrI,
                          "masked pending IRQ survives snapshot");
        if (i == 2) check(copy->fiqPending() && copy->getCPSR() & State::kCpsrF,
                          "masked pending FIQ survives snapshot");
        if (i == 3) check(copy->irqPending() && copy->fiqPending(),
                          "both pending classes survive snapshot");
        if (i == 4) check(copy->getMode() == State::Mode::Irq,
                          "active IRQ bank survives snapshot");
        if (i == 5) check(copy->getMode() == State::Mode::Fiq,
                          "active FIQ bank survives snapshot");
        if (i == 6) check(copy->irqPending() && copy->getMode() == State::Mode::Supervisor,
                          "request pending across exception return survives snapshot");
    }

    auto v4 = original.p->serialize_state();
    v4.resize(180); v4[4] = 4; v4[6] = 172; v4[7] = 0;
    check(restored.p->deserialize_state(v4) && !copy->irqPending() && !copy->fiqPending() &&
          copy->irqDeliveries() == 0 && copy->fiqDeliveries() == 0,
          "GXAR v4 migrates with no pending interrupt requests");
    const auto beforeBadRestore = restored.p->serialize_state();
    auto malformed = states.back(); malformed[180] = 0xff;
    check(!restored.p->deserialize_state(malformed) && restored.p->serialize_state() == beforeBadRestore,
          "malformed GXAR v5 restore is rejected transactionally");
    malformed = states.back(); malformed.pop_back();
    check(!restored.p->deserialize_state(malformed) && restored.p->serialize_state() == beforeBadRestore,
          "truncated GXAR v5 restore is rejected transactionally");

    check(original.p->deserialize_state(states.back()) && restored.p->deserialize_state(states.back()),
          "pending-after-return snapshot loads into both production VMs");
    for (unsigned n = 0; n < 4; ++n) {
        check(original.step() && restored.step(), "restored interrupt continuation steps");
        check(original.p->serialize_state() == restored.p->serialize_state(),
              "restored interrupt delivery order is deterministic");
    }
}

void testWorkloadTrace(bool print) {
    Workload w(0, 0, false);
    if (!w.p) return;
    w.s->requestIRQ();
    for (size_t n = 0; n < 8; ++n) {
        if (print) trace(*w.s, n);
        check(w.step(), "trace workload executes");
    }
    if (print) trace(*w.s, 8);
    check(w.s->irqDeliveries() == 1 && w.s->readRegister(1) == 1 &&
          w.s->readRegister(2) == 2 && w.s->getPC() == 12,
          "trace workload completion signature");
}
}

int runArm32InterruptTests() {
    check(fixture().size() == 0x10c, "independently assembled IRQ/FIQ fixture is present");
    testMaskedIRQAndReturn();
    testFIQBankAndPriority();
    testMaskAndConditionRules();
    testNestedAndPendingAcrossReturn();
    testVectorConfigurations();
    testSnapshotMigrationAndContinuation();
    testWorkloadTrace(false);
    std::cout << "ARM32 interrupt checks: " << checks << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}

int traceArm32InterruptFixture() {
    testWorkloadTrace(true);
    return failures == 0 ? 0 : 1;
}
