cmake_minimum_required(VERSION 3.20)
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
    # Allow PDB sharing for parallel builds
    add_compile_options(/FS)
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
    include/riscv_cpu.h
    include/riscv/riscv_elf64_loader.h
    include/riscv/riscv_boot_contract.h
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
add_test(NAME RiscVFetchDecodeSmokeTest COMMAND test_riscv_fetch_decode)
add_test(NAME RiscVMinimalExecutionTests COMMAND test_riscv_minimal_execution)
add_test(NAME RiscVRv64iFullTests COMMAND test_riscv_rv64i_full)
add_test(NAME RiscVPrivSbiTests COMMAND test_riscv_priv_sbi)
add_test(NAME RiscVSv39Tests COMMAND test_riscv_sv39)
add_test(NAME RiscVInterruptTimerTests COMMAND test_riscv_interrupt_timer)
add_test(NAME RiscVSbiTimeTests COMMAND test_riscv_sbi_time)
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

# RISC-V RV64 execution harness: real fetch/decode/step through RV64CPU.
add_executable(test_riscv_minimal_execution
    tests/test_riscv_minimal_execution.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

if(MSVC)
    target_compile_options(test_riscv_minimal_execution PRIVATE /W4)
else()
    target_compile_options(test_riscv_minimal_execution PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-2 full RV64I execution coverage.
add_executable(test_riscv_rv64i_full
    tests/test_riscv_rv64i_full.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

if(MSVC)
    target_compile_options(test_riscv_rv64i_full PRIVATE /W4)
else()
    target_compile_options(test_riscv_rv64i_full PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-2 privilege, CSR, trap/delegation, SBI, and S-mode hello-world.
add_executable(test_riscv_priv_sbi
    tests/test_riscv_priv_sbi.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

# RISC-V Sv39 virtual-memory test
add_executable(test_riscv_sv39
    tests/test_riscv_sv39.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

# RISCV-4 deterministic interrupts, MTIMER, WFI, vectors, and Sv39 integration.
add_executable(test_riscv_interrupt_timer
    tests/test_riscv_interrupt_timer.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

# RISCV-5 SBI TIME firmware service, recurring S-mode timer, WFI, and Sv39.
add_executable(test_riscv_sbi_time
    tests/test_riscv_sbi_time.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

# RISCV-6 independent, checked-in flat guest binary boot proof.
set(RISCV_GUEST_FIXTURE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_guest)
set(RISCV_GUEST_BINARY_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv_guest.bin)
configure_file(${RISCV_GUEST_FIXTURE_DIR}/guest.bin ${RISCV_GUEST_BINARY_COPY} COPYONLY)
add_executable(test_riscv_guest_boot
    tests/test_riscv_guest_boot.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_guest_boot PRIVATE bcrypt)
if(MSVC)
    target_compile_options(test_riscv_guest_boot PRIVATE /W4)
else()
    target_compile_options(test_riscv_guest_boot PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME RiscVGuestBootTests
         COMMAND test_riscv_guest_boot ${RISCV_GUEST_BINARY_COPY})

# RISCV-7 RV64M arithmetic, RV64A atomics, and independent RV64IMA guest.
add_executable(test_riscv_rv64m
    tests/test_riscv_rv64m.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
add_executable(test_riscv_rv64a
    tests/test_riscv_rv64a.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)

set(RISCV_IMA_GUEST_FIXTURE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_ima_guest)
set(RISCV_IMA_GUEST_BINARY_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv_ima_guest.bin)
configure_file(${RISCV_IMA_GUEST_FIXTURE_DIR}/guest.bin ${RISCV_IMA_GUEST_BINARY_COPY} COPYONLY)
add_executable(test_riscv_rv64ima_guest
    tests/test_riscv_ima_guest.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_rv64ima_guest PRIVATE bcrypt)
add_test(NAME RiscVRv64mTests COMMAND test_riscv_rv64m)
add_test(NAME RiscVRv64aTests COMMAND test_riscv_rv64a)
add_test(NAME RiscVRv64imaGuestTests
         COMMAND test_riscv_rv64ima_guest ${RISCV_IMA_GUEST_BINARY_COPY})

# RISC-V static ELF64/PT_LOAD load-and-execute integration milestone.
set(RISCV_ELF64_GUEST_FIXTURE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_elf64_guest)
set(RISCV_ELF64_GUEST_FILE ${RISCV_ELF64_GUEST_FIXTURE_DIR}/guest.elf)
set(RISCV_ELF64_GUEST_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv_elf64_guest.elf)
configure_file(${RISCV_ELF64_GUEST_FILE} ${RISCV_ELF64_GUEST_COPY} COPYONLY)

add_executable(test_riscv_elf64_boot
    tests/test_riscv_elf64_boot.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
add_test(NAME RiscVRiscvElf64BootTests
         COMMAND test_riscv_elf64_boot ${RISCV_ELF64_GUEST_COPY})

foreach(riscv7_target IN ITEMS test_riscv_rv64m test_riscv_rv64a test_riscv_rv64ima_guest)
    if(MSVC)
        target_compile_options(${riscv7_target} PRIVATE /W4)
    else()
        target_compile_options(${riscv7_target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

if(MSVC)
    target_compile_options(test_riscv_elf64_boot PRIVATE /W4)
else()
    target_compile_options(test_riscv_elf64_boot PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-9 authentic OpenSBI generic FW_JUMP execution and S-mode handoff.
set(RISCV_OPENSBI_FIXTURE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_fw_jump)
set(RISCV_OPENSBI_FW_BIN_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv9_fw_jump.bin)
set(RISCV_OPENSBI_FW_ELF_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv9_fw_jump.elf)
set(RISCV_OPENSBI_SUPERVISOR_ELF_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv9_supervisor.elf)
set(RISCV_OPENSBI_DTB_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv9_platform.dtb)
configure_file(${RISCV_OPENSBI_FIXTURE_DIR}/fw_jump.bin ${RISCV_OPENSBI_FW_BIN_COPY} COPYONLY)
configure_file(${RISCV_OPENSBI_FIXTURE_DIR}/fw_jump.elf ${RISCV_OPENSBI_FW_ELF_COPY} COPYONLY)
configure_file(${RISCV_OPENSBI_FIXTURE_DIR}/supervisor.elf ${RISCV_OPENSBI_SUPERVISOR_ELF_COPY} COPYONLY)
configure_file(${RISCV_OPENSBI_FIXTURE_DIR}/platform.dtb ${RISCV_OPENSBI_DTB_COPY} COPYONLY)
add_executable(test_riscv_opensbi_fw_jump
    tests/test_riscv_opensbi_fw_jump.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_opensbi_fw_jump PRIVATE bcrypt)
add_test(NAME RiscVOpenSbiFwJumpTests
         COMMAND test_riscv_opensbi_fw_jump
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_OPENSBI_SUPERVISOR_ELF_COPY}
                 ${RISCV_OPENSBI_DTB_COPY})
if(MSVC)
    target_compile_options(test_riscv_opensbi_fw_jump PRIVATE /W4)
else()
    target_compile_options(test_riscv_opensbi_fw_jump PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-10 authentic OpenSBI ACLINT MTIMER discovery and recurring SBI TIME.
set(RISCV_OPENSBI_TIMER_FIXTURE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_timer)
set(RISCV_OPENSBI_TIMER_SUPERVISOR_ELF_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv10_timer_supervisor.elf)
set(RISCV_OPENSBI_TIMER_DTB_COPY ${CMAKE_CURRENT_BINARY_DIR}/riscv10_platform.dtb)
configure_file(${RISCV_OPENSBI_TIMER_FIXTURE_DIR}/supervisor.elf
               ${RISCV_OPENSBI_TIMER_SUPERVISOR_ELF_COPY} COPYONLY)
configure_file(${RISCV_OPENSBI_TIMER_FIXTURE_DIR}/platform.dtb
               ${RISCV_OPENSBI_TIMER_DTB_COPY} COPYONLY)
add_executable(test_riscv_opensbi_timer
    tests/test_riscv_opensbi_timer.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_opensbi_timer PRIVATE bcrypt)
add_test(NAME RiscVOpenSbiTimerTests
         COMMAND test_riscv_opensbi_timer
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_OPENSBI_TIMER_SUPERVISOR_ELF_COPY}
                 ${RISCV_OPENSBI_TIMER_DTB_COPY})
if(MSVC)
    target_compile_options(test_riscv_opensbi_timer PRIVATE /W4)
else()
    target_compile_options(test_riscv_opensbi_timer PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-11 authentic OpenSBI PLIC discovery and UART receive interrupt delivery.
set(RISCV_OPENSBI_PLIC_UART_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_plic_uart)
set(RISCV_OPENSBI_PLIC_UART_SUPERVISOR_ELF_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv11_plic_uart_supervisor.elf)
set(RISCV_OPENSBI_PLIC_UART_DTB_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv11_plic_uart_platform.dtb)
configure_file(${RISCV_OPENSBI_PLIC_UART_FIXTURE_DIR}/supervisor.elf
               ${RISCV_OPENSBI_PLIC_UART_SUPERVISOR_ELF_COPY} COPYONLY)
configure_file(${RISCV_OPENSBI_PLIC_UART_FIXTURE_DIR}/platform.dtb
               ${RISCV_OPENSBI_PLIC_UART_DTB_COPY} COPYONLY)
add_executable(test_riscv_opensbi_plic_uart
    tests/test_riscv_opensbi_plic_uart.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_opensbi_plic_uart PRIVATE bcrypt)
add_test(NAME RiscVOpenSbiPlicUartTests
         COMMAND test_riscv_opensbi_plic_uart
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_OPENSBI_PLIC_UART_SUPERVISOR_ELF_COPY}
                 ${RISCV_OPENSBI_PLIC_UART_DTB_COPY})
if(MSVC)
    target_compile_options(test_riscv_opensbi_plic_uart PRIVATE /W4)
else()
    target_compile_options(test_riscv_opensbi_plic_uart PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-12 authentic OpenSBI dual UART and PLIC arbitration proof.
set(RISCV_DUAL_UART_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_dual_uart)
set(RISCV_DUAL_UART_SUPERVISOR_ELF_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv12_dual_uart_supervisor.elf)
set(RISCV_DUAL_UART_DTB_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv12_dual_uart_platform.dtb)
configure_file(${RISCV_DUAL_UART_FIXTURE_DIR}/supervisor.elf
               ${RISCV_DUAL_UART_SUPERVISOR_ELF_COPY} COPYONLY)
configure_file(${RISCV_DUAL_UART_FIXTURE_DIR}/platform.dtb
               ${RISCV_DUAL_UART_DTB_COPY} COPYONLY)
add_executable(test_riscv_dual_uart_plic
    tests/test_riscv_dual_uart_plic.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_dual_uart_plic PRIVATE bcrypt)
add_test(NAME RiscVDualUartPlicTests
         COMMAND test_riscv_dual_uart_plic
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_DUAL_UART_SUPERVISOR_ELF_COPY}
                 ${RISCV_DUAL_UART_DTB_COPY})
if(MSVC)
    target_compile_options(test_riscv_dual_uart_plic PRIVATE /W4)
else()
    target_compile_options(test_riscv_dual_uart_plic PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-31 isolates one-byte UART RX overrun, guest RBR/LSR behavior, and
# UART0/UART1 source independence in a small production CPU/device regression.
add_executable(test_riscv_uart_rx_overrun
    tests/test_riscv_uart_rx_overrun.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
add_test(NAME RiscVUartRxOverrunTests
         COMMAND test_riscv_uart_rx_overrun
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/uart-controls/$<CONFIG>/riscv31-uart-rx-overrun.json")
if(MSVC)
    target_compile_options(test_riscv_uart_rx_overrun PRIVATE /W4)
else()
    target_compile_options(test_riscv_uart_rx_overrun PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-13 simultaneous OpenSBI TIME, PLIC and independent UART interrupts.
set(RISCV_MIXED_INTERRUPT_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_mixed_interrupts)
set(RISCV_MIXED_INTERRUPT_SUPERVISOR_ELF_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv13_mixed_interrupts_supervisor.elf)
set(RISCV_MIXED_INTERRUPT_DTB_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv13_mixed_interrupts_platform.dtb)
configure_file(${RISCV_MIXED_INTERRUPT_FIXTURE_DIR}/supervisor.elf
               ${RISCV_MIXED_INTERRUPT_SUPERVISOR_ELF_COPY} COPYONLY)
configure_file(${RISCV_MIXED_INTERRUPT_FIXTURE_DIR}/platform.dtb
               ${RISCV_MIXED_INTERRUPT_DTB_COPY} COPYONLY)
add_executable(test_riscv_mixed_interrupts
    tests/test_riscv_mixed_interrupts.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_mixed_interrupts PRIVATE bcrypt)
add_test(NAME RiscVMixedInterruptTests
         COMMAND test_riscv_mixed_interrupts
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_MIXED_INTERRUPT_SUPERVISOR_ELF_COPY}
                 ${RISCV_MIXED_INTERRUPT_DTB_COPY})
if(MSVC)
    target_compile_options(test_riscv_mixed_interrupts PRIVATE /W4)
else()
    target_compile_options(test_riscv_mixed_interrupts PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-14 authentic OpenSBI SSI, three-way supervisor priority, and WFI proof.
set(RISCV_SUPERVISOR_SOFTWARE_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_supervisor_software)
set(RISCV_SUPERVISOR_SOFTWARE_ELF_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv14_supervisor_software.elf)
set(RISCV_SUPERVISOR_SOFTWARE_DTB_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv14_supervisor_software_platform.dtb)
configure_file(${RISCV_SUPERVISOR_SOFTWARE_FIXTURE_DIR}/supervisor.elf
               ${RISCV_SUPERVISOR_SOFTWARE_ELF_COPY} COPYONLY)
configure_file(${RISCV_SUPERVISOR_SOFTWARE_FIXTURE_DIR}/platform.dtb
               ${RISCV_SUPERVISOR_SOFTWARE_DTB_COPY} COPYONLY)
add_executable(test_riscv_supervisor_software_interrupts
    tests/test_riscv_supervisor_software_interrupts.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_supervisor_software_interrupts PRIVATE bcrypt)
add_test(NAME RiscVSupervisorSoftwareInterruptTests
         COMMAND test_riscv_supervisor_software_interrupts
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_SUPERVISOR_SOFTWARE_ELF_COPY}
                 ${RISCV_SUPERVISOR_SOFTWARE_DTB_COPY}
                 ${CMAKE_CURRENT_BINARY_DIR}/riscv14-$<CONFIG>-supervisor-software.trace.log)
if(MSVC)
    target_compile_options(test_riscv_supervisor_software_interrupts PRIVATE /W4)
else()
    target_compile_options(test_riscv_supervisor_software_interrupts PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-15 architectural PMP CSR, matching, privilege, Sv39, atomic, and MMIO tests.
add_executable(test_riscv_pmp
    tests/test_riscv_pmp.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
add_test(NAME RiscVPmpTests COMMAND test_riscv_pmp)
if(MSVC)
    target_compile_options(test_riscv_pmp PRIVATE /W4)
else()
    target_compile_options(test_riscv_pmp PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-15 authentic OpenSBI PMP discovery, firmware isolation, and Sv39 faults.
set(RISCV_OPENSBI_PMP_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_pmp)
set(RISCV_OPENSBI_PMP_SUPERVISOR_ELF_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv15_pmp_supervisor.elf)
configure_file(${RISCV_OPENSBI_PMP_FIXTURE_DIR}/supervisor.elf
               ${RISCV_OPENSBI_PMP_SUPERVISOR_ELF_COPY} COPYONLY)
add_executable(test_riscv_opensbi_pmp
    tests/test_riscv_opensbi_pmp.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_opensbi_pmp PRIVATE bcrypt)
add_test(NAME RiscVOpenSbiPmpTests
         COMMAND test_riscv_opensbi_pmp
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_OPENSBI_PMP_SUPERVISOR_ELF_COPY}
                 ${RISCV_OPENSBI_DTB_COPY})
if(MSVC)
    target_compile_options(test_riscv_opensbi_pmp PRIVATE /W4)
else()
    target_compile_options(test_riscv_opensbi_pmp PRIVATE -Wall -Wextra -Wpedantic)
endif()

# RISCV-16 FDT domain policy validation and guest-executed M-mode PMP changes.
set(RISCV_PMP_TRANSITION_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_pmp_transition)
set(RISCV_PMP_TRANSITION_BIN_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv16_pmp_transition.bin)
set(RISCV_DOMAIN_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_opensbi_domain)
set(RISCV_DOMAIN_SUPERVISOR_ELF_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv16_domain_supervisor.elf)
set(RISCV_DOMAIN_DTB_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv16_domain_platform.dtb)
configure_file(${RISCV_PMP_TRANSITION_FIXTURE_DIR}/transition.bin
               ${RISCV_PMP_TRANSITION_BIN_COPY} COPYONLY)
configure_file(${RISCV_DOMAIN_FIXTURE_DIR}/supervisor.elf
               ${RISCV_DOMAIN_SUPERVISOR_ELF_COPY} COPYONLY)
configure_file(${RISCV_DOMAIN_FIXTURE_DIR}/platform.dtb
               ${RISCV_DOMAIN_DTB_COPY} COPYONLY)

add_executable(test_riscv_pmp_domain_policy
    tests/test_riscv_pmp_domain_policy.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_pmp_domain_policy PRIVATE bcrypt)
add_test(NAME RiscVPmpDomainPolicyTests
         COMMAND test_riscv_pmp_domain_policy
                 ${RISCV_DOMAIN_DTB_COPY}
                 ${RISCV_PMP_TRANSITION_BIN_COPY})

add_executable(test_riscv_opensbi_domain
    tests/test_riscv_opensbi_domain.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_opensbi_domain PRIVATE bcrypt)
add_test(NAME RiscVOpenSbiDomainTests
         COMMAND test_riscv_opensbi_domain
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_DOMAIN_SUPERVISOR_ELF_COPY}
                 ${RISCV_DOMAIN_DTB_COPY}
                 ${CMAKE_CURRENT_BINARY_DIR}/riscv17-$<CONFIG>-opensbi-domain.trace.log)

foreach(riscv16_target IN ITEMS test_riscv_pmp_domain_policy test_riscv_opensbi_domain)
    if(MSVC)
        target_compile_options(${riscv16_target} PRIVATE /W4)
    else()
        target_compile_options(${riscv16_target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

# RISCV-17 verifies the shared memory inventory against actual OpenSBI reports.
# It follows RiscVOpenSbiDomainTests so it reads that run's final FDT/PMP evidence.
add_executable(test_riscv_boot_contract
    tests/test_riscv_boot_contract.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
target_link_libraries(test_riscv_boot_contract PRIVATE bcrypt)
add_test(NAME RiscVBootContractTests
         COMMAND test_riscv_boot_contract
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_DOMAIN_SUPERVISOR_ELF_COPY}
                 ${RISCV_DOMAIN_DTB_COPY}
                 ${CMAKE_CURRENT_BINARY_DIR}/riscv17-$<CONFIG>-opensbi-domain.trace.log)
set_tests_properties(RiscVBootContractTests PROPERTIES
                     DEPENDS RiscVOpenSbiDomainTests)

set(RISCV_PMP_LOCKED_TRANSITION_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_pmp_locked_transition)
set(RISCV_PMP_LOCKED_TRANSITION_BIN_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv17_locked_transition.bin)
configure_file(${RISCV_PMP_LOCKED_TRANSITION_FIXTURE_DIR}/locked_transition.bin
               ${RISCV_PMP_LOCKED_TRANSITION_BIN_COPY} COPYONLY)
add_executable(test_riscv_pmp_contract_transitions
    tests/test_riscv_pmp_contract_transitions.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp
)
add_test(NAME RiscVPmpContractTransitionTests
         COMMAND test_riscv_pmp_contract_transitions
                 ${RISCV_PMP_LOCKED_TRANSITION_BIN_COPY}
                 ${CMAKE_CURRENT_BINARY_DIR}/riscv-pmp-locked-transitions-v1.json)

foreach(riscv17_target IN ITEMS test_riscv_boot_contract
                                test_riscv_pmp_contract_transitions)
    if(MSVC)
        target_compile_options(${riscv17_target} PRIVATE /W4)
    else()
        target_compile_options(${riscv17_target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

# RISCV-18 uses an authentic pinned upstream Linux v6.12 raw Image retained
# outside the source tree; manifest and Linux-specific FDT remain small fixtures.
set(GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv30-artifacts"
    CACHE PATH "Isolated output root for the active RISC-V phase")
set(RISCV_LINUX_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_image)
set(RISCV_LINUX_IMAGE_PATH
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv18-linux-source/Image"
    CACHE FILEPATH "Path to the pinned Linux v6.12 RV64 Image")
set(RISCV_LINUX_VMLINUX_PATH
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv18-linux-source/vmlinux"
    CACHE FILEPATH "Path to the pinned Linux v6.12 RV64 vmlinux")
set(RISCV_LINUX_CONFIG_PATH
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv18-linux-source/linux-v6.12-rv64-nonefi.config"
    CACHE FILEPATH "Path to the pinned Linux v6.12 RV64 .config")
set(RISCV_LINUX_INITRAMFS_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv26-artifacts/inputs-final-v6"
    CACHE PATH "Path to the reproducibly generated RISCV-26 initramfs inputs")
set(RISCV_LINUX_INITRAMFS_PATH
    "${RISCV_LINUX_INITRAMFS_INPUT_DIR}/initramfs.cpio")
set(RISCV_LINUX_INITRAMFS_ELF_PATH
    "${RISCV_LINUX_INITRAMFS_INPUT_DIR}/init.elf")
set(RISCV_LINUX_INITRAMFS_DTB_PATH
    "${RISCV_LINUX_INITRAMFS_INPUT_DIR}/platform-initramfs.dtb")
set(RISCV_LINUX_MANIFEST_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv18-linux-manifest.json)
set(RISCV_LINUX_DTB_COPY
    ${CMAKE_CURRENT_BINARY_DIR}/riscv18-linux-platform.dtb)
configure_file(${RISCV_LINUX_FIXTURE_DIR}/manifest.json
               ${RISCV_LINUX_MANIFEST_COPY} COPYONLY)
configure_file(${RISCV_LINUX_FIXTURE_DIR}/platform.dtb
               ${RISCV_LINUX_DTB_COPY} COPYONLY)

set(RISCV_LINUX_TEST_SOURCES
    src/riscv/riscv_linux_image_loader.cpp
    src/riscv/riscv_elf64_loader.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp)
add_executable(test_riscv_linux_image_loader
    tests/test_riscv_linux_image_loader.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_link_libraries(test_riscv_linux_image_loader PRIVATE bcrypt)
add_test(NAME RiscVLinuxImageLoaderTests
         COMMAND test_riscv_linux_image_loader
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY})

add_executable(test_riscv_linux_image_entry
    tests/test_riscv_linux_image_entry.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_link_libraries(test_riscv_linux_image_entry PRIVATE bcrypt)
add_test(NAME RiscVLinuxImageEntryTests
         COMMAND test_riscv_linux_image_entry
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY}
                 ${CMAKE_CURRENT_BINARY_DIR}/riscv18-$<CONFIG>-artifacts)

add_executable(test_riscv_linux_startup_continuation
    tests/test_riscv_linux_image_entry.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_startup_continuation
                           PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1)
target_link_libraries(test_riscv_linux_startup_continuation PRIVATE bcrypt)
add_test(NAME RiscVLinuxStartupContinuationTests
         COMMAND test_riscv_linux_startup_continuation
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY}
                 ${CMAKE_CURRENT_BINARY_DIR}/riscv20-$<CONFIG>-artifacts
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_CONFIG_PATH})

add_executable(test_riscv_linux_console_continuation
    tests/test_riscv_linux_image_entry.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_console_continuation
    PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1 RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_console_continuation PRIVATE bcrypt)
add_test(NAME RiscVLinuxConsoleContinuationTests
         COMMAND test_riscv_linux_console_continuation
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY}
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/regression/riscv21-console/$<CONFIG>"
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_CONFIG_PATH})

add_executable(test_riscv_linux_boot_continuation
    tests/test_riscv_linux_image_entry.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_boot_continuation
    PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1
            RISCV_LINUX_BOOT_CONTINUATION=1)
target_link_libraries(test_riscv_linux_boot_continuation PRIVATE bcrypt)
add_test(NAME RiscVLinuxBootContinuationTests
         COMMAND test_riscv_linux_boot_continuation
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY}
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/regression/riscv22-boot/$<CONFIG>"
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_CONFIG_PATH}
                 "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv21-artifacts/Release/riscv21-linux-s-mode-uart0-retained.bin")

add_executable(test_riscv_linux_allocator_continuation
    tests/test_riscv_linux_image_entry.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_allocator_continuation
    PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1
            RISCV_LINUX_BOOT_CONTINUATION=1
            RISCV_LINUX_ALLOCATOR_CONTINUATION=1)
target_link_libraries(test_riscv_linux_allocator_continuation PRIVATE bcrypt)
add_test(NAME RiscVLinuxAllocatorContinuationTests
         COMMAND test_riscv_linux_allocator_continuation
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY}
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/regression/riscv23-allocator/$<CONFIG>"
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_CONFIG_PATH}
                 "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv21-artifacts/Release/riscv21-linux-s-mode-uart0-retained.bin")

add_executable(test_riscv_linux_initcall_continuation
    tests/test_riscv_linux_image_entry.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_initcall_continuation
    PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1
            RISCV_LINUX_BOOT_CONTINUATION=1
            RISCV_LINUX_ALLOCATOR_CONTINUATION=1
            RISCV_LINUX_INIT_CONTINUATION=1
            RISCV_LINUX_PHASE25_CONTINUATION=1)
target_link_libraries(test_riscv_linux_initcall_continuation PRIVATE bcrypt)
add_test(NAME RiscVLinuxInitcallContinuationTests
         COMMAND test_riscv_linux_initcall_continuation
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_DTB_COPY}
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/regression/riscv25-initcall/$<CONFIG>"
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_CONFIG_PATH}
                 "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv21-artifacts/Release/riscv21-linux-s-mode-uart0-retained.bin"
                 "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv23-artifacts/Release"
                 "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv24-artifacts/$<CONFIG>")

add_executable(test_riscv_linux_trap_continuation
    tests/test_riscv_linux_trap_continuation.cpp
    src/riscv/riscv_cpu.cpp
    src/riscv/riscv_mmu.cpp
    src/decoder/riscv_decoder.cpp)
target_link_libraries(test_riscv_linux_trap_continuation PRIVATE bcrypt)
add_test(NAME RiscVLinuxTrapContinuationTests
         COMMAND test_riscv_linux_trap_continuation)

add_executable(test_riscv_linux_initcall_observer
    tests/test_riscv_linux_initcall_observer.cpp)
add_test(NAME RiscVLinuxInitcallObserverTests
         COMMAND test_riscv_linux_initcall_observer)

# RISCV-26 independently supplies an external deterministic newc archive and
# observes authentic Linux ELF loading, U-mode retirement, syscalls and UART.
add_executable(test_riscv_linux_initramfs_userspace
    tests/test_riscv_linux_initramfs_userspace.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_initramfs_userspace
    PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1 RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_initramfs_userspace PRIVATE bcrypt)
add_test(NAME RiscVLinuxInitramfsUserspaceTests
         COMMAND test_riscv_linux_initramfs_userspace
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_INITRAMFS_PATH}
                 ${RISCV_LINUX_INITRAMFS_ELF_PATH}
                 ${RISCV_LINUX_INITRAMFS_DTB_PATH}
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/regression/riscv26-initramfs-userspace/$<CONFIG>")

# RISCV-27 uses a separate deterministic initramfs and observes real Linux
# clone, copy-on-write, scheduling, exit, wait4, and UART behavior.
set(RISCV_LINUX_PROCESS_FIXTURE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_process_lifecycle)
set(RISCV_LINUX_PROCESS_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv27-artifacts/inputs"
    CACHE PATH "Path to the reproducibly generated RISCV-27 process fixture")
set(RISCV_LINUX_PROCESS_INITRAMFS_PATH
    "${RISCV_LINUX_PROCESS_INPUT_DIR}/initramfs.cpio")
set(RISCV_LINUX_PROCESS_ELF_PATH
    "${RISCV_LINUX_PROCESS_INPUT_DIR}/init.elf")
set(RISCV_LINUX_PROCESS_DTB_PATH
    "${RISCV_LINUX_PROCESS_INPUT_DIR}/platform-initramfs.dtb")
add_executable(test_riscv_linux_process_lifecycle
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_process_lifecycle
    PRIVATE RISCV_LINUX_STARTUP_CONTINUATION=1 RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_process_lifecycle PRIVATE bcrypt)
add_test(NAME RiscVLinuxProcessLifecycleTests
         COMMAND test_riscv_linux_process_lifecycle
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_PROCESS_INITRAMFS_PATH}
                 ${RISCV_LINUX_PROCESS_ELF_PATH}
                 ${RISCV_LINUX_PROCESS_DTB_PATH}
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/baseline-riscv27/$<CONFIG>")

# RISCV-28 adds a separate static /bin/child ELF and observes Linux execve,
# executable-image replacement, the constructed argv/envp stack, and reaping.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(RISCV_LINUX_EXECVE_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv28-artifacts/inputs"
    CACHE PATH "Path to the reproducibly generated RISCV-28 two-ELF fixture")
add_executable(test_riscv_linux_execve_lifecycle
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_execve_lifecycle
    PRIVATE RISCV28_EXECVE=1 RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_execve_lifecycle PRIVATE bcrypt)
add_test(NAME RiscVLinuxExecveLifecycleTests
         COMMAND test_riscv_linux_execve_lifecycle
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_EXECVE_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_EXECVE_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_EXECVE_INPUT_DIR}/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/baseline-riscv28/$<CONFIG>")
add_test(NAME RiscVLinuxExecveFixtureContractTests
         COMMAND Python3::Interpreter
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_execve/test_fixture_contract.py
                 ${RISCV_LINUX_EXECVE_INPUT_DIR}/child.elf
                 ${RISCV_LINUX_EXECVE_INPUT_DIR}/initramfs.cpio)

# RISCV-29 proves a second clone/reap cycle and recoverable ENOENT execve on
# the still-running child, using a separate fixture and artifact directory.
set(RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv29-artifacts/inputs"
    CACHE PATH "Path to the reproducibly generated RISCV-29 process fixture")
add_executable(test_riscv_linux_process_repeat
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_process_repeat
    PRIVATE RISCV29_REPEAT=1 RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_process_repeat PRIVATE bcrypt)
add_test(NAME RiscVLinuxProcessRepeatTests
         COMMAND test_riscv_linux_process_repeat
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV29/$<CONFIG>")
add_test(NAME RiscVLinuxProcessRepeatFixtureContractTests
         COMMAND Python3::Interpreter
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_process_repeat/test_fixture_contract.py
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/child.elf
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_PROCESS_REPEAT_INPUT_DIR}/initramfs-manifest.json)

# RISCV-30 reuses the authentic Linux initramfs boot harness and production
# UART while a bounded controller supplies byte-at-a-time external input.
set(RISCV_LINUX_SERIAL_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv30-artifacts/inputs"
    CACHE PATH "Path to the reproducibly generated RISCV-30 serial fixture")
add_executable(test_riscv_linux_serial_interaction
    tests/test_riscv_linux_initramfs_userspace.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_serial_interaction
    PRIVATE RISCV30_SERIAL_INTERACTION=1 RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_serial_interaction PRIVATE bcrypt)
add_test(NAME RiscVLinuxSerialInteractionTests
         COMMAND test_riscv_linux_serial_interaction
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_SERIAL_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_SERIAL_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_SERIAL_INPUT_DIR}/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV30/$<CONFIG>")
add_test(NAME RiscVLinuxSerialFixtureContractTests
         COMMAND Python3::Interpreter
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_serial_console/test_fixture_contract.py
                 ${RISCV_LINUX_SERIAL_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_SERIAL_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_SERIAL_INPUT_DIR}/initramfs-manifest.json)

# RISCV-31 keeps the accepted RISCV-30 fixture and outputs separate while the
# same Linux continuation harness records canonical read and buffer boundaries.
set(RISCV_LINUX_TTY_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv31-artifacts/inputs"
    CACHE PATH "Path to the reproducibly generated RISCV-31 TTY fixture")
add_executable(test_riscv_linux_tty_robustness
    tests/test_riscv_linux_initramfs_userspace.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_tty_robustness
    PRIVATE RISCV30_SERIAL_INTERACTION=1 RISCV31_TTY_ROBUSTNESS=1
            RISCV_LINUX_STARTUP_CONTINUATION=1 RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_tty_robustness PRIVATE bcrypt)
add_test(NAME RiscVLinuxTtyRobustnessTests
         COMMAND test_riscv_linux_tty_robustness
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_TTY_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_TTY_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_TTY_INPUT_DIR}/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV31/$<CONFIG>")
add_test(NAME RiscVLinuxTtyRobustnessFixtureContractTests
         COMMAND Python3::Interpreter
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_tty_robustness/test_fixture_contract.py
                 ${RISCV_LINUX_TTY_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_TTY_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_TTY_INPUT_DIR}/initramfs-manifest.json)

# RISCV-32 connects the accepted canonical TTY path to repeated authentic
# Linux clone/execve/wait4 lifecycles using a separate two-ELF initramfs.
set(RISCV_LINUX_COMMAND_INPUT_DIR
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-riscv32-artifacts/inputs"
    CACHE PATH "Path to the reproducibly generated RISCV-32 command fixture")
add_executable(test_riscv_linux_command_launcher
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_command_launcher
    PRIVATE RISCV32_COMMAND_LAUNCHER=1 RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_command_launcher PRIVATE bcrypt)
add_test(NAME RiscVLinuxCommandLauncherTests
         COMMAND test_riscv_linux_command_launcher
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV32/$<CONFIG>")
add_test(NAME RiscVLinuxCommandLauncherFixtureContractTests
         COMMAND Python3::Interpreter
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_command_launcher/test_fixture_contract.py
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/init.elf
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/child.elf
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/initramfs.cpio
                 ${RISCV_LINUX_COMMAND_INPUT_DIR}/initramfs-manifest.json
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/temporary/fixture-contract-$<CONFIG>")
add_executable(test_riscv_linux_command_launcher_observer
    tests/test_riscv_linux_command_launcher_observer.cpp)
add_test(NAME RiscVLinuxCommandLauncherObserverTests
         COMMAND test_riscv_linux_command_launcher_observer)

# RISCV-33 uses independent per-configuration inputs and evidence.
set(RISCV_LINUX_FILESYSTEM_INPUT_DIR
    "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/inputs"
    CACHE PATH "Path to RISCV-33 per-configuration filesystem fixtures")
add_executable(test_riscv_linux_filesystem_console
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_filesystem_console
    PRIVATE RISCV33_FILESYSTEM_CONSOLE=1 RISCV_LINUX_STARTUP_CONTINUATION=1
            RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_filesystem_console PRIVATE bcrypt)
add_test(NAME RiscVLinuxFilesystemConsoleTests
         COMMAND test_riscv_linux_filesystem_console
                 ${RISCV_OPENSBI_FW_BIN_COPY}
                 ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH}
                 ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH}
                 ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_FILESYSTEM_INPUT_DIR}/$<CONFIG>/initramfs.cpio
                 ${RISCV_LINUX_FILESYSTEM_INPUT_DIR}/$<CONFIG>/init.elf
                 ${RISCV_LINUX_FILESYSTEM_INPUT_DIR}/$<CONFIG>/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV33/$<CONFIG>")
add_test(NAME RiscVLinuxFilesystemFixtureContractTests
         COMMAND Python3::Interpreter -B
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_filesystem_console/test_fixture_contract.py
                 ${RISCV_LINUX_FILESYSTEM_INPUT_DIR}/$<CONFIG>
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/temporary/fixture-contract-$<CONFIG>")
add_executable(test_riscv_linux_filesystem_observer
    tests/test_riscv_linux_filesystem_observer.cpp)
add_test(NAME RiscVLinuxFilesystemObserverTests
         COMMAND test_riscv_linux_filesystem_observer)

# RISCV-34 keeps the RISCV-33 launcher and adds a bounded writable workload.
set(RISCV_LINUX_WRITABLE_INPUT_DIR "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/inputs"
    CACHE PATH "Path to RISCV-34 per-configuration writable fixtures")
add_executable(test_riscv_linux_writable_filesystem
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_writable_filesystem
    PRIVATE RISCV33_FILESYSTEM_CONSOLE=1 RISCV34_WRITABLE_FILESYSTEM=1
            RISCV_LINUX_STARTUP_CONTINUATION=1 RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_writable_filesystem PRIVATE bcrypt)
add_test(NAME RiscVLinuxWritableFilesystemTests
         COMMAND test_riscv_linux_writable_filesystem
                 ${RISCV_OPENSBI_FW_BIN_COPY} ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH} ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH} ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_WRITABLE_INPUT_DIR}/$<CONFIG>/initramfs.cpio
                 ${RISCV_LINUX_WRITABLE_INPUT_DIR}/$<CONFIG>/init.elf
                 ${RISCV_LINUX_WRITABLE_INPUT_DIR}/$<CONFIG>/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV34/$<CONFIG>")
add_test(NAME RiscVLinuxWritableFixtureContractTests
         COMMAND Python3::Interpreter -B
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_writable_filesystem/test_fixture_contract.py
                 ${RISCV_LINUX_WRITABLE_INPUT_DIR}/$<CONFIG>
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/temporary/writable-contract-$<CONFIG>")

# RISCV-35 qualifies metadata and rename on the live initramfs.
set(RISCV_LINUX_METADATA_INPUT_DIR "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/inputs"
    CACHE PATH "Path to RISCV-35 per-configuration metadata fixtures")
add_executable(test_riscv_linux_file_metadata
    tests/test_riscv_linux_process_lifecycle.cpp
    src/riscv/riscv_initramfs_contract.cpp
    ${RISCV_LINUX_TEST_SOURCES})
target_compile_definitions(test_riscv_linux_file_metadata
    PRIVATE RISCV33_FILESYSTEM_CONSOLE=1 RISCV35_FILE_METADATA=1
            RISCV_LINUX_STARTUP_CONTINUATION=1 RISCV_LINUX_CONSOLE_CONTINUATION=1)
target_link_libraries(test_riscv_linux_file_metadata PRIVATE bcrypt)
add_test(NAME RiscVLinuxFileMetadataTests
         COMMAND test_riscv_linux_file_metadata
                 ${RISCV_OPENSBI_FW_BIN_COPY} ${RISCV_OPENSBI_FW_ELF_COPY}
                 ${RISCV_LINUX_IMAGE_PATH} ${RISCV_LINUX_MANIFEST_COPY}
                 ${RISCV_LINUX_CONFIG_PATH} ${RISCV_LINUX_VMLINUX_PATH}
                 ${RISCV_LINUX_METADATA_INPUT_DIR}/$<CONFIG>/initramfs.cpio
                 ${RISCV_LINUX_METADATA_INPUT_DIR}/$<CONFIG>/init.elf
                 ${RISCV_LINUX_METADATA_INPUT_DIR}/$<CONFIG>/platform-initramfs.dtb
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/RISCV35/$<CONFIG>")
add_test(NAME RiscVLinuxMetadataFixtureContractTests
         COMMAND Python3::Interpreter -B
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/riscv_linux_file_metadata/test_fixture_contract.py
                 ${RISCV_LINUX_METADATA_INPUT_DIR}/$<CONFIG>
                 "${GUIDEXOS_RISCV_PHASE_ARTIFACTS_ROOT}/temporary/metadata-contract-$<CONFIG>")

# RISCV-36 records the current block-storage boundary for authentic Linux.
add_test(NAME RiscVLinuxStorageFrontierContractTests
         COMMAND Python3::Interpreter -B
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_riscv_linux_storage_frontier.py
                 ${CMAKE_CURRENT_SOURCE_DIR}
                 ${RISCV_LINUX_CONFIG_PATH})

foreach(riscv18_target IN ITEMS test_riscv_linux_image_loader
                                test_riscv_linux_image_entry
                                test_riscv_linux_startup_continuation
                                test_riscv_linux_console_continuation
                                test_riscv_linux_boot_continuation
                                test_riscv_linux_allocator_continuation
                                test_riscv_linux_initcall_continuation
                                test_riscv_linux_trap_continuation
                                test_riscv_linux_serial_interaction)
    if(MSVC)
        target_compile_options(${riscv18_target} PRIVATE /W4)
    else()
        target_compile_options(${riscv18_target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

if(MSVC)
    target_compile_options(test_riscv_linux_tty_robustness PRIVATE /W4)
else()
    target_compile_options(test_riscv_linux_tty_robustness PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_linux_command_launcher PRIVATE /W4)
    target_compile_options(test_riscv_linux_command_launcher_observer PRIVATE /W4)
else()
    target_compile_options(test_riscv_linux_command_launcher PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(test_riscv_linux_command_launcher_observer PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_linux_initramfs_userspace PRIVATE /W4)
else()
    target_compile_options(test_riscv_linux_initramfs_userspace PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_linux_process_lifecycle PRIVATE /W4)
else()
    target_compile_options(test_riscv_linux_process_lifecycle PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_linux_execve_lifecycle PRIVATE /W4)
else()
    target_compile_options(test_riscv_linux_execve_lifecycle PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_linux_process_repeat PRIVATE /W4)
else()
    target_compile_options(test_riscv_linux_process_repeat PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_sv39 PRIVATE /W4)
else()
    target_compile_options(test_riscv_sv39 PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_interrupt_timer PRIVATE /W4)
else()
    target_compile_options(test_riscv_interrupt_timer PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
    target_compile_options(test_riscv_sbi_time PRIVATE /W4)
else()
    target_compile_options(test_riscv_sbi_time PRIVATE -Wall -Wextra -Wpedantic)
endif()
