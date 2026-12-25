#include <algorithm>
#include <format>
#include <ranges>

#include "check.h"

namespace elf
{

namespace
{

/// The numbers in the header as they are, before the escapes for large ones are followed.
struct RawCounts
{
    std::uint16_t segments = 0;
    std::uint16_t sections = 0;
    std::uint16_t names = 0;
};

RawCounts readCounts(const Image& image)
{
    ByteReader reader = image.reader(image.content().subspan(image.is64() ? 56 : 44));
    RawCounts counts;
    counts.segments = reader.u16();
    reader.take(2);
    counts.sections = reader.u16();
    counts.names = reader.u16();
    return counts;
}

/// The first section is not a real one. It has only the numbers that do not fit into the header.
void checkFirstSection(const Image& image, const RawCounts& raw, Report& report)
{
    const Section& first = image.sections().front();
    const bool isEmpty = first.type == 0 && first.flags == 0 && first.address == 0 && first.offset == 0 &&
                         first.alignment == 0 && first.entrySize == 0;
    report.require(isEmpty, "the first section header is not empty");
    constexpr std::uint16_t allSegments = 0xffff;
    report.require(raw.sections == 0 ? first.size >= section_index::firstReserved : first.size == 0,
                   "the first section header has a wrong number of sections");
    report.require(raw.names == section_index::extended ? first.link >= section_index::firstReserved
                                                        : first.link == 0,
                   "the first section header has a wrong index of the section names");
    report.require(raw.segments == allSegments ? first.info >= allSegments : first.info == 0,
                   "the first section header has a wrong number of segments");
}

} // namespace

void checkHeader(const Image& image, std::vector<Violation>& violations)
{
    Report report(violations, "ELF header");
    const FileHeader& header = image.header();
    constexpr std::uint16_t firstSystemType = 0xfe00;
    report.require(header.type != 0, "the file has no type");
    report.require(header.type <= file_type::core || header.type >= firstSystemType, "the type is reserved",
                   [&]
                   {
                       return std::format("type {:#x}", header.type);
                   });
    report.require(header.machine != 0, "the file has no machine");
    report.require(header.identification[6] == 1 && header.version == 1, "the version is not 1");
    report.require(std::ranges::all_of(header.identification | std::views::drop(9),
                                       [](std::uint8_t byte)
                                       {
                                           return byte == 0;
                                       }),
                   "the padding of the identification is not zero");
    report.require(header.headerSize == (image.is64() ? 64 : 52), "the size of the header is wrong",
                   [&]
                   {
                       return std::format("{} bytes", header.headerSize);
                   });

    const bool isProgram = header.type == file_type::executable || header.type == file_type::sharedObject;
    report.require(!isProgram || !image.segments().empty(), "a program or a library has no program headers");
    report.require(header.type != file_type::relocatable || !image.sections().empty(),
                   "an object file has no section headers");
    const std::size_t wordSize = image.is64() ? 8 : 4;
    report.require(isAligned(header.segmentsOffset, wordSize) && isAligned(header.sectionsOffset, wordSize),
                   "the header tables are not aligned");
    const bool isLoaded =
        header.entry == 0 || image.segments().empty() ||
        std::ranges::any_of(image.segments(),
                            [&](const Segment& segment)
                            {
                                return segment.type == segment_type::load &&
                                       header.entry >= segment.virtualAddress &&
                                       header.entry - segment.virtualAddress < segment.memorySize;
                            });
    report.require(isLoaded, "the entry point is outside of the loaded segments",
                   [&]
                   {
                       return std::format("{:#x}", header.entry);
                   });
    if(image.sections().empty())
    {
        return;
    }
    checkFirstSection(image, readCounts(image), report);
    const Section* const names = image.findSection(header.sectionNamesIndex);
    report.require(header.sectionNamesIndex == 0 ||
                       (names != nullptr && names->type == section_type::stringTable),
                   "the section with the names is not a string table",
                   [&]
                   {
                       return sectionPlace(image, header.sectionNamesIndex);
                   });
}

void checkSegments(const Image& image, std::vector<Violation>& violations)
{
    Report report(violations, "Program header");
    constexpr std::uint32_t reserved = 5;
    constexpr std::uint32_t lastKnown = segment_type::threadLocal;
    constexpr std::uint32_t firstSystemType = 0x60000000;
    constexpr std::uint32_t knownFlags = 0xfff00007;
    constexpr std::uint32_t readOnly = 4;
    bool loadSeen = false;
    std::uint64_t lastAddress = 0;
    std::uint64_t interpreters = 0;
    std::uint64_t tables = 0;
    std::uint64_t dynamics = 0;
    std::uint64_t threadLocals = 0;
    for(std::size_t index = 0; index < image.segments().size(); ++index)
    {
        const Segment& segment = image.segments()[index];
        const auto place = [&]
        {
            return std::format("segment {}", index);
        };
        report.require(segment.type != reserved &&
                           (segment.type <= lastKnown || segment.type >= firstSystemType),
                       "the type of a segment is reserved", place);
        if(segment.type == 0)
        {
            continue;
        }
        report.require((segment.flags & ~knownFlags) == 0, "a segment has reserved flags", place);
        report.require(isAlignment(segment.alignment), "the alignment of a segment is not a power of two",
                       place);
        const bool isMapped = segment.type == segment_type::load || segment.type == segment_type::threadLocal;
        report.require(!isMapped || segment.fileSize <= segment.memorySize,
                       "a segment has more bytes in the file than in memory", place);
        report.require(!isMapped || !isAlignment(segment.alignment) ||
                           isAligned(segment.virtualAddress - segment.offset, segment.alignment),
                       "the address and the offset of a segment do not match its alignment", place);
        report.require(clip(image.content(), segment.offset, segment.fileSize).size() == segment.fileSize,
                       "a segment goes past the end of the file", place);
        switch(segment.type)
        {
        case segment_type::load:
            report.require(!loadSeen || segment.virtualAddress >= lastAddress,
                           "the loaded segments are not in the order of their addresses", place);
            loadSeen = true;
            lastAddress = segment.virtualAddress;
            break;
        case segment_type::interpreter:
            report.require(++interpreters == 1, "there is more than one interpreter", place);
            report.require(!loadSeen, "the interpreter stands after a loaded segment", place);
            break;
        case segment_type::programHeaders:
            report.require(++tables == 1, "there is more than one segment with the program headers", place);
            report.require(!loadSeen, "the segment with the program headers stands after a loaded one",
                           place);
            report.require(segment.offset == image.header().segmentsOffset,
                           "the segment with the program headers has another offset than the table", place);
            break;
        case segment_type::dynamic:
            report.require(++dynamics == 1, "there is more than one dynamic segment", place);
            break;
        case segment_type::threadLocal:
            report.require(++threadLocals == 1, "there is more than one segment for thread-local data",
                           place);
            report.require(segment.flags == readOnly, "the segment for thread-local data is not read-only",
                           place);
            break;
        default:
            break;
        }
    }
}

} // namespace elf
