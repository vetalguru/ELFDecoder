#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "elfdecoder.h"

/// Class and byte order of a file.
struct Layout
{
    elf::Class fileClass = elf::Class::Elf64;
    elf::ByteOrder byteOrder = elf::ByteOrder::Little;

    [[nodiscard]] bool is64() const { return fileClass == elf::Class::Elf64; }
};

using Content = std::vector<std::uint8_t>;

/// Writes numbers one after another.
class Writer
{
public:
    explicit Writer(Layout layout)
        : m_layout(layout)
    {
    }

    Writer& u8(std::uint64_t value) { return number(value, 1); }
    Writer& u16(std::uint64_t value) { return number(value, 2); }
    Writer& u32(std::uint64_t value) { return number(value, 4); }
    Writer& u64(std::uint64_t value) { return number(value, 8); }
    Writer& word(std::uint64_t value) { return number(value, m_layout.is64() ? 8 : 4); }
    Writer& bytes(std::string_view text)
    {
        m_content.insert(m_content.end(), text.begin(), text.end());
        return *this;
    }

    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions): it is the content
    operator Content() const { return m_content; }

private:
    Writer& number(std::uint64_t value, unsigned size)
    {
        const std::size_t start = m_content.size();
        m_content.resize(start + size);
        for(unsigned i = 0; i < size; ++i)
        {
            const unsigned position = m_layout.byteOrder == elf::ByteOrder::Big ? size - 1 - i : i;
            m_content[start + i] = static_cast<std::uint8_t>(value >> (8 * position));
        }
        return *this;
    }

    Layout m_layout;
    Content m_content;
};

/// Bytes of a string as they are, zero bytes included.
inline Content bytes(std::string_view text)
{
    return {text.begin(), text.end()};
}

/// Makes ELF files, right and wrong ones.
class ElfBuilder
{
public:
    explicit ElfBuilder(Layout layout = {})
        : m_layout(layout)
    {
        section({.type = 0, .alignment = 0});
    }

    struct SectionData
    {
        std::string name;
        std::uint32_t type = 1;
        Content content;
        std::uint64_t flags = 0;
        std::uint64_t address = 0;
        std::uint32_t link = 0;
        std::uint32_t info = 0;
        std::uint64_t alignment = 1;
        std::uint64_t entrySize = 0;
        /// Written instead of the real one if it is not 0.
        std::uint64_t size = 0;
    };

    [[nodiscard]] Writer writer() const { return Writer(m_layout); }
    [[nodiscard]] Layout layout() const { return m_layout; }

    /// Adds a section and returns its index.
    std::uint32_t section(SectionData data)
    {
        m_sections.push_back(std::move(data));
        return static_cast<std::uint32_t>(m_sections.size() - 1);
    }

    /// Adds a segment with the content of a section.
    void segment(std::uint32_t segmentType, std::uint32_t sectionIndex, std::uint64_t alignment = 1,
                 std::uint32_t flags = 4)
    {
        m_segments.push_back(
            {.type = segmentType, .section = sectionIndex, .alignment = alignment, .flags = flags});
    }

    /// Entry of a symbol table.
    [[nodiscard]] Content symbol(std::uint32_t name, std::uint8_t info, std::uint16_t section,
                                 std::uint64_t value = 0, std::uint64_t size = 0,
                                 std::uint8_t other = 0) const
    {
        Writer entry = writer();
        entry.u32(name);
        if(m_layout.is64())
        {
            return entry.u8(info).u8(other).u16(section).u64(value).u64(size);
        }
        return entry.u32(value).u32(size).u8(info).u8(other).u16(section);
    }

    [[nodiscard]] Content dynamic(const std::vector<std::pair<std::uint64_t, std::uint64_t>>& entries) const
    {
        Writer table = writer();
        for(const auto& [tag, value] : entries)
        {
            table.word(tag).word(value);
        }
        return table;
    }

    [[nodiscard]] Content build() const
    {
        Content names(1, 0);
        std::vector<std::uint32_t> nameOffsets;
        std::vector<SectionData> sections = m_sections;
        if(withSectionNames)
        {
            sections.push_back({.name = ".shstrtab", .type = 3});
        }
        for(const SectionData& section : sections)
        {
            nameOffsets.push_back(section.name.empty() ? 0 : static_cast<std::uint32_t>(names.size()));
            if(!section.name.empty())
            {
                names.insert(names.end(), section.name.begin(), section.name.end());
                names.push_back(0);
            }
        }
        if(withSectionNames)
        {
            sections.back().content = names;
        }

        const std::uint64_t headerSize = m_layout.is64() ? 64 : 52;
        const std::uint64_t segmentSize = m_layout.is64() ? 56 : 32;
        const std::uint64_t sectionSize = m_layout.is64() ? 64 : 40;
        std::uint64_t position = headerSize + segmentSize * m_segments.size();
        std::vector<std::uint64_t> offsets;
        Content data;
        for(const SectionData& section : sections)
        {
            offsets.push_back(position);
            data.insert(data.end(), section.content.begin(), section.content.end());
            position += section.content.size();
        }
        // The section headers start at an aligned offset.
        const Content padding((8 - position % 8) % 8);
        data.insert(data.end(), padding.begin(), padding.end());
        position += padding.size();

        const std::size_t namesIndex = withSectionNames ? sections.size() - 1 : 0;
        Writer file = writer();
        file.bytes("\x7f"
                   "ELF")
            .u8(m_layout.is64() ? 2 : 1)
            .u8(static_cast<std::uint8_t>(m_layout.byteOrder))
            .u8(1);
        file.u8(osAbi).u8(0).bytes(std::string(7, '\0'));
        file.u16(type).u16(machine).u32(1).word(0x1234).word(m_segments.empty() ? 0 : headerSize);
        file.word(withSections ? position : 0).u32(0x5678).u16(headerSize).u16(segmentSize);
        file.u16(segmentCount.value_or(static_cast<std::uint16_t>(m_segments.size()))).u16(sectionSize);
        file.u16(sectionCount.value_or(static_cast<std::uint16_t>(withSections ? sections.size() : 0)));
        file.u16(sectionNames.value_or(static_cast<std::uint16_t>(withSections ? namesIndex : 0)));
        for(const SegmentData& segment : m_segments)
        {
            const SectionData& section = sections[segment.section];
            const std::uint64_t size = section.size != 0 ? section.size : section.content.size();
            file.u32(segment.type);
            if(m_layout.is64())
            {
                file.u32(segment.flags);
            }
            file.word(offsets[segment.section])
                .word(section.address)
                .word(section.address)
                .word(size)
                .word(size);
            if(!m_layout.is64())
            {
                file.u32(segment.flags);
            }
            file.word(segment.alignment);
        }
        Content result = file;
        result.insert(result.end(), data.begin(), data.end());
        if(withSections)
        {
            for(std::size_t i = 0; i < sections.size(); ++i)
            {
                const SectionData& section = sections[i];
                Writer header = writer();
                header.u32(nameOffsets[i])
                    .u32(section.type)
                    .word(section.flags)
                    .word(section.address)
                    .word(i == 0 ? 0 : offsets[i]);
                header.word(section.size != 0 ? section.size : section.content.size()).u32(section.link);
                header.u32(section.info).word(section.alignment).word(section.entrySize);
                const Content content = header;
                result.insert(result.end(), content.begin(), content.end());
            }
        }
        return result;
    }

    /// Changes a section that was added before.
    SectionData& at(std::uint32_t index) { return m_sections.at(index); }

    std::uint16_t type = elf::file_type::sharedObject;
    std::uint16_t machine = elf::machine::amd64;
    std::uint8_t osAbi = 0;
    bool withSections = true;
    bool withSectionNames = true;
    // Numbers for the header instead of the real ones.
    std::optional<std::uint16_t> segmentCount;
    std::optional<std::uint16_t> sectionCount;
    std::optional<std::uint16_t> sectionNames;

private:
    struct SegmentData
    {
        std::uint32_t type = 0;
        std::uint32_t section = 0;
        std::uint64_t alignment = 1;
        std::uint32_t flags = 4;
    };

    Layout m_layout;
    std::vector<SectionData> m_sections;
    std::vector<SegmentData> m_segments;
};

/// Puts the parts one after another.
inline Content join(const std::vector<Content>& parts)
{
    Content result;
    for(const Content& part : parts)
    {
        result.insert(result.end(), part.begin(), part.end());
    }
    return result;
}
