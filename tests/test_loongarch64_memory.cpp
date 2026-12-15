#include "VirtualMachine.h"
#include "cpu.h"
#include "loongarch64.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr uint64_t kCode = 0x10000;
constexpr uint64_t kArrayPage = 0x15000;
constexpr uint64_t kArray = kArrayPage + 8;
constexpr uint64_t kTestData = 0x16000;
constexpr uint64_t kStackPage = 0x17000;
constexpr uint64_t kStackTop = kStackPage + 0x1000;
constexpr uint64_t kDone = 0x100ac;
constexpr uint64_t kMemorySize = 1024 * 1024;

size_t checks = 0;
size_t failures = 0;

void check(bool condition, const std::string& message) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

std::vector<uint8_t> loadBytes(const char* path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error(std::string("cannot open fixture: ") + path);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void writeBytes(const std::filesystem::path& path, const uint8_t* bytes, size_t size) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) throw std::runtime_error("cannot create evidence file: " + path.string());
    output.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(size));
    if (!output) throw std::runtime_error("cannot write evidence file: " + path.string());
}

void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    writeBytes(path, bytes.data(), bytes.size());
}

uint32_t wordAt(const std::vector<uint8_t>& bytes, size_t index) {
    const size_t offset = index * 4;
    if (offset + 4 > bytes.size()) throw std::out_of_range("instruction index outside fixture");
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

std::array<uint8_t, 4> toBytes(uint32_t word) {
    return {{static_cast<uint8_t>(word), static_cast<uint8_t>(word >> 8),
             static_cast<uint8_t>(word >> 16), static_cast<uint8_t>(word >> 24)}};
}

uint32_t withOperands(uint32_t independentlyAssembledWord,
                      uint8_t rd, uint8_t rj, int16_t immediate) {
    return (independentlyAssembledWord & 0xffc00000u) |
           ((static_cast<uint32_t>(immediate) & 0xfffu) << 10) |
           ((static_cast<uint32_t>(rj) & 0x1fu) << 5) |
           (static_cast<uint32_t>(rd) & 0x1fu);
}

size_t widthOf(loongarch64::InstructionId id) {
    switch (id) {
    case loongarch64::InstructionId::LdB:
    case loongarch64::InstructionId::LdBU:
    case loongarch64::InstructionId::StB: return 1;
    case loongarch64::InstructionId::LdH:
    case loongarch64::InstructionId::LdHU:
    case loongarch64::InstructionId::StH: return 2;
    case loongarch64::InstructionId::LdW:
    case loongarch64::InstructionId::LdWU:
    case loongarch64::InstructionId::StW: return 4;
    case loongarch64::InstructionId::LdD:
    case loongarch64::InstructionId::StD: return 8;
    default: return 0;
    }
}

bool isStore(loongarch64::InstructionId id) {
    return id == loongarch64::InstructionId::StB ||
           id == loongarch64::InstructionId::StH ||
           id == loongarch64::InstructionId::StW ||
           id == loongarch64::InstructionId::StD;
}

uint64_t expectedExtension(uint64_t value, size_t width, bool sign) {
    if (!sign || width == 8) return value;
    const unsigned bits = static_cast<unsigned>(width * 8);
    const uint64_t signBit = uint64_t{1} << (bits - 1);
    return (value & signBit) == 0 ? value : value | (~uint64_t{0} << bits);
}

uint64_t readLittleEndian(const std::vector<uint8_t>& bytes, size_t offset, size_t width) {
    uint64_t value = 0;
    for (size_t i = 0; i < width; ++i) {
        value |= static_cast<uint64_t>(bytes.at(offset + i)) << (8 * i);
    }
    return value;
}

void readBytes(const ia64::IMemory& memory, uint64_t address,
               uint8_t* output, size_t size) {
    memory.Read(address, output, size);
}

std::vector<uint8_t> readBytes(const ia64::IMemory& memory, uint64_t address, size_t size) {
    std::vector<uint8_t> bytes(size);
    readBytes(memory, address, bytes.data(), bytes.size());
    return bytes;
}

loongarch64::StepResult stepWord(ia64::Memory& memory,
                                 loongarch64::ISAPlugin& cpu,
                                 uint32_t word,
                                 uint64_t pc = 0x1000) {
    const auto bytes = toBytes(word);
    memory.loadBuffer(pc, bytes.data(), bytes.size());
    cpu.la64State().setPC(pc);
    return cpu.stepDetailed(memory);
}

void setCodeDataPermissions(ia64::Memory& memory, uint64_t dataPage,
                            ia64::PermissionFlags dataPermissions) {
    memory.GetMMU().SetPagePermissions(0x1000,
        ia64::PermissionFlags::READ_EXECUTE);
    memory.GetMMU().SetPagePermissions(dataPage, dataPermissions);
}

void testIndependentDecoder(const std::vector<uint8_t>& fixture) {
    constexpr std::array<loongarch64::InstructionId, 11> identities{{
        loongarch64::InstructionId::LdB, loongarch64::InstructionId::LdBU,
        loongarch64::InstructionId::LdH, loongarch64::InstructionId::LdHU,
        loongarch64::InstructionId::LdW, loongarch64::InstructionId::LdWU,
        loongarch64::InstructionId::LdD, loongarch64::InstructionId::StB,
        loongarch64::InstructionId::StH, loongarch64::InstructionId::StW,
        loongarch64::InstructionId::StD
    }};
    constexpr std::array<int64_t, 22> immediates{{
        0, 2047, -2048, 1, -1, 2047, -2048, 0, 2047, -2048, -1,
        -2048, 2047, 0, -1, 2047, -2048, 0, -2048, 2047, 0, -1
    }};
    constexpr std::array<uint8_t, 22> destinations{{
        0,31,1,30,3,28,5,0,30,2,29, 1,2,3,4,5,6,7,8,9,10,11
    }};
    constexpr std::array<uint8_t, 22> bases{{
        0,31,2,29,4,27,6,31,1,3,28, 0,1,2,3,4,5,6,7,8,9,10
    }};

    check(fixture.size() == 27 * 4,
          "GNU Binutils fixture contains 22 scalar memory encodings and five unsupported controls");
    for (size_t index = 0; index < 22; ++index) {
        const auto decoded = loongarch64::decodeInstruction(wordAt(fixture, index));
        check(decoded.classification == loongarch64::DecodeClass::Supported,
              "independently assembled memory instruction decodes at index " + std::to_string(index));
        check(decoded.instruction.id == identities[index % identities.size()],
              "memory decoder identity matches Binutils at index " + std::to_string(index));
        check(decoded.instruction.rd == destinations[index] &&
                  decoded.instruction.rj == bases[index],
              "memory decoder register fields match Binutils at index " + std::to_string(index));
        check(decoded.instruction.immediate == immediates[index] &&
                  decoded.instruction.length == 4 &&
                  decoded.instruction.rawWord == wordAt(fixture, index),
              "memory decoder immediate, raw word, and length match at index " +
                  std::to_string(index));
    }
    for (size_t index = 22; index < 27; ++index) {
        const auto decoded = loongarch64::decodeInstruction(wordAt(fixture, index));
        check(decoded.classification != loongarch64::DecodeClass::Supported,
              "indexed, atomic, and privileged neighboring encoding remains unsupported at index " +
                  std::to_string(index));
    }
    for (const auto id : identities) {
        bool found = false;
        for (size_t index = 0; index < 22; ++index) {
            found |= loongarch64::decodeInstruction(wordAt(fixture, index)).instruction.id == id;
        }
        check(found, "independent fixture contains " + loongarch64::instructionName(id));
    }
}

void testLoadSemantics(const std::vector<uint8_t>& fixture) {
    ia64::Memory memory(0x10000, true);
    std::vector<uint8_t> source(64, 0x5a);
    source[0] = 0x80;
    source[1] = 0x7f;
    source[2] = 0xff;
    source[3] = 0x7f;
    source[4] = 0x00;
    source[5] = 0x80;
    source[6] = 0xff;
    source[7] = 0xff;
    source[8] = 0x00;
    source[9] = 0x00;
    source[10] = 0x00;
    source[11] = 0x80;
    source[12] = 0xff;
    source[13] = 0xff;
    source[14] = 0xff;
    source[15] = 0xff;
    source[16] = 0xff;
    source[17] = 0xff;
    source[18] = 0xff;
    source[19] = 0x7f;
    source[20] = 0x00;
    source[21] = 0x00;
    source[22] = 0x00;
    source[23] = 0x80;
    source[24] = 0x00;
    source[25] = 0x00;
    source[26] = 0x00;
    source[27] = 0x00;
    source[28] = 0x00;
    source[29] = 0x00;
    source[30] = 0x00;
    source[31] = 0x80;
    std::fill(source.begin() + 32, source.begin() + 40, 0xff);
    for (size_t i = 0; i < 8; ++i) source[40 + i] = static_cast<uint8_t>(0x55u ^ (i * 0x33u));
    memory.loadBuffer(0x2000, source);

    struct LoadCase { size_t fixtureIndex; uint8_t rd; uint8_t rj; int16_t offset;
                      uint64_t address; uint64_t expected; size_t width; bool sign; };
    const std::array<LoadCase, 14> cases{{
        {0, 5, 4, 0, 0x2000, 0xffffffffffffff80ULL, 1, true},
        {1, 6, 4, 0, 0x2000, 0x80, 1, false},
        {0, 7, 4, 1, 0x2001, 0x7f, 1, true},
        {1, 8, 4, 2, 0x2002, 0xff, 1, false},
        {2, 9, 4, 4, 0x2004, 0xffffffffffff8000ULL, 2, true},
        {3,10, 4, 4, 0x2004, 0x8000, 2, false},
        {2,11, 4, 6, 0x2006, 0xffffffffffffffffULL, 2, true},
        {3,12, 4, 18,0x2012, 0x7fff, 2, false},
        {4,13, 4, 8, 0x2008, 0xffffffff80000000ULL, 4, true},
        {5,14, 4, 8, 0x2008, 0x80000000ULL, 4, false},
        {4,15, 4, 12,0x200c, 0xffffffffffffffffULL, 4, true},
        {5,16, 4, 20,0x2014, 0x80000000ULL, 4, false},
        {6,17, 4, 24,0x2018, 0x8000000000000000ULL, 8, false},
        {6,18, 4, 32,0x2020, 0xffffffffffffffffULL, 8, false}
    }};

    for (const LoadCase& item : cases) {
        loongarch64::ISAPlugin cpu;
        cpu.la64State().writeGR(item.rj, 0x2000);
        cpu.la64State().writeGR(item.rd, 0xccccccccccccccccULL);
        for (size_t reg = 1; reg < 32; ++reg) {
            if (reg != item.rj && reg != item.rd) {
                cpu.la64State().writeGR(reg, 0x100000000ULL + reg);
            }
        }
        std::vector<size_t> readSizes;
        memory.GetMMU().RegisterReadHook([&](ia64::HookContext& context, uint8_t*) {
            readSizes.push_back(context.size);
        });
        const uint32_t word = withOperands(wordAt(fixture, item.fixtureIndex),
                                           item.rd, item.rj, item.offset);
        const auto result = stepWord(memory, cpu, word);
        memory.GetMMU().ClearHooks();
        check(result.disposition == loongarch64::StepDisposition::Retired,
              loongarch64::instructionName(loongarch64::decodeInstruction(word).instruction.id) +
                  " retires after a successful typed read");
        check(cpu.la64State().readGR(item.rd) == item.expected,
              "load returns the exact 64-bit architectural value for width " +
                  std::to_string(item.width));
        check(cpu.getPC() == 0x1004 && cpu.retiredInstructions() == 1,
              "successful load advances PC and retires once");
        check(readSizes.size() == 2 && readSizes[0] == 4 && readSizes[1] == item.width,
              "load performs one fetch and exactly one data access of the requested width");
        for (size_t reg = 1; reg < 32; ++reg) {
            if (reg != item.rd && reg != item.rj) {
                check(cpu.la64State().readGR(reg) == 0x100000000ULL + reg,
                      "load preserves unrelated GPR r" + std::to_string(reg));
            }
        }
    }

    // A load to r0 still reads memory, while the architectural zero register
    // discards the loaded value.
    loongarch64::ISAPlugin zeroDestination;
    zeroDestination.la64State().writeGR(1, 0x2000);
    const auto zeroLoad = stepWord(memory, zeroDestination,
        withOperands(wordAt(fixture, 0), 0, 1, 0));
    check(zeroLoad.disposition == loongarch64::StepDisposition::Retired &&
              zeroDestination.la64State().readGR(0) == 0 &&
              zeroDestination.retiredInstructions() == 1,
          "load to r0 performs the access, retires, and leaves r0 zero");

    loongarch64::ISAPlugin zeroBase;
    const auto baseZero = stepWord(memory, zeroBase,
        withOperands(wordAt(fixture, 1), 5, 0, 0));
    check(baseZero.disposition == loongarch64::StepDisposition::Retired &&
              zeroBase.la64State().readGR(5) == 0,
          "r0 supplies base address zero without special-casing the load");

    // Destination/base aliasing uses the original base value for address
    // calculation and modifies the destination only after a successful read.
    loongarch64::ISAPlugin alias;
    alias.la64State().writeGR(4, 0x2018);
    const auto aliasLoad = stepWord(memory, alias,
        withOperands(wordAt(fixture, 6), 4, 4, 0));
    check(aliasLoad.disposition == loongarch64::StepDisposition::Retired &&
              alias.la64State().readGR(4) == 0x8000000000000000ULL,
          "LD.D destination/base alias uses the original base register value");

    // Offset boundaries and modulo-64 address formation.
    memory.loadBuffer(0x27ff, std::array<uint8_t, 1>{{0xa6}}.data(), 1);
    loongarch64::ISAPlugin maxOffset;
    maxOffset.la64State().writeGR(1, 0x2000);
    const auto maxResult = stepWord(memory, maxOffset,
        withOperands(wordAt(fixture, 0), 2, 1, 2047));
    check(maxResult.disposition == loongarch64::StepDisposition::Retired &&
              maxOffset.la64State().readGR(2) == 0xffffffffffffffa6ULL,
          "signed maximum immediate forms the correct positive effective address");
    loongarch64::ISAPlugin minOffset;
    minOffset.la64State().writeGR(1, 0x2818);
    const auto minResult = stepWord(memory, minOffset,
        withOperands(wordAt(fixture, 6), 2, 1, -2048));
    check(minResult.disposition == loongarch64::StepDisposition::Retired &&
              minOffset.la64State().readGR(2) == 0x8000000000000000ULL,
          "signed minimum immediate forms the correct negative effective address");
    memory.loadBuffer(0, std::array<uint8_t, 1>{{0x80}}.data(), 1);
    loongarch64::ISAPlugin wrap;
    wrap.la64State().writeGR(1, std::numeric_limits<uint64_t>::max());
    const auto wrapped = stepWord(memory, wrap,
        withOperands(wordAt(fixture, 1), 2, 1, 1));
    check(wrapped.disposition == loongarch64::StepDisposition::Retired &&
              wrap.la64State().readGR(2) == 0x80,
          "64-bit effective-address addition wraps modulo 2^64 without host signed overflow");
}

void testStoreSemantics(const std::vector<uint8_t>& fixture) {
    const uint64_t sourceValue = 0xffeeddccbbaa9988ULL;
    const std::array<loongarch64::InstructionId, 4> stores{{
        loongarch64::InstructionId::StB, loongarch64::InstructionId::StH,
        loongarch64::InstructionId::StW, loongarch64::InstructionId::StD
    }};
    const std::array<size_t, 4> indices{{7,8,9,10}};
    const std::array<size_t, 4> widths{{1,2,4,8}};
    const std::array<uint8_t, 8> storedBytes{{0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff}};

    for (size_t caseIndex = 0; caseIndex < stores.size(); ++caseIndex) {
        ia64::Memory memory(0x10000, true);
        std::array<uint8_t, 16> actual{};
        for (size_t i = 0; i < actual.size(); ++i) actual[i] = static_cast<uint8_t>(0x30 + i * 7);
        memory.loadBuffer(0x3000, actual.data(), actual.size());
        loongarch64::ISAPlugin cpu;
        const uint64_t targetAddress = widths[caseIndex] == 8 ? 0x3008 : 0x3004;
        cpu.la64State().writeGR(5, targetAddress);
        cpu.la64State().writeGR(6, sourceValue);
        std::vector<size_t> writeSizes;
        memory.GetMMU().RegisterWriteHook([&](ia64::HookContext& context, uint8_t*) {
            if (context.address >= 0x3000 && context.address < 0x3010) {
                writeSizes.push_back(context.size);
            }
        });
        const uint32_t word = withOperands(wordAt(fixture, indices[caseIndex]), 6, 5, 0);
        const auto result = stepWord(memory, cpu, word);
        memory.GetMMU().ClearHooks();
        const size_t targetOffset = static_cast<size_t>(targetAddress - 0x3000);
        std::copy_n(storedBytes.begin(), widths[caseIndex], actual.begin() + targetOffset);
        check(result.disposition == loongarch64::StepDisposition::Retired &&
                  readBytes(memory, 0x3000, actual.size()) ==
                      std::vector<uint8_t>(actual.begin(), actual.end()),
              loongarch64::instructionName(stores[caseIndex]) +
                  " changes only the requested little-endian bytes and preserves sentinels");
        check(writeSizes == std::vector<size_t>{widths[caseIndex]},
              "store invokes the shared memory write path once at the exact width");
        // State serialization includes PC and retirement fields, so compare
        // architectural GPRs directly after this successful store.
        for (size_t index = 1; index < 32; ++index) {
            check(cpu.la64State().readGR(index) == (index == 5 ? targetAddress :
                    index == 6 ? sourceValue : 0),
                  "store preserves source/base and other registers");
        }
        check(cpu.getPC() == 0x1004 && cpu.retiredInstructions() == 1,
              "successful store advances PC and retires once");
    }

    ia64::Memory zeroMemory(0x10000, true);
    std::array<uint8_t, 8> sentinel{{1,2,3,4,5,6,7,8}};
    zeroMemory.loadBuffer(0x3008, sentinel.data(), sentinel.size());
    loongarch64::ISAPlugin zeroSource;
    zeroSource.la64State().writeGR(1, 0x3008);
    const auto zeroStore = stepWord(zeroMemory, zeroSource,
        withOperands(wordAt(fixture, 10), 0, 1, 0));
    check(zeroStore.disposition == loongarch64::StepDisposition::Retired &&
              readBytes(zeroMemory, 0x3008, 8) == std::vector<uint8_t>(8, 0),
          "r0 store source performs a real doubleword write of zero");

    ia64::Memory aliasMemory(0x10000, true);
    loongarch64::ISAPlugin alias;
    alias.la64State().writeGR(5, 0x3008);
    const auto aliasStore = stepWord(aliasMemory, alias,
        withOperands(wordAt(fixture, 10), 5, 5, 0));
    check(aliasStore.disposition == loongarch64::StepDisposition::Retired &&
              alias.la64State().readGR(5) == 0x3008 &&
              readBytes(aliasMemory, 0x3008, 8) ==
                  std::vector<uint8_t>({0x08,0x30,0,0,0,0,0,0}),
          "store source/base alias uses original base and source values");
}

void testFaultsAndMemoryPolicy(const std::vector<uint8_t>& fixture) {
    const uint32_t loadWord = withOperands(wordAt(fixture, 6), 6, 5, 0);
    const uint32_t storeWord = withOperands(wordAt(fixture, 10), 6, 5, 0);

    // Read-only data rejects stores without changing any byte or CPU register.
    ia64::Memory readOnly(0x10000, true);
    readOnly.loadBuffer(0x2000, std::array<uint8_t, 16>{{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}}.data(), 16);
    setCodeDataPermissions(readOnly, 0x2000, ia64::PermissionFlags::READ);
    loongarch64::ISAPlugin storeFaultCPU;
    storeFaultCPU.la64State().writeGR(5, 0x2000);
    storeFaultCPU.la64State().writeGR(6, 0x123456789abcdef0ULL);
    const auto storeRegsBefore = storeFaultCPU.la64State().serializeVersioned();
    const auto storeMemoryBefore = readBytes(readOnly, 0x2000, 16);
    const auto storeFault = stepWord(readOnly, storeFaultCPU, storeWord);
    check(storeFault.disposition == loongarch64::StepDisposition::Fault &&
              storeFault.fault &&
              storeFault.fault->kind == loongarch64::FaultKind::DataWritePermissionDenied,
          "write to read-only data reports a structured write-permission fault");
    check(storeFaultCPU.getPC() == 0x1000 && storeFaultCPU.retiredInstructions() == 0 &&
              storeFaultCPU.la64State().readGR(6) == 0x123456789abcdef0ULL &&
              readBytes(readOnly, 0x2000, 16) == storeMemoryBefore,
          "rejected store preserves PC, retirement, source register, and complete memory range");
    check(storeFault.fault->pc == 0x1000 && storeFault.fault->hasRawInstruction &&
              storeFault.fault->rawInstruction == storeWord &&
              storeFault.fault->hasEffectiveAddress && storeFault.fault->effectiveAddress == 0x2000 &&
              storeFault.fault->accessWidth == 8 && storeFault.fault->isWrite,
          "store fault identifies PC, instruction, effective address, width, and direction");
    check(storeFaultCPU.la64State().serializeVersioned().size() == storeRegsBefore.size(),
          "fault handling retains a well-formed architectural state");

    // An explicitly unreadable page rejects a load without changing rd.
    ia64::Memory unreadable(0x10000, true);
    unreadable.loadBuffer(0x2000, std::array<uint8_t, 8>{{0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88}}.data(), 8);
    setCodeDataPermissions(unreadable, 0x2000, ia64::PermissionFlags::WRITE);
    loongarch64::ISAPlugin readFaultCPU;
    readFaultCPU.la64State().writeGR(5, 0x2000);
    readFaultCPU.la64State().writeGR(6, 0xaabbccddeeff0011ULL);
    const auto readFault = stepWord(unreadable, readFaultCPU, loadWord);
    check(readFault.disposition == loongarch64::StepDisposition::Fault && readFault.fault &&
              readFault.fault->kind == loongarch64::FaultKind::DataReadPermissionDenied,
          "read from explicitly unreadable data reports a structured read-permission fault");
    check(readFaultCPU.getPC() == 0x1000 && readFaultCPU.retiredInstructions() == 0 &&
              readFaultCPU.la64State().readGR(6) == 0xaabbccddeeff0011ULL,
          "failed load preserves PC, retirement, and destination register");
    check(readFault.fault->pc == 0x1000 && readFault.fault->hasRawInstruction &&
              readFault.fault->rawInstruction == loadWord &&
              readFault.fault->effectiveAddress == 0x2000 &&
              readFault.fault->accessWidth == 8 && !readFault.fault->isWrite,
          "load fault identifies PC, instruction, effective address, width, and direction");

    // NX ordinary RAM remains available to data reads and writes.
    ia64::Memory nx(0x10000, true);
    nx.loadBuffer(0x2000, std::array<uint8_t, 8>{{0x80,0,0,0,0,0,0,0}}.data(), 8);
    setCodeDataPermissions(nx, 0x2000, ia64::PermissionFlags::READ_WRITE);
    loongarch64::ISAPlugin nxRead;
    nxRead.la64State().writeGR(5, 0x2000);
    const auto nxReadResult = stepWord(nx, nxRead,
        withOperands(wordAt(fixture, 1), 6, 5, 0));
    loongarch64::ISAPlugin nxWrite;
    nxWrite.la64State().writeGR(5, 0x2000);
    nxWrite.la64State().writeGR(6, 0x99);
    const auto nxWriteResult = stepWord(nx, nxWrite,
        withOperands(wordAt(fixture, 7), 6, 5, 1));
    check(nxReadResult.disposition == loongarch64::StepDisposition::Retired &&
              nxRead.la64State().readGR(6) == 0x80 &&
              nxWriteResult.disposition == loongarch64::StepDisposition::Retired &&
              nx.ReadScalarLE(0x2001, 1) == 0x99,
          "NX memory permits data reads and writes when R/W permissions allow them");

    // Naturally aligned policy: byte accesses have no alignment restriction;
    // halfword, word, and doubleword operations reject misalignment.
    ia64::Memory aligned(0x10000, true);
    aligned.loadBuffer(0x2000, std::array<uint8_t, 16>{{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}}.data(), 16);
    loongarch64::ISAPlugin byteCPU;
    byteCPU.la64State().writeGR(5, 0x2001);
    const auto byteResult = stepWord(aligned, byteCPU,
        withOperands(wordAt(fixture, 0), 6, 5, 0));
    check(byteResult.disposition == loongarch64::StepDisposition::Retired &&
              byteCPU.la64State().readGR(6) == 2,
          "single-byte load accepts any address alignment");
    loongarch64::ISAPlugin byteStoreCPU;
    byteStoreCPU.la64State().writeGR(5, 0x2001);
    byteStoreCPU.la64State().writeGR(6, 0xab);
    const auto byteStoreResult = stepWord(aligned, byteStoreCPU,
        withOperands(wordAt(fixture, 7), 6, 5, 0));
    check(byteStoreResult.disposition == loongarch64::StepDisposition::Retired &&
              aligned.ReadScalarLE(0x2001, 1) == 0xab,
          "single-byte store accepts any address alignment");
    const std::array<uint32_t, 3> misalignedWords{{
        withOperands(wordAt(fixture, 2), 6, 5, 0),
        withOperands(wordAt(fixture, 4), 6, 5, 0),
        withOperands(wordAt(fixture, 6), 6, 5, 0)
    }};
    const std::array<uint64_t, 3> unalignedAddresses{{0x2001,0x2002,0x2004}};
    const std::array<uint8_t, 3> accessWidths{{2,4,8}};
    for (size_t i = 0; i < misalignedWords.size(); ++i) {
        loongarch64::ISAPlugin cpu;
        cpu.la64State().writeGR(5, unalignedAddresses[i]);
        cpu.la64State().writeGR(6, 0xdeadbeef);
        const auto result = stepWord(aligned, cpu, misalignedWords[i]);
        check(result.disposition == loongarch64::StepDisposition::Fault && result.fault &&
                  result.fault->kind == loongarch64::FaultKind::MisalignedDataAccess &&
                  result.fault->effectiveAddress == unalignedAddresses[i] &&
                  result.fault->accessWidth == accessWidths[i] &&
                  cpu.getPC() == 0x1000 && cpu.retiredInstructions() == 0 &&
                  cpu.la64State().readGR(6) == 0xdeadbeef,
              "misaligned scalar read faults before state changes for width " +
                  std::to_string(accessWidths[i]));
    }
    const std::array<size_t, 3> misalignedStoreIndices{{8,9,10}};
    const std::array<size_t, 3> misalignedStoreWidths{{2,4,8}};
    for (size_t i = 0; i < misalignedStoreIndices.size(); ++i) {
        loongarch64::ISAPlugin misalignedStore;
        misalignedStore.la64State().writeGR(5, 0x2001);
        misalignedStore.la64State().writeGR(6, 0x123456789abcdef0ULL);
        const auto memoryBefore = readBytes(aligned, 0x2000, 16);
        const auto result = stepWord(aligned, misalignedStore,
            withOperands(wordAt(fixture, misalignedStoreIndices[i]), 6, 5, 0));
        check(result.disposition == loongarch64::StepDisposition::Fault && result.fault &&
                  result.fault->kind == loongarch64::FaultKind::MisalignedDataAccess &&
                  result.fault->accessWidth == misalignedStoreWidths[i] &&
                  readBytes(aligned, 0x2000, 16) == memoryBefore,
              "misaligned store width " + std::to_string(misalignedStoreWidths[i]) +
                  " faults without partial memory modification");
    }

    // Bounds are checked on the full 64-bit effective address. The full last
    // doubleword succeeds, while an address at the end and a high-bit alias fail.
    loongarch64::ISAPlugin lastValid;
    lastValid.la64State().writeGR(5, 0xfff8);
    const auto lastResult = stepWord(aligned, lastValid,
        withOperands(wordAt(fixture, 6), 6, 5, 0));
    check(lastResult.disposition == loongarch64::StepDisposition::Retired,
          "last complete in-range aligned doubleword is readable");
    loongarch64::ISAPlugin outOfRange;
    outOfRange.la64State().writeGR(5, 0x10000);
    outOfRange.la64State().writeGR(6, 0xabcdef);
    const auto rangeFault = stepWord(aligned, outOfRange, loadWord);
    check(rangeFault.disposition == loongarch64::StepDisposition::Fault && rangeFault.fault &&
              rangeFault.fault->kind == loongarch64::FaultKind::DataReadAccessFailure &&
              rangeFault.fault->effectiveAddress == 0x10000 &&
              outOfRange.la64State().readGR(6) == 0xabcdef,
          "out-of-range access reports the untruncated effective address and preserves rd");
    loongarch64::ISAPlugin highAddress;
    highAddress.la64State().writeGR(5, 0x0000000100002000ULL);
    const auto highFault = stepWord(aligned, highAddress,
        withOperands(wordAt(fixture, 1), 6, 5, 0));
    check(highFault.disposition == loongarch64::StepDisposition::Fault && highFault.fault &&
              highFault.fault->effectiveAddress == 0x0000000100002000ULL,
          "high-bit effective address is never silently truncated to 32 bits");
    bool oneByteOverrunRejected = false;
    try { (void)aligned.ReadScalarLE(0xffff, 2); }
    catch (const std::out_of_range&) { oneByteOverrunRejected = true; }
    check(oneByteOverrunRejected, "typed scalar read rejects a one-byte overrun at RAM end");

    ia64::Memory unmapped(0x10000, true);
    setCodeDataPermissions(unmapped, 0x2000, ia64::PermissionFlags::READ_WRITE);
    unmapped.GetMMU().UnmapPage(0x2000);
    loongarch64::ISAPlugin unmappedCPU;
    unmappedCPU.la64State().writeGR(5, 0x2000);
    const auto unmappedFault = stepWord(unmapped, unmappedCPU, loadWord);
    check(unmappedFault.disposition == loongarch64::StepDisposition::Fault && unmappedFault.fault &&
              unmappedFault.fault->kind == loongarch64::FaultKind::DataReadAccessFailure &&
              unmappedCPU.getPC() == 0x1000 && unmappedCPU.retiredInstructions() == 0,
          "unmapped scalar data page is rejected without instruction retirement");

    // Cross-page scalar API tests exercise preflight even though the selected
    // architectural CPU profile rejects unaligned instructions before access.
    ia64::Memory crossPage(0x2000, true, 256);
    const std::array<uint8_t, 4> crossing{{0x11,0x22,0x33,0x44}};
    crossPage.loadBuffer(0x10fe, crossing.data(), crossing.size());
    crossPage.GetMMU().SetPagePermissions(0x1100, ia64::PermissionFlags::READ);
    check(crossPage.ReadScalarLE(0x10ff, 2) == 0x3322,
          "typed read validates and assembles bytes across readable page boundary");
    const auto crossingBefore = readBytes(crossPage, 0x10fe, 4);
    bool crossingWriteRejected = false;
    try { crossPage.WriteScalarLE(0x10ff, 2, 0xaabb); }
    catch (const ia64::PageFault& fault) {
        crossingWriteRejected = fault.getType() == ia64::PageFaultType::PERMISSION_WRITE;
    }
    check(crossingWriteRejected && readBytes(crossPage, 0x10fe, 4) == crossingBefore,
          "cross-page store preflights every write permission before committing any byte");
    crossPage.GetMMU().SetPagePermissions(0x1100, ia64::PermissionFlags::READ_WRITE);
    crossPage.WriteScalarLE(0x10ff, 2, 0xaabb);
    check(readBytes(crossPage, 0x10fe, 4) == std::vector<uint8_t>({0x11,0xbb,0xaa,0x44}),
          "cross-page scalar store commits exact little-endian bytes after successful preflight");
}

uint64_t nextRandom(uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

void testFixedSeedSemantics(const std::vector<uint8_t>& fixture) {
    ia64::Memory memory(0x10000, true);
    uint64_t seed = 0x9e3779b97f4a7c15ULL;
    constexpr std::array<size_t, 11> fixtureIndices{{0,1,2,3,4,5,6,7,8,9,10}};
    constexpr std::array<loongarch64::InstructionId, 11> ids{{
        loongarch64::InstructionId::LdB, loongarch64::InstructionId::LdBU,
        loongarch64::InstructionId::LdH, loongarch64::InstructionId::LdHU,
        loongarch64::InstructionId::LdW, loongarch64::InstructionId::LdWU,
        loongarch64::InstructionId::LdD, loongarch64::InstructionId::StB,
        loongarch64::InstructionId::StH, loongarch64::InstructionId::StW,
        loongarch64::InstructionId::StD
    }};
    for (size_t idIndex = 0; idIndex < ids.size(); ++idIndex) {
        const size_t width = widthOf(ids[idIndex]);
        for (size_t iteration = 0; iteration < 16; ++iteration) {
            const uint64_t randomValue = nextRandom(seed);
            const uint64_t target = 0x4000 + ((randomValue >> 8) % 0x1000);
            const uint64_t alignedTarget = target & ~static_cast<uint64_t>(width - 1);
            const int16_t immediate = static_cast<int16_t>(
                static_cast<int32_t>(nextRandom(seed) % 4096) - 2048);
            const uint64_t base = alignedTarget - static_cast<uint64_t>(immediate);
            const uint8_t rd = static_cast<uint8_t>((nextRandom(seed) % 31) + 1);
            uint8_t rj = static_cast<uint8_t>((nextRandom(seed) % 31) + 1);
            const uint8_t baseRegister = static_cast<uint8_t>(rd == 31 ? 1 : rd + 1);
            if (rj == rd) rj = baseRegister;
            const uint32_t word = withOperands(wordAt(fixture, fixtureIndices[idIndex]),
                                               rd, rj, immediate);
            std::array<uint8_t, 16> window{};
            for (uint8_t& byte : window) byte = static_cast<uint8_t>(nextRandom(seed));
            const uint64_t windowAddress = alignedTarget - 4;
            memory.loadBuffer(windowAddress, window.data(), window.size());
            loongarch64::ISAPlugin cpu;
            cpu.la64State().writeGR(rj, base);
            const uint64_t registerValue = nextRandom(seed);
            cpu.la64State().writeGR(rd, registerValue);
            const auto result = stepWord(memory, cpu, word);
            check(result.disposition == loongarch64::StepDisposition::Retired &&
                      cpu.getPC() == 0x1004 && cpu.retiredInstructions() == 1,
                  "fixed-seed scalar operation retires at randomized aligned address");
            if (isStore(ids[idIndex])) {
                for (size_t byte = 0; byte < width; ++byte) {
                    window[4 + byte] = static_cast<uint8_t>(registerValue >> (byte * 8));
                }
                check(readBytes(memory, windowAddress, window.size()) ==
                          std::vector<uint8_t>(window.begin(), window.end()),
                      "fixed-seed store matches byte-array model across full sentinel window");
                check(cpu.la64State().readGR(rd) == registerValue &&
                          cpu.la64State().readGR(rj) == base,
                      "fixed-seed store preserves original source and base registers");
            } else {
                const uint64_t rawExpected = readLittleEndian(
                    std::vector<uint8_t>(window.begin(), window.end()), 4, width);
                const bool sign = ids[idIndex] == loongarch64::InstructionId::LdB ||
                                  ids[idIndex] == loongarch64::InstructionId::LdH ||
                                  ids[idIndex] == loongarch64::InstructionId::LdW;
                const uint64_t expected = expectedExtension(rawExpected, width, sign);
                check(cpu.la64State().readGR(rd) == expected,
                      "fixed-seed load matches independent byte-array extension model");
            }
        }
    }
}

loongarch64::ISAPlugin& plugin(ia64::VirtualMachine& vm) {
    auto* cpu = dynamic_cast<ia64::CPU*>(vm.getActiveCPU());
    if (!cpu) throw std::runtime_error("VM did not provide production CPU adapter");
    auto* isa = dynamic_cast<loongarch64::ISAPlugin*>(cpu->getISAPlugin());
    if (!isa) throw std::runtime_error("VM did not select LA64 plugin");
    return *isa;
}

bool samePageTable(const std::map<uint64_t, ia64::PageEntry>& left,
                   const std::map<uint64_t, ia64::PageEntry>& right) {
    if (left.size() != right.size()) return false;
    auto a = left.begin();
    auto b = right.begin();
    for (; a != left.end(); ++a, ++b) {
        if (a->first != b->first || a->second.physicalAddress != b->second.physicalAddress ||
            a->second.permissions != b->second.permissions ||
            a->second.present != b->second.present ||
            a->second.accessed != b->second.accessed || a->second.dirty != b->second.dirty) {
            return false;
        }
    }
    return true;
}

void prepareVM(ia64::VirtualMachine& vm, const std::vector<uint8_t>& program) {
    check(vm.init(), "production memory-backed LA64 VM initializes");
    check(vm.loadProgram(program.data(), program.size(), kCode),
          "independently assembled memory-backed program loads at 0x10000");
    vm.setEntryPoint(kCode);
    auto& memory = dynamic_cast<ia64::Memory&>(vm.getMemory());
    memory.GetMMU().SetPagePermissions(kCode, ia64::PermissionFlags::READ_EXECUTE);
    memory.GetMMU().SetPagePermissions(kArrayPage, ia64::PermissionFlags::READ_WRITE);
    memory.GetMMU().SetPagePermissions(kTestData, ia64::PermissionFlags::READ_WRITE);
    memory.GetMMU().SetPagePermissions(kStackPage, ia64::PermissionFlags::READ_WRITE);

    std::array<uint8_t, 4096> arrayPage{};
    for (size_t i = 0; i < arrayPage.size(); ++i) {
        arrayPage[i] = static_cast<uint8_t>(0x91u + i * 13u);
    }
    std::fill(arrayPage.begin() + 8, arrayPage.begin() + 8 + 800, 0);
    memory.loadBuffer(kArrayPage, arrayPage.data(), arrayPage.size());

    std::array<uint8_t, 4096> testPage{};
    for (size_t i = 0; i < testPage.size(); ++i) {
        testPage[i] = static_cast<uint8_t>(0x43u + i * 17u);
    }
    testPage[0] = 0x80;
    testPage[1] = 0x7f;
    testPage[2] = 0x00;
    testPage[3] = 0x80;
    testPage[4] = 0x00;
    testPage[5] = 0x00;
    testPage[6] = 0x00;
    testPage[7] = 0x80;
    testPage[8] = 0x00;
    testPage[9] = 0x00;
    testPage[10] = 0x00;
    testPage[11] = 0x80;
    std::fill(testPage.begin() + 12, testPage.begin() + 16, 0xff);
    memory.loadBuffer(kTestData, testPage.data(), testPage.size());

    std::array<uint8_t, 4096> stackPage{};
    for (size_t i = 0; i < stackPage.size(); ++i) {
        stackPage[i] = static_cast<uint8_t>(0x25u + i * 5u);
    }
    memory.loadBuffer(kStackPage, stackPage.data(), stackPage.size());
    vm.writeGR(3, kStackTop);
    vm.writeGR(4, kArray);
    vm.writeGR(9, kTestData);
}

struct Event {
    uint64_t pc = 0;
    uint32_t instruction = 0;
    uint64_t nextPC = 0;
    std::array<uint64_t, 32> registers{};
    bool hasStore = false;
    uint64_t storeAddress = 0;
    uint8_t storeWidth = 0;
    std::vector<uint8_t> storeBytes;

    bool operator==(const Event& other) const {
        return pc == other.pc && instruction == other.instruction && nextPC == other.nextPC &&
               registers == other.registers && hasStore == other.hasStore &&
               storeAddress == other.storeAddress && storeWidth == other.storeWidth &&
               storeBytes == other.storeBytes;
    }
};

std::vector<Event> runToCompletion(ia64::VirtualMachine& vm, size_t budget = 4096) {
    std::vector<Event> trace;
    auto& memory = vm.getMemory();
    while (vm.getIP() != kDone) {
        if (trace.size() >= budget) {
            std::ostringstream message;
            message << "memory-backed program exceeded step budget at PC 0x" << std::hex
                    << vm.getIP() << " r5=0x" << vm.readGR(5) << " r6=0x" << vm.readGR(6)
                    << " r7=0x" << vm.readGR(7) << " r20=0x" << vm.readGR(20);
            throw std::runtime_error(message.str());
        }
        Event event;
        event.pc = vm.getIP();
        std::array<uint8_t, 4> bytes{};
        memory.Read(event.pc, bytes.data(), bytes.size());
        event.instruction = static_cast<uint32_t>(bytes[0]) |
            (static_cast<uint32_t>(bytes[1]) << 8) |
            (static_cast<uint32_t>(bytes[2]) << 16) |
            (static_cast<uint32_t>(bytes[3]) << 24);
        const auto decoded = loongarch64::decodeInstruction(event.instruction);
        if (decoded.classification != loongarch64::DecodeClass::Supported) {
            throw std::runtime_error("unsupported instruction reached at PC " +
                                     std::to_string(event.pc));
        }
        if (isStore(decoded.instruction.id)) {
            event.hasStore = true;
            event.storeWidth = static_cast<uint8_t>(widthOf(decoded.instruction.id));
            event.storeAddress = vm.readGR(decoded.instruction.rj) +
                static_cast<uint64_t>(decoded.instruction.immediate);
        }
        if (!vm.step()) throw std::runtime_error("production VM step failed at PC " +
                                                  std::to_string(event.pc));
        event.nextPC = vm.getIP();
        for (size_t index = 0; index < event.registers.size(); ++index) {
            event.registers[index] = vm.readGR(index);
        }
        if (event.hasStore) {
            event.storeBytes = readBytes(memory, event.storeAddress, event.storeWidth);
        }
        trace.push_back(std::move(event));
    }
    return trace;
}

std::vector<uint64_t> registers(const ia64::VirtualMachine& vm) {
    std::vector<uint64_t> result;
    for (size_t index = 0; index < 32; ++index) result.push_back(vm.readGR(index));
    return result;
}

void writeTrace(const std::filesystem::path& path, const std::vector<Event>& trace) {
    std::ofstream output(path, std::ios::trunc);
    if (!output) throw std::runtime_error("cannot create instruction trace: " + path.string());
    output << "step\tpc\tinstruction\tnext_pc";
    for (size_t index = 0; index < 32; ++index) output << "\tr" << index;
    output << "\tstore_address\tstore_width\tstore_bytes\n";
    for (size_t step = 0; step < trace.size(); ++step) {
        const Event& event = trace[step];
        output << std::dec << step << '\t' << std::hex << event.pc << '\t'
               << event.instruction << '\t' << event.nextPC;
        for (uint64_t value : event.registers) output << '\t' << value;
        if (!event.hasStore) {
            output << "\t-\t0\t-\n";
        } else {
            output << '\t' << event.storeAddress << '\t' << std::dec
                   << static_cast<unsigned>(event.storeWidth) << '\t' << std::hex;
            for (uint8_t byte : event.storeBytes) {
                output << std::setw(2) << std::setfill('0') << static_cast<unsigned>(byte);
            }
            output << '\n';
        }
    }
}

std::vector<uint8_t> relevantMemory(const ia64::IMemory& memory) {
    std::vector<uint8_t> result;
    for (uint64_t page : {kArrayPage, kTestData, kStackPage}) {
        auto bytes = readBytes(memory, page, 4096);
        result.insert(result.end(), bytes.begin(), bytes.end());
    }
    return result;
}

bool isBoundary(const ia64::VirtualMachine& vm, const std::string& name) {
    if (name == "before-first-array-store") return vm.getIP() == 0x1000c && vm.readGR(5) == 0;
    if (name == "after-first-array-store") return vm.getIP() == 0x10010 && vm.readGR(5) == 0;
    if (name == "partway-array-initialization") return vm.getIP() == 0x1000c && vm.readGR(5) == 37;
    if (name == "before-array-load") return vm.getIP() == 0x1002c && vm.readGR(6) == 0;
    if (name == "inside-array-summation") return vm.getIP() == 0x10030 && vm.readGR(6) == 50;
    if (name == "after-stack-frame-created") return vm.getIP() == 0x10080;
    if (name == "after-return-address-saved") return vm.getIP() == 0x10084;
    if (name == "inside-nested-call") return vm.getIP() == 0x1009c;
    if (name == "before-stack-restoration") return vm.getIP() == 0x1008c;
    if (name == "before-final-boundary") return vm.getIP() == 0x10078;
    return false;
}

void testProductionProgramAndReplay(const std::vector<uint8_t>& program,
                                    const std::vector<uint8_t>& operations) {
    const std::filesystem::path evidence(LA64_PHASE3_EVIDENCE_DIR);
    std::filesystem::create_directories(evidence);
    ia64::VirtualMachine full(kMemorySize, 1, "LA64");
    prepareVM(full, program);
    check(full.getIP() == kCode && full.readGR(3) == kStackTop &&
              full.readGR(4) == kArray && full.readGR(9) == kTestData,
          "production VM begins at the qualified PC with only harness GPRs initialized");
    bool initialRegistersMatch = full.readGR(0) == 0;
    for (size_t index = 1; index < 32; ++index) {
        const uint64_t expected = index == 3 ? kStackTop :
                                  index == 4 ? kArray :
                                  index == 9 ? kTestData : 0;
        initialRegistersMatch &= full.readGR(index) == expected;
    }
    check(initialRegistersMatch,
          "all 32 initial GPR values match the independent QEMU harness state");
    writeBytes(evidence / "guide-memory-backed-initial-memory.bin",
               relevantMemory(full.getMemory()));
    {
        std::ofstream output(evidence / "guide-memory-backed-initial-state.txt", std::ios::trunc);
        output << "pc=" << std::hex << full.getIP() << '\n';
        for (size_t index = 0; index < 32; ++index) {
            output << std::dec << 'r' << index << "=0x" << std::hex
                   << full.readGR(index) << '\n';
        }
    }
    const auto fullTrace = runToCompletion(full);
    check(full.getIP() == kDone && plugin(full).retiredInstructions() == fullTrace.size() &&
              full.getCyclesExecuted() == fullTrace.size(),
          "production VM reaches host stop boundary with one retirement per successful step");
    check(plugin(full).retiredInstructions() > 0 && full.readGR(5) == 5050,
          "guest array load loop computes the expected accumulator value 5050");
    check(full.readGR(3) == kStackTop && full.readGR(4) == kArray && full.readGR(20) == 1,
          "nested stack function restores SP, preserves array base, and returns once");
    check(full.readGR(10) == 0xffffffffffffff80ULL && full.readGR(11) == 0x80 &&
              full.readGR(12) == 0xffffffffffff8000ULL && full.readGR(13) == 0x8000 &&
              full.readGR(14) == 0xffffffff80000000ULL && full.readGR(15) == 0x80000000ULL &&
              full.readGR(16) == 0xffffffff80000000ULL,
          "production program demonstrates signed and unsigned byte, halfword, word, and doubleword loads");

    std::vector<uint8_t> expectedArray;
    expectedArray.reserve(800);
    for (uint64_t value = 1; value <= 100; ++value) {
        for (size_t byte = 0; byte < 8; ++byte) {
            expectedArray.push_back(static_cast<uint8_t>(value >> (byte * 8)));
        }
    }
    check(readBytes(full.getMemory(), kArray, expectedArray.size()) == expectedArray,
          "complete guest array memory contains exactly little-endian integers 1 through 100");
    std::array<uint8_t, 4096> expectedArrayPage{};
    for (size_t i = 0; i < expectedArrayPage.size(); ++i) {
        expectedArrayPage[i] = static_cast<uint8_t>(0x91u + i * 13u);
    }
    std::fill(expectedArrayPage.begin() + 8, expectedArrayPage.begin() + 8 + 800, 0);
    std::copy(expectedArray.begin(), expectedArray.end(), expectedArrayPage.begin() + 8);
    check(readBytes(full.getMemory(), kArrayPage, 4096) ==
              std::vector<uint8_t>(expectedArrayPage.begin(), expectedArrayPage.end()),
          "complete array page matches computed values and preserved prefix/suffix sentinels");

    std::array<uint8_t, 4096> expectedTestPage{};
    for (size_t i = 0; i < expectedTestPage.size(); ++i) {
        expectedTestPage[i] = static_cast<uint8_t>(0x43u + i * 17u);
    }
    expectedTestPage[0] = 0x80;
    expectedTestPage[1] = 0x7f;
    expectedTestPage[2] = 0x00;
    expectedTestPage[3] = 0x80;
    expectedTestPage[4] = 0x00;
    expectedTestPage[5] = 0x00;
    expectedTestPage[6] = 0x00;
    expectedTestPage[7] = 0x80;
    expectedTestPage[8] = 0x00;
    expectedTestPage[9] = 0x00;
    expectedTestPage[10] = 0x00;
    expectedTestPage[11] = 0x80;
    std::fill(expectedTestPage.begin() + 12, expectedTestPage.begin() + 16, 0xff);
    std::vector<uint8_t> expectedTest(expectedTestPage.begin(), expectedTestPage.end());
    expectedTest[16] = 0xff;
    expectedTest[18] = expectedTest[19] = 0xff;
    expectedTest[20] = expectedTest[21] = expectedTest[22] = expectedTest[23] = 0xff;
    std::fill(expectedTest.begin() + 24, expectedTest.begin() + 32, 0xff);
    check(readBytes(full.getMemory(), kTestData, 4096) == expectedTest,
          "complete test-data page confirms narrow-store truncation and neighboring sentinel preservation");

    std::vector<uint8_t> stackExpected(4096);
    for (size_t i = 0; i < stackExpected.size(); ++i) {
        stackExpected[i] = static_cast<uint8_t>(0x25u + i * 5u);
    }
    const uint64_t outerReturn = 0x10078;
    const uint64_t nestedReturn = 0x10088;
    for (size_t byte = 0; byte < 8; ++byte) {
        stackExpected.at(static_cast<size_t>(0xff8 + byte)) =
            static_cast<uint8_t>(outerReturn >> (byte * 8));
        stackExpected.at(static_cast<size_t>(0xfe8 + byte)) =
            static_cast<uint8_t>(nestedReturn >> (byte * 8));
    }
    check(readBytes(full.getMemory(), kStackPage, 4096) == stackExpected,
          "complete stack page contains saved nested return addresses and intact surrounding sentinels");

    writeTrace(evidence / "guide-memory-backed-trace.tsv", fullTrace);
    writeBytes(evidence / "guide-memory-backed-relevant-memory.bin",
               relevantMemory(full.getMemory()));
    {
        std::ofstream output(evidence / "guide-memory-backed-final-state.txt", std::ios::trunc);
        output << "pc=" << std::hex << full.getIP() << "\nretired=" << std::dec
               << plugin(full).retiredInstructions() << "\n";
        for (size_t index = 0; index < 32; ++index) {
            output << std::dec << 'r' << index << "=0x" << std::hex
                   << full.readGR(index) << '\n';
        }
    }

    const std::array<std::string, 10> boundaries{{
        "before-first-array-store", "after-first-array-store", "partway-array-initialization",
        "before-array-load", "inside-array-summation", "after-stack-frame-created",
        "after-return-address-saved", "inside-nested-call", "before-stack-restoration",
        "before-final-boundary"
    }};
    std::map<std::string, uint64_t> boundaryRetirements;
    for (const std::string& name : boundaries) {
        ia64::VirtualMachine source(kMemorySize, 1, "LA64");
        prepareVM(source, program);
        size_t prefixSteps = 0;
        while (!isBoundary(source, name)) {
            if (prefixSteps++ >= 2048 || !source.step()) {
                throw std::runtime_error("could not reach checkpoint boundary: " + name);
            }
        }
        const auto saved = source.captureVMSnapshot();
        const uint64_t savedPC = source.getIP();
        const uint64_t savedRetired = plugin(source).retiredInstructions();
        boundaryRetirements[name] = savedRetired;
        check(saved.architecture == "LA64" && saved.cpus.size() == 1 &&
                  !saved.cpus[0].isaState.empty() &&
                  saved.memoryState.data.size() == kMemorySize,
              name + " checkpoint captures LA64 CPU state and full RAM");
        const auto sourceTail = runToCompletion(source);
        const auto expectedRegisters = registers(source);
        const uint64_t expectedRetired = plugin(source).retiredInstructions();
        const auto expectedMemory = dynamic_cast<const ia64::Memory&>(source.getMemory()).CreateSnapshot();
        const auto expectedRelevant = relevantMemory(source.getMemory());

        // The saved checkpoint must not retain a pointer to the now-live VM.
        source.writeGR(4, 0xdeadbeefdeadbeefULL);
        const std::array<uint8_t, 8> scribble{{0xde,0xad,0xbe,0xef,0x11,0x22,0x33,0x44}};
        source.getMemory().Write(kArray, scribble.data(), scribble.size());
        dynamic_cast<ia64::Memory&>(source.getMemory()).GetMMU().SetPagePermissions(
            kArrayPage, ia64::PermissionFlags::READ);

        ia64::VirtualMachine replay(kMemorySize, 1, "LA64");
        prepareVM(replay, program);
        check(replay.restoreVMSnapshot(saved), name + " in-memory VM checkpoint restores");
        check(replay.getIP() == savedPC,
              name + " restore reaches captured boundary PC");
        const auto replayTail = runToCompletion(replay);
        check(replayTail == sourceTail,
              name + " remaining instruction, register, and store trace replays deterministically");
        check(replayTail.size() == expectedRetired - savedRetired,
              name + " replay retires exactly the remaining original instructions");
        check(registers(replay) == expectedRegisters &&
                  plugin(replay).retiredInstructions() == expectedRetired &&
                  replay.getIP() == kDone,
              name + " replay restores the same final GPRs, PC, and retirement count");
        const auto replayMemory = dynamic_cast<const ia64::Memory&>(replay.getMemory()).CreateSnapshot();
        check(replayMemory.data == expectedMemory.data &&
                  samePageTable(replayMemory.pageTable, expectedMemory.pageTable) &&
                  replayMemory.mmuEnabled == expectedMemory.mmuEnabled,
              name + " replay restores complete RAM and memory permission metadata");
        check(relevantMemory(replay.getMemory()) == expectedRelevant,
              name + " replay restores full array, test-data, and stack regions");
    }

    // A generic GXVMCKPT v2 file made after the actual guest stores must
    // restore RAM and NX permissions without changing the accepted format.
    ia64::VirtualMachine disk(kMemorySize, 1, "LA64");
    prepareVM(disk, program);
    const auto diskTrace = runToCompletion(disk);
    const auto diskMemory = dynamic_cast<const ia64::Memory&>(disk.getMemory()).CreateSnapshot();
    const auto diskRegisters = registers(disk);
    const auto diskPath = evidence / "memory-backed-after-stores.vmckpt";
    std::string error;
    check(disk.writeDiagnosticCheckpoint(diskPath.string(), "loongarch3-memory-backed", &error),
          "generic disk checkpoint writes after guest memory side effects: " + error);
    disk.writeGR(5, 0xbad0bad0bad0bad0ULL);
    const std::array<uint8_t, 8> diskScribble{{8,7,6,5,4,3,2,1}};
    disk.getMemory().Write(kArray, diskScribble.data(), diskScribble.size());
    dynamic_cast<ia64::Memory&>(disk.getMemory()).GetMMU().SetPagePermissions(
        kArrayPage, ia64::PermissionFlags::READ);
    error.clear();
    check(disk.readDiagnosticCheckpoint(diskPath.string(), "loongarch3-memory-backed", &error),
          "generic GXVMCKPT v2 disk checkpoint restores: " + error);
    const auto diskAfter = dynamic_cast<const ia64::Memory&>(disk.getMemory()).CreateSnapshot();
    check(registers(disk) == diskRegisters && disk.getIP() == kDone &&
              plugin(disk).retiredInstructions() == diskTrace.size(),
          "disk checkpoint restores final LA64 PC, GPRs, and instruction retirement state");
    check(diskAfter.data == diskMemory.data &&
              samePageTable(diskAfter.pageTable, diskMemory.pageTable) &&
              diskAfter.mmuEnabled == diskMemory.mmuEnabled,
          "disk checkpoint restores guest store bytes and all permission metadata");

    // Repeat a rejected read from the same valid checkpoint to prove the
    // structured fault is deterministic after production VM restoration.
    const auto faultProgram = toBytes(withOperands(wordAt(operations, 6), 6, 5, 0));
    ia64::VirtualMachine faultSource(0x10000, 1, "LA64");
    check(faultSource.init(), "fault-replay VM initializes");
    check(faultSource.loadProgram(faultProgram.data(), faultProgram.size(), 0x1000),
          "fault-replay instruction loads");
    faultSource.setEntryPoint(0x1000);
    auto& faultMemory = dynamic_cast<ia64::Memory&>(faultSource.getMemory());
    faultMemory.GetMMU().SetPagePermissions(0x1000, ia64::PermissionFlags::READ_EXECUTE);
    faultMemory.GetMMU().SetPagePermissions(0x2000, ia64::PermissionFlags::WRITE);
    faultSource.writeGR(5, 0x2000);
    faultSource.writeGR(6, 0xabcdef0123456789ULL);
    const auto faultSnapshot = faultSource.captureVMSnapshot();
    const bool firstFaultRetired = faultSource.step();
    const auto firstFault = plugin(faultSource).lastFault();
    check(!firstFaultRetired && firstFault &&
              firstFault->kind == loongarch64::FaultKind::DataReadPermissionDenied,
          "first denied memory operation faults without retiring");
    ia64::VirtualMachine faultReplay(0x10000, 1, "LA64");
    check(faultReplay.init(), "fault-replay target VM initializes");
    check(faultReplay.loadProgram(faultProgram.data(), faultProgram.size(), 0x1000),
          "fault-replay target instruction loads");
    faultReplay.setEntryPoint(0x1000);
    check(faultReplay.restoreVMSnapshot(faultSnapshot),
          "valid pre-fault checkpoint restores before repeated memory rejection");
    const bool secondFaultRetired = faultReplay.step();
    const auto secondFault = plugin(faultReplay).lastFault();
    check(!secondFaultRetired && secondFault && firstFault &&
              secondFault->kind == firstFault->kind && secondFault->pc == firstFault->pc &&
              secondFault->rawInstruction == firstFault->rawInstruction &&
              secondFault->effectiveAddress == firstFault->effectiveAddress &&
              secondFault->accessWidth == firstFault->accessWidth &&
              secondFault->isWrite == firstFault->isWrite &&
              faultReplay.getIP() == faultSource.getIP() &&
              faultReplay.readGR(6) == 0xabcdef0123456789ULL,
          "restored checkpoint deterministically repeats identical structured read fault");
}

} // namespace

int main() {
    try {
        const auto operations = loadBytes(LA64_MEMORY_OPS_FIXTURE_BIN_PATH);
        const auto program = loadBytes(LA64_MEMORY_BACKED_FIXTURE_BIN_PATH);
        testIndependentDecoder(operations);
        testLoadSemantics(operations);
        testStoreSemantics(operations);
        testFaultsAndMemoryPolicy(operations);
        testFixedSeedSemantics(operations);
        testProductionProgramAndReplay(program, operations);
    } catch (const std::exception& error) {
        ++failures;
        std::cerr << "FATAL: " << error.what() << '\n';
    }
    std::cout << "LA64 memory qualification checks: " << checks
              << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
