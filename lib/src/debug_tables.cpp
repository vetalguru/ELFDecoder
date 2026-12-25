#include <algorithm>
#include <format>
#include <map>

#include "debug_reader.h"

namespace elf
{

namespace
{

/// The version of a table. Throws if it is not the expected one.
void readVersion(DebugReader& reader, std::uint16_t expected)
{
    const std::uint16_t version = reader.u16();
    if(version != expected)
    {
        throw DebugError(std::format("version {} is not supported", version));
    }
}

DebugAddressSet readAddressSet(DebugReader& reader, std::uint64_t start)
{
    DebugAddressSet set;
    set.offset = start;
    readVersion(reader, 2);
    set.unit = reader.offset();
    reader.setAddressSize(reader.u8());
    const std::uint8_t segmentSize = reader.u8();
    // The pairs start at a multiple of their size.
    const std::uint64_t size = 2U * reader.addressSize + segmentSize;
    reader.take((size - (reader.position() - start) % size) % size);
    while(reader.remaining() >= size)
    {
        reader.take(segmentSize);
        const std::uint64_t address = reader.address();
        const std::uint64_t length = reader.address();
        if(address == 0 && length == 0)
        {
            break;
        }
        set.ranges.emplace_back(address, length);
    }
    return set;
}

/// Reads one index of .debug_names.
class NameIndexReader
{
public:
    NameIndexReader(const DebugInfo::Sections& sections, DebugReader& reader)
        : m_sections(sections)
        , m_reader(reader)
    {
    }

    DebugNameIndex read(std::uint64_t start)
    {
        DebugNameIndex index;
        index.offset = start;
        readVersion(m_reader, 5);
        m_reader.u16();
        const std::uint32_t unitCount = m_reader.u32();
        const std::uint32_t typeUnitCount = m_reader.u32();
        const std::uint32_t foreignCount = m_reader.u32();
        index.buckets = m_reader.u32();
        const std::uint32_t nameCount = m_reader.u32();
        const std::uint32_t abbreviationsSize = m_reader.u32();
        const std::uint32_t augmentationSize = m_reader.u32();
        const Bytes augmentation = m_reader.take((std::uint64_t{augmentationSize} + 3) / 4 * 4);
        index.augmentation =
            DebugReader(augmentation, m_reader.order()).remaining() > 0 ? textOf(augmentation) : "";
        index.units = readNumbers(unitCount, m_reader.offsetSize);
        index.typeUnits = readNumbers(typeUnitCount, m_reader.offsetSize);
        index.foreignTypeUnits = readNumbers(foreignCount, 8);
        m_reader.take(std::uint64_t{index.buckets} * 4);
        const auto hashes = index.buckets != 0 ? readNumbers(nameCount, 4) : std::vector<std::uint64_t>(0);
        const auto names = readNumbers(nameCount, m_reader.offsetSize);
        const auto entries = readNumbers(nameCount, m_reader.offsetSize);
        const DebugReader abbreviations = m_sections.reader(m_reader.take(abbreviationsSize));
        readAbbreviations(abbreviations);
        const std::uint64_t pool = m_reader.position();
        for(std::size_t i = 0; i < nameCount; ++i)
        {
            DebugNameIndex::Name name;
            const Bytes strings = m_sections.find(DebugPart::Texts, false);
            name.name = names[i] < strings.size() ? findString(strings, names[i]).value_or("") : "";
            name.hash = i < hashes.size() ? static_cast<std::uint32_t>(hashes[i]) : 0;
            name.entries = readEntries(pool, entries[i]);
            index.names.push_back(std::move(name));
        }
        return index;
    }

private:
    static std::string_view textOf(Bytes bytes)
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as characters
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return text.substr(0, text.find('\0'));
    }

    std::vector<std::uint64_t> readNumbers(std::uint32_t count, std::size_t size)
    {
        DebugReader numbers = m_sections.reader(m_reader.take(std::uint64_t{count} * size));
        std::vector<std::uint64_t> result;
        while(numbers.remaining() > 0)
        {
            result.push_back(numbers.number(size));
        }
        return result;
    }

    void readAbbreviations(DebugReader reader)
    {
        while(reader.remaining() > 0)
        {
            const std::uint64_t code = reader.uleb128();
            if(code == 0)
            {
                return;
            }
            Abbreviation abbreviation;
            abbreviation.tag = reader.uleb128();
            while(true)
            {
                AttributeForm attribute;
                attribute.name = reader.uleb128();
                attribute.form = reader.uleb128();
                if(attribute.form == debug_form::implicitConstant)
                {
                    attribute.constant = reader.sleb128();
                }
                if(attribute.name == 0 && attribute.form == 0)
                {
                    break;
                }
                abbreviation.attributes.push_back(attribute);
            }
            m_abbreviations.emplace(code, std::move(abbreviation));
        }
    }

    std::vector<DebugNameIndex::Entry> readEntries(std::uint64_t pool, std::uint64_t offset)
    {
        std::vector<DebugNameIndex::Entry> result;
        m_reader.seek(pool + offset);
        DebugUnit unit;
        unit.version = 5;
        while(true)
        {
            DebugNameIndex::Entry entry;
            entry.offset = m_reader.position() - pool;
            const std::uint64_t code = m_reader.uleb128();
            if(code == 0)
            {
                return result;
            }
            const auto abbreviation = m_abbreviations.find(code);
            // Each entry belongs to one name, so together they are not more than the bytes.
            if(abbreviation == m_abbreviations.end() ||
               ++m_entries > m_reader.position() + m_reader.remaining())
            {
                throw DebugError(std::format("the entry at {:#x} is damaged", entry.offset));
            }
            entry.tag = abbreviation->second.tag;
            for(AttributeForm form : abbreviation->second.attributes)
            {
                entry.values.emplace_back(form.name, readForm(m_reader, form, unit).number);
            }
            result.push_back(std::move(entry));
        }
    }

    const DebugInfo::Sections& m_sections;
    DebugReader& m_reader;
    Abbreviations m_abbreviations;
    std::uint64_t m_entries = 0;
};

using Macro = DebugMacroTable::Macro;

/// Reads .debug_macro, which has more tables one after another, and .debug_macinfo.
class MacroReader
{
public:
    MacroReader(const DebugInfo::Sections& sections, const std::vector<DebugUnit>& units,
                const DebugSection& section, Warnings& warnings)
        : m_sections(sections)
        , m_units(units)
        , m_section(section)
        , m_warnings(warnings)
        , m_reader(sections.reader(section.bytes))
        , m_isOld(section.name.find("macinfo") != std::string_view::npos)
    {
        m_unit.isSplit = section.name.ends_with(".dwo");
    }

    void read(std::vector<DebugMacroTable>& tables)
    {
        while(m_reader.remaining() > 0)
        {
            DebugMacroTable table;
            table.section = m_section.name;
            table.offset = m_reader.position();
            std::string problem;
            try
            {
                readTable(table);
            }
            catch(const DebugError& error)
            {
                problem = error.what();
            }
            catch(const std::out_of_range&)
            {
                problem = "the table is cut off";
            }
            if(!table.macros.empty() || problem.empty())
            {
                tables.push_back(table);
            }
            // Where the next table starts is known only from the end of this one.
            if(!problem.empty())
            {
                m_warnings.push_back(debugProblem(m_section.name, table.offset, problem));
                return;
            }
        }
    }

private:
    void readTable(DebugMacroTable& table)
    {
        m_others.clear();
        if(!m_isOld)
        {
            table.version = m_reader.u16();
            if(table.version != 4 && table.version != 5)
            {
                throw DebugError(std::format("version {} is not supported", table.version));
            }
            const std::uint8_t flags = m_reader.u8();
            m_reader.offsetSize = (flags & 1U) != 0 ? 8 : 4;
            if((flags & 2U) != 0)
            {
                table.lineTable = m_reader.offset();
            }
            if((flags & 4U) != 0)
            {
                readOperands();
            }
        }
        m_unit.offsetSize = m_reader.offsetSize;
        m_unit.version = table.version;
        // The unit that uses the table knows where its texts are. Tables that it imports come after it.
        const auto unit = std::ranges::find_if(m_units,
                                               [&](const DebugUnit& candidate)
                                               {
                                                   return !m_isOld && candidate.macroTable == table.offset &&
                                                          candidate.isSplit == m_unit.isSplit;
                                               });
        if(unit != m_units.end())
        {
            m_unit.stringOffsetsBase = unit->stringOffsetsBase;
        }
        for(std::uint8_t kind = m_reader.u8(); kind != 0; kind = m_reader.u8())
        {
            table.macros.push_back(m_isOld ? readOld(kind) : readNew(kind));
        }
    }

    /// Forms of the operands for kinds that the standard does not have.
    void readOperands()
    {
        for(int count = m_reader.u8(); count > 0; --count)
        {
            const std::uint8_t kind = m_reader.u8();
            const Bytes forms = m_reader.take(m_reader.uleb128());
            m_others[kind] = forms;
        }
    }

    DebugValue readValue(std::uint64_t form)
    {
        AttributeForm attribute{.name = 0, .form = form};
        DebugValue value = readForm(m_reader, attribute, m_unit);
        resolveValue(m_sections, m_unit, attribute.form, value);
        return value;
    }

    Macro readText(Macro::Kind kind, std::uint64_t form)
    {
        Macro macro{.kind = kind, .text = {}};
        macro.line = m_reader.uleb128();
        macro.text = readValue(form).text;
        return macro;
    }

    Macro readFile()
    {
        Macro macro{.kind = Macro::Kind::StartFile, .text = {}};
        macro.line = m_reader.uleb128();
        macro.number = m_reader.uleb128();
        return macro;
    }

    Macro readOld(std::uint8_t kind)
    {
        switch(kind)
        {
        case 1:
        case 2:
            return readText(kind == 1 ? Macro::Kind::Define : Macro::Kind::Undefine, debug_form::string);
        case 3:
            return readFile();
        case 4:
            return {.kind = Macro::Kind::EndFile, .text = {}};
        case 0xff:
            return readText(Macro::Kind::Vendor, debug_form::string);
        default:
            throw DebugError(std::format("the kind {:#x} of a macro is not known", kind));
        }
    }

    Macro readNew(std::uint8_t kind)
    {
        // Definitions have an odd number, undefinitions the next one.
        const Macro::Kind definition = kind % 2 != 0 ? Macro::Kind::Define : Macro::Kind::Undefine;
        switch(kind)
        {
        case 1:
        case 2:
            return readText(definition, debug_form::string);
        case 3:
            return readFile();
        case 4:
            return {.kind = Macro::Kind::EndFile, .text = {}};
        case 5:
        case 6:
            // GCC writes an index into .dwo files of version 4.
            return readText(definition, m_unit.isSplit && m_unit.version < 5 ? debug_form::gnuStringIndex
                                                                             : debug_form::stringOffset);
        case 7: // import
            return {.kind = Macro::Kind::Import, .number = m_reader.offset(), .text = {}};
        case 8: // define_sup
        case 9: // undef_sup
            return readText(kind == 8 ? Macro::Kind::Define : Macro::Kind::Undefine, 0x1d);
        case 10: // import_sup
            return {.kind = Macro::Kind::Import, .number = m_reader.offset(), .text = {}};
        case 11:
        case 12:
            return readText(definition, debug_form::stringIndex);
        default:
            break;
        }
        const auto forms = m_others.find(kind);
        if(forms == m_others.end())
        {
            throw DebugError(std::format("the kind {:#x} of a macro is not known", kind));
        }
        for(const std::uint8_t form : forms->second)
        {
            readValue(form);
        }
        return {.kind = Macro::Kind::Vendor, .number = kind, .text = {}};
    }

    const DebugInfo::Sections& m_sections;
    const std::vector<DebugUnit>& m_units;
    const DebugSection& m_section;
    Warnings& m_warnings;
    DebugReader m_reader;
    bool m_isOld;
    DebugUnit m_unit;
    std::map<std::uint8_t, Bytes> m_others;
};

DebugPackageIndex readPackageIndex(DebugReader reader)
{
    DebugPackageIndex index;
    // Version 5 has 2 bytes for the version and 2 more, version 2 of GNU has 4.
    const Bytes version = reader.take(4);
    DebugReader wide(version, reader.order());
    index.version = wide.u32();
    constexpr std::uint32_t gnuVersion = 2;
    if(index.version != gnuVersion)
    {
        index.version = DebugReader(version, reader.order()).u16();
        if(index.version != 5)
        {
            throw DebugError(std::format("version {} is not supported", index.version));
        }
    }
    const std::uint32_t columns = reader.u32();
    const std::uint32_t units = reader.u32();
    const std::uint32_t slots = reader.u32();
    DebugReader signatures(reader.take(std::uint64_t{slots} * 8), reader.order());
    DebugReader rows(reader.take(std::uint64_t{slots} * 4), reader.order());
    std::vector<std::uint32_t> sections;
    const std::uint64_t rowSize = std::uint64_t{columns} * 4;
    DebugReader header(reader.take(rowSize), reader.order());
    while(header.remaining() > 0)
    {
        sections.push_back(header.u32());
    }
    const Bytes offsets = reader.take(units * rowSize);
    const Bytes sizes = reader.take(units * rowSize);
    std::vector<bool> isUsed(units);
    while(rows.remaining() > 0)
    {
        const std::uint32_t row = rows.u32();
        DebugPackageIndex::Unit unit;
        unit.signature = signatures.u64();
        if(row == 0)
        {
            continue;
        }
        if(row > units || isUsed[row - 1])
        {
            throw DebugError("the hash table is damaged");
        }
        isUsed[row - 1] = true;
        DebugReader rowOffsets(offsets, reader.order());
        DebugReader rowSizes(sizes, reader.order());
        rowOffsets.seek((row - 1) * rowSize);
        rowSizes.seek((row - 1) * rowSize);
        for(const std::uint32_t section : sections)
        {
            unit.parts.push_back({.section = section, .offset = rowOffsets.u32(), .size = rowSizes.u32()});
        }
        index.units.push_back(std::move(unit));
    }
    return index;
}

} // namespace

std::vector<DebugAddressSet> DebugInfo::addressSets(Warnings& warnings) const
{
    std::vector<DebugAddressSet> sets;
    for(const DebugSection* section : m_sections->findAll(".debug_aranges"))
    {
        forEachUnit(*m_sections, *section, warnings,
                    [&](DebugReader& reader, std::uint64_t start)
                    {
                        sets.push_back(readAddressSet(reader, start));
                    });
    }
    return sets;
}

std::vector<DebugNameSet> DebugInfo::nameSets(Warnings& warnings) const
{
    std::vector<DebugNameSet> sets;
    for(const std::string_view name :
        {".debug_pubnames", ".debug_pubtypes", ".debug_gnu_pubnames", ".debug_gnu_pubtypes"})
    {
        const bool hasFlags = name.starts_with(".debug_gnu");
        for(const DebugSection* section : m_sections->findAll(name))
        {
            forEachUnit(*m_sections, *section, warnings,
                        [&](DebugReader& reader, std::uint64_t start)
                        {
                            DebugNameSet set;
                            set.section = section->name;
                            set.offset = start;
                            readVersion(reader, 2);
                            set.unit = reader.offset();
                            // The size of the unit.
                            reader.offset();
                            while(reader.remaining() >= reader.offsetSize)
                            {
                                const std::uint64_t entry = reader.offset();
                                if(entry == 0)
                                {
                                    break;
                                }
                                const std::uint8_t flags = hasFlags ? reader.u8() : 0;
                                set.names.push_back({.name = reader.text(), .entry = entry, .flags = flags});
                            }
                            sets.push_back(std::move(set));
                        });
        }
    }
    return sets;
}

std::vector<DebugNameIndex> DebugInfo::nameIndexes(Warnings& warnings) const
{
    std::vector<DebugNameIndex> indexes;
    for(const DebugSection* section : m_sections->findAll(".debug_names"))
    {
        forEachUnit(*m_sections, *section, warnings,
                    [&](DebugReader& reader, std::uint64_t start)
                    {
                        indexes.push_back(NameIndexReader(*m_sections, reader).read(start));
                    });
    }
    return indexes;
}

std::vector<DebugMacroTable> DebugInfo::macroTables(Warnings& warnings) const
{
    std::vector<DebugMacroTable> tables;
    for(const std::string_view name :
        {".debug_macro", ".debug_macinfo", ".debug_macro.dwo", ".debug_macinfo.dwo"})
    {
        for(const DebugSection* section : m_sections->findAll(name))
        {
            MacroReader(*m_sections, m_units, *section, warnings).read(tables);
        }
    }
    return tables;
}

std::vector<DebugAddressTable> DebugInfo::addressTables(Warnings& warnings) const
{
    std::vector<DebugAddressTable> tables;
    // Before version 5 there is no header, the units say where their parts start.
    const bool hasHeaders = std::ranges::any_of(m_units,
                                                [](const DebugUnit& unit)
                                                {
                                                    return unit.version >= 5;
                                                });
    const auto readAddresses = [](DebugReader& reader, DebugAddressTable& table)
    {
        while(reader.remaining() >= reader.addressSize)
        {
            table.addresses.push_back(reader.address());
        }
    };
    for(const DebugSection* section : m_sections->findAll(".debug_addr"))
    {
        if(!hasHeaders)
        {
            DebugReader reader = m_sections->reader(section->bytes);
            reader.addressSize = m_sections->addressSize();
            DebugAddressTable table;
            table.version = 4;
            readAddresses(reader, table);
            tables.push_back(std::move(table));
            continue;
        }
        forEachUnit(*m_sections, *section, warnings,
                    [&](DebugReader& reader, std::uint64_t start)
                    {
                        readVersion(reader, 5);
                        reader.setAddressSize(reader.u8());
                        // The size of a segment selector.
                        reader.u8();
                        DebugAddressTable table;
                        table.offset = start;
                        table.version = 5;
                        readAddresses(reader, table);
                        tables.push_back(std::move(table));
                    });
    }
    return tables;
}

std::vector<DebugPackageIndex> readPackageIndexes(const DebugInfo::Sections& sections, Warnings& warnings)
{
    std::vector<DebugPackageIndex> indexes;
    for(const std::string_view name : {".debug_cu_index", ".debug_tu_index"})
    {
        for(const DebugSection* section : sections.findAll(name))
        {
            try
            {
                indexes.push_back(readPackageIndex(sections.reader(section->bytes)));
                indexes.back().section = section->name;
            }
            catch(const DebugError& problem)
            {
                warnings.push_back(debugProblem(section->name, 0, problem.what()));
            }
            catch(const std::out_of_range&)
            {
                warnings.push_back(debugProblem(section->name, 0, "the index is cut off"));
            }
        }
    }
    return indexes;
}

std::vector<DebugPackageIndex> DebugInfo::packageIndexes(Warnings& warnings) const
{
    return readPackageIndexes(*m_sections, warnings);
}

} // namespace elf
