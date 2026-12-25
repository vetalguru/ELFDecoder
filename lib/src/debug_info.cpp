#include <algorithm>
#include <array>
#include <format>

#include "debug_reader.h"
#include "relocate.h"

namespace elf
{

namespace
{

/// Attributes whose value can be an offset in another section. Before version 4 only the size of the number
/// shows it.
constexpr std::array offsetAttributes{std::uint64_t{0x02}, std::uint64_t{0x10}, std::uint64_t{0x19},
                                      std::uint64_t{0x2a}, std::uint64_t{0x38}, std::uint64_t{0x40},
                                      std::uint64_t{0x43}, std::uint64_t{0x46}, std::uint64_t{0x48},
                                      std::uint64_t{0x4a}, std::uint64_t{0x4d}, std::uint64_t{0x55}};

/// Attributes whose blocks of bytes are expressions. Since version 4 there is a form for them, but Go still
/// writes blocks.
constexpr std::array expressionAttributes{
    std::uint64_t{0x02},   std::uint64_t{0x0b},   std::uint64_t{0x0c},   std::uint64_t{0x0d},
    std::uint64_t{0x19},   std::uint64_t{0x22},   std::uint64_t{0x2a},   std::uint64_t{0x2e},
    std::uint64_t{0x2f},   std::uint64_t{0x37},   std::uint64_t{0x38},   std::uint64_t{0x40},
    std::uint64_t{0x46},   std::uint64_t{0x48},   std::uint64_t{0x4a},   std::uint64_t{0x4d},
    std::uint64_t{0x4e},   std::uint64_t{0x4f},   std::uint64_t{0x50},   std::uint64_t{0x51},
    std::uint64_t{0x71},   std::uint64_t{0x7e},   std::uint64_t{0x7f},   std::uint64_t{0x80},
    std::uint64_t{0x81},   std::uint64_t{0x82},   std::uint64_t{0x83},   std::uint64_t{0x84},
    std::uint64_t{0x85},   std::uint64_t{0x86},   std::uint64_t{0x2111}, std::uint64_t{0x2112},
    std::uint64_t{0x2113}, std::uint64_t{0x2114}, std::uint64_t{0x2115}};

bool isOneOf(const auto& attributes, std::uint64_t name)
{
    return std::ranges::find(attributes, name) != attributes.end();
}

Abbreviations readAbbreviations(DebugReader& reader)
{
    Abbreviations result;
    for(std::uint64_t code = reader.uleb128(); code != 0; code = reader.uleb128())
    {
        Abbreviation abbreviation;
        abbreviation.tag = reader.uleb128();
        abbreviation.hasChildren = reader.u8() != 0;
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
        result.emplace(code, std::move(abbreviation));
        // The last table can end with the section.
        if(reader.remaining() == 0)
        {
            break;
        }
    }
    return result;
}

/// The entry at the position of the reader, or nothing for the mark at the end of the children of another
/// one.
struct RawEntry
{
    DebugEntry entry;
    bool hasChildren = false;
};

std::optional<RawEntry> readEntry(const DebugInfo::Sections& sections, const DebugUnit& unit,
                                  const Abbreviations& abbreviations, DebugReader& reader,
                                  bool isResolved = true)
{
    RawEntry result;
    result.entry.offset = reader.position();
    const std::uint64_t code = reader.uleb128();
    if(code == 0)
    {
        return std::nullopt;
    }
    const auto abbreviation = abbreviations.find(code);
    if(abbreviation == abbreviations.end())
    {
        throw DebugError(
            std::format("the entry at {:#x} has an unknown abbreviation {}", result.entry.offset, code));
    }
    result.entry.tag = abbreviation->second.tag;
    result.hasChildren = abbreviation->second.hasChildren;
    result.entry.attributes.reserve(abbreviation->second.attributes.size());
    for(AttributeForm form : abbreviation->second.attributes)
    {
        DebugAttribute attribute;
        attribute.value = readForm(reader, form, unit);
        attribute.name = form.name;
        attribute.form = form.form;
        if(isResolved)
        {
            resolveValue(sections, unit, attribute.form, attribute.value);
        }
        result.entry.attributes.push_back(attribute);
    }
    return result;
}

/// The number of an attribute of the first entry, if it is there.
std::optional<std::uint64_t> findNumber(const DebugEntry& entry, std::uint64_t name)
{
    const DebugValue* const value = entry.find(name);
    return value != nullptr ? std::optional(value->number) : std::nullopt;
}

/// Reads the headers of all units.
class UnitReader
{
public:
    UnitReader(DebugInfo::Sections& sections, Warnings& warnings)
        : m_sections(sections)
        , m_warnings(warnings)
    {
    }

    std::vector<DebugUnit> read()
    {
        readPackage();
        for(const std::string_view name :
            {".debug_info", ".debug_types", ".debug_info.dwo", ".debug_types.dwo"})
        {
            for(const DebugSection* section : m_sections.findAll(name))
            {
                m_isTypes = name.starts_with(".debug_types");
                m_isSplit = name.ends_with(".dwo");
                forEachUnit(m_sections, *section, m_warnings,
                            [&](DebugReader& reader, std::uint64_t start)
                            {
                                readUnit(*section, reader, start);
                            });
            }
        }
        // They are searched by their offsets.
        std::ranges::sort(m_units, {},
                          [](const DebugUnit& unit)
                          {
                              return std::pair(unit.sectionNumber, unit.offset);
                          });
        return std::move(m_units);
    }

private:
    void readUnit(const DebugSection& section, DebugReader& reader, std::uint64_t start)
    {
        DebugUnit unit;
        unit.section = section.name;
        unit.sectionNumber = static_cast<std::size_t>(&section - m_sections.sections.data());
        unit.offset = start;
        unit.size = reader.position() + reader.remaining() - start;
        unit.offsetSize = reader.offsetSize;
        unit.isSplit = m_isSplit;
        unit.version = reader.u16();
        if(unit.version < 2 || unit.version > 5)
        {
            throw DebugError(std::format("version {} is not supported", unit.version));
        }
        if(unit.version >= 5)
        {
            unit.type = reader.u8();
            reader.setAddressSize(reader.u8());
            unit.abbreviations = reader.offset();
        }
        else
        {
            unit.type = m_isTypes ? unit_type::type : unit_type::compile;
            unit.abbreviations = reader.offset();
            reader.setAddressSize(reader.u8());
        }
        unit.addressSize = reader.addressSize;
        const bool isType = unit.type == unit_type::type || unit.type == unit_type::splitType;
        if(isType || unit.type == unit_type::skeleton || unit.type == unit_type::splitCompile)
        {
            unit.signature = reader.u64();
        }
        if(isType)
        {
            unit.typeOffset = reader.offset();
        }
        unit.entries = reader.position();
        unit.abbreviations += findPart(unit, 3);
        loadAbbreviations(unit);
        findBases(unit, reader);
        m_units.push_back(unit);
    }

    void loadAbbreviations(const DebugUnit& unit)
    {
        const std::pair key(unit.isSplit, unit.abbreviations);
        if(m_sections.abbreviations.contains(key))
        {
            return;
        }
        const Bytes table = m_sections.find(DebugPart::Declarations, unit.isSplit);
        DebugReader reader = m_sections.reader(table);
        reader.seek(unit.abbreviations);
        // Each table is read once, but forged units can start at any place in one table.
        std::uint64_t& done = m_read.at(unit.isSplit ? 1 : 0);
        if(done > 4 * std::uint64_t{table.size()})
        {
            throw DebugError("its abbreviations overlap with others");
        }
        done += reader.remaining();
        m_sections.abbreviations.emplace(key, readAbbreviations(reader));
        done -= reader.remaining();
    }

    /// In a .dwp file each section has the parts of all units, and an index says where they start.
    [[nodiscard]] std::uint64_t findPart(const DebugUnit& unit, std::uint32_t id) const
    {
        const auto parts =
            m_parts.find({unit.type == unit_type::type || unit.type == unit_type::splitType, unit.offset});
        if(!unit.isSplit || parts == m_parts.end())
        {
            return 0;
        }
        const auto part = parts->second.find(id);
        return part != parts->second.end() ? part->second : 0;
    }

    void readPackage()
    {
        for(const DebugPackageIndex& index : readPackageIndexes(m_sections, m_warnings))
        {
            const bool isTypes = index.section.find("_tu_") != std::string_view::npos;
            for(const DebugPackageIndex::Unit& unit : index.units)
            {
                std::map<std::uint32_t, std::uint64_t> parts;
                for(const DebugPackageIndex::Part& part : unit.parts)
                {
                    parts[part.section] = part.offset;
                }
                // 1 is .debug_info, 2 is .debug_types.
                const auto start = std::ranges::find_if(unit.parts,
                                                        [](const DebugPackageIndex::Part& part)
                                                        {
                                                            return part.section == 1 || part.section == 2;
                                                        });
                if(start != unit.parts.end())
                {
                    m_parts[{isTypes, start->offset}] = std::move(parts);
                }
            }
        }
    }

    /// The first entry says where the parts of the unit in other sections are.
    void findBases(DebugUnit& unit, DebugReader reader)
    {
        if(unit.isSplit)
        {
            // There the parts are at the start of their sections, after a header.
            const std::uint64_t header = unit.offsetSize == 8 ? 16 : 8;
            const bool hasHeaders = unit.version >= 5;
            unit.stringOffsetsBase = findPart(unit, 6) + (hasHeaders ? header : 0);
            unit.rangeListsBase = findPart(unit, 8) + (hasHeaders ? header + 4 : 0);
            unit.locationListsBase = findPart(unit, 5) + (hasHeaders ? header + 4 : 0);
        }
        if(reader.remaining() == 0)
        {
            return;
        }
        const auto& abbreviations = m_sections.abbreviations.at({unit.isSplit, unit.abbreviations});
        // Its own values can be found only with these bases.
        const auto first = readEntry(m_sections, unit, abbreviations, reader, false);
        if(!first)
        {
            return;
        }
        using namespace debug_attribute;
        const auto set = [&](std::uint64_t& base, std::uint64_t name)
        {
            base = findNumber(first->entry, name).value_or(base);
        };
        set(unit.stringOffsetsBase, stringOffsetsBase);
        set(unit.addressBase, addressBase);
        set(unit.addressBase, gnuAddressBase);
        set(unit.rangeListsBase, rangeListsBase);
        set(unit.rangeListsBase, gnuRangesBase);
        set(unit.locationListsBase, locationListsBase);
        unit.lineTable = findNumber(first->entry, lineTable);
        if(unit.lineTable)
        {
            *unit.lineTable += findPart(unit, 4);
        }
        unit.macroTable = findNumber(first->entry, unit.version >= 5 ? macros : gnuMacros);
        if(unit.macroTable)
        {
            *unit.macroTable += findPart(unit, unit.version >= 5 ? 7 : 8);
        }
        if(!unit.signature)
        {
            unit.signature = findNumber(first->entry, gnuSplitId);
        }
        // The address can need the base that was just found.
        const auto low = std::ranges::find(first->entry.attributes, lowAddress, &DebugAttribute::name);
        if(low != first->entry.attributes.end())
        {
            DebugValue value = low->value;
            resolveValue(m_sections, unit, low->form, value);
            unit.lowAddress = value.kind == DebugValue::Kind::Address ? value.number : 0;
        }
    }

    DebugInfo::Sections& m_sections;
    Warnings& m_warnings;
    std::vector<DebugUnit> m_units;
    bool m_isTypes = false;
    bool m_isSplit = false;
    /// For .dwp files: by the kind and the offset of a unit, the offsets of its parts by the number of the
    /// section.
    std::map<std::pair<bool, std::uint64_t>, std::map<std::uint32_t, std::uint64_t>> m_parts;
    /// Size of all tables of abbreviations that were read: for the usual units and for split ones.
    std::array<std::uint64_t, 2> m_read{};
};

} // namespace

DebugReader readerForUnit(const DebugInfo::Sections& sections, const DebugUnit& unit)
{
    const Bytes bytes = sections.sections.at(unit.sectionNumber).bytes;
    DebugReader reader = sections.reader(bytes.first(static_cast<std::size_t>(unit.offset + unit.size)));
    reader.offsetSize = unit.offsetSize;
    reader.addressSize = unit.addressSize;
    return reader;
}

DebugValue readForm(DebugReader& reader, AttributeForm& attribute, const DebugUnit& unit)
{
    using Kind = DebugValue::Kind;
    DebugValue value;
    const auto number = [&](Kind kind, std::uint64_t result)
    {
        value.kind = kind;
        value.number = result;
    };
    const auto bytes = [&](std::uint64_t size)
    {
        const bool isExpression = isOneOf(expressionAttributes, attribute.name);
        value.kind = isExpression ? Kind::Expression : Kind::Block;
        value.bytes = reader.take(size);
    };
    const bool isOldOffset = unit.version < 4 && isOneOf(offsetAttributes, attribute.name);
    std::uint64_t& form = attribute.form;
    while(form == debug_form::indirect)
    {
        form = reader.uleb128();
    }
    switch(form)
    {
    case 0x01: // addr
        number(Kind::Address, reader.address());
        break;
    case 0x03: // block2
        bytes(reader.u16());
        break;
    case 0x04: // block4
        bytes(reader.u32());
        break;
    case 0x05: // data2
        number(Kind::Unsigned, reader.u16());
        break;
    case 0x06: // data4
        number(isOldOffset ? Kind::Offset : Kind::Unsigned, reader.u32());
        break;
    case 0x07: // data8
        number(isOldOffset ? Kind::Offset : Kind::Unsigned, reader.u64());
        break;
    case debug_form::string:
        value.kind = Kind::Text;
        value.text = reader.text();
        break;
    case 0x09: // block
        bytes(reader.uleb128());
        break;
    case 0x0a: // block1
        bytes(reader.u8());
        break;
    case 0x0b: // data1
        number(Kind::Unsigned, reader.u8());
        break;
    case 0x0c: // flag
        number(Kind::Flag, reader.u8());
        break;
    case 0x0d: // sdata
        number(Kind::Signed, static_cast<std::uint64_t>(reader.sleb128()));
        break;
    case debug_form::stringOffset:
    case 0x1d:   // strp_sup
    case 0x1f:   // line_strp
    case 0x1f21: // GNU_strp_alt
        number(Kind::MissingText, reader.offset());
        break;
    case 0x0f: // udata
        number(Kind::Unsigned, reader.uleb128());
        break;
    case 0x10: // ref_addr
        number(Kind::Reference, unit.version == 2 ? reader.address() : reader.offset());
        break;
    // References inside of the unit.
    case 0x11:
        number(Kind::Reference, unit.offset + reader.u8());
        break;
    case 0x12:
        number(Kind::Reference, unit.offset + reader.u16());
        break;
    case 0x13:
        number(Kind::Reference, unit.offset + reader.u32());
        break;
    case 0x14:
        number(Kind::Reference, unit.offset + reader.u64());
        break;
    case 0x15:
        number(Kind::Reference, unit.offset + reader.uleb128());
        break;
    case 0x17: // sec_offset
        number(Kind::Offset, reader.offset());
        break;
    case 0x18: // exprloc
        value.kind = Kind::Expression;
        value.bytes = reader.take(reader.uleb128());
        break;
    case 0x19: // flag_present
        number(Kind::Flag, 1);
        break;
    case debug_form::stringIndex:
    case 0x1f02: // GNU_str_index
        number(Kind::MissingText, reader.uleb128());
        break;
    case 0x1b:   // addrx
    case 0x1f01: // GNU_addr_index
        number(Kind::AddressIndex, reader.uleb128());
        break;
    case 0x1c: // ref_sup4
        number(Kind::SupplementaryReference, reader.u32());
        break;
    case 0x1e: // data16
        value.kind = Kind::Block;
        value.bytes = reader.take(16);
        break;
    case 0x20: // ref_sig8
        number(Kind::Signature, reader.u64());
        break;
    case debug_form::implicitConstant:
        number(Kind::Signed, static_cast<std::uint64_t>(attribute.constant));
        break;
    case 0x22: // loclistx
    case 0x23: // rnglistx
        number(Kind::Offset, reader.uleb128());
        break;
    case 0x24: // ref_sup8
        number(Kind::SupplementaryReference, reader.u64());
        break;
    // Indexes of 1 to 4 bytes.
    case 0x25:
    case 0x26:
    case 0x27:
    case 0x28:
        number(Kind::MissingText, reader.number(static_cast<std::size_t>(form - 0x24)));
        break;
    case 0x29:
    case 0x2a:
    case 0x2b:
    case 0x2c:
        number(Kind::AddressIndex, reader.number(static_cast<std::size_t>(form - 0x28)));
        break;
    case 0x1f20: // GNU_ref_alt
        number(Kind::SupplementaryReference, reader.offset());
        break;
    default:
        throw DebugError(std::format("form {:#x} is not known", form));
    }
    return value;
}

void resolveValue(const DebugInfo::Sections& sections, const DebugUnit& unit, std::uint64_t form,
                  DebugValue& value)
{
    const auto readNumber = [&](DebugPart section, bool isSplit, std::uint64_t base,
                                std::size_t size) -> std::optional<std::uint64_t>
    {
        const Bytes bytes = clip(sections.find(section, isSplit), base + value.number * size, size);
        if(bytes.size() < size || value.number > UINT32_MAX)
        {
            return std::nullopt;
        }
        return sections.reader(bytes).number(size);
    };
    if(value.kind == DebugValue::Kind::AddressIndex)
    {
        // The addresses of a .dwo file are in the program.
        if(const auto address = readNumber(DebugPart::Addresses, false, unit.addressBase, unit.addressSize))
        {
            value.kind = DebugValue::Kind::Address;
            value.number = *address;
        }
        return;
    }
    if(value.kind == DebugValue::Kind::Offset && (form == 0x22 || form == 0x23))
    {
        const bool isLocation = form == 0x22;
        const std::uint64_t base = isLocation ? unit.locationListsBase : unit.rangeListsBase;
        if(const auto offset = readNumber(isLocation ? DebugPart::Locations : DebugPart::Ranges, unit.isSplit,
                                          base, unit.offsetSize))
        {
            value.number = base + *offset;
        }
        return;
    }
    // In a supplementary file.
    if(value.kind != DebugValue::Kind::MissingText || form == 0x1d || form == 0x1f21)
    {
        return;
    }
    std::optional<std::uint64_t> offset = value.number;
    if(form != debug_form::stringOffset && form != 0x1f)
    {
        offset = readNumber(DebugPart::TextOffsets, unit.isSplit, unit.stringOffsetsBase, unit.offsetSize);
    }
    const Bytes strings = sections.find(form == 0x1f ? DebugPart::LineTexts : DebugPart::Texts, unit.isSplit);
    if(!offset || *offset >= strings.size())
    {
        return;
    }
    if(const auto text = findString(strings, *offset))
    {
        value.kind = DebugValue::Kind::Text;
        value.text = *text;
    }
}

const DebugValue* DebugEntry::find(std::uint64_t attribute) const
{
    const auto found = std::ranges::find(attributes, attribute, &DebugAttribute::name);
    return found != attributes.end() ? &found->value : nullptr;
}

DebugInfo::DebugInfo(const ElfDecoder& file, Warnings& warnings)
{
    auto sections = std::make_shared<Sections>();
    sections->header = file.header();
    const Image image(file);
    std::optional<Relocator> relocator;
    if(file.header().type == file_type::relocatable)
    {
        relocator.emplace(image, file.relocationTables(warnings));
    }
    for(std::uint32_t index = 0; index < file.sections().size(); ++index)
    {
        const Section& section = file.sections()[index];
        if(!isDebugSection(section.name))
        {
            continue;
        }
        const auto content = file.unpackedContent(section, warnings);
        if(!content || content->bytes.empty())
        {
            continue;
        }
        DebugSection result{.name = section.name,
                            .address = section.address,
                            .bytes = content->bytes,
                            .storage = content->unpacked};
        if(relocator)
        {
            std::vector<std::uint8_t> bytes(content->bytes.begin(), content->bytes.end());
            relocator->apply(index, 0, bytes);
            result.storage = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
            result.bytes = *result.storage;
        }
        sections->sections.push_back(std::move(result));
    }
    for(std::size_t part = 0; part < debugPartNames.size(); ++part)
    {
        const std::string name(debugPartNames.at(part));
        for(const bool isSplit : {false, true})
        {
            const auto found = sections->findAll(isSplit ? name + ".dwo" : name);
            sections->parts.at(part).at(isSplit ? 1 : 0) = found.empty() ? Bytes() : found.front()->bytes;
            sections->partNames.at(part).at(isSplit ? 1 : 0) =
                found.empty() ? debugPartNames.at(part) : found.front()->name;
        }
    }
    m_lineTables = readLineTables(*sections, warnings);
    m_units = UnitReader(*sections, warnings).read();
    m_sections = std::move(sections);
}

void DebugInfo::visitEntries(const DebugUnit& unit, const std::function<void(const DebugEntry&)>& visitor,
                             Warnings& warnings) const
{
    try
    {
        DebugReader reader = readerForUnit(*m_sections, unit);
        reader.seek(unit.entries);
        const Abbreviations& abbreviations = m_sections->abbreviations.at({unit.isSplit, unit.abbreviations});
        std::uint64_t depth = 0;
        while(reader.remaining() > 0)
        {
            auto next = readEntry(*m_sections, unit, abbreviations, reader);
            if(!next)
            {
                // After the last entry there can be more of these marks.
                depth -= depth > 0 ? 1U : 0U;
                continue;
            }
            next->entry.depth = depth;
            visitor(next->entry);
            depth += next->hasChildren ? 1U : 0U;
        }
    }
    catch(const DebugError& problem)
    {
        warnings.push_back(debugProblem(unit.section, unit.offset, problem.what()));
    }
    catch(const std::out_of_range&)
    {
        warnings.push_back(debugProblem(unit.section, unit.offset, "the last entry is cut off"));
    }
}

std::string_view DebugInfo::entryName(const DebugUnit& unit, std::uint64_t offset) const
{
    const DebugUnit* owner = &unit;
    if(offset < unit.offset || offset - unit.offset >= unit.size)
    {
        // The entry can be in another unit of the same section.
        const auto next =
            std::ranges::partition_point(m_units,
                                         [&](const DebugUnit& candidate)
                                         {
                                             return std::pair(candidate.sectionNumber, candidate.offset) <=
                                                    std::pair(unit.sectionNumber, offset);
                                         });
        if(next == m_units.begin())
        {
            return {};
        }
        owner = &*std::prev(next);
        if(owner->sectionNumber != unit.sectionNumber)
        {
            return {};
        }
    }
    try
    {
        DebugReader reader = readerForUnit(*m_sections, *owner);
        reader.seek(offset);
        const Abbreviations& abbreviations =
            m_sections->abbreviations.at({owner->isSplit, owner->abbreviations});
        const auto abbreviation = abbreviations.find(reader.uleb128());
        // The name is one of the first attributes. A forged entry can have very many.
        constexpr std::size_t maxAttributes = 32;
        std::size_t left = maxAttributes;
        if(abbreviation == abbreviations.end())
        {
            return {};
        }
        for(AttributeForm form : abbreviation->second.attributes)
        {
            DebugValue value = readForm(reader, form, *owner);
            if(form.name == debug_attribute::name)
            {
                resolveValue(*m_sections, *owner, form.form, value);
                return value.text;
            }
            if(--left == 0)
            {
                break;
            }
        }
    }
    catch(const std::exception&)
    {
        // The offset is not the start of an entry.
        return {};
    }
    return {};
}

} // namespace elf
