#include <algorithm>
#include <format>

#include "dynamic.h"
#include "elfdecoder.h"
#include "image.h"
#include "symbols.h"

namespace elf
{

namespace
{

using Kind = RelocationTable::Kind;

std::size_t entrySize(const Image& image, Kind kind)
{
    const std::size_t numberSize = image.is64() ? 8 : 4;
    switch(kind)
    {
    case Kind::Rel:
        return 2 * numberSize;
    case Kind::Rela:
        return 3 * numberSize;
    case Kind::Relr:
        break;
    }
    return numberSize;
}

Relocation readRelocation(const Image& image, ByteReader& reader, Kind kind)
{
    const std::uint16_t machine = image.header().machine;
    Relocation relocation;
    relocation.offset = reader.word();
    if(!image.is64())
    {
        relocation.info = reader.u32();
        relocation.symbol = static_cast<std::uint32_t>(relocation.info >> 8U);
        relocation.type = relocation.info & 0xffU;
        relocation.addend = kind == Kind::Rela ? static_cast<std::int32_t>(reader.u32()) : 0;
        return relocation;
    }
    if(machine == machine::mips)
    {
        // Not one number, but a symbol and four single bytes, whatever the byte order is.
        relocation.symbol = reader.u32();
        const Bytes types = reader.take(4);
        relocation.type = std::uint32_t{types[0]} << 24U | std::uint32_t{types[1]} << 16U |
                          std::uint32_t{types[2]} << 8U | types[3];
        relocation.info = std::uint64_t{relocation.symbol} << 32U | relocation.type;
    }
    else
    {
        relocation.info = reader.u64();
        relocation.symbol = static_cast<std::uint32_t>(relocation.info >> 32U);
        relocation.type = static_cast<std::uint32_t>(relocation.info);
        if(machine == machine::sparcV9)
        {
            // The upper 24 bits of the type are a second addend with a sign.
            constexpr std::int32_t sign = 0x800000;
            relocation.secondAddend = (static_cast<std::int32_t>(relocation.type >> 8U) ^ sign) - sign;
            relocation.type &= 0xffU;
        }
    }
    relocation.addend = kind == Kind::Rela ? static_cast<std::int64_t>(reader.u64()) : 0;
    return relocation;
}

/// The compact table: an even number is an address, an odd one has a bit for each of the words that follow
/// it.
std::vector<std::uint64_t> readPlaces(const Image& image, Bytes data)
{
    const std::size_t wordSize = image.is64() ? 8 : 4;
    const std::uint64_t addressMask = image.is64() ? ~std::uint64_t{0} : 0xffffffffU;
    std::vector<std::uint64_t> places;
    std::uint64_t next = 0;
    ByteReader reader = image.reader(data);
    while(reader.remaining() >= wordSize)
    {
        const std::uint64_t entry = reader.word();
        if((entry & 1U) == 0)
        {
            places.push_back(entry);
            next = entry + wordSize;
            continue;
        }
        std::uint64_t place = next;
        for(std::uint64_t bits = entry >> 1U; bits != 0; bits >>= 1U)
        {
            if((bits & 1U) != 0)
            {
                places.push_back(place & addressMask);
            }
            place += wordSize;
        }
        next += (wordSize * 8 - 1) * wordSize;
    }
    return places;
}

class RelocationReader
{
public:
    RelocationReader(const Image& image, Warnings& warnings)
        : m_image(image)
        , m_warnings(warnings)
        , m_budget(image.content().size())
    {
    }

    void read(RelocationTable table, Bytes data)
    {
        if(data.empty())
        {
            return;
        }
        if(!m_budget.take(data.size()))
        {
            m_warnings.push_back(
                std::format("relocations \"{}\" are left out: they overlap with others", table.section));
            return;
        }
        if(table.kind == Kind::Relr)
        {
            table.places = readPlaces(m_image, data);
        }
        else
        {
            readEntries(table, data);
        }
        tables.push_back(std::move(table));
    }

    std::vector<RelocationTable> tables;

private:
    void readEntries(RelocationTable& table, Bytes data)
    {
        const std::size_t size = entrySize(m_image, table.kind);
        table.relocations.reserve(data.size() / size);
        ByteReader reader = m_image.reader(data);
        std::size_t lostSymbols = 0;
        while(reader.remaining() >= size)
        {
            const Relocation relocation = readRelocation(m_image, reader, table.kind);
            lostSymbols += relocation.symbol != 0 && table.findSymbol(relocation) == nullptr ? 1U : 0U;
            table.relocations.push_back(relocation);
        }
        if(lostSymbols != 0)
        {
            m_warnings.push_back(
                std::format("relocations \"{}\": {} of them refer to symbols that are not there",
                            table.section, lostSymbols));
        }
    }

    const Image& m_image;
    Warnings& m_warnings;
    Budget m_budget;
};

std::vector<RelocationTable> readSections(const Image& image, Warnings& warnings)
{
    SymbolReader symbols(image, warnings);
    RelocationReader reader(image, warnings);
    std::uint32_t index = 0;
    for(const Section& section : image.sections())
    {
        RelocationTable table;
        table.section = section.name;
        table.sectionIndex = index++;
        if(section.type == section_type::rela || section.type == section_type::rel)
        {
            table.kind = section.type == section_type::rela ? Kind::Rela : Kind::Rel;
            table.symbols = symbols.fromSection(section.link);
            const Section* target = section.info != 0 ? image.findSection(section.info) : nullptr;
            table.target = target != nullptr ? target->name : std::string_view();
            table.targetIndex = target != nullptr ? section.info : 0;
        }
        else if(section.type == section_type::relr)
        {
            table.kind = Kind::Relr;
        }
        else
        {
            continue;
        }
        const Bytes data = image.table(section, entrySize(image, table.kind), warnings);
        reader.read(std::move(table), data);
    }
    return std::move(reader.tables);
}

std::vector<RelocationTable> readFromDynamic(const Image& image, Warnings& warnings)
{
    const DynamicTable dynamic = readDynamic(image, warnings);
    const auto symbols = SymbolReader(image, warnings).fromDynamic(dynamic);
    RelocationReader reader(image, warnings);
    const std::uint64_t jumpStart = dynamic.find(dynamic_tag::jumpRel).value_or(0);
    const std::uint64_t jumpSize = dynamic.find(dynamic_tag::pltRelSize).value_or(0);
    const auto read = [&](std::string_view name, Kind kind, std::uint64_t addressTag, std::uint64_t sizeTag)
    {
        RelocationTable table;
        table.section = name;
        table.kind = kind;
        table.symbols = kind == Kind::Relr ? nullptr : symbols;
        Bytes data = dynamicBytes(image, dynamic, addressTag, sizeTag, warnings);
        // Some linkers count the relocations of the procedure linkage table also as a part of the others.
        const std::uint64_t before = jumpStart - dynamic.find(addressTag).value_or(0);
        if(addressTag != dynamic_tag::jumpRel && before < data.size() && data.size() - before == jumpSize)
        {
            data = data.first(static_cast<std::size_t>(before));
        }
        reader.read(std::move(table), data);
    };
    read("DT_RELR", Kind::Relr, dynamic_tag::relr, dynamic_tag::relrSize);
    read("DT_REL", Kind::Rel, dynamic_tag::rel, dynamic_tag::relSize);
    read("DT_RELA", Kind::Rela, dynamic_tag::rela, dynamic_tag::relaSize);
    const bool rela = dynamic.find(dynamic_tag::pltRel) == dynamic_tag::rela;
    read("DT_JMPREL", rela ? Kind::Rela : Kind::Rel, dynamic_tag::jumpRel, dynamic_tag::pltRelSize);
    return std::move(reader.tables);
}

} // namespace

const Symbol* RelocationTable::findSymbol(const Relocation& relocation) const
{
    const bool found = relocation.symbol != 0 && symbols && relocation.symbol < symbols->symbols.size();
    return found ? &symbols->symbols[relocation.symbol] : nullptr;
}

std::vector<RelocationTable> ElfDecoder::relocationTables(Warnings& warnings) const
{
    const Image image(*this);
    return m_sections.empty() ? readFromDynamic(image, warnings) : readSections(image, warnings);
}

} // namespace elf
