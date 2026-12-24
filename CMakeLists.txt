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
    src/loongarch64/loongarch64.cpp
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
    include/loongarch64.h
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

# LA64 foundational arithmetic qualification through the existing ISA plugin,
# CPU::step(), and VirtualMachine::step() execution path.
add_executable(test_loongarch64
    tests/test_loongarch64.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_loongarch64 PRIVATE ws2_32)
endif()
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/arithmetic.bin" LA64_FIXTURE_BIN_PATH)
target_compile_definitions(test_loongarch64 PRIVATE LA64_FIXTURE_BIN_PATH="${LA64_FIXTURE_BIN_PATH}")
if(MSVC)
    target_compile_options(test_loongarch64 PRIVATE /W4)
else()
    target_compile_options(test_loongarch64 PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64Qualification COMMAND test_loongarch64)

# LOONGARCH-2 control-flow, execute-permission, and production VM checkpoint
# qualification. The independently assembled fixture is pinned as raw bytes.
add_executable(test_loongarch64_control_flow
    tests/test_loongarch64_control_flow.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_loongarch64_control_flow PRIVATE ws2_32)
endif()
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/control-flow.bin" LA64_CONTROL_FLOW_FIXTURE_BIN_PATH)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/branch-bounds.bin" LA64_BRANCH_BOUNDS_FIXTURE_BIN_PATH)
set(LA64_PHASE2_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch2-evidence" CACHE PATH
    "Directory for LOONGARCH-2 qualification traces and checkpoint evidence")
file(MAKE_DIRECTORY "${LA64_PHASE2_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE2_EVIDENCE_DIR}" LA64_PHASE2_EVIDENCE_DIR)
target_compile_definitions(test_loongarch64_control_flow PRIVATE
    LA64_CONTROL_FLOW_FIXTURE_BIN_PATH="${LA64_CONTROL_FLOW_FIXTURE_BIN_PATH}"
    LA64_BRANCH_BOUNDS_FIXTURE_BIN_PATH="${LA64_BRANCH_BOUNDS_FIXTURE_BIN_PATH}"
    LA64_PHASE2_EVIDENCE_DIR="${LA64_PHASE2_EVIDENCE_DIR}"
)
if(MSVC)
    target_compile_options(test_loongarch64_control_flow PRIVATE /W4)
else()
    target_compile_options(test_loongarch64_control_flow PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64ControlFlowQualification COMMAND test_loongarch64_control_flow)

# LOONGARCH-3 scalar data accesses, memory-backed application, and replay.
add_executable(test_loongarch64_memory
    tests/test_loongarch64_memory.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_loongarch64_memory PRIVATE ws2_32)
endif()
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/memory-ops.bin"
    LA64_MEMORY_OPS_FIXTURE_BIN_PATH)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/memory-backed.bin"
    LA64_MEMORY_BACKED_FIXTURE_BIN_PATH)
set(LA64_PHASE3_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch3-evidence" CACHE PATH
    "Directory for LOONGARCH-3 traces and checkpoint evidence")
file(MAKE_DIRECTORY "${LA64_PHASE3_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE3_EVIDENCE_DIR}" LA64_PHASE3_EVIDENCE_DIR)
target_compile_definitions(test_loongarch64_memory PRIVATE
    LA64_MEMORY_OPS_FIXTURE_BIN_PATH="${LA64_MEMORY_OPS_FIXTURE_BIN_PATH}"
    LA64_MEMORY_BACKED_FIXTURE_BIN_PATH="${LA64_MEMORY_BACKED_FIXTURE_BIN_PATH}"
    LA64_PHASE3_EVIDENCE_DIR="${LA64_PHASE3_EVIDENCE_DIR}"
)
if(MSVC)
    target_compile_options(test_loongarch64_memory PRIVATE /W4)
else()
    target_compile_options(test_loongarch64_memory PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64MemoryQualification COMMAND test_loongarch64_memory)

# LOONGARCH-4 integer operations and production replay qualification.
add_executable(test_loongarch64_integer
    tests/test_loongarch64_integer.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_loongarch64_integer PRIVATE ws2_32)
endif()
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/integer-ops.bin" LA64_INTEGER_OPS_PATH)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/integer-transform.bin" LA64_INTEGER_PROGRAM_PATH)
set(LA64_PHASE4_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch4-evidence" CACHE PATH
    "Directory for LOONGARCH-4 traces and checkpoints")
file(MAKE_DIRECTORY "${LA64_PHASE4_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE4_EVIDENCE_DIR}" LA64_PHASE4_EVIDENCE_DIR)
target_compile_definitions(test_loongarch64_integer PRIVATE
    LA64_INTEGER_OPS_PATH="${LA64_INTEGER_OPS_PATH}"
    LA64_INTEGER_PROGRAM_PATH="${LA64_INTEGER_PROGRAM_PATH}"
    LA64_PHASE4_EVIDENCE_DIR="${LA64_PHASE4_EVIDENCE_DIR}"
)
if(MSVC)
    target_compile_options(test_loongarch64_integer PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_loongarch64_integer PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64IntegerQualification COMMAND test_loongarch64_integer)

# LOONGARCH-5 comparisons, scaled arithmetic and conditional masking.
add_executable(test_loongarch64_compare
    tests/test_loongarch64_compare.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)
if(WIN32)
    target_link_libraries(test_loongarch64_compare PRIVATE ws2_32)
endif()
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/compare-ops.bin" LA64_COMPARE_OPS_PATH)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/compare-registers.bin" LA64_COMPARE_REGISTERS_PATH)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/compare-workload.bin" LA64_COMPARE_PROGRAM_PATH)
set(LA64_PHASE5_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch5-evidence" CACHE PATH
    "Directory for LOONGARCH-5 traces and checkpoints")
file(MAKE_DIRECTORY "${LA64_PHASE5_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE5_EVIDENCE_DIR}" LA64_PHASE5_EVIDENCE_DIR)
target_compile_definitions(test_loongarch64_compare PRIVATE
    LA64_COMPARE_OPS_PATH="${LA64_COMPARE_OPS_PATH}"
    LA64_COMPARE_REGISTERS_PATH="${LA64_COMPARE_REGISTERS_PATH}"
    LA64_COMPARE_PROGRAM_PATH="${LA64_COMPARE_PROGRAM_PATH}"
    LA64_PHASE5_EVIDENCE_DIR="${LA64_PHASE5_EVIDENCE_DIR}"
)
if(MSVC)
    target_compile_options(test_loongarch64_compare PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_loongarch64_compare PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64CompareQualification COMMAND test_loongarch64_compare)

# LOONGARCH-6 multiplication, division and remainder qualification.
add_executable(test_loongarch64_multiply_divide
    tests/test_loongarch64_multiply_divide.cpp ${ALL_SOURCES} ${HEADERS})
if(WIN32)
    target_link_libraries(test_loongarch64_multiply_divide PRIVATE ws2_32)
endif()
set(LA64_PHASE6_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch6-evidence" CACHE PATH "LOONGARCH-6 evidence")
file(MAKE_DIRECTORY "${LA64_PHASE6_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE6_EVIDENCE_DIR}" LA64_PHASE6_EVIDENCE_DIR)
foreach(kind OPS REGISTERS PROBE PROGRAM)
    if(kind STREQUAL "PROGRAM")
        set(name workload)
    else()
        string(TOLOWER "${kind}" name)
    endif()
    if(kind STREQUAL "PROBE")
        set(path "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/multiply-divide-probe.bin")
    else()
        set(path "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/multiply-divide-${name}.bin")
    endif()
    file(TO_CMAKE_PATH "${path}" LA64_MULDIV_${kind}_PATH)
endforeach()
target_compile_definitions(test_loongarch64_multiply_divide PRIVATE
    LA64_MULDIV_OPS_PATH="${LA64_MULDIV_OPS_PATH}"
    LA64_MULDIV_REGISTERS_PATH="${LA64_MULDIV_REGISTERS_PATH}"
    LA64_MULDIV_PROBE_PATH="${LA64_MULDIV_PROBE_PATH}"
    LA64_MULDIV_PROGRAM_PATH="${LA64_MULDIV_PROGRAM_PATH}"
    LA64_PHASE6_EVIDENCE_DIR="${LA64_PHASE6_EVIDENCE_DIR}")
if(MSVC)
    target_compile_options(test_loongarch64_multiply_divide PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_loongarch64_multiply_divide PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64MultiplyDivideQualification COMMAND test_loongarch64_multiply_divide)

# LOONGARCH-7 bit counting and bit-field operations.
add_executable(test_loongarch64_bits tests/test_loongarch64_bits.cpp ${ALL_SOURCES} ${HEADERS})
if(WIN32)
    target_link_libraries(test_loongarch64_bits PRIVATE ws2_32)
endif()
set(LA64_PHASE7_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch7-evidence" CACHE PATH "LOONGARCH-7 evidence")
file(MAKE_DIRECTORY "${LA64_PHASE7_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE7_EVIDENCE_DIR}" LA64_PHASE7_EVIDENCE_DIR)
foreach(kind OPS REGISTERS BOUNDS PROBE PROGRAM)
    if(kind STREQUAL "PROGRAM")
        set(name workload)
    else()
        string(TOLOWER "${kind}" name)
    endif()
    file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/loongarch64/bit-${name}.bin" LA64_BIT_${kind}_PATH)
    target_compile_definitions(test_loongarch64_bits PRIVATE "LA64_BIT_${kind}_PATH=\"${LA64_BIT_${kind}_PATH}\"")
endforeach()
target_compile_definitions(test_loongarch64_bits PRIVATE "LA64_PHASE7_EVIDENCE_DIR=\"${LA64_PHASE7_EVIDENCE_DIR}\"")
if(MSVC)
    target_compile_options(test_loongarch64_bits PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_loongarch64_bits PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64BitQualification COMMAND test_loongarch64_bits)

# LOONGARCH-8 sign extension and byte selection.
add_executable(test_loongarch64_sign_bytepick tests/test_loongarch64_sign_bytepick.cpp ${ALL_SOURCES} ${HEADERS})
set(LA64_PHASE8_EVIDENCE_DIR "${CMAKE_BINARY_DIR}/loongarch8-evidence" CACHE PATH "LOONGARCH-8 evidence")
file(MAKE_DIRECTORY "${LA64_PHASE8_EVIDENCE_DIR}")
file(TO_CMAKE_PATH "${LA64_PHASE8_EVIDENCE_DIR}" LA64_PHASE8_EVIDENCE_DIR)
target_compile_definitions(test_loongarch64_sign_bytepick PRIVATE
    LA64_PHASE8_EVIDENCE_DIR="${LA64_PHASE8_EVIDENCE_DIR}")
set(LA64_PHASE7_DISK_CHECKPOINT
    "E:/CodexArtifacts/guideXOS_Hypervisor/phase-loongarch7-c71f937-20261222/debug-evidence7/bit-replay-1.vmckpt"
    CACHE FILEPATH "Historical LOONGARCH-7 checkpoint for backward-compatibility replay")
if(EXISTS "${LA64_PHASE7_DISK_CHECKPOINT}")
    file(TO_CMAKE_PATH "${LA64_PHASE7_DISK_CHECKPOINT}" LA64_PHASE7_DISK_CHECKPOINT)
    target_compile_definitions(test_loongarch64_sign_bytepick PRIVATE
        LA64_PHASE7_DISK_CHECKPOINT="${LA64_PHASE7_DISK_CHECKPOINT}")
endif()
if(WIN32)
    target_link_libraries(test_loongarch64_sign_bytepick PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(test_loongarch64_sign_bytepick PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_loongarch64_sign_bytepick PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
endif()
add_test(NAME LoongArch64SignBytepickQualification COMMAND test_loongarch64_sign_bytepick)
if(EXISTS "${LA64_PHASE7_DISK_CHECKPOINT}")
    set_tests_properties(LoongArch64SignBytepickQualification PROPERTIES
        ENVIRONMENT "LA64_HISTORICAL_CHECKPOINT=${LA64_PHASE7_DISK_CHECKPOINT}")
endif()

if(MSVC)
else()
endif()

# Add to the test suite
