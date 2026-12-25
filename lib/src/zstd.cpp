#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <span>

#include "byte_reader.h"
#include "unpack.h"
#include "xxhash.h"

namespace elf
{

namespace
{

/// Lowest number of bits that a number does not fit into, minus one.
unsigned highestBit(std::uint32_t number)
{
    return static_cast<unsigned>(std::bit_width(number)) - 1;
}

/// Reads the parts of the data one after another. Zstandard has all its numbers in little-endian order.
class Input
{
public:
    explicit Input(Bytes data)
        : m_data(data)
    {
    }

    [[nodiscard]] bool empty() const { return m_data.empty(); }
    [[nodiscard]] Bytes rest() const { return m_data; }

    Bytes take(std::size_t size)
    {
        if(size > m_data.size())
        {
            throw UnpackError("it is cut off");
        }
        const Bytes result = m_data.first(size);
        m_data = m_data.subspan(size);
        return result;
    }

    /// A number of up to 8 bytes.
    std::uint64_t number(std::size_t size)
    {
        std::uint64_t result = 0;
        unsigned shift = 0;
        for(const std::uint8_t byte : take(size))
        {
            result |= std::uint64_t{byte} << shift;
            shift += 8;
        }
        return result;
    }

    /// A size in up to 4 bytes.
    std::size_t size(std::size_t bytes) { return static_cast<std::size_t>(number(bytes)); }

private:
    Bytes m_data;
};

/// Reads bits from the end of the data to its start. The highest bit that is set in the last byte marks the
/// end.
class BackwardBits
{
public:
    explicit BackwardBits(Bytes data)
        : m_data(data)
    {
        if(data.empty() || data.back() == 0)
        {
            throw UnpackError("a stream in it has no end mark");
        }
        m_left = static_cast<std::int64_t>(data.size() - 1) * 8 + highestBit(data.back());
    }

    /// Bits that are left. Less than 0 if more were taken than there are.
    [[nodiscard]] std::int64_t left() const { return m_left; }

    /// Up to 32 bits. Before the start of the data there are zeros.
    [[nodiscard]] std::uint32_t peek(unsigned count) const
    {
        const std::int64_t start = m_left - count;
        if(start < 0)
        {
            const std::uint64_t bits = m_left > 0 ? load(0) & ((std::uint64_t{1} << m_left) - 1) : 0;
            return static_cast<std::uint32_t>(start > -64 ? bits << -start : 0);
        }
        const std::uint64_t bits = load(static_cast<std::size_t>(start / 8)) >> (start % 8);
        return static_cast<std::uint32_t>(bits & ((std::uint64_t{1} << count) - 1));
    }

    void skip(unsigned count) { m_left -= count; }

    std::uint32_t take(unsigned count)
    {
        const std::uint32_t result = peek(count);
        skip(count);
        return result;
    }

private:
    [[nodiscard]] std::uint64_t load(std::size_t position) const
    {
        std::uint64_t result = 0;
        const std::size_t size = std::min<std::size_t>(8, m_data.size() - position);
        for(std::size_t i = 0; i < size; ++i)
        {
            result |= std::uint64_t{m_data[position + i]} << (8 * i);
        }
        return result;
    }

    Bytes m_data;
    std::int64_t m_left = 0;
};

/// Table of a finite state entropy code: each state stands for a symbol and says how to find the next state.
class StateTable
{
public:
    struct State
    {
        std::uint8_t symbol = 0;
        std::uint8_t bits = 0;
        std::uint16_t base = 0;
    };

    /// One symbol that takes no bits.
    explicit StateTable(std::uint8_t symbol)
        : m_states{{.symbol = symbol}}
    {
    }

    /// `frequencies` are parts of 2 to the power of `logarithm`. -1 stands for a symbol that is less than one
    /// part.
    StateTable(std::span<const std::int16_t> frequencies, unsigned logarithm)
        : m_logarithm(logarithm)
    {
        const std::uint32_t size = 1U << logarithm;
        m_states.resize(size);
        std::vector<std::uint32_t> next(frequencies.size());
        std::uint32_t high = size;
        for(std::size_t symbol = 0; symbol < frequencies.size(); ++symbol)
        {
            if(frequencies[symbol] == -1)
            {
                m_states[--high].symbol = static_cast<std::uint8_t>(symbol);
                next[symbol] = 1;
            }
        }
        const std::uint32_t step = (size >> 1U) + (size >> 3U) + 3;
        std::uint32_t position = 0;
        for(std::size_t symbol = 0; symbol < frequencies.size(); ++symbol)
        {
            for(int i = 0; i < frequencies[symbol]; ++i)
            {
                m_states[position].symbol = static_cast<std::uint8_t>(symbol);
                do
                {
                    position = (position + step) & (size - 1);
                } while(position >= high);
            }
            next[symbol] =
                frequencies[symbol] > 0 ? static_cast<std::uint32_t>(frequencies[symbol]) : next[symbol];
        }
        for(State& state : m_states)
        {
            const std::uint32_t number = next[state.symbol]++;
            const unsigned bits = logarithm - highestBit(number);
            state.bits = static_cast<std::uint8_t>(bits);
            state.base = static_cast<std::uint16_t>((number << bits) - size);
        }
    }

    [[nodiscard]] std::uint32_t start(BackwardBits& bits) const { return bits.take(m_logarithm); }
    [[nodiscard]] const State& at(std::uint32_t state) const { return m_states[state]; }
    [[nodiscard]] std::uint32_t next(std::uint32_t state, BackwardBits& bits) const
    {
        return m_states[state].base + bits.take(m_states[state].bits);
    }

private:
    unsigned m_logarithm = 0;
    std::vector<State> m_states;
};

/// Reads the frequencies that a table is made from. They are packed into bits from the lowest one up.
StateTable readStateTable(Input& input, unsigned maximumLogarithm, std::size_t maximumSymbols)
{
    const Bytes data = input.rest();
    std::size_t position = 0;
    const auto peek = [&](unsigned count)
    {
        std::uint32_t result = 0;
        for(unsigned i = 0; i < count; ++i)
        {
            const std::size_t bit = position + i;
            result |= bit / 8 < data.size() ? (data[bit / 8] >> (bit % 8) & 1U) << i : 0U;
        }
        return result;
    };
    const auto take = [&](unsigned count)
    {
        const std::uint32_t result = peek(count);
        position += count;
        return result;
    };

    const unsigned logarithm = take(4) + 5;
    if(logarithm > maximumLogarithm)
    {
        throw UnpackError("it has a table that is too large");
    }
    std::vector<std::int16_t> frequencies;
    std::uint32_t remaining = 1U << logarithm;
    while(remaining > 0 && frequencies.size() < maximumSymbols)
    {
        // A number from 0 to `remaining` + 1. The lowest ones are one bit shorter.
        const unsigned bits = highestBit(remaining + 1) + 1;
        const std::uint32_t shortMask = (1U << (bits - 1)) - 1;
        const std::uint32_t threshold = (1U << bits) - 2 - remaining;
        std::uint32_t value = peek(bits);
        if((value & shortMask) < threshold)
        {
            value &= shortMask;
            position += bits - 1;
        }
        else
        {
            value -= value > shortMask ? threshold : 0;
            position += bits;
        }
        frequencies.push_back(static_cast<std::int16_t>(static_cast<int>(value) - 1));
        remaining -= value == 0 ? 1 : value - 1;
        if(value == 1)
        {
            std::uint32_t zeros = 3;
            while(zeros == 3 && frequencies.size() < maximumSymbols)
            {
                zeros = take(2);
                frequencies.insert(frequencies.end(), zeros, std::int16_t{0});
            }
        }
    }
    if(remaining != 0 || frequencies.size() > maximumSymbols)
    {
        throw UnpackError("it has a wrong table");
    }
    input.take((position + 7) / 8);
    return {frequencies, logarithm};
}

/// Huffman code of the literals.
class LiteralCode
{
public:
    explicit LiteralCode(Input& input)
    {
        std::vector<std::uint8_t> weights = readWeights(input);
        std::uint32_t sum = 0;
        for(const std::uint8_t weight : weights)
        {
            sum += weight != 0 ? 1U << (weight - 1U) : 0U;
        }
        // The last weight is not written: it fills up the sum to a power of two.
        constexpr unsigned maximumBits = 11;
        m_bits = sum != 0 ? highestBit(sum) + 1 : maximumBits + 1;
        if(m_bits > maximumBits || !std::has_single_bit((1U << m_bits) - sum))
        {
            throw UnpackError("it has a wrong Huffman code");
        }
        weights.push_back(static_cast<std::uint8_t>(highestBit((1U << m_bits) - sum) + 1));

        m_entries.reserve(std::size_t{1} << m_bits);
        for(unsigned weight = 1; weight <= m_bits; ++weight)
        {
            for(std::size_t symbol = 0; symbol < weights.size(); ++symbol)
            {
                if(weights[symbol] == weight)
                {
                    const Entry entry{.symbol = static_cast<std::uint8_t>(symbol),
                                      .bits = static_cast<std::uint8_t>(m_bits + 1 - weight)};
                    m_entries.insert(m_entries.end(), std::size_t{1} << (weight - 1), entry);
                }
            }
        }
    }

    void decode(Bytes data, std::size_t count, std::vector<std::uint8_t>& literals) const
    {
        BackwardBits bits(data);
        for(std::size_t i = 0; i < count && bits.left() > 0; ++i)
        {
            const Entry entry = m_entries[bits.peek(m_bits)];
            literals.push_back(entry.symbol);
            bits.skip(entry.bits);
        }
        if(bits.left() != 0)
        {
            throw UnpackError("a stream in it has a wrong size");
        }
    }

private:
    struct Entry
    {
        std::uint8_t symbol = 0;
        std::uint8_t bits = 0;
    };

    static std::vector<std::uint8_t> readWeights(Input& input)
    {
        std::vector<std::uint8_t> weights;
        const std::size_t size = input.size(1);
        constexpr std::size_t direct = 128;
        if(size >= direct)
        {
            // Two weights in each byte.
            const std::size_t count = size - direct + 1;
            for(const std::uint8_t byte : input.take((count + 1) / 2))
            {
                weights.push_back(byte >> 4U);
                weights.push_back(byte & 0xfU);
            }
            weights.resize(count);
            return weights;
        }
        Input packed(input.take(size));
        constexpr unsigned maximumWeight = 12;
        const StateTable table = readStateTable(packed, 6, maximumWeight + 1);
        BackwardBits bits(packed.rest());
        // Two states take turns. When the bits run out, the other one still has a symbol.
        std::uint32_t current = table.start(bits);
        std::uint32_t other = table.start(bits);
        constexpr std::size_t maximumCount = 255;
        while(weights.size() < maximumCount)
        {
            weights.push_back(table.at(current).symbol);
            current = table.next(current, bits);
            std::swap(current, other);
            if(bits.left() < 0)
            {
                weights.push_back(table.at(current).symbol);
                break;
            }
        }
        if(weights.size() > maximumCount || bits.left() >= 0)
        {
            throw UnpackError("it has too many Huffman weights");
        }
        return weights;
    }

    unsigned m_bits = 0;
    std::vector<Entry> m_entries;
};

/// What the numbers of a sequence start from: a code and more bits.
struct Base
{
    std::uint32_t value;
    std::uint8_t bits;
};

constexpr std::array<Base, 36> literalBases{
    {{0, 0},     {1, 0},      {2, 0},      {3, 0},     {4, 0},   {5, 0},     {6, 0},     {7, 0},
     {8, 0},     {9, 0},      {10, 0},     {11, 0},    {12, 0},  {13, 0},    {14, 0},    {15, 0},
     {16, 1},    {18, 1},     {20, 1},     {22, 1},    {24, 2},  {28, 2},    {32, 3},    {40, 3},
     {48, 4},    {64, 6},     {128, 7},    {256, 8},   {512, 9}, {1024, 10}, {2048, 11}, {4096, 12},
     {8192, 13}, {16384, 14}, {32768, 15}, {65536, 16}}};

constexpr std::array<Base, 53> matchBases{
    {{3, 0},   {4, 0},     {5, 0},     {6, 0},     {7, 0},     {8, 0},      {9, 0},      {10, 0},    {11, 0},
     {12, 0},  {13, 0},    {14, 0},    {15, 0},    {16, 0},    {17, 0},     {18, 0},     {19, 0},    {20, 0},
     {21, 0},  {22, 0},    {23, 0},    {24, 0},    {25, 0},    {26, 0},     {27, 0},     {28, 0},    {29, 0},
     {30, 0},  {31, 0},    {32, 0},    {33, 0},    {34, 0},    {35, 1},     {37, 1},     {39, 1},    {41, 1},
     {43, 2},  {47, 2},    {51, 3},    {59, 3},    {67, 4},    {83, 4},     {99, 5},     {131, 7},   {259, 8},
     {515, 9}, {1027, 10}, {2051, 11}, {4099, 12}, {8195, 13}, {16387, 14}, {32771, 15}, {65539, 16}}};

constexpr std::array<std::int16_t, 36> literalDefaults{4, 3, 2, 2, 2, 2, 2, 2, 2,  2,  2,  2,
                                                       2, 1, 1, 1, 2, 2, 2, 2, 2,  2,  2,  2,
                                                       2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1};
constexpr std::array<std::int16_t, 53> matchDefaults{
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,  1,  1,  1,  1,  1,  1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1};
constexpr std::array<std::int16_t, 29> offsetDefaults{1, 1, 1, 1, 1, 1, 2, 2, 2, 1,  1,  1,  1,  1, 1,
                                                      1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1};

/// One of the three codes that sequences are written with.
struct SequenceCode
{
    std::span<const std::int16_t> defaults;
    unsigned defaultLogarithm;
    unsigned maximumLogarithm;
    std::size_t symbols;
    /// Kept for the next block, which can use it again.
    std::optional<StateTable> table;

    const StateTable& read(Input& input, unsigned mode)
    {
        if(mode == 0)
        {
            table.emplace(defaults, defaultLogarithm);
        }
        else if(mode == 1)
        {
            const auto symbol = static_cast<std::uint8_t>(input.number(1));
            if(symbol >= symbols)
            {
                throw UnpackError("it has a wrong code of a sequence");
            }
            table.emplace(symbol);
        }
        else if(mode == 2)
        {
            table = readStateTable(input, maximumLogarithm, symbols);
        }
        else if(!table)
        {
            throw UnpackError("it uses a table again before the first one");
        }
        return *table;
    }
};

class Frame
{
public:
    explicit Frame(Output& output)
        : m_output(output)
    {
    }

    void readBlock(Bytes data)
    {
        Input input(data);
        const std::vector<std::uint8_t> literals = readLiterals(input);
        readSequences(input, literals);
    }

private:
    std::vector<std::uint8_t> readLiterals(Input& input)
    {
        const std::uint8_t first = input.rest().empty() ? std::uint8_t{0} : input.rest().front();
        const unsigned type = first & 3U;
        const unsigned format = first >> 2U & 3U;
        constexpr unsigned repeated = 1;
        constexpr unsigned withCode = 2;
        if(type <= repeated)
        {
            static constexpr std::array<std::size_t, 4> headerSizes{1, 2, 1, 3};
            const std::size_t headerSize = headerSizes.at(format);
            const std::size_t size = input.size(headerSize) >> (headerSize == 1 ? 3U : 4U);
            if(type == repeated)
            {
                return std::vector<std::uint8_t>(size, input.take(1).front());
            }
            const Bytes literals = input.take(size);
            return {literals.begin(), literals.end()};
        }
        const std::size_t headerSize = format < 2 ? 3 : format + 2;
        const unsigned sizeBits = format < 2 ? 10 : 4 * format + 6;
        const std::uint64_t header = input.number(headerSize) >> 4U;
        const auto size = static_cast<std::size_t>(header & ((1U << sizeBits) - 1));
        Input packed(input.take(static_cast<std::size_t>(header >> sizeBits)));
        if(type == withCode)
        {
            m_literalCode.emplace(packed);
        }
        else if(!m_literalCode)
        {
            throw UnpackError("it uses a Huffman code again before the first one");
        }
        std::vector<std::uint8_t> literals;
        literals.reserve(size);
        if(format == 0)
        {
            m_literalCode->decode(packed.rest(), size, literals);
        }
        else
        {
            const std::array<std::size_t, 3> sizes{packed.size(2), packed.size(2), packed.size(2)};
            const std::size_t part = (size + 3) / 4;
            for(const std::size_t packedSize : sizes)
            {
                m_literalCode->decode(packed.take(packedSize), part, literals);
            }
            m_literalCode->decode(packed.rest(), size - std::min(size, 3 * part), literals);
        }
        if(literals.size() != size)
        {
            throw UnpackError("a stream in it is too short");
        }
        return literals;
    }

    void readSequences(Input& input, Bytes literals)
    {
        std::size_t count = input.size(1);
        constexpr std::size_t twoBytes = 128;
        constexpr std::size_t threeBytes = 255;
        if(count == threeBytes)
        {
            count = input.size(2) + 0x7f00;
        }
        else if(count >= twoBytes)
        {
            count = (count - twoBytes) * 256 + input.size(1);
        }
        if(count == 0)
        {
            m_output.append(literals);
            return;
        }
        const auto modes = static_cast<unsigned>(input.number(1));
        const StateTable& literalTable = m_literalLengths.read(input, modes >> 6U);
        const StateTable& offsetTable = m_offsets.read(input, modes >> 4U & 3U);
        const StateTable& matchTable = m_matchLengths.read(input, modes >> 2U & 3U);

        BackwardBits bits(input.rest());
        std::uint32_t literalState = literalTable.start(bits);
        std::uint32_t offsetState = offsetTable.start(bits);
        std::uint32_t matchState = matchTable.start(bits);
        Input literalInput(literals);
        for(std::size_t i = 0; i < count; ++i)
        {
            const unsigned offsetBits = offsetTable.at(offsetState).symbol;
            const std::uint64_t offsetValue = (std::uint64_t{1} << offsetBits) + bits.take(offsetBits);
            const Base match = matchBases.at(matchTable.at(matchState).symbol);
            const std::size_t matchLength = match.value + bits.take(match.bits);
            const Base literal = literalBases.at(literalTable.at(literalState).symbol);
            const std::size_t literalLength = literal.value + bits.take(literal.bits);
            if(i + 1 < count)
            {
                literalState = literalTable.next(literalState, bits);
                matchState = matchTable.next(matchState, bits);
                offsetState = offsetTable.next(offsetState, bits);
            }
            if(bits.left() < 0)
            {
                break;
            }
            m_output.append(literalInput.take(literalLength));
            m_output.repeat(findOffset(offsetValue, literalLength), matchLength);
        }
        if(bits.left() != 0)
        {
            throw UnpackError("the sequences in it have a wrong size");
        }
        m_output.append(literalInput.rest());
    }

    /// The numbers from 1 to 3 stand for one of the last distances.
    std::size_t findOffset(std::uint64_t value, std::size_t literalLength)
    {
        if(value > m_lastOffsets.size())
        {
            m_lastOffsets = {static_cast<std::size_t>(value - 3), m_lastOffsets[0], m_lastOffsets[1]};
            return m_lastOffsets[0];
        }
        const std::size_t index = static_cast<std::size_t>(value) - (literalLength == 0 ? 0 : 1);
        const std::size_t offset =
            index < m_lastOffsets.size() ? m_lastOffsets.at(index) : m_lastOffsets[0] - 1;
        if(index >= 2)
        {
            m_lastOffsets[2] = m_lastOffsets[1];
        }
        if(index >= 1)
        {
            m_lastOffsets[1] = m_lastOffsets[0];
        }
        m_lastOffsets[0] = offset;
        return offset;
    }

    Output& m_output;
    std::optional<LiteralCode> m_literalCode;
    SequenceCode m_literalLengths{literalDefaults, 6, 9, literalBases.size(), {}};
    SequenceCode m_offsets{offsetDefaults, 5, 8, 32, {}};
    SequenceCode m_matchLengths{matchDefaults, 6, 9, matchBases.size(), {}};
    std::array<std::size_t, 3> m_lastOffsets{1, 4, 8};
};

void readFrame(Input& input, Output& output)
{
    const auto descriptor = static_cast<unsigned>(input.number(1));
    const bool singleSegment = (descriptor & 0x20U) != 0;
    const bool withChecksum = (descriptor & 4U) != 0;
    if(!singleSegment)
    {
        // The size of the window, which matters only if the whole result is not kept.
        input.take(1);
    }
    static constexpr std::array<std::size_t, 4> dictionarySizes{0, 1, 2, 4};
    if(input.number(dictionarySizes.at(descriptor & 3U)) != 0)
    {
        throw UnpackError("it needs a dictionary");
    }
    // The size of the content, which the section has too.
    const unsigned sizeFlag = descriptor >> 6U;
    const std::size_t shortSize = singleSegment ? 1 : 0;
    input.take(sizeFlag != 0 ? std::size_t{1} << sizeFlag : shortSize);

    const std::size_t start = output.size();
    Frame frame(output);
    bool last = false;
    while(!last)
    {
        const auto header = static_cast<std::uint32_t>(input.number(3));
        last = (header & 1U) != 0;
        const std::size_t size = header >> 3U;
        constexpr std::size_t maximumSize = std::size_t{128} * 1024;
        if(size > maximumSize)
        {
            throw UnpackError("it has a block that is too large");
        }
        switch(header >> 1U & 3U)
        {
        case 0:
            output.append(input.take(size));
            break;
        case 1:
            output.append(size, input.take(1).front());
            break;
        case 2:
            frame.readBlock(input.take(size));
            break;
        default:
            throw UnpackError("it has a block of a wrong type");
        }
    }
    if(withChecksum && input.number(4) != (xxHash64(output.from(start)) & 0xffffffffU))
    {
        throw UnpackError("its checksum is wrong");
    }
}

} // namespace

std::vector<std::uint8_t> unpackZstd(Bytes data, std::size_t size)
{
    Input input(data);
    Output output(size);
    do
    {
        const std::uint64_t magic = input.number(4);
        constexpr std::uint64_t frameMagic = 0xfd2fb528;
        constexpr std::uint64_t skippedMagic = 0x184d2a50;
        if(magic == frameMagic)
        {
            readFrame(input, output);
        }
        else if((magic & ~std::uint64_t{0xf}) == skippedMagic)
        {
            input.take(input.size(4));
        }
        else
        {
            throw UnpackError("it has no Zstandard header");
        }
    } while(!input.empty());
    return output.finish();
}

} // namespace elf
