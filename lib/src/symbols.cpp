#include "symbols.h"

#include <algorithm>
#include <format>
#include <limits>

#include "hash.h"

namespace elf
{

std::shared_ptr<const SymbolTable> SymbolReader::fromSection(std::uint32_t index)
{
    if(const auto known = m_tables.find(index); known != m_tables.end())
    {
        return known->second;
    }
    const Section* section = m_image.findSection(index);
    if(section == nullptr ||
       (section->type != section_type::symbolTable && section->type != section_type::dynamicSymbols))
    {
        return nullptr;
    }
    Source source;
    source.label = std::format("section \"{}\"", section->name);
    source.entries = m_image.table(*section, symbolSize(), m_warnings);
    if(const Section* strings = m_image.findSection(section->link))
    {
        source.strings = m_image.table(*strings, 1, m_warnings);
    }
    source.extendedIndexes = companion(section_type::extendedIndexes, index, 4);
    source.versionNumbers = companion(section_type::gnuVersions, index, 2);
    if(!source.versionNumbers.empty() && !m_versions)
    {
        m_versions = readVersions(m_image, m_warnings);
    }

    auto table = std::make_shared<SymbolTable>();
    table->section = section->name;
    static const Versions none;
    table->symbols = read(source, m_versions ? *m_versions : none);
    m_tables.emplace(index, table);
    return table;
}

std::shared_ptr<const SymbolTable> SymbolReader::fromDynamic(const DynamicTable& dynamic)
{
    const auto address = dynamic.find(dynamic_tag::symbolTable);
    if(!address)
    {
        return nullptr;
    }
    const std::uint64_t count = countDynamicSymbols(dynamic);
    const auto sizeOf = [count](std::uint64_t entrySize)
    {
        return count > std::numeric_limits<std::uint64_t>::max() / entrySize
                   ? std::numeric_limits<std::uint64_t>::max()
                   : count * entrySize;
    };
    const auto find = [&](std::uint64_t tag, std::uint64_t entrySize)
    {
        const auto start = dynamic.find(tag);
        return start ? clip(m_image.loaded(*start), 0, sizeOf(entrySize)) : Bytes();
    };
    Source source;
    source.label = "the dynamic symbol table";
    source.entries = find(dynamic_tag::symbolTable, symbolSize());
    if(source.entries.size() < sizeOf(symbolSize()))
    {
        m_warnings.emplace_back("the dynamic symbol table goes past the end of its segment");
    }
    source.strings = dynamic.strings;
    source.extendedIndexes = find(dynamic_tag::extendedIndexes, 4);
    source.versionNumbers = find(dynamic_tag::versions, 2);

    auto table = std::make_shared<SymbolTable>();
    table->symbols = read(source, readVersions(m_image, dynamic, m_warnings));
    return table;
}

Bytes SymbolReader::companion(std::uint32_t type, std::uint32_t symbolTable, std::size_t entrySize)
{
    const auto section =
        std::ranges::find_if(m_image.sections(),
                             [&](const Section& candidate)
                             {
                                 return candidate.type == type && candidate.link == symbolTable;
                             });
    return section == m_image.sections().end() ? Bytes() : m_image.table(*section, entrySize, m_warnings);
}

/// Without section headers nothing in a usual file says how long the symbol table is. The dynamic loader does
/// not need it: it finds symbols with the hash tables.
std::uint64_t SymbolReader::countDynamicSymbols(const DynamicTable& dynamic) const
{
    if(const auto size = dynamic.find(dynamic_tag::symbolTableSize))
    {
        return *size / symbolSize();
    }
    if(m_image.header().machine == machine::mips)
    {
        if(const auto count = dynamic.find(dynamic_tag::mipsSymbolCount))
        {
            return *count;
        }
    }
    const auto count = [&](std::uint64_t tag, auto* readTable) -> std::optional<std::uint64_t>
    {
        const auto address = dynamic.find(tag);
        const auto hash = address ? readTable(m_image, m_image.loaded(*address)) : std::nullopt;
        return hash ? hash->symbolCount : std::nullopt;
    };
    if(const auto symbols = count(dynamic_tag::hash, &readHash))
    {
        return *symbols;
    }
    if(const auto symbols = count(dynamic_tag::gnuHash, &readGnuHash))
    {
        return *symbols;
    }
    // Linkers put the string table right after the symbols.
    const std::uint64_t start = dynamic.find(dynamic_tag::symbolTable).value_or(0);
    const std::uint64_t end = dynamic.find(dynamic_tag::stringTable).value_or(0);
    return end > start ? (end - start) / symbolSize() : 0;
}

Symbol SymbolReader::readSymbol(ByteReader& reader, std::uint32_t& nameOffset) const
{
    Symbol symbol;
    nameOffset = reader.u32();
    if(!m_image.is64())
    {
        symbol.value = reader.u32();
        symbol.size = reader.u32();
    }
    const std::uint8_t info = reader.u8();
    const std::uint8_t other = reader.u8();
    symbol.section = reader.u16();
    if(m_image.is64())
    {
        symbol.value = reader.u64();
        symbol.size = reader.u64();
    }
    constexpr std::uint8_t visibilityMask = 7;
    symbol.type = info & 0xfU;
    symbol.binding = info >> 4U;
    symbol.visibility = other & visibilityMask;
    symbol.other = other & static_cast<std::uint8_t>(~visibilityMask);
    symbol.special = symbol.section >= section_index::firstReserved;
    return symbol;
}

std::vector<Symbol> SymbolReader::read(const Source& source, const Versions& versions)
{
    if(!m_budget.take(source.entries.size()))
    {
        m_warnings.push_back(std::format("{} is left out: it overlaps with others", source.label));
        return {};
    }
    std::vector<Symbol> symbols;
    symbols.reserve(source.entries.size() / symbolSize());
    ByteReader reader = m_image.reader(source.entries);
    ByteReader indexes = m_image.reader(source.extendedIndexes);
    ByteReader versionNumbers = m_image.reader(source.versionNumbers);
    std::size_t corruptNames = 0;
    std::size_t lostIndexes = 0;
    while(reader.remaining() >= symbolSize())
    {
        std::uint32_t nameOffset = 0;
        Symbol symbol = readSymbol(reader, nameOffset);

        const std::optional<std::uint32_t> index =
            indexes.remaining() >= 4 ? std::optional(indexes.u32()) : std::nullopt;
        if(symbol.section == section_index::extended)
        {
            symbol.section = index.value_or(section_index::extended);
            symbol.special = !index;
            lostIndexes += index ? 0U : 1U;
        }

        const auto name = findString(source.strings, nameOffset);
        symbol.name = name.value_or("<corrupt>");
        corruptNames += name ? 0U : 1U;
        if(symbol.type == symbol_type::section && symbol.name.empty() && !symbol.special)
        {
            const Section* section = m_image.findSection(symbol.section);
            symbol.name = section != nullptr ? section->name : symbol.name;
        }

        if(versionNumbers.remaining() >= 2)
        {
            const std::uint16_t number = versionNumbers.u16();
            constexpr std::uint16_t hidden = 0x8000;
            const auto version = versions.find(number & static_cast<std::uint16_t>(~hidden));
            // 0 and 1 stand for a local symbol and one without a version.
            if((number & ~hidden) > 1 && version != versions.end())
            {
                symbol.version = version->second.name;
                symbol.defaultVersion = version->second.defined && (number & hidden) == 0 &&
                                        (symbol.special || symbol.section != section_index::undefined);
            }
        }
        symbols.push_back(symbol);
    }
    if(corruptNames != 0)
    {
        m_warnings.push_back(
            std::format("{}: {} symbols have names outside of the string table", source.label, corruptNames));
    }
    if(lostIndexes != 0)
    {
        m_warnings.push_back(
            std::format("{}: the sections of {} symbols are not known", source.label, lostIndexes));
    }
    return symbols;
}

std::vector<SymbolTable> ElfDecoder::symbolTables(Warnings& warnings) const
{
    const Image image(*this);
    SymbolReader reader(image, warnings);
    std::vector<SymbolTable> tables;
    for(std::uint32_t i = 0; i < m_sections.size(); ++i)
    {
        if(const auto table = reader.fromSection(i))
        {
            tables.push_back(*table);
        }
    }
    if(m_sections.empty())
    {
        if(const auto table = reader.fromDynamic(readDynamic(image, warnings)))
        {
            tables.push_back(*table);
        }
    }
    return tables;
}

} // namespace elf
