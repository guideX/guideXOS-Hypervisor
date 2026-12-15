#pragma once

#include <cstdint>
#include <array>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace ia64 {

/**
* IMemory - Abstract interface for memory system operations
* 
* This interface provides abstraction for memory access, allowing:
* - Swapping between flat memory and paged memory implementations
* - Future integration with hardware memory (shared memory, mapped devices)
* - Plugin-style architecture for different memory models
* - Testing with mock memory implementations
* - Virtual to physical address translation layers
* - MMU integration with page mapping and permission checks
* - Memory access hooks for debugging and monitoring
* 
* Design Philosophy:
* - Simple, flat address space abstraction
* - Typed access for common data sizes
* - Bulk operations for efficiency
* - Bounds checking enforcement
* - Optional MMU for enhanced security and debugging
* 
* MMU Integration:
* - Implementations may include an MMU for address translation
* - Read/Write operations go through MMU hooks when enabled
* - Permission checks (read/write/execute) enforced at page level
* - Hooks allow monitoring and modification of memory accesses
* - MMU can be disabled for direct access (backward compatibility)
* 
* Future Extensions:
* - Multi-level page tables (IA-64 uses 4-level)
* - TLB simulation for performance modeling
* - Memory-mapped I/O regions
* - Cache simulation
* - DMA support
* - Shared memory between VMs
*/
class IMemory {
public:
    virtual ~IMemory() = default;

    // ========================================================================
    // Typed Memory Access (Template Methods - Can't be pure virtual)
    // ========================================================================
    // NOTE: These are implemented as non-virtual template methods that delegate
    // to virtual Read/Write methods. This is a common pattern for interface
    // design with templates.

    /**
     * Read a typed value from memory
     * @tparam T Type to read (uint8_t, uint32_t, uint64_t)
     * @param address Virtual address to read from
     * @return Value read from memory
     * @throws std::out_of_range if address is out of bounds
     */
    template<typename T>
    T read(uint64_t address) const {
        static_assert(
            std::is_same<T, uint8_t>::value ||
            std::is_same<T, uint32_t>::value ||
            std::is_same<T, uint64_t>::value,
            "IMemory::read<T> only supports uint8_t, uint32_t, uint64_t"
        );
        
        T value;
        Read(address, reinterpret_cast<uint8_t*>(&value), sizeof(T));
        return value;
    }

    /**
     * Write a typed value to memory
     * @tparam T Type to write (uint8_t, uint32_t, uint64_t)
     * @param address Virtual address to write to
     * @param value Value to write
     * @throws std::out_of_range if address is out of bounds
     */
    template<typename T>
    void write(uint64_t address, T value) {
        static_assert(
            std::is_same<T, uint8_t>::value ||
            std::is_same<T, uint32_t>::value ||
            std::is_same<T, uint64_t>::value,
            "IMemory::write<T> only supports uint8_t, uint32_t, uint64_t"
        );
        
        Write(address, reinterpret_cast<const uint8_t*>(&value), sizeof(T));
    }

    // ========================================================================
    // Raw Memory Access (Pure Virtual)
    // ========================================================================

    /**
     * Read raw bytes from memory
     * @param address Virtual address to read from
     * @param dest Destination buffer (must be at least 'size' bytes)
     * @param size Number of bytes to read
     * @throws std::out_of_range if range is out of bounds
     */
    virtual void Read(uint64_t address, uint8_t* dest, size_t size) const = 0;

    /**
     * Fetch instruction bytes from memory. Implementations with execute
     * permissions may override this operation; legacy memory providers retain
     * their historical behavior by using Read().
     */
    virtual void Fetch(uint64_t address, uint8_t* dest, size_t size) const {
        Read(address, dest, size);
    }

    /**
     * Read an ordinary scalar data value in guest little-endian byte order.
     * The access width must be 1, 2, 4, or 8 bytes. This is separate from
     * Fetch() so implementations can apply data-read policy independently
     * from instruction-execute policy.
     */
    virtual uint64_t ReadScalarLE(uint64_t address, size_t width) const {
        if (width != 1 && width != 2 && width != 4 && width != 8) {
            throw std::invalid_argument("Scalar memory width must be 1, 2, 4, or 8 bytes");
        }
        std::array<uint8_t, 8> bytes{};
        Read(address, bytes.data(), width);
        uint64_t value = 0;
        for (size_t index = 0; index < width; ++index) {
            value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
        }
        return value;
    }

    /**
     * Write an ordinary scalar value in guest little-endian byte order.
     * Production RAM implementations should validate the complete range and
     * all permissions before committing any bytes.
     */
    virtual void WriteScalarLE(uint64_t address, size_t width, uint64_t value) {
        if (width != 1 && width != 2 && width != 4 && width != 8) {
            throw std::invalid_argument("Scalar memory width must be 1, 2, 4, or 8 bytes");
        }
        std::array<uint8_t, 8> bytes{};
        for (size_t index = 0; index < width; ++index) {
            bytes[index] = static_cast<uint8_t>(value >> (index * 8));
        }
        Write(address, bytes.data(), width);
    }

    /**
     * Write raw bytes to memory
     * @param address Virtual address to write to
     * @param src Source buffer (must contain at least 'size' bytes)
     * @param size Number of bytes to write
     * @throws std::out_of_range if range is out of bounds
     */
    virtual void Write(uint64_t address, const uint8_t* src, size_t size) = 0;

    // ========================================================================
    // Bulk Operations
    // ========================================================================

    /**
     * Load a buffer of data into memory
     * @param address Virtual address to start loading at
     * @param buffer Pointer to source data
     * @param size Number of bytes to load
     * @throws std::out_of_range if range is out of bounds
     */
    virtual void loadBuffer(uint64_t address, const uint8_t* buffer, size_t size) = 0;

    /**
     * Load a buffer of data into memory (vector overload)
     * @param address Virtual address to start loading at
     * @param buffer Source data vector
     * @throws std::out_of_range if range is out of bounds
     */
    virtual void loadBuffer(uint64_t address, const std::vector<uint8_t>& buffer) = 0;

    // ========================================================================
    // Memory Management
    // ========================================================================

    /**
     * Get total memory size
     * @return Size in bytes
     */
    virtual size_t GetTotalSize() const = 0;

    /**
     * Clear all memory to zero
     */
    virtual void Clear() = 0;

    /**
     * Get direct read-only access to memory (for advanced use)
     * WARNING: Implementation-specific. May return nullptr for paged memory.
     * @return Pointer to memory data, or nullptr if not supported
     */
    virtual const uint8_t* GetRawData() const = 0;

protected:
    // Protected constructor - interface cannot be instantiated directly
    IMemory() = default;

    // Prevent copying and moving of interface
    IMemory(const IMemory&) = delete;
    IMemory& operator=(const IMemory&) = delete;
    IMemory(IMemory&&) = delete;
    IMemory& operator=(IMemory&&) = delete;
};

} // namespace ia64
