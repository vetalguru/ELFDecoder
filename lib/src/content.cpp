#include <algorithm>
#include <format>
#include <string>

#include "elfdecoder.h"
#include "image.h"
#include "unpack.h"

namespace elf
{

namespace
{

/// The header that GNU tools used before the standard had one, in sections named ".zdebug_...": "ZLIB" and
/// the size as 8 bytes in big-endian order.
constexpr std::string_view oldMagic = "ZLIB";
constexpr std::size_t oldHeaderSize = 12;

bool hasOldHeader(const Section& section, Bytes data)
{
    return section.name.starts_with(".zdebug") && data.size() >= oldHeaderSize &&
           std::ranges::equal(data.first(oldMagic.size()), oldMagic,
                              [](std::uint8_t byte, char character)
                              {
                                  return byte == static_cast<std::uint8_t>(character);
                              });
}

/// A small forged file must not fill the memory. zlib cannot make data more than 1032 times smaller, and
/// Zstandard does it only for data that repeats one byte.
bool isBelievable(std::uint64_t size, std::size_t packedSize)
{
    constexpr std::uint64_t highestRatio = 1032;
    constexpr std::uint64_t harmless = std::uint64_t{64} * 1024 * 1024;
    return size <= harmless || size / highestRatio <= packedSize;
}

} // namespace

std::optional<SectionContent> ElfDecoder::unpackedContent(const Section& section, Warnings& warnings) const
{
    const Bytes data = sectionContent(section);
    if(section.type != section_type::noBits && data.size() < section.size)
    {
        warnings.push_back(std::format("section \"{}\" goes past the end of the file", section.name));
    }
    std::uint32_t type = compression_type::zlib;
    std::uint64_t size = 0;
    Bytes packed;
    if((section.flags & section_flag::compressed) != 0)
    {
        const auto header = compression(section);
        if(!header)
        {
            warnings.push_back(std::format("section \"{}\" has no whole compression header", section.name));
            return std::nullopt;
        }
        type = header->type;
        size = header->size;
        packed = data.subspan(m_header.fileClass == Class::Elf64 ? 24 : 12);
    }
    else if(hasOldHeader(section, data))
    {
        size = ByteReader(data.subspan(oldMagic.size()), ByteOrder::Big, Class::Elf64).u64();
        packed = data.subspan(oldHeaderSize);
    }
    else
    {
        return SectionContent{.bytes = data, .unpacked = nullptr};
    }

    try
    {
        if(type != compression_type::zlib && type != compression_type::zstd)
        {
            throw UnpackError("its compression is not known");
        }
        if(!isBelievable(size, packed.size()))
        {
            throw UnpackError(std::format("a size of {} bytes is not believable", size));
        }
        const auto length = static_cast<std::size_t>(size);
        SectionContent result;
        result.unpacked = std::make_shared<const std::vector<std::uint8_t>>(
            type == compression_type::zlib ? unpackZlib(packed, length) : unpackZstd(packed, length));
        result.bytes = *result.unpacked;
        return result;
    }
    catch(const UnpackError& problem)
    {
        warnings.push_back(
            std::format("section \"{}\" cannot be unpacked: {}", section.name, problem.what()));
        return std::nullopt;
    }
}

/// The rules are those of the GNU linker, so that the result is the same as in readelf.
std::vector<std::uint32_t> ElfDecoder::sectionsOf(const Segment& segment) const
{
    constexpr std::array loaded{segment_type::load,     segment_type::dynamic,  segment_type::gnuEhFrame,
                                segment_type::gnuStack, segment_type::gnuRelro, segment_type::gnuSframe};
    constexpr std::array threadLocal{segment_type::threadLocal, segment_type::gnuRelro, segment_type::load};
    const auto contains = [&](const auto& types)
    {
        return std::ranges::find(types, segment.type) != types.end();
    };
    // A section without content belongs to a segment only if it is not at the end, nor at the start where a
    // segment is about one section.
    const bool aboutOneSection = segment.type == segment_type::dynamic || segment.type == segment_type::note;
    const auto isInside =
        [&](std::uint64_t start, std::uint64_t size, std::uint64_t outerStart, std::uint64_t outerSize)
    {
        if(start < outerStart || (size == 0 && aboutOneSection && start == outerStart))
        {
            return false;
        }
        const std::uint64_t distance = start - outerStart;
        return distance < outerSize && size <= outerSize - distance;
    };
    std::vector<std::uint32_t> result;
    for(std::uint32_t i = 0; i < m_sections.size(); ++i)
    {
        const Section& section = m_sections[i];
        const bool noBits = section.type == section_type::noBits;
        const bool allocated = (section.flags & section_flag::alloc) != 0;
        const bool isThreadLocal = (section.flags & section_flag::threadLocal) != 0;
        const bool rightKind = isThreadLocal ? contains(threadLocal)
                                             : segment.type != segment_type::threadLocal &&
                                                   segment.type != segment_type::programHeaders;
        // Memory for thread-local data without content is made for each thread, not in the segment.
        const bool special = noBits && isThreadLocal && segment.type != segment_type::threadLocal;
        if(section.type != 0 && !special && rightKind && (allocated || !contains(loaded)) &&
           (noBits || isInside(section.offset, section.size, segment.offset, segment.fileSize)) &&
           (!allocated ||
            isInside(section.address, section.size, segment.virtualAddress, segment.memorySize)))
        {
            result.push_back(i);
        }
    }
    return result;
}

} // namespace elf
