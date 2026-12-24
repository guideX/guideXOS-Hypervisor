cmake_minimum_required(VERSION 3.20)
cmake_minimum_required(VERSION 3.15)
project(IA64Emulator VERSION 1.0 LANGUAGES CXX)

# Require C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Windows-only project
if(NOT WIN32)
    message(FATAL_ERROR "This project is Windows-only")
endif()

# Workaround for MSVC xloctime EINVAL bug
if(MSVC)
    add_compile_definitions(_CRT_DECLARE_NONSTDC_NAMES=1)
    add_compile_definitions(_CRT_NONSTDC_NO_WARNINGS=1)
    # Force include errno.h before any other headers
    add_compile_options(/FIerrno.h)
endif()

# Set output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# Include directories
include_directories(${CMAKE_SOURCE_DIR}/include)

# Source files
set(CORE_SOURCES
    src/core/cpu.cpp
    src/core/cpu_core.cpp
    src/core/ia64_address_translation.cpp
)

set(ISA_SOURCES
    src/isa/IA64ISAPlugin.cpp
    src/isa/ISAPluginRegistry.cpp
    src/isa/ExampleISAPlugin.cpp
)

set(DECODER_SOURCES
    src/decoder/decoder.cpp
    src/decoder/atype_decoder.cpp
    src/decoder/itype_decoder.cpp
    src/decoder/mtype_decoder.cpp
    src/decoder/btype_decoder.cpp
    src/decoder/ftype_decoder.cpp
    src/decoder/lx_decoder.cpp
    src/decoder/xtype_decoder.cpp
    src/decoder/riscv_decoder.cpp
)

set(MEMORY_SOURCES
    src/memory/memory.cpp
    src/mmu/mmu.cpp
)

set(LOADER_SOURCES
    src/loader/loader.cpp
    src/loader/bootstrap.cpp
    src/loader/dynamic_linker.cpp
    src/loader/crt0.cpp
    src/loader/KernelValidator.cpp
    src/loader/TestKernelHandler.cpp
)

set(ABI_SOURCES
    src/abi/abi.cpp
)

set(LIBC_SOURCES
    src/libc/libc_bridge.cpp
)

set(IO_SOURCES
    src/io/Console.cpp
    src/io/ConsoleOutputBuffer.cpp
    src/io/Timer.cpp
    src/io/InterruptController.cpp
    src/io/FramebufferDevice.cpp
    src/io/ProcessorInterruptBlock.cpp
)

set(VM_SOURCES
    src/vm/VirtualMachine.cpp
    src/vm/CPUContext.cpp
    src/vm/VMManager.cpp
    src/vm/IA64SalFirmware.cpp
    src/vm/IA64AcpiFirmware.cpp
    src/vm/VMBootStateMachine.cpp
    src/vm/SimpleCPUScheduler.cpp
    src/vm/BootTraceSystem.cpp
    src/vm/KernelPanic.cpp
    src/vm/VMSnapshotManager.cpp
    src/vm/VMCheckpoint.cpp
)

set(STORAGE_SOURCES
    src/storage/RawDiskDevice.cpp
    src/storage/VirtualBlockDevice.cpp
    src/storage/FilesystemMount.cpp
    src/storage/SimpleReadOnlyFS.cpp
    src/storage/PathResolver.cpp
    src/storage/VirtualDiskManager.cpp
    src/storage/InitramfsDevice.cpp
    src/storage/ISO9660Parser.cpp
    src/storage/FATParser.cpp
    src/storage/PEParser.cpp
)

set(SYSCALL_SOURCES
    src/syscall/SyscallDispatcher.cpp
)

set(PROFILER_SOURCES
    src/profiler/Profiler.cpp
)

set(FUZZER_SOURCES
    src/fuzzer/Fuzzer.cpp
)

set(API_SOURCES
    src/api/RestAPIServer.cpp
    src/api/VMControlAPIHandler.cpp
)

set(WEBUI_SOURCES
    src/webui/WebUIServer.cpp
)

set(ALL_SOURCES
    ${CORE_SOURCES}
    ${ISA_SOURCES}
    ${DECODER_SOURCES}
    ${MEMORY_SOURCES}
    ${LOADER_SOURCES}
    ${ABI_SOURCES}
    ${LIBC_SOURCES}
    ${IO_SOURCES}
    ${VM_SOURCES}
    ${STORAGE_SOURCES}
    ${SYSCALL_SOURCES}
    ${PROFILER_SOURCES}
    ${FUZZER_SOURCES}
    ${API_SOURCES}
    ${WEBUI_SOURCES}
)

# Header files (for IDE organization)
set(HEADERS
    include/cpu_state.h
    include/IA64AddressTranslation.h
    include/cpu.h
    include/decoder.h
    include/memory.h
    include/loader.h
    include/bootstrap.h
    include/abi.h
    include/libc_bridge.h
    include/dynamic_linker.h
    include/crt0.h
    include/logger.h
    include/KernelValidator.h
    include/IDecoder.h
    include/ICPU.h
    include/IMemory.h
    include/IISA.h
    include/IA64ISAPlugin.h
    include/IA64EfiHandoffLayout.h
    include/IA64SalFirmware.h
    include/IA64AcpiFirmware.h
    include/ISAPluginRegistry.h
    include/ExampleISAPlugin.h
    include/riscv_decoder.h
    include/SyscallDispatcher.h
    include/CPUContext.h
    include/IVirtualMachine.h
    include/VirtualMachine.h
    include/VMCheckpoint.h
    include/VMConfiguration.h
    include/VMMetadata.h
    include/VMManager.h
    include/IStorageDevice.h
    include/RawDiskDevice.h
    include/VirtualBlockDevice.h
    include/IFilesystem.h
    include/FilesystemMount.h
    include/SimpleReadOnlyFS.h
    include/PathResolver.h
    include/VirtualDiskManager.h
    include/Watchpoint.h
    include/Console.h
    include/Timer.h
    include/InterruptController.h
    include/ProcessorInterruptBlock.h
    include/Profiler.h
    include/Fuzzer.h
    include/APITypes.h
    include/APIServer.h
    include/APISerializer.h
    include/RestAPIServer.h
    include/IPCAPIServer.h
    include/WebSocketServer.h
    include/WebUIServer.h
)

# Main executable
add_executable(ia64emu
    main.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(ia64emu PRIVATE ws2_32)
endif()

# Set warning level for MSVC
if(MSVC)
    target_compile_options(ia64emu PRIVATE /W4)
    # Disable specific warnings if needed
    # target_compile_options(ia64emu PRIVATE /wd4996)
else()
    target_compile_options(ia64emu PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Test executable
add_executable(ia64emu_tests
    tests/test_main.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(ia64emu_tests PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(ia64emu_tests PRIVATE /W4)
else()
    target_compile_options(ia64emu_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

# CPU execution test
add_executable(test_cpu_execution
    tests/test_cpu_execution.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_cpu_execution PRIVATE /W4)
else()
    target_compile_options(test_cpu_execution PRIVATE -Wall -Wextra -Wpedantic)
endif()

# MOV_IMM test
add_executable(test_mov_imm
    tests/test_mov_imm.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_mov_imm PRIVATE /W4)
else()
    target_compile_options(test_mov_imm PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Focused instruction execution regression tests
add_executable(test_new_instructions
    tests/test_new_instructions.cpp
    src/core/cpu.cpp
    src/core/ia64_address_translation.cpp
    ${DECODER_SOURCES}
    src/memory/memory.cpp
    src/mmu/mmu.cpp
    src/storage/ISO9660Parser.cpp
    src/storage/FATParser.cpp
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_new_instructions PRIVATE /W4)
else()
    target_compile_options(test_new_instructions PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Historical GNU-EFI descriptor ABI and generic ELILO-style placement tests
add_executable(test_efi_memory_map
    tests/test_efi_memory_map.cpp
)

if(MSVC)
    target_compile_options(test_efi_memory_map PRIVATE /W4)
else()
    target_compile_options(test_efi_memory_map PRIVATE -Wall -Wextra -Wpedantic)
endif()

# IA-64 SAL EFI table construction and independent validation tests
add_executable(test_ia64_sal
    tests/test_ia64_sal.cpp
    src/vm/IA64SalFirmware.cpp
)

if(MSVC)
    target_compile_options(test_ia64_sal PRIVATE /W4)
else()
    target_compile_options(test_ia64_sal PRIVATE -Wall -Wextra -Wpedantic)
endif()

# IA-64 ACPI table construction and independent validation tests
add_executable(test_ia64_acpi
    tests/test_ia64_acpi.cpp
    src/vm/IA64AcpiFirmware.cpp
)

if(MSVC)
    target_compile_options(test_ia64_acpi PRIVATE /W4)
else()
    target_compile_options(test_ia64_acpi PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Full-machine diagnostic checkpoint format and state round-trip tests
add_executable(test_vm_checkpoint
    tests/test_vm_checkpoint.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_vm_checkpoint PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_vm_checkpoint PRIVATE /W4)
else()
    target_compile_options(test_vm_checkpoint PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISC-V RV64I decoder smoke tests
add_executable(test_riscv_decoder
    tests/test_riscv_decoder.cpp
    src/decoder/riscv_decoder.cpp
)

if(MSVC)
    target_compile_options(test_riscv_decoder PRIVATE /W4)
else()
    target_compile_options(test_riscv_decoder PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISC-V guest-memory fetch/decode smoke harness
add_executable(test_riscv_fetch_decode
    tests/test_riscv_fetch_decode.cpp
    src/decoder/riscv_decoder.cpp
)

if(MSVC)
    target_compile_options(test_riscv_fetch_decode PRIVATE /W4)
else()
    target_compile_options(test_riscv_fetch_decode PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Watchpoint test
add_executable(test_watchpoint
    tests/test_watchpoint.cpp
    ${CORE_SOURCES}
    ${DECODER_SOURCES}
    ${MEMORY_SOURCES}
    ${LOADER_SOURCES}
    ${ABI_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_watchpoint PRIVATE /W4)
else()
    target_compile_options(test_watchpoint PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Debug harness executable
add_executable(debug_harness
    debug_harness.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(debug_harness PRIVATE /W4)
else()
    target_compile_options(debug_harness PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Bootstrap test
add_executable(test_bootstrap
    tests/test_bootstrap.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_bootstrap PRIVATE /W4)
else()
    target_compile_options(test_bootstrap PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ELF validation / loader regression test
add_executable(test_elf_validation
    tests/test_elf_validation.cpp
    ${LOADER_SOURCES}
    ${MEMORY_SOURCES}
    ${CORE_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_elf_validation PRIVATE /W4)
else()
    target_compile_options(test_elf_validation PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Syscall dispatcher test
add_executable(test_syscall_dispatcher
    tests/test_syscall_dispatcher.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_syscall_dispatcher PRIVATE /W4)
else()
    target_compile_options(test_syscall_dispatcher PRIVATE -Wall -Wextra -Wpedantic)
endif()

# IO Devices test
add_executable(test_io_devices
    tests/test_io_devices.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

target_compile_definitions(test_io_devices PRIVATE IA64EMU_IO_TEST_STANDALONE=1)

if(MSVC)
    target_compile_options(test_io_devices PRIVATE /W4)
else()
    target_compile_options(test_io_devices PRIVATE -Wall -Wextra -Wpedantic)
endif()

# IA-64 local interrupt-controller and interval-timer architectural sequences
add_executable(test_ia64_interrupt_controller
    tests/test_ia64_interrupt_controller.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ia64_interrupt_controller PRIVATE ws2_32)
endif()

# IA-64 Processor Interrupt Block address/data decode and IPI delivery tests
add_executable(test_ia64_processor_interrupt_block
    tests/test_ia64_processor_interrupt_block.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ia64_processor_interrupt_block PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ia64_processor_interrupt_block PRIVATE /W4)
else()
    target_compile_options(test_ia64_processor_interrupt_block PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_ia64_interrupt_controller PRIVATE /W4)
else()
    target_compile_options(test_ia64_interrupt_controller PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Debugger test
add_executable(test_debugger
    tests/test_debugger.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_debugger PRIVATE /W4)
else()
    target_compile_options(test_debugger PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ISA Plugin test
add_executable(test_isa_plugin
    tests/test_isa_plugin.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_isa_plugin PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_isa_plugin PRIVATE /W4)
else()
    target_compile_options(test_isa_plugin PRIVATE -Wall -Wextra -Wpedantic)
endif()

# VMManager test
add_executable(test_vmmanager
    tests/test_vmmanager.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_vmmanager PRIVATE /W4)
else()
    target_compile_options(test_vmmanager PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Reproducible IA-64 ISO boot matrix runner
add_executable(ia64_iso_matrix
    tools/ia64_iso_matrix.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(ia64_iso_matrix PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(ia64_iso_matrix PRIVATE /W4)
else()
    target_compile_options(ia64_iso_matrix PRIVATE -Wall -Wextra -Wpedantic)
endif()


if(MSVC)
    target_compile_options(test_debugger PRIVATE /W4)
else()
    target_compile_options(test_debugger PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Profiler test
add_executable(test_profiler
    tests/test_profiler.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_profiler PRIVATE /W4)
else()
    target_compile_options(test_profiler PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Fuzzer test
add_executable(test_fuzzer
    tests/test_fuzzer.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_fuzzer PRIVATE /W4)
else()
    target_compile_options(test_fuzzer PRIVATE -Wall -Wextra -Wpedantic)
endif()

# VM Isolation test
add_executable(test_vm_isolation
    tests/test_vm_isolation.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(test_vm_isolation PRIVATE /W4)
else()
    target_compile_options(test_vm_isolation PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Web UI Example
add_executable(webui_example
    examples/webui_example.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(webui_example PRIVATE /W4)
else()
    target_compile_options(webui_example PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Virtual Disk Example
add_executable(virtual_disk_example
    examples/virtual_disk_example.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(virtual_disk_example PRIVATE /W4)
else()
    target_compile_options(virtual_disk_example PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Virtual Devices Example
add_executable(virtual_devices_example
    examples/virtual_devices_example.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(virtual_devices_example PRIVATE /W4)
else()
    target_compile_options(virtual_devices_example PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Boot Trace Example
add_executable(boot_trace_example
    examples/boot_trace_example.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(boot_trace_example PRIVATE /W4)
else()
    target_compile_options(boot_trace_example PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Kernel Validation Example
add_executable(kernel_validation_example
    examples/kernel_validation_example.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(MSVC)
    target_compile_options(kernel_validation_example PRIVATE /W4)
else()
    target_compile_options(kernel_validation_example PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Copy web files to build directory
add_custom_target(copy_web_files ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/web
        ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/web
    COMMENT "Copying web UI files to build directory"
)

add_dependencies(webui_example copy_web_files)


# Enable testing
enable_testing()
add_test(NAME BasicTests COMMAND ia64emu_tests)
add_test(NAME NewInstructionTests COMMAND test_new_instructions)
add_test(NAME EfiMemoryMapTests COMMAND test_efi_memory_map)
add_test(NAME IA64SalTests COMMAND test_ia64_sal)
add_test(NAME VMCheckpointTests COMMAND test_vm_checkpoint)
add_test(NAME SyscallTests COMMAND test_syscall_dispatcher)
add_test(NAME DebuggerTests COMMAND test_debugger)
add_test(NAME ProfilerTests COMMAND test_profiler)
add_test(NAME FuzzerTests COMMAND test_fuzzer)
add_test(NAME VMIsolationTests COMMAND test_vm_isolation)
add_test(NAME RiscVDecoderSmokeTest COMMAND test_riscv_decoder)
add_test(NAME ELFValidationTests COMMAND test_elf_validation)
add_test(NAME AArch64FoundationTests COMMAND test_aarch64_foundation)
add_test(NAME AArch64MemoryBranchTests COMMAND test_aarch64_memory_branch)
add_test(NAME AArch64PcStackTests COMMAND test_aarch64_pc_stack)
add_test(NAME AArch64CompilerStackTests COMMAND test_aarch64_compiler_stack)
add_test(NAME AArch64ExceptionLevelTests COMMAND test_aarch64_exception_levels)
add_test(NAME AArch64MMUTests COMMAND test_aarch64_mmu)
add_test(NAME AArch64TLBTests COMMAND test_aarch64_tlb)
add_test(NAME AArch64SnapshotTests COMMAND test_aarch64_snapshot)
add_test(NAME AArch64DeviceSnapshotTests COMMAND test_aarch64_device_snapshot)
add_test(NAME AArch64PL011Tests COMMAND test_aarch64_pl011)
add_test(NAME AArch64GenericTimerTests COMMAND test_aarch64_generic_timer)
add_test(NAME AArch64GICv3Tests COMMAND test_aarch64_gicv3)
add_test(NAME AArch64PlatformTests COMMAND test_aarch64_platform)
add_test(NAME AArch64LinuxBootTests COMMAND test_aarch64_linux_boot)
add_test(NAME AArch64CpuIdentificationTests COMMAND test_aarch64_cpu_identification)
add_test(NAME AArch64VariableShiftTests COMMAND test_aarch64_variable_shift)
add_test(NAME AArch64AddSubShiftedTests COMMAND test_aarch64_add_sub_shifted)
add_test(NAME AArch64MoveWideTests COMMAND test_aarch64_move_wide)
add_test(NAME AArch64MultiplyThreeSourceTests COMMAND test_aarch64_multiply_three_source)
add_test(NAME AArch64ConditionalSelectTests COMMAND test_aarch64_conditional_select)
add_test(NAME AArch64BranchRegisterTests COMMAND test_aarch64_branch_register)
add_test(NAME AArch64CacheMaintenanceTests COMMAND test_aarch64_cache_maintenance)
add_test(NAME AArch64SctlrProfileTests COMMAND test_aarch64_sctlr_profile)
add_test(NAME AArch64CpacrProfileTests COMMAND test_aarch64_cpacr_profile)
add_test(NAME AArch64UndefinedFeatureTests COMMAND test_aarch64_undefined_features)
add_test(NAME AArch64DebugRegisterAccessTests COMMAND test_aarch64_debug_registers)
add_test(NAME AArch64InstructionBreakpointTests COMMAND test_aarch64_instruction_breakpoints)
add_test(NAME AArch64DataWatchpointTests COMMAND test_aarch64_data_watchpoints)
add_test(NAME AArch64DebugStateFoundationTests COMMAND test_aarch64_debug_state)
add_test(NAME AArch64LinkedContextDebugTests COMMAND test_aarch64_linked_context_debug)
set_tests_properties(AArch64DeviceSnapshotTests PROPERTIES TIMEOUT 60)
set_tests_properties(AArch64GenericTimerTests PROPERTIES TIMEOUT 120)
set_tests_properties(AArch64GICv3Tests PROPERTIES TIMEOUT 120)
set_tests_properties(AArch64PlatformTests PROPERTIES TIMEOUT 120)
set_tests_properties(AArch64LinuxBootTests PROPERTIES TIMEOUT 120)
set_tests_properties(AArch64BranchRegisterTests PROPERTIES TIMEOUT 120)
set_tests_properties(AArch64LinkedContextDebugTests PROPERTIES TIMEOUT 120)

# Installation rules (optional)
install(TARGETS ia64emu DESTINATION bin)
install(TARGETS ia64emu_tests DESTINATION bin)

# Print configuration summary
message(STATUS "")
message(STATUS "IA-64 Emulator Configuration:")
message(STATUS "  C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "  Build Type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "")

# RISC-V CPU implementation
set(RISCV_CPU_SOURCES
    src/riscv/riscv_cpu.cpp
)

# Add RISC-V test for minimal execution harness
add_executable(test_riscv_minimal_execution
    
    src/decoder/riscv_decoder.cpp
)

if(MSVC)
else()
endif()

# Add to the test suite

# ---------------------------------------------------------------------------
# AArch64 Phase AARCH64-1 foundation backend.
# Isolated sources under src/aarch64 + include/aarch64; no IA-64 target is
# modified. The test links the shared ALL_SOURCES set (same pattern as
# test_isa_plugin) so the real ISAPluginRegistry and the IA-64 compatibility
# gate are exercised with no stubs or fakes.
# ---------------------------------------------------------------------------
set(AARCH64_SOURCES
    src/aarch64/AArch64Cpu.cpp
    src/aarch64/AArch64ISAPlugin.cpp
    src/aarch64/AArch64MMU.cpp
    src/aarch64/AArch64TLB.cpp
)

add_executable(test_aarch64_foundation
    tests/test_aarch64_foundation.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_foundation PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_foundation PRIVATE /W4)
else()
    target_compile_options(test_aarch64_foundation PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# AArch64 Phase AARCH64-2 memory/branch backend tests.
# Same isolated sources and link pattern as test_aarch64_foundation; the new
# suite covers LDR/STR, CBZ/CBNZ, ADDS/SUBS/CMP, B.cond and the integrated
# memory-backed loop programs through the production fetch/decode/execute
# path. No IA-64 target is modified.
# ---------------------------------------------------------------------------
add_executable(test_aarch64_memory_branch
    tests/test_aarch64_memory_branch.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_memory_branch PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_memory_branch PRIVATE /W4)
else()
    target_compile_options(test_aarch64_memory_branch PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# AArch64 Phase AARCH64-3 PC-relative/stack backend tests.
# Same isolated sources and link pattern as the earlier AArch64 suites; the
# suite covers ADR/ADRP, LDR literal, full-width MOVZ/MOVK synthesis, nested
# BL/RET programs with guest-stack frames, plugin integration and v1
# serialization compatibility through the production fetch/decode/execute
# path. No IA-64 target is modified.
# ---------------------------------------------------------------------------
add_executable(test_aarch64_pc_stack
    tests/test_aarch64_pc_stack.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_pc_stack PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_pc_stack PRIVATE /W4)
else()
    target_compile_options(test_aarch64_pc_stack PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# AArch64 Phase AARCH64-4 compiler-style stack / addressing / logic / select
# tests. Same isolated sources and link pattern as the earlier AArch64 suites;
# covers STP/LDP, LDUR/STUR, LDR/STR pre/post-index, logical immediates,
# CSEL/CSINC and three integrated programs.
# ---------------------------------------------------------------------------
add_executable(test_aarch64_compiler_stack
    tests/test_aarch64_compiler_stack.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_compiler_stack PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_compiler_stack PRIVATE /W4)
else()
    target_compile_options(test_aarch64_compiler_stack PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# AArch64 Phase AARCH64-5 EL0/EL1 exception-level and system-register tests.
# Exercises the production CPU/plugin path, guest vectors, banked stacks,
# exception returns and versioned architectural-state serialization.
# ---------------------------------------------------------------------------
add_executable(test_aarch64_exception_levels
    tests/test_aarch64_exception_levels.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_exception_levels PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_exception_levels PRIVATE /W4)
else()
    target_compile_options(test_aarch64_exception_levels PRIVATE -Wall -Wextra -Wpedantic)
endif()

# AARCH64-6: bounded Stage-1 MMU table walking, permissions and production CPU
# translation/fault integration. Uses the same CPU and ISA plugin as the guest.
add_executable(test_aarch64_mmu
    tests/test_aarch64_mmu.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-23: SCTLR_EL1 fixed RES1 fields, Linux MMU-off initialization,
# context-synchronized readback, and atomic rejection of unsupported controls.
add_executable(test_aarch64_sctlr_profile
    tests/test_aarch64_sctlr_profile.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-24: CPACR_EL1 feature-dependent RES0 behavior for the selected
# no-FP/SIMD, no-SVE/SME, no-trace, no-S1POE CPU profile.
add_executable(test_aarch64_cpacr_profile
    tests/test_aarch64_cpacr_profile.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-24R1: precise absent-feature decode, guest UNDEFINED delivery,
# EL0/EL1 handler recovery, feature-ID readback, and CPU snapshot replay.
add_executable(test_aarch64_undefined_features
    tests/test_aarch64_undefined_features.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_cpacr_profile PRIVATE ws2_32)
    target_link_libraries(test_aarch64_undefined_features PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_cpacr_profile PRIVATE /W4)
    target_compile_options(test_aarch64_undefined_features PRIVATE /W4)
else()
    target_compile_options(test_aarch64_cpacr_profile PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_undefined_features PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32)
    target_link_libraries(test_aarch64_sctlr_profile PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_sctlr_profile PRIVATE /W4)
else()
    target_compile_options(test_aarch64_sctlr_profile PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32)
    target_link_libraries(test_aarch64_mmu PRIVATE ws2_32)
endif()

# AARCH64-7: bounded translation caching, ASID/global matching, and real
# guest SYS/TLBI execution through the production AArch64 CPU/plugin.
add_executable(test_aarch64_tlb
    tests/test_aarch64_tlb.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-8: production CPU-plus-physical-RAM snapshot envelope, bounded
# persistence, transactional restore, cold-TLB reconstruction, and replay.
add_executable(test_aarch64_debug_registers
    tests/test_aarch64_debug_registers.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)
add_executable(test_aarch64_data_watchpoints
    tests/test_aarch64_data_watchpoints.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_aarch64_data_watchpoints PRIVATE ws2_32 bcrypt psapi)
endif()
add_executable(test_aarch64_instruction_breakpoints
    tests/test_aarch64_instruction_breakpoints.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)
add_executable(test_aarch64_linked_context_debug
    tests/test_aarch64_linked_context_debug.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_aarch64_instruction_breakpoints PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_linked_context_debug PRIVATE ws2_32 bcrypt psapi)
endif()
if(WIN32)
    target_link_libraries(test_aarch64_debug_registers PRIVATE ws2_32 bcrypt psapi)
endif()
if(MSVC)
    target_compile_options(test_aarch64_debug_registers PRIVATE /W4)
else()
    target_compile_options(test_aarch64_debug_registers PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(test_aarch64_debug_state
    tests/test_aarch64_debug_state.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)
add_executable(test_aarch64_snapshot
    tests/test_aarch64_snapshot.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-9: bounded stateful-device lifecycle, owned interrupt-source state,
# version-2 complete snapshots and failure-atomic CPU/RAM/device restoration.
add_executable(test_aarch64_device_snapshot
    tests/test_aarch64_device_snapshot.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-10: production physical MMIO dispatch, PL011 r1p5 behavior,
# guest-visible UART programs, Device-memory translation, and replay.
add_executable(test_aarch64_pl011
    tests/test_aarch64_pl011.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-11: genuine system-register Generic Timer access, instruction-retired
# virtual time, level outputs, timer-aware snapshot replay, and PL011 coexistence.
add_executable(test_aarch64_generic_timer
    tests/test_aarch64_generic_timer.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-12: bounded GICv3 Distributor/Redistributor, architectural CPU
# interface registers, source routing, genuine CPU IRQ entry, and snapshots.
add_executable(test_aarch64_gicv3
    tests/test_aarch64_gicv3.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-13: production single-PE machine composition and version-17 FDT.
add_executable(test_aarch64_platform
    tests/test_aarch64_platform.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    src/aarch64/AArch64DeviceTree.cpp
    src/aarch64/AArch64LinuxImage.cpp
    src/aarch64/AArch64VirtualPlatform.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-14: ARM64 Linux Image header and placement qualification. The normal
# CTest run is artifact-independent; pass --frontier Image out-dir to run the
# optional provenance-pinned Linux instruction frontier through the same
# production platform.
add_executable(test_aarch64_linux_boot
    tests/test_aarch64_linux_boot.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    src/aarch64/AArch64DeviceTree.cpp
    src/aarch64/AArch64LinuxImage.cpp
    src/aarch64/AArch64VirtualPlatform.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-15: production CTR_EL0/cache-profile, privilege, coherency,
# exclusive-monitor, and cold snapshot-restore checks.
add_executable(test_aarch64_cpu_identification
    tests/test_aarch64_cpu_identification.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-16: architectural LSLV/LSRV/ASRV/RORV W/X forms, independent
# bit-level references, production ISA-plugin guest execution, and CPU/RAM
# snapshot replay without changing the CPU checkpoint schema.
add_executable(test_aarch64_variable_shift
    tests/test_aarch64_variable_shift.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-18: architectural ADD/ADDS/SUB/SUBS shifted-register W/X forms,
# independent result/NZCV references, aliases, and CPU/RAM snapshot replay.
add_executable(test_aarch64_add_sub_shifted
    tests/test_aarch64_add_sub_shifted.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-19: MOVN/MOVZ/MOVK width, halfword, register and checkpoint behavior.
add_executable(test_aarch64_move_wide
    tests/test_aarch64_move_wide.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-20: MADD/MSUB and MUL/MNEG W/X arithmetic, aliasing, state,
# integrated guest execution, CPU/RAM snapshot replay, and timer retirement.
add_executable(test_aarch64_multiply_three_source
    tests/test_aarch64_multiply_three_source.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    src/aarch64/AArch64DeviceTree.cpp
    src/aarch64/AArch64LinuxImage.cpp
    src/aarch64/AArch64VirtualPlatform.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-21: all CSEL/CSINC/CSINV/CSNEG W/X forms, complete independent
# condition matrix, aliases, architectural state, integrated guest and replay.
add_executable(test_aarch64_conditional_select
    tests/test_aarch64_conditional_select.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    src/aarch64/AArch64DeviceTree.cpp
    src/aarch64/AArch64LinuxImage.cpp
    src/aarch64/AArch64VirtualPlatform.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-22: exact BLR decoding, call semantics, target-fetch boundaries,
# EL0/EL1 execution, guest call/return, and checkpoint replay.
add_executable(test_aarch64_branch_register
    tests/test_aarch64_branch_register.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    src/aarch64/AArch64DeviceTree.cpp
    src/aarch64/AArch64LinuxImage.cpp
    src/aarch64/AArch64VirtualPlatform.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

# AARCH64-17: exact DC IVAC decoding, cacheless EL1 no-op behavior, EL0
# Undefined exception, MMU bypass, and production guest snapshot replay.
add_executable(test_aarch64_cache_maintenance
    tests/test_aarch64_cache_maintenance.cpp
    src/aarch64/AArch64ExecutionSnapshot.cpp
    src/aarch64/AArch64DeviceState.cpp
    src/aarch64/AArch64DeviceSnapshot.cpp
    src/aarch64/AArch64PhysicalBus.cpp
    src/aarch64/AArch64PL011.cpp
    src/aarch64/AArch64GenericTimer.cpp
    src/aarch64/AArch64GICv3.cpp
    src/aarch64/AArch64DeviceTree.cpp
    src/aarch64/AArch64LinuxImage.cpp
    src/aarch64/AArch64VirtualPlatform.cpp
    ${AARCH64_SOURCES}
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_aarch64_debug_state PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_snapshot PRIVATE ws2_32)
    target_link_libraries(test_aarch64_device_snapshot PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_pl011 PRIVATE ws2_32 bcrypt)
    target_link_libraries(test_aarch64_generic_timer PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_gicv3 PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_platform PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_linux_boot PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_cpu_identification PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_variable_shift PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_add_sub_shifted PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_move_wide PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_multiply_three_source PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_conditional_select PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_branch_register PRIVATE ws2_32 bcrypt psapi)
    target_link_libraries(test_aarch64_cache_maintenance PRIVATE ws2_32 bcrypt psapi)
endif()

if(WIN32)
    target_link_libraries(test_aarch64_tlb PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_aarch64_tlb PRIVATE /W4)
else()
    target_compile_options(test_aarch64_tlb PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_aarch64_debug_state PRIVATE /W4)
    target_compile_options(test_aarch64_snapshot PRIVATE /W4)
    target_compile_options(test_aarch64_device_snapshot PRIVATE /W4)
    target_compile_options(test_aarch64_pl011 PRIVATE /W4)
    target_compile_options(test_aarch64_generic_timer PRIVATE /W4)
    target_compile_options(test_aarch64_gicv3 PRIVATE /W4)
    target_compile_options(test_aarch64_platform PRIVATE /W4)
    target_compile_options(test_aarch64_linux_boot PRIVATE /W4)
    target_compile_options(test_aarch64_cpu_identification PRIVATE /W4)
    target_compile_options(test_aarch64_variable_shift PRIVATE /W4)
    target_compile_options(test_aarch64_add_sub_shifted PRIVATE /W4)
    target_compile_options(test_aarch64_move_wide PRIVATE /W4)
    target_compile_options(test_aarch64_multiply_three_source PRIVATE /W4)
    target_compile_options(test_aarch64_conditional_select PRIVATE /W4)
    target_compile_options(test_aarch64_branch_register PRIVATE /W4)
    target_compile_options(test_aarch64_cache_maintenance PRIVATE /W4)
    target_compile_options(test_aarch64_cpacr_profile PRIVATE /W4)
else()
    target_compile_options(test_aarch64_debug_state PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_snapshot PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_device_snapshot PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_pl011 PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_generic_timer PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_gicv3 PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_platform PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_linux_boot PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_cpu_identification PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_variable_shift PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_add_sub_shifted PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_move_wide PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_multiply_three_source PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_conditional_select PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_branch_register PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_cache_maintenance PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_aarch64_cpacr_profile PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_aarch64_mmu PRIVATE /W4)
else()
    target_compile_options(test_aarch64_mmu PRIVATE -Wall -Wextra -Wpedantic)
endif()
