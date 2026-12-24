#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

#include "elfdecoder.h"

namespace elf
{

/// Reads numbers one after another in the byte order and with the address size of a file.
///
/// Reading past the end throws std::out_of_range. It is the last line of defense: callers check the size
/// first.
class ByteReader
{
public:
    ByteReader(Bytes data, ByteOrder order, Class fileClass)
        : m_data(data)
        , m_order(order)
        , m_class(fileClass)
    {
    }

    [[nodiscard]] std::size_t remaining() const { return m_data.size(); }

    Bytes take(std::size_t size)
    {
        if(size > m_data.size())
        {
            throw std::out_of_range("read past the end of the data");
        }
        const Bytes result = m_data.first(size);
        m_data = m_data.subspan(size);
        return result;
    }

    std::uint8_t u8() { return take(1).front(); }
    std::uint16_t u16() { return static_cast<std::uint16_t>(number(2)); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(number(4)); }
    std::uint64_t u64() { return number(8); }

    /// An address, offset or size: 4 bytes in a 32-bit file, 8 bytes in a 64-bit one.
    std::uint64_t word() { return m_class == Class::Elf64 ? u64() : u32(); }

private:
    std::uint64_t number(std::size_t size)
    {
        const Bytes bytes = take(size);
        std::uint64_t result = 0;
        for(std::size_t i = 0; i < size; ++i)
        {
            const std::size_t position = m_order == ByteOrder::Big ? i : size - 1 - i;
            result = result << 8U | bytes[position];
        }
        return result;
    }

    Bytes m_data;
    ByteOrder m_order;
    Class m_class;
};

} // namespace elf
