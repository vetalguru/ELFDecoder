#include <algorithm>
#include <array>
#include <numeric>
#include <span>

#include "unpack.h"

namespace elf
{

namespace
{

constexpr unsigned maximumLength = 15;

/// Takes bits from the lowest one of each byte up.
class BitReader
{
public:
    explicit BitReader(Bytes data)
        : m_data(data)
    {
    }

    /// The next bits without taking them. Past the end there are zeros.
    std::uint32_t peek(unsigned count)
    {
        while(m_count < count)
        {
            const std::uint64_t byte = m_position < m_data.size() ? m_data[m_position] : 0U;
            m_bits |= byte << m_count;
            m_count += 8;
            ++m_position;
        }
        return static_cast<std::uint32_t>(m_bits & ((std::uint64_t{1} << count) - 1));
    }

    void skip(unsigned count)
    {
        m_bits >>= count;
        m_count -= count;
        if(m_position - m_count / 8 > m_data.size())
        {
            throw UnpackError("it is cut off");
        }
    }

    std::uint32_t take(unsigned count)
    {
        const std::uint32_t result = peek(count);
        skip(count);
        return result;
    }

    /// The bytes after the current one. Bits that are left in it are skipped.
    Bytes takeBytes(std::size_t count)
    {
        const std::size_t start = m_position - m_count / 8;
        if(count > m_data.size() - start)
        {
            throw UnpackError("it is cut off");
        }
        m_position = start + count;
        m_count = 0;
        m_bits = 0;
        return m_data.subspan(start, count);
    }

private:
    Bytes m_data;
    std::size_t m_position = 0;
    std::uint64_t m_bits = 0;
    unsigned m_count = 0;
};

/// A Huffman code that is given by the lengths of its codes.
class Huffman
{
public:
    explicit Huffman(std::span<const std::uint8_t> lengths)
    {
        for(const std::uint8_t length : lengths)
        {
            ++m_counts.at(length);
        }
        m_counts[0] = 0;
        int left = 1;
        for(const std::uint16_t count : std::span(m_counts).subspan(1))
        {
            left = left * 2 - count;
            if(left < 0)
            {
                throw UnpackError("it has a wrong Huffman code");
            }
        }
        std::array<std::uint16_t, maximumLength + 2> next{};
        std::partial_sum(m_counts.begin(), m_counts.end(), next.begin() + 1);
        m_symbols.resize(lengths.size());
        for(std::size_t symbol = 0; symbol < lengths.size(); ++symbol)
        {
            if(lengths[symbol] != 0)
            {
                m_symbols[next.at(lengths[symbol])++] = static_cast<std::uint16_t>(symbol);
            }
        }
        fillTable();
    }

    std::uint32_t decode(BitReader& reader) const
    {
        const Entry entry = m_table[reader.peek(tableBits)];
        if(entry.length != 0)
        {
            reader.skip(entry.length);
            return entry.symbol;
        }
        return decodeSlowly(reader);
    }

private:
    struct Entry
    {
        std::uint16_t symbol = 0;
        std::uint16_t length = 0;
    };
    static constexpr unsigned tableBits = 10;

    /// Codes of up to `tableBits` bits are found with one look.
    void fillTable()
    {
        std::uint32_t code = 0;
        std::size_t index = 0;
        for(unsigned length = 1; length <= tableBits; ++length)
        {
            for(unsigned i = 0; i < m_counts.at(length); ++i)
            {
                std::uint32_t reversed = 0;
                for(unsigned bit = 0; bit < length; ++bit)
                {
                    reversed |= (code >> bit & 1U) << (length - 1 - bit);
                }
                for(std::uint32_t place = reversed; place < m_table.size(); place += 1U << length)
                {
                    m_table.at(place) = {m_symbols[index], static_cast<std::uint16_t>(length)};
                }
                ++index;
                ++code;
            }
            code <<= 1U;
        }
    }

    /// Follows the code bit by bit: codes of the same length are numbers one after another.
    [[nodiscard]] std::uint32_t decodeSlowly(BitReader& reader) const
    {
        const std::uint32_t bits = reader.peek(maximumLength);
        std::uint32_t code = 0;
        std::uint32_t first = 0;
        std::uint32_t index = 0;
        for(unsigned length = 1; length <= maximumLength; ++length)
        {
            code |= bits >> (length - 1) & 1U;
            const std::uint32_t count = m_counts.at(length);
            if(code - first < count)
            {
                reader.skip(length);
                return m_symbols[index + code - first];
            }
            index += count;
            first = (first + count) << 1U;
            code <<= 1U;
        }
        throw UnpackError("it has a wrong code");
    }

    std::array<std::uint16_t, maximumLength + 1> m_counts{};
    std::vector<std::uint16_t> m_symbols;
    std::array<Entry, 1U << tableBits> m_table{};
};

struct Codes
{
    Huffman literals;
    Huffman distances;
};

const Codes& fixedCodes()
{
    static const Codes codes = []
    {
        std::array<std::uint8_t, 288> literals{};
        std::fill_n(literals.begin(), 144, std::uint8_t{8});
        std::fill_n(literals.begin() + 144, 112, std::uint8_t{9});
        std::fill_n(literals.begin() + 256, 24, std::uint8_t{7});
        std::fill_n(literals.begin() + 280, 8, std::uint8_t{8});
        std::array<std::uint8_t, 30> distances{};
        distances.fill(5);
        return Codes{Huffman(literals), Huffman(distances)};
    }();
    return codes;
}

Codes readCodes(BitReader& reader)
{
    const std::size_t literalCount = reader.take(5) + 257;
    const std::size_t distanceCount = reader.take(5) + 1;
    const std::size_t lengthCount = reader.take(4) + 4;
    static constexpr std::array<std::uint8_t, 19> order{16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                        11, 4,  12, 3, 13, 2, 14, 1, 15};
    std::array<std::uint8_t, 19> lengthLengths{};
    for(std::size_t i = 0; i < lengthCount; ++i)
    {
        lengthLengths.at(order.at(i)) = static_cast<std::uint8_t>(reader.take(3));
    }
    const Huffman lengthCode(lengthLengths);

    // The lengths of both codes follow one another as one list.
    std::vector<std::uint8_t> lengths;
    while(lengths.size() < literalCount + distanceCount)
    {
        const std::uint32_t symbol = lengthCode.decode(reader);
        if(symbol < 16)
        {
            lengths.push_back(static_cast<std::uint8_t>(symbol));
            continue;
        }
        if(symbol == 16 && lengths.empty())
        {
            throw UnpackError("it repeats a code length before the first one");
        }
        const std::uint8_t repeated = symbol == 16 ? lengths.back() : std::uint8_t{0};
        constexpr std::array<std::uint8_t, 3> leastCounts{3, 3, 11};
        constexpr std::array<std::uint8_t, 3> countBits{2, 3, 7};
        const std::uint32_t count = leastCounts.at(symbol - 16) + reader.take(countBits.at(symbol - 16));
        lengths.insert(lengths.end(), count, repeated);
    }
    if(lengths.size() != literalCount + distanceCount)
    {
        throw UnpackError("it has too many code lengths");
    }
    const std::span<const std::uint8_t> all(lengths);
    return {Huffman(all.first(literalCount)), Huffman(all.subspan(literalCount))};
}

void readCompressed(BitReader& reader, const Codes& codes, Output& output)
{
    static constexpr std::array<std::uint16_t, 29> lengthBases{3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                                               15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                                               67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr std::array<std::uint8_t, 29> lengthBits{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                             2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr std::array<std::uint16_t, 30> distanceBases{
        1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    constexpr std::uint32_t endOfBlock = 256;
    while(true)
    {
        const std::uint32_t symbol = codes.literals.decode(reader);
        if(symbol < endOfBlock)
        {
            output.append(static_cast<std::uint8_t>(symbol));
            continue;
        }
        if(symbol == endOfBlock)
        {
            return;
        }
        const std::size_t index = symbol - endOfBlock - 1;
        if(index >= lengthBases.size())
        {
            throw UnpackError("it has a wrong length");
        }
        const std::size_t length = lengthBases.at(index) + reader.take(lengthBits.at(index));
        const std::uint32_t distance = codes.distances.decode(reader);
        if(distance >= distanceBases.size())
        {
            throw UnpackError("it has a wrong distance");
        }
        const unsigned distanceBits = distance < 2 ? 0 : distance / 2 - 1;
        output.repeat(distanceBases.at(distance) + reader.take(distanceBits), length);
    }
}

void readStored(BitReader& reader, Output& output)
{
    const Bytes sizes = reader.takeBytes(4);
    const auto size = static_cast<std::uint16_t>(sizes[0] | sizes[1] << 8U);
    const auto inverted = static_cast<std::uint16_t>(sizes[2] | sizes[3] << 8U);
    if(static_cast<std::uint16_t>(~size) != inverted)
    {
        throw UnpackError("it has a wrong size of a block");
    }
    output.append(reader.takeBytes(size));
}

std::uint32_t adler32(Bytes data)
{
    constexpr std::uint32_t modulus = 65521;
    // So many bytes can be added up before the sum has to be reduced.
    constexpr std::size_t step = 5552;
    std::uint32_t low = 1;
    std::uint32_t high = 0;
    while(!data.empty())
    {
        const Bytes part = data.first(std::min(step, data.size()));
        for(const std::uint8_t byte : part)
        {
            low += byte;
            high += low;
        }
        low %= modulus;
        high %= modulus;
        data = data.subspan(part.size());
    }
    return high << 16U | low;
}

} // namespace

std::vector<std::uint8_t> unpackZlib(Bytes data, std::size_t size)
{
    BitReader reader(data);
    const Bytes header = reader.takeBytes(2);
    constexpr std::uint8_t deflate = 8;
    constexpr std::uint8_t dictionary = 0x20;
    if((header[0] & 0xfU) != deflate || (header[0] * 256U + header[1]) % 31 != 0 ||
       (header[1] & dictionary) != 0)
    {
        throw UnpackError("it has no zlib header");
    }
    Output output(size);
    bool last = false;
    while(!last)
    {
        last = reader.take(1) != 0;
        switch(reader.take(2))
        {
        case 0:
            readStored(reader, output);
            break;
        case 1:
            readCompressed(reader, fixedCodes(), output);
            break;
        case 2:
            readCompressed(reader, readCodes(reader), output);
            break;
        default:
            throw UnpackError("it has a block of a wrong type");
        }
    }
    const Bytes stored = reader.takeBytes(4);
    const std::uint32_t expected = std::uint32_t{stored[0]} << 24U | std::uint32_t{stored[1]} << 16U |
                                   std::uint32_t{stored[2]} << 8U | stored[3];
    if(adler32(output.from(0)) != expected)
    {
        throw UnpackError("its checksum is wrong");
    }
    return output.finish();
}

} // namespace elf
