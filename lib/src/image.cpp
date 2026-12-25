#include "image.h"

#include <algorithm>
#include <format>

namespace elf
{

std::optional<std::string_view> findString(Bytes table, std::uint64_t offset)
{
    if(offset >= table.size())
    {
        // Offset 0 means "no name", even if there is no table.
        return offset == 0 ? std::optional<std::string_view>("") : std::nullopt;
    }
    const Bytes rest = table.subspan(static_cast<std::size_t>(offset));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as characters
    const std::string_view text(reinterpret_cast<const char*>(rest.data()), rest.size());
    const std::size_t end = text.find('\0');
    if(end == std::string_view::npos)
    {
        return std::nullopt;
    }
    return text.substr(0, end);
}

Bytes clip(Bytes data, std::uint64_t offset, std::uint64_t size)
{
    if(offset >= data.size())
    {
        return {};
    }
    const auto start = static_cast<std::size_t>(offset);
    const std::size_t available = data.size() - start;
    return data.subspan(start, size < available ? static_cast<std::size_t>(size) : available);
}

const Section* Image::findSection(std::uint64_t index) const
{
    return index < sections().size() ? &sections()[static_cast<std::size_t>(index)] : nullptr;
}

Bytes Image::table(const Section& section, std::size_t entrySize, Warnings& warnings) const
{
    const Bytes bytes = m_file.sectionContent(section);
    if(bytes.size() < section.size)
    {
        warnings.push_back(std::format("section \"{}\" goes past the end of the file", section.name));
    }
    else if(section.size % entrySize != 0 || (section.entrySize != 0 && section.entrySize != entrySize))
    {
        warnings.push_back(
            std::format("section \"{}\" of {} bytes with entries of {} bytes: expected {} bytes for each",
                        section.name, section.size, section.entrySize, entrySize));
    }
    return bytes.first(bytes.size() - bytes.size() % entrySize);
}

Bytes Image::loaded(std::uint64_t address) const
{
    std::uint64_t start = 0;
    std::uint64_t size = 0;
    std::uint64_t end = 0;
    for(const Segment& segment : segments())
    {
        if(segment.type != segment_type::load)
        {
            continue;
        }
        if(size == 0 && address >= segment.virtualAddress &&
           address - segment.virtualAddress < segment.fileSize)
        {
            const std::uint64_t skipped = address - segment.virtualAddress;
            start = segment.offset + skipped;
            size = segment.fileSize - skipped;
            end = segment.virtualAddress + segment.fileSize;
        }
        // A table can go on in the next segment if both follow each other in the memory and in the file.
        else if(size != 0 && segment.virtualAddress == end && segment.offset == start + size)
        {
            size += segment.fileSize;
            end += segment.fileSize;
        }
    }
    return clip(content(), start, size);
}

std::optional<Bytes> Image::segmentContent(const Segment& segment, std::string_view name,
                                           Warnings& warnings) const
{
    const bool elsewhere = std::ranges::any_of(sections(),
                                               [&](const Section& section)
                                               {
                                                   return section.type == section_type::noBits &&
                                                          section.address == segment.virtualAddress &&
                                                          section.size != 0;
                                               });
    if(elsewhere)
    {
        return std::nullopt;
    }
    const Bytes bytes = clip(content(), segment.offset, segment.fileSize);
    if(bytes.size() < segment.fileSize)
    {
        warnings.push_back(std::format("segment {} goes past the end of the file", name));
    }
    return bytes;
}

} // namespace elf
