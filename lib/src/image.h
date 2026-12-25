#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "byte_reader.h"
#include "elfdecoder.h"

namespace elf
{

/// The string that starts at an offset of a string table. Nothing if it is not inside of the table to its
/// last byte.
std::optional<std::string_view> findString(Bytes table, std::uint64_t offset);

/// Up to `size` bytes at an offset. What is outside of the data is left out.
Bytes clip(Bytes data, std::uint64_t offset, std::uint64_t size);

/// Keeps the memory for the tables of a file proportional to its size.
///
/// The tables of a real file do not overlap, so together they are not longer than the file. A forged file can
/// have thousands of headers for the same large table.
class Budget
{
public:
    explicit Budget(std::uint64_t bytes)
        : m_left(bytes)
    {
    }

    /// Returns false if there is not so much left.
    bool take(std::uint64_t bytes)
    {
        if(bytes > m_left)
        {
            return false;
        }
        m_left -= bytes;
        return true;
    }

private:
    std::uint64_t m_left;
};

/// The parts of an opened file that its tables are found with.
class Image
{
public:
    explicit Image(const ElfDecoder& file)
        : m_file(file)
    {
    }

    [[nodiscard]] const FileHeader& header() const { return m_file.header(); }
    [[nodiscard]] const std::vector<Section>& sections() const { return m_file.sections(); }
    [[nodiscard]] const std::vector<Segment>& segments() const { return m_file.segments(); }
    [[nodiscard]] Bytes content() const { return m_file.content(); }
    [[nodiscard]] Bytes sectionContent(const Section& section) const
    {
        return m_file.sectionContent(section);
    }
    [[nodiscard]] std::optional<CompressionHeader> compression(const Section& section) const
    {
        return m_file.compression(section);
    }
    [[nodiscard]] bool is64() const { return header().fileClass == Class::Elf64; }

    [[nodiscard]] ByteReader reader(Bytes data) const
    {
        return {data, header().byteOrder, header().fileClass};
    }

    /// The section with this index, or nullptr.
    [[nodiscard]] const Section* findSection(std::uint64_t index) const;

    /// Content of a section with entries of a known size: whole entries only.
    Bytes table(const Section& section, std::size_t entrySize, Warnings& warnings) const;

    /// What the file has for an address in memory, up to the end of the segment and those right after it.
    /// Empty if there is nothing.
    [[nodiscard]] Bytes loaded(std::uint64_t address) const;

    /// Content of a segment. Nothing if this is a file with debug information only, that has the headers of
    /// the program but not the content.
    std::optional<Bytes> segmentContent(const Segment& segment, std::string_view name,
                                        Warnings& warnings) const;

private:
    const ElfDecoder& m_file;
};

} // namespace elf
