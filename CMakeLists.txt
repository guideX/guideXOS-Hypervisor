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
    src/isa/AMD64ISAPlugin.cpp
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
    include/AMD64ISAPlugin.h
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

if(WIN32)
    target_link_libraries(test_cpu_execution PRIVATE ws2_32)
endif()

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

# AMD64-1 controlled 64-bit execution and production VM qualification.
add_executable(test_amd64
    tests/test_amd64.cpp
    tests/test_amd64_memory.cpp
    tests/test_amd64_control.cpp
    tests/test_amd64_immediate.cpp
    tests/test_amd64_register_memory.cpp
    tests/test_amd64_shift_rotate.cpp
    tests/test_amd64_double_shift.cpp
    tests/test_amd64_bit_test.cpp
    ${ALL_SOURCES}
    ${HEADERS}
)

if(WIN32)
    target_link_libraries(test_amd64 PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(test_amd64 PRIVATE /W4)
else()
    target_compile_options(test_amd64 PRIVATE -Wall -Wextra -Wpedantic)
endif()

find_program(AMD64_NASM_EXECUTABLE nasm)
if(AMD64_NASM_EXECUTABLE)
    set(AMD64_FIXTURE_DIR ${CMAKE_BINARY_DIR}/amd64)
    set(AMD64_FIXTURE_BIN ${AMD64_FIXTURE_DIR}/phase1_fixture.bin)
    set(AMD64_FIXTURE_OBJ ${AMD64_FIXTURE_DIR}/phase1_fixture.obj)
    set(AMD64_WRAPPER_OBJ ${AMD64_FIXTURE_DIR}/phase1_wrapper.obj)
    add_custom_command(
        OUTPUT ${AMD64_FIXTURE_BIN} ${AMD64_FIXTURE_OBJ} ${AMD64_WRAPPER_OBJ}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${AMD64_FIXTURE_DIR}
        COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -o ${AMD64_FIXTURE_BIN} amd64_phase1_bin.asm
        COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${AMD64_FIXTURE_OBJ} amd64_phase1_fixture.asm
        COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${AMD64_WRAPPER_OBJ} amd64_phase1_wrapper.asm
        DEPENDS
            ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase1_bin.asm
            ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase1_fixture.asm
            ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase1_wrapper.asm
            ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase1_body.inc
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tests/fixtures
        VERBATIM
        COMMENT "Assembling AMD64-1 independent reference fixture"
    )
    add_custom_target(amd64_qualification_fixture
        DEPENDS ${AMD64_FIXTURE_BIN} ${AMD64_FIXTURE_OBJ} ${AMD64_WRAPPER_OBJ})
    target_sources(test_amd64 PRIVATE ${AMD64_FIXTURE_OBJ} ${AMD64_WRAPPER_OBJ})
    add_dependencies(test_amd64 amd64_qualification_fixture)
    file(TO_CMAKE_PATH "${AMD64_FIXTURE_BIN}" AMD64_FIXTURE_BIN_DEFINE)
    file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase1_fixture.bin" AMD64_CHECKED_FIXTURE_DEFINE)
    target_compile_definitions(test_amd64 PRIVATE
        GUIDE_XOS_HAS_AMD64_NATIVE_REFERENCE=1
        GUIDE_XOS_AMD64_FIXTURE_PATH="${AMD64_FIXTURE_BIN_DEFINE}"
        GUIDE_XOS_AMD64_CHECKED_FIXTURE_PATH="${AMD64_CHECKED_FIXTURE_DEFINE}")
    if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(PHASE2_BIN ${AMD64_FIXTURE_DIR}/phase2_fixture.bin)
        set(PHASE2_NATIVE ${AMD64_FIXTURE_DIR}/phase2_native.obj)
        set(PHASE2_WRAPPER ${AMD64_FIXTURE_DIR}/phase2_wrapper.obj)
        add_custom_command(
            OUTPUT ${PHASE2_BIN} ${PHASE2_NATIVE} ${PHASE2_WRAPPER}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -o ${PHASE2_BIN} amd64_phase2_bin.asm
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE2_NATIVE} amd64_phase2_native.asm
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE2_WRAPPER} amd64_phase2_wrapper.asm
            DEPENDS tests/fixtures/amd64_phase2_bin.asm tests/fixtures/amd64_phase2_native.asm
                    tests/fixtures/amd64_phase2_wrapper.asm tests/fixtures/amd64_phase2_body.inc
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tests/fixtures VERBATIM)
        add_custom_target(amd64_phase2_fixture DEPENDS ${PHASE2_BIN} ${PHASE2_NATIVE} ${PHASE2_WRAPPER})
        add_dependencies(test_amd64 amd64_phase2_fixture)
        target_sources(test_amd64 PRIVATE ${PHASE2_NATIVE} ${PHASE2_WRAPPER})
        set(PHASE4_NATIVE ${AMD64_FIXTURE_DIR}/phase4_native.obj)
        add_custom_command(OUTPUT ${PHASE4_NATIVE}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE4_NATIVE}
                ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase4_native.asm
            DEPENDS tests/fixtures/amd64_phase4_native.asm VERBATIM)
        add_custom_target(amd64_phase4_native DEPENDS ${PHASE4_NATIVE})
        add_dependencies(test_amd64 amd64_phase4_native)
        target_sources(test_amd64 PRIVATE ${PHASE4_NATIVE})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE4_NATIVE=1)
        set(PHASE7_NATIVE ${AMD64_FIXTURE_DIR}/phase7_native.obj)
        add_custom_command(OUTPUT ${PHASE7_NATIVE}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE7_NATIVE}
                ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase7_native.asm
            DEPENDS tests/fixtures/amd64_phase7_native.asm VERBATIM)
        add_custom_target(amd64_phase7_native DEPENDS ${PHASE7_NATIVE})
        add_dependencies(test_amd64 amd64_phase7_native)
        target_sources(test_amd64 PRIVATE ${PHASE7_NATIVE})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE7_NATIVE=1)
        set(PHASE8_NATIVE ${AMD64_FIXTURE_DIR}/phase8_native.obj)
        add_custom_command(OUTPUT ${PHASE8_NATIVE}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE8_NATIVE}
                ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase8_native.asm
            DEPENDS tests/fixtures/amd64_phase8_native.asm VERBATIM)
        add_custom_target(amd64_phase8_native DEPENDS ${PHASE8_NATIVE})
        add_dependencies(test_amd64 amd64_phase8_native)
        target_sources(test_amd64 PRIVATE ${PHASE8_NATIVE})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE8_NATIVE=1)
        foreach(workload RANGE 0 6)
            set(source ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase8_workloads.asm)
            set(binary ${AMD64_FIXTURE_DIR}/phase8_${workload}.bin)
            set(object ${AMD64_FIXTURE_DIR}/phase8_${workload}.obj)
            add_custom_command(OUTPUT ${binary} ${object}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -DAMD64_CASE=${workload} -o ${binary} ${source}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -DAMD64_NATIVE=1 -DAMD64_CASE=${workload}
                    -o ${object} ${source}
                DEPENDS ${source} VERBATIM)
            list(APPEND PHASE8_WORKLOAD_OBJECTS ${object})
            list(APPEND PHASE8_WORKLOAD_OUTPUTS ${binary} ${object})
        endforeach()
        add_custom_target(amd64_phase8_workloads DEPENDS ${PHASE8_WORKLOAD_OUTPUTS})
        add_dependencies(test_amd64 amd64_phase8_workloads)
        target_sources(test_amd64 PRIVATE ${PHASE8_WORKLOAD_OBJECTS})
        set(PHASE6_NATIVE ${AMD64_FIXTURE_DIR}/phase6_native.obj)
        add_custom_command(OUTPUT ${PHASE6_NATIVE}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE6_NATIVE}
                ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase6_native.asm
            DEPENDS tests/fixtures/amd64_phase6_native.asm VERBATIM)
        add_custom_target(amd64_phase6_native DEPENDS ${PHASE6_NATIVE})
        add_dependencies(test_amd64 amd64_phase6_native)
        target_sources(test_amd64 PRIVATE ${PHASE6_NATIVE})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE6_NATIVE=1)
        set(PHASE5_NATIVE ${AMD64_FIXTURE_DIR}/phase5_native.obj)
        add_custom_command(OUTPUT ${PHASE5_NATIVE}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE5_NATIVE}
                ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase5_native.asm
            DEPENDS tests/fixtures/amd64_phase5_native.asm VERBATIM)
        add_custom_target(amd64_phase5_native DEPENDS ${PHASE5_NATIVE})
        add_dependencies(test_amd64 amd64_phase5_native)
        target_sources(test_amd64 PRIVATE ${PHASE5_NATIVE})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE5_NATIVE=1)
        foreach(workload RANGE 0 6)
            set(source ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase7_workloads.asm)
            set(binary ${AMD64_FIXTURE_DIR}/phase7_${workload}.bin)
            set(object ${AMD64_FIXTURE_DIR}/phase7_${workload}.obj)
            add_custom_command(OUTPUT ${binary} ${object}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -DAMD64_CASE=${workload} -o ${binary} ${source}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -DAMD64_NATIVE=1 -DAMD64_CASE=${workload}
                    -o ${object} ${source}
                DEPENDS ${source} VERBATIM)
            list(APPEND PHASE7_OBJECTS ${object})
            list(APPEND PHASE7_OUTPUTS ${binary} ${object})
        endforeach()
        add_custom_target(amd64_phase7_workloads DEPENDS ${PHASE7_OUTPUTS})
        add_dependencies(test_amd64 amd64_phase7_workloads)
        target_sources(test_amd64 PRIVATE ${PHASE7_OBJECTS})
        foreach(workload RANGE 0 6)
            set(source ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase6_workloads.asm)
            set(binary ${AMD64_FIXTURE_DIR}/phase6_${workload}.bin)
            set(object ${AMD64_FIXTURE_DIR}/phase6_${workload}.obj)
            add_custom_command(OUTPUT ${binary} ${object}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -DAMD64_CASE=${workload} -o ${binary} ${source}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -DAMD64_NATIVE=1 -DAMD64_CASE=${workload}
                    -o ${object} ${source}
                DEPENDS ${source} VERBATIM)
            list(APPEND PHASE6_OBJECTS ${object})
            list(APPEND PHASE6_OUTPUTS ${binary} ${object})
        endforeach()
        add_custom_target(amd64_phase6_workloads DEPENDS ${PHASE6_OUTPUTS})
        add_dependencies(test_amd64 amd64_phase6_workloads)
        target_sources(test_amd64 PRIVATE ${PHASE6_OBJECTS})
        foreach(workload RANGE 0 5)
            set(source ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase5_workloads.asm)
            set(binary ${AMD64_FIXTURE_DIR}/phase5_${workload}.bin)
            set(object ${AMD64_FIXTURE_DIR}/phase5_${workload}.obj)
            add_custom_command(OUTPUT ${binary} ${object}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -DAMD64_CASE=${workload} -o ${binary} ${source}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -DAMD64_NATIVE=1 -DAMD64_CASE=${workload}
                    -o ${object} ${source}
                DEPENDS ${source} VERBATIM)
            list(APPEND PHASE5_OBJECTS ${object})
            list(APPEND PHASE5_OUTPUTS ${binary} ${object})
        endforeach()
        add_custom_target(amd64_phase5_workloads DEPENDS ${PHASE5_OUTPUTS})
        add_dependencies(test_amd64 amd64_phase5_workloads)
        target_sources(test_amd64 PRIVATE ${PHASE5_OBJECTS})
        foreach(workload loop stack multi memory flags)
            set(source ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase4_${workload}.asm)
            set(binary ${AMD64_FIXTURE_DIR}/phase4_${workload}.bin)
            set(object ${AMD64_FIXTURE_DIR}/phase4_${workload}.obj)
            add_custom_command(OUTPUT ${binary} ${object}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -o ${binary} ${source}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -DAMD64_NATIVE=1 -o ${object} ${source}
                DEPENDS ${source} VERBATIM)
            list(APPEND PHASE4_OBJECTS ${object})
            list(APPEND PHASE4_OUTPUTS ${binary} ${object})
        endforeach()
        add_custom_target(amd64_phase4_workloads DEPENDS ${PHASE4_OUTPUTS})
        add_dependencies(test_amd64 amd64_phase4_workloads)
        target_sources(test_amd64 PRIVATE ${PHASE4_OBJECTS})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE4_DIR="${AMD64_FIXTURE_DIR}")
        set(PHASE3_OBJECTS)
        set(PHASE3_OUTPUTS)
        foreach(workload array nested recursive alias)
            set(source ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase3_${workload}.asm)
            set(binary ${AMD64_FIXTURE_DIR}/phase3_${workload}.bin)
            set(object ${AMD64_FIXTURE_DIR}/phase3_${workload}.obj)
            add_custom_command(OUTPUT ${binary} ${object}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -o ${binary} ${source}
                COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -DAMD64_NATIVE=1 -o ${object} ${source}
                DEPENDS ${source} VERBATIM)
            list(APPEND PHASE3_OBJECTS ${object})
            list(APPEND PHASE3_OUTPUTS ${binary} ${object})
        endforeach()
        set(PHASE3_WRAPPER ${AMD64_FIXTURE_DIR}/phase3_wrapper.obj)
        add_custom_command(OUTPUT ${PHASE3_WRAPPER}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f win64 -o ${PHASE3_WRAPPER}
                ${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase3_wrapper.asm
            DEPENDS tests/fixtures/amd64_phase3_wrapper.asm VERBATIM)
        add_custom_target(amd64_phase3_fixture DEPENDS ${PHASE3_OUTPUTS} ${PHASE3_WRAPPER})
        add_dependencies(test_amd64 amd64_phase3_fixture)
        target_sources(test_amd64 PRIVATE ${PHASE3_OBJECTS} ${PHASE3_WRAPPER})
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE3_NATIVE=1
            GUIDE_XOS_AMD64_PHASE3_DIR="${AMD64_FIXTURE_DIR}"
            GUIDE_XOS_AMD64_PHASE3_CHECKED="${CMAKE_SOURCE_DIR}/tests/fixtures")
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_PHASE2_NATIVE=1
            GUIDE_XOS_AMD64_PHASE2_BIN="${PHASE2_BIN}"
            GUIDE_XOS_AMD64_PHASE2_CHECKED="${CMAKE_SOURCE_DIR}/tests/fixtures/amd64_phase2_fixture.bin")
    endif()
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        set(PHASE8_ENCODING_DIR ${AMD64_FIXTURE_DIR}/phase8_encoding)
        add_custom_command(OUTPUT ${PHASE8_ENCODING_DIR}/encodings.bin
                ${PHASE8_ENCODING_DIR}/encodings.tsv ${PHASE8_ENCODING_DIR}/encodings.txt
                ${PHASE8_ENCODING_DIR}/tool_versions.txt
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/verify_amd64_phase8_encodings.py
                ${PHASE8_ENCODING_DIR}
            DEPENDS tools/verify_amd64_phase8_encodings.py VERBATIM)
        add_custom_target(amd64_phase8_encodings DEPENDS ${PHASE8_ENCODING_DIR}/encodings.bin
            ${PHASE8_ENCODING_DIR}/encodings.tsv ${PHASE8_ENCODING_DIR}/encodings.txt
            ${PHASE8_ENCODING_DIR}/tool_versions.txt)
        add_dependencies(test_amd64 amd64_phase8_encodings)
        file(TO_CMAKE_PATH "${PHASE8_ENCODING_DIR}" PHASE8_ENCODING_DIR_DEFINE)
        target_compile_definitions(test_amd64 PRIVATE
            GUIDE_XOS_AMD64_PHASE8_ENCODING_DIR="${PHASE8_ENCODING_DIR_DEFINE}")
        set(PHASE7_ENCODING_DIR ${AMD64_FIXTURE_DIR}/phase7_encoding)
        add_custom_command(OUTPUT ${PHASE7_ENCODING_DIR}/encodings.bin
                ${PHASE7_ENCODING_DIR}/encodings.tsv ${PHASE7_ENCODING_DIR}/encodings.txt
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/verify_amd64_phase7_encodings.py
                ${PHASE7_ENCODING_DIR}
            DEPENDS tools/verify_amd64_phase7_encodings.py VERBATIM)
        add_custom_target(amd64_phase7_encodings DEPENDS ${PHASE7_ENCODING_DIR}/encodings.bin
            ${PHASE7_ENCODING_DIR}/encodings.tsv ${PHASE7_ENCODING_DIR}/encodings.txt)
        add_dependencies(test_amd64 amd64_phase7_encodings)
        set(PHASE6_ENCODING_DIR ${AMD64_FIXTURE_DIR}/phase6_encoding)
        add_custom_command(OUTPUT ${PHASE6_ENCODING_DIR}/encodings.bin
                ${PHASE6_ENCODING_DIR}/encodings.tsv ${PHASE6_ENCODING_DIR}/encodings.txt
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/verify_amd64_phase6_encodings.py
                ${PHASE6_ENCODING_DIR}
            DEPENDS tools/verify_amd64_phase6_encodings.py VERBATIM)
        add_custom_target(amd64_phase6_encodings DEPENDS ${PHASE6_ENCODING_DIR}/encodings.bin
            ${PHASE6_ENCODING_DIR}/encodings.tsv ${PHASE6_ENCODING_DIR}/encodings.txt)
        add_dependencies(test_amd64 amd64_phase6_encodings)
        set(PHASE5_ENCODING_DIR ${AMD64_FIXTURE_DIR}/phase5_encoding)
        add_custom_command(OUTPUT ${PHASE5_ENCODING_DIR}/encodings.bin
                ${PHASE5_ENCODING_DIR}/encodings.tsv ${PHASE5_ENCODING_DIR}/encodings.txt
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/verify_amd64_phase5_encodings.py
                ${PHASE5_ENCODING_DIR}
            DEPENDS tools/verify_amd64_phase5_encodings.py VERBATIM)
        add_custom_target(amd64_phase5_encodings DEPENDS ${PHASE5_ENCODING_DIR}/encodings.bin
            ${PHASE5_ENCODING_DIR}/encodings.tsv ${PHASE5_ENCODING_DIR}/encodings.txt)
        add_dependencies(test_amd64 amd64_phase5_encodings)
        set(ADDRESS_DIR ${AMD64_FIXTURE_DIR}/address)
        add_custom_command(
            OUTPUT ${ADDRESS_DIR}/address.bin ${ADDRESS_DIR}/address.tsv
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/fixtures/generate_amd64_address_fixture.py ${ADDRESS_DIR}
            COMMAND ${AMD64_NASM_EXECUTABLE} -f bin -o ${ADDRESS_DIR}/address.bin ${ADDRESS_DIR}/address.asm
            DEPENDS tests/fixtures/generate_amd64_address_fixture.py VERBATIM)
        add_custom_target(amd64_address_fixture DEPENDS ${ADDRESS_DIR}/address.bin ${ADDRESS_DIR}/address.tsv)
        add_dependencies(test_amd64 amd64_address_fixture)
        target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_AMD64_ADDRESS_DIR="${ADDRESS_DIR}")
    endif()
else()
    target_compile_definitions(test_amd64 PRIVATE GUIDE_XOS_HAS_AMD64_NATIVE_REFERENCE=0)
    message(WARNING "NASM was not found; AMD64 independent reference qualification will be incomplete")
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

if(WIN32)
    target_link_libraries(test_vm_isolation PRIVATE ws2_32)
endif()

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
add_test(NAME AMD64FoundationTests COMMAND test_amd64)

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
