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
    src/isa/PPC64ISAPlugin.cpp
    src/isa/PPC64RadixMMU.cpp
    src/isa/PPC64PartitionMMU.cpp
    src/isa/PPC64PartitionCheckpoint.cpp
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
    src/loader/PPC64ElfLoader.cpp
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
    src/io/PPC64VirtualTerminal.cpp
    src/io/PPC64HostConsole.cpp
    src/io/PPC64XICS.cpp
    src/io/PPC64RTAS.cpp
    src/io/Timer.cpp
    src/io/InterruptController.cpp
    src/io/FramebufferDevice.cpp
    src/io/ProcessorInterruptBlock.cpp
)

set(VM_SOURCES
    src/vm/VirtualMachine.cpp
    src/vm/PPC64Platform.cpp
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
    include/MemoryReservation.h
    include/IISA.h
    include/IA64ISAPlugin.h
    include/IA64EfiHandoffLayout.h
    include/IA64SalFirmware.h
    include/IA64AcpiFirmware.h
    include/ISAPluginRegistry.h
    include/ExampleISAPlugin.h
    include/PPC64ISAPlugin.h
    include/PPC64RadixMMU.h
    include/PPC64PartitionMMU.h
    include/PPC64PartitionCheckpoint.h
    include/PPC64VirtualTerminal.h
    include/PPC64RTAS.h
    include/PPC64Platform.h
    include/PPC64ElfLoader.h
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
add_test(NAME PPC64Phase1Tests COMMAND test_ppc64_phase1)
add_test(NAME PPC64Phase2Tests COMMAND test_ppc64_phase2)
add_test(NAME PPC64Phase3Tests COMMAND test_ppc64_phase3)
add_test(NAME PPC64Phase4Tests COMMAND test_ppc64_phase4)
add_test(NAME PPC64Phase5Tests COMMAND test_ppc64_phase5)
add_test(NAME PPC64Phase6Tests COMMAND test_ppc64_phase6)
add_test(NAME PPC64Phase7Tests COMMAND test_ppc64_phase7)
add_test(NAME PPC64Phase8Tests COMMAND test_ppc64_phase8)
add_test(NAME PPC64Phase9Tests COMMAND test_ppc64_phase9)
add_test(NAME PPC64Phase10Tests COMMAND test_ppc64_phase10)
add_test(NAME PPC64Phase11Tests COMMAND test_ppc64_phase11)
add_test(NAME PPC64Phase12Tests COMMAND test_ppc64_phase12)
add_test(NAME PPC64Phase13Tests COMMAND test_ppc64_phase13)
add_test(NAME PPC64Phase14Tests COMMAND test_ppc64_phase14)
set_tests_properties(PPC64Phase14Tests PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_test(NAME PPC64Phase15Tests COMMAND test_ppc64_phase15)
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

# PPC64 Phase 1 foundation test (standalone ISA plugin, real Memory)
add_executable(test_ppc64_phase1
    tests/test_ppc64_phase1.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase1 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase1 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase1 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 2 fixed-point + branches test (standalone ISA plugin, real Memory)
add_executable(test_ppc64_phase2
    tests/test_ppc64_phase2.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase2 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase2 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase2 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 3 load/store + memory faults test (standalone ISA plugin, real Memory)
add_executable(test_ppc64_phase3
    tests/test_ppc64_phase3.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase3 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase3 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase3 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 4 Book III-S exception delivery test (standalone ISA plugin, real Memory)
add_executable(test_ppc64_phase4
    tests/test_ppc64_phase4.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase4 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase4 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase4 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 5 atomic memory operations and synchronization tests.
add_executable(test_ppc64_phase5
    tests/test_ppc64_phase5.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase5 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase5 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase5 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 6 POWER9 radix translation and translated execution tests.
add_executable(test_ppc64_phase6
    tests/test_ppc64_phase6.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase6 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase6 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase6 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 7 PAPR partition contexts and partition-scoped radix tests.
add_executable(test_ppc64_phase7
    tests/test_ppc64_phase7.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase7 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase7 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase7 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 8 bounded POWER9 hypervisor storage exception and hrfid tests.
add_executable(test_ppc64_phase8
    tests/test_ppc64_phase8.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase8 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase8 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase8 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 production VirtualMachine lifecycle, scheduler and checkpoint integration.
add_executable(test_ppc64_phase9
    tests/test_ppc64_phase9.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase9 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase9 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase9 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 10 POWER9/pSeries platform, FDT, time-base and guest-entry tests.
add_executable(test_ppc64_phase10
    tests/test_ppc64_phase10.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase10 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase10 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase10 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 11 production PAPR hvterm1 I/O, isolation and checkpoint tests.
add_executable(test_ppc64_phase11
    tests/test_ppc64_phase11.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase11 PRIVATE ws2_32)
endif()

# PPC64 Phase 12 production DEC and asynchronous interrupt acceptance tests.
add_executable(test_ppc64_phase12
    tests/test_ppc64_phase12.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase12 PRIVATE ws2_32)
endif()

# PPC64 Phase 13 bounded pSeries XICS compatibility acceptance tests.
add_executable(test_ppc64_phase13
    tests/test_ppc64_phase13.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase13 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase13 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase13 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# PPC64 Phase 14 production hvterm1-to-XICS interrupt integration tests.
add_executable(test_ppc64_phase14
    tests/test_ppc64_phase14.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase14 PRIVATE ws2_32)
endif()

# PPC64 Phase 15 host-console transport, backpressure, and lifecycle tests.
add_executable(test_ppc64_phase15
    tests/test_ppc64_phase15.cpp
    tests/test_ppc64_phase16.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase15 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase15 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase15 PRIVATE -Wall -Wextra -Wpedantic)
endif()

# The Phase 16 acceptance entry point shares the production integration object
# set with Phase 15 to keep the repository's per-phase build topology bounded.
add_custom_target(test_ppc64_phase16 DEPENDS test_ppc64_phase15)
add_test(NAME PPC64Phase16Tests
    COMMAND $<TARGET_FILE:test_ppc64_phase15> --phase16
        $<TARGET_FILE:ppc64_console_demo>
)
set_tests_properties(PPC64Phase16Tests PROPERTIES TIMEOUT 90)

# PPC64 Phase 17 structured diagnostics, safe reconnect, and failure recovery.
add_executable(test_ppc64_phase17
    tests/test_ppc64_phase17.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase17 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase17 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase17 PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_custom_target(test_ppc64_phase17_target DEPENDS test_ppc64_phase17)
add_test(NAME PPC64Phase17Tests COMMAND test_ppc64_phase17)
set_tests_properties(PPC64Phase17Tests PROPERTIES TIMEOUT 60)

# PPC64 Phase 18 bounded direct-H_RTAS services and XICS integration.
add_executable(test_ppc64_phase18
    tests/test_ppc64_phase18.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_ppc64_phase18 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase18 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase18 PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME PPC64Phase18Tests COMMAND test_ppc64_phase18)
set_tests_properties(PPC64Phase18Tests PROPERTIES TIMEOUT 90)

# PPC64 Phase 19 guest RTAS forwarding trampoline and FDT entry qualification.
add_executable(test_ppc64_phase19
    tests/test_ppc64_phase19.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
target_compile_definitions(test_ppc64_phase19 PRIVATE
    PPC64_PHASE19_V6_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/artifacts/ppc64-phase17-v6.gxcp"
)

if(WIN32)
    target_link_libraries(test_ppc64_phase19 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase19 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase19 PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME PPC64Phase19Tests COMMAND test_ppc64_phase19)
set_tests_properties(PPC64Phase19Tests PROPERTIES TIMEOUT 120)

# PPC64 Phase 20 ELF64 BE Linux loader and authentic direct-FDT entry probe.
add_executable(test_ppc64_phase20
    tests/test_ppc64_phase20.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase20 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase20 PRIVATE
    PPC64_PHASE20_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase20 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase20 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase20Tests COMMAND test_ppc64_phase20)
set_tests_properties(PPC64Phase20Tests PROPERTIES TIMEOUT 180)

# PPC64 Phase 21 MD-form RLDICR decoder and production execution regressions.
add_executable(test_ppc64_phase21
    tests/test_ppc64_phase21.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase21 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_ppc64_phase21 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase21 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase21Tests COMMAND test_ppc64_phase21)
set_tests_properties(PPC64Phase21Tests PROPERTIES TIMEOUT 120)

# PPC64 Phase 22 MTMSRD decode, MSR transitions, interrupt qualification, and
# authenticated Linux replay through the production VM execution path.
add_executable(test_ppc64_phase22
    tests/test_ppc64_phase22.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase22 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase22 PRIVATE
    PPC64_PHASE22_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase22 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase22 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase22Tests COMMAND test_ppc64_phase22)
set_tests_properties(PPC64Phase22Tests PROPERTIES TIMEOUT 240)

# PPC64 Phase 23 POWER9 PVR semantics, identity, and authenticated Linux replay.
add_executable(test_ppc64_phase23
    tests/test_ppc64_phase23.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase23 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase23 PRIVATE
    PPC64_PHASE23_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase23 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase23 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase23Tests COMMAND test_ppc64_phase23)
set_tests_properties(PPC64Phase23Tests PROPERTIES TIMEOUT 300)

# PPC64 Phase 24 RLWINM semantics, production guest execution, and Linux replay.
add_executable(test_ppc64_phase24
    tests/test_ppc64_phase24.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase24 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase24 PRIVATE
    PPC64_PHASE24_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase24 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase24 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase24Tests COMMAND test_ppc64_phase24)
set_tests_properties(PPC64Phase24Tests PROPERTIES TIMEOUT 300)

# PPC64 Phase 25 RLDICL semantics, production guest execution, and Linux replay.
add_executable(test_ppc64_phase25
    tests/test_ppc64_phase25.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase25 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase25 PRIVATE
    PPC64_PHASE25_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase25 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase25 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase25Tests COMMAND test_ppc64_phase25)
set_tests_properties(PPC64Phase25Tests PROPERTIES TIMEOUT 300)

# POWER9 guest real-mode EA qualification and authentic Linux high-address replay.
add_executable(test_ppc64_phase26
    tests/test_ppc64_phase26.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase26 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase26 PRIVATE
    PPC64_PHASE26_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase26 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase26 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase26Tests COMMAND test_ppc64_phase26)
set_tests_properties(PPC64Phase26Tests PROPERTIES TIMEOUT 600)

# Authenticated Linux continuation beyond the Phase 26 128-instruction budget.
add_executable(test_ppc64_phase27
    tests/test_ppc64_phase27.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase27 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase27 PRIVATE
    PPC64_PHASE27_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase27 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase27 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase27Tests COMMAND test_ppc64_phase27)
set_tests_properties(PPC64Phase27Tests PROPERTIES TIMEOUT 600)

# PPC64 signed doubleword divide semantics and authenticated Linux continuation.
add_executable(test_ppc64_phase28
    tests/test_ppc64_phase28.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase28 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase28 PRIVATE
    PPC64_PHASE28_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    # Phase 28 records DIVW as an unsupported DIVD neighbor.
    PPC64_LEGACY_DIVW_UNSUPPORTED=1
)
if(MSVC)
    target_compile_options(test_ppc64_phase28 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase28 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase28Tests COMMAND test_ppc64_phase28)
set_tests_properties(PPC64Phase28Tests PROPERTIES TIMEOUT 600)

# PPC64 authenticated Linux dynamic-relocation walk attribution and continuation.
add_executable(test_ppc64_phase29
    tests/test_ppc64_phase29.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase29 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase29 PRIVATE
    PPC64_PHASE29_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase29 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase29 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase29Tests COMMAND test_ppc64_phase29)
set_tests_properties(PPC64Phase29Tests PROPERTIES TIMEOUT 1800)

# PPC64 RLDIMI architecture qualification and authentic Linux continuation.
add_executable(test_ppc64_phase30
    tests/test_ppc64_phase30.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase30 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase30 PRIVATE
    PPC64_PHASE30_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase30 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase30 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase30Tests COMMAND test_ppc64_phase30)
set_tests_properties(PPC64Phase30Tests PROPERTIES TIMEOUT 1800)

# PPC64 TDI comparison semantics, Program-trap delivery, and boot-PACA guard.
add_executable(test_ppc64_phase31
    tests/test_ppc64_phase31.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase31 PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_ppc64_phase31 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase31 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase31Tests COMMAND test_ppc64_phase31)
set_tests_properties(PPC64Phase31Tests PROPERTIES TIMEOUT 1800)

# Authenticated Linux replay through the TDI frontier and bounded continuation.
add_executable(test_ppc64_phase31_linux
    tests/test_ppc64_phase31_linux.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase31_linux PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase31_linux PRIVATE
    PPC64_PHASE31_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase31_linux PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase31_linux PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase31LinuxReplayTests COMMAND test_ppc64_phase31_linux)
set_tests_properties(PPC64Phase31LinuxReplayTests PROPERTIES TIMEOUT 1800)

# PPC64 SUBFE carry/overflow semantics and authenticated Linux continuation.
add_executable(test_ppc64_phase32
    tests/test_ppc64_phase32.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase32 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase32 PRIVATE
    PPC64_PHASE32_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase32 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase32 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase32Tests COMMAND test_ppc64_phase32)
set_tests_properties(PPC64Phase32Tests PROPERTIES TIMEOUT 1800)

# PPC64 SPRG1 access, CPU-state serialization, and authenticated Linux replay.
add_executable(test_ppc64_phase33
    tests/test_ppc64_phase33.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase33 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase33 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase33 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase33 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase33Tests COMMAND test_ppc64_phase33)
set_tests_properties(PPC64Phase33Tests PROPERTIES TIMEOUT 1800)

# PPC64 EXTSW semantics, record form, mode qualification, and authenticated
# Linux continuation through the production VM execution path.
add_executable(test_ppc64_phase34
    tests/test_ppc64_phase34.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase34 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase34 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase34 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase34 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase34Tests COMMAND test_ppc64_phase34)
set_tests_properties(PPC64Phase34Tests PROPERTIES TIMEOUT 1800)

# PPC64 RLDIC semantics, exhaustive MD-immediate qualification, and
# authenticated Linux FDT-parser continuation.
add_executable(test_ppc64_phase35
    tests/test_ppc64_phase35.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase35 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase35 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase35 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase35 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase35Tests COMMAND test_ppc64_phase35)
set_tests_properties(PPC64Phase35Tests PROPERTIES TIMEOUT 1800)

# PPC64 DCBT cache-hint qualification and authenticated Linux continuation.
add_executable(test_ppc64_phase36
    tests/test_ppc64_phase36.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase36 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase36 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase36 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase36 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase36Tests COMMAND test_ppc64_phase36)
set_tests_properties(PPC64Phase36Tests PROPERTIES TIMEOUT 3600)

# PPC64 SLD seven-bit variable shift and authenticated Linux continuation.
add_executable(test_ppc64_phase37
    tests/test_ppc64_phase37.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase37 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase37 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase37 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase37 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase37Tests COMMAND test_ppc64_phase37)
set_tests_properties(PPC64Phase37Tests PROPERTIES TIMEOUT 3600)

# PPC64 SRD seven-bit logical-right shift and authenticated Linux continuation.
add_executable(test_ppc64_phase38
    tests/test_ppc64_phase38.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase38 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase38 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase38 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase38 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase38Tests COMMAND test_ppc64_phase38)
set_tests_properties(PPC64Phase38Tests PROPERTIES TIMEOUT 3600)

# PPC64 SUBFIC carry semantics and authenticated Linux continuation.
add_executable(test_ppc64_phase39
    tests/test_ppc64_phase39.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase39 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase39 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase39 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase39 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase39Tests COMMAND test_ppc64_phase39)
set_tests_properties(PPC64Phase39Tests PROPERTIES TIMEOUT 3600)

# PPC64 MTOCRF single-field CR transfer and authenticated Linux continuation.
add_executable(test_ppc64_phase40
    tests/test_ppc64_phase40.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase40 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase40 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase40 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase40 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase40Tests COMMAND test_ppc64_phase40)
set_tests_properties(PPC64Phase40Tests PROPERTIES TIMEOUT 3600)

# PPC64 NEG/NEGO arithmetic and authenticated Linux memcpy continuation.
add_executable(test_ppc64_phase41
    tests/test_ppc64_phase41.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase41 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase41 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase41 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase41 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase41Tests COMMAND test_ppc64_phase41)
set_tests_properties(PPC64Phase41Tests PROPERTIES TIMEOUT 3600)

# PPC64 POWER9 FSCR access, checkpoint v7, and authentic Linux continuation.
add_executable(test_ppc64_phase42
    tests/test_ppc64_phase42.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase42 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase42 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase42 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase42 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase42Tests COMMAND test_ppc64_phase42)
set_tests_properties(PPC64Phase42Tests PROPERTIES TIMEOUT 3600)

# PPC64 POWER9 MMCRA access, checkpoint v8, and authentic Linux continuation.
add_executable(test_ppc64_phase43
    tests/test_ppc64_phase43.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase43 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase43 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase43 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase43 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase43Tests COMMAND test_ppc64_phase43)
set_tests_properties(PPC64Phase43Tests PROPERTIES TIMEOUT 3600)

# PPC64 POWER9 MMCR0/FC access, checkpoint v9, and authentic Linux frontier.
add_executable(test_ppc64_phase44
    tests/test_ppc64_phase44.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase44 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase44 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase44 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase44 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase44Tests COMMAND test_ppc64_phase44)
set_tests_properties(PPC64Phase44Tests PROPERTIES TIMEOUT 3600)

# PPC64 POWER9 MMCR1 access, checkpoint v10, and authentic Linux continuation.
add_executable(test_ppc64_phase45
    tests/test_ppc64_phase45.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase45 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase45 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase45 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase45 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase45Tests COMMAND test_ppc64_phase45)
set_tests_properties(PPC64Phase45Tests PROPERTIES TIMEOUT 3600)

# PPC64 POWER9 MMCR2 access, checkpoint v11, and authentic Linux continuation.
add_executable(test_ppc64_phase46
    tests/test_ppc64_phase46.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase46 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase46 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase46 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase46 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase46Tests COMMAND test_ppc64_phase46)
set_tests_properties(PPC64Phase46Tests PROPERTIES TIMEOUT 3600)

# POWER9 CNTLZD X-form support, record form, and authentic Linux continuation.
add_executable(test_ppc64_phase47
    tests/test_ppc64_phase47.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase47 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase47 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase47 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase47 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase47Tests COMMAND test_ppc64_phase47)
set_tests_properties(PPC64Phase47Tests PROPERTIES TIMEOUT 3600)

# POWER9 EXTSB byte semantics, record form, and authentic Linux continuation.
add_executable(test_ppc64_phase48
    tests/test_ppc64_phase48.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase48 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase48 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase48 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase48 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase48Tests COMMAND test_ppc64_phase48)
set_tests_properties(PPC64Phase48Tests PROPERTIES TIMEOUT 3600)

# POWER9 SRADI XS-form split shift, CA/CA32 semantics, and Linux continuation.
add_executable(test_ppc64_phase49
    tests/test_ppc64_phase49.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase49 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase49 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase49 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase49 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase49Tests COMMAND test_ppc64_phase49)
set_tests_properties(PPC64Phase49Tests PROPERTIES TIMEOUT 3600)

# POWER9 EXTSH halfword semantics, record form, and authentic Linux continuation.
add_executable(test_ppc64_phase50
    tests/test_ppc64_phase50.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase50 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase50 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase50 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase50 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase50Tests COMMAND test_ppc64_phase50)
set_tests_properties(PPC64Phase50Tests PROPERTIES TIMEOUT 3600)

# Authentic Linux continuation beyond the Phase 50 BCLR budget boundary.
add_executable(test_ppc64_phase51
    tests/test_ppc64_phase51.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase51 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase51 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    PPC64_PHASE51_LEGACY_NOR_FRONTIER=1
)
if(MSVC)
    target_compile_options(test_ppc64_phase51 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase51 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase51Tests COMMAND test_ppc64_phase51)
set_tests_properties(PPC64Phase51Tests PROPERTIES TIMEOUT 3600)

# POWER9 NOR X-form semantics, record form, full-width aliasing and Linux frontier.
add_executable(test_ppc64_phase52
    tests/test_ppc64_phase52.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase52 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase52 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    # Preserve Phase 52's captured pre-DIVW Linux frontier.
    PPC64_LEGACY_DIVW_UNSUPPORTED=1
)
if(MSVC)
    target_compile_options(test_ppc64_phase52 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase52 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase52Tests COMMAND test_ppc64_phase52)
set_tests_properties(PPC64Phase52Tests PROPERTIES TIMEOUT 3600)

# POWER9 signed DIVW XO-form semantics and authentic Linux continuation.
add_executable(test_ppc64_phase53
    tests/test_ppc64_phase53.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase53 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase53 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    # Preserve Phase 53's authenticated pre-MULLW frontier in its historical
    # replay target. The production and Phase 54 target decode MULLW normally.
    PPC64_LEGACY_MULLW_UNSUPPORTED=1
)
if(MSVC)
    target_compile_options(test_ppc64_phase53 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase53 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase53Tests COMMAND test_ppc64_phase53)
set_tests_properties(PPC64Phase53Tests PROPERTIES TIMEOUT 3600)

# POWER9 signed MULLW XO-form semantics, OE/Rc, aliasing and Linux continuation.
add_executable(test_ppc64_phase54
    tests/test_ppc64_phase54.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_ppc64_phase54 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase54 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(test_ppc64_phase54 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase54 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase54Tests COMMAND test_ppc64_phase54)
set_tests_properties(PPC64Phase54Tests PROPERTIES TIMEOUT 3600)


# MFCR XFX transfer and authenticated Linux continuation.
add_executable(test_ppc64_phase55 tests/test_ppc64_phase55.cpp
    ${ALL_SOURCES} ${HEADERS})
if(WIN32)
    target_link_libraries(test_ppc64_phase55 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase55 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(test_ppc64_phase55 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase55 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase55Tests COMMAND test_ppc64_phase55)
set_tests_properties(PPC64Phase55Tests PROPERTIES TIMEOUT 3600)

# MFOCRF XFX transfer and authenticated Linux continuation.
add_executable(test_ppc64_phase56 tests/test_ppc64_phase56.cpp
    ${ALL_SOURCES} ${HEADERS})
if(WIN32)
    target_link_libraries(test_ppc64_phase56 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase56 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(test_ppc64_phase56 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase56 PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME PPC64Phase56Tests COMMAND test_ppc64_phase56)
set_tests_properties(PPC64Phase56Tests PROPERTIES TIMEOUT 3600)

# Signed doubleword multiply and authentic Linux continuation.
add_executable(test_ppc64_phase57 tests/test_ppc64_phase57.cpp
    ${ALL_SOURCES} ${HEADERS})
if(WIN32)
    target_link_libraries(test_ppc64_phase57 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase57 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(test_ppc64_phase57 PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_ppc64_phase57 PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME PPC64Phase57Tests COMMAND test_ppc64_phase57)
set_tests_properties(PPC64Phase57Tests PROPERTIES TIMEOUT 3600)
# MULLI D-form execution and authenticated Linux continuation.
add_executable(test_ppc64_phase58 tests/test_ppc64_phase58.cpp
    ${ALL_SOURCES} ${HEADERS})
if(WIN32)
    target_link_libraries(test_ppc64_phase58 PRIVATE ws2_32)
endif()
target_compile_definitions(test_ppc64_phase58 PRIVATE
    PPC64_PHASE33_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(test_ppc64_phase58 PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_ppc64_phase58 PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME PPC64Phase58Tests COMMAND test_ppc64_phase58)
set_tests_properties(PPC64Phase58Tests PROPERTIES TIMEOUT 3600)
# Historical qualification binaries retain their original unsupported frontier.
foreach(phase IN ITEMS 41 54 56)
    target_compile_definitions(test_ppc64_phase${phase} PRIVATE PPC64_LEGACY_MULLD_UNSUPPORTED=1)
endforeach()
foreach(phase IN ITEMS 54 55 56 57)
    target_compile_definitions(test_ppc64_phase${phase} PRIVATE
        PPC64_LEGACY_MULLI_UNSUPPORTED=1)
endforeach()

# Hosted PPC64 console demonstration; consumes real stdio through the bridge.
add_executable(ppc64_console_demo
    tools/ppc64_console_demo.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

add_dependencies(test_ppc64_phase16 ppc64_console_demo)

if(WIN32)
    target_link_libraries(ppc64_console_demo PRIVATE ws2_32)
endif()

add_test(NAME PPC64ConsoleRedirectedStdioSmoke
    COMMAND ${CMAKE_COMMAND}
        -DDEMO=$<TARGET_FILE:ppc64_console_demo>
        -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/ppc64_console_stdio_smoke.cmake
)

if(WIN32)
    # Child-process demonstration uses two distinct real anonymous pipes and
    # authentic guest hvterm1 output across a broken-sink recovery boundary.
    add_test(NAME PPC64ConsoleRecoveryDemo
        COMMAND $<TARGET_FILE:ppc64_console_demo> --recover-pipe)
    set_tests_properties(PPC64ConsoleRecoveryDemo PROPERTIES TIMEOUT 20)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase14 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase14 PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase12 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase12 PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_ppc64_phase11 PRIVATE /W4)
else()
    target_compile_options(test_ppc64_phase11 PRIVATE -Wall -Wextra -Wpedantic)
endif()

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
