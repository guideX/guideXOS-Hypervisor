std::vector<uint8_t> readPhase5Fixture(const std::string& name) {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" / name;
    std::ifstream fixture(path, std::ios::binary);
    if (!fixture) throw std::runtime_error("missing phase 5 fixture: " + path.string());
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(fixture), {});
}

sparcv8::ISAPlugin* phase5Plugin(ia64::VirtualMachine& vm) {
    auto* context = vm.getCPUContext(0);
    return context ? dynamic_cast<sparcv8::ISAPlugin*>(context->isaPlugin.get()) : nullptr;
}

void installPhase5Image(ia64::VirtualMachine& vm, const std::vector<uint8_t>& image) {
    vm.getMemory().Write(0x1000, image.data(), image.size());
}

void initializePhase5State(sparcv8::CPUState& state, uint32_t pc,
                           uint32_t psr = 0xa0, uint32_t wim = 0) {
    state.setPSR(psr);
    state.setWIM(wim);
    state.setTBR(0x2000);
    state.setPC(pc);
    state.setNPC(pc + 4);
}

void runPhase5Until(ia64::VirtualMachine& vm, sparcv8::CPUState& state,
                    uint32_t finish, unsigned limit, const std::string& label) {
    unsigned steps = 0;
    while (state.pc() != finish && steps++ < limit) {
        if (!vm.stepCPU(0)) {
            check(false, label + " retires through the production VM");
            return;
        }
    }
    check(state.pc() == finish, label + " reaches the guest completion checkpoint");
}

std::vector<uint8_t> readPhase5Memory(const ia64::IMemory& memory,
                                      uint32_t address, size_t length) {
    std::vector<uint8_t> bytes(length);
    memory.Read(address, bytes.data(), bytes.size());
    return bytes;
}

uint32_t phase5Word(const ia64::IMemory& memory, uint32_t address) {
    uint8_t bytes[4]{};
    memory.Read(address, bytes, sizeof(bytes));
    return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
           (uint32_t(bytes[2]) << 8) | uint32_t(bytes[3]);
}

int phase5MixedReferenceTrace() {
    const auto image = readPhase5Fixture("sparc8_phase5_mixed.bin");
    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    if (!vm.init()) return 2;
    auto* plugin = phase5Plugin(vm);
    if (!plugin) return 2;
    installPhase5Image(vm, image);
    auto& state = plugin->cpuState();
    initializePhase5State(state, 0x1000);
    const auto print = [&state](unsigned step) {
        std::cout << "TRACE {\"case\":\"mixed\",\"step\":" << step
                  << ",\"pc\":" << state.pc() << ",\"npc\":" << state.npc()
                  << ",\"psr\":" << state.psr() << ",\"wim\":" << state.wim()
                  << ",\"tbr\":" << state.tbr() << ",\"y\":" << state.y()
                  << ",\"regs\":[";
        for (uint32_t reg = 0; reg < 32; ++reg) {
            if (reg != 0) std::cout << ',';
            std::cout << state.readRegister(reg);
        }
        std::cout << "]}\n";
    };
    unsigned step = 0;
    print(step);
    while (state.pc() != 0x110c && step < 120) {
        if (!vm.stepCPU(0)) return 1;
        ++step;
        if (!state.annulNextInstruction()) print(step);
    }
    return state.pc() == 0x110c ? 0 : 1;
}

int phase5WindowsReferenceTrace() {
    const auto image = readPhase5Fixture("sparc8_phase5_windows.bin");
    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    if (!vm.init()) return 2;
    auto* plugin = phase5Plugin(vm);
    if (!plugin) return 2;
    installPhase5Image(vm, image);
    auto& state = plugin->cpuState();
    initializePhase5State(state, 0x1000);
    state.writeRegister(1, 0x8000);
    const auto print = [&state, &vm](unsigned step) {
        std::cout << "TRACE {\"case\":\"windows\",\"step\":" << step
                  << ",\"pc\":" << state.pc() << ",\"npc\":" << state.npc()
                  << ",\"psr\":" << state.psr() << ",\"wim\":" << state.wim()
                  << ",\"tbr\":" << state.tbr() << ",\"y\":" << state.y()
                  << ",\"regs\":[";
        for (uint32_t reg = 0; reg < 32; ++reg) {
            if (reg != 0) std::cout << ',';
            std::cout << state.readRegister(reg);
        }
        std::cout << "],\"memory\":[";
        for (uint32_t offset = 0; offset < 24; ++offset) {
            if (offset != 0) std::cout << ',';
            std::cout << static_cast<unsigned>(vm.getMemory().GetRawData()[0x8000 + offset]);
        }
        std::cout << "]}\n";
    };
    unsigned step = 0;
    print(step);
    while (state.pc() != 0x111c && step < 120) {
        if (!vm.stepCPU(0)) return 1;
        ++step;
        print(step);
    }
    return state.pc() == 0x111c ? 0 : 1;
}

void testPhase5MixedGuestStream() {
    const auto image = readPhase5Fixture("sparc8_phase5_mixed.bin");
    check(image.size() == 0x110, "mixed stream binary contains the assembled loop and branch workload");

    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    check(vm.init(), "mixed stream production VM initializes");
    auto* plugin = phase5Plugin(vm);
    check(plugin != nullptr, "mixed stream runs on the production SPARC V8 plugin");
    if (!plugin) return;
    installPhase5Image(vm, image);
    auto& state = plugin->cpuState();
    initializePhase5State(state, 0x1000);

    unsigned steps = 0;
    while (!(state.pc() == 0x1018 && state.npc() == 0x100c) && steps++ < 100) {
        check(vm.stepCPU(0), "mixed guest retires to the taken loop delay slot");
    }
    check(state.pc() == 0x1018 && state.npc() == 0x100c,
          "mixed workload checkpoint is between the backward branch and its delay instruction");
    const ia64::VMStateSnapshot delaySnapshot = vm.captureVMSnapshot();
    runPhase5Until(vm, state, 0x110c, 120, "mixed guest continuation");
    const auto uninterruptedState = plugin->serialize_state();
    const auto uninterruptedMemory = readPhase5Memory(vm.getMemory(), 0, 0x10000);

    check(vm.restoreVMSnapshot(delaySnapshot), "full VM snapshot restores at the taken branch delay slot");
    runPhase5Until(vm, state, 0x110c, 120, "mixed guest snapshot replay");
    check(plugin->serialize_state() == uninterruptedState &&
          readPhase5Memory(vm.getMemory(), 0, 0x10000) == uninterruptedMemory,
          "mixed guest delay-slot replay matches uninterrupted CPU and memory state");

    check(state.currentWindow() == 0 && state.pc() == 0x110c && state.npc() == 0x1110,
          "mixed guest ends at PC=0x110c, nPC=0x1110 in the original window");
    check(state.readRegister(1) == 4 && state.readRegister(2) == 0 &&
          state.readRegister(3) == 6 && state.readRegister(4) == 0xffffffffU,
          "bounded backward loop and later arithmetic produce expected counters");
    check(state.readRegister(5) == 0x33 && state.readRegister(6) == 0xffffffffU &&
          state.readRegister(7) == 3,
          "six logical CC operations feed taken branches and update only executed delay slots");
    check(state.readRegister(12) == 0xee && state.readRegister(13) == 0x49 &&
          state.readRegister(14) == 0xffffffffU && state.readRegister(15) == 0x51,
          "signed and unsigned branch outcomes preserve executed and skipped path values");
    check(state.readRegister(16) == 0x52 && state.readRegister(18) == 0x53 &&
          state.readRegister(19) == 0x80000000U && state.readRegister(20) == 0x55,
          "carry, overflow, and annul cases leave their guest-visible register results");
    check(state.readRegister(8) == 0 && state.readRegister(9) == 0x61 &&
          state.readRegister(10) == 1 && state.readRegister(11) == 0,
          "not-taken annul skips its slot, taken conditional executes, and BA,a skips; o0=" +
              std::to_string(state.readRegister(8)) +
              " o1=" + std::to_string(state.readRegister(9)) +
              " o2=" + std::to_string(state.readRegister(10)) +
              " o3=" + std::to_string(state.readRegister(11)));
    check((state.psr() & 0x00f00000U) == 0x00400000U,
          "the final guest SUBcc ICC is the zero condition consumed by its branch");

    ia64::VirtualMachine first(0x10000, 1, "SPARC-V8");
    ia64::VirtualMachine second(0x10000, 1, "SPARC-V8");
    check(first.init() && second.init(), "two independent mixed workload VMs initialize");
    auto* firstPlugin = phase5Plugin(first);
    auto* secondPlugin = phase5Plugin(second);
    check(firstPlugin && secondPlugin && firstPlugin != secondPlugin,
          "mixed workload VMs own separate SPARC plugin instances");
    if (!firstPlugin || !secondPlugin) return;
    installPhase5Image(first, image);
    installPhase5Image(second, image);
    initializePhase5State(firstPlugin->cpuState(), 0x1000);
    initializePhase5State(secondPlugin->cpuState(), 0x1000);
    unsigned pairedSteps = 0;
    while ((firstPlugin->cpuState().pc() != 0x110c ||
            secondPlugin->cpuState().pc() != 0x110c) && pairedSteps++ < 120) {
        check(first.stepCPU(0) && second.stepCPU(0),
              "independent mixed workload VMs retire the same guest step");
        check(firstPlugin->serialize_state() == secondPlugin->serialize_state(),
              "independent mixed workload architectural states remain equal");
    }
    check(firstPlugin->serialize_state() == secondPlugin->serialize_state() &&
          readPhase5Memory(first.getMemory(), 0, 0x10000) ==
              readPhase5Memory(second.getMemory(), 0, 0x10000),
          "independent mixed workload instances finish with equal private state and memory");
}

void testPhase5WindowsMemoryAndPrivilegedStream() {
    const auto image = readPhase5Fixture("sparc8_phase5_windows.bin");
    check(image.size() == 0x120, "window stream binary contains memory and privileged sequences");
    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    check(vm.init(), "window and memory production VM initializes");
    auto* plugin = phase5Plugin(vm);
    check(plugin != nullptr, "window and memory stream uses the production SPARC plugin");
    if (!plugin) return;
    installPhase5Image(vm, image);
    auto& state = plugin->cpuState();
    initializePhase5State(state, 0x1000);
    state.writeRegister(1, 0x8000);
    runPhase5Until(vm, state, 0x111c, 120, "window and memory guest");

    check(state.readRegister(4) == 0x12345678U,
          "callee input %i0 observes the caller output %o0 value across SAVE");
    check(state.readRegister(5) == 0x12345678U &&
          state.readRegister(6) == 0x12345678U && state.readRegister(7) == 0x55667788U,
          "later-window LD instructions recover values written by multiple windows");
    const std::array<uint32_t, 6> expected = {
        0x12345678U, 0x12345678U, 0x55667788U,
        0x12345678U, 0x12345678U, 0x55667788U
    };
    for (size_t i = 0; i < expected.size(); ++i) {
        check(phase5Word(vm.getMemory(), 0x8000 + static_cast<uint32_t>(i * 4)) == expected[i],
              "window stream memory slot " + std::to_string(i) + " retains its guest word");
    }
    check(state.readRegister(8) == 0xa0 && state.readRegister(9) == 0 &&
          state.readRegister(10) == 0x2000 && state.readRegister(11) == 0,
          "RDPSR, RDWIM, RDTBR, and RDY observe the initial guest control state");
    check(state.readRegister(12) == 0x13572468U && state.readRegister(13) == 0x80 &&
          state.readRegister(15) == 0x3000 && state.readRegister(16) == 0x2000,
          "WRY, WRWIM, and WRTBR become visible after the required instruction gaps");
    check(state.currentWindow() == 0 && state.psr() == 0xa0 && state.wim() == 0 &&
          state.tbr() == 0x2000 && state.y() == 0x13572468U,
          "guest WRPSR restores CWP and the final privileged state is exact");

    // The PSR write changes CWP and is observed only after three guest nops.
    check(state.readRegister(2) == 0xa1 && state.readRegister(3) == 0xa0,
          "WRPSR moves to CWP 1 and the guest later restores CWP 0");

    ia64::VirtualMachine second(0x10000, 1, "SPARC-V8");
    check(second.init(), "second window and memory VM initializes independently");
    auto* secondPlugin = phase5Plugin(second);
    check(secondPlugin != nullptr, "second window VM owns a separate SPARC plugin");
    if (secondPlugin) {
        installPhase5Image(second, image);
        initializePhase5State(secondPlugin->cpuState(), 0x1000);
        secondPlugin->cpuState().writeRegister(1, 0x8000);
        runPhase5Until(second, secondPlugin->cpuState(), 0x111c, 120,
                       "independent window and memory guest");
        check(secondPlugin->serialize_state() == plugin->serialize_state() &&
              readPhase5Memory(second.getMemory(), 0x8000, 24) ==
                  readPhase5Memory(vm.getMemory(), 0x8000, 24),
              "independent window workload instances match CPU state and memory results");
    }
}

uint32_t recoveryWindowValue(uint32_t window, uint32_t reg) {
    if (reg == 30) return 0x8000U + ((window + 1U) % 8U) * 64U;
    return 0x51000000U | (window << 12) | reg;
}

void seedPhase5RecoveryWindowState(sparcv8::CPUState& state) {
    for (uint32_t window = 0; window < 8; ++window) {
        state.setPSR(0xa0U | window);
        for (uint32_t reg = 16; reg < 32; ++reg)
            state.writeRegister(reg, 0x51000000U | (window << 12) | reg);
    }
    for (uint32_t window = 0; window < 8; ++window) {
        state.setPSR(0xa0U | window);
        state.writeRegister(14, 0x8000U + window * 64U);
    }
}

void seedUnderflowRecoveryMemory(ia64::IMemory& memory) {
    for (uint32_t window = 0; window < 2; ++window) {
        const uint32_t base = 0x8000U + window * 64U;
        for (uint32_t reg = 16; reg < 32; ++reg)
            writeWord(memory, base + (reg - 16U) * 4U, recoveryWindowValue(window, reg));
    }
}

int phase5RecoveryReferenceTrace() {
    const auto image = readPhase5Fixture("sparc8_phase5_recovery.bin");
    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    if (!vm.init()) return 2;
    auto* plugin = phase5Plugin(vm);
    if (!plugin) return 2;
    installPhase5Image(vm, image);
    auto& state = plugin->cpuState();
    seedPhase5RecoveryWindowState(state);
    seedUnderflowRecoveryMemory(vm.getMemory());
    state.setPSR(0xa0);
    state.setWIM(0x80);
    state.setTBR(0x2000);
    state.writeRegister(6, 0x2400);
    state.writeRegister(7, 0x2200);
    state.writeRegister(1, 0);
    state.writeRegister(2, 0);
    state.writeRegister(3, 0);
    state.setPC(0x1500);
    state.setNPC(0x1504);
    const auto print = [&state, &vm](unsigned step, bool trap) {
        std::cout << "TRACE {\"case\":\"recovery\",\"step\":" << step
                  << ",\"trap\":" << (trap ? "true" : "false")
                  << ",\"pc\":" << state.pc() << ",\"npc\":" << state.npc()
                  << ",\"psr\":" << state.psr() << ",\"wim\":" << state.wim()
                  << ",\"tbr\":" << state.tbr() << ",\"y\":" << state.y()
                  << ",\"regs\":[";
        for (uint32_t reg = 0; reg < 32; ++reg) {
            if (reg != 0) std::cout << ',';
            std::cout << state.readRegister(reg);
        }
        std::cout << "],\"memory\":[";
        const auto* bytes = vm.getMemory().GetRawData();
        for (uint32_t offset = 0; offset < 0x200; ++offset) {
            if (offset != 0) std::cout << ',';
            std::cout << static_cast<unsigned>(bytes[0x8000 + offset]);
        }
        std::cout << "]}\n";
    };
    unsigned step = 0;
    print(step, false);
    while (state.pc() != 0x1544 && step < 500) {
        if (!vm.stepCPU(0)) return 1;
        ++step;
        const bool trap = state.pc() == 0x2050 || state.pc() == 0x2060;
        print(step, trap);
    }
    return state.pc() == 0x1544 ? 0 : 1;
}

void testPhase5RepeatedGuestWindowRecovery() {
    const auto image = readPhase5Fixture("sparc8_phase5_recovery.bin");
    check(image.size() > 0x1400 && image.size() < 0x1500,
          "recovery fixture contains separated guest code, vectors, and handlers");
    ia64::VirtualMachine vm(0x10000, 1, "SPARC-V8");
    check(vm.init(), "repeated recovery production VM initializes");
    auto* plugin = phase5Plugin(vm);
    check(plugin != nullptr, "repeated recovery uses the production SPARC V8 plugin");
    if (!plugin) return;
    installPhase5Image(vm, image);
    auto& memory = vm.getMemory();
    auto& state = plugin->cpuState();
    seedPhase5RecoveryWindowState(state);
    seedUnderflowRecoveryMemory(memory);
    state.setPSR(0xa0);
    state.setWIM(0x80);
    state.setTBR(0x2000);
    state.writeRegister(6, 0x2400);
    state.writeRegister(7, 0x2200);
    state.writeRegister(1, 0);
    state.writeRegister(2, 0);
    state.writeRegister(3, 0);
    state.setPC(0x1500);
    state.setNPC(0x1504);

    unsigned traps = 0;
    unsigned steps = 0;
    while (state.pc() != 0x2050 && steps++ < 120) {
        check(vm.stepCPU(0), "recovery guest reaches the first overflow vector");
    }
    check(state.pc() == 0x2050 && state.currentWindow() == 7 && state.wim() == 0x80,
          "first overflow enters its guest vector with the expected CWP and WIM");
    check(state.readRegister(17) == 0x1500 && state.readRegister(18) == 0x1504,
          "overflow trap window saves the faulting PC and nPC");
    const ia64::VMStateSnapshot recoverySnapshot = vm.captureVMSnapshot();
    ++traps;

    steps = 0;
    while (state.pc() != 0x1544 && steps++ < 500) {
        if (!vm.stepCPU(0)) {
            check(false, "repeated overflow and underflow guest handlers return successfully");
            return;
        }
        if (state.pc() == 0x2050 || state.pc() == 0x2060) ++traps;
    }
    check(state.pc() == 0x1544, "repeated recovery stream reaches its final guest checkpoint");
    const auto uninterruptedState = plugin->serialize_state();
    const auto uninterruptedMemory = readPhase5Memory(memory, 0, 0x10000);
    check(vm.restoreVMSnapshot(recoverySnapshot),
          "full VM snapshot restores inside the first guest spill handler entry");
    steps = 0;
    while (state.pc() != 0x1544 && steps++ < 500) {
        if (!vm.stepCPU(0)) break;
    }
    check(state.pc() == 0x1544 && plugin->serialize_state() == uninterruptedState &&
          readPhase5Memory(memory, 0, 0x10000) == uninterruptedMemory,
          "snapshot replay during recovery reproduces repeated traps and guest memory exactly");
    check(traps == 4, "guest stream performs two overflow and two underflow recovery events");
    check(state.currentWindow() == 1 && state.wim() == 4 && state.tbr() == 0x2060 &&
          (state.psr() & 0x80U) != 0 && (state.psr() & 0x20U) != 0,
          "repeated recovery finishes with rotated WIM, supervisor mode, and traps enabled");
    check(state.readRegister(2) == 1 && state.readRegister(3) == 1 &&
          state.readRegister(1) == 2,
          "arithmetic and Bicc delay execution continue after recovery");

    ia64::VirtualMachine second(0x10000, 1, "SPARC-V8");
    check(second.init(), "second repeated recovery VM initializes independently");
    auto* secondPlugin = phase5Plugin(second);
    check(secondPlugin != nullptr, "second recovery VM owns a separate SPARC plugin");
    if (secondPlugin) {
        installPhase5Image(second, image);
        auto& secondState = secondPlugin->cpuState();
        seedPhase5RecoveryWindowState(secondState);
        seedUnderflowRecoveryMemory(second.getMemory());
        secondState.setPSR(0xa0);
        secondState.setWIM(0x80);
        secondState.setTBR(0x2000);
        secondState.writeRegister(6, 0x2400);
        secondState.writeRegister(7, 0x2200);
        secondState.writeRegister(1, 0);
        secondState.writeRegister(2, 0);
        secondState.writeRegister(3, 0);
        secondState.setPC(0x1500);
        secondState.setNPC(0x1504);
        runPhase5Until(second, secondState, 0x1544, 500,
                       "independent repeated recovery guest");
        check(secondPlugin->serialize_state() == plugin->serialize_state() &&
              readPhase5Memory(second.getMemory(), 0, 0x10000) ==
                  readPhase5Memory(vm.getMemory(), 0, 0x10000),
              "independent recovery workload instances match CPU and spill/fill memory");
    }

    for (uint32_t window : {5U, 6U}) {
        const uint32_t base = 0x8000U + window * 64U;
        for (uint32_t reg = 16; reg < 32; ++reg) {
            check(phase5Word(memory, base + (reg - 16U) * 4U) ==
                      recoveryWindowValue(window, reg),
                  "guest spill handler preserves window " + std::to_string(window) +
                      " register " + std::to_string(reg));
        }
    }
    for (uint32_t window : {0U, 1U}) {
        state.setPSR((state.psr() & ~31U) | window);
        for (uint32_t reg = 16; reg < 32; ++reg) {
            check(state.readRegister(reg) == recoveryWindowValue(window, reg),
                  "guest fill handler restores window " + std::to_string(window) +
                      " register " + std::to_string(reg));
        }
    }
}

void testPhase5WordBoundaryAndFaultClasses() {
    const auto image = readPhase5Fixture("sparc8_phase5_bounds.bin");
    check(image.size() == 0x109c, "bounds fixture contains both guest trap vectors");
    ia64::VirtualMachine vm(0x4000, 1, "SPARC-V8");
    check(vm.init(), "16 KiB boundary VM initializes");
    auto* plugin = phase5Plugin(vm);
    check(plugin != nullptr, "boundary workload uses the production SPARC plugin");
    if (!plugin) return;
    installPhase5Image(vm, image);
    auto& state = plugin->cpuState();
    auto& memory = vm.getMemory();

    const uint8_t lastWord[] = {0x12, 0x34, 0x56, 0x78};
    memory.Write(0x3ffc, lastWord, sizeof(lastWord));
    initializePhase5State(state, 0x1000);
    state.writeRegister(1, 0x3ffc);
    check(vm.stepCPU(0) && state.readRegister(2) == 0x12345678U && state.pc() == 0x1004,
          "aligned load at the final in-bounds word succeeds");
    check(vm.stepCPU(0) && phase5Word(memory, 0x3ffc) == 0x12345678U && state.pc() == 0x1008,
          "aligned store at the final in-bounds word preserves the complete word");

    initializePhase5State(state, 0x1000);
    state.writeRegister(1, 0x3fff);
    check(vm.stepCPU(0) && state.tbr() == 0x2070 && state.pc() == 0x2070 &&
          state.readRegister(17) == 0x1000 && state.readRegister(18) == 0x1004,
          "misaligned LD independently enters data-alignment trap 0x07 precisely");

    initializePhase5State(state, 0x1000);
    state.writeRegister(1, 0x4000);
    check(vm.stepCPU(0) && state.tbr() == 0x2090 && state.pc() == 0x2090 &&
          state.readRegister(17) == 0x1000 && state.readRegister(18) == 0x1004,
          "aligned out-of-range LD independently enters data-access trap 0x09 precisely");

    ia64::VirtualMachine second(0x4000, 1, "SPARC-V8");
    check(second.init(), "second word boundary VM initializes independently");
    auto* secondPlugin = phase5Plugin(second);
    check(secondPlugin != nullptr, "second boundary VM owns a separate SPARC plugin");
    if (secondPlugin) {
        installPhase5Image(second, image);
        auto& secondState = secondPlugin->cpuState();
        auto& secondMemory = second.getMemory();
        secondMemory.Write(0x3ffc, lastWord, sizeof(lastWord));
        initializePhase5State(secondState, 0x1000);
        secondState.writeRegister(1, 0x3ffc);
        (void)second.stepCPU(0);
        (void)second.stepCPU(0);
        initializePhase5State(secondState, 0x1000);
        secondState.writeRegister(1, 0x3fff);
        (void)second.stepCPU(0);
        initializePhase5State(secondState, 0x1000);
        secondState.writeRegister(1, 0x4000);
        (void)second.stepCPU(0);
        check(secondPlugin->serialize_state() == plugin->serialize_state() &&
              readPhase5Memory(secondMemory, 0, 0x4000) ==
                  readPhase5Memory(memory, 0, 0x4000),
              "independent boundary workload instances match trap state and memory");
    }
}
