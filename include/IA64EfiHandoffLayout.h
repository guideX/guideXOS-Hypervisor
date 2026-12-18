#pragma once

#include <cstdint>

namespace ia64 {

struct EfiHandoffLayout {
    uint64_t base = 0;
    uint64_t end = 0;
    uint64_t configurationTableAddr = 0;
    uint64_t salSystemTableAddr = 0;
    uint64_t salProcedureCodeAddr = 0;
    uint64_t palProcedureCodeAddr = 0;
    uint64_t salGlobalPointerAddr = 0;
    uint64_t rsdpAddr = 0;
    uint64_t rsdtAddr = 0;
    uint64_t xsdtAddr = 0;
    uint64_t madtAddr = 0;
    uint64_t fadtAddr = 0;
    uint64_t facsAddr = 0;
    uint64_t dsdtAddr = 0;
    uint64_t acpiReclaimBase = 0;
    uint64_t acpiReclaimEnd = 0;
    uint64_t acpiNvsBase = 0;
    uint64_t acpiNvsEnd = 0;
    uint64_t runtimeServicesAddr = 0;
    uint64_t bootServicesAddr = 0;
    uint64_t firmwareVendorAddr = 0;
    uint64_t bootImageMetadataAddr = 0;
    uint64_t openVolumeStubCodeAddr = 0;
    uint64_t openVolumeStubDescAddr = 0;
    uint64_t loadedImageProtocolAddr = 0;
    uint64_t simpleFileSystemProtocolAddr = 0;
    uint64_t rootFileProtocolAddr = 0;
    uint64_t textOutputProtocolAddr = 0;
    uint64_t textOutputModeAddr = 0;
    uint64_t textOutputStringStubCodeAddr = 0;
    uint64_t textOutputStringStubDescAddr = 0;
    uint64_t textOutputQueryModeStubCodeAddr = 0;
    uint64_t textOutputQueryModeStubDescAddr = 0;
    uint64_t fileOpenStubCodeAddr = 0;
    uint64_t fileOpenStubDescAddr = 0;
    uint64_t fileCloseStubCodeAddr = 0;
    uint64_t fileCloseStubDescAddr = 0;
    uint64_t fileReadStubCodeAddr = 0;
    uint64_t fileReadStubDescAddr = 0;
    uint64_t fileGetPositionStubCodeAddr = 0;
    uint64_t fileGetPositionStubDescAddr = 0;
    uint64_t fileSetPositionStubCodeAddr = 0;
    uint64_t fileSetPositionStubDescAddr = 0;
    uint64_t fileGetInfoStubCodeAddr = 0;
    uint64_t fileGetInfoStubDescAddr = 0;
    uint64_t locateHandleStubCodeAddr = 0;
    uint64_t locateHandleStubDescAddr = 0;
    uint64_t locateProtocolStubCodeAddr = 0;
    uint64_t locateProtocolStubDescAddr = 0;
    uint64_t getMemoryMapStubCodeAddr = 0;
    uint64_t getMemoryMapStubDescAddr = 0;
    uint64_t exitBootServicesStubCodeAddr = 0;
    uint64_t exitBootServicesStubDescAddr = 0;
    uint64_t loadImageStubCodeAddr = 0;
    uint64_t loadImageStubDescAddr = 0;
    uint64_t startImageStubCodeAddr = 0;
    uint64_t startImageStubDescAddr = 0;
    uint64_t setMemStubCodeAddr = 0;
    uint64_t setMemStubDescAddr = 0;
    uint64_t simpleTextInputProtocolAddr = 0;
    uint64_t simpleTextInputExProtocolAddr = 0;
    uint64_t consoleInputEventAddr = 0;
    uint64_t inputResetStubCodeAddr = 0;
    uint64_t inputResetStubDescAddr = 0;
    uint64_t inputReadKeyStrokeStubCodeAddr = 0;
    uint64_t inputReadKeyStrokeStubDescAddr = 0;
    uint64_t inputReadKeyStrokeExStubCodeAddr = 0;
    uint64_t inputReadKeyStrokeExStubDescAddr = 0;
    uint64_t inputRegisterKeyNotifyStubCodeAddr = 0;
    uint64_t inputRegisterKeyNotifyStubDescAddr = 0;
    uint64_t inputUnregisterKeyNotifyStubCodeAddr = 0;
    uint64_t inputUnregisterKeyNotifyStubDescAddr = 0;
    uint64_t waitForEventStubCodeAddr = 0;
    uint64_t waitForEventStubDescAddr = 0;
    uint64_t checkEventStubCodeAddr = 0;
    uint64_t checkEventStubDescAddr = 0;
    uint64_t loadedImageFilePathAddr = 0;
    uint64_t loadedImageLoadOptionsAddr = 0;
    uint64_t getVariableStubCodeAddr = 0;
    uint64_t getVariableStubDescAddr = 0;
    uint64_t allocatePoolStubCodeAddr = 0;
    uint64_t allocatePoolStubDescAddr = 0;
    uint64_t handleProtocolStubCodeAddr = 0;
    uint64_t handleProtocolStubDescAddr = 0;
    uint64_t unsupportedStubCodeAddr = 0;
    uint64_t unsupportedStubDescAddr = 0;
    uint64_t successStubCodeAddr = 0;
    uint64_t successStubDescAddr = 0;
};

constexpr uint64_t kEfiPageSize = 0x1000ULL;
constexpr uint64_t kEfiStackSize = 0x40000ULL;
constexpr uint64_t kEfiStackGuard = 0x10000ULL;
constexpr uint64_t kEfiHandoffRegionSpan = 0x200000ULL;
constexpr uint64_t kEfiLowMemoryFloor = 0x100000ULL;

constexpr uint64_t kEfiRuntimeServicesOffset = 0x400ULL;
constexpr uint64_t kEfiBootServicesOffset = 0x800ULL;
constexpr uint64_t kEfiFirmwareVendorOffset = 0xC00ULL;
constexpr uint64_t kEfiConfigurationTableOffset = 0x2000ULL;
constexpr uint64_t kEfiSalSystemTableOffset = 0x2040ULL;
constexpr uint64_t kEfiSalProcedureCodeOffset = 0x2140ULL;
constexpr uint64_t kEfiPalProcedureCodeOffset = 0x2180ULL;
constexpr uint64_t kEfiSalGlobalPointerOffset = 0x21C0ULL;
// ACPI reclaimable table bytes occupy their own page, separate from the
// PAL/SAL and EFI configuration-table page. The mutable FACS has an ACPI NVS
// page so it remains available after EFI boot services exit.
constexpr uint64_t kEfiAcpiReclaimOffset = 0x3000ULL;
constexpr uint64_t kEfiAcpiReclaimSize = kEfiPageSize;
constexpr uint64_t kEfiAcpiNvsOffset = 0x4000ULL;
constexpr uint64_t kEfiAcpiNvsSize = kEfiPageSize;
constexpr uint64_t kEfiRsdpOffset = kEfiAcpiReclaimOffset;
constexpr uint64_t kEfiRsdtOffset = 0x3040ULL;
// The fixed-hardware profile adds an I/O SAPIC entry to the MADT.
constexpr uint64_t kEfiMadtOffset = 0x3300ULL;
constexpr uint64_t kEfiXsdtOffset = 0x30C0ULL;
constexpr uint64_t kEfiFadtOffset = 0x3100ULL;
constexpr uint64_t kEfiDsdtOffset = 0x3200ULL;
constexpr uint64_t kEfiFacsOffset = kEfiAcpiNvsOffset;
constexpr uint64_t kEfiBootImageMetadataOffset = 0x1D00ULL;
constexpr uint64_t kEfiOpenVolumeStubCodeOffset = 0xC80ULL;
constexpr uint64_t kEfiOpenVolumeStubDescOffset = 0xCC0ULL;
constexpr uint64_t kEfiLoadedImageProtocolOffset = 0xD00ULL;
constexpr uint64_t kEfiGetVariableStubDescOffset = 0xDC0ULL;
constexpr uint64_t kEfiAllocatePoolStubDescOffset = 0xE40ULL;
constexpr uint64_t kEfiHandleProtocolStubDescOffset = 0xEC0ULL;
constexpr uint64_t kEfiUnsupportedStubDescOffset = 0xF40ULL;
constexpr uint64_t kEfiSuccessStubDescOffset = 0xFC0ULL;
constexpr uint64_t kEfiSimpleFileSystemProtocolOffset = 0x1000ULL;
constexpr uint64_t kEfiRootFileProtocolOffset = 0x1040ULL;
constexpr uint64_t kEfiTextOutputProtocolOffset = 0x1200ULL;
constexpr uint64_t kEfiTextOutputModeOffset = 0x1260ULL;
constexpr uint64_t kEfiTextOutputStringStubCodeOffset = 0x1280ULL;
constexpr uint64_t kEfiTextOutputStringStubDescOffset = 0x12C0ULL;
constexpr uint64_t kEfiTextOutputQueryModeStubCodeOffset = 0x1F00ULL;
constexpr uint64_t kEfiTextOutputQueryModeStubDescOffset = 0x1F40ULL;
constexpr uint64_t kEfiLoadedImageFilePathOffset = 0x1300ULL;
constexpr uint64_t kEfiLoadedImageLoadOptionsOffset = 0x1340ULL;
constexpr uint64_t kEfiFileOpenStubCodeOffset = 0x1400ULL;
constexpr uint64_t kEfiFileOpenStubDescOffset = 0x1440ULL;
constexpr uint64_t kEfiFileCloseStubCodeOffset = 0x1480ULL;
constexpr uint64_t kEfiFileCloseStubDescOffset = 0x14C0ULL;
constexpr uint64_t kEfiFileReadStubCodeOffset = 0x1500ULL;
constexpr uint64_t kEfiFileReadStubDescOffset = 0x1540ULL;
constexpr uint64_t kEfiFileGetPositionStubCodeOffset = 0x1580ULL;
constexpr uint64_t kEfiFileGetPositionStubDescOffset = 0x15C0ULL;
constexpr uint64_t kEfiFileSetPositionStubCodeOffset = 0x1600ULL;
constexpr uint64_t kEfiFileSetPositionStubDescOffset = 0x1640ULL;
constexpr uint64_t kEfiFileGetInfoStubCodeOffset = 0x1680ULL;
constexpr uint64_t kEfiFileGetInfoStubDescOffset = 0x16C0ULL;
constexpr uint64_t kEfiLocateHandleStubCodeOffset = 0x1700ULL;
constexpr uint64_t kEfiLocateHandleStubDescOffset = 0x1740ULL;
constexpr uint64_t kEfiLocateProtocolStubCodeOffset = 0x1780ULL;
constexpr uint64_t kEfiLocateProtocolStubDescOffset = 0x17C0ULL;
constexpr uint64_t kEfiGetMemoryMapStubCodeOffset = 0x1800ULL;
constexpr uint64_t kEfiGetMemoryMapStubDescOffset = 0x1840ULL;
constexpr uint64_t kEfiExitBootServicesStubCodeOffset = 0x1880ULL;
constexpr uint64_t kEfiExitBootServicesStubDescOffset = 0x18C0ULL;
constexpr uint64_t kEfiLoadImageStubCodeOffset = 0x1900ULL;
constexpr uint64_t kEfiLoadImageStubDescOffset = 0x1940ULL;
constexpr uint64_t kEfiStartImageStubCodeOffset = 0x1980ULL;
constexpr uint64_t kEfiStartImageStubDescOffset = 0x19C0ULL;
constexpr uint64_t kEfiSetMemStubCodeOffset = 0x1A00ULL;
constexpr uint64_t kEfiSetMemStubDescOffset = 0x1A40ULL;
constexpr uint64_t kEfiSimpleTextInputProtocolOffset = 0x1A80ULL;
constexpr uint64_t kEfiSimpleTextInputExProtocolOffset = 0x1AA0ULL;
constexpr uint64_t kEfiConsoleInputEventOffset = 0x1AE0ULL;
constexpr uint64_t kEfiInputResetStubCodeOffset = 0x1B00ULL;
constexpr uint64_t kEfiInputResetStubDescOffset = 0x1B40ULL;
constexpr uint64_t kEfiInputReadKeyStrokeStubCodeOffset = 0x1B80ULL;
constexpr uint64_t kEfiInputReadKeyStrokeStubDescOffset = 0x1BC0ULL;
constexpr uint64_t kEfiInputReadKeyStrokeExStubCodeOffset = 0x1C00ULL;
constexpr uint64_t kEfiInputReadKeyStrokeExStubDescOffset = 0x1C40ULL;
constexpr uint64_t kEfiInputRegisterKeyNotifyStubCodeOffset = 0x1C80ULL;
constexpr uint64_t kEfiInputRegisterKeyNotifyStubDescOffset = 0x1CC0ULL;
constexpr uint64_t kEfiInputUnregisterKeyNotifyStubCodeOffset = 0x1CA0ULL;
constexpr uint64_t kEfiInputUnregisterKeyNotifyStubDescOffset = 0x1CE0ULL;
constexpr uint64_t kEfiWaitForEventStubCodeOffset = 0x1D40ULL;
constexpr uint64_t kEfiWaitForEventStubDescOffset = 0x1D80ULL;
constexpr uint64_t kEfiCheckEventStubCodeOffset = 0x1DC0ULL;
constexpr uint64_t kEfiCheckEventStubDescOffset = 0x1E00ULL;
constexpr uint64_t kEfiGetVariableStubCodeOffset = 0xD80ULL;
constexpr uint64_t kEfiAllocatePoolStubCodeOffset = 0xE00ULL;
constexpr uint64_t kEfiHandleProtocolStubCodeOffset = 0xE80ULL;
constexpr uint64_t kEfiUnsupportedStubCodeOffset = 0xF00ULL;
constexpr uint64_t kEfiSuccessStubCodeOffset = 0xF80ULL;

inline uint64_t efiAlignDown(uint64_t value, uint64_t alignment) {
    return alignment == 0 ? value : (value & ~(alignment - 1ULL));
}

inline uint64_t efiAlignUp(uint64_t value, uint64_t alignment) {
    if (alignment == 0) {
        return value;
    }
    return efiAlignDown(value + alignment - 1ULL, alignment);
}

inline bool tryComputeEfiHandoffLayout(uint64_t guestMemorySize, EfiHandoffLayout& layout) {
    layout = {};
    if (guestMemorySize == 0) {
        return false;
    }

    if (guestMemorySize <= kEfiLowMemoryFloor + kEfiStackSize + kEfiStackGuard + kEfiHandoffRegionSpan) {
        return false;
    }

    const uint64_t stackTop = efiAlignDown(guestMemorySize - kEfiStackGuard, 16ULL);
    if (stackTop <= kEfiStackSize) {
        return false;
    }
    const uint64_t stackBase = stackTop - kEfiStackSize;
    if (stackBase <= kEfiHandoffRegionSpan) {
        return false;
    }

    const uint64_t base = efiAlignDown(stackBase - kEfiHandoffRegionSpan, kEfiPageSize);
    if (base < kEfiLowMemoryFloor) {
        return false;
    }
    if (base + kEfiHandoffRegionSpan > stackBase) {
        return false;
    }

    layout.base = base;
    layout.end = base + kEfiHandoffRegionSpan;
    layout.configurationTableAddr = base + kEfiConfigurationTableOffset;
    layout.salSystemTableAddr = base + kEfiSalSystemTableOffset;
    layout.salProcedureCodeAddr = base + kEfiSalProcedureCodeOffset;
    layout.palProcedureCodeAddr = base + kEfiPalProcedureCodeOffset;
    layout.salGlobalPointerAddr = base + kEfiSalGlobalPointerOffset;
    layout.rsdpAddr = base + kEfiRsdpOffset;
    layout.rsdtAddr = base + kEfiRsdtOffset;
    layout.xsdtAddr = base + kEfiXsdtOffset;
    layout.madtAddr = base + kEfiMadtOffset;
    layout.fadtAddr = base + kEfiFadtOffset;
    layout.facsAddr = base + kEfiFacsOffset;
    layout.dsdtAddr = base + kEfiDsdtOffset;
    layout.acpiReclaimBase = base + kEfiAcpiReclaimOffset;
    layout.acpiReclaimEnd = layout.acpiReclaimBase + kEfiAcpiReclaimSize;
    layout.acpiNvsBase = base + kEfiAcpiNvsOffset;
    layout.acpiNvsEnd = layout.acpiNvsBase + kEfiAcpiNvsSize;
    layout.runtimeServicesAddr = base + kEfiRuntimeServicesOffset;
    layout.bootServicesAddr = base + kEfiBootServicesOffset;
    layout.firmwareVendorAddr = base + kEfiFirmwareVendorOffset;
    layout.bootImageMetadataAddr = base + kEfiBootImageMetadataOffset;
    layout.openVolumeStubCodeAddr = base + kEfiOpenVolumeStubCodeOffset;
    layout.openVolumeStubDescAddr = base + kEfiOpenVolumeStubDescOffset;
    layout.loadedImageProtocolAddr = base + kEfiLoadedImageProtocolOffset;
    layout.simpleFileSystemProtocolAddr = base + kEfiSimpleFileSystemProtocolOffset;
    layout.rootFileProtocolAddr = base + kEfiRootFileProtocolOffset;
    layout.textOutputProtocolAddr = base + kEfiTextOutputProtocolOffset;
    layout.textOutputModeAddr = base + kEfiTextOutputModeOffset;
    layout.textOutputStringStubCodeAddr = base + kEfiTextOutputStringStubCodeOffset;
    layout.textOutputStringStubDescAddr = base + kEfiTextOutputStringStubDescOffset;
    layout.textOutputQueryModeStubCodeAddr = base + kEfiTextOutputQueryModeStubCodeOffset;
    layout.textOutputQueryModeStubDescAddr = base + kEfiTextOutputQueryModeStubDescOffset;
    layout.fileOpenStubCodeAddr = base + kEfiFileOpenStubCodeOffset;
    layout.fileOpenStubDescAddr = base + kEfiFileOpenStubDescOffset;
    layout.fileCloseStubCodeAddr = base + kEfiFileCloseStubCodeOffset;
    layout.fileCloseStubDescAddr = base + kEfiFileCloseStubDescOffset;
    layout.fileReadStubCodeAddr = base + kEfiFileReadStubCodeOffset;
    layout.fileReadStubDescAddr = base + kEfiFileReadStubDescOffset;
    layout.fileGetPositionStubCodeAddr = base + kEfiFileGetPositionStubCodeOffset;
    layout.fileGetPositionStubDescAddr = base + kEfiFileGetPositionStubDescOffset;
    layout.fileSetPositionStubCodeAddr = base + kEfiFileSetPositionStubCodeOffset;
    layout.fileSetPositionStubDescAddr = base + kEfiFileSetPositionStubDescOffset;
    layout.fileGetInfoStubCodeAddr = base + kEfiFileGetInfoStubCodeOffset;
    layout.fileGetInfoStubDescAddr = base + kEfiFileGetInfoStubDescOffset;
    layout.locateHandleStubCodeAddr = base + kEfiLocateHandleStubCodeOffset;
    layout.locateHandleStubDescAddr = base + kEfiLocateHandleStubDescOffset;
    layout.locateProtocolStubCodeAddr = base + kEfiLocateProtocolStubCodeOffset;
    layout.locateProtocolStubDescAddr = base + kEfiLocateProtocolStubDescOffset;
    layout.getMemoryMapStubCodeAddr = base + kEfiGetMemoryMapStubCodeOffset;
    layout.getMemoryMapStubDescAddr = base + kEfiGetMemoryMapStubDescOffset;
    layout.exitBootServicesStubCodeAddr = base + kEfiExitBootServicesStubCodeOffset;
    layout.exitBootServicesStubDescAddr = base + kEfiExitBootServicesStubDescOffset;
    layout.loadImageStubCodeAddr = base + kEfiLoadImageStubCodeOffset;
    layout.loadImageStubDescAddr = base + kEfiLoadImageStubDescOffset;
    layout.startImageStubCodeAddr = base + kEfiStartImageStubCodeOffset;
    layout.startImageStubDescAddr = base + kEfiStartImageStubDescOffset;
    layout.setMemStubCodeAddr = base + kEfiSetMemStubCodeOffset;
    layout.setMemStubDescAddr = base + kEfiSetMemStubDescOffset;
    layout.simpleTextInputProtocolAddr = base + kEfiSimpleTextInputProtocolOffset;
    layout.simpleTextInputExProtocolAddr = base + kEfiSimpleTextInputExProtocolOffset;
    layout.consoleInputEventAddr = base + kEfiConsoleInputEventOffset;
    layout.inputResetStubCodeAddr = base + kEfiInputResetStubCodeOffset;
    layout.inputResetStubDescAddr = base + kEfiInputResetStubDescOffset;
    layout.inputReadKeyStrokeStubCodeAddr = base + kEfiInputReadKeyStrokeStubCodeOffset;
    layout.inputReadKeyStrokeStubDescAddr = base + kEfiInputReadKeyStrokeStubDescOffset;
    layout.inputReadKeyStrokeExStubCodeAddr = base + kEfiInputReadKeyStrokeExStubCodeOffset;
    layout.inputReadKeyStrokeExStubDescAddr = base + kEfiInputReadKeyStrokeExStubDescOffset;
    layout.inputRegisterKeyNotifyStubCodeAddr = base + kEfiInputRegisterKeyNotifyStubCodeOffset;
    layout.inputRegisterKeyNotifyStubDescAddr = base + kEfiInputRegisterKeyNotifyStubDescOffset;
    layout.inputUnregisterKeyNotifyStubCodeAddr = base + kEfiInputUnregisterKeyNotifyStubCodeOffset;
    layout.inputUnregisterKeyNotifyStubDescAddr = base + kEfiInputUnregisterKeyNotifyStubDescOffset;
    layout.waitForEventStubCodeAddr = base + kEfiWaitForEventStubCodeOffset;
    layout.waitForEventStubDescAddr = base + kEfiWaitForEventStubDescOffset;
    layout.checkEventStubCodeAddr = base + kEfiCheckEventStubCodeOffset;
    layout.checkEventStubDescAddr = base + kEfiCheckEventStubDescOffset;
    layout.loadedImageFilePathAddr = base + kEfiLoadedImageFilePathOffset;
    layout.loadedImageLoadOptionsAddr = base + kEfiLoadedImageLoadOptionsOffset;
    layout.getVariableStubCodeAddr = base + kEfiGetVariableStubCodeOffset;
    layout.getVariableStubDescAddr = base + kEfiGetVariableStubDescOffset;
    layout.allocatePoolStubCodeAddr = base + kEfiAllocatePoolStubCodeOffset;
    layout.allocatePoolStubDescAddr = base + kEfiAllocatePoolStubDescOffset;
    layout.handleProtocolStubCodeAddr = base + kEfiHandleProtocolStubCodeOffset;
    layout.handleProtocolStubDescAddr = base + kEfiHandleProtocolStubDescOffset;
    layout.unsupportedStubCodeAddr = base + kEfiUnsupportedStubCodeOffset;
    layout.unsupportedStubDescAddr = base + kEfiUnsupportedStubDescOffset;
    layout.successStubCodeAddr = base + kEfiSuccessStubCodeOffset;
    layout.successStubDescAddr = base + kEfiSuccessStubDescOffset;
    return true;
}

} // namespace ia64
