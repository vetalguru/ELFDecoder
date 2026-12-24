#include "hash.h"

#include <algorithm>
#include <format>

namespace elf
{

namespace
{

/// The standard has 32-bit numbers in the table. 64-bit files for these two machines have 64-bit ones.
std::size_t hashNumberSize(const Image& image)
{
    const std::uint16_t machine = image.header().machine;
    return image.is64() && (machine == machine::s390 || machine == machine::alpha) ? 8 : 4;
}

/// An array of numbers inside of a file.
class NumberArray
{
public:
    NumberArray(const Image& image, Bytes data, std::size_t numberSize)
        : m_image(image)
        , m_data(data)
        , m_numberSize(numberSize)
    {
    }

    [[nodiscard]] std::uint64_t size() const { return m_data.size() / m_numberSize; }

    std::uint64_t operator[](std::uint64_t index) const
    {
        ByteReader reader = m_image.reader(clip(m_data, index * m_numberSize, m_numberSize));
        return m_numberSize == 8 ? reader.u64() : reader.u32();
    }

private:
    const Image& m_image;
    Bytes m_data;
    std::size_t m_numberSize;
};

} // namespace

std::optional<HashContent> readHash(const Image& image, Bytes data)
{
    const NumberArray numbers(image, data, hashNumberSize(image));
    if(numbers.size() < 2)
    {
        return std::nullopt;
    }
    const std::uint64_t bucketCount = numbers[0];
    const std::uint64_t chainCount = numbers[1];
    const std::uint64_t available = numbers.size() - 2;
    if(bucketCount > available || chainCount > available - bucketCount)
    {
        return std::nullopt;
    }
    HashContent result;
    result.symbolCount = chainCount;
    result.bucketSizes.reserve(static_cast<std::size_t>(bucketCount));
    // Every symbol is in one chain at most, so a longer way is a loop.
    std::uint64_t steps = 0;
    for(std::uint64_t bucket = 0; bucket < bucketCount; ++bucket)
    {
        std::uint32_t size = 0;
        for(std::uint64_t symbol = numbers[2 + bucket]; symbol != 0;
            symbol = numbers[2 + bucketCount + symbol])
        {
            ++size;
            if(symbol >= chainCount || ++steps > chainCount)
            {
                return std::nullopt;
            }
        }
        result.bucketSizes.push_back(size);
    }
    return result;
}

std::optional<HashContent> readGnuHash(const Image& image, Bytes data)
{
    constexpr std::size_t headerSize = 16;
    if(data.size() < headerSize)
    {
        return std::nullopt;
    }
    ByteReader reader = image.reader(data);
    const std::uint64_t bucketCount = reader.u32();
    const std::uint64_t firstSymbol = reader.u32();
    const std::uint64_t filterSize = std::uint64_t{reader.u32()} * (image.is64() ? 8U : 4U);
    const Bytes tables = clip(data, headerSize + filterSize, data.size());
    if(bucketCount * 4 > tables.size())
    {
        return std::nullopt;
    }
    const NumberArray buckets(image, tables, 4);
    const NumberArray chains(image, clip(tables, bucketCount * 4, tables.size()), 4);

    HashContent result;
    result.bucketSizes.reserve(static_cast<std::size_t>(bucketCount));
    std::uint64_t steps = 0;
    for(std::uint64_t bucket = 0; bucket < bucketCount; ++bucket)
    {
        std::uint32_t size = 0;
        std::uint64_t symbol = buckets[bucket];
        // The last hash of a chain is odd.
        for(bool last = symbol == 0; !last; ++symbol)
        {
            ++size;
            if(symbol < firstSymbol || symbol - firstSymbol >= chains.size() || ++steps > chains.size())
            {
                return std::nullopt;
            }
            last = (chains[symbol - firstSymbol] & 1U) != 0;
        }
        result.bucketSizes.push_back(size);
        if(size != 0)
        {
            result.symbolCount = std::max(result.symbolCount.value_or(0), symbol);
        }
    }
    return result;
}

std::vector<HashTable> ElfDecoder::hashTables(Warnings& warnings) const
{
    const Image image(*this);
    std::vector<HashTable> tables;
    Budget budget(content().size());
    const auto add = [&](std::string_view name, bool gnu, Bytes data)
    {
        std::optional<HashContent> hash;
        if(budget.take(data.size()))
        {
            hash = gnu ? readGnuHash(image, data) : readHash(image, data);
        }
        if(!hash)
        {
            warnings.push_back(std::format("the hash table \"{}\" is damaged", name));
            return;
        }
        tables.push_back({.section = name, .gnu = gnu, .bucketSizes = hash->bucketSizes});
    };

    for(const Section& section : m_sections)
    {
        if(section.type == section_type::hash || section.type == section_type::gnuHash)
        {
            add(section.name, section.type == section_type::gnuHash, sectionContent(section));
        }
    }
    if(m_sections.empty())
    {
        const DynamicTable dynamic = readDynamic(image, warnings);
        if(const auto address = dynamic.find(dynamic_tag::hash))
        {
            add("DT_HASH", false, image.loaded(*address));
        }
        if(const auto address = dynamic.find(dynamic_tag::gnuHash))
        {
            // The segment holds both tables, so each one gets its own budget.
            budget = Budget(content().size());
            add("DT_GNU_HASH", true, image.loaded(*address));
        }
    }
    return tables;
}

} // namespace elf
