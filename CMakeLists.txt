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
      src/mips64/Mips64Cpu.cpp
      src/mips64/MaltaBootstrapBoard.cpp
      src/mips64/Mips64Gt64120.cpp
      src/mips64/Mips64ElfLoader.cpp
      src/mips64/Mips64MaltaProm.cpp
      src/isa/Mips64ISAPlugin.cpp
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
    src/memory/PhysicalAddressMap.cpp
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
    src/io/Ns16550Uart.cpp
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
    src/vm/Mips64FullSnapshot.cpp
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
    include/PhysicalAddressMap.h
    include/Ns16550Uart.h
    include/Mips64MaltaBootstrap.h
    include/mips64/Mips64ElfLoader.h
    include/mips64/Mips64MaltaProm.h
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
    src/memory/PhysicalAddressMap.cpp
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

# ============================================================================
# MIPS64 Release 2 CPU foundation (Phase MIPS64-1)
#
# The MIPS64 core and plugin are intentionally self-contained: the focused
# test targets below link only the MIPS64 sources plus the repository memory
# abstraction. Existing IA-64 targets are untouched.
# ============================================================================
set(MIPS64_CORE_SOURCES
    src/mips64/Mips64Cpu.cpp
    # The CPU's LLD/SCD execution path depends on the VM-owned physical
    # reservation monitor even in CPU-focused tests with sparse guest memory.
    src/memory/PhysicalAddressMap.cpp
)

set(MIPS64_PLUGIN_SOURCES
    src/isa/Mips64ISAPlugin.cpp
    src/isa/ISAPluginRegistry.cpp
)

set(MIPS64_MEMORY_SOURCES
    src/memory/memory.cpp
    src/mmu/mmu.cpp
)

# MIPS64 CPU core tests: reset, registers, arithmetic, shifts, branches,
# delay slots, linkage, endianness fetch, snapshots.
add_executable(test_mips64_cpu
    tests/test_mips64_cpu.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_cpu PRIVATE /W4)
else()
    target_compile_options(test_mips64_cpu PRIVATE -Wall -Wextra -Wpedantic)
endif()

# MIPS64 execution tests: demo program, load/store extension, alignment and
# memory failures, unsupported/reserved handling, delay-slot violations.
add_executable(test_mips64_execution
    tests/test_mips64_execution.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_execution PRIVATE /W4)
else()
    target_compile_options(test_mips64_execution PRIVATE -Wall -Wextra -Wpedantic)
endif()

# MIPS64 plugin tests: registration, real stepping, decode/execute split,
# state management, serialization, capabilities.
# NOTE: links ISAPluginRegistry.cpp for genuine "MIPS64" registration
# coverage; the test TU provides test-local stubs for the IA-64 factory
# symbols so this target stays independent of the full IA-64 object chain.
add_executable(test_mips64_plugin
    tests/test_mips64_plugin.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_PLUGIN_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_plugin PRIVATE /W4)
else()
    target_compile_options(test_mips64_plugin PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME Mips64CpuTests COMMAND test_mips64_cpu)
add_test(NAME Mips64ExecutionTests COMMAND test_mips64_execution)
add_test(NAME Mips64PluginTests COMMAND test_mips64_plugin)

# MIPS64-2 tests: CP0/exception entry/return, trapping arithmetic, HI/LO
# multiply/divide, extended branches, both byte orders, serialization and
# a real encoded exception-handler demo. Self-contained (sparse test
# memory); existing IA-64 targets are untouched.
add_executable(test_mips64_cp0_exceptions
    tests/test_mips64_cp0_exceptions.cpp
    ${MIPS64_CORE_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_cp0_exceptions PRIVATE /W4)
else()
    target_compile_options(test_mips64_cp0_exceptions PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME Mips64Cp0ExceptionTests COMMAND test_mips64_cp0_exceptions)

# MIPS64-3 tests: bounded TLB + CP0 TLB management + genuine virtual memory
# translation + privilege enforcement. All MIPS64 test targets share the
# test-only MMU setup helpers (tests/support, never production code).
target_include_directories(test_mips64_cpu PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
target_include_directories(test_mips64_execution PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
target_include_directories(test_mips64_plugin PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
target_include_directories(test_mips64_cp0_exceptions PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)

# MIPS64-3 TLB tests: entry management, probe/ASID/global/even-odd,
# Wired/Random, PageMask support, invalid-index handling, decode rules,
# isolation, snapshots (TLB state) and invalid-restore rollback.
add_executable(test_mips64_tlb
    tests/test_mips64_tlb.cpp
    ${MIPS64_CORE_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_tlb PRIVATE /W4)
else()
    target_compile_options(test_mips64_tlb PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_include_directories(test_mips64_tlb PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
add_test(NAME Mips64TlbTests COMMAND test_mips64_tlb)

# MIPS64-3 MMU tests: translation pipeline, direct-mapped segments, physical
# bounds rejection, refill/Invalid/Modified routing and vectors, delay-slot
# faults, ERET retry, genuine guest refill/Modified handler demos, snapshot
# restore around TLB exceptions, endianness through translation.
add_executable(test_mips64_mmu
    tests/test_mips64_mmu.cpp
    ${MIPS64_CORE_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_mmu PRIVATE /W4)
else()
    target_compile_options(test_mips64_mmu PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_include_directories(test_mips64_mmu PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
add_test(NAME Mips64MmuTests COMMAND test_mips64_mmu)

# MIPS64-3 privilege tests: KSU/EXL/ERL effective privilege, segment access
# control, privileged-instruction rejection, UX/SX/KX handling, extended
# region rejection without truncation.
add_executable(test_mips64_privilege
    tests/test_mips64_privilege.cpp
    ${MIPS64_CORE_SOURCES}
)

if(MSVC)
    target_compile_options(test_mips64_privilege PRIVATE /W4)
else()
    target_compile_options(test_mips64_privilege PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_include_directories(test_mips64_privilege PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
add_test(NAME Mips64PrivilegeTests COMMAND test_mips64_privilege)

# MIPS64-4R1 interrupt qualification uses genuine encoded guest instructions
# and the production Mips64Cpu step/decode/execute implementation.
add_executable(test_mips64_interrupts
    tests/test_mips64_interrupts.cpp
    ${MIPS64_CORE_SOURCES}
)
target_include_directories(test_mips64_interrupts PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(MSVC)
    target_compile_options(test_mips64_interrupts PRIVATE /W4)
else()
    target_compile_options(test_mips64_interrupts PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64InterruptTests COMMAND test_mips64_interrupts)

# Snapshot format/version qualification for interrupt, timer, exception and
# in-flight delay-slot state.
add_executable(test_mips64_serialization
    tests/test_mips64_serialization.cpp
    ${MIPS64_CORE_SOURCES}
)
target_include_directories(test_mips64_serialization PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(MSVC)
    target_compile_options(test_mips64_serialization PRIVATE /W4)
else()
    target_compile_options(test_mips64_serialization PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64SerializationTests COMMAND test_mips64_serialization)

# MIPS64-15 linked loads and atomic conditional stores. This target exercises
# the production CPU and physical-memory reservation monitor together.
add_executable(test_mips64_lld_scd
    tests/test_mips64_lld_scd.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)
if(MSVC)
    target_compile_options(test_mips64_lld_scd PRIVATE /W4)
else()
    target_compile_options(test_mips64_lld_scd PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64LldScdTests COMMAND test_mips64_lld_scd)

# MIPS64-18 four-byte LL/SC word operations, including their distinction from
# COP2 loads and the authenticated Linux frontier encoding.
add_executable(test_mips64_ll_sc_word
    tests/test_mips64_ll_sc_word.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)
if(MSVC)
    target_compile_options(test_mips64_ll_sc_word PRIVATE /W4)
else()
    target_compile_options(test_mips64_ll_sc_word PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64LlScWordTests COMMAND test_mips64_ll_sc_word)

# CPU v6 and physical reservation-generation validation/replay for active LL.
add_executable(test_mips64_word_reservation_snapshot
    tests/test_mips64_word_reservation_snapshot.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)
if(MSVC)
    target_compile_options(test_mips64_word_reservation_snapshot PRIVATE /W4)
else()
    target_compile_options(test_mips64_word_reservation_snapshot PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64WordReservationSnapshotTests COMMAND test_mips64_word_reservation_snapshot)

# MIPS64-16 conditional Trap (TNE), including precise exception entry,
# delay-slot attribution, both fetch endiannesses and production-VM replay.
add_executable(test_mips64_tne
    tests/test_mips64_tne.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_tne PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_tne PRIVATE /W4)
else()
    target_compile_options(test_mips64_tne PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64TneTests COMMAND test_mips64_tne)

# Link a real MIPS64 VM test to the same production implementation units as
# ia64emu. This verifies registry auto-registration in the production-linked
# path, scheduler stepping, panic handling and guest timer-handler execution.
add_executable(test_mips64_vm_integration
    tests/test_mips64_vm_integration.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_vm_integration PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_vm_integration PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_vm_integration PRIVATE /W4)
else()
    target_compile_options(test_mips64_vm_integration PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64VmIntegrationTests COMMAND test_mips64_vm_integration)

# MIPS64-5 extended address qualification: region decoding, high VPN TLB
# behavior, XKPHYS with bounded sparse memory, UX=0 compatibility addressing,
# XTLB vectors, and production VM scheduler demonstrations.
foreach(test_name IN ITEMS extended_addresses xkphys address_modes)
    add_executable(test_mips64_${test_name}
        tests/test_mips64_${test_name}.cpp
        ${MIPS64_CORE_SOURCES}
    )
    target_include_directories(test_mips64_${test_name} PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
    if(MSVC)
        target_compile_options(test_mips64_${test_name} PRIVATE /W4)
    else()
        target_compile_options(test_mips64_${test_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
add_test(NAME Mips64ExtendedAddressTests COMMAND test_mips64_extended_addresses)
add_test(NAME Mips64XkphysTests COMMAND test_mips64_xkphys)
add_test(NAME Mips64AddressModeTests COMMAND test_mips64_address_modes)

add_executable(test_mips64_extended_vm
    tests/test_mips64_extended_vm.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_extended_vm PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_extended_vm PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_extended_vm PRIVATE /W4)
else()
    target_compile_options(test_mips64_extended_vm PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64ExtendedVmTests COMMAND test_mips64_extended_vm)

# MIPS64-6 physical bus, minimal 16550 UART, synthetic ROM and genuine
# production-VM guest console demonstrations.
add_executable(test_mips64_physical_bus
    tests/test_mips64_physical_bus.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)
target_include_directories(test_mips64_physical_bus PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(MSVC)
    target_compile_options(test_mips64_physical_bus PRIVATE /W4)
else()
    target_compile_options(test_mips64_physical_bus PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64PhysicalBusTests COMMAND test_mips64_physical_bus)

add_executable(test_mips64_uart
    tests/test_mips64_uart.cpp
    src/memory/PhysicalAddressMap.cpp
    src/io/Ns16550Uart.cpp
)
if(MSVC)
    target_compile_options(test_mips64_uart PRIVATE /W4)
else()
    target_compile_options(test_mips64_uart PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64UartTests COMMAND test_mips64_uart)

add_executable(test_mips64_uart_line_status
    tests/test_mips64_uart_line_status.cpp
    src/memory/PhysicalAddressMap.cpp
    src/io/Ns16550Uart.cpp
)
if(MSVC)
    target_compile_options(test_mips64_uart_line_status PRIVATE /W4)
else()
    target_compile_options(test_mips64_uart_line_status PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64UartLineStatusTests COMMAND test_mips64_uart_line_status)

add_executable(test_mips64_uart_timeout
    tests/test_mips64_uart_timeout.cpp
    src/memory/PhysicalAddressMap.cpp
    src/io/Ns16550Uart.cpp
)
if(MSVC)
    target_compile_options(test_mips64_uart_timeout PRIVATE /W4)
else()
    target_compile_options(test_mips64_uart_timeout PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64UartTimeoutTests COMMAND test_mips64_uart_timeout)

add_executable(test_mips64_platform_bootstrap
    tests/test_mips64_platform_bootstrap.cpp
    ${MIPS64_CORE_SOURCES}
    ${MIPS64_MEMORY_SOURCES}
)
target_include_directories(test_mips64_platform_bootstrap PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(MSVC)
    target_compile_options(test_mips64_platform_bootstrap PRIVATE /W4)
else()
    target_compile_options(test_mips64_platform_bootstrap PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64PlatformBootstrapTests COMMAND test_mips64_platform_bootstrap)

add_executable(test_mips64_console_guest
    tests/test_mips64_console_guest.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_console_guest PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_console_guest PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_console_guest PRIVATE /W4)
else()
    target_compile_options(test_mips64_console_guest PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64ConsoleGuestTests COMMAND test_mips64_console_guest)

# MIPS64-7 opt-in Malta board, FPGA, reset, and guest cold-boot acceptance.
add_executable(test_mips64_malta
    tests/test_mips64_malta.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_malta PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_malta PRIVATE /W4)
else()
    target_compile_options(test_mips64_malta PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64MaltaMapTests COMMAND test_mips64_malta map)
add_test(NAME Mips64MaltaFpgaTests COMMAND test_mips64_malta fpga)
add_test(NAME Mips64MaltaResetTests COMMAND test_mips64_malta reset)
add_test(NAME Mips64MaltaBootTests COMMAND test_mips64_malta boot)
add_test(NAME Mips64MaltaOwnershipTests COMMAND test_mips64_malta ownership)
add_test(NAME Mips64SnapshotFormatTests COMMAND test_mips64_malta snapshot_format)
add_test(NAME Mips64SnapshotMemoryTests COMMAND test_mips64_malta snapshot_memory)
add_test(NAME Mips64SnapshotDevicesTests COMMAND test_mips64_malta snapshot_devices)
add_test(NAME Mips64SnapshotRestoreTests COMMAND test_mips64_malta snapshot_restore)
add_test(NAME Mips64SnapshotVmTests COMMAND test_mips64_malta snapshot_vm)
add_test(NAME Mips64SnapshotCompatibilityTests COMMAND test_mips64_malta snapshot_compat)
add_test(NAME Mips64SnapshotReservationTests COMMAND test_mips64_malta snapshot_reservation)

# Malta reset-alias register and optional bounded OpenWrt continuation diagnostic.
add_executable(test_mips64_malta_revision
    tests/test_mips64_malta_revision.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_malta_revision PRIVATE ws2_32 advapi32)
endif()
if(MSVC)
    target_compile_options(test_mips64_malta_revision PRIVATE /W4)
else()
    target_compile_options(test_mips64_malta_revision PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64MaltaRevisionTests COMMAND test_mips64_malta_revision)

add_executable(test_mips64_gt64120 tests/test_mips64_gt64120.cpp ${ALL_SOURCES})
target_link_libraries(test_mips64_gt64120 PRIVATE ws2_32 advapi32)
add_test(NAME Mips64Gt64120Tests COMMAND test_mips64_gt64120)

# MIPS64-12 static ELF validation, Malta PROM handoff, production guest boot,
# and deterministic snapshot/replay from before and after the ELF entry.
add_executable(test_mips64_elf_handoff
    tests/test_mips64_elf_handoff.cpp
    ${ALL_SOURCES}
)
target_compile_definitions(test_mips64_elf_handoff PRIVATE
    MIPS64_ELF_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/mips64_elf"
)
if(WIN32)
    target_link_libraries(test_mips64_elf_handoff PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_elf_handoff PRIVATE /W4)
else()
    target_compile_options(test_mips64_elf_handoff PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64ElfHandoffTests COMMAND test_mips64_elf_handoff
    "${CMAKE_BINARY_DIR}/mips64-12-traces")

# MIPS64-13 architectural qualification for DSRL32: exact Release 2 decode,
# both-endian execution, shift regressions, and full-Malta snapshot replay.
add_executable(test_mips64_dsrl32
    tests/test_mips64_dsrl32.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dsrl32 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dsrl32 PRIVATE /W4)
else()
    target_compile_options(test_mips64_dsrl32 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64Dsrl32Tests COMMAND test_mips64_dsrl32)

# MIPS64-14 architectural qualification for SLTIU: signed immediate
# extension, full-width unsigned comparison, both endian modes and snapshots.
add_executable(test_mips64_sltiu
    tests/test_mips64_sltiu.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_sltiu PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_sltiu PRIVATE /W4)
else()
    target_compile_options(test_mips64_sltiu PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64SltiuTests COMMAND test_mips64_sltiu)

# MIPS64-27 architectural qualification for signed SLTI and authentic Linux continuation.
add_executable(test_mips64_slti
    tests/test_mips64_slti.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_slti PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_slti PRIVATE /W4)
else()
    target_compile_options(test_mips64_slti PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64SltiTests COMMAND test_mips64_slti)

# MIPS64-28 encoded CP0 PRId qualification and CPU identity consistency.
add_executable(test_mips64_prid
    tests/test_mips64_prid.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_prid PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_prid PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_prid PRIVATE /W4)
else()
    target_compile_options(test_mips64_prid PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64PridTests COMMAND test_mips64_prid)

# MIPS64-29 encoded CP0 Config0 qualification and CPU capability consistency.
add_executable(test_mips64_config0
    tests/test_mips64_config0.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_config0 PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_config0 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_config0 PRIVATE /W4)
else()
    target_compile_options(test_mips64_config0 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64Config0Tests COMMAND test_mips64_config0)

# MIPS64-36 encoded CP0 Config2 qualification and authentic Linux audit.
add_executable(test_mips64_config2
    tests/test_mips64_config2.cpp
    tests/test_mips64_config2_authentic.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_config2 PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_config2 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_config2 PRIVATE /W4)
else()
    target_compile_options(test_mips64_config2 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64Config2Tests COMMAND test_mips64_config2)

# MIPS64-34 encoded CP0 SRSCtl qualification and authenticated Linux replay.
add_executable(test_mips64_srsctl
    tests/test_mips64_srsctl.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_srsctl PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_srsctl PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_srsctl PRIVATE /W4)
else()
    target_compile_options(test_mips64_srsctl PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64SrsctlTests COMMAND test_mips64_srsctl)

# MIPS64-17 architectural qualification for variable word shift-left.
add_executable(test_mips64_sllv
    tests/test_mips64_sllv.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_sllv PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_sllv PRIVATE /W4)
else()
    target_compile_options(test_mips64_sllv PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64SllvTests COMMAND test_mips64_sllv)

# MIPS64-9 production-scheduler UART interrupt guest and RX/IRQ replay.
add_executable(test_mips64_interrupt_guest
    tests/test_mips64_irq_vm.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_interrupt_guest PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_interrupt_guest PRIVATE /W4)
else()
    target_compile_options(test_mips64_interrupt_guest PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64InterruptGuestTests COMMAND test_mips64_interrupt_guest guest)
add_test(NAME Mips64IrqSnapshotTests COMMAND test_mips64_interrupt_guest snapshot)
add_test(NAME Mips64UartTimeoutGuestTests COMMAND test_mips64_interrupt_guest timeout_guest)
add_test(NAME Mips64UartTimeoutSnapshotTests COMMAND test_mips64_interrupt_guest timeout_snapshot)
add_test(NAME Mips64UartLineStatusGuestTests COMMAND test_mips64_interrupt_guest line_status_guest)
add_test(NAME Mips64UartLineStatusSnapshotTests COMMAND test_mips64_interrupt_guest line_status_snapshot)

# MIPS64-19 encoded DI/EI, EHB, interrupt-boundary, Malta guest, and snapshot qualification.
add_executable(test_mips64_di_ei
    tests/test_mips64_di_ei.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_di_ei PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_di_ei PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_di_ei PRIVATE /W4)
else()
    target_compile_options(test_mips64_di_ei PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DiEiTests COMMAND test_mips64_di_ei)

# MIPS64-20 architectural qualification for the authenticated DEXT frontier.
add_executable(test_mips64_dext
    tests/test_mips64_dext.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dext PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dext PRIVATE /W4)
else()
    target_compile_options(test_mips64_dext PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DextTests COMMAND test_mips64_dext)

# MIPS64-21 architectural qualification for Release 2 DSLLV and the
# authenticated OpenWrt branch-delay-slot continuation.
add_executable(test_mips64_dsllv
    tests/test_mips64_dsllv.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dsllv PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dsllv PRIVATE /W4)
else()
    target_compile_options(test_mips64_dsllv PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DsllvTests COMMAND test_mips64_dsllv)

# MIPS64-22 architectural qualification for Release 2 DSRLV and the
# authenticated OpenWrt continuation.
add_executable(test_mips64_dsrlv
    tests/test_mips64_dsrlv.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dsrlv PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dsrlv PRIVATE /W4)
else()
    target_compile_options(test_mips64_dsrlv PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DsrlvTests COMMAND test_mips64_dsrlv)

# MIPS64-23 architectural qualification for Release 2 DSLL32 and the
# authenticated OpenWrt continuation.
add_executable(test_mips64_dsll32
    tests/test_mips64_dsll32.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dsll32 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dsll32 PRIVATE /W4)
else()
    target_compile_options(test_mips64_dsll32 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64Dsll32Tests COMMAND test_mips64_dsll32)

# MIPS64-24 architectural qualification for Release 2 DSRA32 and the
# authenticated OpenWrt continuation.
add_executable(test_mips64_dsra32
    tests/test_mips64_dsra32.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dsra32 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dsra32 PRIVATE /W4)
else()
    target_compile_options(test_mips64_dsra32 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64Dsra32Tests COMMAND test_mips64_dsra32)

# MIPS64-25 architectural qualification for Release 2 DEXTM and the
# authenticated OpenWrt Linux continuation.
add_executable(test_mips64_dextm
    tests/test_mips64_dextm.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dextm PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dextm PRIVATE /W4)
else()
    target_compile_options(test_mips64_dextm PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DextmTests COMMAND test_mips64_dextm)

# MIPS64-26 explicit shared-memory barrier qualification and Linux continuation.
add_executable(test_mips64_sync
    tests/test_mips64_sync.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_sync PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_sync PRIVATE /W4)
else()
    target_compile_options(test_mips64_sync PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64SyncTests COMMAND test_mips64_sync)

# MIPS64-30 architectural qualification for the authenticated EXT frontier and
# unchanged OpenWrt Malta Linux continuation.
add_executable(test_mips64_ext
    tests/test_mips64_ext.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_ext PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_ext PRIVATE /W4)
else()
    target_compile_options(test_mips64_ext PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64ExtTests COMMAND test_mips64_ext)

# MIPS64-31 architectural qualification for DINSU and the unchanged OpenWrt
# Malta Linux continuation.
add_executable(test_mips64_dinsu
    tests/test_mips64_dinsu.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dinsu PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dinsu PRIVATE /W4)
else()
    target_compile_options(test_mips64_dinsu PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DinsuTests COMMAND test_mips64_dinsu)

# MIPS64-32 architectural qualification for DINS and authentic Linux replay.
add_executable(test_mips64_dins
    tests/test_mips64_dins.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_dins PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dins PRIVATE /W4)
else()
    target_compile_options(test_mips64_dins PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DinsTests COMMAND test_mips64_dins)

# MIPS64-33 architectural qualification for MOVN and authentic Linux replay.
add_executable(test_mips64_movn
    tests/test_mips64_movn.cpp
    ${ALL_SOURCES}
)
if(WIN32)
    target_link_libraries(test_mips64_movn PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_movn PRIVATE /W4)
else()
    target_compile_options(test_mips64_movn PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64MovnTests COMMAND test_mips64_movn)

# MIPS64-35 architectural qualification for DCLZ and authenticated Linux replay.
add_executable(test_mips64_dclz
    tests/test_mips64_dclz.cpp
    ${ALL_SOURCES}
)
target_include_directories(test_mips64_dclz PRIVATE ${CMAKE_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(test_mips64_dclz PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_mips64_dclz PRIVATE /W4)
else()
    target_compile_options(test_mips64_dclz PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME Mips64DclzTests COMMAND test_mips64_dclz)
