#include "elfdecoder.h"

#include <algorithm>
#include <cerrno>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <system_error>

#include "byte_reader.h"
#include "image.h"

namespace elf
{

namespace
{

constexpr std::array<std::uint8_t, 4> magic{0x7f, 'E', 'L', 'F'};
constexpr std::size_t identificationSize = 16;

/// A file that cannot be decoded at all.
class FormatError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

std::vector<std::uint8_t> readFile(const std::string& path)
{
    std::error_code problem;
    const std::filesystem::file_status status = std::filesystem::status(path, problem);
    if(!std::filesystem::exists(status))
    {
        throw FormatError(problem ? problem.message() : "No such file or directory");
    }
    if(std::filesystem::is_directory(status))
    {
        throw FormatError("Is a directory");
    }
    if(std::filesystem::is_character_file(status) || std::filesystem::is_block_file(status))
    {
        throw FormatError("Is a device");
    }

    errno = 0;
    std::ifstream file(path, std::ios::binary);
    if(!file)
    {
        throw FormatError(std::generic_category().message(errno));
    }
    std::vector<std::uint8_t> content;
    // Only a hint: a pipe has no size, and a file can grow. It also refuses a file that is too large before
    // reading it.
    const std::uintmax_t size = std::filesystem::file_size(path, problem);
    if(!problem)
    {
        content.reserve(static_cast<std::size_t>(std::min<std::uintmax_t>(size, content.max_size())));
    }
    std::array<char, 65536> buffer{};
    while(file.read(buffer.data(), buffer.size()), file.gcount() > 0)
    {
        content.insert(content.end(), buffer.begin(), buffer.begin() + file.gcount());
    }
    if(file.bad())
    {
        throw FormatError("Cannot read the file");
    }
    return content;
}

/// Number of whole entries of a header table that are inside of the file.
std::uint64_t countEntries(Bytes content, std::uint64_t offset, std::uint64_t entrySize, std::uint64_t count,
                           std::string_view table, Warnings& warnings)
{
    const std::uint64_t available = offset < content.size() ? (content.size() - offset) / entrySize : 0;
    if(count > available)
    {
        warnings.push_back(
            std::format("the {} header table goes past the end of the file: {} of {} headers are there",
                        table, available, count));
    }
    return std::min(count, available);
}

Section readSection(ByteReader reader)
{
    Section section;
    // The name is found later.
    reader.take(4);
    section.type = reader.u32();
    section.flags = reader.word();
    section.address = reader.word();
    section.offset = reader.word();
    section.size = reader.word();
    section.link = reader.u32();
    section.info = reader.u32();
    section.alignment = reader.word();
    section.entrySize = reader.word();
    return section;
}

} // namespace

ElfDecoder::ElfDecoder(const std::string& path)
{
    open(path);
}

bool ElfDecoder::open(const std::string& path)
{
    try
    {
        return parse(readFile(path));
    }
    catch(const FormatError& problem)
    {
        return fail(problem.what());
    }
    catch(const std::exception&)
    {
        // std::bad_alloc, or std::length_error if it does not even fit into the address space.
        return fail("The file is too large");
    }
}

bool ElfDecoder::parse(std::vector<std::uint8_t> content)
{
    reset();
    m_content = std::make_shared<const std::vector<std::uint8_t>>(std::move(content));
    try
    {
        parseHeader();
    }
    catch(const FormatError& problem)
    {
        return fail(problem.what());
    }
    // The number of segments can be in the first section.
    parseSections();
    parseSegments();
    m_parsed = true;
    return true;
}

bool ElfDecoder::fail(std::string reason)
{
    reset();
    m_error = std::move(reason);
    return false;
}

void ElfDecoder::reset()
{
    *this = ElfDecoder();
}

Bytes ElfDecoder::content() const
{
    return m_content ? Bytes(*m_content) : Bytes();
}

void ElfDecoder::parseHeader()
{
    const Bytes data = content();
    if(data.size() < magic.size() || !std::ranges::equal(data.first(magic.size()), magic))
    {
        throw FormatError("Not an ELF file");
    }
    if(data.size() < identificationSize)
    {
        throw FormatError("The ELF header is cut off");
    }
    std::ranges::copy(data.first(identificationSize), m_header.identification.begin());
    const std::uint8_t fileClass = data[4];
    if(fileClass != 1 && fileClass != 2)
    {
        throw FormatError(std::format("Unknown ELF class {}", fileClass));
    }
    const std::uint8_t order = data[5];
    if(order != 1 && order != 2)
    {
        throw FormatError(std::format("Unknown ELF data encoding {}", order));
    }
    m_header.fileClass = static_cast<Class>(fileClass);
    m_header.byteOrder = static_cast<ByteOrder>(order);
    m_header.osAbi = data[7];
    m_header.abiVersion = data[8];

    const std::size_t size = m_header.fileClass == Class::Elf64 ? 64 : 52;
    if(data.size() < size)
    {
        throw FormatError("The ELF header is cut off");
    }
    ByteReader reader(data.subspan(identificationSize), m_header.byteOrder, m_header.fileClass);
    m_header.type = reader.u16();
    m_header.machine = reader.u16();
    m_header.version = reader.u32();
    m_header.entry = reader.word();
    m_header.segmentsOffset = reader.word();
    m_header.sectionsOffset = reader.word();
    m_header.flags = reader.u32();
    m_header.headerSize = reader.u16();
    m_header.segmentEntrySize = reader.u16();
    m_header.segmentCount = reader.u16();
    m_header.sectionEntrySize = reader.u16();
    m_header.sectionCount = reader.u16();
    m_header.sectionNamesIndex = reader.u16();

    if(data[6] != 1 || m_header.version != 1)
    {
        m_warnings.push_back(std::format("unknown ELF version {} in the identification and {} in the header",
                                         data[6], m_header.version));
    }
}

void ElfDecoder::parseSections()
{
    if(m_header.sectionsOffset == 0)
    {
        if(m_header.sectionCount != 0)
        {
            m_warnings.push_back(
                std::format("{} sections, but no offset of their headers", m_header.sectionCount));
        }
        return;
    }
    const std::size_t naturalSize = m_header.fileClass == Class::Elf64 ? 64 : 40;
    const std::uint64_t entrySize = m_header.sectionEntrySize;
    if(entrySize < naturalSize)
    {
        m_warnings.push_back(std::format("section headers of {} bytes are too short", entrySize));
        return;
    }
    const auto entry = [&](std::uint64_t index)
    {
        const Bytes data = clip(content(), m_header.sectionsOffset + index * entrySize, naturalSize);
        return ByteReader(data, m_header.byteOrder, m_header.fileClass);
    };

    // Numbers that do not fit into the header are in the first section.
    constexpr std::uint16_t extendedSegmentCount = 0xffff;
    const bool extendedSections = m_header.sectionCount == 0;
    const bool extendedSegments = m_header.segmentCount == extendedSegmentCount;
    const bool extendedNames = m_header.sectionNamesIndex == section_index::extended;
    if(extendedSections || extendedSegments || extendedNames)
    {
        if(countEntries(content(), m_header.sectionsOffset, entrySize, 1, "section", m_warnings) == 0)
        {
            return;
        }
        const Section first = readSection(entry(0));
        m_header.sectionCount = extendedSections ? first.size : m_header.sectionCount;
        m_header.segmentCount = extendedSegments ? first.info : m_header.segmentCount;
        m_header.sectionNamesIndex = extendedNames ? first.link : m_header.sectionNamesIndex;
    }

    const std::uint64_t count = countEntries(content(), m_header.sectionsOffset, entrySize,
                                             m_header.sectionCount, "section", m_warnings);
    m_sections.reserve(static_cast<std::size_t>(count));
    for(std::uint64_t i = 0; i < count; ++i)
    {
        m_sections.push_back(readSection(entry(i)));
    }

    if(m_header.sectionNamesIndex == section_index::undefined)
    {
        return;
    }
    if(m_header.sectionNamesIndex >= m_sections.size())
    {
        m_warnings.push_back(std::format("the names of the sections are in section {}, which is not there",
                                         m_header.sectionNamesIndex));
        return;
    }
    const Bytes names = sectionContent(m_sections[m_header.sectionNamesIndex]);
    std::size_t nameless = 0;
    for(std::size_t i = 0; i < m_sections.size(); ++i)
    {
        const auto name = findString(names, entry(i).u32());
        m_sections[i].name = name.value_or("<corrupt>");
        nameless += name ? 0U : 1U;
    }
    if(nameless != 0)
    {
        m_warnings.push_back(std::format("{} sections have names outside of the string table", nameless));
    }
}

void ElfDecoder::parseSegments()
{
    if(m_header.segmentCount == 0)
    {
        return;
    }
    const bool is64 = m_header.fileClass == Class::Elf64;
    const std::size_t naturalSize = is64 ? 56 : 32;
    const std::uint64_t entrySize = m_header.segmentEntrySize;
    if(entrySize < naturalSize)
    {
        m_warnings.push_back(std::format("program headers of {} bytes are too short", entrySize));
        return;
    }
    const std::uint64_t count = countEntries(content(), m_header.segmentsOffset, entrySize,
                                             m_header.segmentCount, "program", m_warnings);
    m_segments.reserve(static_cast<std::size_t>(count));
    for(std::uint64_t i = 0; i < count; ++i)
    {
        ByteReader reader(clip(content(), m_header.segmentsOffset + i * entrySize, naturalSize),
                          m_header.byteOrder, m_header.fileClass);
        Segment segment;
        segment.type = reader.u32();
        if(is64)
        {
            segment.flags = reader.u32();
        }
        segment.offset = reader.word();
        segment.virtualAddress = reader.word();
        segment.physicalAddress = reader.word();
        segment.fileSize = reader.word();
        segment.memorySize = reader.word();
        if(!is64)
        {
            segment.flags = reader.u32();
        }
        segment.alignment = reader.word();
        m_segments.push_back(segment);
    }
}

Bytes ElfDecoder::sectionContent(const Section& section) const
{
    return section.type == section_type::noBits ? Bytes() : clip(content(), section.offset, section.size);
}

std::optional<CompressionHeader> ElfDecoder::compression(const Section& section) const
{
    const bool is64 = m_header.fileClass == Class::Elf64;
    const Bytes data = sectionContent(section);
    if((section.flags & section_flag::compressed) == 0 || data.size() < (is64 ? 24U : 12U))
    {
        return std::nullopt;
    }
    ByteReader reader(data, m_header.byteOrder, m_header.fileClass);
    CompressionHeader header;
    header.type = reader.u32();
    if(is64)
    {
        reader.take(4);
    }
    header.size = reader.word();
    header.alignment = reader.word();
    return header;
}

std::optional<std::string_view> ElfDecoder::interpreter(Warnings& warnings) const
{
    const auto segment = std::ranges::find(m_segments, segment_type::interpreter, &Segment::type);
    if(segment == m_segments.end())
    {
        return std::nullopt;
    }
    const auto data = Image(*this).segmentContent(*segment, "INTERP", warnings);
    if(!data)
    {
        return std::nullopt;
    }
    const auto path = data->empty() ? std::nullopt : findString(*data, 0);
    if(!path)
    {
        warnings.emplace_back("the path of the interpreter has no end");
    }
    return path;
}

} // namespace elf
