#include "memory.h"
#include "BootStageTrace.h"
#include <algorithm>
#include <sstream>
#include <iomanip>

namespace ia64 {

Memory::Memory(size_t size, bool enableMMU, size_t pageSize)
    : data_(size, 0)
    , mmu_(std::make_unique<MMU>(pageSize, enableMMU))
{
    if (size == 0) {
        throw std::invalid_argument("Memory size cannot be zero");
    }

    // Create identity mapping for entire memory range
    // This allows MMU to work transparently with existing code
    // All memory is mapped as read/write/execute by default
    if (enableMMU) {
        mmu_->MapIdentityRange(0, size, PermissionFlags::READ_WRITE_EXECUTE);
    }
}

void Memory::loadBuffer(uint64_t address, const uint8_t* buffer, size_t size) {
    if (size == 0) {
        return; // Nothing to load
    }
    
    if (buffer == nullptr) {
        throw std::invalid_argument("Buffer pointer cannot be null");
    }
    
    checkBounds(address, size);
    std::memcpy(&data_[address], buffer, size);
}

void Memory::loadBuffer(uint64_t address, const std::vector<uint8_t>& buffer) {
    loadBuffer(address, buffer.data(), buffer.size());
}

void Memory::Read(uint64_t address, uint8_t* dest, size_t size) const {
    if (size == 0) {
        return; // Nothing to read
    }
    
    if (dest == nullptr) {
        throw std::invalid_argument("Destination pointer cannot be null");
    }

    if (tryDeviceRead(address, dest, size)) {
        return;
    }

    const uint64_t memorySize = static_cast<uint64_t>(data_.size());
    if (address >= memorySize || static_cast<uint64_t>(size) > memorySize - address) {
        std::ostringstream ctx;
        ctx << "access=read"
            << " address=" << BootStageTrace::Hex(address)
            << " size=" << BootStageTrace::Hex(size)
            << " guestMemorySize=" << BootStageTrace::Hex(memorySize);
        BootStageTrace::EventOnce("FIRST_MEMORY_ACCESS_OUTSIDE_NORMAL_RANGE", ctx.str());
    }
    
    // Use MMU-aware read
    mmuRead(address, dest, size);
}

void Memory::Write(uint64_t address, const uint8_t* src, size_t size) {
    if (size == 0) {
        return; // Nothing to write
    }
    
    if (src == nullptr) {
        throw std::invalid_argument("Source pointer cannot be null");
    }

    if (tryDeviceWrite(address, src, size)) {
        return;
    }

    const uint64_t memorySize = static_cast<uint64_t>(data_.size());
    if (address >= memorySize || static_cast<uint64_t>(size) > memorySize - address) {
        std::ostringstream ctx;
        ctx << "access=write"
            << " address=" << BootStageTrace::Hex(address)
            << " size=" << BootStageTrace::Hex(size)
            << " guestMemorySize=" << BootStageTrace::Hex(memorySize);
        BootStageTrace::EventOnce("FIRST_MEMORY_ACCESS_OUTSIDE_NORMAL_RANGE", ctx.str());
    }
    
    // Use MMU-aware write
    mmuWrite(address, src, size);
}

void Memory::RegisterDevice(IMemoryMappedDevice* device) {
    if (device == nullptr) {
        throw std::invalid_argument("Device pointer cannot be null");
    }

    for (IMemoryMappedDevice* existing : devices_) {
        if (existing == device) {
            return;
        }

        const uint64_t existingBase = existing->GetBaseAddress();
        const uint64_t existingEnd = existingBase + static_cast<uint64_t>(existing->GetSize());
        const uint64_t deviceBase = device->GetBaseAddress();
        const uint64_t deviceEnd = deviceBase + static_cast<uint64_t>(device->GetSize());

        if (deviceBase < existingEnd && existingBase < deviceEnd) {
            throw std::invalid_argument("Memory-mapped device range overlaps an existing device");
        }
    }

    devices_.push_back(device);
}

bool Memory::UnregisterDevice(IMemoryMappedDevice* device) {
    const auto it = std::find(devices_.begin(), devices_.end(), device);
    if (it == devices_.end()) {
        return false;
    }

    devices_.erase(it);
    return true;
}

void Memory::Clear() {
    std::fill(data_.begin(), data_.end(), static_cast<uint8_t>(0));
}

MemorySnapshot Memory::CreateSnapshot() const {
    MemorySnapshot snapshot;
    snapshot.data = data_;
    snapshot.pageTable = mmu_->GetPageTable();
    snapshot.mmuEnabled = mmu_->IsEnabled();
    return snapshot;
}

void Memory::RestoreSnapshot(const MemorySnapshot& snapshot) {
    if (snapshot.data.size() != data_.size()) {
        throw std::invalid_argument("Memory snapshot size mismatch");
    }

    data_ = snapshot.data;
    mmu_->RestorePageTable(snapshot.pageTable);
    mmu_->SetEnabled(snapshot.mmuEnabled);
}

void Memory::checkBounds(uint64_t address, size_t size) const {
    const uint64_t memorySize = static_cast<uint64_t>(data_.size());

    if (address >= memorySize) {
        std::ostringstream oss;
        oss << "Memory address 0x" << std::hex << address 
            << " out of bounds (size: 0x" << memorySize << ")";
        throw std::out_of_range(oss.str());
    }
    
    if (static_cast<uint64_t>(size) > memorySize - address) {
        std::ostringstream oss;
        oss << "Memory access at 0x" << std::hex << address 
            << " with size 0x" << size 
            << " exceeds bounds (max: 0x" << memorySize << ")";
        throw std::out_of_range(oss.str());
    }
}

namespace {
struct MemorySpan {
    uint64_t virtualAddress;
    uint64_t physicalAddress;
    size_t size;
};

std::vector<MemorySpan> checkedSpans(const MMU& mmu, uint64_t address, size_t size,
                                     size_t physicalSize, MemoryAccessType access) {
    std::vector<MemorySpan> spans;
    const uint64_t pageSize = mmu.GetPageSize();
    while (size != 0) {
        const size_t count = static_cast<size_t>(std::min<uint64_t>(size, pageSize - (address % pageSize)));
        mmu.CheckPermissionOrThrow(address, access);
        const uint64_t physical = mmu.TranslateAddress(address);
        if (physical >= physicalSize || count > physicalSize - physical)
            throw std::out_of_range("Translated memory span exceeds physical bounds");
        spans.push_back({address, physical, count});
        size -= count;
        if (size != 0) address += count;
    }
    return spans;
}
} // namespace

void Memory::mmuRead(uint64_t address, uint8_t* dest, size_t size) const {
    checkBounds(address, size);
    if (!mmu_->IsEnabled()) {
        std::memcpy(dest, &data_[address], size);
        return;
    }
    try {
        const auto spans = checkedSpans(*mmu_, address, size, data_.size(), MemoryAccessType::READ);
        size_t offset = 0;
        for (const auto& span : spans) {
            if (!mmu_->InvokeReadHooks(span.virtualAddress, span.physicalAddress, span.size, dest + offset))
                throw std::runtime_error("Memory read denied by hook");
            offset += span.size;
        }
        offset = 0;
        for (const auto& span : spans) {
            std::memcpy(dest + offset, &data_[span.physicalAddress], span.size);
            offset += span.size;
        }
    } catch (const PageFault& fault) {
        MMU::LogPageFault(fault);
        throw;
    }
}

void Memory::mmuWrite(uint64_t address, const uint8_t* src, size_t size) {
    checkBounds(address, size);
    if (!mmu_->IsEnabled()) {
        std::memcpy(&data_[address], src, size);
        return;
    }
    try {
        const auto spans = checkedSpans(*mmu_, address, size, data_.size(), MemoryAccessType::WRITE);
        // Hooks may edit the bytes. Stage them so a rejected later span cannot
        // leave an earlier ordinary-RAM span modified.
        std::vector<uint8_t> staged(src, src + size);
        size_t offset = 0;
        for (const auto& span : spans) {
            if (!mmu_->InvokeWriteHooks(span.virtualAddress, span.physicalAddress, span.size, staged.data() + offset))
                throw std::runtime_error("Memory write denied by hook");
            offset += span.size;
        }
        offset = 0;
        for (const auto& span : spans) {
            std::memcpy(&data_[span.physicalAddress], staged.data() + offset, span.size);
            offset += span.size;
        }
    } catch (const PageFault& fault) {
        MMU::LogPageFault(fault);
        throw;
    }
}

bool Memory::tryDeviceRead(uint64_t address, uint8_t* dest, size_t size) const {
    for (IMemoryMappedDevice* device : devices_) {
        if (device != nullptr && device->HandlesRange(address, size)) {
            return device->Read(address, dest, size);
        }
    }

    return false;
}

bool Memory::tryDeviceWrite(uint64_t address, const uint8_t* src, size_t size) {
    for (IMemoryMappedDevice* device : devices_) {
        if (device != nullptr && device->HandlesRange(address, size)) {
            return device->Write(address, src, size);
        }
    }

    return false;
}

} // namespace ia64
