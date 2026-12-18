// Included by the SPARC V8 suite inside its test namespace.
void testWindowExecution() {
    ia64::Memory memory(0x4000, false);
    sparcv8::ISAPlugin plugin;
    auto& state = plugin.cpuState();
    for (bool save : {false, true}) {
        const uint8_t op = save ? 0x3c : 0x3d;
        for (uint32_t cwp = 0; cwp < 8; ++cwp) {
            for (int32_t imm : {-4096, -1, 0, 1, 4095}) {
                plugin.reset();
                state.setPSR(0x00a000a0U | cwp);
                state.setWIM(0);
                state.setY(0x87654321);
                state.setTBR(0x2000);
                state.setPC(0x1000);
                state.setNPC(0x1234);
                state.writeRegister(8, 0xfffffff0U);
                const uint32_t candidate = (cwp + (save ? 7U : 1U)) % 8U;
                writeWord(memory, 0x1000, format3(16, op, 8, true, static_cast<uint32_t>(imm)));
                const auto decoded = plugin.decode(memory);
                check(decoded.valid && decoded.disassembly.find(save ? "save" : "restore") == 0 &&
                      decoded.disassembly.find(std::to_string(imm)) != std::string::npos,
                      "window immediate decodes with signed operand");
                check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE,
                      "window immediate retires");
                check(state.currentWindow() == candidate &&
                      state.readRegister(16) == 0xfffffff0U + static_cast<uint32_t>(imm),
                      "window immediate uses old source and new destination");
                check(state.psr() == ((0x00a000a0U & ~0x1fU) | candidate) &&
                      state.pc() == 0x1234 && state.npc() == 0x1238 &&
                      state.y() == 0x87654321 && state.tbr() == 0x2000,
                      "window retirement preserves ICC and control state");
            }
        }
        // All 32^3 register field combinations, including overlapping fields.
        for (uint8_t rs1 = 0; rs1 < 32; ++rs1) {
            for (uint8_t rs2 = 0; rs2 < 32; ++rs2) {
                for (uint8_t rd = 0; rd < 32; ++rd) {
                    plugin.reset();
                    const uint32_t cwp = (rs1 + rs2 + rd) % 8U;
                    state.setPSR(0x00b000a0U | cwp);
                    for (size_t r = 1; r < 32; ++r)
                        state.writeRegister(r, 0x81234567U + static_cast<uint32_t>(r * 0x10203U));
                    state.setPC(0x1000);
                    state.setNPC(0x1004);
                    sparcv8::CPUState expected = state;
                    const uint32_t sum = state.readRegister(rs1) + state.readRegister(rs2);
                    const uint32_t next = (cwp + (save ? 7U : 1U)) % 8U;
                    expected.setPSR((expected.psr() & ~0x1fU) | next);
                    expected.writeRegister(rd, sum);
                    writeWord(memory, 0x1000, format3(rd, op, rs1, false, rs2));
                    const auto result = plugin.step(memory);
                    expected.setPC(0x1004);
                    expected.setNPC(0x1008);
                    check(result == ia64::ISAExecutionResult::CONTINUE &&
                          state.serializeBytes() == expected.serializeBytes(),
                          "register form preserves all non-destination backing state");
                }
            }
        }
    }
    plugin.reset();
    state.setPSR(0xa0);
    state.setPC(0x1000);
    state.setNPC(0x1004);
    state.writeRegister(8, 123);
    writeWord(memory, 0x1000, format3(0, 0x3c, 0, false, 0));
    writeWord(memory, 0x1004, format3(0, 0x3d, 0, false, 0));
    check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
          state.readRegister(24) == 123, "callee input aliases caller output");
    state.writeRegister(24, 456);
    check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
          state.readRegister(8) == 456, "callee input writes are visible to caller");
    for (uint8_t op : {uint8_t{0x3c}, uint8_t{0x3d}}) {
        plugin.reset();
        state.setPSR(0xa0);
        writeWord(memory, 0, format3(1, op, 0, false, 0) | 0x1fe0U);
        check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
              state.readRegister(1) == 0, "unused register-form bits do not select an operand");
    }
}

void testAssembledWindowFixture() {
    std::ifstream fixture(kWindowFixture, std::ios::binary);
    check(static_cast<bool>(fixture), "GNU-assembled window fixture is available");
    if (!fixture) return;
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(fixture)),
                                     std::istreambuf_iterator<char>());
    check(bytes.size() == 0x1068, "assembled fixture contains both trap vectors");
    if (bytes.size() != 0x1068) return;
    auto word = [&](size_t offset) {
        return (uint32_t(bytes[offset]) << 24) | (uint32_t(bytes[offset + 1]) << 16) |
               (uint32_t(bytes[offset + 2]) << 8) | uint32_t(bytes[offset + 3]);
    };
    const std::array<uint32_t, 10> expected = {
        format3(16, 0x3c, 8, true, 1), format3(17, 0x3c, 24, true, 2),
        format3(8, 0x3d, 17, true, 3), format3(9, 0x3d, 16, true, 4),
        format3(14, 0x3c, 14, true, uint32_t(-96)), format3(0, 0x3d, 0, false, 0),
        format3(2, 0x3c, 1, true, uint32_t(-4096)), format3(3, 0x3d, 2, true, 4095),
        format3(0, 0x3c, 0, false, 0), format3(0, 0x3d, 0, false, 0)
    };
    for (size_t i = 0; i < expected.size(); ++i)
        check(word(i * 4) == expected[i], "GNU assembler agrees on window encoding");
    check(word(0x100) == format3(16, 0x3c, 8, true, 7) &&
          word(0x104) == format3(16, 0x3d, 8, true, 7), "GNU assembler agrees on trap sites");
}

void testWindowTraps() {
    ia64::Memory memory(0x8000, false);
    sparcv8::ISAPlugin plugin;
    auto& state = plugin.cpuState();
    for (bool save : {false, true}) {
        for (bool supervisor : {false, true}) {
            for (uint32_t cwp = 0; cwp < 8; ++cwp) {
                plugin.reset();
                const uint32_t psr = 0x00d00020U | (supervisor ? 0x80U : 0U) | cwp;
                const uint32_t candidate = (cwp + (save ? 7U : 1U)) % 8U;
                const uint32_t trapWindow = (cwp + 7U) % 8U;
                const uint32_t tt = save ? 5U : 6U;
                const uint32_t base = (cwp & 1U) ? 0x4000U : 0x2000U;
                state.setPSR(psr);
                state.setPC(0x1000);
                state.setNPC(0x1234);
                state.setTBR(base | 0x3a0U);
                state.setY(0xfedcba98U);
                // Multiple implemented bits, including the trap window.
                state.setWIM((1U << candidate) | (1U << trapWindow) | 0x80000000U);
                state.writeRegister(1, 0x11223344);
                state.writeRegister(16, 0x55555555);
                sparcv8::CPUState expected = state;
                expected.setPSR((psr & ~(0x1fU | 0x20U | 0x40U)) |
                                trapWindow | 0x80U | (supervisor ? 0x40U : 0U));
                expected.writeRegister(17, 0x1000);
                expected.writeRegister(18, 0x1234);
                expected.setTBR(base | (tt << 4));
                expected.setPC(base | (tt << 4));
                expected.setNPC((base | (tt << 4)) + 4);
                writeWord(memory, 0x1000, format3(16, save ? 0x3c : 0x3d, 1, true, 7));
                writeWord(memory, base | (tt << 4), format3(2, 0x02, 0, true, 42));
                check(plugin.step(memory) == ia64::ISAExecutionResult::TRAP,
                      "invalid candidate delivers a trap without retirement");
                check(state.serializeBytes() == expected.serializeBytes(),
                      "trap entry updates only architectural trap state");
                check(plugin.lastFault() && plugin.lastFault()->expectedTrapType == static_cast<int>(tt),
                      "window trap diagnostic identifies trap type");
                check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
                      state.readRegister(2) == 42 && state.pc() == (base | (tt << 4)) + 4,
                      "genuine instruction executes at trap vector");

                // An unrelated WIM bit and the current bit do not invalidate the candidate.
                plugin.reset();
                state.setPSR(0xa0U | cwp);
                state.setWIM((1U << cwp) | (1U << ((candidate + 1U) % 8U)));
                state.setPC(0x1000);
                state.setNPC(0x1004);
                check(plugin.step(memory) == ia64::ISAExecutionResult::CONTINUE &&
                      state.currentWindow() == candidate, "only candidate WIM bit is checked");

                plugin.reset();
                state.setPSR(0x00d000c0U | cwp); // ET clear
                state.setWIM(1U << candidate);
                state.setTBR(base | 0x3a0U);
                state.setY(0x12345678);
                state.setPC(0x1000);
                state.setNPC(0x1234);
                const auto before = state.serializeBytes();
                check(plugin.step(memory) == ia64::ISAExecutionResult::PROCESSOR_ERROR &&
                      state.inErrorMode(), "ET-clear window fault enters error mode");
                auto expectedError = before;
                expectedError[expectedError.size() - 4] = 1;
                check(state.serializeBytes() == expectedError, "error mode preserves pre-trap state");
                check(plugin.step(memory) == ia64::ISAExecutionResult::PROCESSOR_ERROR &&
                      state.serializeBytes() == expectedError, "error mode steps are inert");
                plugin.reset();
                check(!state.inErrorMode() && state.pc() == 0 && state.psr() == 0x80,
                      "reset recovers from error mode");
            }
        }
    }
    sparcv8::CPUState small(2);
    small.setWIM(0xffffffffU);
    check(small.wim() == 3, "unimplemented WIM bits are masked");
    sparcv8::CPUState large(32);
    large.setWIM(0x80000000U);
    check(large.wim() == 0x80000000U, "window 31 WIM bit is representable");
}

void testWindowLifecycle() {
    ia64::VirtualMachine first(1U << 20, 1, "SPARC-V8");
    ia64::VirtualMachine second(1U << 20, 1, "SPARC-V8");
    check(first.init() && second.init(), "independent production VMs initialize");
    auto* a = dynamic_cast<sparcv8::ISAPlugin*>(first.getCPUContext(0)->isaPlugin.get());
    auto* b = dynamic_cast<sparcv8::ISAPlugin*>(second.getCPUContext(0)->isaPlugin.get());
    check(a && b, "both VMs own SPARC plugins");
    if (!a || !b) return;
    const std::array<uint32_t, 4> nested = {
        format3(16, 0x3c, 8, true, 1), format3(17, 0x3c, 24, true, 2),
        format3(8, 0x3d, 17, true, 3), format3(9, 0x3d, 16, true, 4)
    };
    for (size_t i = 0; i < nested.size(); ++i) {
        writeWord(first.getMemory(), 0x1000 + static_cast<uint32_t>(i * 4), nested[i]);
        writeWord(second.getMemory(), 0x1000 + static_cast<uint32_t>(i * 4), nested[i]);
    }
    auto initialize = [](sparcv8::CPUState& s) {
        s.reset();
        s.setPSR(0xa0);
        s.setPC(0x1000);
        s.setNPC(0x1004);
        s.writeRegister(8, 100);
        s.writeRegister(16, 77);
    };
    initialize(a->cpuState());
    initialize(b->cpuState());
    std::vector<ia64::VMStateSnapshot> checkpoints;
    for (size_t i = 0; i <= nested.size(); ++i) {
        checkpoints.push_back(first.captureVMSnapshot());
        if (i == nested.size()) break;
        check(first.stepCPU(0), "nested window instruction executes in production");
        check(a->cpuState().currentWindow() == std::array<uint32_t, 4>{7, 6, 7, 0}[i],
              "nested window rotation follows V8");
        if (i == 0) {
            check(a->cpuState().readRegister(24) == 100 && a->cpuState().readRegister(16) == 101,
                  "caller outputs become callee inputs");
            check(b->cpuState().currentWindow() == 0 && b->cpuState().readRegister(16) == 77,
                  "second VM remains independent");
        }
    }
    const auto final = a->serialize_state();
    check(a->cpuState().readRegister(8) == 100 && a->cpuState().readRegister(9) == 105 &&
          a->cpuState().readRegister(16) == 77, "nested returns transfer results and restore caller locals");
    for (size_t i = 0; i < nested.size(); ++i) {
        check(first.restoreVMSnapshot(checkpoints[i]), "restore window checkpoint");
        for (size_t j = i; j < nested.size(); ++j) check(first.stepCPU(0), "replay window instruction");
        check(a->serialize_state() == final, "restored window execution matches uninterrupted state");
        check(second.stepCPU(0), "second VM independently advances");
    }
    check(b->serialize_state() == final, "independent VM reaches the same final state");

    for (bool save : {false, true}) {
        initialize(a->cpuState());
        auto& s = a->cpuState();
        s.setTBR(0x4000);
        const uint32_t candidate = save ? 7U : 1U;
        const uint32_t tt = save ? 5U : 6U;
        s.setWIM(1U << candidate);
        writeWord(first.getMemory(), 0x1000, format3(16, save ? 0x3c : 0x3d, 8, true, 1));
        writeWord(first.getMemory(), 0x4000 + (tt << 4), format3(1, 0x02, 0, true, 42));
        const auto before = first.captureVMSnapshot();
        const auto retiredBefore = first.getCPUContext(0)->instructionsExecuted;
        check(first.stepCPU(0) && s.pc() == 0x4000 + (tt << 4), "VM delivers window trap");
        check(first.getCPUContext(0)->instructionsExecuted == retiredBefore,
              "faulting instruction is not counted as retired");
        const auto delivered = first.captureVMSnapshot();
        check(first.stepCPU(0) && s.readRegister(1) == 42, "VM executes genuine trap handler");
        const auto afterHandler = a->serialize_state();
        const auto duringHandler = first.captureVMSnapshot();
        const bool restored = first.restoreVMSnapshot(before);
        const bool deliveredAgain = restored && first.stepCPU(0);
        const bool handledAgain = deliveredAgain && first.stepCPU(0);
        const bool matched = a->serialize_state() == afterHandler;
        if (!restored || !deliveredAgain || !handledAgain || !matched) {
            std::cerr << "Replay diagnostic save=" << save << " restored=" << restored
                      << " delivered=" << deliveredAgain << " handled=" << handledAgain
                      << " matched=" << matched << " state=" << s.toString() << '\n';
        }
        check(restored && deliveredAgain && handledAgain && matched,
              "pre-trap checkpoint replays trap and handler");
        check(first.restoreVMSnapshot(delivered) && first.stepCPU(0) &&
              a->serialize_state() == afterHandler, "post-trap checkpoint replays handler");
        check(first.restoreVMSnapshot(duringHandler) && a->serialize_state() == afterHandler,
              "handler checkpoint restores complete state");
        s.setPSR(s.psr() & ~0x20U);
        s.setWIM(1U << ((s.currentWindow() + (save ? 7U : 1U)) % 8U));
        s.setPC(0x1000);
        s.setNPC(0x1004);
        const auto beforeError = first.captureVMSnapshot();
        check(!first.stepCPU(0) && a->isProcessorError(), "VM stops in architectural error mode");
        const auto errorState = a->serialize_state();
        const auto errorSnapshot = first.captureVMSnapshot();
        check(!first.stepCPU(0) && a->serialize_state() == errorState, "repeated VM step is inert");
        a->reset();
        check(first.restoreVMSnapshot(errorSnapshot) && a->isProcessorError() &&
              !first.stepCPU(0) && a->serialize_state() == errorState, "error mode survives VM snapshot");
        check(first.restoreVMSnapshot(beforeError) && !a->isProcessorError() &&
              !first.stepCPU(0) && a->isProcessorError(), "pre-error checkpoint reproduces error mode");
        check(first.reset() && !a->isProcessorError() && s.pc() == 0 && s.npc() == 4,
              "VM reset exits architectural error mode");
        writeWord(first.getMemory(), 0, 0x01000000U);
        check(first.stepCPU(0) && s.pc() == 4 && s.npc() == 8,
              "processor executes again after VM reset");
    }
}

// Emits production VM checkpoints for tools/sparc8_compare_qemu.py.
int windowReferenceTrace() {
    std::ifstream fixture(kWindowFixture, std::ios::binary);
    if (!fixture) {
        std::cerr << "Cannot open assembled window fixture\n";
        return 1;
    }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(fixture)),
                                     std::istreambuf_iterator<char>());
    ia64::VirtualMachine vm(1U << 20, 1, "SPARC-V8");
    if (!vm.init()) return 1;
    auto* plugin = dynamic_cast<sparcv8::ISAPlugin*>(vm.getCPUContext(0)->isaPlugin.get());
    if (!plugin) return 1;
    vm.getMemory().Write(0x1000, bytes.data(), bytes.size());
    auto& s = plugin->cpuState();
    struct Scenario { const char* name; uint32_t cwp, pc, npc, wim; bool supervisor; int steps; };
    const Scenario cases[] = {
        {"nested", 0, 0x1000, 0x1004, 0, true, 4},
        {"restore_wrap", 7, 0x100c, 0x1010, 0, true, 1},
        {"overflow_supervisor", 0, 0x1100, 0x1120, 0x80, true, 2},
        {"overflow_user", 0, 0x1100, 0x1120, 0x80, false, 2},
        {"underflow_supervisor", 7, 0x1104, 0x1120, 0x01, true, 2},
        {"underflow_user", 7, 0x1104, 0x1120, 0x01, false, 2}
    };
    for (const auto& item : cases) {
        s.reset();
        for (uint32_t cwp = 0; cwp < 8; ++cwp) {
            s.setPSR(0xa0U | cwp);
            for (size_t r = 16; r < 32; ++r)
                s.writeRegister(r, 0x10000000U + cwp * 0x100U + static_cast<uint32_t>(r));
        }
        for (size_t r = 1; r < 8; ++r) s.writeRegister(r, 0x20000000U + r);
        s.setPSR(0x00a00020U | (item.supervisor ? 0x80U : 0U) | item.cwp);
        s.setWIM(item.wim);
        s.setTBR(0x23a0);
        s.setY(0x12345678);
        s.setPC(item.pc);
        s.setNPC(item.npc);
        for (int step = 0; step <= item.steps; ++step) {
            std::cout << "TRACE {\"case\":\"" << item.name << "\",\"step\":" << step
                      << ",\"pc\":" << s.pc() << ",\"npc\":" << s.npc()
                      << ",\"psr\":" << s.psr() << ",\"wim\":" << s.wim()
                      << ",\"tbr\":" << s.tbr() << ",\"y\":" << s.y() << ",\"regs\":[";
            for (size_t r = 0; r < 32; ++r) {
                if (r) std::cout << ',';
                std::cout << s.readRegister(r);
            }
            std::cout << "]}\n";
            if (step < item.steps && !vm.stepCPU(0)) return 1;
        }
    }
    return 0;
}
