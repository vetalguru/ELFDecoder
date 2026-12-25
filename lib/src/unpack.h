#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "elfdecoder.h"

/// Decompression of the two formats that the standard has for sections. The formats are open, so it is done
/// here: the library needs nothing but the standard one.
namespace elf
{

/// Compressed data that cannot be unpacked. The text says why.
class UnpackError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/// Unpacks zlib data (RFC 1950 and 1951) that is `size` bytes long when unpacked. Throws UnpackError if it is
/// not or if the data is damaged.
std::vector<std::uint8_t> unpackZlib(Bytes data, std::size_t size);

/// The same for Zstandard data (RFC 8878).
std::vector<std::uint8_t> unpackZstd(Bytes data, std::size_t size);

/// Unpacked data with a limit, which decompressors append to.
class Output
{
public:
    explicit Output(std::size_t limit)
        : m_limit(limit)
    {
    }

    [[nodiscard]] std::size_t size() const { return m_data.size(); }
    [[nodiscard]] Bytes from(std::size_t start) const { return Bytes(m_data).subspan(start); }

    void append(std::uint8_t byte)
    {
        check(1);
        m_data.push_back(byte);
    }

    void append(Bytes bytes)
    {
        check(bytes.size());
        m_data.insert(m_data.end(), bytes.begin(), bytes.end());
    }

    void append(std::size_t count, std::uint8_t byte)
    {
        check(count);
        m_data.insert(m_data.end(), count, byte);
    }

    /// Repeats what was written `distance` bytes ago. The copy may overlap with itself.
    void repeat(std::size_t distance, std::size_t length)
    {
        if(distance == 0 || distance > m_data.size())
        {
            throw UnpackError("it refers to data before its start");
        }
        check(length);
        std::size_t from = m_data.size() - distance;
        m_data.resize(m_data.size() + length);
        for(std::size_t to = m_data.size() - length; to < m_data.size(); ++to)
        {
            m_data[to] = m_data[from++];
        }
    }

    /// The whole data. Throws if it is too short.
    std::vector<std::uint8_t> finish()
    {
        if(m_data.size() != m_limit)
        {
            throw UnpackError("it is shorter than it should be");
        }
        return std::move(m_data);
    }

private:
    void check(std::size_t more) const
    {
        if(more > m_limit - m_data.size())
        {
            throw UnpackError("it is longer than it should be");
        }
    }

    std::size_t m_limit;
    std::vector<std::uint8_t> m_data;
};

} // namespace elf
