#include <algorithm>
#include <format>

#include "elfdecoder.h"
#include "image.h"

namespace elf
{

namespace
{

/// Reads notes one after another. The standard wants 8-byte numbers in 64-bit files, but no system does that:
/// numbers have 4 bytes everywhere, and only the padding is 8 bytes where the alignment says so.
void readNotes(const Image& image, NoteTable& table, Bytes data, std::uint64_t alignment, Warnings& warnings)
{
    constexpr std::size_t headerSize = 12;
    const std::size_t padding = alignment == 8 ? 8 : 4;
    const auto padded = [padding](std::uint64_t size)
    {
        return (size + padding - 1) / padding * padding;
    };
    std::uint64_t position = 0;
    while(position + headerSize <= data.size())
    {
        ByteReader reader = image.reader(clip(data, position, headerSize));
        const std::uint64_t nameSize = reader.u32();
        const std::uint64_t descriptionSize = reader.u32();
        Note note;
        note.type = reader.u32();
        const std::uint64_t description = position + padded(headerSize + nameSize);
        const Bytes name = clip(data, position + headerSize, nameSize);
        note.description = clip(data, description, descriptionSize);
        const auto owner = nameSize == 0 ? std::string_view() : findString(name, 0);
        if(!owner || note.description.size() < descriptionSize)
        {
            warnings.push_back(std::format("the note at offset {:#x} is damaged", table.offset + position));
            break;
        }
        note.owner = *owner;
        table.notes.push_back(note);
        position = description + padded(descriptionSize);
    }
}

} // namespace

std::vector<NoteTable> ElfDecoder::noteTables(Warnings& warnings) const
{
    const Image image(*this);
    Budget budget(content().size());
    std::vector<NoteTable> tables;
    const auto add = [&](std::string_view name, std::uint64_t offset, Bytes data, std::uint64_t alignment)
    {
        if(!budget.take(data.size()))
        {
            warnings.push_back(
                std::format("the notes at offset {:#x} are left out: they overlap with others", offset));
            return;
        }
        NoteTable& table = tables.emplace_back();
        table.section = name;
        table.offset = offset;
        readNotes(image, table, data, alignment, warnings);
    };

    for(const Section& section : m_sections)
    {
        if(section.type == section_type::note)
        {
            add(section.name, section.offset, image.table(section, 1, warnings), section.alignment);
        }
    }
    if(!tables.empty())
    {
        return tables;
    }
    for(const Segment& segment : m_segments)
    {
        if(segment.type == segment_type::note)
        {
            if(const auto data = image.segmentContent(segment, "NOTE", warnings))
            {
                add({}, segment.offset, *data, segment.alignment);
            }
        }
    }
    return tables;
}

} // namespace elf
