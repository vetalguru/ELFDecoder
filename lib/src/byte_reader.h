#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>

#include "elfdecoder.h"

namespace elf
{

/// Reads numbers one after another in the byte order and with the address size of a file.
///
/// Reading past the end throws std::out_of_range. Callers check the size first, except where a table has
/// parts of any length: there they catch it.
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

    /// A number of any length in the LEB128 encoding. Bits that do not fit are lost.
    std::uint64_t uleb128()
    {
        std::uint64_t result = 0;
        unsigned shift = 0;
        std::uint8_t byte = 0x80;
        while((byte & 0x80U) != 0)
        {
            byte = u8();
            result |= shift < 64 ? std::uint64_t{byte & 0x7fU} << shift : 0;
            shift += 7;
        }
        return result;
    }

    /// The same with a sign.
    std::int64_t sleb128()
    {
        std::uint64_t result = 0;
        unsigned shift = 0;
        std::uint8_t byte = 0x80;
        while((byte & 0x80U) != 0)
        {
            byte = u8();
            result |= shift < 64 ? std::uint64_t{byte & 0x7fU} << shift : 0;
            shift += 7;
        }
        result |= shift < 64 && (byte & 0x40U) != 0 ? ~std::uint64_t{0} << shift : 0;
        return static_cast<std::int64_t>(result);
    }

    /// Characters up to a zero byte.
    std::string_view text()
    {
        const auto end = std::ranges::find(m_data, std::uint8_t{0});
        const Bytes bytes = take(static_cast<std::size_t>(end - m_data.begin()));
        take(1);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as characters
        return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }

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
