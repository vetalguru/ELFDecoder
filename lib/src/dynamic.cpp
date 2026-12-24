#include "dynamic.h"

#include <algorithm>
#include <array>
#include <format>

namespace elf
{

namespace
{

/// Tags whose values are offsets in the string table.
constexpr std::array textTags{dynamic_tag::needed,  dynamic_tag::soName,    dynamic_tag::rPath,
                              dynamic_tag::runPath, dynamic_tag::config,    dynamic_tag::depAudit,
                              dynamic_tag::audit,   dynamic_tag::auxiliary, dynamic_tag::filter};

struct Source
{
    Bytes entries;
    /// The section, if the table was found through one.
    const Section* section = nullptr;
};

/// The dynamic loader uses the segment. Files without segments have only the section.
Source findSource(const Image& image, std::size_t entrySize, Warnings& warnings)
{
    const auto segment = std::ranges::find(image.segments(), segment_type::dynamic, &Segment::type);
    if(segment != image.segments().end())
    {
        const auto content = image.segmentContent(*segment, "DYNAMIC", warnings);
        return {.entries = content.value_or(Bytes())};
    }
    const auto section = std::ranges::find(image.sections(), section_type::dynamic, &Section::type);
    if(section != image.sections().end())
    {
        return {.entries = image.table(*section, entrySize, warnings), .section = &*section};
    }
    return {};
}

} // namespace

std::optional<std::uint64_t> DynamicTable::find(std::uint64_t tag) const
{
    const auto entry = std::ranges::find(entries, tag, &DynamicEntry::tag);
    return entry == entries.end() ? std::nullopt : std::optional(entry->value);
}

DynamicTable readDynamic(const Image& image, Warnings& warnings)
{
    const std::size_t entrySize = image.is64() ? 16 : 8;
    const Source source = findSource(image, entrySize, warnings);
    DynamicTable table;
    ByteReader reader = image.reader(source.entries);
    while(reader.remaining() >= entrySize)
    {
        DynamicEntry entry;
        entry.tag = reader.word();
        entry.value = reader.word();
        table.entries.push_back(entry);
        if(entry.tag == dynamic_tag::null)
        {
            break;
        }
    }
    if(!table.entries.empty() && table.entries.back().tag != dynamic_tag::null)
    {
        warnings.emplace_back("the dynamic section has no NULL entry at its end");
    }

    if(source.section != nullptr)
    {
        if(const Section* strings = image.findSection(source.section->link))
        {
            table.strings = image.table(*strings, 1, warnings);
        }
    }
    else if(const auto address = table.find(dynamic_tag::stringTable))
    {
        table.strings = image.loaded(*address);
        table.strings =
            clip(table.strings, 0, table.find(dynamic_tag::stringTableSize).value_or(table.strings.size()));
    }

    std::size_t corrupt = 0;
    for(DynamicEntry& entry : table.entries)
    {
        if(std::ranges::find(textTags, entry.tag) != textTags.end())
        {
            entry.text = findString(table.strings, entry.value);
            corrupt += entry.text ? 0U : 1U;
        }
    }
    if(corrupt != 0)
    {
        warnings.push_back(
            std::format("the dynamic section has {} strings outside of its string table", corrupt));
    }
    return table;
}

Bytes dynamicBytes(const Image& image, const DynamicTable& dynamic, std::uint64_t addressTag,
                   std::uint64_t sizeTag, Warnings& warnings)
{
    const auto address = dynamic.find(addressTag);
    const std::uint64_t size = dynamic.find(sizeTag).value_or(0);
    if(!address || size == 0)
    {
        return {};
    }
    const Bytes bytes = clip(image.loaded(*address), 0, size);
    if(bytes.size() < size)
    {
        warnings.push_back(
            std::format("the table of {} bytes at address {:#x} is not in the file", size, *address));
    }
    return bytes;
}

std::vector<DynamicEntry> ElfDecoder::dynamicEntries(Warnings& warnings) const
{
    return readDynamic(Image(*this), warnings).entries;
}

} // namespace elf
