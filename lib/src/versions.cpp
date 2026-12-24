#include "versions.h"

#include <algorithm>

namespace elf
{

namespace
{

/// Reads lists of records in which each record has the distance to the next one.
class VersionReader
{
public:
    VersionReader(const Image& image, Bytes table, Bytes strings, Versions& versions)
        : m_image(image)
        , m_table(table)
        , m_strings(strings)
        , m_versions(versions)
        , m_recordsLeft(table.size() / smallestRecord)
    {
    }

    /// Reads the versions that the file defines. Returns false if the table is damaged.
    bool definitions(std::uint64_t count)
    {
        std::uint64_t offset = 0;
        for(std::uint64_t i = 0; i < count; ++i)
        {
            const Bytes data = record(offset, 20);
            if(data.empty())
            {
                return false;
            }
            ByteReader reader = m_image.reader(data);
            reader.take(2);
            const std::uint16_t flags = reader.u16();
            const std::uint16_t index = reader.u16();
            reader.take(6);
            const std::uint32_t names = reader.u32();
            const std::uint32_t next = reader.u32();
            // The first of the names is the version itself, the others are its parents.
            const Bytes name = record(offset + names, 8);
            constexpr std::uint16_t nameOfTheFile = 1;
            if(name.empty() ||
               ((flags & nameOfTheFile) == 0 && !add(index, m_image.reader(name).u32(), true)))
            {
                return false;
            }
            if(next == 0)
            {
                break;
            }
            offset += next;
        }
        return true;
    }

    /// Reads the versions that the file needs from others. Returns false if the table is damaged.
    bool needs(std::uint64_t count)
    {
        std::uint64_t offset = 0;
        for(std::uint64_t i = 0; i < count; ++i)
        {
            const Bytes data = record(offset, 16);
            if(data.empty())
            {
                return false;
            }
            ByteReader reader = m_image.reader(data);
            reader.take(2);
            const std::uint16_t versionCount = reader.u16();
            reader.take(4);
            const std::uint32_t versions = reader.u32();
            const std::uint32_t next = reader.u32();
            if(!neededFrom(offset + versions, versionCount))
            {
                return false;
            }
            if(next == 0)
            {
                break;
            }
            offset += next;
        }
        return true;
    }

private:
    static constexpr std::uint64_t smallestRecord = 8;

    bool neededFrom(std::uint64_t offset, std::uint16_t count)
    {
        for(std::uint16_t i = 0; i < count; ++i)
        {
            const Bytes data = record(offset, 16);
            if(data.empty())
            {
                return false;
            }
            ByteReader reader = m_image.reader(data);
            reader.take(6);
            const std::uint16_t index = reader.u16();
            const std::uint32_t name = reader.u32();
            const std::uint32_t next = reader.u32();
            if(!add(index, name, false))
            {
                return false;
            }
            if(next == 0)
            {
                break;
            }
            offset += next;
        }
        return true;
    }

    /// Bytes of a record. Empty if it is not in the table, or if there were more records than fit into it.
    Bytes record(std::uint64_t offset, std::uint64_t size)
    {
        const Bytes data = clip(m_table, offset, size);
        if(data.size() < size || m_recordsLeft == 0)
        {
            return {};
        }
        --m_recordsLeft;
        return data;
    }

    bool add(std::uint16_t index, std::uint32_t nameOffset, bool defined)
    {
        const auto name = findString(m_strings, nameOffset);
        if(name)
        {
            m_versions[index & 0x7fffU] = {.name = *name, .defined = defined};
        }
        return name.has_value();
    }

    const Image& m_image;
    Bytes m_table;
    Bytes m_strings;
    Versions& m_versions;
    std::uint64_t m_recordsLeft;
};

struct Source
{
    Bytes table;
    Bytes strings;
    std::uint64_t count = 0;
};

Versions read(const Image& image, const Source& definitions, const Source& needs, Warnings& warnings)
{
    Versions versions;
    const bool complete = VersionReader(image, definitions.table, definitions.strings, versions)
                              .definitions(definitions.count) &&
                          VersionReader(image, needs.table, needs.strings, versions).needs(needs.count);
    if(!complete)
    {
        warnings.emplace_back("the symbol versions are damaged");
    }
    return versions;
}

} // namespace

Versions readVersions(const Image& image, Warnings& warnings)
{
    const auto find = [&](std::uint32_t type)
    {
        Source source;
        const auto section = std::ranges::find(image.sections(), type, &Section::type);
        if(section != image.sections().end())
        {
            source.table = image.table(*section, 1, warnings);
            source.count = section->info;
            if(const Section* strings = image.findSection(section->link))
            {
                source.strings = image.table(*strings, 1, warnings);
            }
        }
        return source;
    };
    return read(image, find(section_type::gnuVersionDefinitions), find(section_type::gnuVersionNeeds),
                warnings);
}

Versions readVersions(const Image& image, const DynamicTable& dynamic, Warnings& warnings)
{
    const auto find = [&](std::uint64_t addressTag, std::uint64_t countTag)
    {
        Source source;
        if(const auto address = dynamic.find(addressTag))
        {
            source.table = image.loaded(*address);
            source.count = dynamic.find(countTag).value_or(0);
            source.strings = dynamic.strings;
        }
        return source;
    };
    return read(image, find(dynamic_tag::versionDefinitions, dynamic_tag::versionDefinitionCount),
                find(dynamic_tag::versionNeeds, dynamic_tag::versionNeedCount), warnings);
}

} // namespace elf
