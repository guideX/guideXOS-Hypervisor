#include "IISA.h"
#include "IA64ISAPlugin.h"
#include "IA64EfiHandoffLayout.h"
#include "IA64SalFirmware.h"
#include "ExampleISAPlugin.h"
#include "ISAPluginRegistry.h"
#include "FATParser.h"
#include "PEParser.h"
#include "memory.h"
#include "decoder.h"
#include "ia64_decoders.h"
#include "cpu.h"
#include <iostream>
#include <cassert>
#include <cstring>
#include <map>
#include <stdexcept>
#include <cmath>
#include <array>
#include <algorithm>

using namespace ia64;

namespace ia64 {
struct IA64ISAPluginCheckpointTestAccess {
    static void allowDiagnosticWrite(IA64ISAPlugin& plugin) {
        plugin.efiHandoffCheckpointConsumed_ = true;
    }
    static void capturePredicateSnapshot(IA64ISAPlugin& plugin) {
        plugin.capturePredicateGroupSnapshot();
    }
};
}

class SparseMemory : public IMemory {
public:
    void Read(uint64_t address, uint8_t* dest, size_t size) const override {
        for (size_t i = 0; i < size; ++i) {
            const auto it = bytes_.find(address + i);
            dest[i] = it == bytes_.end() ? 0 : it->second;
        }
    }

    void Write(uint64_t address, const uint8_t* src, size_t size) override {
        for (size_t i = 0; i < size; ++i) {
            bytes_[address + i] = src[i];
        }
    }

    void loadBuffer(uint64_t address, const uint8_t* buffer, size_t size) override {
        Write(address, buffer, size);
    }

    void loadBuffer(uint64_t address, const std::vector<uint8_t>& buffer) override {
        Write(address, buffer.data(), buffer.size());
    }

    size_t GetTotalSize() const override { return 0; }
    void Clear() override { bytes_.clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }
    std::map<uint64_t, uint8_t> snapshot() const { return bytes_; }

private:
    std::map<uint64_t, uint8_t> bytes_;
};

class ReportedEfiSparseMemory : public SparseMemory {
public:
    size_t GetTotalSize() const override { return 0x20000000ULL; }
};

class SizedSparseMemory : public IMemory {
public:
    explicit SizedSparseMemory(uint64_t size) : size_(size) {}

    void Read(uint64_t address, uint8_t* dest, size_t size) const override {
        if (address > size_ || size > size_ - address) {
            throw std::out_of_range("sparse read outside guest RAM");
        }
        for (size_t i = 0; i < size; ++i) {
            const auto it = bytes_.find(address + i);
            dest[i] = it == bytes_.end() ? 0 : it->second;
        }
    }

    void Write(uint64_t address, const uint8_t* src, size_t size) override {
        if (address > size_ || size > size_ - address) {
            throw std::out_of_range("sparse write outside guest RAM");
        }
        for (size_t i = 0; i < size; ++i) {
            bytes_[address + i] = src[i];
        }
    }

    void loadBuffer(uint64_t address, const uint8_t* buffer, size_t size) override {
        Write(address, buffer, size);
    }

    void loadBuffer(uint64_t address, const std::vector<uint8_t>& buffer) override {
        Write(address, buffer.data(), buffer.size());
    }

    size_t GetTotalSize() const override { return static_cast<size_t>(size_); }
    void Clear() override { bytes_.clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }

private:
    uint64_t size_;
    std::map<uint64_t, uint8_t> bytes_;
};

class BoundedSparseMemory : public SizedSparseMemory {
public:
    using SizedSparseMemory::SizedSparseMemory;

    // Keep the fixed handoff addresses used by focused EFI service tests while
    // retaining SizedSparseMemory's real read/write bounds checks.
    size_t GetTotalSize() const override { return 0; }
};

class GuardedSparseMemory : public IMemory {
public:
    explicit GuardedSparseMemory(uint64_t forbiddenReadAddress)
        : forbiddenReadAddress_(forbiddenReadAddress) {}

    void Read(uint64_t address, uint8_t* dest, size_t size) const override {
        if (address == forbiddenReadAddress_) {
            throw std::runtime_error("forbidden descriptor probe");
        }
        for (size_t i = 0; i < size; ++i) {
            const auto it = bytes_.find(address + i);
            dest[i] = it == bytes_.end() ? 0 : it->second;
        }
    }

    void Write(uint64_t address, const uint8_t* src, size_t size) override {
        for (size_t i = 0; i < size; ++i) {
            bytes_[address + i] = src[i];
        }
    }

    void loadBuffer(uint64_t address, const uint8_t* buffer, size_t size) override {
        Write(address, buffer, size);
    }

    void loadBuffer(uint64_t address, const std::vector<uint8_t>& buffer) override {
        Write(address, buffer.data(), buffer.size());
    }

    size_t GetTotalSize() const override { return 0; }
    void Clear() override { bytes_.clear(); }
    const uint8_t* GetRawData() const override { return nullptr; }

private:
    uint64_t forbiddenReadAddress_;
    std::map<uint64_t, uint8_t> bytes_;
};

void writeLe16(std::vector<uint8_t>& buffer, size_t offset, uint16_t value) {
    buffer[offset] = static_cast<uint8_t>(value & 0xff);
    buffer[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xff);
}

void writeLe32(std::vector<uint8_t>& buffer, size_t offset, uint32_t value) {
    buffer[offset] = static_cast<uint8_t>(value & 0xff);
    buffer[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xff);
    buffer[offset + 2] = static_cast<uint8_t>((value >> 16) & 0xff);
    buffer[offset + 3] = static_cast<uint8_t>((value >> 24) & 0xff);
}

std::vector<uint8_t> makeFatImageWithBootLoader() {
    std::vector<uint8_t> image(8 * 512, 0);
    auto* boot = reinterpret_cast<guideXOS::FATBootSector*>(image.data());
    boot->bytesPerSector = 512;
    boot->sectorsPerCluster = 1;
    boot->reservedSectors = 1;
    boot->numFATs = 1;
    boot->rootEntryCount = 16;
    boot->totalSectors16 = 8;
    boot->mediaType = 0xF8;
    boot->sectorsPerFAT = 1;
    boot->bootSignature = 0x29;
    std::memcpy(boot->fileSystemType, "FAT16   ", 8);

    auto* fat = image.data() + 512;
    fat[0] = 0xF8;
    fat[1] = 0xFF;
    fat[2] = 0xFF;
    fat[3] = 0xFF;

    auto* root = reinterpret_cast<guideXOS::FATDirectoryEntry*>(image.data() + 1024);
    std::memcpy(root[0].filename, "EFI     ", 8);
    std::memcpy(root[0].extension, "   ", 3);
    root[0].attributes = guideXOS::ATTR_DIRECTORY;
    root[0].firstClusterLow = 2;
    std::memcpy(root[1].filename, "BOOTIA64", 8);
    std::memcpy(root[1].extension, "EFI", 3);
    root[1].attributes = guideXOS::ATTR_ARCHIVE;
    root[1].firstClusterLow = 4;
    root[1].fileSize = 8;
    root[2].filename[0] = 0x00;

    auto* efiDir = image.data() + 1536;
    auto* efiEntry = reinterpret_cast<guideXOS::FATDirectoryEntry*>(efiDir);
    std::memcpy(efiEntry[0].filename, "BOOT    ", 8);
    std::memcpy(efiEntry[0].extension, "   ", 3);
    efiEntry[0].attributes = guideXOS::ATTR_DIRECTORY;
    efiEntry[0].firstClusterLow = 3;
    efiEntry[1].filename[0] = 0x00;

    auto* bootDir = image.data() + 2048;
    auto* bootEntry = reinterpret_cast<guideXOS::FATDirectoryEntry*>(bootDir);
    std::memcpy(bootEntry[0].filename, "BOOTIA64", 8);
    std::memcpy(bootEntry[0].extension, "EFI", 3);
    bootEntry[0].attributes = guideXOS::ATTR_ARCHIVE;
    bootEntry[0].firstClusterLow = 4;
    bootEntry[0].fileSize = 8;
    bootEntry[1].filename[0] = 0x00;

    auto* data = image.data() + 2560;
    std::memcpy(data, "BOOTIA64", 8);
    return image;
}

std::vector<uint8_t> makeFatImageWithPayload(const std::vector<uint8_t>& payload) {
    constexpr size_t bytesPerSector = 512;
    constexpr size_t totalSectors = 4160;
    constexpr size_t firstFileCluster = 2;
    const size_t clusterCount = (payload.size() + bytesPerSector - 1) / bytesPerSector;
    assert(clusterCount > 0 && firstFileCluster + clusterCount < 128);

    std::vector<uint8_t> image(totalSectors * bytesPerSector, 0);
    writeLe16(image, 11, static_cast<uint16_t>(bytesPerSector));
    image[13] = 1; // One sector per cluster: each FAT cluster is 512 bytes.
    writeLe16(image, 14, 1);
    image[16] = 2;
    writeLe16(image, 17, 16);
    writeLe16(image, 19, static_cast<uint16_t>(totalSectors));
    image[21] = 0xF8;
    writeLe16(image, 22, 17);
    image[38] = 0x29;
    std::memcpy(image.data() + 54, "FAT16   ", 8);
    image[510] = 0x55;
    image[511] = 0xAA;

    const size_t fatOffset = bytesPerSector;
    const size_t secondFatOffset = 18 * bytesPerSector;
    writeLe16(image, fatOffset, 0xFFF8);
    writeLe16(image, fatOffset + 2, 0xFFFF);
    writeLe16(image, secondFatOffset, 0xFFF8);
    writeLe16(image, secondFatOffset + 2, 0xFFFF);
    for (size_t index = 0; index < clusterCount; ++index) {
        const uint16_t cluster = static_cast<uint16_t>(firstFileCluster + index);
        const uint16_t next = index + 1 == clusterCount
            ? 0xFFFF
            : static_cast<uint16_t>(cluster + 1);
        writeLe16(image, fatOffset + static_cast<size_t>(cluster) * 2, next);
        writeLe16(image, secondFatOffset + static_cast<size_t>(cluster) * 2, next);
    }

    const size_t rootOffset = 35 * bytesPerSector;
    std::memcpy(image.data() + rootOffset, "PAYLOAD ", 8);
    std::memcpy(image.data() + rootOffset + 8, "BIN", 3);
    image[rootOffset + 11] = guideXOS::ATTR_ARCHIVE;
    writeLe16(image, rootOffset + 26, static_cast<uint16_t>(firstFileCluster));
    writeLe32(image, rootOffset + 28, static_cast<uint32_t>(payload.size()));

    const size_t dataOffset = 36 * bytesPerSector;
    std::memcpy(image.data() + dataOffset, payload.data(), payload.size());
    return image;
}

std::vector<uint8_t> makeSyntheticIa64EfiLoadImage() {
    std::vector<uint8_t> image(0xA00, 0);

    guideXOS::DOSHeader dos{};
    dos.e_magic = 0x5A4D;
    dos.e_lfanew = 0x80;
    std::memcpy(image.data(), &dos, sizeof(dos));

    guideXOS::PEHeader pe{};
    pe.signature = 0x00004550;
    std::memcpy(image.data() + 0x80, &pe, sizeof(pe));

    guideXOS::COFFHeader coff{};
    coff.machine = guideXOS::IMAGE_FILE_MACHINE_IA64;
    coff.numberOfSections = 4;
    coff.sizeOfOptionalHeader = sizeof(guideXOS::PEOptionalHeader64);
    coff.characteristics = 0x2022;
    std::memcpy(image.data() + 0x84, &coff, sizeof(coff));

    guideXOS::PEOptionalHeader64 optional{};
    optional.magic = 0x20B;
    optional.addressOfEntryPoint = 0x2000;
    optional.baseOfCode = 0x1000;
    optional.imageBase = 0;
    optional.sectionAlignment = 0x1000;
    optional.fileAlignment = 0x200;
    optional.majorOperatingSystemVersion = 1;
    optional.majorSubsystemVersion = 1;
    optional.sizeOfImage = 0x5000;
    optional.sizeOfHeaders = 0x200;
    optional.subsystem = guideXOS::IMAGE_SUBSYSTEM_EFI_APPLICATION;
    std::memcpy(image.data() + 0x98, &optional, sizeof(optional));

    const auto writeSection = [&](size_t offset,
                                  const char* name,
                                  uint32_t virtualAddress,
                                  uint32_t rawOffset,
                                  uint32_t characteristics) {
        guideXOS::PESectionHeader section{};
        std::memcpy(section.name, name, std::min<size_t>(8, std::strlen(name)));
        section.virtualSize = 0x1000;
        section.virtualAddress = virtualAddress;
        section.sizeOfRawData = 0x200;
        section.pointerToRawData = rawOffset;
        section.characteristics = characteristics;
        std::memcpy(image.data() + offset, &section, sizeof(section));
    };
    writeSection(0x108, ".text", 0x1000, 0x200,
                 guideXOS::IMAGE_SCN_CNT_CODE |
                 guideXOS::IMAGE_SCN_MEM_EXECUTE |
                 guideXOS::IMAGE_SCN_MEM_READ);
    writeSection(0x130, ".data", 0x2000, 0x400,
                 guideXOS::IMAGE_SCN_CNT_INITIALIZED_DATA |
                 guideXOS::IMAGE_SCN_MEM_READ |
                 guideXOS::IMAGE_SCN_MEM_WRITE);
    writeSection(0x158, ".rela", 0x3000, 0x600,
                  guideXOS::IMAGE_SCN_CNT_INITIALIZED_DATA |
                  guideXOS::IMAGE_SCN_MEM_READ);
    writeSection(0x180, ".reloc", 0x4000, 0x800,
                  guideXOS::IMAGE_SCN_CNT_INITIALIZED_DATA |
                  guideXOS::IMAGE_SCN_MEM_READ);

    for (size_t index = 0; index < 0x200; ++index) {
        image[0x200 + index] = static_cast<uint8_t>(0xA0U + (index & 0x1FU));
    }
    const uint64_t descriptorCodeRva = 0x1000;
    const uint64_t descriptorGpRva = 0x1234;
    std::memcpy(image.data() + 0x400, &descriptorCodeRva, sizeof(descriptorCodeRva));
    std::memcpy(image.data() + 0x408, &descriptorGpRva, sizeof(descriptorGpRva));
    // REL64LSB uses the linked target contents as its addend.  The guest
    // gnu-efi self-relocator will add the load base to this value once.
    const uint64_t relocationInitialValue = 0x123;
    std::memcpy(image.data() + 0x420, &relocationInitialValue,
                sizeof(relocationInitialValue));

    guideXOS::ELFRelaEntry relocation{};
    relocation.info = guideXOS::R_IA64_DIR64LSB;
    relocation.offset = 0x2000;
    relocation.addend = 0x1000;
    std::memcpy(image.data() + 0x600, &relocation, sizeof(relocation));
    relocation.offset = 0x2008;
    relocation.addend = 0x1234;
    std::memcpy(image.data() + 0x618, &relocation, sizeof(relocation));
    relocation.offset = 0x2020;
    relocation.addend = 0x123;
    relocation.info = guideXOS::R_IA64_REL64LSB;
    std::memcpy(image.data() + 0x630, &relocation, sizeof(relocation));

    relocation.info = (static_cast<uint64_t>(1) << 32) |
                      guideXOS::R_IA64_FPTR64LSB;
    relocation.offset = 0x2030;
    relocation.addend = 0;
    std::memcpy(image.data() + 0x648, &relocation, sizeof(relocation));

    const uint32_t relocationPage = 0x2000;
    const uint32_t relocationBlockSize = 12;
    const uint16_t relocationCode =
        static_cast<uint16_t>((guideXOS::IMAGE_REL_BASED_DIR64 << 12) | 0x000);
    const uint16_t relocationGp =
        static_cast<uint16_t>((guideXOS::IMAGE_REL_BASED_DIR64 << 12) | 0x008);
    std::memcpy(image.data() + 0x800, &relocationPage, sizeof(relocationPage));
    std::memcpy(image.data() + 0x804, &relocationBlockSize, sizeof(relocationBlockSize));
    std::memcpy(image.data() + 0x808, &relocationCode, sizeof(relocationCode));
    std::memcpy(image.data() + 0x80A, &relocationGp, sizeof(relocationGp));
    return image;
}

std::vector<uint8_t> makeElToritoImageWithFatBootLoader(uint8_t platformId = 0xEF) {
    std::vector<uint8_t> image(64 * 2048, 0);
    auto* bootRecord = image.data() + 17 * 2048;
    bootRecord[0] = 0;
    std::memcpy(bootRecord + 1, "CD001", 5);
    bootRecord[6] = 1;
    std::memcpy(bootRecord + 7, "EL TORITO SPECIFICATION", 23);
    writeLe32(image, 17 * 2048 + 71, 18);

    auto* validation = image.data() + 18 * 2048;
    validation[0] = 1;
    validation[1] = platformId;
    validation[21] = 0x55;
    validation[22] = 0xAA;
    auto* entry = image.data() + 18 * 2048 + 32;
    entry[0] = 0x88;
    entry[1] = 0;
    writeLe16(image, 18 * 2048 + 34, 1);
    writeLe32(image, 18 * 2048 + 40, 19);

    auto fat = makeFatImageWithBootLoader();
    std::memcpy(image.data() + 19 * 2048, fat.data(), fat.size());
    return image;
}

class FakeBranchDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        InstructionEx branch(InstructionType::BR_COND, UnitType::B_UNIT);
        branch.SetPredicate(1);
        branch.SetBranchTarget(bundleIP + 0x1000);
        branch.SetRawBits(0x1);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeIndirectBranchDecoder : public IDecoder {
public:
    explicit FakeIndirectBranchDecoder(uint64_t target = 0x2408,
                                       bool branchRegisterTarget = false)
        : target_(target), branchRegisterTarget_(branchRegisterTarget) {}

    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx branch(InstructionType::BR_COND, UnitType::B_UNIT);
        branch.SetOperands(0, 6, 0);
        if (!branchRegisterTarget_) {
            branch.SetBranchTarget(target_);
        }
        branch.SetRawBits(0x200000c000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }

private:
    uint64_t target_;
    bool branchRegisterTarget_;
};

class FakeIndirectCallDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
        call.SetOperands(0, 6, 0);
        call.SetRawBits(0x200000c000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(call);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeEfiFieldLoadCallDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        if (bundleIP == 0x5000ULL) {
            InstructionEx load(InstructionType::LD8, UnitType::M_UNIT);
            load.SetOperands(14, 40, 0);
            load.SetImmediate(0);
            load.SetRawBits(0x5000ULL);
            bundle.instructions.push_back(load);
        } else {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 6, 0);
            call.SetRawBits(0x5010ULL);
            bundle.instructions.push_back(call);
        }
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeEfiPlabelFieldCallDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        if (bundleIP == 0x5000ULL) {
            InstructionEx loadField(InstructionType::LD8, UnitType::M_UNIT);
            loadField.SetOperands(14, 40, 0);
            loadField.SetImmediate(0);
            loadField.SetRawBits(0x5000ULL);
            bundle.instructions.push_back(loadField);
        } else if (bundleIP == 0x5010ULL) {
            InstructionEx loadCode(InstructionType::LD8, UnitType::M_UNIT);
            loadCode.SetOperands(15, 14, 0);
            loadCode.SetImmediate(0);
            loadCode.SetRawBits(0x5010ULL);
            bundle.instructions.push_back(loadCode);
        } else if (bundleIP == 0x5020ULL) {
            InstructionEx moveToBranch(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
            moveToBranch.SetOperands(6, 15, 0);
            moveToBranch.SetRawBits(0x5020ULL);
            bundle.instructions.push_back(moveToBranch);
        } else if (bundleIP == 0x5030ULL) {
            InstructionEx loadGp(InstructionType::LD8, UnitType::M_UNIT);
            loadGp.SetOperands(1, 14, 0);
            loadGp.SetImmediate(8);
            loadGp.SetRawBits(0x5030ULL);
            bundle.instructions.push_back(loadGp);
        } else {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 6, 0);
            call.SetRawBits(0x5040ULL);
            bundle.instructions.push_back(call);
        }
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeEfiProtocolRegistryDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
        call.SetOperands(0, bundleIP == 0x1a50ULL ? 0 : 6, 0);
        call.SetRawBits(0x200000c000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(call);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeSyntheticEfiPlabelReturnDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            // Model the plabel sequence's branch-register setup before br.call.
            InstructionEx loadEntry(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
            loadEntry.SetOperands(6, 15, 0);
            loadEntry.SetRawBits(0x10);
            bundle.instructions.push_back(loadEntry);
        } else if (bundleIP == 0x1010) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 6, 0);
            call.SetRawBits(0x20);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x1020) {
            // Model the caller's GP restoration after the service returns.
            InstructionEx restoreGp(InstructionType::MOV_GR, UnitType::I_UNIT);
            restoreGp.SetOperands(1, 41, 0);
            restoreGp.SetRawBits(0x30);
            bundle.instructions.push_back(restoreGp);
        } else if (bundleIP == 0x1030) {
            InstructionEx restoreReturnLink(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
            restoreReturnLink.SetOperands(0, 38, 0);
            restoreReturnLink.SetRawBits(0x40);
            bundle.instructions.push_back(restoreReturnLink);
        } else if (bundleIP == 0x1040) {
            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x50);
            bundle.instructions.push_back(ret);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeNestedLocateProtocolDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = true;
        bundle.stopAfterSlot[0] = true;

        if (bundleIP == 0x1000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x2000);
            call.SetRawBits(0x10);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x2000) {
            InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
            alloc.SetOperands(35, 0, 0);
            alloc.SetImmediate(9 | (static_cast<uint64_t>(6) << 7));
            alloc.SetRawBits(0x20);
            bundle.instructions.push_back(alloc);
        } else if (bundleIP == 0x2010) {
            InstructionEx copyProtocol(InstructionType::ADD, UnitType::I_UNIT);
            copyProtocol.SetOperands(38, 32, 0);
            copyProtocol.SetRawBits(0x30);
            bundle.instructions.push_back(copyProtocol);
        } else if (bundleIP == 0x2020) {
            InstructionEx copyRegistration(InstructionType::ADD, UnitType::I_UNIT);
            copyRegistration.SetOperands(39, 33, 0);
            copyRegistration.SetRawBits(0x40);
            bundle.instructions.push_back(copyRegistration);
        } else if (bundleIP == 0x2030) {
            InstructionEx copyInterface(InstructionType::ADD, UnitType::I_UNIT);
            copyInterface.SetOperands(36, 34, 0);
            copyInterface.SetRawBits(0x50);
            bundle.instructions.push_back(copyInterface);
        } else if (bundleIP == 0x2040) {
            InstructionEx setInterface(InstructionType::ADD, UnitType::I_UNIT);
            setInterface.SetOperands(40, 36, 0);
            setInterface.SetRawBits(0x60);
            bundle.instructions.push_back(setInterface);
        } else if (bundleIP == 0x2050) {
            InstructionEx loadEntry(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
            loadEntry.SetOperands(6, 15, 0);
            loadEntry.SetRawBits(0x70);
            bundle.instructions.push_back(loadEntry);
        } else if (bundleIP == 0x2060) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 6, 0);
            call.SetRawBits(0x80);
            bundle.instructions.push_back(call);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeDirectCallToDescriptorDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
        call.SetBranchTarget(0x4000);
        call.SetRawBits(0x200000c000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(call);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeDirectCallReturnBr4Decoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
        call.SetOperands(4, 0, 0);
        call.SetBranchTarget(0x2408);
        call.SetRawBits(0x200000c000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(call);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeIndirectCallFromB0ReturnBr4Decoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
        call.SetOperands(4, 0, 0);
        call.SetRawBits(0x200000c000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(call);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeIndirectCallFromB0WithSentinelDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(4, 0, 0);
            call.SetRawBits(0x200000c000ULL);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x2400) {
            InstructionEx targetWrite(InstructionType::MOV_IMM, UnitType::I_UNIT);
            targetWrite.SetOperands(8, 0, 0);
            targetWrite.SetImmediate(0x1122334455667788ULL);
            targetWrite.SetRawBits(0x2400ULL);
            bundle.instructions.push_back(targetWrite);
        } else if (bundleIP == 0x1010) {
            InstructionEx fallthroughWrite(InstructionType::MOV_IMM, UnitType::I_UNIT);
            fallthroughWrite.SetOperands(8, 0, 0);
            fallthroughWrite.SetImmediate(0x8877665544332211ULL);
            fallthroughWrite.SetRawBits(0x1010ULL);
            bundle.instructions.push_back(fallthroughWrite);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeBranchRegisterRoundTripDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx toBranch(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
        toBranch.SetOperands(0, 37, 0);
        toBranch.SetRawBits(0x1ULL);

        InstructionEx fromBranch(InstructionType::MOV_FROM_BR, UnitType::I_UNIT);
        fromBranch.SetOperands(10, 0, 0);
        fromBranch.SetRawBits(0x2ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MII;
        bundle.hasStop = false;
        bundle.instructions.push_back(toBranch);
        bundle.instructions.push_back(fromBranch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeIndirectSelfCallDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
        call.SetOperands(0, 0, 0);
        call.SetRawBits(0x2100001000ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(call);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeCountedLoopDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        InstructionEx branch(InstructionType::BR_CLOOP, UnitType::B_UNIT);
        branch.SetBranchTarget(bundleIP);
        branch.SetRawBits(0xb1ffffc140ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeImmediateCountedLoopDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = bundleIP == 0x1000 ? TemplateType::MII : TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            InstructionEx mov = decoder_.DecodeSlot(0x5411e000ULL, UnitType::I_UNIT, bundleIP);
            bundle.instructions.push_back(mov);
            return bundle;
        }

        InstructionEx increment(InstructionType::ADD_IMM, UnitType::I_UNIT);
        increment.SetOperands(8, 8, 0);
        increment.SetImmediate(1);

        InstructionEx nop(InstructionType::NOP, UnitType::I_UNIT);

        InstructionEx branch(InstructionType::BR_CLOOP, UnitType::B_UNIT);
        branch.SetBranchTarget(0x1010);

        bundle.instructions.push_back(increment);
        bundle.instructions.push_back(nop);
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }

private:
    InstructionDecoder decoder_;
};

class FakeCallCountedLoopDecoder : public IDecoder {
public:
    explicit FakeCallCountedLoopDecoder(int64_t targetDelta = -0x20)
        : targetDelta_(targetDelta) {}

    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        InstructionEx branch(InstructionType::BR_CALL, UnitType::B_UNIT);
        branch.SetOperands(5, 0, 0);
        const uint64_t target = targetDelta_ < 0
            ? bundleIP - static_cast<uint64_t>(-targetDelta_)
            : bundleIP + static_cast<uint64_t>(targetDelta_);
        branch.SetBranchTarget(target);
        branch.SetRawBits(0x5a100ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }

private:
    int64_t targetDelta_;
};

class FakeCompareBranchDecoder : public IDecoder {
public:
    explicit FakeCompareBranchDecoder(bool stopAfterCompare)
        : stopAfterCompare_(stopAfterCompare) {}

    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        InstructionEx compare(InstructionType::CMP_EQ, UnitType::I_UNIT);
        compare.SetOperands4(1, 0, 0, 2);
        compare.SetRawBits(0x2);

        InstructionEx branch(InstructionType::BR_COND, UnitType::B_UNIT);
        branch.SetPredicate(1);
        branch.SetBranchTarget(bundleIP + 0x1000);
        branch.SetRawBits(0x3);

        Bundle bundle;
        bundle.templateType = stopAfterCompare_ ? TemplateType::MI_I : TemplateType::MII;
        bundle.hasStop = stopAfterCompare_;
        bundle.stopAfterSlot[0] = stopAfterCompare_;
        bundle.instructions.push_back(compare);
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }

private:
    bool stopAfterCompare_;
};

class FakeCompareStoreDecoder : public IDecoder {
public:
    explicit FakeCompareStoreDecoder(bool stopAfterCompare)
        : stopAfterCompare_(stopAfterCompare) {}

    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        InstructionEx compare(InstructionType::CMP_EQ, UnitType::I_UNIT);
        compare.SetOperands4(1, 0, 0, 2);
        compare.SetRawBits(0x40);

        InstructionEx store(InstructionType::ST8, UnitType::M_UNIT);
        store.SetPredicate(1);
        store.SetOperands(10, 11, 0);
        store.SetRawBits(0x41);

        Bundle bundle;
        bundle.templateType = stopAfterCompare_ ? TemplateType::MI_I : TemplateType::MII;
        bundle.hasStop = stopAfterCompare_;
        bundle.stopAfterSlot[0] = stopAfterCompare_;
        bundle.instructions.push_back(compare);
        bundle.instructions.push_back(store);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }

private:
    bool stopAfterCompare_;
};

class FakeNullifiedUncCompareBranchDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        InstructionEx compare(InstructionType::CMP_EQ, UnitType::I_UNIT);
        compare.SetPredicate(6);
        compare.SetOperands4(0, 0, 0, 8);
        compare.SetCompareCompleter(CompareCompleter::UNC);

        InstructionEx branch(InstructionType::BR_COND, UnitType::B_UNIT);
        branch.SetPredicate(8);
        branch.SetBranchTarget(bundleIP + 0x1000);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(compare);
        bundle.instructions.push_back(branch);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeCallBridgeDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x2000);
            call.SetRawBits(0x10);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x2000) {
            InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
            alloc.SetOperands(60, 0, 0);
            alloc.SetImmediate(36 | (static_cast<uint64_t>(31) << 7));
            alloc.SetRawBits(0x20);
            bundle.instructions.push_back(alloc);

            InstructionEx clobberLocal(InstructionType::ADD, UnitType::I_UNIT);
            clobberLocal.SetOperands(36, 0, 0);
            clobberLocal.SetRawBits(0x21);
            bundle.instructions.push_back(clobberLocal);
        } else if (bundleIP == 0x2010) {
            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x30);
            bundle.instructions.push_back(ret);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeStaleCallFrameDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x2000);
            call.SetRawBits(0x10);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x2000) {
            InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
            alloc.SetOperands(50, 0, 0);
            alloc.SetImmediate(8 | (static_cast<uint64_t>(6) << 7));
            alloc.SetRawBits(0x20);
            bundle.instructions.push_back(alloc);

            InstructionEx saveOuterReturn(InstructionType::MOV_FROM_BR, UnitType::I_UNIT);
            saveOuterReturn.SetOperands(38, 0, 0);
            saveOuterReturn.SetRawBits(0x200);
            bundle.instructions.push_back(saveOuterReturn);

            InstructionEx nestedCall(InstructionType::BR_CALL, UnitType::B_UNIT);
            nestedCall.SetOperands(0, 0, 0);
            nestedCall.SetBranchTarget(0x3000);
            nestedCall.SetRawBits(0x21);
            bundle.instructions.push_back(nestedCall);
        } else if (bundleIP == 0x2010) {
            InstructionEx restoreOuterPfs(InstructionType::MOV_TO_AR, UnitType::M_UNIT);
            restoreOuterPfs.SetOperands(64, 50, 0);
            restoreOuterPfs.SetRawBits(0x201);
            bundle.instructions.push_back(restoreOuterPfs);

            InstructionEx restoreOuterReturn(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
            restoreOuterReturn.SetOperands(0, 38, 0);
            restoreOuterReturn.SetRawBits(0x202);
            bundle.instructions.push_back(restoreOuterReturn);

            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x203);
            bundle.instructions.push_back(ret);
        } else if (bundleIP == 0x3000) {
            InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
            alloc.SetOperands(51, 0, 0);
            alloc.SetImmediate(5 | (static_cast<uint64_t>(3) << 7));
            alloc.SetRawBits(0x30);
            bundle.instructions.push_back(alloc);

            InstructionEx restorePfs(InstructionType::MOV_TO_AR, UnitType::M_UNIT);
            restorePfs.SetOperands(64, 51, 0);
            restorePfs.SetRawBits(0x31);
            bundle.instructions.push_back(restorePfs);

            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x32);
            bundle.instructions.push_back(ret);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeCompletedCallFrameDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x2000);
            call.SetRawBits(0x10);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x2000) {
            InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
            alloc.SetOperands(50, 0, 0);
            alloc.SetImmediate(8 | (static_cast<uint64_t>(6) << 7));
            alloc.SetRawBits(0x20);
            bundle.instructions.push_back(alloc);

            InstructionEx clobberLocal(InstructionType::MOV_GR, UnitType::I_UNIT);
            clobberLocal.SetOperands(35, 0, 0);
            clobberLocal.SetRawBits(0x21);
            bundle.instructions.push_back(clobberLocal);

            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x22);
            bundle.instructions.push_back(ret);
        } else if (bundleIP >= 0x4000 && bundleIP < 0x52d0) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x6000);
            call.SetRawBits(0x40);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x6000) {
            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x41);
            bundle.instructions.push_back(ret);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeCanonicalCallFrameReturnDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x04001000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x04002000);
            call.SetRawBits(0x10);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x04002000) {
            InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
            alloc.SetOperands(50, 0, 0);
            alloc.SetImmediate(8 | (static_cast<uint64_t>(6) << 7));
            alloc.SetRawBits(0x20);
            bundle.instructions.push_back(alloc);

            InstructionEx setCanonicalReturn(InstructionType::MOV_TO_BR, UnitType::I_UNIT);
            setCanonicalReturn.SetOperands(0, 8, 0);
            setCanonicalReturn.SetRawBits(0x21);
            bundle.instructions.push_back(setCanonicalReturn);
        } else if (bundleIP == 0x04002010) {
            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x30);
            bundle.instructions.push_back(ret);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeEfiThunkReturnDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;

        if (bundleIP == 0x1000) {
            InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
            call.SetOperands(0, 0, 0);
            call.SetBranchTarget(0x1990);
            call.SetRawBits(0x10);
            bundle.instructions.push_back(call);
        } else if (bundleIP == 0x1990) {
            InstructionEx saveGp(InstructionType::MOV_GR, UnitType::I_UNIT);
            saveGp.SetOperands(61, 1, 0);
            saveGp.SetRawBits(0x20);
            bundle.instructions.push_back(saveGp);

            InstructionEx serviceThunk(InstructionType::BR_COND, UnitType::B_UNIT);
            serviceThunk.SetOperands(0, 6, 0);
            serviceThunk.SetRawBits(0x200000c000ULL);
            bundle.instructions.push_back(serviceThunk);
        } else if (bundleIP == 0x1fe00f80ULL) {
            InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
            ret.SetOperands(0, 0, 0);
            ret.SetRawBits(0x30);
            bundle.instructions.push_back(ret);
        }

        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeTopLevelReturnDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx ret(InstructionType::BR_RET, UnitType::B_UNIT);
        ret.SetOperands(0, 0, 0);
        ret.SetRawBits(0x108000100ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MIB;
        bundle.hasStop = false;
        bundle.instructions.push_back(ret);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeOutOfBoundsLoadDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx load(InstructionType::LD8, UnitType::M_UNIT);
        load.SetOperands(14, 8, 0);
        load.SetImmediate(8);
        load.SetRawBits(0x0badf00dULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MII;
        bundle.hasStop = false;
        bundle.instructions.push_back(load);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

class FakeOutOfBoundsProbeLoadDecoder : public IDecoder {
public:
    InstructionBundle DecodeBundleNew(const uint8_t* bundleData) const override {
        (void)bundleData;
        return InstructionBundle();
    }

    Bundle DecodeBundle(const uint8_t* bundleData) const override {
        return DecodeBundleAt(bundleData, 0);
    }

    Bundle DecodeBundleAt(const uint8_t* bundleData, uint64_t bundleIP) const override {
        (void)bundleData;
        (void)bundleIP;

        InstructionEx load(InstructionType::LD4, UnitType::M_UNIT);
        load.SetOperands(15, 14, 0);
        load.SetRawBits(0x8080e003c0ULL);

        Bundle bundle;
        bundle.templateType = TemplateType::MII;
        bundle.hasStop = false;
        bundle.instructions.push_back(load);
        return bundle;
    }

    InstructionEx DecodeInstruction(uint64_t rawBits, UnitType unit) const override {
        InstructionEx instr(InstructionType::UNKNOWN, unit);
        instr.SetRawBits(rawBits);
        return instr;
    }
};

// Test ISA state serialization/deserialization
void testISAStateSerialization() {
    std::cout << "Testing ISA state serialization...\n";
    
    // Create IA-64 state
    IA64ISAState state1;
    state1.getCPUState().SetGR(1, 0x1234567890ABCDEF);
    state1.getCPUState().SetGRPhysical(16, 0x1616ULL);
    state1.getCPUState().SetGRPhysical(NUM_GENERAL_REGISTERS, 0xB016ULL);
    state1.getCPUState().SetGRNaTPhysical(NUM_GENERAL_REGISTERS, true);
    state1.getCPUState().SetGRNaTPhysical(NUM_PHYSICAL_GENERAL_REGISTERS - 1, true);
    state1.getCPUState().SetPSR(IA64_PSR_BN_MASK);
    state1.getCPUState().SetIP(0x1000);
    state1.getCPUState().SetCFM(0x42);
    
    // Serialize
    std::vector<uint8_t> buffer(state1.getStateSize());
    state1.serialize(buffer.data());
    
    // Deserialize into new state
    IA64ISAState state2;
    state2.deserialize(buffer.data());
    
    // Verify
    assert(state2.getCPUState().GetGR(1) == 0x1234567890ABCDEF);
    assert(state2.getCPUState().GetGRPhysical(16) == 0x1616ULL);
    assert(state2.getCPUState().GetGRPhysical(NUM_GENERAL_REGISTERS) == 0xB016ULL);
    assert(!state2.getCPUState().GetGRNaTPhysical(16));
    assert(state2.getCPUState().GetGRNaTPhysical(NUM_GENERAL_REGISTERS));
    assert(state2.getCPUState().GetGRNaTPhysical(NUM_PHYSICAL_GENERAL_REGISTERS - 1));
    assert(state2.getCPUState().GetGR(16) == 0xB016ULL);
    assert(state2.getCPUState().GetIP() == 0x1000);
    assert(state2.getCPUState().GetCFM() == 0x42);
    
    std::cout << "  ? IA-64 state serialization works\n";
    
    // Test Example ISA state
    ExampleISAState exState1;
    exState1.generalRegisters[5] = 0x12345678;
    exState1.programCounter = 0x2000;
    
    std::vector<uint8_t> exBuffer(exState1.getStateSize());
    exState1.serialize(exBuffer.data());
    
    ExampleISAState exState2;
    exState2.deserialize(exBuffer.data());
    
    assert(exState2.generalRegisters[5] == 0x12345678);
    assert(exState2.programCounter == 0x2000);
    
    std::cout << "  ? Example ISA state serialization works\n";
}

// Test ISA plugin creation and basic operations
void testISAPluginCreation() {
    std::cout << "Testing ISA plugin creation...\n";
    
    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    
    // Create IA-64 plugin
    auto ia64Plugin = createIA64ISA(decoder);
    assert(ia64Plugin != nullptr);
    assert(ia64Plugin->getName() == "IA-64");
    assert(ia64Plugin->getVersion() == "1.0");
    assert(ia64Plugin->getWordSize() == 64);
    assert(ia64Plugin->isLittleEndian() == true);
    
    std::cout << "  ? IA-64 plugin created: " << ia64Plugin->getName() 
              << " v" << ia64Plugin->getVersion() << "\n";
    
    // Test reset
    ia64Plugin->reset();
    assert(ia64Plugin->getPC() == 0);
    
    std::cout << "  ? IA-64 plugin reset works\n";
    
    // Create Example ISA plugin
    auto examplePlugin = createExampleISA();
    assert(examplePlugin != nullptr);
    assert(examplePlugin->getName() == "Example-ISA");
    assert(examplePlugin->getVersion() == "1.0");
    assert(examplePlugin->getWordSize() == 32);
    
    std::cout << "  ? Example ISA plugin created: " << examplePlugin->getName()
              << " v" << examplePlugin->getVersion() << "\n";
}

// Test ISA plugin registry
void testISAPluginRegistry() {
    std::cout << "Testing ISA plugin registry...\n";
    
    // Check that IA-64 is auto-registered
    assert(ISAPluginRegistry::instance().isRegistered("IA-64"));
    
    std::cout << "  ? IA-64 is auto-registered\n";
    
    // Register Example ISA
    bool registered = ISAPluginRegistry::instance().registerISA("Example-ISA",
        [](void* data) -> std::unique_ptr<IISA> {
            return createExampleISA();
        });
    
    if (!registered) {
        // May already be registered, that's okay
        std::cout << "  ? Example-ISA already registered\n";
    } else {
        std::cout << "  ? Example-ISA registered\n";
    }
    
    // List registered ISAs
    auto isas = ISAPluginRegistry::instance().getRegisteredISAs();
    std::cout << "  Registered ISAs:\n";
    for (const auto& isaName : isas) {
        std::cout << "    - " << isaName << "\n";
    }
    
    assert(isas.size() >= 1);  // At least IA-64
    
    // Create ISA via registry
    InstructionDecoder decoder;
    IA64FactoryData factoryData(&decoder);
    
    auto ia64 = ISAPluginRegistry::instance().createISA("IA-64", &factoryData);
    assert(ia64 != nullptr);
    assert(ia64->getName() == "IA-64");
    
    std::cout << "  ? Created ISA via registry: " << ia64->getName() << "\n";
}

// Test ISA features
void testISAFeatures() {
    std::cout << "Testing ISA features...\n";
    
    InstructionDecoder decoder;
    auto ia64 = createIA64ISA(decoder);
    
    // Test IA-64 features
    assert(ia64->hasFeature("predication") == true);
    assert(ia64->hasFeature("register_rotation") == true);
    assert(ia64->hasFeature("bundles") == true);
    assert(ia64->hasFeature("speculation") == false);  // Not implemented yet
    
    std::cout << "  ? IA-64 features:\n";
    std::cout << "    - predication: " << ia64->hasFeature("predication") << "\n";
    std::cout << "    - register_rotation: " << ia64->hasFeature("register_rotation") << "\n";
    std::cout << "    - bundles: " << ia64->hasFeature("bundles") << "\n";
    
    // Test Example ISA features
    auto example = createExampleISA();
    assert(example->hasFeature("simple") == true);
    assert(example->hasFeature("fixed_width") == true);
    
    std::cout << "  ? Example ISA features:\n";
    std::cout << "    - simple: " << example->hasFeature("simple") << "\n";
    std::cout << "    - fixed_width: " << example->hasFeature("fixed_width") << "\n";
}

// Test Example ISA execution
void testExampleISAExecution() {
    std::cout << "Testing Example ISA execution...\n";
    
    Memory memory(64 * 1024);
    auto isa = createExampleISA();
    
    isa->reset();
    assert(isa->getPC() == 0);
    
    // Write a simple program to memory
    // Instruction format: [opcode:8][rd:5][rs1:5][rs2:5][unused:9]
    
    // NOP at address 0
    uint32_t nop = 0x00000000;  // opcode=0 (NOP)
    memory.write<uint32_t>(0, nop);
    
    // ADD r1, r0, r0 at address 4 (will set r1 to 0)
    uint32_t add = (0x01 << 24) | (1 << 19) | (0 << 14) | (0 << 9);  // ADD, rd=1, rs1=0, rs2=0
    memory.write<uint32_t>(4, add);
    
    // HALT at address 8
    uint32_t halt = 0xFF000000;  // opcode=0xFF (HALT)
    memory.write<uint32_t>(8, halt);
    
    // Execute NOP
    auto result1 = isa->step(memory);
    assert(result1 == ISAExecutionResult::CONTINUE);
    assert(isa->getPC() == 4);
    std::cout << "  ? NOP executed, PC advanced to " << isa->getPC() << "\n";
    
    // Execute ADD
    auto result2 = isa->step(memory);
    assert(result2 == ISAExecutionResult::CONTINUE);
    assert(isa->getPC() == 8);
    std::cout << "  ? ADD executed, PC advanced to " << isa->getPC() << "\n";
    
    // Execute HALT
    auto result3 = isa->step(memory);
    assert(result3 == ISAExecutionResult::HALT);
    std::cout << "  ? HALT executed, execution stopped\n";
}

void testIA64BranchPredicateExecution() {
    std::cout << "Testing IA-64 predicated branch execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeBranchDecoder decoder;

    auto notTaken = createIA64ISA(decoder);
    auto& notTakenState = dynamic_cast<IA64ISAState&>(notTaken->getState());
    notTakenState.getCPUState().SetIP(0x1000);
    notTakenState.getCPUState().SetPR(1, false);
    assert(notTaken->step(memory) == ISAExecutionResult::CONTINUE);
    assert(notTaken->getPC() == 0x1010);

    auto taken = createIA64ISA(decoder);
    auto& takenState = dynamic_cast<IA64ISAState&>(taken->getState());
    takenState.getCPUState().SetIP(0x1000);
    takenState.getCPUState().SetPR(1, true);
    assert(taken->step(memory) == ISAExecutionResult::CONTINUE);
    assert(taken->getPC() == 0x2000);

    std::cout << "  ? False-predicated branch falls through; true predicate branches\n";
}

void testIA64CountedLoopBranchExecution() {
    std::cout << "Testing IA-64 counted loop branch execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeCountedLoopDecoder decoder;
    auto taken = createIA64ISA(decoder);
    auto& takenState = dynamic_cast<IA64ISAState&>(taken->getState());
    takenState.getCPUState().SetIP(0x1000);
    takenState.getCPUState().SetAR(65, 2);
    assert(taken->step(memory) == ISAExecutionResult::CONTINUE);
    assert(taken->getPC() == 0x1000);
    assert(takenState.getCPUState().GetAR(65) == 1);

    auto fallthrough = createIA64ISA(decoder);
    auto& fallthroughState = dynamic_cast<IA64ISAState&>(fallthrough->getState());
    fallthroughState.getCPUState().SetIP(0x1000);
    fallthroughState.getCPUState().SetAR(65, 0);
    assert(fallthrough->step(memory) == ISAExecutionResult::CONTINUE);
    assert(fallthrough->getPC() == 0x1010);
    assert(fallthroughState.getCPUState().GetAR(65) == 0);

    std::cout << "  ? br.cloop decrements ar.lc and falls through at zero\n";
}

void testIA64CallDecodedCountedLoopExecution() {
    std::cout << "Testing IA-64 call-decoded counted loop execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeCallCountedLoopDecoder decoder;
    auto taken = createIA64ISA(decoder);
    auto& takenState = dynamic_cast<IA64ISAState&>(taken->getState());
    takenState.getCPUState().SetIP(0x1000);
    takenState.getCPUState().SetAR(65, 2);
    takenState.getCPUState().SetBR(5, 0);
    assert(taken->step(memory) == ISAExecutionResult::CONTINUE);
    assert(taken->getPC() == 0x0fe0);
    assert(takenState.getCPUState().GetAR(65) == 1);
    assert(takenState.getCPUState().GetBR(5) == 0);

    auto fallthrough = createIA64ISA(decoder);
    auto& fallthroughState = dynamic_cast<IA64ISAState&>(fallthrough->getState());
    fallthroughState.getCPUState().SetIP(0x1000);
    fallthroughState.getCPUState().SetAR(65, 0);
    fallthroughState.getCPUState().SetBR(5, 0);
    assert(fallthrough->step(memory) == ISAExecutionResult::CONTINUE);
    assert(fallthrough->getPC() == 0x1010);
    assert(fallthroughState.getCPUState().GetAR(65) == 0);
    assert(fallthroughState.getCPUState().GetBR(5) == 0);

    FakeCallCountedLoopDecoder selfDecoder(0);
    auto self = createIA64ISA(selfDecoder);
    auto& selfState = dynamic_cast<IA64ISAState&>(self->getState());
    selfState.getCPUState().SetIP(0x1000);
    selfState.getCPUState().SetAR(65, 1);
    selfState.getCPUState().SetBR(5, 0);
    assert(self->step(memory) == ISAExecutionResult::CONTINUE);
    assert(self->getPC() == 0x1000);
    assert(selfState.getCPUState().GetAR(65) == 0);
    assert(selfState.getCPUState().GetBR(5) == 0);
    assert(self->step(memory) == ISAExecutionResult::CONTINUE);
    assert(self->getPC() == 0x1010);

    std::cout << "  ? backward/self br.call b5 uses ar.lc and does not link\n";
}

void testIA64BranchPredicateGroupSnapshot() {
    std::cout << "Testing IA-64 branch predicate visibility across instruction groups...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeCompareBranchDecoder noStopDecoder(false);
    auto noStop = createIA64ISA(noStopDecoder);
    auto& noStopState = dynamic_cast<IA64ISAState&>(noStop->getState());
    noStopState.getCPUState().SetIP(0x1000);
    noStopState.getCPUState().SetPR(1, false);
    assert(noStop->step(memory) == ISAExecutionResult::CONTINUE);
    assert(noStop->step(memory) == ISAExecutionResult::CONTINUE);
    assert(noStop->getPC() == 0x2000);

    FakeCompareBranchDecoder stopDecoder(true);
    auto withStop = createIA64ISA(stopDecoder);
    auto& withStopState = dynamic_cast<IA64ISAState&>(withStop->getState());
    withStopState.getCPUState().SetIP(0x1000);
    withStopState.getCPUState().SetPR(1, false);
    assert(withStop->step(memory) == ISAExecutionResult::CONTINUE);
    assert(withStop->step(memory) == ISAExecutionResult::CONTINUE);
    assert(withStop->getPC() == 0x2000);

    std::cout << "  ? Same-group predicate write is visible to branches with or without a stop\n";
}

void testIA64NonBranchPredicateGroupSnapshot() {
    std::cout << "Testing IA-64 non-branch predicate visibility across instruction groups...\n";

    const uint64_t dataAddr = 0x3000;
    const uint64_t dataValue = 0x123456789abcdef0ULL;

    Memory noStopMemory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    noStopMemory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    noStopMemory.write<uint64_t>(dataAddr, 0);

    FakeCompareStoreDecoder noStopDecoder(false);
    auto noStop = createIA64ISA(noStopDecoder);
    auto& noStopState = dynamic_cast<IA64ISAState&>(noStop->getState());
    noStopState.getCPUState().SetIP(0x1000);
    noStopState.getCPUState().SetPR(1, false);
    noStopState.getCPUState().SetGR(10, dataAddr);
    noStopState.getCPUState().SetGR(11, dataValue);
    assert(noStop->step(noStopMemory) == ISAExecutionResult::CONTINUE);
    assert(noStop->step(noStopMemory) == ISAExecutionResult::CONTINUE);
    assert(noStopMemory.read<uint64_t>(dataAddr) == 0);

    Memory stopMemory(64 * 1024);
    stopMemory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    stopMemory.write<uint64_t>(dataAddr, 0);

    FakeCompareStoreDecoder stopDecoder(true);
    auto withStop = createIA64ISA(stopDecoder);
    auto& withStopState = dynamic_cast<IA64ISAState&>(withStop->getState());
    withStopState.getCPUState().SetIP(0x1000);
    withStopState.getCPUState().SetPR(1, false);
    withStopState.getCPUState().SetGR(10, dataAddr);
    withStopState.getCPUState().SetGR(11, dataValue);
    assert(withStop->step(stopMemory) == ISAExecutionResult::CONTINUE);
    assert(withStop->step(stopMemory) == ISAExecutionResult::CONTINUE);
    assert(stopMemory.read<uint64_t>(dataAddr) == dataValue);

    std::cout << "  ? Same-group predicate write is deferred for stores; stop makes it visible\n";
}

void testIA64NullifiedUnconditionalCompareClearsPredicates() {
    std::cout << "Testing nullified IA-64 .unc compare predicate outputs...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeNullifiedUncCompareBranchDecoder decoder;
    auto plugin = createIA64ISA(decoder);
    auto& state = dynamic_cast<IA64ISAState&>(plugin->getState());
    state.getCPUState().SetIP(0x1000);
    state.getCPUState().SetPR(6, false);
    state.getCPUState().SetPR(8, true);

    assert(plugin->step(memory) == ISAExecutionResult::CONTINUE);
    assert(!state.getCPUState().GetPR(8));
    assert(plugin->step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin->getPC() == 0x1010);

    std::cout << "  ? A false qualifying predicate clears .unc outputs and prevents a stale-predicate branch\n";
}

void testIA64AddImm22Decode() {
    std::cout << "Testing IA-64 add imm22 decode...\n";

    InstructionDecoder decoder;
    InstructionEx add = decoder.DecodeSlot(0x12000000200ULL, UnitType::M_UNIT, 0x36e80);

    assert(add.GetType() == InstructionType::ADDL);
    assert(add.GetDst() == 8);
    assert(add.GetSrc1() == 0);
    assert(add.HasImmediate());
    assert(add.GetImmediate() == 0);
    assert(add.GetDisassembly() == "addl r8 = 0x0, r0");

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetGR(8, 0x1234);
    add.Execute(cpu, memory);
    assert(cpu.GetGR(8) == 0);

    std::cout << "  ? add imm22 raw boot slot decodes and executes\n";
}

void testIA64AddlImm22SourceDecode() {
    std::cout << "Testing IA-64 addl imm22 source decode...\n";

    InstructionDecoder decoder;
    InstructionEx add = decoder.DecodeSlot(0x12a80dd0380ULL, UnitType::M_UNIT, 0xac20);

    assert(add.GetType() == InstructionType::ADDL);
    assert(add.GetDst() == 14);
    assert(add.GetSrc1() == 1);
    assert(add.HasImmediate());
    assert(add.GetImmediate() == 0x3a868);
    assert(add.GetDisassembly() == "addl r14 = 0x3a868, r1");

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetGR(1, 0x100000);
    add.Execute(cpu, memory);
    assert(cpu.GetGR(14) == 0x13a868);

    InstructionEx second = decoder.DecodeSlot(0x12a80de03c0ULL, UnitType::M_UNIT, 0xac20);
    assert(second.GetType() == InstructionType::ADDL);
    assert(second.GetDst() == 15);
    assert(second.GetSrc1() == 1);
    assert(second.GetImmediate() == 0x3a870);
    assert(second.GetDisassembly() == "addl r15 = 0x3a870, r1");
    second.Execute(cpu, memory);
    assert(cpu.GetGR(15) == 0x13a870);

    std::cout << "  ? real modern-loader addl slots decode and execute\n";
}

uint64_t makeIA64AddlSlot(int64_t immediate, uint8_t destination,
                          uint8_t base, uint8_t predicate = 0) {
    assert(immediate >= -(1LL << 21) && immediate <= ((1LL << 21) - 1));
    const uint32_t encoded = static_cast<uint32_t>(immediate) & 0x3FFFFF;
    return (static_cast<uint64_t>(predicate & 0x3F)) |
           (static_cast<uint64_t>(destination & 0x7F) << 6) |
           (static_cast<uint64_t>(encoded & 0x7F) << 13) |
           (static_cast<uint64_t>(base & 0x3) << 20) |
           (static_cast<uint64_t>((encoded >> 16) & 0x1F) << 22) |
           (static_cast<uint64_t>((encoded >> 7) & 0x1FF) << 27) |
           (static_cast<uint64_t>((encoded >> 21) & 0x1) << 36) |
           (static_cast<uint64_t>(0x9) << 37);
}

void testIA64AddlImm22Boundaries() {
    std::cout << "Testing IA-64 addl imm22 field reconstruction and sign extension...\n";

    InstructionDecoder decoder;
    const int64_t cases[] = {1, 0x155555, 0x1FFFFF, -1, -0x155555, -0x200000};
    for (const int64_t immediate : cases) {
        InstructionEx addl = decoder.DecodeSlot(
            makeIA64AddlSlot(immediate, 17, 3, 5), UnitType::M_UNIT, 0x2000);
        assert(addl.GetType() == InstructionType::ADDL);
        assert(static_cast<int64_t>(addl.GetImmediate()) == immediate);
        assert(addl.GetDst() == 17);
        assert(addl.GetSrc1() == 3);

        CPUState cpu;
        Memory memory(64 * 1024);
        cpu.SetPR(5, true);
        cpu.SetGR(3, 0x100000);
        addl.Execute(cpu, memory);
        assert(static_cast<int64_t>(cpu.GetGR(17)) == 0x100000 + immediate);
    }

    const auto first = decoder.DecodeSlot(
        makeIA64AddlSlot(0x12345, 8, 0, 0), UnitType::M_UNIT, 0x2000);
    const auto varied = decoder.DecodeSlot(
        makeIA64AddlSlot(0x12345, 63, 3, 63), UnitType::M_UNIT, 0x2000);
    assert(first.GetImmediate() == varied.GetImmediate());
    assert(first.GetImmediate() == 0x12345);

    std::cout << "  ? distributed addl fields, signed limits, and unrelated fields pass\n";
}

uint64_t makeIA64Addp4Slot(uint8_t destination, uint8_t source, uint8_t base,
                           uint8_t predicate = 0) {
    return (static_cast<uint64_t>(predicate & 0x3F)      ) |
           (static_cast<uint64_t>(destination & 0x7F) << 6) |
           (static_cast<uint64_t>(source & 0x7F)      << 13) |
           (static_cast<uint64_t>(base & 0x7F)        << 20) |
           (static_cast<uint64_t>(0x8)                << 37) |
           (static_cast<uint64_t>(0x2)                << 29);
}

uint64_t makeIA64Addp4Imm14Slot(uint8_t destination, int16_t immediate,
                                uint8_t base, uint8_t predicate = 0) {
    const uint16_t encoded = static_cast<uint16_t>(immediate) & 0x3FFFU;
    return (static_cast<uint64_t>(predicate & 0x3F)) |
           (static_cast<uint64_t>(destination & 0x7F) << 6) |
           (static_cast<uint64_t>(encoded & 0x7F) << 13) |
           (static_cast<uint64_t>(base & 0x7F) << 20) |
           (static_cast<uint64_t>((encoded >> 7) & 0x3F) << 27) |
           (static_cast<uint64_t>(0x3) << 34) |
           (static_cast<uint64_t>((encoded >> 13) & 0x1) << 36) |
           (static_cast<uint64_t>(0x8) << 37);
}

void testIA64Addp4MUnitDecodeAndExecution() {
    std::cout << "Testing IA-64 A1 addp4 in M and I slots...\n";

    InstructionDecoder decoder;
    constexpr uint64_t raw = 0x1004001e440ULL;
    const InstructionEx mSlot = decoder.DecodeSlot(raw, UnitType::M_UNIT, 0x118c0);
    const InstructionEx iSlot = decoder.DecodeSlot(raw, UnitType::I_UNIT, 0x118c0);

    for (const InstructionEx* instruction : {&mSlot, &iSlot}) {
        assert(instruction->GetType() == InstructionType::ADDP4);
        assert(instruction->GetPredicate() == 0);
        assert(instruction->GetDst() == 17);
        assert(instruction->GetSrc1() == 15);
        assert(instruction->GetSrc2() == 0);
        assert(instruction->GetDisassembly() == "addp4 r17 = r15, r0");
    }

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetGR(15, 0xC000000012345678ULL);
    mSlot.Execute(cpu, memory);
    assert(cpu.GetGR(17) == 0x0000000012345678ULL);

    const InstructionEx pointerAdd = decoder.DecodeSlot(
        makeIA64Addp4Slot(17, 15, 14), UnitType::M_UNIT, 0x118c0);
    assert(pointerAdd.GetType() == InstructionType::ADDP4);
    assert(pointerAdd.GetDisassembly() == "addp4 r17 = r15, r14");
    cpu.SetGR(15, 0x00000000F0000001ULL);
    cpu.SetGR(14, 0xC000000080000003ULL);
    pointerAdd.Execute(cpu, memory);
    assert(cpu.GetGR(17) == 0x4000000070000004ULL);

    cpu.SetGR(15, 0x1000ULL);
    cpu.SetGR(14, 0x2000ULL);
    pointerAdd.Execute(cpu, memory);
    assert(cpu.GetGR(17) == 0x3000ULL);

    cpu.SetGRNaT(15, true);
    pointerAdd.Execute(cpu, memory);
    assert(cpu.GetGRNaT(17));

    cpu.SetGR(17, 0xABCULL);
    cpu.SetGRNaT(17, false);
    cpu.SetPR(1, false);
    const InstructionEx predicated = decoder.DecodeSlot(
        makeIA64Addp4Slot(17, 15, 14, 1), UnitType::M_UNIT, 0x118c0);
    predicated.Execute(cpu, memory);
    assert(cpu.GetGR(17) == 0xABCULL);
    assert(!cpu.GetGRNaT(17));

    std::cout << "  ? raw 0x1004001e440 routes through A decoding in M/I slots and executes architecturally\n";
}

void testIA64XmaAndImmediateAddp4Regressions() {
    std::cout << "Testing IA-64 XMA and immediate ADDP4 regressions...\n";

    InstructionDecoder decoder;
    CPUState cpu;
    Memory memory(64 * 1024);

    constexpr uint64_t xmaRaw = 0x1d048a10280ULL;
    const InstructionEx xma = decoder.DecodeSlot(xmaRaw, UnitType::F_UNIT, 0x36ed0);
    assert(xma.GetType() == InstructionType::XMA);
    assert(xma.GetDst() == 10);
    assert(xma.GetSrc1() == 10);
    assert(xma.GetSrc2() == 9);
    assert(xma.GetSrc3() == 8);
    assert(xma.GetDisassembly() == "xma.l f10 = f10, f9, f8");

    uint8_t f8[16] = {};
    uint8_t f9[16] = {};
    uint8_t f10[16] = {};
    f8[0] = 5;
    f9[0] = 7;
    f10[0] = 3;
    cpu.SetFR(8, f8);
    cpu.SetFR(9, f9);
    cpu.SetFR(10, f10);
    xma.Execute(cpu, memory);
    uint8_t lowResult[16] = {};
    cpu.GetFR(10, lowResult);
    assert(lowResult[0] == 26);

    const InstructionEx xmaH = decoder.DecodeSlot(
        0x1dc48a10280ULL, UnitType::F_UNIT, 0x36ed0);
    const InstructionEx xmaHu = decoder.DecodeSlot(
        0x1d848a10280ULL, UnitType::F_UNIT, 0x36ed0);
    assert(xmaH.GetType() == InstructionType::XMA_H);
    assert(xmaHu.GetType() == InstructionType::XMA_HU);
    uint8_t negativeOne[16] = {};
    uint8_t two[16] = {};
    uint8_t zero[16] = {};
    std::memset(negativeOne, 0xff, sizeof(negativeOne));
    std::memset(two, 0, sizeof(two));
    two[0] = 2;
    cpu.SetFR(10, negativeOne);
    cpu.SetFR(9, two);
    cpu.SetFR(8, zero);
    xmaH.Execute(cpu, memory);
    uint8_t highResult[16] = {};
    cpu.GetFR(10, highResult);
    uint64_t highSignificand = 0;
    for (int i = 0; i < 8; ++i) {
        highSignificand |= static_cast<uint64_t>(highResult[i]) << (i * 8);
    }
    assert(highSignificand == 0xffffffffffffffffULL);
    xmaHu.Execute(cpu, memory);
    cpu.GetFR(10, highResult);
    highSignificand = 0;
    for (int i = 0; i < 8; ++i) {
        highSignificand |= static_cast<uint64_t>(highResult[i]) << (i * 8);
    }
    assert(highSignificand == 1);

    constexpr uint64_t immediateRaw = 0x11df80fe940ULL;
    const InstructionEx immediate = decoder.DecodeSlot(
        immediateRaw, UnitType::M_UNIT, 0xf6e0);
    assert(immediate.GetType() == InstructionType::ADDP4);
    assert(immediate.GetDst() == 37);
    assert(immediate.GetSrc1() == 0);
    assert(immediate.HasImmediate());
    assert(static_cast<int64_t>(immediate.GetImmediate()) == -1);
    assert(immediate.GetDisassembly() == "addp4 r37 = -1, r0");
    cpu.SetGR(0, 0);
    immediate.Execute(cpu, memory);
    assert(cpu.GetGR(37) == 0xffffffffULL);

    const InstructionEx positive = decoder.DecodeSlot(
        makeIA64Addp4Imm14Slot(37, 5, 14), UnitType::M_UNIT, 0xf6e0);
    assert(positive.GetType() == InstructionType::ADDP4);
    assert(static_cast<int64_t>(positive.GetImmediate()) == 5);
    cpu.SetGR(14, 0xc000000080000003ULL);
    positive.Execute(cpu, memory);
    assert(cpu.GetGR(37) == 0x4000000080000008ULL);

    const InstructionEx falsePredicated = decoder.DecodeSlot(
        makeIA64Addp4Imm14Slot(37, 5, 14, 1), UnitType::M_UNIT, 0xf6e0);
    cpu.SetPR(1, false);
    cpu.SetGR(37, 0xfeedfaceULL);
    falsePredicated.Execute(cpu, memory);
    assert(cpu.GetGR(37) == 0xfeedfaceULL);

    cpu.SetPR(1, true);
    cpu.SetGRNaT(14, true);
    positive.Execute(cpu, memory);
    assert(cpu.GetGRNaT(37));

    std::cout << "  ? raw XMA, XMA.H/XMA.HU, and immediate ADDP4 regressions pass\n";
}

void testIA64FnmaF1Regression() {
    std::cout << "Testing IA-64 F1 FNMA regression...\n";

    InstructionDecoder decoder;
    CPUState cpu;
    Memory memory(64 * 1024);
    constexpr uint64_t raw = 0x184509022c6ULL;
    constexpr uint64_t integerExponent = 0x1003EULL;
    auto read64 = [](const uint8_t* bytes) {
        uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            value |= static_cast<uint64_t>(bytes[i]) << (i * 8);
        }
        return value;
    };

    auto setIntegerFormat = [&](uint8_t reg, uint64_t significand, bool negative = false) {
        uint8_t bytes[16] = {};
        for (int i = 0; i < 8; ++i) {
            bytes[i] = static_cast<uint8_t>(significand >> (i * 8));
        }
        uint64_t signAndExponent = integerExponent;
        if (negative) {
            signAndExponent |= 1ULL << 17;
        }
        for (int i = 0; i < 8; ++i) {
            bytes[8 + i] = static_cast<uint8_t>(signAndExponent >> (i * 8));
        }
        cpu.SetFR(reg, bytes);
    };

    const InstructionEx fnma = decoder.DecodeSlot(raw, UnitType::F_UNIT, 0x37060);
    assert(fnma.GetType() == InstructionType::FNMA);
    assert(fnma.GetPredicate() == 6);
    assert(fnma.GetDst() == 11);
    assert(fnma.GetSrc1() == 9);
    assert(fnma.GetSrc2() == 10);
    assert(fnma.GetSrc3() == 1);
    assert(fnma.GetDisassembly() == "fnma.s1 f11 = f9, f10, f1");

    // Exact Debian helper instruction: fma.s1 f8 = f14, f1, f0.
    const InstructionEx helperFma = decoder.DecodeSlot(
        0x10408e00200ULL, UnitType::F_UNIT, 0x37020);
    assert(helperFma.GetType() == InstructionType::FMA);
    assert(helperFma.GetDst() == 8);
    assert(helperFma.GetSrc1() == 14);
    assert(helperFma.GetSrc2() == 1);
    assert(helperFma.GetSrc3() == 0);
    assert(helperFma.GetDisassembly() == "fma.s1 f8 = f14, f1, f0");

    // f1 is the architectural +1.0 register-format constant.  The exact
    // Debian instruction therefore computes 1 - (3 * 2) = -5 even after an
    // attempted write to f1.
    cpu.SetAR(40, 1ULL << 9); // FPSR.sf1: double precision, round-to-nearest.
    cpu.SetPR(6, true);
    setIntegerFormat(9, 3);
    setIntegerFormat(10, 2);
    setIntegerFormat(1, 7);
    fnma.Execute(cpu, memory);
    uint8_t result[16] = {};
    cpu.GetFR(11, result);
    assert(read64(result) == 0xA000000000000000ULL);
    assert(read64(result + 8) == 0x30001ULL);

    setIntegerFormat(14, 0x224);
    helperFma.Execute(cpu, memory);
    uint8_t helperResult[16] = {};
    cpu.GetFR(8, helperResult);
    assert(read64(helperResult) == 0x8900000000000000ULL);
    assert(read64(helperResult + 8) == 0x10008ULL);

    // A false qualifying predicate must leave the destination untouched.
    setIntegerFormat(11, 0xA5A5);
    cpu.SetPR(6, false);
    fnma.Execute(cpu, memory);
    cpu.GetFR(11, result);
    assert(read64(result) == 0xA5A5ULL);

    // NaTVal propagates through all three F1 operands.
    uint8_t natVal[16] = {};
    natVal[8] = 0xFE;
    natVal[9] = 0xFF;
    natVal[10] = 0x01;
    cpu.SetFR(9, natVal);
    cpu.SetPR(6, true);
    fnma.Execute(cpu, memory);
    cpu.GetFR(11, result);
    assert(std::memcmp(result, natVal, sizeof(natVal)) == 0);

    // f1 remains +1.0 after another attempted write; 1 - (1 * 1) cancels
    // exactly to +0.
    setIntegerFormat(9, 1);
    setIntegerFormat(10, 1);
    setIntegerFormat(1, (1ULL << 53) + 2);
    fnma.Execute(cpu, memory);
    cpu.GetFR(11, result);
    assert(read64(result) == 0);
    assert(read64(result + 8) == 0);

    std::cout << "  ? raw 0x184509022c6 decodes, predicates, propagates NaTVal, and executes FNMA\n";
}

void testIA64ReciprocalApproximationRegression() {
    std::cout << "Testing IA-64 FRCPA/FRSQRTA regressions...\n";

    InstructionDecoder decoder;
    CPUState cpu;
    Memory memory(64 * 1024);

    uint8_t expectedF0[16] = {};
    uint8_t expectedF1[16] = {};
    const uint64_t oneSignificand = 0x8000000000000000ULL;
    const uint64_t oneExponent = 0xFFFFULL;
    std::memcpy(expectedF1, &oneSignificand, sizeof(oneSignificand));
    std::memcpy(expectedF1 + 8, &oneExponent, sizeof(oneExponent));
    uint8_t attemptedWrite[16] = {};
    std::memset(attemptedWrite, 0xA5, sizeof(attemptedWrite));
    cpu.SetFR(0, attemptedWrite);
    cpu.SetFR(1, attemptedWrite);
    uint8_t actualF0[16] = {};
    uint8_t actualF1[16] = {};
    cpu.GetFR(0, actualF0);
    cpu.GetFR(1, actualF1);
    assert(std::memcmp(actualF0, expectedF0, sizeof(actualF0)) == 0);
    assert(std::memcmp(actualF1, expectedF1, sizeof(actualF1)) == 0);

    constexpr uint64_t frcpaRaw = 0x630910280ULL;
    constexpr uint64_t frsqrtaRaw = 0x1e40c00280ULL;
    constexpr uint64_t exponentOne = 0x0FFFFULL;
    constexpr uint64_t exponentTwo = 0x10000ULL;

    auto read64 = [](const uint8_t* bytes) {
        uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            value |= static_cast<uint64_t>(bytes[i]) << (i * 8);
        }
        return value;
    };
    auto setFp = [&](uint8_t reg, uint64_t significand, uint64_t exponent,
                     bool negative = false) {
        uint8_t bytes[16] = {};
        for (int i = 0; i < 8; ++i) {
            bytes[i] = static_cast<uint8_t>(significand >> (i * 8));
            bytes[8 + i] = static_cast<uint8_t>(exponent >> (i * 8));
        }
        if (negative) {
            bytes[10] |= 0x02;
        }
        cpu.SetFR(reg, bytes);
    };
    auto setNatVal = [&](uint8_t reg) {
        uint8_t bytes[16] = {};
        bytes[8] = 0xFE;
        bytes[9] = 0xFF;
        bytes[10] = 0x01;
        cpu.SetFR(reg, bytes);
    };
    auto fpValue = [&](uint8_t reg) {
        uint8_t bytes[16] = {};
        cpu.GetFR(reg, bytes);
        const uint64_t significand = read64(bytes);
        const uint64_t signAndExponent = read64(bytes + 8);
        const int exponent = static_cast<int>(signAndExponent & 0x1FFFFULL);
        const bool negative = (signAndExponent & (1ULL << 17)) != 0;
        const long double magnitude = std::ldexp(
            static_cast<long double>(significand),
            exponent == 0 ? -16445 : exponent - 65535 - 63);
        return negative ? -magnitude : magnitude;
    };

    const InstructionEx frcpa = decoder.DecodeSlot(
        frcpaRaw, UnitType::F_UNIT, 0x37040);
    assert(frcpa.GetType() == InstructionType::FRCPA);
    assert(frcpa.GetUnit() == UnitType::F_UNIT);
    assert(frcpa.GetPredicate() == 0);
    assert(frcpa.GetPredicate2() == 6);
    assert(frcpa.GetDst() == 10);
    assert(frcpa.GetSrc1() == 8);
    assert(frcpa.GetSrc2() == 9);
    assert(frcpa.GetDisassembly() == "frcpa.s1 f10, p6 = f8, f9");

    const InstructionEx frsqrta = decoder.DecodeSlot(
        frsqrtaRaw, UnitType::F_UNIT, 0x37040);
    assert(frsqrta.GetType() == InstructionType::FRSQRTA);
    assert(frsqrta.GetPredicate() == 0);
    assert(frsqrta.GetPredicate2() == 8);
    assert(frsqrta.GetDst() == 10);
    assert(frsqrta.GetSrc1() == 12);
    assert(frsqrta.GetDisassembly() == "frsqrta.s3 f10, p8 = f12");

    // Ordinary positive finite input: p8 is the approximation-valid bit and
    // the result must meet the documented reciprocal-square-root bound.
    setFp(12, oneSignificand, exponentTwo);
    setFp(10, 0xA5A5ULL, exponentOne);
    cpu.SetPR(8, false);
    frsqrta.Execute(cpu, memory);
    assert(cpu.GetPR(8));
    const long double expected = 1.0L / std::sqrt(2.0L);
    const long double actual = fpValue(10);
    assert(std::fabs(actual - expected) / expected < 1.0e-12L);

    // False qp clears p2 and leaves the floating-point destination untouched.
    const InstructionEx falseQp = decoder.DecodeSlot(
        frsqrtaRaw | 1ULL, UnitType::F_UNIT, 0x37040);
    assert(falseQp.GetPredicate() == 1);
    setFp(10, 0x1234ULL, exponentOne);
    cpu.SetPR(1, false);
    cpu.SetPR(8, true);
    const long double beforeFalseQp = fpValue(10);
    falseQp.Execute(cpu, memory);
    assert(!cpu.GetPR(8));
    assert(fpValue(10) == beforeFalseQp);

    // Zero and negative finite input are special IEEE responses, not valid
    // approximation cases, so p8 must be cleared.
    setFp(12, 0, 0);
    cpu.SetPR(8, true);
    frsqrta.Execute(cpu, memory);
    assert(!cpu.GetPR(8));
    uint8_t zeroResult[16] = {};
    cpu.GetFR(10, zeroResult);
    assert(read64(zeroResult) == 0x8000000000000000ULL);
    assert((read64(zeroResult + 8) & 0x1FFFFULL) == 0x1FFFFULL);
    uint8_t negativeResult[16] = {};

    setFp(12, 0x8000000000000000ULL, 0x1FFFFULL);
    cpu.SetPR(8, true);
    frsqrta.Execute(cpu, memory);
    assert(!cpu.GetPR(8));
    cpu.GetFR(10, zeroResult);
    assert(read64(zeroResult) == 0);
    assert((read64(zeroResult + 8) & 0x1FFFFULL) == 0);

    setFp(12, 0x8000000000000000ULL, 0x1FFFFULL, true);
    cpu.SetPR(8, true);
    frsqrta.Execute(cpu, memory);
    assert(!cpu.GetPR(8));
    cpu.GetFR(10, negativeResult);
    assert((read64(negativeResult + 8) & 0x1FFFFULL) == 0x1FFFFULL);
    assert((read64(negativeResult) & 0xC000000000000000ULL) ==
           0xC000000000000000ULL);

    setFp(12, oneSignificand, exponentOne, true);
    cpu.SetPR(8, true);
    frsqrta.Execute(cpu, memory);
    assert(!cpu.GetPR(8));
    cpu.GetFR(10, negativeResult);
    assert((read64(negativeResult + 8) & 0x1FFFFULL) == 0x1FFFFULL);
    assert((read64(negativeResult) & 0xC000000000000000ULL) ==
           0xC000000000000000ULL);

    // NaTVal propagates and cannot authorize approximation.
    setNatVal(12);
    cpu.SetPR(8, true);
    frsqrta.Execute(cpu, memory);
    assert(!cpu.GetPR(8));
    uint8_t natResult[16] = {};
    cpu.GetFR(10, natResult);
    assert(read64(natResult) == 0);
    assert((read64(natResult + 8) & 0x3FFFFULL) == 0x1FFFEULL);

    // The exact Debian raw instruction is F6 FRCPA, not F7 FRSQRTA.
    setFp(8, oneSignificand, exponentOne);
    setFp(9, oneSignificand, exponentOne);
    setFp(10, 0x4321ULL, exponentOne);
    cpu.SetPR(6, false);
    frcpa.Execute(cpu, memory);
    assert(cpu.GetPR(6));
    assert(std::fabs(fpValue(10) - 1.0L) < 1.0e-12L);

    setFp(8, 0, 0);
    cpu.SetPR(6, true);
    frcpa.Execute(cpu, memory);
    assert(!cpu.GetPR(6));
    cpu.GetFR(10, zeroResult);
    assert(read64(zeroResult) == 0);

    std::cout << "  ? exact Debian FRCPA and independent FRSQRTA decode/execution regressions pass\n";
}

void testIA64GentooVariableShiftRegression() {
    std::cout << "Testing IA-64 Gentoo variable-SHL regression...\n";

    InstructionDecoder decoder;
    CPUState cpu;
    Memory memory(64 * 1024);
    constexpr uint64_t raw = 0xf240f24400ULL;

    auto decodeShl = [&decoder](uint8_t dst, uint8_t src, uint8_t count,
                                uint8_t qp) {
        constexpr uint64_t operandAndPredicateMask =
            (0x7fULL << 6) | (0x7fULL << 13) | (0x7fULL << 20) | 0x3fULL;
        const uint64_t encoded =
            (raw & ~operandAndPredicateMask) |
            (static_cast<uint64_t>(dst) << 6) |
            (static_cast<uint64_t>(src) << 13) |
            (static_cast<uint64_t>(count) << 20) | qp;
        return decoder.DecodeSlot(encoded, UnitType::I_UNIT, 0x18040);
    };

    const InstructionEx shl = decoder.DecodeSlot(raw, UnitType::I_UNIT, 0x18040);
    assert(shl.GetType() == InstructionType::SHL);
    assert(shl.GetPredicate() == 0);
    assert(shl.GetDst() == 16);
    assert(shl.GetSrc1() == 18);
    assert(shl.GetSrc2() == 15);
    assert(!shl.HasImmediate());
    assert(shl.GetDisassembly() == "shl r16 = r18, r15");

    constexpr uint64_t sourceValue = 0x123456789ULL;
    const uint64_t counts[] = {
        0, 1, 31, 32, 63, 64, 65, 127, 0x8000000000000000ULL};
    for (const uint64_t count : counts) {
        cpu.SetGR(18, sourceValue);
        cpu.SetGRNaT(18, false);
        cpu.SetGR(15, count);
        cpu.SetGRNaT(15, false);
        cpu.SetGR(16, 0xfeedfaceULL);
        cpu.SetGRNaT(16, true);
        shl.Execute(cpu, memory);
        const uint64_t expected = count > 63 ? 0 : sourceValue << count;
        assert(cpu.GetGR(16) == expected);
        assert(!cpu.GetGRNaT(16));
    }

    // Snapshotting sources before the write is required when the destination
    // aliases either source, including that source's NaT bit.
    const InstructionEx sourceAlias = decodeShl(18, 18, 15, 0);
    cpu.SetGR(18, sourceValue);
    cpu.SetGRNaT(18, true);
    cpu.SetGR(15, 4);
    cpu.SetGRNaT(15, false);
    sourceAlias.Execute(cpu, memory);
    assert(cpu.GetGR(18) == (sourceValue << 4));
    assert(cpu.GetGRNaT(18));

    const InstructionEx countAlias = decodeShl(15, 18, 15, 0);
    cpu.SetGR(18, sourceValue);
    cpu.SetGRNaT(18, false);
    cpu.SetGR(15, 4);
    cpu.SetGRNaT(15, true);
    countAlias.Execute(cpu, memory);
    assert(cpu.GetGR(15) == (sourceValue << 4));
    assert(cpu.GetGRNaT(15));

    cpu.SetGR(18, sourceValue);
    cpu.SetGRNaT(18, true);
    cpu.SetGR(15, 3);
    cpu.SetGRNaT(15, false);
    shl.Execute(cpu, memory);
    assert(cpu.GetGR(16) == (sourceValue << 3));
    assert(cpu.GetGRNaT(16));

    cpu.SetGRNaT(18, false);
    cpu.SetGRNaT(15, true);
    shl.Execute(cpu, memory);
    assert(cpu.GetGR(16) == (sourceValue << 3));
    assert(cpu.GetGRNaT(16));

    // Encoded GR0 operands read as zero, and writes to GR0 are discarded.
    const InstructionEx zeroSource = decodeShl(16, 0, 15, 0);
    cpu.SetGR(15, 3);
    cpu.SetGRNaT(15, false);
    zeroSource.Execute(cpu, memory);
    assert(zeroSource.GetDst() == 16 && zeroSource.GetSrc1() == 0);
    assert(cpu.GetGR(16) == 0);
    assert(!cpu.GetGRNaT(16));

    const InstructionEx zeroCount = decodeShl(16, 18, 0, 0);
    cpu.SetGR(18, sourceValue);
    cpu.SetGRNaT(18, false);
    zeroCount.Execute(cpu, memory);
    assert(zeroCount.GetSrc2() == 0);
    assert(cpu.GetGR(16) == sourceValue);

    const InstructionEx zeroDestination = decodeShl(0, 18, 15, 0);
    cpu.SetGR(18, sourceValue);
    cpu.SetGR(15, 3);
    cpu.SetGR(0, 0xfeedfaceULL);
    zeroDestination.Execute(cpu, memory);
    assert(zeroDestination.GetDst() == 0);
    assert(cpu.GetGR(0) == 0);
    assert(!cpu.GetGRNaT(0));

    const InstructionEx falseQp = decodeShl(16, 18, 15, 1);
    assert(falseQp.GetPredicate() == 1);
    cpu.SetPR(1, false);
    cpu.SetGR(16, 0xfeedfaceULL);
    cpu.SetGRNaT(16, true);
    cpu.SetGR(18, sourceValue);
    cpu.SetGRNaT(18, true);
    cpu.SetGR(15, 64);
    cpu.SetGRNaT(15, true);
    falseQp.Execute(cpu, memory);
    assert(cpu.GetGR(16) == 0xfeedfaceULL);
    assert(cpu.GetGRNaT(16));

    cpu.SetPR(1, true);
    falseQp.Execute(cpu, memory);
    assert(cpu.GetGR(16) == 0);
    assert(cpu.GetGRNaT(16));

    std::cout << "  ? raw variable SHL, unsigned counts, aliasing, predicates, NaT, and GR0 pass\n";
}

void testIA64ReturnBranchDecode() {
    std::cout << "Testing IA-64 return branch decode...\n";

    InstructionDecoder decoder;
    InstructionEx ret = decoder.DecodeSlot(0x108000100ULL, UnitType::B_UNIT, 0x36e80);

    assert(ret.GetType() == InstructionType::BR_RET);
    assert(ret.GetSrc1() == 0);
    assert(!ret.HasBranchTarget());
    assert(ret.GetDisassembly() == "br.ret b0");

    std::cout << "  ? raw boot return branch decodes as br.ret b0\n";
}

void testIA64IndirectCallDecode() {
    std::cout << "Testing IA-64 indirect call decode...\n";

    InstructionDecoder decoder;
    InstructionEx call = decoder.DecodeSlot(0x200000c000ULL, UnitType::B_UNIT, 0x1980);

    assert(call.GetType() == InstructionType::BR_CALL);
    assert(call.GetDst() == 0);
    assert(call.GetSrc1() == 6);
    assert(!call.HasBranchTarget());
    assert(call.GetDisassembly() == "br.call b0 = b6");

    std::cout << "  ? raw boot indirect service call decodes through b6 and links b0\n";
}

void testIA64IndirectConditionalBranchDecode() {
    std::cout << "Testing IA-64 indirect conditional branch decode...\n";

    InstructionDecoder decoder;
    InstructionEx branch = decoder.DecodeSlot(0x10000c000ULL, UnitType::B_UNIT, 0x36cc0);

    assert(branch.GetType() == InstructionType::BR_COND);
    assert(branch.GetSrc1() == 6);
    assert(!branch.HasBranchTarget());
    assert(branch.GetDisassembly() == "br.cond b6");

    std::cout << "  ? raw br.cond b6 preserves register-target semantics\n";
}

void testIA64IndirectSelfCallDecode() {
    std::cout << "Testing IA-64 hinted indirect self-call decode...\n";

    InstructionDecoder decoder;
    InstructionEx call = decoder.DecodeSlot(0x2100001000ULL, UnitType::B_UNIT, 0x1a50);

    assert(call.GetType() == InstructionType::BR_CALL);
    assert(call.GetDst() == 0);
    assert(call.GetSrc1() == 0);
    assert(!call.HasBranchTarget());
    assert(call.GetDisassembly() == "br.call b0 = b0");

    std::cout << "  ? raw boot hinted br.call b0 = b0 decodes as call, not cond\n";
}

void testIA64NopIDecode() {
    std::cout << "Testing IA-64 nop decode variants...\n";

    InstructionDecoder decoder;
    constexpr uint64_t encodedNopI = 0x08000000ULL;
    InstructionEx nopI = decoder.DecodeSlot(encodedNopI, UnitType::I_UNIT, 0x18d0);

    assert(nopI.GetType() == InstructionType::NOP);
    assert(nopI.GetRawBits() == encodedNopI);
    assert(nopI.GetDisassembly() == "nop");

    InstructionEx nopB = decoder.DecodeSlot(0x4000000000ULL, UnitType::B_UNIT, 0x18d0);

    assert(nopB.GetType() == InstructionType::NOP);
    assert(nopB.GetRawBits() == 0x4000000000ULL);
    assert(nopB.GetDisassembly() == "nop");

    std::cout << "  ? raw boot NOP slot decodes on I and B units\n";
}

void testIA64MoveFromBranchDecode() {
    std::cout << "Testing IA-64 move from branch register decode...\n";

    InstructionDecoder decoder;
    InstructionEx mov = decoder.DecodeSlot(0x188000f80ULL, UnitType::I_UNIT, 0x18e0);

    assert(mov.GetType() == InstructionType::MOV_FROM_BR);
    assert(mov.GetDst() == 62);
    assert(mov.GetSrc1() == 0);
    assert(mov.GetRawBits() == 0x188000f80ULL);
    assert(mov.GetDisassembly() == "mov r62 = b0");

    std::cout << "  ? raw boot branch-register move decodes as mov r62 = b0\n";
}

void testIA64MoveToAppRegisterDecode() {
    std::cout << "Testing IA-64 move to application register decode...\n";

    InstructionDecoder decoder;
    // x6=0x2a is the distinct register-source form mov ar3 = r2.
    InstructionEx mov = decoder.DecodeSlot(0x15411c000ULL, UnitType::I_UNIT, 0x6860);

    assert(mov.GetType() == InstructionType::MOV_TO_AR);
    assert(mov.GetDst() == 65);
    assert(mov.GetSrc1() == 14);
    assert(!mov.HasImmediate());
    assert(mov.GetDisassembly() == "mov ar.lc = r14");

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetGR(14, 0x1122334455667788ULL);
    cpu.SetCFM(0x1122000000000000ULL);
    mov.Execute(cpu, memory);
    assert(cpu.GetCFM() == 0x1122000000000000ULL);
    assert(cpu.GetAR(65) == 0x1122334455667788ULL);

    std::cout << "  ? register-source mov ar.lc = r14 decodes and updates ar.lc\n";
}

static uint64_t encodeIA64MovToArImmediate(int value, uint8_t ar = 65,
                                            uint8_t predicate = 0) {
    assert(value >= -128 && value <= 127);
    const uint8_t encoded = static_cast<uint8_t>(value);
    return (static_cast<uint64_t>(predicate) & 0x3F) |
           (static_cast<uint64_t>(0x0A) << 27) |
           ((static_cast<uint64_t>(encoded) & 0x7F) << 13) |
           ((static_cast<uint64_t>(encoded >> 7) & 0x1) << 36) |
           ((static_cast<uint64_t>(ar) & 0x7F) << 20);
}

void testIA64ImmediateMoveToAppRegisterDecode() {
    std::cout << "Testing IA-64 immediate move to application register decode...\n";

    const uint8_t authenticBundle[16] = {
        0x09, 0x00, 0x00, 0x00, 0x01, 0x00, 0xe0, 0x00,
        0x00, 0x00, 0x42, 0x00, 0xf0, 0x08, 0x2a, 0x00
    };
    InstructionDecoder decoder;
    Bundle bundle = decoder.DecodeBundleAt(authenticBundle, 0x61a0);

    assert(bundle.templateType == TemplateType::MMI_STOP);
    assert(bundle.instructions.size() == 3);
    assert(bundle.instructions[0].GetRawBits() == 0x00008000000ULL);
    assert(bundle.instructions[1].GetRawBits() == 0x10800000380ULL);
    assert(bundle.instructions[2].GetRawBits() == 0x0005411e000ULL);

    const InstructionEx& mov = bundle.instructions[2];
    assert(mov.GetType() == InstructionType::MOV_TO_AR);
    assert(mov.GetDst() == 65);
    assert(mov.GetPredicate() == 0);
    assert(mov.HasImmediate());
    assert(static_cast<int64_t>(mov.GetImmediate()) == 15);
    assert(mov.GetDisassembly() == "mov.i ar.lc = 15");

    const int values[] = {0, 1, 15, 31, 127, -128, -1};
    for (const int value : values) {
        const InstructionEx candidate = decoder.DecodeSlot(
            encodeIA64MovToArImmediate(value), UnitType::I_UNIT, 0x61ac);
        assert(candidate.GetType() == InstructionType::MOV_TO_AR);
        assert(candidate.GetDst() == 65);
        assert(candidate.HasImmediate());
        assert(static_cast<int64_t>(candidate.GetImmediate()) == value);
    }

    const InstructionEx predicated = decoder.DecodeSlot(
        encodeIA64MovToArImmediate(15, 65, 1), UnitType::I_UNIT, 0x61ac);
    assert(predicated.GetPredicate() == 1);

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetAR(65, 99);
    cpu.SetPR(1, false);
    predicated.Execute(cpu, memory);
    assert(cpu.GetAR(65) == 99);
    cpu.SetPR(1, true);
    predicated.Execute(cpu, memory);
    assert(cpu.GetAR(65) == 15);

    mov.Execute(cpu, memory);
    assert(cpu.GetAR(65) == 15);

    std::cout << "  ? authentic MMI_STOP slot 2 decodes as mov.i ar.lc = 15\n";
    std::cout << "  ? signed IMM8 values 0, 1, 15, 31, 127, -128, -1 decode correctly\n";
    std::cout << "  ? predicate qp is preserved and gates immediate execution\n";
    std::cout << "  ? immediate execution sets ar.lc to 15\n";
}

void testIA64ImmediateMoveCountedLoopExecution() {
    std::cout << "Testing IA-64 immediate ar.lc plus br.cloop execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1010, bundleBytes, sizeof(bundleBytes));

    FakeImmediateCountedLoopDecoder decoder;
    auto ia64 = createIA64ISA(decoder);
    auto& state = dynamic_cast<IA64ISAState&>(ia64->getState());
    state.getCPUState().SetIP(0x1000);

    assert(ia64->step(memory) == ISAExecutionResult::CONTINUE);
    assert(state.getCPUState().GetAR(65) == 15);
    assert(ia64->getPC() == 0x1010);

    for (int iteration = 0; iteration < 16; ++iteration) {
        assert(ia64->step(memory) == ISAExecutionResult::CONTINUE);
        assert(ia64->step(memory) == ISAExecutionResult::CONTINUE);
        assert(ia64->step(memory) == ISAExecutionResult::CONTINUE);
    }

    assert(state.getCPUState().GetAR(65) == 0);
    assert(state.getCPUState().GetGR(8) == 16);
    assert(ia64->getPC() == 0x1020);

    std::cout << "  ? ar.lc=15 executes the loop body 16 times and br.cloop falls through at zero\n";
}

void testIA64MoveToRotatingPredicateDecode() {
    std::cout << "Testing IA-64 move to rotating predicate decode...\n";

    const uint8_t bundleBytes[16] = {
        0x01, 0x10, 0x00, 0x40, 0x00, 0x21, 0x00, 0x31,
        0x88, 0x78, 0x29, 0x20, 0x00, 0x00, 0x00, 0x02
    };
    const uint64_t slot0Raw = 0x10802000080ULL;
    const uint64_t slot1Raw = 0x0A5E220C400ULL;
    const uint64_t slot2Raw = 0x400000040ULL;

    InstructionDecoder decoder;
    Bundle bundle = decoder.DecodeBundleAt(bundleBytes, 0x27ff0);

    assert(bundle.templateType == TemplateType::MII_STOP);
    assert(bundle.hasStop);
    assert(!bundle.stopAfterSlot[0]);
    assert(!bundle.stopAfterSlot[1]);
    assert(bundle.stopAfterSlot[2]);
    assert(bundle.instructions.size() == 3);
    assert(bundle.instructions[0].GetDisassembly() == "add r2 = r32, 0");
    assert(bundle.instructions[1].GetDisassembly() == "extr r16 = r34, 3, 61");
    assert(bundle.instructions[0].GetRawBits() == slot0Raw);
    assert(bundle.instructions[1].GetRawBits() == slot1Raw);
    assert(bundle.instructions[2].GetRawBits() == slot2Raw);

    // 0x03 is the MII encoding with both the internal stop after slot 1
    // and the final stop after slot 2.  This is the encoding used by the
    // ELILO localfs_open return sequence.
    uint8_t splitGroupBundle[16];
    std::memcpy(splitGroupBundle, bundleBytes, sizeof(splitGroupBundle));
    splitGroupBundle[0] = 0x03;
    Bundle splitGroup = decoder.DecodeBundleAt(splitGroupBundle, 0x27ff0);
    assert(splitGroup.templateType == TemplateType::MI_I_STOP);
    assert(!splitGroup.stopAfterSlot[0]);
    assert(splitGroup.stopAfterSlot[1]);
    assert(splitGroup.stopAfterSlot[2]);

    InstructionEx extr = decoder.DecodeSlot(slot1Raw, UnitType::I_UNIT, 0x27ff0);
    assert(extr.GetType() == InstructionType::EXTR);
    assert(extr.GetPredicate() == 0);
    assert(extr.GetDst() == 16);
    assert(extr.GetSrc1() == 34);
    assert(extr.HasImmediate());
    assert(extr.GetImmediate() == 0xF03ULL);
    assert(extr.GetDisassembly() == "extr r16 = r34, 3, 61");

    CPUState extrCpu;
    Memory extrMemory(64 * 1024);
    extrCpu.SetGR(34, 0xFFFFFFFFFFFFFFFFULL);
    extr.Execute(extrCpu, extrMemory);
    assert(extrCpu.GetGR(16) == 0x1FFFFFFFFFFFFFFFULL);
    assert(extrCpu.GetGR(34) == 0xFFFFFFFFFFFFFFFFULL);

    const InstructionEx& mov_pr_rot = bundle.instructions[2];
    assert(mov_pr_rot.GetType() == InstructionType::MOV_TO_PR_ROT);
    assert(mov_pr_rot.GetPredicate() == 0);
    assert(mov_pr_rot.HasImmediate());
    assert(mov_pr_rot.GetImmediate() == 0x10000ULL);
    assert(mov_pr_rot.GetDisassembly() == "mov pr.rot = 0x10000");

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetCFM(1ULL << 32);
    cpu.SetPR(16, false);
    cpu.SetPR(17, false);
    cpu.SetPR(18, true);
    cpu.SetPR(63, true);
    mov_pr_rot.Execute(cpu, memory);
    // mov pr.rot writes the unrotated PR16-PR63 view.  With RRB.PR=1,
    // logical PR16 names physical PR17 and logical PR63 names physical PR16.
    assert(cpu.GetPRUnrotated(16));
    assert(!cpu.GetPR(16));
    assert(!cpu.GetPR(17));
    assert(!cpu.GetPR(18));
    assert(cpu.GetPR(63));

    InstructionEx f_nop = decoder.DecodeSlot(0x8000000ULL, UnitType::F_UNIT, 0x28070);
    assert(f_nop.GetType() == InstructionType::NOP);
    assert(f_nop.GetRawBits() == 0x8000000ULL);
    assert(f_nop.GetDisassembly() == "nop");

    std::cout << "  ? memcpy bundle slot 2 decodes as mov pr.rot and writes the rotating predicate window\n";
}

void testIA64AddsImm14Decode() {
    std::cout << "Testing IA-64 adds imm14 decode...\n";

    InstructionDecoder decoder;
    InstructionEx add = decoder.DecodeSlot(0x119f8ce0300ULL, UnitType::I_UNIT, 0x2eec0);

    assert(add.GetType() == InstructionType::ADD_IMM);
    assert(add.GetDst() == 12);
    assert(add.GetSrc1() == 12);
    assert(add.HasImmediate());
    assert(static_cast<int64_t>(add.GetImmediate()) == -16);
    assert(add.GetRawBits() == 0x119f8ce0300ULL);
    assert(add.GetDisassembly() == "add r12 = r12, -16");

    CPUState cpu;
    Memory memory(64 * 1024);
    cpu.SetGR(12, 0x1000);
    add.Execute(cpu, memory);
    assert(cpu.GetGR(12) == 0x0ff0);

    std::cout << "  ? raw boot stack adjustment decodes and executes\n";
}

void testIA64MovlBootBundleDecode() {
    std::cout << "Testing IA-64 MLX movl boot bundle decode...\n";

    const uint8_t bundleBytes[16] = {
        0x05, 0x00, 0x00, 0x00, 0x01, 0xc0, 0xff, 0xff,
        0xff, 0xff, 0x7f, 0x80, 0x04, 0x80, 0x03, 0x6c
    };

    InstructionDecoder decoder;
    Bundle bundle = decoder.DecodeBundleAt(bundleBytes, 0x1010);

    assert(bundle.templateType == TemplateType::MLX_STOP);
    assert(bundle.instructions.size() == 2);
    assert(bundle.instructions[1].GetType() == InstructionType::MOVL);
    assert(bundle.instructions[1].GetDst() == 36);
    assert(bundle.instructions[1].HasImmediate());
    assert(bundle.instructions[1].GetImmediate() == 0xffffffffffdc8000ULL);

    CPUState cpu;
    Memory memory(64 * 1024);
    bundle.instructions[1].Execute(cpu, memory);
    assert(cpu.GetGR(36) == 0xffffffffffdc8000ULL);

    std::cout << "  ? raw boot MLX bundle decodes movl r36 = -0x238000\n";
}

void testIA64LegacyCallOutputInputs() {
    std::cout << "Testing IA-64 legacy call output/input register bridge...\n";

    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    CPU cpu(memory, decoder);

    cpu.getState().SetIP(0x1000);
    cpu.getState().SetCFM(6 | (static_cast<uint64_t>(4) << 7));
    cpu.getState().SetGR(36, 0x12345678);
    cpu.getState().SetGR(37, 0xabcdef00);

    InstructionEx call(InstructionType::BR_CALL, UnitType::B_UNIT);
    call.SetOperands(0, 0, 0);
    call.SetBranchTarget(0x2000);
    cpu.executeInstruction(call);

    assert(cpu.getState().GetIP() == 0x2000);
    assert(cpu.getState().GetBR(0) == 0x1010);

    InstructionEx alloc(InstructionType::ALLOC, UnitType::M_UNIT);
    alloc.SetOperands(60, 0, 0);
    alloc.SetImmediate(36 | (static_cast<uint64_t>(31) << 7));
    cpu.executeInstruction(alloc);

    assert(cpu.getState().GetGR(32) == 0x12345678);
    assert(cpu.getState().GetGR(33) == 0xabcdef00);

    std::cout << "  ? caller outputs become callee input registers after alloc\n";
}

void testIA64LegacyAllocPreservesPreviousFrameState() {
    std::cout << "Testing IA-64 alloc preserves AR.PFS and updates CFM...\n";

    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    CPU cpu(memory, decoder);

    cpu.getState().SetCFM(6 | (static_cast<uint64_t>(4) << 7));
    constexpr uint64_t previousPfs = 0x123456789abcdef0ULL;
    cpu.getState().SetPFS(previousPfs);
    cpu.getState().SetGR(60, 0x55aa55aa);

    InstructionEx alloc(InstructionType::ALLOC, UnitType::I_UNIT);
    alloc.SetOperands(60, 0, 0);
    alloc.SetImmediate(10 | (static_cast<uint64_t>(5) << 7) | (static_cast<uint64_t>(2) << 14));
    cpu.executeInstruction(alloc);

    assert(cpu.getState().GetGR(60) == previousPfs);
    assert(cpu.getState().GetPFS() == previousPfs);
    assert(cpu.getState().GetCFM() == (10 | (static_cast<uint64_t>(5) << 7) | (static_cast<uint64_t>(2) << 14)));

    std::cout << "  ? alloc preserves ar.pfs and updates the current frame\n";
}

void testIA64LegacyAllocRejectsInvalidFrame() {
    std::cout << "Testing IA-64 legacy alloc rejects invalid frame sizes...\n";

    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    CPU cpu(memory, decoder);

    cpu.getState().SetCFM(0x200);

    InstructionEx alloc(InstructionType::ALLOC, UnitType::I_UNIT);
    alloc.SetOperands(60, 0, 0);
    alloc.SetImmediate(10 | (static_cast<uint64_t>(12) << 7) | (static_cast<uint64_t>(2) << 14));

    cpu.executeInstruction(alloc);
    assert(cpu.getState().GetCFM() == 0x200);
    assert(cpu.getState().GetPFS() == 0);
    assert(cpu.getState().GetGR(60) == 0);

    std::cout << "  ? invalid alloc frame sizes fail safely\n";
}

void testIA64LegacyCallDecodedCountedLoop() {
    std::cout << "Testing IA-64 legacy call-decoded counted loop execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeCallCountedLoopDecoder decoder;
    CPU taken(memory, decoder);
    taken.getState().SetIP(0x1000);
    taken.getState().SetAR(65, 2);
    taken.getState().SetBR(5, 0);
    assert(taken.step());
    assert(taken.getState().GetIP() == 0x0fe0);
    assert(taken.getState().GetAR(65) == 1);
    assert(taken.getState().GetBR(5) == 0);

    CPU fallthrough(memory, decoder);
    fallthrough.getState().SetIP(0x1000);
    fallthrough.getState().SetAR(65, 0);
    fallthrough.getState().SetBR(5, 0);
    assert(fallthrough.step());
    assert(fallthrough.getState().GetIP() == 0x1010);
    assert(fallthrough.getState().GetAR(65) == 0);
    assert(fallthrough.getState().GetBR(5) == 0);

    FakeCallCountedLoopDecoder selfDecoder(0);
    CPU self(memory, selfDecoder);
    self.getState().SetIP(0x1000);
    self.getState().SetAR(65, 1);
    self.getState().SetBR(5, 0);
    assert(self.step());
    assert(self.getState().GetIP() == 0x1000);
    assert(self.getState().GetAR(65) == 0);
    assert(self.getState().GetBR(5) == 0);
    assert(self.step());
    assert(self.getState().GetIP() == 0x1010);

    std::cout << "  ? legacy backward/self br.call b5 uses ar.lc and does not link\n";
}

void testIA64LegacyIndirectBranchExecution() {
    std::cout << "Testing IA-64 legacy indirect branch execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeIndirectBranchDecoder decoder;
    CPU cpu(memory, decoder);
    cpu.getState().SetIP(0x1000);
    cpu.getState().SetBR(6, 0x2408);

    assert(cpu.step());
    assert(cpu.getState().GetIP() == 0x2400);

    std::cout << "  ? legacy br.cond b6 enters at the target bundle boundary\n";
}

void testIA64LegacyIndirectCallExecution() {
    std::cout << "Testing IA-64 legacy indirect call execution...\n";

    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    CPU cpu(memory, decoder);
    InstructionEx call = decoder.DecodeSlot(0x200000c000ULL, UnitType::B_UNIT, 0x1990);

    cpu.getState().SetIP(0x1990);
    cpu.getState().SetBR(6, 0x2408);

    cpu.executeInstruction(call);
    assert(cpu.getState().GetIP() == 0x2400);
    assert(cpu.getState().GetBR(0) == 0x19a0);

    std::cout << "  ? legacy br.call b0 = b6 links b0 and enters at the target bundle boundary\n";
}

void testIA64PluginCallOutputInputs() {
    std::cout << "Testing IA-64 plugin call output/input register bridge...\n";

    Memory memory(64 * 1024);
    FakeCallBridgeDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(4) << 7));
    plugin.getCPUState().SetBSP(0x1000);
    plugin.getCPUState().SetBSPSTORE(0x1000);
    plugin.getCPUState().SetGR(36, 0x12345678);
    plugin.getCPUState().SetGR(37, 0xabcdef00);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);
    assert(plugin.getCPUState().GetCFM() == 2);
    assert(plugin.getCPUState().GetPFS() == (6 | (static_cast<uint64_t>(4) << 7)));
    assert(plugin.getCPUState().GetBSP() == 0x1020);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(32) == 0x12345678);
    assert(plugin.getCPUState().GetGR(33) == 0xabcdef00);
    assert(plugin.getCPUState().GetGR(60) == (6 | (static_cast<uint64_t>(4) << 7)));

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(36) == 0);

    // Simulate flushrs in the callee. A return must restore both the caller's
    // BSP and a complete BSPSTORE boundary after the modeled register refill.
    plugin.getCPUState().SetBSPSTORE(plugin.getCPUState().GetBSP());
    assert(plugin.getCPUState().GetBSPSTORE() == 0x1020);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1010);
    assert(plugin.getCPUState().GetCFM() == (6 | (static_cast<uint64_t>(4) << 7)));
    assert(plugin.getCPUState().GetBSP() == 0x1000);
    assert(plugin.getCPUState().GetBSPSTORE() == 0x1000);
    assert(plugin.getCPUState().GetGR(36) == 0x12345678);
    assert(plugin.getCPUState().GetGR(37) == 0xabcdef00);

    std::cout << "  ? plugin br.call passes inputs and br.ret restores caller frame\n";
}

void testIA64PluginNestedCallFrameRestoresArchitecturally() {
    std::cout << "Testing IA-64 plugin nested call frames restore through AR.PFS...\n";

    Memory memory(64 * 1024);
    FakeStaleCallFrameDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const uint64_t initialCfm = 6 | (static_cast<uint64_t>(4) << 7);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetCFM(initialCfm);
    plugin.getCPUState().SetGR(36, 0x12345678);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetCFM() == (8 | (static_cast<uint64_t>(6) << 7)));

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x3000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetPFS() == (8 | (static_cast<uint64_t>(6) << 7)));
    assert(plugin.getCPUState().GetCFM() == (5 | (static_cast<uint64_t>(3) << 7)));

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetPFS() == (8 | (static_cast<uint64_t>(6) << 7)));

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2010);
    assert(plugin.getCPUState().GetCFM() == (8 | (static_cast<uint64_t>(6) << 7)));

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetPFS() == 0x206);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1010);
    assert(plugin.getCPUState().GetCFM() == initialCfm);
    assert(plugin.getCPUState().GetGR(36) == 0x12345678);
    assert(plugin.getCPUState().GetBSP() == plugin.getCPUState().GetBSPSTORE());

    std::cout << "  ? nested return restores the outer CFM from its saved AR.PFS\n";
    std::cout << "  ? outer return restores the entry CFM and stacked argument register\n";
}

void testIA64PluginCanonicalReturnRestoresCallFrame() {
    std::cout << "Testing IA-64 canonical return restores a flat call frame...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x04001000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x04002000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x04002010, bundleBytes, sizeof(bundleBytes));
    FakeCanonicalCallFrameReturnDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const uint64_t initialCfm = 6 | (static_cast<uint64_t>(4) << 7);
    constexpr uint64_t savedLocal = 0x123456789abcdef0ULL;
    constexpr uint64_t canonicalReturn = 0xa000000100001010ULL;
    plugin.getCPUState().SetIP(0x04001000);
    plugin.getCPUState().SetCFM(initialCfm);
    plugin.getCPUState().SetGR(36, savedLocal);
    plugin.getCPUState().SetGR(8, canonicalReturn);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x04002000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetCFM() == (8 | (static_cast<uint64_t>(6) << 7)));
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x04002010);
    assert(plugin.getCPUState().GetBR(0) == canonicalReturn);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x04001010);
    assert(plugin.getCPUState().GetCFM() == initialCfm);
    assert(plugin.getCPUState().GetGR(36) == savedLocal);

    std::cout << "  ? canonical IA-64 return aliases restore the saved flat call frame\n";
}

void testIA64PluginCallFramesSurviveLongSequentialCalls() {
    std::cout << "Testing IA-64 plugin call frames across long sequential calls...\n";

    Memory memory(64 * 1024);
    FakeCompletedCallFrameDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const uint64_t initialCfm = 6 | (static_cast<uint64_t>(4) << 7);
    constexpr uint64_t savedLocal = 0x123456789abcdef0ULL;
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetCFM(initialCfm);
    plugin.getCPUState().SetGR(35, savedLocal);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetCFM() == (8 | (static_cast<uint64_t>(6) << 7)));
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(35) == 0);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1010);
    assert(plugin.getCPUState().GetCFM() == initialCfm);
    assert(plugin.getCPUState().GetGR(35) == savedLocal);

    const uint64_t initialBsp = plugin.getCPUState().GetBSP();
    const uint64_t initialBspstore = plugin.getCPUState().GetBSPSTORE();
    // Repeated real call/return transitions remain architectural after the
    // number of calls that once exceeded the legacy host-frame history.
    plugin.getCPUState().SetIP(0x4000);
    for (size_t i = 0; i < 301; ++i) {
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == 0x6000);
        assert(plugin.getCPUState().GetBSP() != initialBsp);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == 0x4010 + i * 0x10);
        assert(plugin.getCPUState().GetCFM() == initialCfm);
        assert(plugin.getCPUState().GetPFS() == initialCfm);
        assert(plugin.getCPUState().GetBSP() == initialBsp);
        assert(plugin.getCPUState().GetBSPSTORE() == initialBspstore);
    }

    assert(plugin.getCPUState().GetGR(35) == savedLocal);

    std::cout << "  ? 301 completed calls return through AR.PFS/BSP without host frame history\n";
}

void testIA64PluginIndirectBranchExecution() {
    std::cout << "Testing IA-64 plugin indirect branch execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeIndirectBranchDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(6, 0x2408);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2400);
    assert(plugin.getCPUState().GetBR(0) == 0);

    std::cout << "  ? plugin br.cond b6 enters at the target bundle boundary\n";
}

void testIA64PluginCanonicalKernelBranchExecution() {
    std::cout << "Testing IA-64 plugin canonical kernel branch translation...\n";

    constexpr uint64_t canonicalTarget = 0xa0000001003e64a0ULL;
    constexpr uint64_t physicalTarget = 0x043e64a0ULL;
    Memory memory(0x05000000);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    memory.Write(physicalTarget, bundleBytes, sizeof(bundleBytes));

    FakeIndirectBranchDecoder decoder(canonicalTarget);
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(6, canonicalTarget);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == physicalTarget);

    std::cout << "  ? canonical region-5 kernel branch enters its flat physical bundle\n";
}

void testIA64PluginEfiServiceThunkLinksReturn() {
    std::cout << "Testing IA-64 plugin EFI service thunk return link...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1990, bundleBytes, sizeof(bundleBytes));

    FakeIndirectBranchDecoder decoder(0, true);
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1990);
    plugin.getCPUState().SetBR(6, 0x1fe00f80ULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1fe00f80ULL);
    assert(plugin.getCPUState().GetBR(0) == 0x19a0);

    std::cout << "  ? plugin EFI br.cond b6 thunk links b0 for service return\n";
}

void testIA64PluginEfiThunkReturnDoesNotPopOuterCallFrame() {
    std::cout << "Testing IA-64 plugin EFI thunk return preserves outer call frame...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1990, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1fe00f80ULL, bundleBytes, sizeof(bundleBytes));

    FakeEfiThunkReturnDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, 0x238000);
    plugin.getCPUState().SetGR(61, 0);
    plugin.getCPUState().SetBR(6, 0x1fe00f80ULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1990);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(61) == 0x238000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1fe00f80ULL);
    assert(plugin.getCPUState().GetBR(0) == 0x19a0);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x19a0);
    assert(plugin.getCPUState().GetGR(61) == 0x238000);

    std::cout << "  ? EFI service br.ret does not restore an unrelated br.call frame\n";
}

void testIA64PluginIndirectCallExecution() {
    std::cout << "Testing IA-64 plugin indirect call execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(6, 0x2408);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2400);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);

    std::cout << "  ? plugin br.call b0 = b6 links b0 and enters at the target bundle boundary\n";
}

void testIA64PluginStackedPalBrandInfoDispatch() {
    std::cout << "Testing IA-64 stacked PAL_BRAND_INFO dispatch and state preservation...\n";

    ReportedEfiSparseMemory memory;
    ia64::EfiHandoffLayout layout{};
    assert(ia64::tryComputeEfiHandoffLayout(memory.GetTotalSize(), layout));
    const uint64_t palTarget = 0xE000000000000000ULL + layout.palProcedureCodeAddr;

    uint8_t callerBundle[16] = {};
    memory.Write(0x1000, callerBundle, sizeof(callerBundle));
    std::array<uint8_t, 128> brandBuffer{};
    for (size_t index = 0; index < brandBuffer.size(); ++index) {
        brandBuffer[index] = static_cast<uint8_t>(index ^ 0xA5U);
    }
    memory.Write(0x7000, brandBuffer.data(), brandBuffer.size());

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    CPUState& cpu = plugin.getCPUState();
    cpu.SetIP(0x1000);
    cpu.SetBR(6, palTarget);
    cpu.SetBR(0, 0xDEAD0000ULL);
    cpu.SetCFM(0x40C); // Linux ia64_pal_call_stacked() frame: SOF 12, SOL 8.
    cpu.SetPFS(0x13579BDFULL);
    cpu.SetBSP(0x18000ULL);
    cpu.SetBSPSTORE(0x17FF0ULL);
    cpu.SetRNAT(0x2468ACE0ULL);
    cpu.SetPSR(0x1010084A2008ULL);
    cpu.SetGR(1, 0xA000000000001000ULL);
    cpu.SetGR(28, ia64::sal::kPalBrandInfo);
    // Before br.call, Linux's stacked arguments are the caller's output
    // registers beginning at r32 + SOL (r40 for this frame).
    cpu.SetGR(40, ia64::sal::kPalBrandInfo);
    cpu.SetGR(41, 0);
    cpu.SetGR(42, 0x7000);
    cpu.SetGR(43, 0);
    cpu.SetGR(8, 0x1111111111111111ULL);
    cpu.SetGR(9, 0x2222222222222222ULL);
    cpu.SetGR(10, 0x3333333333333333ULL);
    cpu.SetGR(11, 0x4444444444444444ULL);
    cpu.SetGR(38, 0x5555555555555555ULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(cpu.GetIP() == 0x1010);
    assert(cpu.GetBR(0) == 0x1010);
    assert(cpu.GetGR(8) == static_cast<uint64_t>(ia64::sal::kPalStatusUnimplemented));
    assert(cpu.GetGR(9) == 0 && cpu.GetGR(10) == 0 && cpu.GetGR(11) == 0);
    assert(cpu.GetGR(1) == 0xA000000000001000ULL);
    assert(cpu.GetGR(38) == 0x5555555555555555ULL);
    assert(cpu.GetCFM() == 0x40C);
    assert(cpu.GetPFS() == 0x13579BDFULL);
    assert(cpu.GetBSP() == 0x18000ULL);
    assert(cpu.GetBSPSTORE() == 0x17FF0ULL);
    assert(cpu.GetRNAT() == 0x2468ACE0ULL);
    assert(cpu.GetPSR() == 0x1010084A2008ULL);
    std::array<uint8_t, 128> afterBrandBuffer{};
    memory.Read(0x7000, afterBrandBuffer.data(), afterBrandBuffer.size());
    assert(afterBrandBuffer == brandBuffer);

    std::cout << "  ? stacked PAL call returns -1, preserves its frame, and leaves the guest buffer untouched\n";
}

void testIA64PluginStackedPalIsNotAStaticConditionalCall() {
    std::cout << "Testing stacked PAL entry through br.cond retains genuine guest control flow...\n";

    ReportedEfiSparseMemory memory;
    ia64::EfiHandoffLayout layout{};
    assert(ia64::tryComputeEfiHandoffLayout(memory.GetTotalSize(), layout));
    const uint64_t palTarget = 0xE000000000000000ULL + layout.palProcedureCodeAddr;
    uint8_t callerBundle[16] = {};
    memory.Write(0x1000, callerBundle, sizeof(callerBundle));

    FakeIndirectBranchDecoder decoder(palTarget);
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(28, ia64::sal::kPalBrandInfo);
    plugin.getCPUState().SetGR(8, 0xABCDEF);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == layout.palProcedureCodeAddr);
    assert(plugin.getCPUState().GetGR(8) == 0xABCDEF);

    std::cout << "  ? stacked PAL indices are dispatched only by the stacked br.call convention\n";
}

void testIA64PluginDirectCallWritesReturnBranchRegister() {
    std::cout << "Testing IA-64 plugin direct br.call return branch selection...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeDirectCallReturnBr4Decoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, 0x185);
    plugin.getCPUState().SetGR(38, 0x185);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2400);
    assert(plugin.getCPUState().GetBR(4) == 0x1010);
    assert(plugin.getCPUState().GetBR(0) == 0);
    assert(plugin.getCPUState().GetGR(1) == 0x185);
    assert(plugin.getCPUState().GetGR(38) == 0x185);

    std::cout << "  ? direct br.call writes the chosen return branch register b4\n";
}

void testIA64PluginIndirectCallThroughB0WritesReturnBranchRegister() {
    std::cout << "Testing IA-64 plugin indirect br.call through b0...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallFromB0ReturnBr4Decoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(0, 0x2408);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2400);
    assert(plugin.getCPUState().GetBR(4) == 0x1010);
    assert(plugin.getCPUState().GetBR(0) == 0x2408);

    std::cout << "  ? indirect br.call b4 = b0 uses b0 as target and links b4\n";
}

void testIA64PluginIndirectCallThroughB0TransfersToTargetBundle() {
    std::cout << "Testing IA-64 plugin indirect br.call through b0 transfers to the target bundle...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x2400, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1010, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallFromB0WithSentinelDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(0, 0x2408);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2400);
    assert(plugin.getCPUState().GetBR(4) == 0x1010);
    assert(plugin.getCPUState().GetBR(0) == 0x2408);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2410);
    assert(plugin.getCPUState().GetGR(8) == 0x1122334455667788ULL);
    assert(plugin.getCPUState().GetBR(4) == 0x1010);
    assert(plugin.getCPUState().GetGR(8) != 0x8877665544332211ULL);

    std::cout << "  ? br.call b4 = b0 reaches the target bundle and does not fall through\n";
}

void testIA64PluginNullIndirectCallIgnoresDescriptorCandidate() {
    std::cout << "Testing IA-64 plugin null indirect br.call ignores unrelated descriptor data...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    uint64_t descriptorCode = 0x3000;
    uint64_t descriptorGp = 0x238000;
    memory.Write(0x4000, reinterpret_cast<const uint8_t*>(&descriptorCode), sizeof(descriptorCode));
    memory.Write(0x4008, reinterpret_cast<const uint8_t*>(&descriptorGp), sizeof(descriptorGp));

    FakeIndirectCallFromB0ReturnBr4Decoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(0, 0);
    plugin.getCPUState().SetGR(8, 0x4008);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0);
    assert(plugin.getCPUState().GetBR(4) == 0x1010);
    assert(plugin.getCPUState().GetBR(0) == 0);
    assert(plugin.getCPUState().GetGR(8) == 0x4008);

    std::cout << "  ? null indirect br.call reaches zero without probing unrelated descriptor data\n";
}

void testIA64PluginGenericSuccessStubDoesNotProbeR8DescriptorCandidate() {
    std::cout << "Testing IA-64 plugin generic success stub avoids r8 descriptor probing...\n";

    GuardedSparseMemory memory(0x8000000000000006ULL);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallFromB0ReturnBr4Decoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(0, 0x1FE00000ULL + 0xF80ULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1010);
    assert(plugin.getCPUState().GetBR(4) == 0x1010);
    assert(plugin.getCPUState().GetGR(8) == 0);

    std::cout << "  ? generic EFI success stub uses the actual stub descriptor, not r8-derived bytes\n";
}

void testIA64PluginBranchRegisterMovesPreserveExactValues() {
    std::cout << "Testing IA-64 plugin branch-register move round trip...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeBranchRegisterRoundTripDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(37, 0x123456789abcdef0ULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetBR(0) == 0x123456789abcdef0ULL);
    assert(plugin.getCPUState().GetGR(37) == 0x123456789abcdef0ULL);
    assert(plugin.getCPUState().GetIP() == 0x1000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(10) == 0x123456789abcdef0ULL);
    assert(plugin.getCPUState().GetBR(0) == 0x123456789abcdef0ULL);
    assert(plugin.getCPUState().GetIP() == 0x1010);

    std::cout << "  ? mov bN = rN and mov rN = bN preserve exact 64-bit values\n";
}

void testIA64PluginIndirectCallThroughFunctionDescriptor() {
    std::cout << "Testing IA-64 plugin indirect call through function descriptor...\n";

    Memory memory(64 * 1024);
    uint64_t descriptorCode = 0x2000;
    uint64_t descriptorGp = 0x238000;
    memory.Write(0x4000, reinterpret_cast<const uint8_t*>(&descriptorCode), sizeof(descriptorCode));
    memory.Write(0x4008, reinterpret_cast<const uint8_t*>(&descriptorGp), sizeof(descriptorGp));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, 0x185);
    constexpr uint64_t callerRegister38 = 0xfeedfacecafebeefULL;
    plugin.getCPUState().SetGR(38, callerRegister38);
    plugin.getCPUState().SetBR(6, 0x4000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);
    assert(plugin.getCPUState().GetGR(1) == 0x238000);
    assert(plugin.getCPUState().GetGR(38) == callerRegister38);

    std::cout << "  ? indirect br.call resolves IA-64 function descriptors to code and gp\n";
}

void testIA64PluginSyntheticEfiPlabelPreservesReturnLink() {
    std::cout << "Testing IA-64 synthetic EFI plabel return preserves r38...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1010, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1020, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1030, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1040, bundleBytes, sizeof(bundleBytes));

    constexpr uint64_t callerGp = 0x1111111111111111ULL;
    constexpr uint64_t serviceGp = 0x2222222222222222ULL;
    constexpr uint64_t outerReturn = 0x3000ULL;
    constexpr uint64_t serviceDescriptor = 0x1fe00fc0ULL;
    constexpr uint64_t serviceCode = 0x1fe00f80ULL;
    memory.Write(serviceDescriptor,
                 reinterpret_cast<const uint8_t*>(&serviceCode),
                 sizeof(serviceCode));
    memory.Write(serviceDescriptor + 8,
                 reinterpret_cast<const uint8_t*>(&serviceGp),
                 sizeof(serviceGp));

    FakeSyntheticEfiPlabelReturnDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, callerGp);
    plugin.getCPUState().SetGR(38, outerReturn);
    plugin.getCPUState().SetGR(41, callerGp);
    plugin.getCPUState().SetGR(15, serviceDescriptor);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetBR(6) == serviceDescriptor);
    assert(plugin.getCPUState().GetIP() == 0x1010);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(plugin.getCPUState().GetGR(1) == serviceGp);
    assert(plugin.getCPUState().GetGR(38) == outerReturn);
    assert(plugin.getCPUState().GetBR(0) == 0x1020);
    assert(plugin.getCPUState().GetIP() == 0x1020);
    assert(plugin.getCPUState().GetIP() != serviceGp);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(1) == callerGp);
    assert(plugin.getCPUState().GetIP() == 0x1030);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetBR(0) == outerReturn);
    assert(plugin.getCPUState().GetIP() == 0x1040);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == outerReturn);
    assert(plugin.getCPUState().GetIP() != serviceGp);

    std::cout << "  ? synthetic EFI plabel service returns EFI_SUCCESS and never branches to its GP\n";
}

void testIA64PluginNestedLocateProtocolPreservesProtocolArgument() {
    std::cout << "Testing IA-64 nested LocateProtocol preserves protocol argument...\n";

    ReportedEfiSparseMemory memory;
    uint8_t bundleBytes[16] = {};
    for (uint64_t address = 0x1000; address <= 0x2060; address += 0x10) {
        memory.Write(address, bundleBytes, sizeof(bundleBytes));
    }

    constexpr uint64_t protocolGuidAddress = 0x3000ULL;
    constexpr uint64_t interfaceAddress = 0x4000ULL;
    constexpr uint64_t serviceDescriptor = 0x1fdb17c0ULL;
    constexpr uint64_t serviceCode = 0x1fdb1780ULL;
    constexpr uint64_t serviceGp = 0x1fdb0000ULL;
    constexpr uint8_t loadedImageGuid[16] = {
        0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xD2, 0x11,
        0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };
    memory.Write(protocolGuidAddress, loadedImageGuid, sizeof(loadedImageGuid));
    memory.Write(serviceDescriptor,
                 reinterpret_cast<const uint8_t*>(&serviceCode), sizeof(serviceCode));
    memory.Write(serviceDescriptor + 8,
                 reinterpret_cast<const uint8_t*>(&serviceGp), sizeof(serviceGp));

    FakeNestedLocateProtocolDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetCFM(10 | (static_cast<uint64_t>(6) << 7));
    plugin.getCPUState().SetGR(1, 0x1111111111111111ULL);
    plugin.getCPUState().SetGR(38, protocolGuidAddress);
    plugin.getCPUState().SetGR(39, 0);
    plugin.getCPUState().SetGR(40, interfaceAddress);
    plugin.getCPUState().SetGR(41, 0x2222222222222222ULL);
    plugin.getCPUState().SetGR(15, serviceCode);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);

    for (uint64_t expectedIP = 0x2000; expectedIP <= 0x2060; expectedIP += 0x10) {
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == expectedIP + 0x10);
    }

    uint64_t returnedInterface = 0;
    memory.Read(interfaceAddress,
                reinterpret_cast<uint8_t*>(&returnedInterface), sizeof(returnedInterface));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(plugin.getCPUState().GetGR(1) == serviceGp);
    assert(plugin.getCPUState().GetGR(38) == protocolGuidAddress);
    assert(plugin.getCPUState().GetBR(0) == 0x2070);
    assert(plugin.getCPUState().GetIP() == 0x2070);
    assert(returnedInterface != 0);

    std::cout << "  ? nested EFI LocateProtocol sees the original GUID pointer and writes its interface\n";
}

void testIA64PluginGetMemoryMapOutputWidths() {
    std::cout << "Testing IA-64 GetMemoryMap output widths and canaries...\n";

    ReportedEfiSparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1010, bundleBytes, sizeof(bundleBytes));

    constexpr uint64_t serviceDescriptor = 0x1fdb1840ULL;
    constexpr uint64_t serviceCode = 0x1fdb1800ULL;
    constexpr uint64_t serviceGp = 0x4444444444444444ULL;
    memory.Write(serviceDescriptor,
                 reinterpret_cast<const uint8_t*>(&serviceCode),
                 sizeof(serviceCode));
    memory.Write(serviceDescriptor + 8,
                 reinterpret_cast<const uint8_t*>(&serviceGp),
                 sizeof(serviceGp));

    constexpr uint64_t memoryMapSizeAddress = 0x8000;
    constexpr uint64_t memoryMapAddress = 0xa000;
    constexpr uint64_t mapKeyAddress = 0x8020;
    constexpr uint64_t descriptorSizeAddress = 0x8040;
    constexpr uint64_t descriptorVersionAddress = 0x8060;
    constexpr uint64_t memoryMapSizeInput = 0x400;
    constexpr uint64_t sizeCanary = 0xaaaaaaaaaaaaaaaaULL;
    constexpr uint64_t keyCanary = 0xbbbbbbbbbbbbbbbbULL;
    constexpr uint64_t descriptorSizeCanary = 0xccccccccccccccccULL;
    constexpr uint64_t descriptorVersionBefore = 0x8877665544332211ULL;
    constexpr uint64_t descriptorVersionCanary = 0xddddddddddddddddULL;
    constexpr uint64_t mapCanary = 0xeeeeeeeeeeeeeeeeULL;

    memory.Write(memoryMapSizeAddress,
                 reinterpret_cast<const uint8_t*>(&memoryMapSizeInput),
                 sizeof(memoryMapSizeInput));
    memory.Write(memoryMapSizeAddress + 8,
                 reinterpret_cast<const uint8_t*>(&sizeCanary),
                 sizeof(sizeCanary));
    memory.Write(mapKeyAddress + 8,
                 reinterpret_cast<const uint8_t*>(&keyCanary),
                 sizeof(keyCanary));
    memory.Write(descriptorSizeAddress + 8,
                 reinterpret_cast<const uint8_t*>(&descriptorSizeCanary),
                 sizeof(descriptorSizeCanary));
    memory.Write(descriptorVersionAddress,
                 reinterpret_cast<const uint8_t*>(&descriptorVersionBefore),
                 sizeof(descriptorVersionBefore));
    memory.Write(descriptorVersionAddress + 8,
                 reinterpret_cast<const uint8_t*>(&descriptorVersionCanary),
                 sizeof(descriptorVersionCanary));
    memory.Write(memoryMapAddress + 0x1000,
                 reinterpret_cast<const uint8_t*>(&mapCanary),
                 sizeof(mapCanary));

    FakeSyntheticEfiPlabelReturnDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, 0x1111111111111111ULL);
    plugin.getCPUState().SetGR(38, 0x3000ULL);
    plugin.getCPUState().SetGR(15, serviceDescriptor);
    plugin.getCPUState().SetGR(32, memoryMapSizeAddress);
    plugin.getCPUState().SetGR(33, memoryMapAddress);
    plugin.getCPUState().SetGR(34, mapKeyAddress);
    plugin.getCPUState().SetGR(35, descriptorSizeAddress);
    plugin.getCPUState().SetGR(36, descriptorVersionAddress);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0);

    auto readU64 = [&](uint64_t address) {
        uint64_t value = 0;
        memory.Read(address, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return value;
    };
    const uint64_t requiredSize = readU64(memoryMapSizeAddress);
    assert(requiredSize != 0);
    assert((requiredSize % 40) == 0);
    assert(readU64(memoryMapSizeAddress + 8) == sizeCanary);
    assert(readU64(mapKeyAddress + 8) == keyCanary);
    assert(readU64(descriptorSizeAddress) == 40);
    assert(readU64(descriptorSizeAddress + 8) == descriptorSizeCanary);
    const uint64_t versionBytes = readU64(descriptorVersionAddress);
    assert((versionBytes & 0xffffffffULL) == 1);
    assert((versionBytes >> 32) == (descriptorVersionBefore >> 32));
    assert(readU64(descriptorVersionAddress + 8) == descriptorVersionCanary);
    assert(readU64(memoryMapAddress + 0x1000) == mapCanary);

    std::cout << "  ? UINTN outputs use 8 bytes and DescriptorVersion preserves its upper canary\n";
}

void testIA64PluginIndirectCallRejectsInvalidDescriptorGp() {
    std::cout << "Testing IA-64 plugin indirect call ignores invalid descriptor GP...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    // The target is readable but does not form a valid function descriptor:
    // codePointer matches the branch target, so the probe must be rejected and
    // the caller GP must stay unchanged.
    uint64_t invalidDescriptorCode = 0x4000;
    uint64_t invalidDescriptorGp = 0x1234567890ABCDEFULL;
    memory.Write(0x4000, reinterpret_cast<const uint8_t*>(&invalidDescriptorCode), sizeof(invalidDescriptorCode));
    memory.Write(0x4008, reinterpret_cast<const uint8_t*>(&invalidDescriptorGp), sizeof(invalidDescriptorGp));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, 0x185);
    plugin.getCPUState().SetGR(38, 0x185);
    plugin.getCPUState().SetBR(6, 0x4000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x4000);
    assert(plugin.getCPUState().GetGR(1) == 0x185);
    assert(plugin.getCPUState().GetGR(38) == 0x185);

    std::cout << "  ? invalid descriptor probes no longer clobber GP\n";
}

void testIA64PluginDirectCallToFunctionDescriptor() {
    std::cout << "Testing IA-64 plugin direct call to function descriptor...\n";

    Memory memory(64 * 1024);
    uint64_t descriptorCode = 0x2000;
    uint64_t descriptorGp = 0x238000;
    memory.Write(0x4000, reinterpret_cast<const uint8_t*>(&descriptorCode), sizeof(descriptorCode));
    memory.Write(0x4008, reinterpret_cast<const uint8_t*>(&descriptorGp), sizeof(descriptorGp));

    FakeDirectCallToDescriptorDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(1, 0x185);
    constexpr uint64_t callerRegister38 = 0xfeedfacecafebeefULL;
    plugin.getCPUState().SetGR(38, callerRegister38);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);
    assert(plugin.getCPUState().GetGR(1) == 0x238000);
    assert(plugin.getCPUState().GetGR(38) == callerRegister38);

    std::cout << "  ? direct br.call resolves IA-64 function descriptors to code and gp\n";
}

void testIA64PluginFetchBundleRedirectsDescriptorToCode() {
    std::cout << "Testing IA-64 plugin fetch bundle redirect from function descriptor...\n";

    SparseMemory memory;
    uint64_t descriptorCode = 0x2000;
    uint64_t descriptorGp = 0x238000;
    memory.Write(0x4000, reinterpret_cast<const uint8_t*>(&descriptorCode), sizeof(descriptorCode));
    memory.Write(0x4008, reinterpret_cast<const uint8_t*>(&descriptorGp), sizeof(descriptorGp));
    uint8_t codeBundle[16] = {0x01}; // MII: nop.m, nop.i, nop.i
    const auto putSlot = [&](unsigned firstBit, uint64_t raw) {
        for (unsigned bit = 0; bit < 41; ++bit) {
            if (((raw >> bit) & 1ULL) != 0) {
                const unsigned bundleBit = firstBit + bit;
                codeBundle[bundleBit / 8] |=
                    static_cast<uint8_t>(1U << (bundleBit % 8));
            }
        }
    };
    putSlot(5, 1ULL << 27);
    putSlot(46, 0x08000000ULL);
    putSlot(87, 0x08000000ULL);
    memory.Write(0x2000, codeBundle, sizeof(codeBundle));

    InstructionDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x4000);
    plugin.getCPUState().SetGR(1, 0x185);
    constexpr uint64_t callerRegister38 = 0xfeedfacecafebeefULL;
    plugin.getCPUState().SetGR(38, callerRegister38);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2000);
    assert(plugin.getCPUState().GetGR(1) == 0x238000);
    assert(plugin.getCPUState().GetGR(38) == callerRegister38);

    std::cout << "  ? fetchBundle redirects descriptor bundles to executable code and gp\n";
}

void testIA64PluginFetchBundlePreservesSyntheticFirmwareBundle() {
    std::cout << "Testing IA-64 plugin fetch preserves synthetic firmware bundles...\n";

    constexpr uint64_t handoffBase = 0x1FE00000ULL;
    constexpr uint64_t palProcedure = handoffBase + kEfiPalProcedureCodeOffset;
    // Mirror VMManager's template-0x10 PAL bundle: M-unit nop.m, I-unit nop.i,
    // then br.ret b0.  In particular, an all-zero M slot would decode as the
    // genuine break 0 that stopped R23.
    constexpr uint64_t nopM = 1ULL << 27;
    constexpr uint64_t nopI = 0x08000000ULL;
    constexpr uint64_t brRetB0 = 0x108000100ULL;
    constexpr uint64_t bundleWord0 =
        0x10ULL | (nopM << 5) | ((nopI & 0x3FFFFULL) << 46);
    constexpr uint64_t bundleWord1 =
        ((nopI >> 18) & 0x7FFFFFULL) | (brRetB0 << 23);

    ReportedEfiSparseMemory memory;
    std::array<uint8_t, 16> encodedBundle{};
    std::memcpy(encodedBundle.data(), &bundleWord0, sizeof(bundleWord0));
    std::memcpy(encodedBundle.data() + sizeof(bundleWord0), &bundleWord1,
                sizeof(bundleWord1));
    memory.Write(palProcedure, encodedBundle.data(), encodedBundle.size());

    InstructionDecoder decoder;
    const auto decodedBundle = decoder.DecodeBundleAt(encodedBundle.data(), palProcedure);
    assert(decodedBundle.instructions.size() == 3);
    assert(decodedBundle.instructions[0].GetType() == InstructionType::NOP);
    assert(decodedBundle.instructions[1].GetType() == InstructionType::NOP);
    assert(decodedBundle.instructions[2].GetType() == InstructionType::BR_RET);

    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(palProcedure);
    plugin.getCPUState().SetBR(0, 0x1000);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == palProcedure);
    assert(plugin.getCurrentSlot() == 1);

    std::cout << "  ? executable synthetic EFI bundles are not probed as descriptors\n";
}

void testIA64PluginZeroFilledFirmwareCallReturnsSuccess() {
    std::cout << "Testing IA-64 plugin zero-filled firmware call handling...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetBR(6, 0x1ff92fa8ULL);
    plugin.getCPUState().SetGR(8, 0);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x1010);
    assert(plugin.getCPUState().GetBR(0) == 0x1010);
    assert(plugin.getCPUState().GetGR(8) == 0);

    std::cout << "  ? zero-filled high-memory br.call returns EFI_SUCCESS instead of exiting or walking NOPs\n";
}

void testIA64PluginNullFirmwareCallTransfersToZero() {
    std::cout << "Testing IA-64 plugin null firmware call target...\n";

    Memory memory(512 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(6, 0);
    plugin.getCPUState().SetGR(8, 0x1122334455667788ULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0);
    assert(plugin.getCPUState().GetBR(0) == 0x30e50);
    assert(plugin.getCPUState().GetGR(8) == 0x1122334455667788ULL);

    std::cout << "  ? null indirect br.call branches to zero without synthesizing EFI_SUCCESS\n";
}

void testIA64PluginConsoleInputProtocolsAndPlabelDispatch() {
    std::cout << "Testing IA-64 EFI ConsoleIn protocol relationships and plabel dispatch...\n";

    constexpr uint64_t handoffBase = 0x1fe00000ULL;
    constexpr uint64_t systemTable = 0x7000ULL;
    constexpr uint64_t consoleInputHandle = 0x41ULL;
    constexpr uint64_t inputProtocol = handoffBase + kEfiSimpleTextInputProtocolOffset;
    constexpr uint64_t inputExProtocol = handoffBase + kEfiSimpleTextInputExProtocolOffset;
    constexpr uint64_t resetDescriptor = handoffBase + kEfiInputResetStubDescOffset;
    constexpr uint64_t resetCode = handoffBase + kEfiInputResetStubCodeOffset;
    constexpr uint64_t readDescriptor = handoffBase + kEfiInputReadKeyStrokeStubDescOffset;
    constexpr uint64_t readCode = handoffBase + kEfiInputReadKeyStrokeStubCodeOffset;
    constexpr uint64_t readExDescriptor = handoffBase + kEfiInputReadKeyStrokeExStubDescOffset;
    constexpr uint64_t readExCode = handoffBase + kEfiInputReadKeyStrokeExStubCodeOffset;
    constexpr uint64_t inputEvent = handoffBase + kEfiConsoleInputEventOffset;
    constexpr uint64_t waitDescriptor = handoffBase + kEfiWaitForEventStubDescOffset;
    constexpr uint64_t waitCode = handoffBase + kEfiWaitForEventStubCodeOffset;
    constexpr uint64_t checkDescriptor = handoffBase + kEfiCheckEventStubDescOffset;
    constexpr uint64_t checkCode = handoffBase + kEfiCheckEventStubCodeOffset;
    constexpr uint64_t handleProtocolCode = handoffBase + kEfiHandleProtocolStubCodeOffset;
    constexpr uint64_t gp = handoffBase;

    auto write64 = [](IMemory& memory, uint64_t address, uint64_t value) {
        memory.Write(address, reinterpret_cast<const uint8_t*>(&value), sizeof(value));
    };
    auto writeDescriptor = [&](IMemory& memory, uint64_t address, uint64_t code) {
        write64(memory, address, code);
        write64(memory, address + 8, gp);
    };

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));
    write64(memory, systemTable + 0x28, consoleInputHandle);
    write64(memory, systemTable + 0x30, inputProtocol);
    write64(memory, inputProtocol + 0x00, resetDescriptor);
    write64(memory, inputProtocol + 0x08, readDescriptor);
    write64(memory, inputProtocol + 0x10, handoffBase + kEfiConsoleInputEventOffset);
    write64(memory, inputExProtocol + 0x00, resetDescriptor);
    write64(memory, inputExProtocol + 0x08, readExDescriptor);
    write64(memory, inputExProtocol + 0x10, handoffBase + kEfiConsoleInputEventOffset);
    writeDescriptor(memory, resetDescriptor, resetCode);
    writeDescriptor(memory, readDescriptor, readCode);
    writeDescriptor(memory, readExDescriptor, readExCode);
    writeDescriptor(memory, waitDescriptor, waitCode);
    writeDescriptor(memory, checkDescriptor, checkCode);

    const uint64_t consoleInHandle = [&]() {
        uint64_t value = 0;
        memory.Read(systemTable + 0x28, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return value;
    }();
    const uint64_t conIn = [&]() {
        uint64_t value = 0;
        memory.Read(systemTable + 0x30, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return value;
    }();
    const uint64_t readKeyDescriptor = [&]() {
        uint64_t value = 0;
        memory.Read(conIn + 0x08, reinterpret_cast<uint8_t*>(&value), sizeof(value));
        return value;
    }();
    assert(consoleInHandle != 0);
    assert(consoleInHandle == consoleInputHandle);
    assert(conIn == inputProtocol);
    assert(readKeyDescriptor == readDescriptor);

    FakeIndirectSelfCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
    plugin.getCPUState().SetBR(0, readKeyDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
    const uint32_t keyCanary = 0xA5A5A5A5U;
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(&keyCanary), sizeof(keyCanary));

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    uint32_t keyAfterEmpty = 0;
    memory.Read(0x6000, reinterpret_cast<uint8_t*>(&keyAfterEmpty), sizeof(keyAfterEmpty));
    assert(plugin.getCPUState().GetGR(8) == 0x8000000000000006ULL);
    assert(keyAfterEmpty == keyCanary);

    plugin.enqueueEfiInputKey(0x001E, static_cast<uint16_t>('a'));
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, readKeyDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    uint16_t scanCode = 0;
    uint16_t unicodeChar = 0;
    memory.Read(0x6000, reinterpret_cast<uint8_t*>(&scanCode), sizeof(scanCode));
    memory.Read(0x6002, reinterpret_cast<uint8_t*>(&unicodeChar), sizeof(unicodeChar));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(scanCode == 0x001E);
    assert(unicodeChar == static_cast<uint16_t>('a'));

    plugin.enqueueEfiInputKey(0, static_cast<uint16_t>('b'), 0x04U, 0x01U);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, readExDescriptor);
    plugin.getCPUState().SetGR(35, inputExProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    uint32_t shiftState = 0;
    uint8_t toggleState = 0;
    memory.Read(0x6002, reinterpret_cast<uint8_t*>(&unicodeChar), sizeof(unicodeChar));
    memory.Read(0x6004, reinterpret_cast<uint8_t*>(&shiftState), sizeof(shiftState));
    memory.Read(0x6008, &toggleState, sizeof(toggleState));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(unicodeChar == static_cast<uint16_t>('b'));
    assert(shiftState == 0x04U);
    assert(toggleState == 0x01U);

    plugin.enqueueEfiInputKey(0, 0x000D);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, readKeyDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    memory.Read(0x6000, reinterpret_cast<uint8_t*>(&scanCode), sizeof(scanCode));
    memory.Read(0x6002, reinterpret_cast<uint8_t*>(&unicodeChar), sizeof(unicodeChar));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(scanCode == 0);
    assert(unicodeChar == 0x000D);

    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, readKeyDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0x8000000000000006ULL);

    // The synthetic ConsoleIn event is signaled while a key is queued, and
    // becomes unsignaled when ReadKeyStroke consumes that key.
    constexpr uint64_t eventArray = 0x6200;
    constexpr uint64_t eventIndexOut = 0x6210;
    write64(memory, eventArray, inputEvent);
    plugin.enqueueEfiInputKey(0x0002, 0); // EFI scan code for Down.
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, waitDescriptor);
    plugin.getCPUState().SetGR(35, 1);
    plugin.getCPUState().SetGR(36, eventArray);
    plugin.getCPUState().SetGR(37, eventIndexOut);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    uint64_t eventIndex = UINT64_MAX;
    memory.Read(eventIndexOut, reinterpret_cast<uint8_t*>(&eventIndex), sizeof(eventIndex));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(eventIndex == 0);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, checkDescriptor);
    plugin.getCPUState().SetGR(35, inputEvent);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, readKeyDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    memory.Read(0x6000, reinterpret_cast<uint8_t*>(&scanCode), sizeof(scanCode));
    memory.Read(0x6002, reinterpret_cast<uint8_t*>(&unicodeChar), sizeof(unicodeChar));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(scanCode == 0x0002);
    assert(unicodeChar == 0);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, checkDescriptor);
    plugin.getCPUState().SetGR(35, inputEvent);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0x8000000000000006ULL);

    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, resetDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.enqueueEfiInputKey(0, static_cast<uint16_t>('r'));
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(0, readKeyDescriptor);
    plugin.getCPUState().SetGR(35, inputProtocol);
    plugin.getCPUState().SetGR(36, 0x6000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0x8000000000000006ULL);

    // A key must remain queued when the guest supplies a buffer that only
    // holds half of EFI_INPUT_KEY.  The old implementation popped the key and
    // wrote ScanCode before the UnicodeChar write faulted.
    constexpr uint64_t smallGuestSize = 0x20000000ULL;
    constexpr uint64_t invalidKeyBuffer = smallGuestSize - sizeof(uint16_t);
    BoundedSparseMemory boundedMemory(smallGuestSize);
    boundedMemory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));
    writeDescriptor(boundedMemory, readDescriptor, readCode);
    FakeIndirectSelfCallDecoder boundedDecoder;
    IA64ISAPlugin boundedPlugin(boundedDecoder);
    boundedPlugin.reset();
    boundedPlugin.enqueueEfiInputKey(0x1234, static_cast<uint16_t>('Z'));
    boundedPlugin.getCPUState().SetIP(0x30e40);
    boundedPlugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
    boundedPlugin.getCPUState().SetBR(0, readDescriptor);
    boundedPlugin.getCPUState().SetGR(35, inputProtocol);
    boundedPlugin.getCPUState().SetGR(36, 0);
    assert(boundedPlugin.step(boundedMemory) == ISAExecutionResult::CONTINUE);
    assert(boundedPlugin.getCPUState().GetGR(8) == 0x8000000000000002ULL);
    boundedPlugin.getCPUState().SetIP(0x30e40);
    boundedPlugin.getCPUState().SetBR(0, readDescriptor);
    boundedPlugin.getCPUState().SetGR(35, inputProtocol);
    boundedPlugin.getCPUState().SetGR(36, invalidKeyBuffer);
    const uint16_t invalidBufferCanary = 0xA55A;
    boundedMemory.Write(invalidKeyBuffer,
                        reinterpret_cast<const uint8_t*>(&invalidBufferCanary),
                        sizeof(invalidBufferCanary));
    assert(boundedPlugin.step(boundedMemory) == ISAExecutionResult::CONTINUE);
    uint16_t invalidBufferAfter = 0;
    boundedMemory.Read(invalidKeyBuffer,
                       reinterpret_cast<uint8_t*>(&invalidBufferAfter),
                       sizeof(invalidBufferAfter));
    assert(boundedPlugin.getCPUState().GetGR(8) == 0x8000000000000002ULL);
    assert(invalidBufferAfter == invalidBufferCanary);
    boundedPlugin.getCPUState().SetIP(0x30e40);
    boundedPlugin.getCPUState().SetBR(0, readDescriptor);
    boundedPlugin.getCPUState().SetGR(35, inputProtocol);
    boundedPlugin.getCPUState().SetGR(36, 0x6000);
    assert(boundedPlugin.step(boundedMemory) == ISAExecutionResult::CONTINUE);
    boundedMemory.Read(0x6000, reinterpret_cast<uint8_t*>(&scanCode), sizeof(scanCode));
    boundedMemory.Read(0x6002, reinterpret_cast<uint8_t*>(&unicodeChar), sizeof(unicodeChar));
    assert(boundedPlugin.getCPUState().GetGR(8) == 0);
    assert(scanCode == 0x1234);
    assert(unicodeChar == static_cast<uint16_t>('Z'));

    // The host side rejects an over-capacity burst instead of growing memory
    // without bound or silently discarding an earlier key.
    for (size_t index = 0; index < IA64ISAPlugin::kEfiInputQueueCapacity; ++index) {
        assert(boundedPlugin.enqueueEfiInputKey(static_cast<uint16_t>(index),
                                                static_cast<uint16_t>('A' + (index % 26))));
    }
    assert(!boundedPlugin.enqueueEfiInputKey(0xFFFF, 0xFFFF));
    for (size_t index = 0; index < IA64ISAPlugin::kEfiInputQueueCapacity; ++index) {
        boundedPlugin.getCPUState().SetIP(0x30e40);
        boundedPlugin.getCPUState().SetBR(0, readDescriptor);
        boundedPlugin.getCPUState().SetGR(35, inputProtocol);
        boundedPlugin.getCPUState().SetGR(36, 0x6000);
        assert(boundedPlugin.step(boundedMemory) == ISAExecutionResult::CONTINUE);
        boundedMemory.Read(0x6000, reinterpret_cast<uint8_t*>(&scanCode), sizeof(scanCode));
        boundedMemory.Read(0x6002, reinterpret_cast<uint8_t*>(&unicodeChar), sizeof(unicodeChar));
        assert(boundedPlugin.getCPUState().GetGR(8) == 0);
        assert(scanCode == static_cast<uint16_t>(index));
        assert(unicodeChar == static_cast<uint16_t>('A' + (index % 26)));
    }

    const uint8_t simpleInputGuid[16] = {
        0xC1, 0x77, 0x74, 0x38, 0xC7, 0x69, 0xD2, 0x11,
        0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };
    const uint8_t simpleInputExGuid[16] = {
        0x34, 0x75, 0x9E, 0xDD, 0x62, 0x77, 0x98, 0x46,
        0x8C, 0x14, 0xF5, 0x85, 0x17, 0xA6, 0x25, 0xAA
    };
    const uint8_t consoleControlGuid[16] = {
        0x82, 0x77, 0x2F, 0xF4, 0x2E, 0x01, 0x12, 0x4C,
        0x99, 0x56, 0x49, 0xF9, 0x43, 0x04, 0xF7, 0x21
    };
    auto handleProtocol = [&](const uint8_t* guid) {
        SparseMemory hpMemory;
        hpMemory.Write(0x1a50, bundleBytes, sizeof(bundleBytes));
        hpMemory.Write(0x3000, guid, 16);
        FakeIndirectSelfCallDecoder hpDecoder;
        IA64ISAPlugin hpPlugin(hpDecoder);
        hpPlugin.getCPUState().SetIP(0x1a50);
        hpPlugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
        hpPlugin.getCPUState().SetBR(0, handleProtocolCode);
        hpPlugin.getCPUState().SetGR(35, consoleInputHandle);
        hpPlugin.getCPUState().SetGR(36, 0x3000);
        hpPlugin.getCPUState().SetGR(37, 0x4000);
        hpPlugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(hpPlugin.step(hpMemory) == ISAExecutionResult::CONTINUE);
        uint64_t interfaceValue = 0;
        hpMemory.Read(0x4000, reinterpret_cast<uint8_t*>(&interfaceValue), sizeof(interfaceValue));
        return std::pair<uint64_t, uint64_t>(hpPlugin.getCPUState().GetGR(8), interfaceValue);
    };
    const auto simpleInputResult = handleProtocol(simpleInputGuid);
    const auto simpleInputExResult = handleProtocol(simpleInputExGuid);
    const auto consoleControlResult = handleProtocol(consoleControlGuid);
    assert(simpleInputResult.first == 0);
    assert(simpleInputResult.second == inputProtocol);
    assert(simpleInputExResult.first == 0);
    assert(simpleInputExResult.second == inputExProtocol);
    assert(consoleControlResult.first == 0x800000000000000EULL);
    assert(consoleControlResult.second == 0);

    std::cout << "  ? SystemTable->ConIn->ReadKeyStroke uses a real IA-64 plabel"
              << ", empty input is EFI_NOT_READY, Enter is delivered as CR,"
              << " both input protocols register, and ConsoleControl remains EFI_NOT_FOUND\n";
}

void testIA64PluginHandleProtocolReturnsLoadedImage() {
    std::cout << "Testing IA-64 plugin HandleProtocol firmware stub...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1a50, bundleBytes, sizeof(bundleBytes));
    const uint8_t loadedImageGuid[16] = {
        0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xD2, 0x11,
        0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };
    memory.Write(0x3000, loadedImageGuid, sizeof(loadedImageGuid));

    FakeIndirectSelfCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1a50);
    plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
    plugin.getCPUState().SetBR(0, 0x1fe00e80ULL);
    plugin.getCPUState().SetGR(35, 0x1ULL);
    plugin.getCPUState().SetGR(36, 0x3000);
    plugin.getCPUState().SetGR(37, 0x4000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t loadedImage = 0;
    memory.Read(0x4000, reinterpret_cast<uint8_t*>(&loadedImage), sizeof(loadedImage));
    assert(plugin.getCPUState().GetIP() == 0x1a60);
    assert(plugin.getCPUState().GetBR(0) == 0x1a60);
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(loadedImage == 0x1fe00d00ULL);

    std::cout << "  ? HandleProtocol writes a minimal LoadedImageProtocol pointer and returns EFI_SUCCESS\n";
}

void testIA64PluginHandleProtocolReturnsSimpleFileSystem() {
    std::cout << "Testing IA-64 plugin HandleProtocol SimpleFileSystem stub...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1cc0, bundleBytes, sizeof(bundleBytes));
    const uint8_t simpleFileSystemGuid[16] = {
        0x22, 0x5B, 0x4E, 0x96, 0x59, 0x64, 0xD2, 0x11,
        0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };
    memory.Write(0x3000, simpleFileSystemGuid, sizeof(simpleFileSystemGuid));

    FakeIndirectSelfCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1cc0);
    plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
    plugin.getCPUState().SetBR(0, 0x1fe00e80ULL);
    plugin.getCPUState().SetGR(36, 0x3000);
    plugin.getCPUState().SetGR(37, 0x4000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t simpleFileSystem = 0;
    memory.Read(0x4000, reinterpret_cast<uint8_t*>(&simpleFileSystem), sizeof(simpleFileSystem));
    assert(plugin.getCPUState().GetIP() == 0x1cd0);
    assert(plugin.getCPUState().GetBR(0) == 0x1cd0);
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(simpleFileSystem == 0x1fe01000ULL);

    std::cout << "  ? HandleProtocol writes a minimal SimpleFileSystem pointer and returns EFI_SUCCESS\n";
}

void testIA64PluginHandleProtocolZeroGuidFallbacks() {
    std::cout << "Testing IA-64 plugin HandleProtocol zero-GUID boot fallbacks...\n";

    uint8_t bundleBytes[16] = {};
    uint8_t zeroGuid[16] = {};
    const uint8_t loadedImageGuid[16] = {
        0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xD2, 0x11,
        0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };
    const uint8_t simpleFileSystemGuid[16] = {
        0x22, 0x5B, 0x4E, 0x96, 0x59, 0x64, 0xD2, 0x11,
        0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };

    {
        SparseMemory memory;
        memory.Write(0x1a50, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x3000, zeroGuid, sizeof(zeroGuid));

        FakeIndirectSelfCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x1a50);
        plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
        plugin.getCPUState().SetBR(0, 0x1fe00e80ULL);
        plugin.getCPUState().SetGR(35, 0x1ULL);
        plugin.getCPUState().SetGR(36, 0x3000);
        plugin.getCPUState().SetGR(37, 0x4000);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        uint64_t loadedImage = 0;
        uint8_t repairedGuid[16] = {};
        memory.Read(0x4000, reinterpret_cast<uint8_t*>(&loadedImage), sizeof(loadedImage));
        memory.Read(0x3000, repairedGuid, sizeof(repairedGuid));
        assert(plugin.getCPUState().GetGR(8) == 0);
        assert(loadedImage == 0x1fe00d00ULL);
        assert(std::memcmp(repairedGuid, loadedImageGuid, sizeof(repairedGuid)) == 0);
    }

    {
        SparseMemory memory;
        memory.Write(0x1cc0, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x3000, zeroGuid, sizeof(zeroGuid));

        FakeIndirectSelfCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x1cc0);
        plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
        plugin.getCPUState().SetBR(0, 0x1fe00e80ULL);
        plugin.getCPUState().SetGR(35, 0x1ULL);
        plugin.getCPUState().SetGR(36, 0x3000);
        plugin.getCPUState().SetGR(37, 0x4000);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        uint64_t simpleFileSystem = 0;
        uint8_t repairedGuid[16] = {};
        memory.Read(0x4000, reinterpret_cast<uint8_t*>(&simpleFileSystem), sizeof(simpleFileSystem));
        memory.Read(0x3000, repairedGuid, sizeof(repairedGuid));
        assert(plugin.getCPUState().GetGR(8) == 0);
        assert(simpleFileSystem == 0x1fe01000ULL);
        assert(std::memcmp(repairedGuid, simpleFileSystemGuid, sizeof(repairedGuid)) == 0);
    }

    std::cout << "  ? zeroed protocol GUIDs at known boot call sites are repaired and map to the expected safe stubs\n";
}

void testIA64PluginOpenVolumeReturnsRootFileProtocol() {
    std::cout << "Testing IA-64 plugin SimpleFileSystem OpenVolume stub...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetCFM(2);
    plugin.getCPUState().SetBR(6, 0x1fe00c80ULL);
    plugin.getCPUState().SetGR(33, 0x5000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t rootFileProtocol = 0;
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&rootFileProtocol), sizeof(rootFileProtocol));
    assert(plugin.getCPUState().GetIP() == 0x30e50);
    assert(plugin.getCPUState().GetBR(0) == 0x30e50);
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(rootFileProtocol == 0x1fe01040ULL);

    std::cout << "  ? OpenVolume writes a root FileProtocol pointer and returns EFI_SUCCESS\n";
}

void testIA64PluginOpenVolumeUsesVmManagerBootImageHandoff() {
    std::cout << "Testing IA-64 plugin boot-image handoff into OpenVolume/FileProtocol.Open...\n";

    SizedSparseMemory memory(0x20050000ULL);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));
    const uint16_t kernelPath[] = { '\\','E','F','I','\\','B','O','O','T','\\','B','O','O','T','I','A','6','4','.','E','F','I',0 };
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(kernelPath), sizeof(kernelPath));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.setBootImageBackingStore(makeFatImageWithBootLoader());

    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetCFM(2);
    plugin.getCPUState().SetBR(6, 0x1fe00c80ULL);
    plugin.getCPUState().SetGR(33, 0x5000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t rootFileProtocol = 0;
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&rootFileProtocol), sizeof(rootFileProtocol));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(rootFileProtocol == 0x1fe01040ULL);

    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetBR(6, 0x1fe01400ULL);
    plugin.getCPUState().SetGR(32, rootFileProtocol);
    plugin.getCPUState().SetGR(33, 0x5000);
    plugin.getCPUState().SetGR(34, 0x6000);
    plugin.getCPUState().SetGR(35, 1);
    plugin.getCPUState().SetGR(36, 0);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t newHandle = 0xffffffffffffffffULL;
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&newHandle), sizeof(newHandle));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(newHandle != 0);

    std::cout << "  ? Explicit boot-image handoff keeps OpenVolume/FileProtocol.Open on the success path\n";
}

void testIA64PluginLocateHandleReturnsHandleList() {
    std::cout << "Testing IA-64 plugin BootServices LocateHandle semantics...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));

    const uint8_t simpleFileSystemGuid[16] = {
        0x22, 0x5B, 0x4E, 0x96, 0x59, 0x64, 0xD2, 0x11,
        0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
    };
    const uint8_t unknownGuid[16] = {
        0xAA, 0xBB, 0xCC, 0xDD, 0x11, 0x22, 0x33, 0x44,
        0x55, 0x66, 0x77, 0x88, 0x99, 0x00, 0xFE, 0xED
    };
    memory.Write(0x3000, simpleFileSystemGuid, sizeof(simpleFileSystemGuid));
    memory.Write(0x3010, unknownGuid, sizeof(unknownGuid));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const auto invoke = [&](uint64_t searchType,
                            uint64_t protocol,
                            uint64_t searchKey,
                            uint64_t bufferSizeAddress,
                            uint64_t bufferAddress) {
        plugin.getCPUState().SetIP(0x30e40);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fe01700ULL);
        plugin.getCPUState().SetGR(32, searchType);
        plugin.getCPUState().SetGR(33, protocol);
        plugin.getCPUState().SetGR(34, searchKey);
        plugin.getCPUState().SetGR(35, bufferSizeAddress);
        plugin.getCPUState().SetGR(36, bufferAddress);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == 0x30e50);
        assert(plugin.getCPUState().GetBR(0) == 0x30e50);
        return plugin.getCPUState().GetGR(8);
    };

    const uint64_t canary = 0xC0FFEE1234567890ULL;
    uint64_t bufferSize = 0;
    uint64_t bufferCanaryBefore = canary;
    uint64_t bufferCanaryAfter = canary;
    memory.Write(0x4ff8, reinterpret_cast<const uint8_t*>(&bufferCanaryBefore), sizeof(canary));
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    memory.Write(0x5008, reinterpret_cast<const uint8_t*>(&bufferCanaryAfter), sizeof(canary));

    uint64_t status = invoke(2, 0x3000, 0, 0x5000, 0);
    assert(status == 0x8000000000000005ULL);
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&bufferSize), sizeof(bufferSize));
    assert(bufferSize == sizeof(uint64_t));
    memory.Read(0x4ff8, reinterpret_cast<uint8_t*>(&bufferCanaryBefore), sizeof(canary));
    memory.Read(0x5008, reinterpret_cast<uint8_t*>(&bufferCanaryAfter), sizeof(canary));
    assert(bufferCanaryBefore == canary);
    assert(bufferCanaryAfter == canary);

    uint64_t returnedHandle = 0;
    bufferSize = sizeof(returnedHandle);
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    memory.Write(0x5ff8, reinterpret_cast<const uint8_t*>(&bufferCanaryBefore), sizeof(canary));
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(&returnedHandle), sizeof(returnedHandle));
    memory.Write(0x6008, reinterpret_cast<const uint8_t*>(&bufferCanaryAfter), sizeof(canary));
    status = invoke(2, 0x3000, 0, 0x5000, 0x6000);
    assert(status == 0);
    memory.Read(0x6000, reinterpret_cast<uint8_t*>(&returnedHandle), sizeof(returnedHandle));
    assert(returnedHandle == 0x40ULL);
    memory.Read(0x5ff8, reinterpret_cast<uint8_t*>(&bufferCanaryBefore), sizeof(canary));
    memory.Read(0x6008, reinterpret_cast<uint8_t*>(&bufferCanaryAfter), sizeof(canary));
    assert(bufferCanaryBefore == canary);
    assert(bufferCanaryAfter == canary);

    uint64_t allHandles[3] = {};
    bufferSize = 0;
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    status = invoke(0, 0, 0, 0x5000, 0);
    assert(status == 0x8000000000000005ULL);
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&bufferSize), sizeof(bufferSize));
    assert(bufferSize == sizeof(allHandles));
    bufferSize = sizeof(allHandles);
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(allHandles), sizeof(allHandles));
    status = invoke(0, 0, 0, 0x5000, 0x6000);
    assert(status == 0);
    memory.Read(0x6000, reinterpret_cast<uint8_t*>(allHandles), sizeof(allHandles));
    assert(allHandles[0] == 0x1ULL);
    assert(allHandles[1] == 0x40ULL);
    assert(allHandles[2] == 0x41ULL);

    bufferSize = 0x1234;
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    status = invoke(2, 0x3010, 0, 0x5000, 0);
    assert(status == 0x800000000000000EULL);
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&bufferSize), sizeof(bufferSize));
    assert(bufferSize == 0x1234);

    status = invoke(2, 0, 0, 0x5000, 0);
    assert(status == 0x8000000000000002ULL);
    status = invoke(3, 0x3000, 0, 0x5000, 0);
    assert(status == 0x8000000000000002ULL);

    bufferSize = sizeof(uint32_t);
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    status = invoke(2, 0x3000, 0, 0x5000, 0x6000);
    assert(status == 0x8000000000000005ULL);
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&bufferSize), sizeof(bufferSize));
    assert(bufferSize == sizeof(uint64_t));

    bufferSize = sizeof(uint64_t);
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    status = invoke(2, 0x3000, 0, 0x5000, 0);
    assert(status == 0x8000000000000002ULL);

    std::cout << "  ? LocateHandle decodes all five ABI arguments and implements probe/retry, NOT_FOUND, and validation semantics\n";
}

void testIA64PluginInstallProtocolInterfaceSharesRegistry() {
    std::cout << "Testing IA-64 plugin InstallProtocolInterface shared registry semantics...\n";

    SizedSparseMemory memory(0x20000000ULL);
    uint8_t bundleBytes[16] = {};
    uint8_t syntheticStubBytes[16] = {1};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1a50, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x1fdb0f00ULL, syntheticStubBytes, sizeof(syntheticStubBytes));

    const uint8_t testGuid[16] = {
        0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe,
        0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef
    };
    const uint8_t secondGuid[16] = {
        0x20, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe,
        0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef
    };
    memory.Write(0x3000, testGuid, sizeof(testGuid));
    memory.Write(0x3010, secondGuid, sizeof(secondGuid));

    FakeEfiProtocolRegistryDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const auto install = [&](uint64_t handlePointer,
                             uint64_t protocolPointer,
                             uint64_t interfaceType,
                             uint64_t interfacePointer) {
        plugin.getCPUState().SetIP(0x30e40);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fdb0f00ULL);
        plugin.getCPUState().SetGR(32, handlePointer);
        plugin.getCPUState().SetGR(33, protocolPointer);
        plugin.getCPUState().SetGR(34, interfaceType);
        plugin.getCPUState().SetGR(35, interfacePointer);
        plugin.getCPUState().SetGR(37, 0x1fdb0880ULL);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == 0x30e50);
        assert(plugin.getCPUState().GetBR(0) == 0x30e50);
        return plugin.getCPUState().GetGR(8);
    };

    uint64_t handle = 0;
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&handle), sizeof(handle));
    assert(install(0x5000, 0x3000, 0, 0x6000) == 0);
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&handle), sizeof(handle));
    assert(handle == 0x42);
    assert(handle != 0x1 && handle != 0x40 && handle != 0x41);

    plugin.getCPUState().SetIP(0x1a50);
    plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
    plugin.getCPUState().SetBR(0, 0x1fdb0e80ULL);
    plugin.getCPUState().SetGR(35, handle);
    plugin.getCPUState().SetGR(36, 0x3000);
    plugin.getCPUState().SetGR(37, 0x7000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    uint64_t interfaceValue = 0;
    memory.Read(0x7000, reinterpret_cast<uint8_t*>(&interfaceValue), sizeof(interfaceValue));
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(interfaceValue == 0x6000);

    const auto locate = [&](uint64_t bufferSizeAddress, uint64_t bufferAddress) {
        plugin.getCPUState().SetIP(0x30e40);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fdb1700ULL);
        plugin.getCPUState().SetGR(32, 2);
        plugin.getCPUState().SetGR(33, 0x3000);
        plugin.getCPUState().SetGR(34, 0);
        plugin.getCPUState().SetGR(35, bufferSizeAddress);
        plugin.getCPUState().SetGR(36, bufferAddress);
        plugin.getCPUState().SetGR(37, 0);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == 0x30e50);
        return plugin.getCPUState().GetGR(8);
    };

    uint64_t bufferSize = 0;
    memory.Write(0x5008, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    assert(locate(0x5008, 0) == 0x8000000000000005ULL);
    memory.Read(0x5008, reinterpret_cast<uint8_t*>(&bufferSize), sizeof(bufferSize));
    assert(bufferSize == sizeof(uint64_t));
    bufferSize = sizeof(uint64_t);
    memory.Write(0x5008, reinterpret_cast<const uint8_t*>(&bufferSize), sizeof(bufferSize));
    uint64_t locatedHandle = 0;
    memory.Write(0x7010, reinterpret_cast<const uint8_t*>(&locatedHandle), sizeof(locatedHandle));
    assert(locate(0x5008, 0x7010) == 0);
    memory.Read(0x7010, reinterpret_cast<uint8_t*>(&locatedHandle), sizeof(locatedHandle));
    assert(locatedHandle == handle);

    assert(install(0x5000, 0x3010, 0, 0x6010) == 0);
    assert(install(0x5000, 0x3000, 0, 0x6000) == 0x8000000000000002ULL);
    handle = 0x40;
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&handle), sizeof(handle));
    assert(install(0x5000, 0x3010, 0, 0x6010) == 0);

    assert(install(0, 0x3000, 0, 0x6000) == 0x8000000000000002ULL);
    assert(install(0x5000, 0, 0, 0x6000) == 0x8000000000000002ULL);
    assert(install(0x5000, 0x3000, 1, 0x6000) == 0x8000000000000002ULL);
    handle = 0x99;
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&handle), sizeof(handle));
    assert(install(0x5000, 0x3010, 0, 0x6010) == 0x8000000000000002ULL);

    std::cout << "  ? InstallProtocolInterface creates 0x42, HandleProtocol and LocateHandle share it, "
                 "and duplicate/invalid registrations return EFI_INVALID_PARAMETER\n";
}

void testIA64PluginFileProtocolOpenNoMediaIsSafe() {
    std::cout << "Testing IA-64 plugin FileProtocol Open without backing media...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));
    const uint16_t kernelPath[] = { '\\','E','F','I','\\','B','O','O','T','\\','B','O','O','T','I','A','6','4','.','E','F','I',0 };
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(kernelPath), sizeof(kernelPath));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetCFM(5);
    plugin.getCPUState().SetBR(6, 0x1fe01400ULL);
    plugin.getCPUState().SetGR(32, 0x1fe01040ULL);
    plugin.getCPUState().SetGR(33, 0x5000);
    plugin.getCPUState().SetGR(34, 0x6000);
    plugin.getCPUState().SetGR(35, 1);
    plugin.getCPUState().SetGR(36, 0);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t newHandle = 0xffffffffffffffffULL;
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&newHandle), sizeof(newHandle));
    assert(plugin.getCPUState().GetIP() == 0x30e50);
    assert(plugin.getCPUState().GetBR(0) == 0x30e50);
    assert(plugin.getCPUState().GetGR(8) == 0x800000000000000cULL);
    assert(newHandle == 0);

    std::cout << "  ? FileProtocol.Open reports EFI_NO_MEDIA without destabilizing the boot stub path\n";
}

void testIA64PluginFileProtocolReadStreaming() {
    std::cout << "Testing IA-64 EFI_FILE_PROTOCOL.Read streaming and cursor semantics...\n";

    constexpr uint64_t EFI_SUCCESS = 0;
    constexpr uint64_t EFI_INVALID_PARAMETER = 0x8000000000000002ULL;
    constexpr uint64_t EFI_BUFFER_TOO_SMALL = 0x8000000000000005ULL;
    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t callIP = 0x30e40ULL;
    EfiHandoffLayout layout{};
    assert(tryComputeEfiHandoffLayout(guestMemorySize, layout));
    const uint64_t fileReadCode = layout.fileReadStubCodeAddr;
    const uint64_t fileOpenCode = layout.fileOpenStubCodeAddr;
    const uint64_t fileCloseCode = layout.fileCloseStubCodeAddr;
    const uint64_t fileGetInfoCode = layout.fileGetInfoStubCodeAddr;
    const uint64_t getPositionCode = layout.fileGetPositionStubCodeAddr;
    const uint64_t setPositionCode = layout.fileSetPositionStubCodeAddr;
    const uint64_t openVolumeCode = layout.openVolumeStubCodeAddr;

    std::vector<uint8_t> payload(1700);
    for (size_t index = 0; index < payload.size(); ++index) {
        payload[index] = static_cast<uint8_t>((index * 37U + 13U) & 0xffU);
    }

    SizedSparseMemory memory(guestMemorySize);
    const uint8_t emptyBundle[16] = {};
    memory.Write(callIP, emptyBundle, sizeof(emptyBundle));
    const uint16_t filePath[] = { 'P','A','Y','L','O','A','D','.','B','I','N',0 };
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(filePath), sizeof(filePath));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.setBootImageBackingStore(makeFatImageWithPayload(payload));

    const auto invoke = [&](uint64_t code,
                            size_t argumentCount,
                            const std::array<uint64_t, 6>& args) {
        plugin.getCPUState().SetIP(callIP);
        plugin.getCPUState().SetCFM(static_cast<uint64_t>(argumentCount));
        plugin.getCPUState().SetBR(6, code);
        for (size_t index = 0; index < args.size(); ++index) {
            plugin.getCPUState().SetGR(32 + index, args[index]);
        }
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        const ISAExecutionResult result = plugin.step(memory);
        assert(result == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetIP() == callIP + 16);
        return plugin.getCPUState().GetGR(8);
    };

    uint64_t rootHandle = 0;
    memory.Write(0x5000, reinterpret_cast<const uint8_t*>(&rootHandle), sizeof(rootHandle));
    assert(invoke(openVolumeCode, 2, {layout.simpleFileSystemProtocolAddr, 0x5000, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&rootHandle), sizeof(rootHandle));
    assert(rootHandle == layout.rootFileProtocolAddr);

    // A short directory buffer must report the required EFI_FILE_INFO size
    // without consuming the entry. The retry then returns PAYLOAD.BIN.
    uint64_t directorySize = 1;
    memory.Write(0x5400, reinterpret_cast<const uint8_t*>(&directorySize), sizeof(directorySize));
    assert(invoke(fileReadCode, 3, {rootHandle, 0x5400, 0xA000, 0, 0, 0}) == EFI_BUFFER_TOO_SMALL);
    memory.Read(0x5400, reinterpret_cast<uint8_t*>(&directorySize), sizeof(directorySize));
    assert(directorySize > 80);
    const uint64_t directorySizeRequired = directorySize;
    memory.Write(0x5400, reinterpret_cast<const uint8_t*>(&directorySize), sizeof(directorySize));
    assert(invoke(fileReadCode, 3, {rootHandle, 0x5400, 0xA000, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5400, reinterpret_cast<uint8_t*>(&directorySize), sizeof(directorySize));
    std::vector<uint8_t> directoryRecord(static_cast<size_t>(directorySizeRequired));
    memory.Read(0xA000, directoryRecord.data(), directoryRecord.size());
    constexpr char directoryName[] = "PAYLOAD.BIN";
    assert(directorySize == directorySizeRequired && directoryRecord[80] == 'P');
    for (size_t index = 0; index < sizeof(directoryName) - 1; ++index) {
        assert(directoryRecord[80 + index * 2] == static_cast<uint8_t>(directoryName[index]));
        assert(directoryRecord[81 + index * 2] == 0);
    }

    uint64_t fileHandle = 0;
    memory.Write(0x5100, reinterpret_cast<const uint8_t*>(&fileHandle), sizeof(fileHandle));
    assert(invoke(fileOpenCode, 5,
                  {rootHandle, 0x5100, 0x6000, 1, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5100, reinterpret_cast<uint8_t*>(&fileHandle), sizeof(fileHandle));
    assert(fileHandle != 0);

    // File.GetInfo must validate EFI_FILE_INFO, return the exact required
    // size on a short-buffer probe, and serialize the metadata before retry.
    const std::array<uint8_t, 16> fileInfoGuid = {
        0x92, 0x6e, 0x57, 0x09, 0x3f, 0x6d, 0xd2, 0x11,
        0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b};
    memory.Write(0x6200, fileInfoGuid.data(), fileInfoGuid.size());
    std::array<uint8_t, 32> infoBufferCanary{};
    infoBufferCanary.fill(0xA5);
    memory.Write(0xA400, infoBufferCanary.data(), infoBufferCanary.size());
    uint64_t infoBufferSize = infoBufferCanary.size();
    memory.Write(0x5500, reinterpret_cast<const uint8_t*>(&infoBufferSize), sizeof(infoBufferSize));
    assert(invoke(fileGetInfoCode, 4,
                  {fileHandle, 0x6200, 0x5500, 0xA400, 0, 0}) == EFI_BUFFER_TOO_SMALL);
    memory.Read(0x5500, reinterpret_cast<uint8_t*>(&infoBufferSize), sizeof(infoBufferSize));
    assert(infoBufferSize == 80 + (std::strlen("PAYLOAD.BIN") + 1) * sizeof(uint16_t));
    std::array<uint8_t, 32> infoBufferAfterProbe{};
    memory.Read(0xA400, infoBufferAfterProbe.data(), infoBufferAfterProbe.size());
    assert(infoBufferAfterProbe == infoBufferCanary);
    std::vector<uint8_t> infoBuffer(static_cast<size_t>(infoBufferSize));
    memory.Write(0xA400, infoBuffer.data(), infoBuffer.size());
    memory.Write(0x5500, reinterpret_cast<const uint8_t*>(&infoBufferSize), sizeof(infoBufferSize));
    assert(invoke(fileGetInfoCode, 4,
                  {fileHandle, 0x6200, 0x5500, 0xA400, 0, 0}) == EFI_SUCCESS);
    memory.Read(0xA400, infoBuffer.data(), infoBuffer.size());
    uint64_t infoTotalSize = 0;
    uint64_t infoFileSize = 0;
    uint64_t infoPhysicalSize = 0;
    uint64_t infoAttributes = 0;
    std::memcpy(&infoTotalSize, infoBuffer.data(), sizeof(infoTotalSize));
    std::memcpy(&infoFileSize, infoBuffer.data() + 8, sizeof(infoFileSize));
    std::memcpy(&infoPhysicalSize, infoBuffer.data() + 16, sizeof(infoPhysicalSize));
    std::memcpy(&infoAttributes, infoBuffer.data() + 72, sizeof(infoAttributes));
    assert(infoTotalSize == infoBuffer.size());
    assert(infoFileSize == payload.size() && infoPhysicalSize == payload.size());
    assert(infoAttributes == 1);
    constexpr char fileName[] = "PAYLOAD.BIN";
    for (size_t index = 0; index < sizeof(fileName) - 1; ++index) {
        assert(infoBuffer[80 + index * 2] == static_cast<uint8_t>(fileName[index]));
        assert(infoBuffer[81 + index * 2] == 0);
    }
    assert(infoBuffer[80 + (sizeof(fileName) - 1) * 2] == 0);
    assert(infoBuffer[81 + (sizeof(fileName) - 1) * 2] == 0);

    const auto readFile = [&](uint64_t requested,
                              uint64_t buffer,
                              uint64_t& actual) {
        memory.Write(0x5200, reinterpret_cast<const uint8_t*>(&requested), sizeof(requested));
        const uint64_t status = invoke(fileReadCode, 3,
                                       {fileHandle, 0x5200, buffer, 0, 0, 0});
        memory.Read(0x5200, reinterpret_cast<uint8_t*>(&actual), sizeof(actual));
        return status;
    };

    uint64_t actual = 0;
    // R12's old implementation reported bytes as transferred for a NULL
    // destination without writing data or advancing the file position.
    assert(readFile(16, 0, actual) == EFI_INVALID_PARAMETER);
    assert(actual == 16);

    uint64_t position = 0;
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == 0);

    // An invalid guest destination is rejected before it can wrap past RAM.
    std::array<uint8_t, 8> upperBoundaryCanary = {0x19, 0x27, 0x35, 0x43,
                                                  0x51, 0x6F, 0x7D, 0x8B};
    memory.Write(guestMemorySize - upperBoundaryCanary.size(),
                 upperBoundaryCanary.data(), upperBoundaryCanary.size());
    assert(readFile(16, guestMemorySize - 8, actual) == EFI_INVALID_PARAMETER);
    assert(actual == 16);
    std::array<uint8_t, 8> upperBoundaryAfter{};
    memory.Read(guestMemorySize - upperBoundaryAfter.size(),
                upperBoundaryAfter.data(), upperBoundaryAfter.size());
    assert(upperBoundaryAfter == upperBoundaryCanary);
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == 0);

    // 13 bytes is below a cluster. The following 700-byte read crosses two
    // 512-byte FAT cluster boundaries and leaves the cursor at byte 713.
    const uint8_t canary = 0xA7;
    memory.Write(0x6FFF, &canary, 1);
    memory.Write(0x700D, &canary, 1);
    assert(readFile(13, 0x7000, actual) == EFI_SUCCESS && actual == 13);
    std::array<uint8_t, 13> firstRead{};
    memory.Read(0x7000, firstRead.data(), firstRead.size());
    assert(std::equal(firstRead.begin(), firstRead.end(), payload.begin()));
    uint8_t canaryAfter = 0;
    memory.Read(0x6FFF, &canaryAfter, 1);
    assert(canaryAfter == canary);
    memory.Read(0x700D, &canaryAfter, 1);
    assert(canaryAfter == canary);

    assert(readFile(700, 0x8000, actual) == EFI_SUCCESS && actual == 700);
    std::array<uint8_t, 700> crossingRead{};
    memory.Read(0x8000, crossingRead.data(), crossingRead.size());
    assert(std::equal(crossingRead.begin(), crossingRead.end(), payload.begin() + 13));
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == 713);

    assert(invoke(setPositionCode, 2, {fileHandle, 500, 0, 0, 0, 0}) == EFI_SUCCESS);
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == 500);
    assert(readFile(32, 0x9000, actual) == EFI_SUCCESS && actual == 32);
    std::array<uint8_t, 32> soughtRead{};
    memory.Read(0x9000, soughtRead.data(), soughtRead.size());
    assert(std::equal(soughtRead.begin(), soughtRead.end(), payload.begin() + 500));

    // UEFI permits a zero-length read with a NULL Buffer; it must leave the
    // cursor unchanged and return a zero BufferSize.
    assert(readFile(0, 0, actual) == EFI_SUCCESS && actual == 0);
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == 532);

    assert(invoke(setPositionCode, 2, {fileHandle, 713, 0, 0, 0, 0}) == EFI_SUCCESS);
    assert(readFile(1200, 0xA200, actual) == EFI_SUCCESS && actual == 987);
    std::array<uint8_t, 987> finalShortRead{};
    memory.Read(0xA200, finalShortRead.data(), finalShortRead.size());
    assert(std::equal(finalShortRead.begin(), finalShortRead.end(), payload.begin() + 713));
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == payload.size());

    assert(readFile(100, 0xB000, actual) == EFI_SUCCESS && actual == 0);
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == payload.size());

    // Invalid BufferSize pointers fail without changing the cursor or reading
    // from or writing to the inaccessible pointer.
    const uint64_t boundarySize = 8;
    memory.Write(0x5200, reinterpret_cast<const uint8_t*>(&boundarySize), sizeof(boundarySize));
    assert(invoke(fileReadCode, 3,
                  {fileHandle, guestMemorySize - 4, 0xC000, 0, 0, 0}) == EFI_INVALID_PARAMETER);
    assert(invoke(fileReadCode, 3,
                  {fileHandle, 0, 0xC000, 0, 0, 0}) == EFI_INVALID_PARAMETER);
    assert(invoke(getPositionCode, 2, {fileHandle, 0x5300, 0, 0, 0, 0}) == EFI_SUCCESS);
    memory.Read(0x5300, reinterpret_cast<uint8_t*>(&position), sizeof(position));
    assert(position == payload.size());

    assert(invoke(fileCloseCode, 1, {fileHandle, 0, 0, 0, 0, 0}) == EFI_SUCCESS);
    assert(readFile(1, 0xC000, actual) == EFI_INVALID_PARAMETER);

    const auto& readTrace = plugin.getEfiFileReadTrace();
    assert(readTrace.size() == 13);
    assert(readTrace[0].isDirectory && readTrace[0].status == EFI_BUFFER_TOO_SMALL);
    assert(readTrace[0].filePositionBefore == 0 && readTrace[0].filePositionAfter == 0);
    assert(readTrace[1].isDirectory && readTrace[1].status == EFI_SUCCESS);
    assert(readTrace[2].status == EFI_INVALID_PARAMETER && readTrace[2].actualBytes == 0);
    assert(readTrace[3].status == EFI_INVALID_PARAMETER && readTrace[3].actualBytes == 0);
    assert(readTrace[4].filePositionBefore == 0 && readTrace[4].filePositionAfter == 13);
    assert(readTrace[5].filePositionBefore == 13 && readTrace[5].filePositionAfter == 713);
    assert(readTrace[6].filePositionBefore == 500 && readTrace[6].filePositionAfter == 532);
    assert(readTrace[7].requestedBytes == 0 && readTrace[7].actualBytes == 0);
    assert(readTrace[7].filePositionBefore == 532 && readTrace[7].filePositionAfter == 532);
    assert(readTrace[8].filePositionBefore == 713 && readTrace[8].filePositionAfter == payload.size());
    assert(readTrace[9].actualBytes == 0 && readTrace[9].filePositionAfter == payload.size());
    assert(readTrace[10].status == EFI_INVALID_PARAMETER && readTrace[10].actualBytes == 0);
    assert(readTrace[11].status == EFI_INVALID_PARAMETER && readTrace[11].actualBytes == 0);
    assert(readTrace[10].filePositionBefore == payload.size() &&
           readTrace[10].filePositionAfter == payload.size());
    assert(readTrace[11].filePositionBefore == payload.size() &&
           readTrace[11].filePositionAfter == payload.size());
    assert(readTrace[12].status == EFI_INVALID_PARAMETER && readTrace[12].path.empty());
    for (size_t index = 4; index <= 8; ++index) {
        assert(readTrace[index].guestBufferVerified);
        assert(readTrace[index].guestBytes.size() == readTrace[index].actualBytes);
    }
    assert(std::equal(readTrace[4].guestBytes.begin(), readTrace[4].guestBytes.end(), payload.begin()));
    assert(std::equal(readTrace[5].guestBytes.begin(), readTrace[5].guestBytes.end(), payload.begin() + 13));
    assert(std::equal(readTrace[6].guestBytes.begin(), readTrace[6].guestBytes.end(), payload.begin() + 500));
    assert(std::equal(readTrace[8].guestBytes.begin(), readTrace[8].guestBytes.end(), payload.begin() + 713));

    std::cout << "  ? Read validates Buffer/BufferSize, crosses FAT clusters, truncates at EOF, "
                 "preserves position on errors, supports seek/zero-length reads, and records guest readback\n";
}

void testIA64PluginTextOutputStringReturnsSuccess() {
    std::cout << "Testing IA-64 plugin SimpleTextOut OutputString stub...\n";

    SparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0x30e40, bundleBytes, sizeof(bundleBytes));
    const uint16_t message[] = { 'B', 'o', 'o', 't', 0 };
    memory.Write(0x6000, reinterpret_cast<const uint8_t*>(message), sizeof(message));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x30e40);
    plugin.getCPUState().SetCFM(2);
    plugin.getCPUState().SetBR(6, 0x1fe01280ULL);
    plugin.getCPUState().SetGR(32, 0x1fe01200ULL);
    plugin.getCPUState().SetGR(33, 0x6000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    assert(plugin.getCPUState().GetIP() == 0x30e50);
    assert(plugin.getCPUState().GetBR(0) == 0x30e50);
    assert(plugin.getCPUState().GetGR(8) == 0);

    std::cout << "  ? OutputString returns EFI_SUCCESS for safe console diagnostics\n";
}

void testIA64PluginAllocatePoolReturnsScratchBuffer() {
    std::cout << "Testing IA-64 plugin AllocatePool firmware stub...\n";

    ReportedEfiSparseMemory memory;
    uint8_t bundleBytes[16] = {};
    memory.Write(0xa210, bundleBytes, sizeof(bundleBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0xa210);
    plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
    plugin.getCPUState().SetBR(6, 0x1fdb0e00ULL);
    plugin.getCPUState().SetGR(35, 2);
    plugin.getCPUState().SetGR(36, 0x30);
    plugin.getCPUState().SetGR(37, 0x5000);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint64_t buffer = 0;
    uint64_t firstBytes = 0xffffffffffffffffULL;
    memory.Read(0x5000, reinterpret_cast<uint8_t*>(&buffer), sizeof(buffer));
    memory.Read(buffer, reinterpret_cast<uint8_t*>(&firstBytes), sizeof(firstBytes));
    assert(plugin.getCPUState().GetIP() == 0xa220);
    assert(plugin.getCPUState().GetBR(0) == 0xa220);
    assert(plugin.getCPUState().GetGR(8) == 0);
    assert(buffer >= 0x100000ULL);
    assert(buffer < 0x1fdb0000ULL);
    assert((buffer & 0xfffULL) == 0);
    assert(firstBytes == 0);

    std::cout << "  ? AllocatePool writes a zeroed scratch buffer pointer and returns EFI_SUCCESS\n";
}

void testIA64PluginEfiPoolAllocationLifecycle() {
    std::cout << "Testing IA-64 EFI pool allocation backing, reuse, and exhaustion...\n";

    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t allocateCode = 0x1fdb0e00ULL;
    constexpr uint64_t freeCode = 0x1fdb0f80ULL;
    constexpr uint64_t efiSuccess = 0ULL;
    constexpr uint64_t efiOutOfResources = 0x8000000000000009ULL;
    constexpr uint64_t efiInvalidParameter = 0x8000000000000002ULL;

    SizedSparseMemory memory(guestMemorySize);
    uint8_t bundle[16] = {};
    memory.Write(0x5200, bundle, sizeof(bundle));
    memory.Write(allocateCode, bundle, sizeof(bundle));
    memory.Write(freeCode, bundle, sizeof(bundle));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const auto invokeAllocatePool = [&](uint32_t memoryType,
                                        uint64_t size,
                                        uint64_t bufferOut) {
        plugin.getCPUState().SetIP(0x5200);
        plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
        plugin.getCPUState().SetBR(6, allocateCode);
        plugin.getCPUState().SetGR(35, memoryType);
        plugin.getCPUState().SetGR(36, size);
        plugin.getCPUState().SetGR(37, bufferOut);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        const ISAExecutionResult result = plugin.step(memory);
        assert(result == ISAExecutionResult::CONTINUE);
        return plugin.getCPUState().GetGR(8);
    };

    const auto invokeFreePool = [&](uint64_t buffer) {
        plugin.getCPUState().SetIP(0x5200);
        plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
        plugin.getCPUState().SetBR(6, freeCode);
        plugin.getCPUState().SetGR(35, buffer);
        plugin.getCPUState().SetGR(9, 0x1fdb0848ULL);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        return plugin.getCPUState().GetGR(8);
    };

    assert(invokeAllocatePool(2, 0x1000, 0x6000) == efiSuccess);
    const uint64_t first = memory.read<uint64_t>(0x6000);
    assert(first >= 0x100000ULL && first < 0x1fdb0000ULL);
    assert((first & 0xfffULL) == 0);
    memory.write<uint64_t>(first, 0x1122334455667788ULL);
    assert(memory.read<uint64_t>(first) == 0x1122334455667788ULL);

    assert(invokeAllocatePool(2, 0x2000, 0x6008) == efiSuccess);
    const uint64_t second = memory.read<uint64_t>(0x6008);
    assert(second >= 0x100000ULL && second < 0x1fdb0000ULL);
    assert((second & 0xfffULL) == 0);
    assert(first != second);
    assert(second + 0x2000 <= first || first + 0x1000 <= second);
    assert(memory.read<uint64_t>(first) == 0x1122334455667788ULL);

    assert(invokeFreePool(first) == efiSuccess);
    assert(invokeAllocatePool(2, 0x1000, 0x6010) == efiSuccess);
    const uint64_t reused = memory.read<uint64_t>(0x6010);
    assert(reused == first);
    assert(memory.read<uint64_t>(reused) == 0);

    assert(invokeAllocatePool(0, 0x1000, 0x6018) == efiInvalidParameter);
    assert(memory.read<uint64_t>(0x6018) == 0);
    assert(invokeAllocatePool(2, guestMemorySize, 0x6018) == efiOutOfResources);
    assert(memory.read<uint64_t>(0x6018) == 0);
    assert(memory.read<uint64_t>(second) == 0);
    assert(invokeFreePool(0x12345000ULL) == efiInvalidParameter);
    assert(invokeFreePool(second) == efiSuccess);
    assert(invokeAllocatePool(2, 0x2010, 0x6020) == efiSuccess);
    const uint64_t formerFailureRequest = memory.read<uint64_t>(0x6020);
    assert(formerFailureRequest >= 0x100000ULL && formerFailureRequest < 0x1fdb0000ULL);
    assert((formerFailureRequest & 0xfffULL) == 0);
    assert(invokeFreePool(formerFailureRequest) == efiSuccess);

    std::cout << "  ? AllocatePool uses page-backed conventional memory, FreePool reuses it, "
                 "and genuine exhaustion remains EFI_OUT_OF_RESOURCES\n";
}

void testIA64PluginEfiMirrorReservation() {
    std::cout << "Testing IA-64 EFI compatibility-mirror reservation...\n";

    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t mirrorStart = 0x200000ULL;
    constexpr uint64_t mirrorSize = 0x5e000ULL;
    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t allocateCode = handoffBase + 0xe00ULL;
    constexpr uint64_t unsupportedCode = handoffBase + 0xf00ULL;
    constexpr uint64_t getMemoryMapCode = handoffBase + 0x1800ULL;
    constexpr uint64_t allocatePagesSlot = handoffBase + 0x828ULL;
    constexpr uint64_t efiSuccess = 0ULL;
    constexpr uint64_t efiNotFound = 0x800000000000000eULL;

    SizedSparseMemory memory(guestMemorySize);
    uint8_t bundle[16] = {};
    memory.Write(0x5200, bundle, sizeof(bundle));
    memory.Write(allocateCode, bundle, sizeof(bundle));
    uint8_t syntheticStub[16] = {1};
    memory.Write(unsupportedCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(getMemoryMapCode, bundle, sizeof(bundle));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    assert(plugin.reserveEfiMemoryRange(mirrorStart, mirrorSize, 0U));

    const auto invokePool = [&](uint64_t size, uint64_t bufferOut) {
        plugin.getCPUState().SetIP(0x5200);
        plugin.getCPUState().SetCFM(6 | (static_cast<uint64_t>(3) << 7));
        plugin.getCPUState().SetBR(6, allocateCode);
        plugin.getCPUState().SetGR(35, 2);
        plugin.getCPUState().SetGR(36, size);
        plugin.getCPUState().SetGR(37, bufferOut);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        return plugin.getCPUState().GetGR(8);
    };

    const auto invokeAllocatePages = [&](uint64_t address) {
        memory.write<uint64_t>(0x5000, address);
        plugin.getCPUState().SetIP(0x5200);
        plugin.getCPUState().SetCFM(2);
        plugin.getCPUState().SetBR(6, unsupportedCode);
        plugin.getCPUState().SetGR(32, 2);
        plugin.getCPUState().SetGR(33, 2);
        plugin.getCPUState().SetGR(34, 1);
        plugin.getCPUState().SetGR(35, 0x5000);
        plugin.getCPUState().SetGR(37, allocatePagesSlot);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        return plugin.getCPUState().GetGR(8);
    };

    const auto getMemoryMap = [&]() {
        constexpr uint64_t sizeAddress = 0x5100;
        constexpr uint64_t mapAddress = 0x6000;
        constexpr uint64_t keyAddress = 0x5180;
        constexpr uint64_t descriptorSizeAddress = 0x5188;
        constexpr uint64_t descriptorVersionAddress = 0x5190;
        memory.write<uint64_t>(sizeAddress, 0x4000ULL);
        plugin.getCPUState().SetIP(0x5200);
        plugin.getCPUState().SetCFM(2);
        plugin.getCPUState().SetBR(6, getMemoryMapCode);
        plugin.getCPUState().SetGR(32, sizeAddress);
        plugin.getCPUState().SetGR(33, mapAddress);
        plugin.getCPUState().SetGR(34, keyAddress);
        plugin.getCPUState().SetGR(35, descriptorSizeAddress);
        plugin.getCPUState().SetGR(36, descriptorVersionAddress);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        const ISAExecutionResult result = plugin.step(memory);
        assert(result == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetGR(8) == efiSuccess);
        return memory.read<uint64_t>(sizeAddress);
    };

    const uint64_t poolStatus = invokePool(0x2010, 0x6020);
    assert(poolStatus == efiSuccess);
    const uint64_t poolAddress = memory.read<uint64_t>(0x6020);
    assert(poolAddress < mirrorStart || poolAddress >= mirrorStart + mirrorSize);

    assert(invokeAllocatePages(mirrorStart) == efiNotFound);
    const uint64_t mapBytes = getMemoryMap();
    assert(mapBytes >= 40);
    bool sawBefore = false;
    bool sawMirror = false;
    bool sawAfter = false;
    for (uint64_t offset = 0; offset < mapBytes; offset += 40) {
        const uint64_t descriptor = 0x6000 + offset;
        const uint32_t type = memory.read<uint32_t>(descriptor);
        const uint64_t start = memory.read<uint64_t>(descriptor + 8);
        const uint64_t pages = memory.read<uint64_t>(descriptor + 24);
        const uint64_t end = start + pages * 0x1000ULL;
        const uint64_t attributes = memory.read<uint64_t>(descriptor + 0x20);
        if (type == 7U && start == 0x100000ULL && end == mirrorStart) {
            sawBefore = true;
        }
        if (type == 0U && start == mirrorStart && end == mirrorStart + mirrorSize &&
            attributes == 0xFULL) {
            sawMirror = true;
        }
        if (type == 7U && start == mirrorStart + mirrorSize) {
            sawAfter = true;
        }
    }
    assert(sawBefore && sawMirror && sawAfter);

    std::cout << "  ? mirror is page-aligned, serialized as EFI_MEMORY_RESERVED, "
                 "and excluded from AllocatePool/AllocatePages\n";
}

void testIA64PeRelocationOwnership() {
    std::cout << "Testing IA-64 PE/.rela relocation ownership...\n";

    const std::vector<uint8_t> image = makeSyntheticIa64EfiLoadImage();
    const auto readU64 = [](const std::vector<uint8_t>& buffer, size_t offset) {
        uint64_t value = 0;
        std::memcpy(&value, buffer.data() + offset, sizeof(value));
        return value;
    };

    guideXOS::PEParser relocatedParser;
    assert(relocatedParser.parse(image.data(), image.size()));
    std::vector<uint8_t> relocated;
    uint64_t relocatedBase = 0x100000ULL;
    uint64_t relocatedEntry = 0;
    assert(relocatedParser.loadImage(relocated, relocatedBase, relocatedEntry));
    assert(relocatedParser.getImageInfo().relocationsApplied == 2);
    assert(relocatedParser.getImageInfo().relocationErrors == 0);
    assert(relocatedParser.getImageInfo().relocationTypesEncountered.size() == 1);
    assert(relocatedParser.getImageInfo().relocationTypesEncountered.front() ==
           guideXOS::IMAGE_REL_BASED_DIR64);
    assert(readU64(relocated, 0x2000) == relocatedBase + 0x1000);
    assert(readU64(relocated, 0x2008) == relocatedBase + 0x1234);
    // The linked REL64 datum and FPTR slot are preserved for guest startup.
    assert(readU64(relocated, 0x2020) == 0x123);
    assert(readU64(relocated, 0x2030) == 0);

    guideXOS::PEParser zeroBaseParser;
    assert(zeroBaseParser.parse(image.data(), image.size()));
    std::vector<uint8_t> zeroBase;
    uint64_t zeroBaseAddress = 0;
    uint64_t zeroBaseEntry = 0;
    assert(zeroBaseParser.loadImage(zeroBase, zeroBaseAddress, zeroBaseEntry));
    assert(zeroBaseParser.getImageInfo().relocationsApplied == 0);
    assert(zeroBaseParser.getImageInfo().relocationErrors == 0);
    assert(zeroBaseParser.getImageInfo().relocationTypesEncountered.empty());
    assert(readU64(zeroBase, 0x2000) == 0x1000);
    assert(readU64(zeroBase, 0x2008) == 0x1234);
    assert(readU64(zeroBase, 0x2020) == 0x123);
    assert(readU64(zeroBase, 0x2030) == 0);

    std::cout << "  ? PE DIR64 relocates once, guest .rela remains linked, and zero-base loading is stable\n";
}

void testIA64PluginLoadImage() {
    std::cout << "Testing IA-64 EFI LoadImage source-buffer semantics...\n";

    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t loadImageCode = handoffBase + kEfiLoadImageStubCodeOffset;
    constexpr uint64_t handleProtocolCode = handoffBase + kEfiHandleProtocolStubCodeOffset;
    constexpr uint64_t getMemoryMapCode = handoffBase + kEfiGetMemoryMapStubCodeOffset;
    constexpr uint64_t mirrorStart = 0x200000ULL;
    constexpr uint64_t mirrorSize = 0x5e000ULL;
    constexpr uint64_t efiSuccess = 0ULL;
    constexpr uint64_t efiInvalidParameter = 0x8000000000000002ULL;
    constexpr uint64_t efiUnsupported = 0x8000000000000003ULL;
    constexpr uint64_t efiOutOfResources = 0x8000000000000009ULL;

    const std::vector<uint8_t> image = makeSyntheticIa64EfiLoadImage();
    SizedSparseMemory memory(guestMemorySize);
    uint8_t bundle[16] = {};
    memory.Write(0x5200, bundle, sizeof(bundle));
    uint8_t syntheticStub[16] = {1};
    memory.Write(loadImageCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(handleProtocolCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(getMemoryMapCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(0x8000, image.data(), image.size());

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    assert(plugin.reserveEfiMemoryRange(mirrorStart, mirrorSize, 0U));

    const auto invokeLoad = [&](IA64ISAPlugin& target,
                                IMemory& targetMemory,
                                uint64_t parentHandle,
                                uint64_t devicePath,
                                uint64_t sourceBuffer,
                                uint64_t sourceSize,
                                uint64_t outputAddress) {
        target.getCPUState().SetIP(0x5200);
        target.getCPUState().SetCFM(6 | (static_cast<uint64_t>(6) << 7));
        target.getCPUState().SetBR(6, loadImageCode);
        target.getCPUState().SetGR(38, 0); // BootPolicy
        target.getCPUState().SetGR(39, parentHandle);
        target.getCPUState().SetGR(40, devicePath);
        target.getCPUState().SetGR(41, sourceBuffer);
        target.getCPUState().SetGR(42, sourceSize);
        target.getCPUState().SetGR(43, outputAddress);
        target.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        assert(target.step(targetMemory) == ISAExecutionResult::CONTINUE);
        return target.getCPUState().GetGR(8);
    };

    const uint64_t status = invokeLoad(plugin, memory, 1, 0, 0x8000, image.size(), 0x9000);
    assert(status == efiSuccess);
    assert(plugin.getCPUState().GetIP() == 0x5210);
    const uint64_t childHandle = memory.read<uint64_t>(0x9000);
    assert(childHandle >= 0x42);

    // HandleProtocol must resolve the newly created child handle to its own
    // Loaded Image protocol, not the parent image's static protocol.
    const uint8_t loadedImageGuid[16] = {
        0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xD2, 0x11,
        0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B};
    memory.Write(0x9100, loadedImageGuid, sizeof(loadedImageGuid));
    plugin.getCPUState().SetIP(0x5200);
    plugin.getCPUState().SetCFM(3 | (static_cast<uint64_t>(3) << 7));
    plugin.getCPUState().SetBR(6, handleProtocolCode);
    plugin.getCPUState().SetGR(35, childHandle);
    plugin.getCPUState().SetGR(36, 0x9100);
    plugin.getCPUState().SetGR(37, 0x9200);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == efiSuccess);
    const uint64_t protocol = memory.read<uint64_t>(0x9200);
    assert(protocol != 0 && protocol != handoffBase + kEfiLoadedImageProtocolOffset);
    assert(memory.read<uint32_t>(protocol + 0x00) == 0x1000U);
    assert(memory.read<uint64_t>(protocol + 0x08) == 1);
    assert(memory.read<uint64_t>(protocol + 0x10) == handoffBase);
    assert(memory.read<uint64_t>(protocol + 0x18) == 0x40);
    assert(memory.read<uint64_t>(protocol + 0x20) == 0);
    const uint64_t imageBase = memory.read<uint64_t>(protocol + 0x40);
    const uint64_t imageSize = memory.read<uint64_t>(protocol + 0x48);
    assert(imageBase != 0 && imageSize == 0x5000);
    assert(memory.read<uint32_t>(protocol + 0x50) == 1U);
    assert(memory.read<uint32_t>(protocol + 0x54) == 2U);
    assert(memory.read<uint64_t>(protocol + 0x58) == 0);
    assert(imageBase + imageSize <= guestMemorySize);
    assert(imageBase + imageSize <= mirrorStart || imageBase >= mirrorStart + mirrorSize);

    // PE/COFF relocation updates the entry descriptor fields.  The embedded
    // IA-64 .rela stream is guest-owned and remains in its original form for
    // the child gnu-efi startup code; LoadImage itself does not execute it.
    assert(memory.read<uint8_t>(imageBase + 0x1000) == 0xA0);
    assert(memory.read<uint64_t>(imageBase + 0x2000) == imageBase + 0x1000);
    assert(memory.read<uint64_t>(imageBase + 0x2008) == imageBase + 0x1234);
    assert(memory.read<uint64_t>(imageBase + 0x2020) == 0x123);
    assert(memory.read<uint64_t>(imageBase + 0x2030) == 0);

    // GetMemoryMap exposes the image allocation as loader code and advances
    // the map key for both the page allocation and Loaded Image protocol pool.
    memory.write<uint64_t>(0x9300, 0x10000);
    plugin.getCPUState().SetIP(0x5200);
    plugin.getCPUState().SetCFM(5 | (static_cast<uint64_t>(5) << 7));
    plugin.getCPUState().SetBR(6, getMemoryMapCode);
    plugin.getCPUState().SetGR(37, 0x9300);
    plugin.getCPUState().SetGR(38, 0x9400);
    plugin.getCPUState().SetGR(39, 0x9310);
    plugin.getCPUState().SetGR(40, 0x9318);
    plugin.getCPUState().SetGR(41, 0x9320);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == efiSuccess);
    assert(memory.read<uint64_t>(0x9310) >= 3);
    bool sawImageDescriptor = false;
    for (uint64_t offset = 0; offset < memory.read<uint64_t>(0x9300); offset += 40) {
        const uint64_t descriptor = 0x9400 + offset;
        if (memory.read<uint32_t>(descriptor) == 1U &&
            memory.read<uint64_t>(descriptor + 8) == imageBase &&
            memory.read<uint64_t>(descriptor + 24) == 5) {
            sawImageDescriptor = true;
        }
    }
    assert(sawImageDescriptor);

    // Invalid parent, malformed device path, malformed PE, and an
    // unsupported machine fail before creating an image or mutating output.
    const uint64_t canary = 0x1122334455667788ULL;
    assert(invokeLoad(plugin, memory, 0x40, 0, 0x8000, image.size(), 0x9008) ==
           efiInvalidParameter);
    assert(invokeLoad(plugin, memory, 1, 0, 0x8000, image.size(), 0) ==
           efiInvalidParameter);
    memory.write<uint64_t>(0x9008, canary);
    assert(invokeLoad(plugin, memory, 0x999, 0, 0x8000, image.size(), 0x9008) ==
           efiInvalidParameter);
    assert(memory.read<uint64_t>(0x9008) == canary);

    const uint8_t malformedPath[] = {0x04, 0x04, 0x03, 0x00};
    memory.Write(0xA000, malformedPath, sizeof(malformedPath));
    memory.write<uint64_t>(0x9008, canary);
    assert(invokeLoad(plugin, memory, 1, 0xA000, 0, 0, 0x9008) ==
           efiInvalidParameter);
    assert(memory.read<uint64_t>(0x9008) == canary);

    const uint8_t malformedImage[] = {0x4D, 0x5A, 0x00, 0x00};
    memory.Write(0xB000, malformedImage, sizeof(malformedImage));
    memory.write<uint64_t>(0x9008, canary);
    assert(invokeLoad(plugin, memory, 1, 0, 0xB000, sizeof(malformedImage), 0x9008) ==
           efiInvalidParameter);
    assert(memory.read<uint64_t>(0x9008) == canary);

    std::vector<uint8_t> unsupportedImage = image;
    writeLe16(unsupportedImage, 0x84, guideXOS::IMAGE_FILE_MACHINE_AMD64);
    memory.Write(0xC000, unsupportedImage.data(), unsupportedImage.size());
    memory.write<uint64_t>(0x9008, canary);
    assert(invokeLoad(plugin, memory, 1, 0, 0xC000, unsupportedImage.size(), 0x9008) ==
           efiUnsupported);
    assert(memory.read<uint64_t>(0x9008) == canary);

    // Reserve all remaining usable RAM in a fresh small guest.  A valid
    // image then fails with genuine EFI_OUT_OF_RESOURCES and leaves its
    // output handle untouched.
    SizedSparseMemory exhaustedMemory(guestMemorySize);
    exhaustedMemory.Write(0x5200, bundle, sizeof(bundle));
    exhaustedMemory.Write(loadImageCode, syntheticStub, sizeof(syntheticStub));
    exhaustedMemory.Write(0x8000, image.data(), image.size());
    IA64ISAPlugin exhaustedPlugin(decoder);
    assert(exhaustedPlugin.reserveEfiMemoryRange(
        0x100000, handoffBase - 0x100000, 0U));
    exhaustedMemory.write<uint64_t>(0x9000, canary);
    assert(invokeLoad(exhaustedPlugin, exhaustedMemory, 1, 0, 0x8000,
                      image.size(), 0x9000) == efiOutOfResources);
    assert(exhaustedMemory.read<uint64_t>(0x9000) == canary);

    std::cout << "  ? LoadImage maps sections/relocations, resolves IA-64 entry/GP, "
                 "creates coherent child metadata without execution, rejects invalid "
                 "inputs, and reports genuine allocation exhaustion\n";
}

void testIA64PluginInitialEfiImageAllocation() {
    std::cout << "Testing IA-64 initial EFI image allocation, relocation, and map state...\n";

    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t getMemoryMapCode = handoffBase + kEfiGetMemoryMapStubCodeOffset;
    constexpr uint64_t mirrorStart = 0x200000ULL;
    constexpr uint64_t mirrorSize = 0x5e000ULL;

    const std::vector<uint8_t> image = makeSyntheticIa64EfiLoadImage();
    SizedSparseMemory memory(guestMemorySize);
    uint8_t bundle[16] = {};
    uint8_t syntheticStub[16] = {1};
    memory.Write(0x5200, bundle, sizeof(bundle));
    memory.Write(getMemoryMapCode, syntheticStub, sizeof(syntheticStub));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    assert(plugin.reserveEfiMemoryRange(mirrorStart, mirrorSize, 0U));

    IA64ISAPlugin::InitialEfiImageInfo info;
    const bool initialImageLoaded = plugin.loadInitialEfiImage(memory, image, info);
    assert(initialImageLoaded);
    if (!initialImageLoaded) {
        throw std::runtime_error("initial EFI image allocation failed");
    }
    assert(info.preferredImageBase == 0);
    assert(info.imageBase != 0);
    assert(info.imageBase + info.imageSize <= guestMemorySize);
    assert(info.imageBase + info.imageSize <= mirrorStart ||
           info.imageBase >= mirrorStart + mirrorSize);
    assert(info.imageSize == 0x5000);
    assert(info.addressOfEntryPoint == 0x2000);
    assert(info.entryPoint == info.imageBase + 0x1000);
    assert(info.relocationsApplied == 2);
    assert(info.relocationErrors == 0);
    assert(std::find(info.relocationTypesEncountered.begin(),
                     info.relocationTypesEncountered.end(),
                     guideXOS::IMAGE_REL_BASED_DIR64) != info.relocationTypesEncountered.end());

    // The image is section-mapped into its allocated range, not copied as a
    // raw PE file.  Its PE entry descriptor resolves against the selected
    // nonzero image base while guest-owned .rela targets remain untouched.
    assert(memory.read<uint8_t>(info.imageBase + 0x1000) == 0xA0);
    assert(memory.read<uint64_t>(info.imageBase + 0x2000) == info.imageBase + 0x1000);
    assert(memory.read<uint64_t>(info.imageBase + 0x2008) == info.imageBase + 0x1234);
    assert(memory.read<uint64_t>(info.imageBase + 0x2020) == 0x123);
    assert(memory.read<uint64_t>(info.imageBase + 0x2030) == 0);

    const uint64_t loadedImageProtocol = handoffBase + kEfiLoadedImageProtocolOffset;
    assert(memory.read<uint64_t>(loadedImageProtocol + 0x40) == info.imageBase);
    assert(memory.read<uint64_t>(loadedImageProtocol + 0x48) == info.imageSize);
    assert(memory.read<uint32_t>(loadedImageProtocol + 0x50) == 1U);
    assert(memory.read<uint32_t>(loadedImageProtocol + 0x54) == 2U);
    assert(memory.read<uint8_t>(handoffBase + kEfiLoadedImageFilePathOffset) == 0x04U);
    assert(memory.read<uint8_t>(handoffBase + kEfiLoadedImageFilePathOffset + 1) == 0x04U);
    assert(memory.read<uint8_t>(handoffBase + kEfiLoadedImageFilePathOffset + 4) == '\\');

    // The image allocation is visible in the EFI map as LoaderCode and the
    // reserved mirror remains excluded from the usable range.
    memory.write<uint64_t>(0x9300, 0x10000ULL);
    plugin.getCPUState().SetIP(0x5200);
    plugin.getCPUState().SetCFM(5 | (static_cast<uint64_t>(5) << 7));
    plugin.getCPUState().SetBR(6, getMemoryMapCode);
    plugin.getCPUState().SetGR(37, 0x9300);
    plugin.getCPUState().SetGR(38, 0x9400);
    plugin.getCPUState().SetGR(39, 0x9310);
    plugin.getCPUState().SetGR(40, 0x9318);
    plugin.getCPUState().SetGR(41, 0x9320);
    plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
    const ISAExecutionResult getMemoryMapResult = plugin.step(memory);
    assert(getMemoryMapResult == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 0);

    const uint64_t mapBytes = memory.read<uint64_t>(0x9300);
    const uint64_t descriptorSize = memory.read<uint64_t>(0x9318);
    assert(descriptorSize == 40);
    if (descriptorSize != 40 || mapBytes > 0x10000ULL || mapBytes % descriptorSize != 0) {
        throw std::runtime_error("GetMemoryMap returned an invalid descriptor buffer size");
    }
    bool sawImage = false;
    bool sawOverlap = false;
    for (uint64_t offset = 0; offset < mapBytes; offset += descriptorSize) {
        const uint64_t descriptor = 0x9400 + offset;
        const uint32_t type = memory.read<uint32_t>(descriptor);
        const uint64_t start = memory.read<uint64_t>(descriptor + 8);
        const uint64_t pages = memory.read<uint64_t>(descriptor + 24);
        const uint64_t end = start + pages * 0x1000ULL;
        if (type == 1U && start == info.imageBase && pages == 5) {
            sawImage = true;
        }
        if (start < info.imageBase + 0x4000 && info.imageBase < end) {
            sawOverlap = sawOverlap || !(type == 1U && start == info.imageBase && pages == 5);
        }
    }
    assert(sawImage);
    assert(!sawOverlap);

    std::cout << "  ? initial image uses allocated nonzero pages, mapped sections, PE-only host relocation, "
                 "published LoaderCode metadata, and EFI map ownership\n";
}

void testIA64PluginEfiBootServicesPlabelDispatch() {
    std::cout << "Testing IA-64 EFI Boot Services table -> plabel -> stub dispatch...\n";

    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t bootServices = handoffBase + 0x800ULL;
    constexpr uint64_t unsupportedCode = handoffBase + 0xf00ULL;
    constexpr uint64_t unsupportedDescriptor = handoffBase + 0xf40ULL;
    constexpr uint64_t getMemoryMapCode = handoffBase + 0x1800ULL;
    constexpr uint64_t getMemoryMapDescriptor = handoffBase + 0x1840ULL;
    constexpr uint64_t allocatePoolCode = handoffBase + 0xe00ULL;
    constexpr uint64_t allocatePoolDescriptor = handoffBase + 0xe40ULL;
    constexpr uint64_t successCode = handoffBase + 0xf80ULL;
    constexpr uint64_t successDescriptor = handoffBase + 0xfc0ULL;
    constexpr uint64_t descriptorGp = 0x238000ULL;
    constexpr uint64_t efiSuccess = 0ULL;
    constexpr uint64_t efiUnsupported = 0x8000000000000003ULL;

    SizedSparseMemory memory(guestMemorySize);
    uint8_t zeroBundle[16] = {};
    memory.Write(0x5000, zeroBundle, sizeof(zeroBundle));
    memory.Write(0x5010, zeroBundle, sizeof(zeroBundle));
    memory.Write(0x5020, zeroBundle, sizeof(zeroBundle));
    memory.Write(0x5030, zeroBundle, sizeof(zeroBundle));
    memory.Write(0x5040, zeroBundle, sizeof(zeroBundle));
    uint8_t syntheticStub[16] = {1};
    memory.Write(unsupportedCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(getMemoryMapCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(allocatePoolCode, syntheticStub, sizeof(syntheticStub));
    memory.Write(successCode, syntheticStub, sizeof(syntheticStub));

    FakeEfiPlabelFieldCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    const auto writeDescriptor = [&](uint64_t descriptor, uint64_t code) {
        memory.write<uint64_t>(descriptor, code);
        memory.write<uint64_t>(descriptor + 8, descriptorGp);
    };
    writeDescriptor(unsupportedDescriptor, unsupportedCode);
    writeDescriptor(getMemoryMapDescriptor, getMemoryMapCode);
    writeDescriptor(allocatePoolDescriptor, allocatePoolCode);
    writeDescriptor(successDescriptor, successCode);

    const auto invoke = [&](uint64_t fieldOffset,
                            uint64_t descriptor,
                            uint64_t expectedCode,
                            uint64_t arg0,
                            uint64_t arg1,
                            uint64_t arg2,
                            uint64_t arg3,
                            uint64_t arg4,
                            uint64_t arg5) {
        const uint64_t field = bootServices + fieldOffset;
        memory.write<uint64_t>(field, descriptor);
        plugin.getCPUState().SetIP(0x5000);
        plugin.getCPUState().SetCFM(2);
        plugin.getCPUState().SetGR(40, field);
        plugin.getCPUState().SetGR(32, arg0);
        plugin.getCPUState().SetGR(33, arg1);
        plugin.getCPUState().SetGR(34, arg2);
        plugin.getCPUState().SetGR(35, arg3);
        plugin.getCPUState().SetGR(36, arg4);
        plugin.getCPUState().SetGR(37, arg5);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        for (size_t step = 0; step < 5; ++step) {
            assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
        }
        assert(plugin.getCPUState().GetIP() == 0x5050);
        assert(plugin.getCPUState().GetBR(0) == 0x5050);
        assert(plugin.getCPUState().GetGR(1) == descriptorGp);
        assert(memory.read<uint64_t>(field) == descriptor);
        assert(memory.read<uint64_t>(descriptor) == expectedCode);
        assert(memory.read<uint64_t>(descriptor + 8) == descriptorGp);
        return plugin.getCPUState().GetGR(8);
    };

    memory.write<uint64_t>(0x6000, 0x02000000ULL);
    assert(invoke(0x28, unsupportedDescriptor, unsupportedCode, 2, 2, 1, 0x6000, 0, 0) ==
           efiSuccess);
    assert(memory.read<uint64_t>(0x6000) == 0x02000000ULL);

    assert(invoke(0x30, unsupportedDescriptor, unsupportedCode, 0x02000000ULL, 1, 0, 0, 0, 0) ==
           efiUnsupported);

    memory.write<uint64_t>(0x6100, 0x2000ULL);
    memory.write<uint64_t>(0x6120, 0);
    memory.write<uint64_t>(0x6130, 0);
    memory.write<uint64_t>(0x6140, 0);
    assert(invoke(0x38, getMemoryMapDescriptor, getMemoryMapCode, 0x6100, 0x7000, 0x6120,
                  0x6130, 0x6140, 0) == efiSuccess);
    assert(memory.read<uint64_t>(0x6130) == 40);
    assert(memory.read<uint32_t>(0x6140) == 1);

    assert(invoke(0x40, allocatePoolDescriptor, allocatePoolCode, 2, 0x20, 0x6200, 0, 0, 0) ==
           efiSuccess);
    const uint64_t allocatedPool = memory.read<uint64_t>(0x6200);
    assert(allocatedPool != 0);

    assert(invoke(0x48, successDescriptor, successCode, allocatedPool, 0, 0, 0, 0, 0) ==
           efiSuccess);

    std::cout << "  ? AllocatePages, FreePages, GetMemoryMap, AllocatePool, and FreePool preserve "
                 "the historical field offsets and dispatch through IA-64 [code, GP] plabels\n";
}

void testIA64PluginAllocatePagesUsesSharedEfiMemoryMap() {
    std::cout << "Testing IA-64 plugin AllocatePages firmware service...\n";

    constexpr uint64_t guestMemorySize = 0x20000000ULL;
    constexpr uint64_t pageSize = 0x1000ULL;
    // The 512 MiB layout is dynamic and may already have been configured by
    // an earlier EFI handoff test in this process.
    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t unsupportedCode = handoffBase + 0xf00ULL;
    constexpr uint64_t allocatePagesSlot = handoffBase + 0x828ULL;
    constexpr uint64_t getMemoryMapCode = handoffBase + 0x1800ULL;
    constexpr uint64_t efiSuccess = 0ULL;
    constexpr uint64_t efiInvalidParameter = 0x8000000000000002ULL;
    constexpr uint64_t efiNotFound = 0x800000000000000eULL;

    SizedSparseMemory memory(guestMemorySize);
    uint8_t bundleBytes[16] = {};
    memory.Write(0xa210, bundleBytes, sizeof(bundleBytes));
    uint8_t syntheticStubBytes[16] = {1};
    memory.Write(unsupportedCode, syntheticStubBytes, sizeof(syntheticStubBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);

    auto callAllocatePages = [&](uint64_t type,
                                  uint64_t memoryType,
                                  uint64_t pages,
                                  uint64_t memoryPointer,
                                  uint64_t input) {
        if (memoryPointer < guestMemorySize &&
            memoryPointer <= guestMemorySize - sizeof(uint64_t)) {
            memory.write<uint64_t>(memoryPointer, input);
        }
        plugin.getCPUState().SetIP(0xa210);
        plugin.getCPUState().SetCFM(2);
        plugin.getCPUState().SetBR(6, unsupportedCode);
        plugin.getCPUState().SetGR(32, type);
        plugin.getCPUState().SetGR(33, memoryType);
        plugin.getCPUState().SetGR(34, pages);
        plugin.getCPUState().SetGR(35, memoryPointer);
        plugin.getCPUState().SetGR(37, allocatePagesSlot);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        const ISAExecutionResult result = plugin.step(memory);
        assert(result == ISAExecutionResult::CONTINUE);
        return plugin.getCPUState().GetGR(8);
    };

    auto getMemoryMap = [&]() {
        constexpr uint64_t sizeAddress = 0x5100;
        constexpr uint64_t mapAddress = 0x6000;
        constexpr uint64_t keyAddress = 0x5180;
        constexpr uint64_t descriptorSizeAddress = 0x5188;
        constexpr uint64_t descriptorVersionAddress = 0x5190;
        memory.write<uint64_t>(sizeAddress, 0x2000ULL);
        plugin.getCPUState().SetIP(0xa210);
        plugin.getCPUState().SetCFM(2);
        plugin.getCPUState().SetBR(6, getMemoryMapCode);
        plugin.getCPUState().SetGR(32, sizeAddress);
        plugin.getCPUState().SetGR(33, mapAddress);
        plugin.getCPUState().SetGR(34, keyAddress);
        plugin.getCPUState().SetGR(35, descriptorSizeAddress);
        plugin.getCPUState().SetGR(36, descriptorVersionAddress);
        plugin.getCPUState().SetGR(37, 0);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);
        const ISAExecutionResult result = plugin.step(memory);
        assert(result == ISAExecutionResult::CONTINUE);
        assert(plugin.getCPUState().GetGR(8) == efiSuccess);
        return std::array<uint64_t, 3>{
            memory.read<uint64_t>(keyAddress),
            memory.read<uint64_t>(descriptorSizeAddress),
            memory.read<uint64_t>(sizeAddress)
        };
    };

    auto assertNoReservedOverlap = [&](uint64_t base, uint64_t pages) {
        const uint64_t end = base + pages * pageSize;
        assert((base & (pageSize - 1ULL)) == 0);
        assert(end > base && end <= guestMemorySize);
        assert(end <= handoffBase || base >= 0x20000000ULL);
        assert(end <= 0x1ffb0000ULL || base >= 0x1fff0000ULL);
    };

    auto expectAllocationStatus = [&](uint64_t type,
                                      uint64_t memoryType,
                                      uint64_t pages,
                                      uint64_t memoryPointer,
                                      uint64_t input,
                                      uint64_t expectedStatus) {
        const uint64_t status = callAllocatePages(type, memoryType, pages,
                                                  memoryPointer, input);
        assert(status == expectedStatus);
        return status;
    };

    uint64_t anyOutput = 0;
    expectAllocationStatus(0, 2, 3, 0x5000, 0, efiSuccess);
    anyOutput = memory.read<uint64_t>(0x5000);
    assertNoReservedOverlap(anyOutput, 3);

    const auto firstMap = getMemoryMap();
    assert(firstMap[0] == 2);
    assert(firstMap[1] == 40);
    assert(firstMap[2] >= 40);

    bool sawLoaderDataAllocation = false;
    for (uint64_t offset = 0; offset < firstMap[2]; offset += firstMap[1]) {
        const uint64_t descriptor = 0x6000 + offset;
        const uint32_t type = memory.read<uint32_t>(descriptor);
        const uint64_t start = memory.read<uint64_t>(descriptor + 8);
        const uint64_t pages = memory.read<uint64_t>(descriptor + 24);
        if (type == 2 && start == anyOutput && pages == 3) {
            sawLoaderDataAllocation = true;
        }
    }
    assert(sawLoaderDataAllocation);

    uint64_t secondOutput = 0;
    expectAllocationStatus(0, 2, 2, 0x5010, 0, efiSuccess);
    secondOutput = memory.read<uint64_t>(0x5010);
    assertNoReservedOverlap(secondOutput, 2);
    assert(secondOutput + 2 * pageSize <= anyOutput ||
           anyOutput + 3 * pageSize <= secondOutput);
    const uint64_t keyAfterSecond = getMemoryMap()[0];
    assert(keyAfterSecond > firstMap[0]);

    uint64_t maxOutput = 0;
    constexpr uint64_t maxAddress = 0x01f1000fULL;
    expectAllocationStatus(1, 2, 6, 0x5020, maxAddress, efiSuccess);
    maxOutput = memory.read<uint64_t>(0x5020);
    assertNoReservedOverlap(maxOutput, 6);
    assert(maxOutput + 6 * pageSize - 1 <= maxAddress);

    constexpr uint64_t exactAddress = 0x02000000ULL;
    expectAllocationStatus(2, 4, 2, 0x5030, exactAddress, efiSuccess);
    assert(memory.read<uint64_t>(0x5030) == exactAddress);
    assertNoReservedOverlap(exactAddress, 2);

    // An exact one-page fit at the first conventional page also exercises
    // the lower boundary without touching low firmware memory.
    expectAllocationStatus(1, 2, 1, 0x5040, 0x100fffULL, efiSuccess);
    assert(memory.read<uint64_t>(0x5040) == 0x100000ULL);

    const uint64_t keyBeforeFailures = getMemoryMap()[0];
    expectAllocationStatus(0, 2, 1, guestMemorySize, 0, efiInvalidParameter);
    const auto mapAfterInvalidPointer = getMemoryMap();
    assert(mapAfterInvalidPointer[0] == keyBeforeFailures);
    expectAllocationStatus(3, 2, 1, 0x5050, 0, efiInvalidParameter);
    expectAllocationStatus(0, 7, 1, 0x5060, 0, efiInvalidParameter);
    expectAllocationStatus(0, 2, 0, 0x5070, 0, efiNotFound);
    expectAllocationStatus(2, 2, 1, 0x5080, 0x1fe00000ULL, efiNotFound);
    expectAllocationStatus(1, 2, 1, 0x5090, 0xfffULL, efiNotFound);

    std::cout << "  ? AllocateAny/Max/Address split one shared EFI map, update MapKey, "
                 "reject invalid pointers/constraints, and preserve reserved ranges\n";
}

void testIA64PluginTplPairSemantics() {
    std::cout << "Testing IA-64 plugin BootServices TPL pair semantics...\n";

    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t unsupportedCode = handoffBase + kEfiUnsupportedStubCodeOffset;
    constexpr uint64_t raiseTplSlot = handoffBase + 0x818ULL;
    constexpr uint64_t restoreTplSlot = handoffBase + 0x820ULL;

    SizedSparseMemory memory(0x20000000ULL);
    uint8_t bundleBytes[16] = {};
    uint8_t syntheticStubBytes[16] = {1};
    memory.Write(0xa210, bundleBytes, sizeof(bundleBytes));
    memory.Write(unsupportedCode, syntheticStubBytes, sizeof(syntheticStubBytes));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetCFM(2);
    auto callTplService = [&](uint64_t fieldAddress, uint64_t argument) {
        plugin.getCPUState().SetIP(0xa210);
        plugin.getCPUState().SetBR(6, unsupportedCode);
        plugin.getCPUState().SetGR(32, argument);
        plugin.getCPUState().SetGR(37, fieldAddress);
        return plugin.step(memory);
    };

    assert(callTplService(raiseTplSlot, 8) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 4);
    assert(callTplService(raiseTplSlot, 16) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 8);

    const uint64_t canaryR8 = 0x1122334455667788ULL;
    const uint64_t canaryR9 = 0x8877665544332211ULL;
    const uint64_t canaryR10 = 0x0123456789abcdefULL;
    const uint64_t canaryPfs = plugin.getCPUState().GetPFS();
    const uint64_t canaryPsr = plugin.getCPUState().GetPSR();
    plugin.getCPUState().SetGR(8, canaryR8);
    plugin.getCPUState().SetGR(9, canaryR9);
    plugin.getCPUState().SetGR(10, canaryR10);
    for (size_t branch = 1; branch < 8; ++branch) {
        plugin.getCPUState().SetBR(branch, 0x70000000ULL + branch);
    }

    assert(callTplService(restoreTplSlot, 8) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == canaryR8);
    assert(plugin.getCPUState().GetGR(9) == canaryR9);
    assert(plugin.getCPUState().GetGR(10) == canaryR10);
    assert(plugin.getCPUState().GetPFS() == canaryPfs);
    assert(plugin.getCPUState().GetPSR() == canaryPsr);
    for (size_t branch = 1; branch < 8; ++branch) {
        if (branch != 6) {
            assert(plugin.getCPUState().GetBR(branch) == 0x70000000ULL + branch);
        }
    }

    // The next raise proves RestoreTPL set the current TPL back to 8.
    assert(callTplService(raiseTplSlot, 16) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 8);
    plugin.getCPUState().SetGR(8, canaryR8);
    assert(callTplService(restoreTplSlot, 4) == ISAExecutionResult::CONTINUE);

    // The final raise proves the complete nested sequence 4 -> 8 -> 16 -> 8 -> 4.
    assert(plugin.getCPUState().GetGR(8) == canaryR8);
    assert(callTplService(raiseTplSlot, 8) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == 4);

    std::cout << "  ? RaiseTPL/RestoreTPL preserve VOID return registers, isolate unrelated state, "
                 "and implement 4 -> 8 -> 16 -> 8 -> 4\n";
}

void testIA64PluginTplDispatchUsesLoadedField() {
    std::cout << "Testing IA-64 plugin TPL dispatch from a loaded Boot Services field...\n";

    constexpr uint64_t handoffBase = 0x1fdb0000ULL;
    constexpr uint64_t bootServicesBase = handoffBase + 0x800ULL;
    constexpr uint64_t restoreTplField = bootServicesBase + 0x20ULL;
    constexpr uint64_t unsupportedCode = handoffBase + kEfiUnsupportedStubCodeOffset;
    constexpr uint64_t unsupportedDescriptor = handoffBase + kEfiUnsupportedStubDescOffset;
    constexpr uint64_t canaryR8 = 0x1122334455667788ULL;

    SizedSparseMemory memory(0x20000000ULL);
    uint8_t bundleBytes[16] = {};
    uint8_t syntheticStubBytes[16] = {1};
    memory.Write(0x5000, bundleBytes, sizeof(bundleBytes));
    memory.Write(0x5010, bundleBytes, sizeof(bundleBytes));
    memory.Write(unsupportedCode, syntheticStubBytes, sizeof(syntheticStubBytes));

    const uint64_t descriptor = unsupportedDescriptor;
    memory.Write(restoreTplField, reinterpret_cast<const uint8_t*>(&descriptor), sizeof(descriptor));
    const uint64_t descriptorCode = unsupportedCode;
    const uint64_t descriptorGp = 0x238000ULL;
    memory.Write(unsupportedDescriptor, reinterpret_cast<const uint8_t*>(&descriptorCode), sizeof(descriptorCode));
    memory.Write(unsupportedDescriptor + 8,
                 reinterpret_cast<const uint8_t*>(&descriptorGp), sizeof(descriptorGp));

    FakeEfiFieldLoadCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetCFM(2);
    plugin.getCPUState().SetGR(40, restoreTplField);
    plugin.getCPUState().SetIP(0x5000);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(14) == unsupportedDescriptor);

    plugin.getCPUState().SetIP(0x5010);
    plugin.getCPUState().SetBR(6, unsupportedCode);
    plugin.getCPUState().SetGR(32, 4);
    plugin.getCPUState().SetGR(37, 0x1234ULL);
    plugin.getCPUState().SetGR(8, canaryR8);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetGR(8) == canaryR8);

    std::cout << "  ? RestoreTPL dispatch follows the loaded EFI_BOOT_SERVICES+0x20 field, "
                 "not an IP or argument-register guess, and preserves VOID r8\n";
}

void testIA64PluginSetMemFillsExactRange() {
    std::cout << "Testing IA-64 plugin SetMem firmware stub...\n";

    Memory memory(0x10000);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x3e40, bundleBytes, sizeof(bundleBytes));
    uint8_t seed[16];
    std::memset(seed, 0x3c, sizeof(seed));
    memory.Write(0x5000, seed, sizeof(seed));

    FakeIndirectCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    const uint64_t setMemCode = 0x1fe01a00ULL;
    const uint64_t returnSentinel = 0x1122334455667788ULL;

    plugin.getCPUState().SetIP(0x3e40);
    plugin.getCPUState().SetCFM(2);
    plugin.getCPUState().SetBR(6, setMemCode);
    plugin.getCPUState().SetGR(32, 0x5004);
    plugin.getCPUState().SetGR(33, 7);
    plugin.getCPUState().SetGR(34, 0xa5);
    plugin.getCPUState().SetGR(8, returnSentinel);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

    uint8_t bytes[16] = {};
    memory.Read(0x5000, bytes, sizeof(bytes));
    assert(bytes[0] == 0x3c && bytes[1] == 0x3c && bytes[2] == 0x3c && bytes[3] == 0x3c);
    for (size_t i = 4; i < 11; ++i) {
        assert(bytes[i] == 0xa5);
    }
    assert(bytes[11] == 0x3c && bytes[12] == 0x3c && bytes[13] == 0x3c);
    assert(plugin.getCPUState().GetIP() == 0x3e50);
    assert(plugin.getCPUState().GetBR(0) == 0x3e50);
    assert(plugin.getCPUState().GetGR(8) == returnSentinel);

    plugin.getCPUState().SetIP(0x3e40);
    plugin.getCPUState().SetBR(6, setMemCode);
    plugin.getCPUState().SetGR(32, 0xffff00000000ULL);
    plugin.getCPUState().SetGR(33, 0);
    plugin.getCPUState().SetGR(34, 0);
    plugin.getCPUState().SetGR(8, returnSentinel);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    memory.Read(0x5000, bytes, sizeof(bytes));
    assert(bytes[4] == 0xa5 && bytes[10] == 0xa5);
    assert(plugin.getCPUState().GetGR(8) == returnSentinel);

    plugin.getCPUState().SetIP(0x3e40);
    plugin.getCPUState().SetBR(6, setMemCode);
    plugin.getCPUState().SetGR(32, 0x5004);
    plugin.getCPUState().SetGR(33, 7);
    plugin.getCPUState().SetGR(34, 0);
    plugin.getCPUState().SetGR(8, returnSentinel);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    memory.Read(0x5000, bytes, sizeof(bytes));
    assert(bytes[0] == 0x3c && bytes[1] == 0x3c && bytes[2] == 0x3c && bytes[3] == 0x3c);
    for (size_t i = 4; i < 11; ++i) {
        assert(bytes[i] == 0);
    }
    assert(bytes[11] == 0x3c && bytes[12] == 0x3c && bytes[13] == 0x3c);
    assert(plugin.getCPUState().GetGR(8) == returnSentinel);

    memory.Write(0xfffb, seed, 5);
    plugin.getCPUState().SetIP(0x3e40);
    plugin.getCPUState().SetBR(6, setMemCode);
    plugin.getCPUState().SetGR(32, 0xfffc);
    plugin.getCPUState().SetGR(33, 4);
    plugin.getCPUState().SetGR(34, 0x5a);
    plugin.getCPUState().SetGR(8, returnSentinel);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(memory.read<uint8_t>(0xfffb) == 0x3c);
    assert(memory.read<uint8_t>(0xfffc) == 0x5a);
    assert(memory.read<uint8_t>(0xffff) == 0x5a);
    assert(plugin.getCPUState().GetGR(8) == returnSentinel);

    plugin.getCPUState().SetIP(0x3e40);
    plugin.getCPUState().SetBR(6, setMemCode);
    plugin.getCPUState().SetGR(32, 0xfffe);
    plugin.getCPUState().SetGR(33, 4);
    plugin.getCPUState().SetGR(34, 0x7e);
    plugin.getCPUState().SetGR(8, returnSentinel);
    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(memory.read<uint8_t>(0xfffc) == 0x5a);
    assert(memory.read<uint8_t>(0xffff) == 0x5a);
    assert(plugin.getCPUState().GetGR(8) == returnSentinel);

    std::cout << "  ? SetMem fills exactly, preserves r8 for VOID, handles zero-size, boundary, and invalid ranges\n";
}

void testIA64PluginGetVariableBootVariables() {
    std::cout << "Testing IA-64 plugin GetVariable firmware stub...\n";

    uint8_t bundleBytes[16] = {};
    const uint8_t globalVariableGuid[16] = {
        0x61, 0xDF, 0xE4, 0x8B, 0xCA, 0x93, 0xD2, 0x11,
        0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C
    };
    const uint16_t unknownName[] = { 'N', 'o', 'S', 'u', 'c', 'h', 0 };
    const uint16_t bootCurrentName[] = { 'B', 'o', 'o', 't', 'C', 'u', 'r', 'r', 'e', 'n', 't', 0 };
    const uint16_t boot0000Name[] = { 'B', 'o', 'o', 't', '0', '0', '0', '0', 0 };
    const uint16_t platformLangName[] = { 'P', 'l', 'a', 't', 'f', 'o', 'r', 'm', 'L', 'a', 'n', 'g', 0 };
    const uint16_t oneCharLanguageProbeName[] = { 'P', 0 };

    {
        SparseMemory memory;
        memory.Write(0x2ee50, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x6000, reinterpret_cast<const uint8_t*>(unknownName), sizeof(unknownName));
        memory.Write(0x7000, globalVariableGuid, sizeof(globalVariableGuid));

        FakeIndirectCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x2ee50);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fe00d80ULL);
        plugin.getCPUState().SetGR(32, 0x6000);
        plugin.getCPUState().SetGR(33, 0x7000);
        plugin.getCPUState().SetGR(34, 0x9000);
        plugin.getCPUState().SetGR(35, 0x8000);
        plugin.getCPUState().SetGR(36, 0xA000);
        plugin.getCPUState().SetGR(8, 0);

        uint64_t size = 0x1234;
        uint32_t attributes = 0xCAFEBABE;
        memory.Write(0x8000, reinterpret_cast<const uint8_t*>(&size), sizeof(size));
        memory.Write(0x9000, reinterpret_cast<const uint8_t*>(&attributes), sizeof(attributes));

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        memory.Read(0x8000, reinterpret_cast<uint8_t*>(&size), sizeof(size));
        memory.Read(0x9000, reinterpret_cast<uint8_t*>(&attributes), sizeof(attributes));
        assert(plugin.getCPUState().GetIP() == 0x2ee60);
        assert(plugin.getCPUState().GetBR(0) == 0x2ee60);
        assert(plugin.getCPUState().GetGR(8) == 0x800000000000000eULL);
        assert(size == 0x1234);
        assert(attributes == 0xCAFEBABE);
    }

    {
        SparseMemory memory;
        memory.Write(0x2ee50, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x6000, reinterpret_cast<const uint8_t*>(bootCurrentName), sizeof(bootCurrentName));
        memory.Write(0x7000, globalVariableGuid, sizeof(globalVariableGuid));

        FakeIndirectCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x2ee50);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fe00d80ULL);
        plugin.getCPUState().SetGR(32, 0x6000);
        plugin.getCPUState().SetGR(33, 0x7000);
        plugin.getCPUState().SetGR(34, 0x9000);
        plugin.getCPUState().SetGR(35, 0x8000);
        plugin.getCPUState().SetGR(36, 0xA000);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

        uint64_t size = 2;
        memory.Write(0x8000, reinterpret_cast<const uint8_t*>(&size), sizeof(size));

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        uint16_t bootCurrent = 0xffff;
        uint32_t attributes = 0;
        memory.Read(0x8000, reinterpret_cast<uint8_t*>(&size), sizeof(size));
        memory.Read(0x9000, reinterpret_cast<uint8_t*>(&attributes), sizeof(attributes));
        memory.Read(0xA000, reinterpret_cast<uint8_t*>(&bootCurrent), sizeof(bootCurrent));
        assert(plugin.getCPUState().GetGR(8) == 0);
        assert(size == 2);
        assert(attributes == 0x7U);
        assert(bootCurrent == 0);
    }

    {
        SparseMemory memory;
        memory.Write(0x2ee50, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x6000, reinterpret_cast<const uint8_t*>(boot0000Name), sizeof(boot0000Name));
        memory.Write(0x7000, globalVariableGuid, sizeof(globalVariableGuid));

        FakeIndirectCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x2ee50);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fe00d80ULL);
        plugin.getCPUState().SetGR(32, 0x6000);
        plugin.getCPUState().SetGR(33, 0x7000);
        plugin.getCPUState().SetGR(34, 0);
        plugin.getCPUState().SetGR(35, 0x8000);
        plugin.getCPUState().SetGR(36, 0);
        plugin.getCPUState().SetGR(8, 0);

        uint64_t size = 0;
        memory.Write(0x8000, reinterpret_cast<const uint8_t*>(&size), sizeof(size));

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        memory.Read(0x8000, reinterpret_cast<uint8_t*>(&size), sizeof(size));
        assert(plugin.getCPUState().GetGR(8) == 0x8000000000000005ULL);
        assert(size > 6);
    }

    {
        SparseMemory memory;
        memory.Write(0x2ee50, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x6000, reinterpret_cast<const uint8_t*>(platformLangName), sizeof(platformLangName));
        memory.Write(0x7000, globalVariableGuid, sizeof(globalVariableGuid));

        FakeIndirectCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x2ee50);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fe00d80ULL);
        plugin.getCPUState().SetGR(32, 0x6000);
        plugin.getCPUState().SetGR(33, 0x7000);
        plugin.getCPUState().SetGR(34, 0x9000);
        plugin.getCPUState().SetGR(35, 0x8000);
        plugin.getCPUState().SetGR(36, 0xA000);
        plugin.getCPUState().SetGR(8, 0xffffffffffffffffULL);

        uint64_t size = 6;
        memory.Write(0x8000, reinterpret_cast<const uint8_t*>(&size), sizeof(size));

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        char lang[6] = {};
        uint32_t attributes = 0;
        memory.Read(0x8000, reinterpret_cast<uint8_t*>(&size), sizeof(size));
        memory.Read(0x9000, reinterpret_cast<uint8_t*>(&attributes), sizeof(attributes));
        memory.Read(0xA000, reinterpret_cast<uint8_t*>(lang), sizeof(lang));
        assert(plugin.getCPUState().GetGR(8) == 0);
        assert(size == 6);
        assert(attributes == 0x7U);
        assert(std::strcmp(lang, "en-US") == 0);
    }

    {
        SparseMemory memory;
        memory.Write(0x1b00, bundleBytes, sizeof(bundleBytes));
        memory.Write(0x6000, reinterpret_cast<const uint8_t*>(oneCharLanguageProbeName), sizeof(oneCharLanguageProbeName));
        memory.Write(0x7000, globalVariableGuid, sizeof(globalVariableGuid));

        FakeIndirectCallDecoder decoder;
        IA64ISAPlugin plugin(decoder);
        plugin.getCPUState().SetIP(0x1b00);
        plugin.getCPUState().SetCFM(5);
        plugin.getCPUState().SetBR(6, 0x1fe00d80ULL);
        plugin.getCPUState().SetGR(32, 0x6000);
        plugin.getCPUState().SetGR(33, 0x7000);
        plugin.getCPUState().SetGR(34, 0);
        plugin.getCPUState().SetGR(35, 0x8000);
        plugin.getCPUState().SetGR(36, 0xA000);
        plugin.getCPUState().SetGR(8, 0);

        uint64_t size = 1;
        memory.Write(0x8000, reinterpret_cast<const uint8_t*>(&size), sizeof(size));

        assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);

        memory.Read(0x8000, reinterpret_cast<uint8_t*>(&size), sizeof(size));
        assert(plugin.getCPUState().GetGR(8) == 0x8000000000000005ULL);
        assert(size == 6);
    }

    std::cout << "  ? GetVariable handles unknown variables, boot variables, and language probes\n";
}

void testIA64PluginTopLevelReturnHalts() {
    std::cout << "Testing IA-64 plugin top-level EFI return handling...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1070, bundleBytes, sizeof(bundleBytes));

    FakeTopLevelReturnDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1070);
    plugin.getCPUState().SetBR(0, 0);

    assert(plugin.step(memory) == ISAExecutionResult::HALT);

    std::cout << "  ? br.ret b0 with zero return address halts cleanly\n";
}

void testIA64PluginOutOfBoundsLoadPreservesFaultingState() {
    std::cout << "Testing IA-64 plugin out-of-bounds load fault state...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1000, bundleBytes, sizeof(bundleBytes));

    FakeOutOfBoundsLoadDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1000);
    plugin.getCPUState().SetGR(8, 0xffff00000004ULL);
    plugin.getCPUState().SetGR(14, 0xdeadbeefcafebabeULL);

    assert(plugin.step(memory) == ISAExecutionResult::EXCEPTION);
    assert(plugin.getCPUState().GetGR(14) == 0xdeadbeefcafebabeULL);
    assert(plugin.getCPUState().GetGR(8) == 0xffff00000004ULL);
    assert(plugin.getCPUState().GetIP() == 0x1000);

    std::cout << "  ? failed ld8 reports an exception without committing destination, post-increment, or IP\n";
}

void testIA64PluginOutOfBoundsProbePreservesFaultingState() {
    std::cout << "Testing IA-64 plugin out-of-bounds probe load fault state...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x2000, bundleBytes, sizeof(bundleBytes));

    FakeOutOfBoundsProbeLoadDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x2000);
    plugin.getCPUState().SetGR(14, 0x685421cd4c01b829ULL);
    plugin.getCPUState().SetGR(15, 0xdeadbeefULL);

    assert(plugin.step(memory) == ISAExecutionResult::EXCEPTION);
    assert(plugin.getCPUState().GetGR(15) == 0xdeadbeefULL);
    assert(plugin.getCPUState().GetGR(14) == 0x685421cd4c01b829ULL);
    assert(plugin.getCPUState().GetIP() == 0x2000);

    std::cout << "  ? failed probe load reports an exception without changing the base, destination, or IP\n";
}

void testIA64PluginIndirectSelfCallExecution() {
    std::cout << "Testing IA-64 plugin indirect self-call execution...\n";

    Memory memory(64 * 1024);
    uint8_t bundleBytes[16] = {};
    memory.Write(0x1a50, bundleBytes, sizeof(bundleBytes));

    FakeIndirectSelfCallDecoder decoder;
    IA64ISAPlugin plugin(decoder);
    plugin.getCPUState().SetIP(0x1a50);
    plugin.getCPUState().SetBR(0, 0x2400);

    assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
    assert(plugin.getCPUState().GetIP() == 0x2400);
    assert(plugin.getCPUState().GetBR(0) == 0x1a60);

    std::cout << "  ? plugin br.call b0 = b0 branches through old b0 and links return\n";
}

void testIA64CPUWrapperDelegatesToPluginState() {
    std::cout << "Testing IA-64 CPU wrapper delegates state to plugin...\n";

    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    auto plugin = createIA64ISA(decoder);
    CPU cpu(memory, *plugin);

    cpu.setIP(0x1234);
    cpu.writeGR(1, 0x238000);
    cpu.writeGR(32, 0x1);
    cpu.writeGR(33, 0x200000);

    assert(cpu.isUsingISAPlugin());
    assert(plugin->getPC() == 0x1234);

    auto& ia64State = dynamic_cast<IA64ISAState&>(plugin->getState());
    assert(ia64State.getCPUState().GetIP() == 0x1234);
    assert(ia64State.getCPUState().GetGR(1) == 0x238000);
    assert(ia64State.getCPUState().GetGR(32) == 0x1);
    assert(ia64State.getCPUState().GetGR(33) == 0x200000);
    assert(cpu.getState().GetGR(33) == 0x200000);

    std::cout << "  ? CPU wrapper register/IP access reaches plugin state\n";
}

void testIA64MemoryPostIncrement() {
    std::cout << "Testing IA-64 memory post-increment execution...\n";

    Memory memory(64 * 1024);
    CPUState cpu;

    cpu.SetGR(15, 0x100);
    cpu.SetGR(19, 0x1122334455667788ULL);

    InstructionEx store(InstructionType::ST4, UnitType::M_UNIT);
    store.SetOperands(15, 19, 0);
    store.SetImmediate(4);
    store.Execute(cpu, memory);

    uint32_t stored = 0;
    memory.Read(0x100, reinterpret_cast<uint8_t*>(&stored), sizeof(stored));
    assert(stored == 0x55667788U);
    assert(cpu.GetGR(15) == 0x104);

    const uint64_t loadValue = 0xaabbccddeeff0011ULL;
    memory.Write(0x200, reinterpret_cast<const uint8_t*>(&loadValue), sizeof(loadValue));
    cpu.SetGR(14, 0x200);

    InstructionEx load(InstructionType::LD8, UnitType::M_UNIT);
    load.SetOperands(8, 14, 0);
    load.SetImmediate(8);
    load.Execute(cpu, memory);

    assert(cpu.GetGR(8) == loadValue);
    assert(cpu.GetGR(14) == 0x208);

    std::cout << "  ? ld/st immediate forms update the base register after access\n";
}

void testIA64MUnitBootLoadStoreDecode() {
    std::cout << "Testing IA-64 M-unit boot load/store decode...\n";

    InstructionDecoder decoder;

    const uint8_t bundleBytes[16] = {
        0x09, 0x98, 0x10, 0x1e, 0x10, 0x14, 0x20, 0x21,
        0x38, 0x20, 0x28, 0x00, 0x00, 0x00, 0x04, 0x00
    };

    Bundle bundle = decoder.DecodeBundleAt(bundleBytes, 0x34aa0);
    assert(bundle.instructions.size() >= 2);

    const InstructionEx& load0 = bundle.instructions[0];
    assert(load0.GetType() == InstructionType::LD4);
    assert(load0.GetDst() == 19);
    assert(load0.GetSrc1() == 15);
    assert(load0.HasImmediate());
    assert(static_cast<int64_t>(load0.GetImmediate()) == 4);
    assert(load0.GetDisassembly() == "ld4 r19 = [r15], 4");

    const InstructionEx& load1 = bundle.instructions[1];
    assert(load1.GetType() == InstructionType::LD4);
    assert(load1.GetDst() == 18);
    assert(load1.GetSrc1() == 14);
    assert(load1.HasImmediate());
    assert(static_cast<int64_t>(load1.GetImmediate()) == 4);
    assert(load1.GetDisassembly() == "ld4 r18 = [r14], 4");

    Memory memory(64 * 1024);
    CPUState cpu;
    const uint32_t value0 = 0x11223344U;
    const uint32_t value1 = 0xaabbccddU;
    memory.Write(0x100, reinterpret_cast<const uint8_t*>(&value0), sizeof(value0));
    memory.Write(0x200, reinterpret_cast<const uint8_t*>(&value1), sizeof(value1));
    cpu.SetGR(15, 0x100);
    cpu.SetGR(14, 0x200);

    load0.Execute(cpu, memory);
    load1.Execute(cpu, memory);
    assert(cpu.GetGR(19) == value0);
    assert(cpu.GetGR(18) == value1);
    assert(cpu.GetGR(15) == 0x104);
    assert(cpu.GetGR(14) == 0x204);

    InstructionEx store = decoder.DecodeSlot(0x8cc0942000ULL, UnitType::M_UNIT, 0x1930);
    assert(store.GetType() == InstructionType::ST8);
    assert(store.GetDst() == 9);
    assert(store.GetSrc1() == 33);
    assert(!store.HasImmediate());
    assert(store.GetDisassembly() == "st8 [r9] = r33");

    InstructionEx normalLoad = decoder.DecodeSlot(0x8080f00200ULL, UnitType::M_UNIT, 0x34ab0);
    assert(normalLoad.GetType() == InstructionType::LD4);
    assert(normalLoad.GetDst() == 8);
    assert(normalLoad.GetSrc1() == 15);
    assert(!normalLoad.HasImmediate());
    assert(normalLoad.GetDisassembly() == "ld4 r8 = [r15]");

    std::cout << "  ? boot M-unit rows distinguish normal stores, normal loads, and immediate-update loads\n";
}

void testIA64IUnitExtendDecode() {
    std::cout << "Testing IA-64 I-unit extend decode...\n";

    InstructionDecoder decoder;

    const uint64_t sxt4Bits = 0xb0800200ULL;
    InstructionEx sxt4 = decoder.DecodeSlot(sxt4Bits, UnitType::I_UNIT, 0x34b10);
    assert(sxt4.GetType() == InstructionType::SXT4);
    assert(sxt4.GetDisassembly().rfind("sxt4 ", 0) == 0);

    const uint64_t zxt4Bits = (sxt4Bits & ~(0x3FULL << 27)) | (0x12ULL << 27);
    InstructionEx zxt4 = decoder.DecodeSlot(zxt4Bits, UnitType::I_UNIT, 0x34b10);
    assert(zxt4.GetType() == InstructionType::ZXT4);
    assert(zxt4.GetDisassembly().rfind("zxt4 ", 0) == 0);

    std::cout << "  ? extend opcodes decode as SXT4 and ZXT4 instead of UNKNOWN\n";
}

// Test state dump
void testStateDump() {
    std::cout << "Testing state dump...\n";
    
    InstructionDecoder decoder;
    auto ia64 = createIA64ISA(decoder);
    
    ia64->reset();
    auto& state = dynamic_cast<IA64ISAState&>(ia64->getState());
    state.getCPUState().SetGR(1, 0x1234);
    state.getCPUState().SetIP(0x5678);
    
    std::string dump = ia64->dumpState();
    assert(dump.find("0x5678") != std::string::npos);  // Should contain IP
    
    std::cout << "  ? State dump:\n";
    std::cout << dump << "\n";
}

// Test multiple ISAs with shared memory
void testSharedMemory() {
    std::cout << "Testing shared memory across ISAs...\n";
    
    Memory memory(64 * 1024);
    InstructionDecoder decoder;
    
    auto ia64 = createIA64ISA(decoder);
    auto example = createExampleISA();
    
    // Write data using one ISA's memory reference
    const uint64_t testAddr = 0x1000;
    const uint64_t testValue = 0xDEADBEEFCAFEBABE;
    
    memory.write<uint64_t>(testAddr, testValue);
    
    // Both ISAs should see the same memory
    uint64_t readValue = memory.read<uint64_t>(testAddr);
    assert(readValue == testValue);
    
    std::cout << "  ? Memory is shared across ISAs\n";
    std::cout << "    Wrote: 0x" << std::hex << testValue << std::dec << "\n";
    std::cout << "    Read:  0x" << std::hex << readValue << std::dec << "\n";
}

void testIA64BreakMDecodeAndFaultDelivery() {
    auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };

    InstructionDecoder decoder;
    constexpr uint32_t immediate = 0x12A35U;
    const uint64_t rawBreakM =
        (static_cast<uint64_t>(immediate & 0xFFFFFU) << 6) |
        (static_cast<uint64_t>((immediate >> 20) & 1U) << 36);
    const InstructionEx decoded = decoder.DecodeInstruction(rawBreakM, UnitType::M_UNIT);
    require(decoded.GetType() == InstructionType::BREAK,
            "M37 break.m must decode as BREAK");
    require(decoded.HasImmediate() && decoded.GetImmediate() == immediate,
            "M37 break.m must preserve its dispersed 21-bit immediate");

    auto encodeBundle = [](uint8_t templateType, const std::array<uint64_t, 3>& slots) {
        std::array<uint8_t, 16> bundle{};
        auto setBits = [&bundle](size_t firstBit, uint64_t value, size_t bitCount) {
            for (size_t bit = 0; bit < bitCount; ++bit) {
                if (((value >> bit) & 1ULL) != 0) {
                    const size_t targetBit = firstBit + bit;
                    bundle[targetBit / 8] |= static_cast<uint8_t>(1U << (targetBit % 8));
                }
            }
        };
        setBits(0, templateType, 5);
        setBits(5, slots[0], 41);
        setBits(46, slots[1], 41);
        setBits(87, slots[2], 41);
        return bundle;
    };
    auto makeBreakM = [](uint32_t breakImmediate, uint8_t predicate = 0) {
        return (static_cast<uint64_t>(breakImmediate & 0xFFFFFU) << 6) |
               (static_cast<uint64_t>((breakImmediate >> 20) & 1U) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };
    auto makeBreakX = [](uint32_t breakImmediate, uint8_t predicate = 0) {
        return (static_cast<uint64_t>(breakImmediate & 0xFFFFFU) << 6) |
               (static_cast<uint64_t>((breakImmediate >> 20) & 1U) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };
    constexpr uint64_t nopM = 1ULL << 27; // M-unit x4=1 form, distinct from break.m
    constexpr uint64_t nopI = 0x08000000ULL;
    constexpr uint64_t kIipSentinel = 0xA000;
    constexpr uint64_t kIpsrSentinel = 0x1122334455667788ULL;
    constexpr uint64_t kIsrSentinel = 0x8877665544332211ULL;
    constexpr uint64_t kIimSentinel = 0x123456ULL;
    constexpr uint64_t kIfsSentinel = 0x25A5A5A5A5A5A5A5ULL; // IFS.v clear in the saved value.

    SparseMemory memory;
    IA64ISAPlugin plugin(decoder);
    plugin.setInterruptVectorBase(0x3000);
    IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
    CPUState& cpu = pluginState.getCPUState();
    const auto unqualifiedBundle = encodeBundle(
        0x09, {makeBreakM(0), nopM, nopI}); // MMI stop: break.m in slot 0
    memory.Write(0x1000, unqualifiedBundle.data(), unqualifiedBundle.size());
    cpu.SetIP(0x1000);
    cpu.SetPSR(IA64_PSR_IC);
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, (1ULL << 63) | 0x55ULL);

    const ISAExecutionResult faultResult = plugin.step(memory);
    require(faultResult == ISAExecutionResult::CONTINUE,
            "break.m fault delivery must resume execution at the IVT handler");
    require(cpu.GetIP() == 0x5C00,
            "break instruction fault must enter IVA + 0x2c00");
    require(cpu.GetCR(IA64_CR_IIP) == 0x1000,
            "break instruction fault must save the faulting bundle in IIP");
    require(cpu.GetCR(IA64_CR_IPSR) == IA64_PSR_IC,
            "break instruction fault must save the interrupted PSR and slot");
    require(cpu.GetCR(IA64_CR_ISR) == 0,
            "slot-zero break instruction fault must report ISR.ei zero");
    require(cpu.GetCR(IA64_CR_IIM) == 0,
            "break.m zero must write zero to IIM");
    require(cpu.GetPSR() == 0,
            "break instruction entry must clear IC, I, RI, and BN");
    require(cpu.GetCR(23) == 0x55ULL,
            "break instruction entry must clear only IFS.v");
    require(pluginState.currentSlot_ == 0 && !pluginState.bundleValid_,
            "break instruction entry must restart at slot zero of the handler");

    constexpr uint32_t nonzeroBreakImmediate = 0x12A35U;
    const auto slotOneBreakBundle = encodeBundle(
        0x09, {nopM, makeBreakM(nonzeroBreakImmediate), nopI});
    memory.Write(0x1100, slotOneBreakBundle.data(), slotOneBreakBundle.size());
    cpu.SetIP(0x1100);
    cpu.SetPSR(IA64_PSR_IC);
    pluginState.currentSlot_ = 0;
    pluginState.bundleValid_ = false;
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                pluginState.currentSlot_ == 1 && cpu.GetIP() == 0x1100,
            "M-unit nop must retire before the slot-one break.m");
    const ISAExecutionResult slotOneFaultResult = plugin.step(memory);
    require(slotOneFaultResult == ISAExecutionResult::CONTINUE && cpu.GetIP() == 0x5C00,
            "slot-one break.m must enter the break instruction vector");
    require(cpu.GetCR(IA64_CR_IIP) == 0x1100 &&
                ((cpu.GetCR(IA64_CR_IPSR) >> 41) & 0x3ULL) == 1,
            "slot-one break.m must save the faulting bundle and IPSR.ri");
    require(cpu.GetCR(IA64_CR_ISR) == (1ULL << 41),
            "slot-one break.m must report ISR.ei one");
    require(cpu.GetCR(IA64_CR_IIM) == nonzeroBreakImmediate,
            "nonzero break.m must write its immediate to IIM");

    const auto predicatedBundle = encodeBundle(
        0x09, {makeBreakM(0x321U, 1), nopM, nopI});
    memory.Write(0x1200, predicatedBundle.data(), predicatedBundle.size());
    cpu.SetIP(0x1200);
    cpu.SetPSR(IA64_PSR_IC);
    cpu.SetPR(1, false);
    pluginState.currentSlot_ = 0;
    pluginState.bundleValid_ = false;
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, kIfsSentinel);
    const ISAExecutionResult predicatedResult = plugin.step(memory);
    require(predicatedResult == ISAExecutionResult::CONTINUE && cpu.GetIP() == 0x1200,
            "predicated-off break.m must retire without entering the fault vector");
    require(pluginState.currentSlot_ == 1 && cpu.GetPSR() == IA64_PSR_IC,
            "predicated-off break.m must preserve PSR and advance one slot");
    require(cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                cpu.GetCR(IA64_CR_ISR) == kIsrSentinel &&
                cpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                cpu.GetCR(23) == kIfsSentinel,
            "predicated-off break.m must preserve interruption state");

    cpu.SetIP(0x1300);
    cpu.SetPSR(0);
    pluginState.currentSlot_ = 0;
    pluginState.bundleValid_ = false;
    memory.Write(0x1300, slotOneBreakBundle.data(), slotOneBreakBundle.size());
    constexpr uint64_t kIipaSentinel = 0xAABBCCDDEEFF0011ULL;
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(IA64_CR_IIPA, kIipaSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, kIfsSentinel);
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                pluginState.currentSlot_ == 1 && cpu.GetIP() == 0x1300,
            "the M-unit prefix must retire before a PSR.ic-clear break.m");
    const ISAExecutionResult collectionDisabledResult = plugin.step(memory);
    require(collectionDisabledResult == ISAExecutionResult::CONTINUE && cpu.GetIP() == 0x5C00,
            "break.m with PSR.ic clear must still enter the break instruction vector");
    require(pluginState.currentSlot_ == 0 && cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                cpu.GetCR(IA64_CR_IIPA) == kIipaSentinel &&
                cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                cpu.GetCR(IA64_CR_ISR) == ((1ULL << 41) | (1ULL << 39)) &&
                cpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                cpu.GetCR(23) == kIfsSentinel,
            "PSR.ic-clear break.m must preserve uncollected resources and set ISR.ni/ei");

    const InstructionEx decodedNopM = decoder.DecodeInstruction(nopM, UnitType::M_UNIT);
    require(decodedNopM.GetType() == InstructionType::NOP,
            "M-unit x4=1 nop.m must not be misclassified as break.m");
    const auto nopBundle = encodeBundle(0x09, {nopM, nopM, nopI});
    memory.Write(0x1400, nopBundle.data(), nopBundle.size());
    cpu.SetIP(0x1400);
    cpu.SetPSR(IA64_PSR_IC);
    pluginState.currentSlot_ = 0;
    pluginState.bundleValid_ = false;
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, kIfsSentinel);
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                pluginState.currentSlot_ == 1 && cpu.GetIP() == 0x1400 &&
                cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                cpu.GetCR(IA64_CR_ISR) == kIsrSentinel &&
                cpu.GetCR(IA64_CR_IIM) == kIimSentinel && cpu.GetCR(23) == kIfsSentinel,
            "nop.m must retire without entering the break vector or changing CR state");

    constexpr uint64_t authenticNopXBits = 0x08000000ULL;
    const InstructionEx decodedNopX = decoder.DecodeInstruction(authenticNopXBits, UnitType::X_UNIT);
    require(decodedNopX.GetType() == InstructionType::NOP,
            "X-unit x3=0/x6=1 encoding must decode as nop.x, not break.x");
    const auto nopXBundle = encodeBundle(0x04, {nopM, 0, authenticNopXBits});
    memory.Write(0x1500, nopXBundle.data(), nopXBundle.size());
    cpu.SetIP(0x1500);
    cpu.SetPSR(IA64_PSR_IC);
    pluginState.currentSlot_ = 0;
    pluginState.bundleValid_ = false;
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, kIfsSentinel);
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 1,
            "MLX M-unit slot must retire before the authentic nop.x encoding");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 2,
            "MLX L-unit slot must retire before the authentic nop.x encoding");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE && cpu.GetIP() == 0x1510 &&
                cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                cpu.GetCR(IA64_CR_ISR) == kIsrSentinel &&
                cpu.GetCR(IA64_CR_IIM) == kIimSentinel && cpu.GetCR(23) == kIfsSentinel,
            "authentic nop.x must retire without entering the break vector or changing CR state");

    constexpr uint32_t xBreakImmediate = 0x54321U;
    const uint64_t rawBreakX = makeBreakX(xBreakImmediate);
    const InstructionEx decodedX = decoder.DecodeInstruction(rawBreakX, UnitType::X_UNIT);
    require(decodedX.GetType() == InstructionType::BREAK &&
                decodedX.HasImmediate() && decodedX.GetImmediate() == xBreakImmediate,
            "X-unit break must decode as BREAK and preserve its immediate");
    const auto xBreakBundle = encodeBundle(0x04, {nopM, 0, rawBreakX}); // MLX: break.x in slot 2
    memory.Write(0x1600, xBreakBundle.data(), xBreakBundle.size());
    const Bundle decodedXBundle = decoder.DecodeBundleAt(xBreakBundle.data(), 0x1600);
    require(decodedXBundle.instructions.size() == 3 &&
                decodedXBundle.instructions[2].GetUnit() == UnitType::X_UNIT &&
                decodedXBundle.instructions[2].GetType() == InstructionType::BREAK,
            "MLX slot 2 must retain the X-unit break identity");
    cpu.SetIP(0x1600);
    cpu.SetPSR(IA64_PSR_IC);
    pluginState.currentSlot_ = 0;
    pluginState.bundleValid_ = false;
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, kIfsSentinel);
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 1,
            "MLX slot 0 must retire before the X-unit break");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 2,
            "MLX slot 1 must retire before the X-unit break");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE && cpu.GetIP() == 0x5C00,
            "X-unit break.x must enter the architectural break vector");
    require(cpu.GetCR(IA64_CR_IIP) == 0x1600 &&
                ((cpu.GetCR(IA64_CR_IPSR) >> 41) & 0x3ULL) == 2 &&
                cpu.GetCR(IA64_CR_ISR) == (2ULL << 41) &&
                cpu.GetCR(IA64_CR_IIM) == xBreakImmediate,
            "slot-two break.x must save IIP, ri, ei, and its immediate");
}

void testIA64BreakIDecodeAndFaultDelivery() {
    auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };

    InstructionDecoder decoder;
    auto makeBreakI = [](uint32_t immediate, uint8_t predicate = 0) {
        return (static_cast<uint64_t>(immediate & 0xFFFFFU) << 6) |
               (static_cast<uint64_t>((immediate >> 20) & 1U) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };
    auto encodeBundle = [](uint8_t templateType, const std::array<uint64_t, 3>& slots) {
        std::array<uint8_t, 16> bundle{};
        auto setBits = [&bundle](size_t firstBit, uint64_t value, size_t bitCount) {
            for (size_t bit = 0; bit < bitCount; ++bit) {
                if (((value >> bit) & 1ULL) != 0) {
                    const size_t targetBit = firstBit + bit;
                    bundle[targetBit / 8] |= static_cast<uint8_t>(1U << (targetBit % 8));
                }
            }
        };
        setBits(0, templateType, 5);
        setBits(5, slots[0], 41);
        setBits(46, slots[1], 41);
        setBits(87, slots[2], 41);
        return bundle;
    };

    for (const uint32_t immediate : {0U, 1U, 0x54321U, 0x100000U, 0x1FFFFFU}) {
        const InstructionEx decoded = decoder.DecodeInstruction(
            makeBreakI(immediate), UnitType::I_UNIT);
        require(decoded.GetType() == InstructionType::BREAK &&
                    decoded.GetUnit() == UnitType::I_UNIT &&
                    decoded.HasImmediate() && decoded.GetImmediate() == immediate,
                "I19 break.i must decode its complete dispersed imm21 as an I-unit BREAK");
    }
    const InstructionEx predicateDecode = decoder.DecodeInstruction(
        makeBreakI(0x100000U, 17U), UnitType::I_UNIT);
    require(predicateDecode.GetPredicate() == 17,
            "I19 break.i must retain its qualifying predicate field");

    constexpr uint64_t nopI = 0x08000000ULL;
    constexpr uint64_t hintI = 0x0C000000ULL;
    constexpr uint64_t neighboringX6 = 0x10000000ULL;
    constexpr uint64_t chkSI = 1ULL << 33;
    require(decoder.DecodeInstruction(nopI, UnitType::I_UNIT).GetType() ==
                InstructionType::NOP,
            "I18 nop.i must remain distinct from I19 break.i");
    require(decoder.DecodeInstruction(hintI, UnitType::I_UNIT).GetType() !=
                InstructionType::BREAK,
            "I18 hint.i must not be mistaken for I19 break.i");
    require(decoder.DecodeInstruction(chkSI, UnitType::I_UNIT).GetType() !=
                InstructionType::BREAK,
            "neighboring I-unit opcode extensions must not be mistaken for break.i");
    require(decoder.DecodeInstruction(neighboringX6, UnitType::I_UNIT).GetType() !=
                InstructionType::BREAK,
            "other I19-family x6 values must not be mistaken for break.i");

    // Keep fixture bundles in the synthetic EFI region so fetchBundle does
    // not reinterpret an instruction bundle as an IA-64 function descriptor.
    constexpr uint64_t breakIP = 0x1FE01000;
    constexpr uint64_t handlerIP = 0x1FE02000;
    constexpr uint64_t immediate = 0x100000;
    constexpr uint64_t kIipSentinel = 0xA000;
    constexpr uint64_t kIipaSentinel = 0xAABBCCDDEEFF0011ULL;
    constexpr uint64_t kIfaSentinel = 0xABCDEF0123456789ULL;
    constexpr uint64_t kItirSentinel = 0x123456789ABCDEF0ULL;
    constexpr uint64_t kIhaSentinel = 0x55AA55AA55AA55AAULL;
    constexpr uint64_t kIpsrSentinel = 0x1122334455667788ULL;
    constexpr uint64_t kIsrSentinel = 0x8877665544332211ULL;
    constexpr uint64_t kIimSentinel = 0x123456ULL;
    constexpr uint64_t kIfsSentinel = (1ULL << 63) | 0x55ULL;
    constexpr uint64_t kNopM = 1ULL << 27;
    constexpr uint64_t kRfi = 0x40000000ULL;
    constexpr uint64_t kRestartSlotMask = 3ULL << 41;

    SparseMemory memory;
    IA64ISAPlugin plugin(decoder);
    plugin.setInterruptVectorBase(handlerIP - IA64_BREAK_INSTRUCTION_VECTOR_OFFSET);
    IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
    CPUState& cpu = pluginState.getCPUState();
    const auto breakBundle = encodeBundle(
        0x00, {kNopM, nopI, makeBreakI(immediate, 1)}); // MII, break.i in slot 2
    constexpr uint64_t kNopB = 0x4000000000ULL;
    const auto handlerBundle = encodeBundle(0x11, {kNopM, kNopB, kRfi}); // MBB, rfi in slot 2
    memory.Write(breakIP, breakBundle.data(), breakBundle.size());
    memory.Write(handlerIP, handlerBundle.data(), handlerBundle.size());
    const auto memoryBeforeFault = memory.snapshot();

    const uint64_t interruptedPsr = IA64_PSR_IC | IA64_PSR_I | IA64_PSR_BN_MASK | 3ULL;
    const uint64_t savedPsr = (interruptedPsr & ~kRestartSlotMask) | (2ULL << 41);
    cpu.SetIP(breakIP);
    cpu.SetPSR(interruptedPsr);
    cpu.SetCR(0, 3ULL); // DCR.be=1 and DCR.pp=1 select vector-entry PSR defaults.
    cpu.SetPR(1, true);
    IA64ISAPluginCheckpointTestAccess::capturePredicateSnapshot(plugin);
    cpu.SetGR(8, 0x8877665544332211ULL);
    cpu.SetGR(15, 0x1020304050607080ULL);
    cpu.SetCR(IA64_CR_IIP, kIipSentinel);
    cpu.SetCR(20, kIfaSentinel);
    cpu.SetCR(21, kItirSentinel);
    cpu.SetCR(25, kIhaSentinel);
    cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    cpu.SetCR(IA64_CR_IIM, kIimSentinel);
    cpu.SetCR(23, kIfsSentinel);

    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                pluginState.currentSlot_ == 2 && cpu.GetIP() == breakIP,
            "MII prefix slots must advance to authentic break.i slot 2");
    require(cpu.GetCR(IA64_CR_IIPA) == breakIP,
            "successfully executed slots must establish IIPA before the slot-two break fault");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                cpu.GetIP() == handlerIP && pluginState.currentSlot_ == 0,
            "predicated break.i 0x100000 must enter the guest break vector, not the host syscall hook");
    require(cpu.GetCR(IA64_CR_IIP) == breakIP &&
                cpu.GetCR(IA64_CR_IIPA) == breakIP &&
                cpu.GetCR(IA64_CR_IPSR) == savedPsr &&
                cpu.GetCR(IA64_CR_ISR) == (2ULL << 41) &&
                cpu.GetCR(IA64_CR_IIM) == immediate &&
                cpu.GetCR(20) == kIfaSentinel &&
                cpu.GetCR(21) == kItirSentinel &&
                cpu.GetCR(25) == kIhaSentinel,
            "break.i vector entry must save IIP, IIPA, IPSR.RI, ISR.ei, and IIM");
    require(cpu.GetPSR() == (2ULL | (1ULL << 21)) &&
                cpu.GetCR(23) == (kIfsSentinel & ~(1ULL << 63)),
            "break.i vector entry must apply architectural PSR defaults and clear IFS.v");
    require(cpu.GetGR(8) == 0x8877665544332211ULL &&
                cpu.GetGR(15) == 0x1020304050607080ULL &&
                memory.snapshot() == memoryBeforeFault,
            "break.i fault delivery must not partially commit unrelated registers or memory");

    IA64ISAPluginCheckpointTestAccess::allowDiagnosticWrite(plugin);
    const std::vector<uint8_t> faultCheckpoint = plugin.serializeCheckpointState();
    require(!faultCheckpoint.empty(),
            "break.i handler state must be eligible for architectural checkpoint serialization");
    IA64ISAPlugin restored(decoder);
    require(restored.deserializeCheckpointState(faultCheckpoint),
            "break.i fault checkpoint must restore successfully");
    const auto assertSameFaultState = [&]() {
        const CPUState& restoredCpu = restored.getCPUState();
        require(restored.getPC() == cpu.GetIP() && restored.getCurrentSlot() == pluginState.currentSlot_ &&
                    restoredCpu.GetPSR() == cpu.GetPSR() &&
                    restoredCpu.GetCR(IA64_CR_IIP) == cpu.GetCR(IA64_CR_IIP) &&
                    restoredCpu.GetCR(IA64_CR_IIPA) == cpu.GetCR(IA64_CR_IIPA) &&
                    restoredCpu.GetCR(IA64_CR_IPSR) == cpu.GetCR(IA64_CR_IPSR) &&
                    restoredCpu.GetCR(IA64_CR_ISR) == cpu.GetCR(IA64_CR_ISR) &&
                    restoredCpu.GetCR(IA64_CR_IIM) == cpu.GetCR(IA64_CR_IIM),
                "restored break.i checkpoint must preserve the full pending fault state");
    };
    assertSameFaultState();

    for (size_t step = 0; step < 3; ++step) {
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                    restored.step(memory) == ISAExecutionResult::CONTINUE,
                "rfi handler continuation must remain deterministic after checkpoint restore");
    }
    require(cpu.GetIP() == breakIP && pluginState.currentSlot_ == 2 &&
                cpu.GetPSR() == savedPsr &&
                restored.getPC() == breakIP && restored.getCurrentSlot() == 2 &&
                restored.getCPUState().GetPSR() == savedPsr,
            "rfi must restore the faulting break.i bundle and exact slot for restart");
    require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                restored.step(memory) == ISAExecutionResult::CONTINUE,
            "restarted break.i must deterministically deliver the same guest fault");
    assertSameFaultState();
    require(plugin.serializeCheckpointState() == restored.serializeCheckpointState(),
            "checkpointed break.i restart must produce identical serialized continuation state");

    SparseMemory predicatedMemory;
    IA64ISAPlugin predicatedPlugin(decoder);
    predicatedPlugin.setInterruptVectorBase(handlerIP - IA64_BREAK_INSTRUCTION_VECTOR_OFFSET);
    IA64ISAState& predicatedState = dynamic_cast<IA64ISAState&>(predicatedPlugin.getState());
    CPUState& predicatedCpu = predicatedState.getCPUState();
    const auto predicatedBundle = encodeBundle(
        0x00, {kNopM, nopI, makeBreakI(immediate, 1)});
    predicatedMemory.Write(breakIP, predicatedBundle.data(), predicatedBundle.size());
    predicatedCpu.SetIP(breakIP);
    predicatedCpu.SetPSR(IA64_PSR_IC);
    predicatedCpu.SetPR(1, false);
    IA64ISAPluginCheckpointTestAccess::capturePredicateSnapshot(predicatedPlugin);
    predicatedCpu.SetGR(15, 0xAABBCCDDEEFF0011ULL);
    predicatedCpu.SetCR(IA64_CR_IIP, kIipSentinel);
    predicatedCpu.SetCR(20, kIfaSentinel);
    predicatedCpu.SetCR(21, kItirSentinel);
    predicatedCpu.SetCR(25, kIhaSentinel);
    predicatedCpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    predicatedCpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    predicatedCpu.SetCR(IA64_CR_IIM, kIimSentinel);
    predicatedCpu.SetCR(23, kIfsSentinel);
    const auto predicatedMemoryBefore = predicatedMemory.snapshot();
    require(predicatedPlugin.step(predicatedMemory) == ISAExecutionResult::CONTINUE &&
                predicatedPlugin.step(predicatedMemory) == ISAExecutionResult::CONTINUE &&
                predicatedPlugin.step(predicatedMemory) == ISAExecutionResult::CONTINUE,
            "false-predicate break.i must retire without delivering the break fault");
    require(predicatedCpu.GetIP() == breakIP + 16 && predicatedState.currentSlot_ == 0 &&
                predicatedCpu.GetPSR() == IA64_PSR_IC &&
                predicatedCpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                predicatedCpu.GetCR(IA64_CR_IIPA) == breakIP &&
                predicatedCpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                predicatedCpu.GetCR(IA64_CR_ISR) == kIsrSentinel &&
                predicatedCpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                predicatedCpu.GetCR(20) == kIfaSentinel &&
                predicatedCpu.GetCR(21) == kItirSentinel &&
                predicatedCpu.GetCR(25) == kIhaSentinel &&
                predicatedCpu.GetCR(23) == kIfsSentinel &&
                predicatedCpu.GetGR(15) == 0xAABBCCDDEEFF0011ULL &&
                predicatedMemory.snapshot() == predicatedMemoryBefore,
            "false-predicate break.i must preserve interruption and unrelated state");

    SparseMemory uncollectedMemory;
    IA64ISAPlugin uncollectedPlugin(decoder);
    uncollectedPlugin.setInterruptVectorBase(handlerIP - IA64_BREAK_INSTRUCTION_VECTOR_OFFSET);
    IA64ISAState& uncollectedState =
        dynamic_cast<IA64ISAState&>(uncollectedPlugin.getState());
    CPUState& uncollectedCpu = uncollectedState.getCPUState();
    const auto uncollectedBundle = encodeBundle(
        0x00, {kNopM, nopI, makeBreakI(immediate, 1)});
    uncollectedMemory.Write(breakIP, uncollectedBundle.data(), uncollectedBundle.size());
    uncollectedCpu.SetIP(breakIP);
    uncollectedCpu.SetPSR(0);
    uncollectedCpu.SetPR(1, true);
    IA64ISAPluginCheckpointTestAccess::capturePredicateSnapshot(uncollectedPlugin);
    uncollectedCpu.SetCR(IA64_CR_IIP, kIipSentinel);
    uncollectedCpu.SetCR(IA64_CR_IIPA, kIipaSentinel);
    uncollectedCpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
    uncollectedCpu.SetCR(IA64_CR_ISR, kIsrSentinel);
    uncollectedCpu.SetCR(IA64_CR_IIM, kIimSentinel);
    uncollectedCpu.SetCR(23, kIfsSentinel);
    require(uncollectedPlugin.step(uncollectedMemory) == ISAExecutionResult::CONTINUE &&
                uncollectedPlugin.step(uncollectedMemory) == ISAExecutionResult::CONTINUE &&
                uncollectedPlugin.step(uncollectedMemory) == ISAExecutionResult::CONTINUE &&
                uncollectedCpu.GetIP() == handlerIP,
            "true-predicate break.i must fault through the vector when PSR.ic is clear");
    require(uncollectedCpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                uncollectedCpu.GetCR(IA64_CR_IIPA) == kIipaSentinel &&
                uncollectedCpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                uncollectedCpu.GetCR(IA64_CR_ISR) == ((2ULL << 41) | (1ULL << 39)) &&
                uncollectedCpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                uncollectedCpu.GetCR(23) == kIfsSentinel &&
                uncollectedCpu.GetPSR() == 0,
            "PSR.ic-clear break.i must preserve uncollected resources and set ISR.ni/ei");
}

void testIA64XUnitDecodeMatrix() {
    auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };

    constexpr uint64_t kBundleIp = 0x1000;
    constexpr uint64_t kIvBase = 0x3000;
    constexpr uint64_t kIipSentinel = 0xA000;
    constexpr uint64_t kIpsrSentinel = 0x1122334455667788ULL;
    constexpr uint64_t kIsrSentinel = 0x8877665544332211ULL;
    constexpr uint64_t kIimSentinel = 0x123456ULL;
    constexpr uint64_t kIfsSentinel = 0x25A5A5A5A5A5A5A5ULL; // IFS.v clear in the saved value.
    constexpr uint64_t kMUnitNop = 1ULL << 27; // M0 x4=1, nop.m
    constexpr uint64_t kAuthenticNopX = 0x08000000ULL;
    constexpr uint64_t kZeroBreakX = 0;
    constexpr uint64_t kHintX = 0x0C000000ULL;
    constexpr uint64_t kSlotMask = (1ULL << 41) - 1;

    auto encodeBundle = [](uint8_t templateType, const std::array<uint64_t, 3>& slots) {
        std::array<uint8_t, 16> bundle{};
        auto setBits = [&bundle](size_t firstBit, uint64_t value, size_t bitCount) {
            for (size_t bit = 0; bit < bitCount; ++bit) {
                if (((value >> bit) & 1ULL) != 0) {
                    const size_t targetBit = firstBit + bit;
                    bundle[targetBit / 8] |= static_cast<uint8_t>(1U << (targetBit % 8));
                }
            }
        };
        setBits(0, templateType, 5);
        setBits(5, slots[0], 41);
        setBits(46, slots[1], 41);
        setBits(87, slots[2], 41);
        return bundle;
    };
    auto makeNopX = [](uint8_t predicate, uint32_t imm21) {
        return (1ULL << 27) |
               (static_cast<uint64_t>(imm21 & 0xFFFFFU) << 6) |
               (static_cast<uint64_t>((imm21 >> 20) & 1U) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };
    auto makeHintX = [](uint8_t predicate, uint32_t imm21) {
        return (1ULL << 27) | (1ULL << 26) |
               (static_cast<uint64_t>(imm21 & 0xFFFFFU) << 6) |
               (static_cast<uint64_t>((imm21 >> 20) & 1U) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };
    auto makeBreakX = [](uint32_t immediate, uint8_t predicate) {
        return (static_cast<uint64_t>(immediate & 0xFFFFFU) << 6) |
               (static_cast<uint64_t>((immediate >> 20) & 1U) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };
    auto makeMovlX = [](uint8_t destination, uint64_t immediate, uint8_t predicate) {
        return (6ULL << 37) |
               (static_cast<uint64_t>(destination & 0x7FU) << 6) |
               (static_cast<uint64_t>(immediate & 0x7FULL) << 13) |
               (static_cast<uint64_t>((immediate >> 21) & 1ULL) << 21) |
               (static_cast<uint64_t>((immediate >> 16) & 0x1FULL) << 22) |
               (static_cast<uint64_t>((immediate >> 7) & 0x1FFULL) << 27) |
               (static_cast<uint64_t>((immediate >> 63) & 1ULL) << 36) |
               static_cast<uint64_t>(predicate & 0x3FU);
    };

    struct CpuSnapshot {
        std::array<uint64_t, NUM_PHYSICAL_GENERAL_REGISTERS> gr{};
        std::array<bool, NUM_PHYSICAL_GENERAL_REGISTERS> nat{};
        std::array<std::array<uint8_t, 16>, NUM_FLOAT_REGISTERS> fr{};
        std::array<bool, NUM_PREDICATE_REGISTERS> pr{};
        std::array<uint64_t, NUM_BRANCH_REGISTERS> br{};
        std::array<uint64_t, NUM_REGION_REGISTERS> rr{};
        std::array<uint64_t, NUM_CONTROL_REGISTERS> cr{};
        std::array<uint64_t, NUM_APPLICATION_REGISTERS> ar{};
        uint64_t psr = 0;
        uint64_t cfm = 0;
        RSEState rse;
    };
    auto snapshotCpu = [](const CPUState& cpu) {
        CpuSnapshot snapshot;
        for (size_t i = 0; i < snapshot.gr.size(); ++i) {
            snapshot.gr[i] = cpu.GetGRPhysical(i);
            snapshot.nat[i] = cpu.GetGRNaTPhysical(i);
        }
        for (size_t i = 0; i < snapshot.fr.size(); ++i) {
            cpu.GetFRPhysical(i, snapshot.fr[i].data());
        }
        for (size_t i = 0; i < snapshot.pr.size(); ++i) snapshot.pr[i] = cpu.GetPR(i);
        for (size_t i = 0; i < snapshot.br.size(); ++i) snapshot.br[i] = cpu.GetBR(i);
        for (size_t i = 0; i < snapshot.rr.size(); ++i) snapshot.rr[i] = cpu.GetRR(i);
        for (size_t i = 0; i < snapshot.cr.size(); ++i) snapshot.cr[i] = cpu.GetCR(i);
        for (size_t i = 0; i < snapshot.ar.size(); ++i) snapshot.ar[i] = cpu.GetAR(i);
        snapshot.psr = cpu.GetPSR();
        snapshot.cfm = cpu.GetCFM();
        snapshot.rse = cpu.GetRSEState();
        return snapshot;
    };
    auto sameArchitecturalState = [](const CpuSnapshot& a, const CpuSnapshot& b) {
        if (a.gr != b.gr || a.nat != b.nat || a.fr != b.fr || a.pr != b.pr ||
            a.br != b.br || a.rr != b.rr || a.cr != b.cr ||
            a.psr != b.psr || a.cfm != b.cfm ||
            a.rse.cfm != b.rse.cfm || a.rse.rsc != b.rse.rsc ||
            a.rse.bsp != b.rse.bsp || a.rse.bspstore != b.rse.bspstore ||
            a.rse.rnat != b.rse.rnat || a.rse.pfs != b.rse.pfs ||
            a.rse.bspLoad != b.rse.bspLoad || a.rse.bof != b.rse.bof ||
            a.rse.storeReg != b.rse.storeReg || a.rse.loadReg != b.rse.loadReg ||
            a.rse.physicalPartition != b.rse.physicalPartition ||
            a.rse.sof != b.rse.sof || a.rse.sol != b.rse.sol || a.rse.sor != b.rse.sor) {
            return false;
        }
        for (size_t i = 0; i < a.ar.size(); ++i) {
            if (i != 44 && a.ar[i] != b.ar[i]) return false; // AR.ITC advances per step.
        }
        return true;
    };
    auto seedCpu = [](CPUState& cpu) {
        for (size_t i = 0; i < NUM_PHYSICAL_GENERAL_REGISTERS; ++i) {
            cpu.SetGRPhysical(i, 0xA000000000000000ULL + 0x101ULL * i);
            cpu.SetGRNaTPhysical(i, (i % 7) == 3);
        }
        for (size_t i = 0; i < NUM_FLOAT_REGISTERS; ++i) {
            std::array<uint8_t, 16> value{};
            value[0] = static_cast<uint8_t>(i + 1);
            value[15] = static_cast<uint8_t>(0xFFU - i);
            cpu.SetFRPhysical(i, value.data());
        }
        for (size_t i = 1; i < NUM_PREDICATE_REGISTERS; ++i) {
            cpu.SetPR(i, (i % 3) == 0);
        }
        cpu.SetPR(6, false);
        for (size_t i = 0; i < NUM_BRANCH_REGISTERS; ++i) {
            cpu.SetBR(i, 0xB000000000000000ULL + i);
        }
        for (size_t i = 0; i < NUM_REGION_REGISTERS; ++i) {
            cpu.SetRR(i, 0x3900000000000000ULL + i);
        }
        for (size_t i = 0; i < NUM_CONTROL_REGISTERS; ++i) {
            cpu.SetCR(i, 0xC000000000000000ULL + i);
        }
        for (size_t i = 0; i < NUM_APPLICATION_REGISTERS; ++i) {
            cpu.SetAR(i, 0xA400000000000000ULL + i);
        }
        cpu.SetRSC(3);
        cpu.SetBSP(0x2200);
        cpu.SetBSPSTORE(0x2200);
        cpu.SetRNAT(0xA55A);
        cpu.SetPFS(0x58E);
        cpu.SetRSELoadPointer(0x2200);
        cpu.SetRSEBOFForCheckpoint(5);
        cpu.SetRSEStoreRegForCheckpoint(9);
        cpu.SetRSELoadRegForCheckpoint(9);
        cpu.SetCFM(3);
        for (size_t i = 0; i < NUM_STACKED_GENERAL_REGISTERS; ++i) {
            cpu.SetRSEPhysicalPartition(i, static_cast<RSERegisterPartition>(1 + (i % 3)));
        }
        cpu.SetPSR(IA64_PSR_IC);
    };
    auto seedMemory = [](SparseMemory& memory) {
        const std::array<uint8_t, 16> marker{{
            0x52, 0x32, 0x32, 0x2D, 0x58, 0x2D, 0x55, 0x4E,
            0x49, 0x54, 0x2D, 0x4D, 0x41, 0x54, 0x52, 0x58
        }};
        memory.Write(0x4000, marker.data(), marker.size());
    };

    InstructionDecoder decoder;
    require((kZeroBreakX ^ kAuthenticNopX) == (1ULL << 27),
            "break.x and authentic nop.x fixtures must differ only in x6 bit 27");
    require((kAuthenticNopX ^ kHintX) == (1ULL << 26),
            "nop.x and hint.x fixtures must differ only in y bit 26");
    require(decoder.DecodeInstruction(kZeroBreakX, UnitType::X_UNIT).GetType() == InstructionType::BREAK,
            "all-zero X slot must remain break.x, not a NOP");
    require(decoder.DecodeInstruction(kAuthenticNopX, UnitType::X_UNIT).GetType() == InstructionType::NOP,
            "authentic R21 raw X slot 0x08000000 must decode as nop.x");
    require(decoder.DecodeInstruction(kHintX, UnitType::X_UNIT).GetType() == InstructionType::X_HINT,
            "x6=1/y=1 must remain distinguishable as hint.x");

    auto runNoopCase = [&](const char* name, uint64_t xSlot, uint64_t lSlot,
                           InstructionType expectedType, uint8_t predicate,
                           bool predicateValue) {
        SparseMemory memory;
        seedMemory(memory);
        IA64ISAPlugin plugin(decoder);
        plugin.setInterruptVectorBase(kIvBase);
        IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
        CPUState& cpu = pluginState.getCPUState();
        seedCpu(cpu);
        cpu.SetCR(IA64_CR_IVA, kIvBase);
        cpu.SetPR(predicate, predicateValue);
        cpu.SetCR(IA64_CR_IIP, kIipSentinel);
        cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
        cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
        cpu.SetCR(IA64_CR_IIM, kIimSentinel);
        cpu.SetCR(23, (1ULL << 63) | kIfsSentinel);

        const InstructionEx decoded = decoder.DecodeInstruction(xSlot, UnitType::X_UNIT);
        require(decoded.GetType() == expectedType, name);
        require(decoded.GetPredicate() == predicate, "X-unit qualifying predicate must be preserved");
        require(ia64::decoder::XTypeDecoder::isValidXUnit(xSlot), "supported nop.x/hint.x forms must validate");
        const std::array<uint64_t, 3> slots{{kMUnitNop, lSlot & kSlotMask, xSlot}};
        const auto bundleBytes = encodeBundle(0x04, slots); // MLX: M, L, X
        const Bundle bundle = decoder.DecodeBundleAt(bundleBytes.data(), kBundleIp);
        require(bundle.instructions.size() == 3 &&
                    bundle.instructions[0].GetUnit() == UnitType::M_UNIT &&
                    bundle.instructions[1].GetUnit() == UnitType::L_UNIT &&
                    bundle.instructions[2].GetUnit() == UnitType::X_UNIT &&
                    bundle.instructions[2].GetType() == expectedType,
                "nop.x/hint.x must decode from the X slot of an MLX bundle");
        const std::string expectedDisassembly = expectedType == InstructionType::NOP ? "nop.x" : "hint.x";
        require(bundle.instructions[2].GetDisassembly() == expectedDisassembly,
                "X-unit no-op form must retain its mnemonic in disassembly");

        memory.Write(kBundleIp, bundleBytes.data(), bundleBytes.size());
        cpu.SetIP(kBundleIp);
        pluginState.currentSlot_ = 0;
        pluginState.bundleValid_ = false;
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 1,
                "MLX M slot must progress before the X-unit instruction");
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 2,
                "MLX L immediate slot must progress before the X-unit instruction");
        const CpuSnapshot before = snapshotCpu(cpu);
        const auto memoryBefore = memory.snapshot();
        const uint64_t itcBefore = cpu.GetAR(44);
        const ISAExecutionResult result = plugin.step(memory);
        const CpuSnapshot after = snapshotCpu(cpu);
        require(result == ISAExecutionResult::CONTINUE && cpu.GetIP() == kBundleIp + 16 &&
                    pluginState.currentSlot_ == 0 && !pluginState.bundleValid_,
                "nop.x/hint.x must retire and advance to the next bundle");
        require(sameArchitecturalState(before, after) && cpu.GetAR(44) == itcBefore,
                "nop.x/hint.x must not mutate registers, NaTs, CRs, RSE state, or other architectural state");
        require(memory.snapshot() == memoryBefore,
                "nop.x/hint.x must not change guest memory");
        require(cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                    cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                    cpu.GetCR(IA64_CR_ISR) == kIsrSentinel &&
                    cpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                    cpu.GetCR(23) == ((1ULL << 63) | kIfsSentinel),
                "nop.x/hint.x must not enter the break vector or mutate interruption state");
    };

    runNoopCase("authentic R21 nop.x must decode as NOP", kAuthenticNopX, 0,
                InstructionType::NOP, 0, true);
    runNoopCase("immediate-bearing nop.x must decode as NOP",
                makeNopX(0, 0x154321U), 0x123456789AULL,
                InstructionType::NOP, 0, true);
    runNoopCase("hint.x must decode separately from nop.x",
                makeHintX(0, 0x0ABCDEU), 0x0FEDCBA987ULL,
                InstructionType::X_HINT, 0, true);
    runNoopCase("predicated-off nop.x must still decode as NOP",
                makeNopX(6, 0x12345U), 0x10001ULL,
                InstructionType::NOP, 6, false);
    runNoopCase("predicated-off hint.x must still decode as hint.x",
                makeHintX(6, 0x54321U), 0x12345ULL,
                InstructionType::X_HINT, 6, false);

    auto runBreakCase = [&](const char* name, uint32_t immediate, uint64_t lSlot,
                            uint8_t predicate, bool predicateValue,
                            bool collectionEnabled, bool expectFault) {
        SparseMemory memory;
        seedMemory(memory);
        IA64ISAPlugin plugin(decoder);
        plugin.setInterruptVectorBase(kIvBase);
        IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
        CPUState& cpu = pluginState.getCPUState();
        seedCpu(cpu);
        cpu.SetCR(IA64_CR_IVA, kIvBase);
        cpu.SetPSR(collectionEnabled ? IA64_PSR_IC : 0);
        cpu.SetPR(predicate, predicateValue);
        cpu.SetCR(IA64_CR_IIP, kIipSentinel);
        cpu.SetCR(IA64_CR_IPSR, kIpsrSentinel);
        cpu.SetCR(IA64_CR_ISR, kIsrSentinel);
        cpu.SetCR(IA64_CR_IIM, kIimSentinel);
        cpu.SetCR(23, (1ULL << 63) | kIfsSentinel);

        const uint64_t xSlot = makeBreakX(immediate, predicate);
        const InstructionEx decoded = decoder.DecodeInstruction(xSlot, UnitType::X_UNIT);
        require(decoded.GetType() == InstructionType::BREAK && decoded.HasImmediate() &&
                    decoded.GetImmediate() == immediate,
                name);
        require(ia64::decoder::XTypeDecoder::isValidXUnit(xSlot), "break.x encoding must pass X-unit validation");
        const std::array<uint64_t, 3> slots{{kMUnitNop, lSlot & kSlotMask, xSlot}};
        const auto bundleBytes = encodeBundle(0x04, slots);
        const Bundle bundle = decoder.DecodeBundleAt(bundleBytes.data(), kBundleIp);
        require(bundle.instructions.size() == 3 &&
                    bundle.instructions[2].GetUnit() == UnitType::X_UNIT &&
                    bundle.instructions[2].GetType() == InstructionType::BREAK,
                "break.x must remain a BREAK in MLX slot 2");
        memory.Write(kBundleIp, bundleBytes.data(), bundleBytes.size());
        cpu.SetIP(kBundleIp);
        pluginState.currentSlot_ = 0;
        pluginState.bundleValid_ = false;
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 1,
                "MLX M slot must retire before break.x");
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 2,
                "MLX L immediate slot must retire before break.x");
        const CpuSnapshot before = snapshotCpu(cpu);
        const auto memoryBefore = memory.snapshot();
        const uint64_t itcBefore = cpu.GetAR(44);
        const ISAExecutionResult result = plugin.step(memory);

        if (expectFault) {
            require(result == ISAExecutionResult::CONTINUE && cpu.GetIP() == kIvBase + 0x2C00,
                    "qualified break.x must enter the Break Instruction vector");
            if (collectionEnabled) {
                require(cpu.GetCR(IA64_CR_IIP) == kBundleIp &&
                            ((cpu.GetCR(IA64_CR_IPSR) >> 41) & 0x3ULL) == 2 &&
                            cpu.GetCR(IA64_CR_ISR) == (2ULL << 41),
                        "break.x must save IIP, IPSR.ri, and ISR.ei for slot 2");
                require(cpu.GetCR(IA64_CR_IIM) == immediate,
                        "break.x must place only imm62[20:0] in IIM, independent of the L-slot upper 41 bits");
                require(cpu.GetCR(23) == kIfsSentinel && cpu.GetPSR() == 0,
                        "break.x interruption entry must clear IFS.v and the enabled interruption PSR bits");
            } else {
                require(cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                            cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                            cpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                            cpu.GetCR(IA64_CR_ISR) == ((2ULL << 41) | (1ULL << 39)) &&
                            cpu.GetCR(23) == ((1ULL << 63) | kIfsSentinel) && cpu.GetPSR() == 0,
                        "PSR.ic-clear break.x must vector with ISR.ni and preserve uncollected interruption resources");
            }
            require(memory.snapshot() == memoryBefore,
                    "break.x fault delivery must not change guest memory");
        } else {
            const CpuSnapshot after = snapshotCpu(cpu);
            require(result == ISAExecutionResult::CONTINUE && cpu.GetIP() == kBundleIp + 16 &&
                        pluginState.currentSlot_ == 0 && !pluginState.bundleValid_,
                    "predicated-off break.x must retire normally");
            require(sameArchitecturalState(before, after) && cpu.GetAR(44) == itcBefore &&
                        cpu.GetCR(IA64_CR_IIP) == kIipSentinel &&
                        cpu.GetCR(IA64_CR_IPSR) == kIpsrSentinel &&
                        cpu.GetCR(IA64_CR_ISR) == kIsrSentinel &&
                        cpu.GetCR(IA64_CR_IIM) == kIimSentinel &&
                        cpu.GetCR(23) == ((1ULL << 63) | kIfsSentinel),
                    "nullified break.x must preserve registers, RSE, and interruption state");
            require(memory.snapshot() == memoryBefore,
                    "nullified break.x must not change guest memory");
        }
    };

    runBreakCase("break.x imm62=0 must decode with IIM zero", 0, 0, 0, true, true, true);
    runBreakCase("break.x must reconstruct imm21 including bit 20",
                 0x154321U, 0x123456789AULL, 0, true, true, true);
    runBreakCase("predicated-off break.x must not raise a fault",
                 0x54321U, 0x1555555555ULL, 6, false, true, false);
    runBreakCase("break.x with PSR.ic clear must still raise a fault",
                 0x12345U, 0x0FEDCBA987ULL, 0, true, false, true);

    constexpr uint64_t kMovlImmediate = 0xD123456789ABCDEFULL;
    constexpr uint8_t kMovlDestination = 17;
    const uint64_t movlX = makeMovlX(kMovlDestination, kMovlImmediate, 0);
    const uint64_t movlL = (kMovlImmediate >> 22) & kSlotMask;
    require(ia64::decoder::XTypeDecoder::isValidXUnit(movlX), "movl vc=0 must validate as a supported X form");
    require(decoder.DecodeInstruction(movlX, UnitType::X_UNIT).GetType() == InstructionType::MOVL,
            "movl X slot must retain the MOVL classification");
    const auto movlBytes = encodeBundle(0x04, {{kMUnitNop, movlL, movlX}});
    const Bundle movlBundle = decoder.DecodeBundleAt(movlBytes.data(), kBundleIp);
    require(movlBundle.instructions.size() == 2 &&
                movlBundle.instructions[1].GetUnit() == UnitType::L_UNIT &&
                movlBundle.instructions[1].GetType() == InstructionType::MOVL &&
                movlBundle.instructions[1].GetDst() == kMovlDestination &&
                movlBundle.instructions[1].GetImmediate() == kMovlImmediate,
            "MLX MOVL must reconstruct all 64 immediate bits from the L and X slots");
    {
        SparseMemory memory;
        seedMemory(memory);
        IA64ISAPlugin plugin(decoder);
        IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
        CPUState& cpu = pluginState.getCPUState();
        seedCpu(cpu);
        memory.Write(kBundleIp, movlBytes.data(), movlBytes.size());
        cpu.SetIP(kBundleIp);
        pluginState.currentSlot_ = 0;
        pluginState.bundleValid_ = false;
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && pluginState.currentSlot_ == 1,
                "MOVL bundle M slot must retire before the combined L+X instruction");
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && cpu.GetIP() == kBundleIp + 16 &&
                    cpu.GetGR(kMovlDestination) == kMovlImmediate &&
                    !cpu.GetGRNaT(kMovlDestination),
                "valid MOVL must execute with the reconstructed 64-bit immediate");
    }

    // These are the two adjacent bundles at RVA 0x1020 and 0x1030 in the
    // accepted EFI image. The second bundle begins with the GP-relative add
    // that rebases _DYNAMIC after the MLX MOVL retires.
    constexpr std::array<uint8_t, 16> kLoaderDynamicMlx{{
        0x05, 0x20, 0x91, 0x02, 0x00, 0xE0, 0xFF, 0xFF,
        0xFF, 0xFF, 0x7F, 0xA0, 0x04, 0x30, 0x80, 0x6F}};
    constexpr std::array<uint8_t, 16> kLoaderDynamicMib{{
        0x10, 0x28, 0x95, 0x02, 0x00, 0x20, 0x00, 0x00,
        0x00, 0x02, 0x00, 0x00, 0x30, 0x5D, 0x03, 0x50}};
    constexpr uint64_t kLoaderRelocationIp = 0x1FFFFFC0ULL;
    {
        SparseMemory memory;
        seedMemory(memory);
        IA64ISAPlugin plugin(decoder);
        IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
        CPUState& cpu = pluginState.getCPUState();
        seedCpu(cpu);
        cpu.SetGR(1, 0x1FF8A000ULL);
        cpu.SetGR(36, 0xFFFFFFFFFFDC8000ULL);
        cpu.SetIP(kLoaderRelocationIp);
        memory.Write(kLoaderRelocationIp, kLoaderDynamicMlx.data(), kLoaderDynamicMlx.size());
        memory.Write(kLoaderRelocationIp + 16, kLoaderDynamicMib.data(), kLoaderDynamicMib.size());

        const Bundle mlx = decoder.DecodeBundleAt(kLoaderDynamicMlx.data(), kLoaderRelocationIp);
        const Bundle mib = decoder.DecodeBundleAt(kLoaderDynamicMib.data(), kLoaderRelocationIp + 16);
        require(mlx.instructions.size() == 2 && mlx.instructions[1].GetType() == InstructionType::MOVL &&
                    mib.instructions.size() == 3 && mib.instructions[0].GetType() == InstructionType::ADD,
                "authentic EFI relocation sequence must decode as MLX MOVL followed by MIB ADD");
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                    cpu.GetGR(36) == 0x1FD52000ULL && pluginState.currentSlot_ == 1,
                "authentic MLX M slot must rebase r36 before its combined L+X MOVL");
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE && cpu.GetIP() == kLoaderRelocationIp + 16 &&
                    cpu.GetGR(37) == 0xFFFFFFFFFFE1F000ULL && pluginState.currentSlot_ == 0 &&
                    !pluginState.bundleValid_,
                "MLX bundle retirement must reset the cursor before the next bundle");
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                    cpu.GetGR(37) == 0x1FDA9000ULL && cpu.GetIP() == kLoaderRelocationIp + 16 &&
                    pluginState.currentSlot_ == 1,
                "next MIB bundle must execute its slot-zero GP-relative ADD");
    }

    const std::vector<std::pair<std::string, uint64_t>> unsupported{
        {"unassigned X major opcode 1", 1ULL << 37},
        {"reserved X3 extension", 1ULL << 33},
        {"reserved X6 extension", 2ULL << 27},
        {"reserved X major opcode 7", 7ULL << 37},
        {"reserved X major opcode E", 0xEULL << 37},
        {"reserved X major opcode F", 0xFULL << 37},
        {"movl with reserved vc=1", (6ULL << 37) | (1ULL << 20)},
        {"recognized but unsupported brl", 0xCULL << 37},
        {"recognized but unsupported brl.call", 0xDULL << 37},
    };
    require(ia64::decoder::XTypeDecoder::isValidXUnit(0xCULL << 37) &&
                ia64::decoder::XTypeDecoder::isValidXUnit(0xDULL << 37),
            "valid brl and brl.call encodings must be recognized even while unsupported");
    for (const auto& [name, raw] : unsupported) {
        const bool validEncoding = raw == (0xCULL << 37) || raw == (0xDULL << 37);
        require(ia64::decoder::XTypeDecoder::isValidXUnit(raw) == validEncoding,
                "X-unit validity check must separate recognized long branches from reserved encodings");
        require(decoder.DecodeInstruction(raw, UnitType::X_UNIT).GetType() == InstructionType::UNKNOWN,
                name.c_str());
        SparseMemory memory;
        seedMemory(memory);
        IA64ISAPlugin plugin(decoder);
        IA64ISAState& pluginState = dynamic_cast<IA64ISAState&>(plugin.getState());
        CPUState& cpu = pluginState.getCPUState();
        seedCpu(cpu);
        cpu.SetIP(kBundleIp);
        const auto bundleBytes = encodeBundle(0x04, {{kMUnitNop, 0, raw}});
        const Bundle bundle = decoder.DecodeBundleAt(bundleBytes.data(), kBundleIp);
        require(bundle.instructions.size() == 3 &&
                    bundle.instructions[2].GetUnit() == UnitType::X_UNIT &&
                    bundle.instructions[2].GetType() == InstructionType::UNKNOWN,
                "unsupported X forms must remain UNKNOWN in the production MLX bundle decoder");
        memory.Write(kBundleIp, bundleBytes.data(), bundleBytes.size());
        pluginState.currentSlot_ = 0;
        pluginState.bundleValid_ = false;
        require(plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                    plugin.step(memory) == ISAExecutionResult::CONTINUE &&
                    pluginState.currentSlot_ == 2,
                "unsupported X form must be reached after the MLX prefix slots");
        const CpuSnapshot before = snapshotCpu(cpu);
        const auto memoryBefore = memory.snapshot();
        require(plugin.step(memory) == ISAExecutionResult::EXCEPTION &&
                    cpu.GetIP() == kBundleIp && pluginState.currentSlot_ == 2,
                "unsupported/reserved X form must raise explicit decode failure, not execute as NOP");
        const CpuSnapshot after = snapshotCpu(cpu);
        require(sameArchitecturalState(before, after) && memory.snapshot() == memoryBefore,
                "unsupported X decode must not mutate guest registers or memory before reporting failure");
    }

    const auto nonMlxBytes = encodeBundle(0x00, {{kMUnitNop, 0, kHintX}}); // MII, slot 2 is I-unit
    const Bundle nonMlxBundle = decoder.DecodeBundleAt(nonMlxBytes.data(), kBundleIp);
    require(nonMlxBundle.instructions.size() == 3 &&
                nonMlxBundle.instructions[2].GetUnit() == UnitType::I_UNIT &&
                nonMlxBundle.instructions[2].GetType() != InstructionType::X_HINT,
            "X-unit NOP/HINT encodings must not be interpreted as X forms outside an MLX template");

    // Preserve R20/R21's neighboring unit-family checks in this focused target.
    testIA64BreakMDecodeAndFaultDelivery();
    testIA64BreakIDecodeAndFaultDelivery();
    std::cout << "[PASS] IA-64 X-unit decode/execution qualification matrix\n";
}

void testIA64AdvancedLoadCheckRecovery() {
    // Linux chk.a.clr r10 at a recovery site, with the .nc encoding as well.
    // A zero-entry ALAT always misses. A false predicate must fall through.
    constexpr uint64_t ip = 0x1000;
    for (const bool clear : {false, true}) {
        for (const bool predicate : {false, true}) {
            InstructionDecoder decoder;
            const uint64_t raw = (0xa00018280ULL & ~0x3fULL) ^
                                 (clear ? 0ULL : (1ULL << 33));
            const uint64_t slot = raw | 1ULL;
            const InstructionEx decoded = decoder.DecodeSlot(slot, UnitType::M_UNIT, ip);
            assert(decoded.GetType() == (clear ? InstructionType::CHK_A_CLR : InstructionType::CHK_A_NC));
            assert(decoded.GetBranchTarget() == ip + 0xc0);
            std::array<uint8_t, 16> bundle{};
            // MII template, slot zero starts at bit five.
            for (unsigned bit = 0; bit < 41; ++bit) {
                if ((slot >> bit) & 1ULL) {
                    const unsigned position = bit + 5;
                    bundle[position / 8] |= static_cast<uint8_t>(1U << (position % 8));
                }
            }
            Memory memory(64 * 1024);
            memory.Write(ip, bundle.data(), bundle.size());
            IA64ISAPlugin plugin(decoder);
            auto& state = dynamic_cast<IA64ISAState&>(plugin.getState());
            auto& cpu = state.getCPUState();
            cpu.SetIP(ip);
            cpu.SetPR(1, predicate);
            cpu.SetGR(10, 0xe000000000c16109ULL);
            assert(plugin.step(memory) == ISAExecutionResult::CONTINUE);
            assert(cpu.GetIP() == (predicate ? ip + 0xc0 : ip));
            assert(state.currentSlot_ == (predicate ? 0 : 1));
            assert(cpu.GetGR(10) == 0xe000000000c16109ULL);
        }
    }
}

int main(int argc, char** argv) {
    std::cout.setf(std::ios::unitbuf);
    std::cout << "=== ISA Plugin Architecture Tests ===\n\n";

    try {
        if (argc > 1 && std::string(argv[1]) == "breakfault") {
            testIA64BreakMDecodeAndFaultDelivery();
            testIA64BreakIDecodeAndFaultDelivery();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "xunit") {
            testIA64XUnitDecodeMatrix();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "loadimage") {
            testIA64PluginLoadImage();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "initialimage") {
            testIA64PluginInitialEfiImageAllocation();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "serialization") {
            testISAStateSerialization();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "relocation") {
            testIA64PeRelocationOwnership();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "consoleinput") {
            testIA64PluginConsoleInputProtocolsAndPlabelDispatch();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "fileprotocol") {
            testIA64PluginFileProtocolReadStreaming();
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "shl") {
            testIA64GentooVariableShiftRegression();
            return 0;
        }

        testISAStateSerialization();
        testIA64XUnitDecodeMatrix();
        std::cout << "\n";
        
        testISAPluginCreation();
        std::cout << "\n";
        
        testISAPluginRegistry();
        std::cout << "\n";
        
        testISAFeatures();
        std::cout << "\n";
        
        testExampleISAExecution();
        std::cout << "\n";

        testIA64BranchPredicateExecution();
        std::cout << "\n";

        testIA64CountedLoopBranchExecution();
        testIA64ImmediateMoveToAppRegisterDecode();
        testIA64ImmediateMoveCountedLoopExecution();
        std::cout << "\n";

        testIA64CallDecodedCountedLoopExecution();
        std::cout << "\n";

        testIA64BranchPredicateGroupSnapshot();
        std::cout << "\n";

        testIA64NonBranchPredicateGroupSnapshot();
        std::cout << "\n";

        testIA64NullifiedUnconditionalCompareClearsPredicates();
        std::cout << "\n";

        testIA64AddImm22Decode();
        std::cout << "\n";

        testIA64AddlImm22SourceDecode();
        std::cout << "\n";

        testIA64AddlImm22Boundaries();
        std::cout << "\n";

        testIA64Addp4MUnitDecodeAndExecution();
        std::cout << "\n";

        testIA64XmaAndImmediateAddp4Regressions();
        std::cout << "\n";

        testIA64FnmaF1Regression();
        std::cout << "\n";

        testIA64ReciprocalApproximationRegression();
        std::cout << "\n";

        testIA64GentooVariableShiftRegression();
        std::cout << "\n";

        testIA64PluginIndirectCallThroughB0TransfersToTargetBundle();
        std::cout << "\n";

        testIA64ReturnBranchDecode();
        std::cout << "\n";

        testIA64IndirectCallDecode();
        std::cout << "\n";

        testIA64IndirectConditionalBranchDecode();
        std::cout << "\n";

        testIA64IndirectSelfCallDecode();
        std::cout << "\n";

        testIA64NopIDecode();
        std::cout << "\n";

        testIA64MoveFromBranchDecode();
        std::cout << "\n";

        testIA64MoveToAppRegisterDecode();
        std::cout << "\n";

        testIA64MoveToRotatingPredicateDecode();
        std::cout << "\n";

        testIA64AddsImm14Decode();
        std::cout << "\n";

        testIA64MovlBootBundleDecode();
        std::cout << "\n";

        testIA64LegacyCallOutputInputs();
        std::cout << "\n";

        testIA64LegacyAllocPreservesPreviousFrameState();
        std::cout << "\n";

        testIA64LegacyAllocRejectsInvalidFrame();
        std::cout << "\n";

        testIA64LegacyCallDecodedCountedLoop();
        std::cout << "\n";

        testIA64LegacyIndirectBranchExecution();
        std::cout << "\n";

        testIA64LegacyIndirectCallExecution();
        std::cout << "\n";

        testIA64PluginCallOutputInputs();
        std::cout << "\n";

        testIA64PluginNestedCallFrameRestoresArchitecturally();
        testIA64PluginCanonicalReturnRestoresCallFrame();
        testIA64PluginCallFramesSurviveLongSequentialCalls();
        std::cout << "\n";

        testIA64PluginIndirectBranchExecution();
        std::cout << "\n";

        testIA64PluginCanonicalKernelBranchExecution();
        std::cout << "\n";

        testIA64PluginEfiServiceThunkLinksReturn();
        std::cout << "\n";

        testIA64PluginEfiThunkReturnDoesNotPopOuterCallFrame();
        std::cout << "\n";

        testIA64PluginIndirectCallExecution();
        std::cout << "\n";

        testIA64PluginStackedPalBrandInfoDispatch();
        std::cout << "\n";

        testIA64PluginStackedPalIsNotAStaticConditionalCall();
        std::cout << "\n";

        testIA64PluginDirectCallWritesReturnBranchRegister();
        std::cout << "\n";

        testIA64PluginIndirectCallThroughB0WritesReturnBranchRegister();
        std::cout << "\n";

        testIA64PluginNullIndirectCallIgnoresDescriptorCandidate();
        std::cout << "\n";

        testIA64PluginGenericSuccessStubDoesNotProbeR8DescriptorCandidate();
        std::cout << "\n";

        testIA64PluginBranchRegisterMovesPreserveExactValues();
        std::cout << "\n";

        testIA64PluginIndirectCallThroughFunctionDescriptor();
        std::cout << "\n";

        testIA64PluginSyntheticEfiPlabelPreservesReturnLink();
        std::cout << "\n";

        testIA64PluginNestedLocateProtocolPreservesProtocolArgument();
        std::cout << "\n";

        testIA64PluginGetMemoryMapOutputWidths();
        std::cout << "\n";

        testIA64PluginIndirectCallRejectsInvalidDescriptorGp();
        std::cout << "\n";

        testIA64PluginDirectCallToFunctionDescriptor();
        std::cout << "\n";

        testIA64PluginFetchBundleRedirectsDescriptorToCode();
        std::cout << "\n";

        testIA64PluginFetchBundlePreservesSyntheticFirmwareBundle();
        std::cout << "\n";

        testIA64PluginZeroFilledFirmwareCallReturnsSuccess();
        std::cout << "\n";

        testIA64PluginNullFirmwareCallTransfersToZero();
        std::cout << "\n";

        testIA64PluginConsoleInputProtocolsAndPlabelDispatch();
        std::cout << "\n";

        testIA64PluginHandleProtocolReturnsLoadedImage();
        std::cout << "\n";

        testIA64PluginHandleProtocolReturnsSimpleFileSystem();
        std::cout << "\n";

        testIA64PluginHandleProtocolZeroGuidFallbacks();
        std::cout << "\n";

        testIA64PluginOpenVolumeReturnsRootFileProtocol();
        std::cout << "\n";

        testIA64PluginOpenVolumeUsesVmManagerBootImageHandoff();
        std::cout << "\n";

        testIA64PluginLocateHandleReturnsHandleList();
        std::cout << "\n";
        testIA64PluginInstallProtocolInterfaceSharesRegistry();
        std::cout << "\n";
        testIA64PluginFileProtocolOpenNoMediaIsSafe();
        std::cout << "\n";

        testIA64PluginTextOutputStringReturnsSuccess();
        std::cout << "\n";

        testIA64PluginAllocatePoolReturnsScratchBuffer();
        std::cout << "\n";

        testIA64PluginEfiPoolAllocationLifecycle();
        std::cout << "\n";

        testIA64PluginLoadImage();
        std::cout << "\n";

        testIA64PluginInitialEfiImageAllocation();
        std::cout << "\n";

        testIA64PluginEfiMirrorReservation();
        std::cout << "\n";

        testIA64PluginEfiBootServicesPlabelDispatch();
        std::cout << "\n";

        testIA64PluginAllocatePagesUsesSharedEfiMemoryMap();
        std::cout << "\n";

        testIA64PluginTplPairSemantics();
        std::cout << "\n";

        testIA64PluginTplDispatchUsesLoadedField();
        std::cout << "\n";

        testIA64PluginSetMemFillsExactRange();
        std::cout << "\n";

        testIA64PluginGetVariableBootVariables();
        std::cout << "\n";

        testIA64PluginTopLevelReturnHalts();
        std::cout << "\n";

        testIA64PluginOutOfBoundsLoadPreservesFaultingState();
        std::cout << "\n";

        testIA64PluginOutOfBoundsProbePreservesFaultingState();
        std::cout << "\n";

        testIA64PluginIndirectSelfCallExecution();
        std::cout << "\n";

        testIA64CPUWrapperDelegatesToPluginState();
        std::cout << "\n";

        testIA64MemoryPostIncrement();
        std::cout << "\n";

        testIA64MUnitBootLoadStoreDecode();
        std::cout << "\n";

        testIA64IUnitExtendDecode();
        std::cout << "\n";

        testStateDump();
        std::cout << "\n";
        
        testSharedMemory();
        std::cout << "\n";

        testIA64AdvancedLoadCheckRecovery();
        testIA64BreakMDecodeAndFaultDelivery();
        std::cout << "\n";
        
        std::cout << "=== All tests passed! ===\n";
        return 0;
        
    } catch (const std::exception& e) {
        std::cerr << "\n? Test failed with exception: " << e.what() << "\n";
        return 1;
    }
}
