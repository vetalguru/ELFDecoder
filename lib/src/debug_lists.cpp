#include <algorithm>
#include <format>
#include <map>
#include <set>

#include "debug_reader.h"

namespace elf
{

namespace
{

using Kind = DebugRange::Kind;

/// Reads lists of ranges, or of ranges with locations.
class ListReader
{
public:
    ListReader(const DebugInfo::Sections& sections, const DebugUnit& unit, bool isLocation)
        : m_sections(sections)
        , m_unit(unit)
        , m_isLocation(isLocation)
    {
    }

    /// The section with the lists.
    [[nodiscard]] DebugPart part() const
    {
        if(m_unit.version >= 5)
        {
            return m_isLocation ? DebugPart::Locations : DebugPart::Ranges;
        }
        return m_isLocation ? DebugPart::OldLocations : DebugPart::OldRanges;
    }

    std::vector<DebugRange> read(DebugReader& reader)
    {
        reader.addressSize = m_unit.addressSize;
        if(m_unit.version >= 5)
        {
            return readNew(reader);
        }
        return m_isLocation && m_unit.isSplit ? readSplitLocations(reader) : readOld(reader);
    }

private:
    /// Pairs of addresses, two zeros at the end.
    std::vector<DebugRange> readOld(DebugReader& reader) const
    {
        const std::uint64_t highest = ~std::uint64_t{0} >> (64U - 8U * m_unit.addressSize);
        std::uint64_t base = m_unit.lowAddress;
        std::vector<DebugRange> ranges;
        while(true)
        {
            DebugRange range;
            range.start = reader.address();
            range.end = reader.address();
            if(range.start == 0 && range.end == 0)
            {
                return ranges;
            }
            if(range.start == highest)
            {
                base = range.end;
                ranges.push_back({.kind = Kind::Base, .start = base, .expression = {}});
                continue;
            }
            range.start = (range.start + base) & highest;
            range.end = (range.end + base) & highest;
            if(m_isLocation)
            {
                range.expression = reader.take(reader.u16());
            }
            ranges.push_back(range);
        }
    }

    /// The format of GNU for .dwo files before version 5.
    static std::vector<DebugRange> readSplitLocations(DebugReader& reader)
    {
        std::vector<DebugRange> ranges;
        for(std::uint8_t kind = reader.u8(); kind != 0; kind = reader.u8())
        {
            DebugRange range;
            switch(kind)
            {
            case 1:
                range.kind = Kind::BaseIndex;
                range.start = reader.uleb128();
                break;
            case 2:
                range.kind = Kind::Indexes;
                range.start = reader.uleb128();
                range.end = reader.uleb128();
                break;
            case 3:
                range.kind = Kind::IndexAndLength;
                range.start = reader.uleb128();
                range.end = reader.u32();
                break;
            case 4:
                range.start = reader.u32();
                range.end = reader.u32();
                break;
            default:
                throw DebugError(std::format("the kind {} of a range is not known", kind));
            }
            if(kind != 1)
            {
                range.expression = reader.take(reader.u16());
            }
            ranges.push_back(range);
        }
        return ranges;
    }

    std::vector<DebugRange> readNew(DebugReader& reader)
    {
        std::uint64_t base = m_unit.lowAddress;
        std::vector<DebugRange> ranges;
        for(std::uint8_t kind = reader.u8(); kind != 0; kind = reader.u8())
        {
            // The two lists have the same kinds, but one for locations is in between.
            constexpr std::uint8_t defaultLocation = 5;
            const bool isDefault = m_isLocation && kind == defaultLocation;
            constexpr std::uint8_t views = 9;
            if(m_isLocation && kind == views)
            {
                // GNU: which of several states at the same address the next location belongs to.
                reader.uleb128();
                reader.uleb128();
                continue;
            }
            const std::uint8_t rangeKind = m_isLocation && kind > defaultLocation ? kind - 1 : kind;
            DebugRange range;
            if(isDefault)
            {
                range.kind = Kind::Default;
            }
            else
            {
                range = readRange(reader, rangeKind, base);
            }
            if(m_isLocation && range.kind != Kind::Base && range.kind != Kind::BaseIndex)
            {
                range.expression = reader.take(reader.uleb128());
            }
            ranges.push_back(range);
        }
        return ranges;
    }

    DebugRange readRange(DebugReader& reader, std::uint8_t kind, std::uint64_t& base) const
    {
        DebugRange range;
        switch(kind)
        {
        case 1: // base_addressx
            range.kind = Kind::BaseIndex;
            range.start = reader.uleb128();
            if(findAddress(range.start))
            {
                range.kind = Kind::Base;
                base = range.start;
            }
            break;
        case 2: // startx_endx
            range.kind = Kind::Indexes;
            range.start = reader.uleb128();
            range.end = reader.uleb128();
            if(findAddress(range.start) && findAddress(range.end))
            {
                range.kind = Kind::Range;
            }
            break;
        case 3: // startx_length
            range.kind = Kind::IndexAndLength;
            range.start = reader.uleb128();
            range.end = reader.uleb128();
            if(findAddress(range.start))
            {
                range.kind = Kind::Range;
                range.end += range.start;
            }
            break;
        case 4: // offset_pair
            range.start = base + reader.uleb128();
            range.end = base + reader.uleb128();
            break;
        case 5: // base_address
            range.kind = Kind::Base;
            range.start = reader.address();
            base = range.start;
            break;
        case 6: // start_end
            range.start = reader.address();
            range.end = reader.address();
            break;
        case 7: // start_length
            range.start = reader.address();
            range.end = range.start + reader.uleb128();
            break;
        default:
            throw DebugError(std::format("the kind {} of a range is not known", kind));
        }
        return range;
    }

    /// Puts the address in place of its index. Returns false if it is in another file.
    [[nodiscard]] bool findAddress(std::uint64_t& index) const
    {
        DebugValue value;
        value.kind = DebugValue::Kind::AddressIndex;
        value.number = index;
        resolveValue(m_sections, m_unit, 0, value);
        index = value.number;
        return value.kind == DebugValue::Kind::Address;
    }

    const DebugInfo::Sections& m_sections;
    const DebugUnit& m_unit;
    bool m_isLocation;
};

/// The lists that the attributes of all entries refer to, each one once.
std::vector<DebugRangeList> collect(const DebugInfo& info, const DebugInfo::Sections& sections,
                                    bool isLocation, Warnings& warnings)
{
    // The unit is needed to decode a list. A list is sorted by its section and its offset.
    std::map<std::tuple<bool, bool, std::uint64_t>, std::size_t> found;
    for(std::size_t index = 0; index < info.units().size(); ++index)
    {
        const DebugUnit& unit = info.units()[index];
        Warnings ignored;
        info.visitEntries(
            unit,
            [&](const DebugEntry& entry)
            {
                for(const DebugAttribute& attribute : entry.attributes)
                {
                    const bool isRanges = attribute.name == debug_attribute::ranges;
                    const bool isOther = attribute.name == debug_attribute::lineTable ||
                                         attribute.name == debug_attribute::macroInfo;
                    // Attributes with bases and views have names after all standard ones for locations.
                    constexpr std::uint64_t lastLocation = 0x71;
                    const bool isWanted =
                        isLocation ? !isRanges && !isOther && attribute.name <= lastLocation : isRanges;
                    if(attribute.value.kind == DebugValue::Kind::Offset && isWanted)
                    {
                        // Offsets of ranges in a GNU .dwo file are counted from a base in the program.
                        found.try_emplace({unit.isSplit, unit.version >= 5, attribute.value.number}, index);
                    }
                }
            },
            ignored);
    }
    std::vector<DebugRangeList> lists;
    // Forged lists can overlap, real ones do it only a little: how much was read of each section.
    std::map<const std::uint8_t*, std::uint64_t> read;
    for(const auto& [key, index] : found)
    {
        const std::uint64_t offset = std::get<2>(key);
        const DebugUnit& unit = info.units()[index];
        ListReader listReader(sections, unit, isLocation);
        const DebugPart part = listReader.part();
        const Bytes section = sections.find(part, unit.isSplit);
        DebugRangeList list;
        list.section = sections.partNames.at(static_cast<std::size_t>(part)).at(unit.isSplit ? 1 : 0);
        list.offset = offset;
        list.unit = index;
        DebugReader reader = sections.reader(section);
        std::uint64_t& done = read[section.data()];
        try
        {
            reader.seek(offset);
            if(done > 4 * std::uint64_t{section.size()})
            {
                throw DebugError("the lists overlap");
            }
            list.ranges = listReader.read(reader);
            lists.push_back(std::move(list));
        }
        catch(const DebugError& problem)
        {
            warnings.push_back(debugProblem(list.section, offset, problem.what()));
        }
        catch(const std::out_of_range&)
        {
            // The ranges of a .dwo file can be in the program.
            if(!section.empty() || !unit.isSplit)
            {
                warnings.push_back(
                    debugProblem(list.section, offset, "the list goes past the end of the section"));
            }
        }
        done += reader.position() - std::min(reader.position(), offset);
    }
    return lists;
}

} // namespace

std::vector<DebugRangeList> DebugInfo::rangeLists(Warnings& warnings) const
{
    return collect(*this, *m_sections, false, warnings);
}

std::vector<DebugRangeList> DebugInfo::locationLists(Warnings& warnings) const
{
    return collect(*this, *m_sections, true, warnings);
}

} // namespace elf
