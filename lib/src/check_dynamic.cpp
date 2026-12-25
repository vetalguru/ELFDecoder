#include <algorithm>
#include <array>
#include <format>
#include <iterator>

#include "check.h"
#include "dynamic.h"
#include "elfnames.h"

namespace elf
{

namespace
{

/// Tags that a tag needs beside it.
struct Companion
{
    std::uint64_t tag;
    std::uint64_t needed;
};

constexpr auto companions = std::to_array<Companion>({
    {dynamic_tag::rela, dynamic_tag::relaSize},
    {dynamic_tag::rela, dynamic_tag::relaEntrySize},
    {dynamic_tag::rel, dynamic_tag::relSize},
    {dynamic_tag::rel, dynamic_tag::relEntrySize},
    {dynamic_tag::relr, dynamic_tag::relrSize},
    {dynamic_tag::relr, dynamic_tag::relrEntrySize},
    {dynamic_tag::jumpRel, dynamic_tag::pltRelSize},
    {dynamic_tag::jumpRel, dynamic_tag::pltRel},
    {dynamic_tag::initArray, dynamic_tag::initArraySize},
    {dynamic_tag::finiArray, dynamic_tag::finiArraySize},
    {dynamic_tag::preInitArray, dynamic_tag::preInitArraySize},
});

/// Tags with the size of an entry, which the class of the file defines.
struct EntrySize
{
    std::uint64_t tag;
    std::uint64_t size32;
    std::uint64_t size64;
};

constexpr auto entrySizes = std::to_array<EntrySize>({
    {dynamic_tag::symbolEntrySize, 16, 24},
    {dynamic_tag::relaEntrySize, 12, 24},
    {dynamic_tag::relEntrySize, 8, 16},
    {dynamic_tag::relrEntrySize, 4, 8},
});

/// Tags with addresses of something in memory.
constexpr std::array addressTags{
    dynamic_tag::hash,    dynamic_tag::stringTable,    dynamic_tag::symbolTable, dynamic_tag::rela,
    dynamic_tag::rel,     dynamic_tag::relr,           dynamic_tag::jumpRel,     dynamic_tag::init,
    dynamic_tag::fini,    dynamic_tag::initArray,      dynamic_tag::finiArray,   dynamic_tag::preInitArray,
    dynamic_tag::gnuHash, dynamic_tag::extendedIndexes};

/// Finds loaded segments by address. There can be many of both, so it is a search in a sorted list.
class LoadedSegments
{
public:
    explicit LoadedSegments(const Image& image)
    {
        for(const Segment& segment : image.segments())
        {
            if(segment.type == segment_type::load)
            {
                m_segments.push_back(&segment);
            }
        }
        std::ranges::sort(m_segments, {}, &Segment::virtualAddress);
    }

    /// The segment that is loaded to this address, or nullptr.
    [[nodiscard]] const Segment* find(std::uint64_t address) const
    {
        const auto next = std::ranges::upper_bound(m_segments, address, {}, &Segment::virtualAddress);
        if(next == m_segments.begin())
        {
            return nullptr;
        }
        const Segment* const segment = *std::prev(next);
        return address - segment->virtualAddress < segment->memorySize ? segment : nullptr;
    }

private:
    std::vector<const Segment*> m_segments;
};

std::string tagPlace(std::uint64_t tag)
{
    return dynamicTagName(tag, 0);
}

/// A loader that maps the code read-only must know when it has to change it.
void checkTextRelocations(const Image& image, const LoadedSegments& loaded, const DynamicTable& dynamic,
                          const std::vector<RelocationTable>& tables, Report& report)
{
    constexpr std::uint64_t textFlag = 4;
    if(dynamic.find(dynamic_tag::textRel) || (dynamic.find(dynamic_tag::flags).value_or(0) & textFlag) != 0)
    {
        return;
    }
    const auto check = [&](std::uint64_t address)
    {
        const Segment* const segment = loaded.find(address);
        constexpr std::uint32_t writable = 2;
        const auto place = [&]
        {
            return std::format("{:#x}", address);
        };
        report.require(segment != nullptr, "a relocation is outside of the loaded segments", place);
        report.require(segment == nullptr || (segment->flags & writable) != 0,
                       "a relocation changes a read-only segment, and TEXTREL does not say so", place);
    };
    for(const RelocationTable& table : tables)
    {
        const Section* const section = image.findSection(table.sectionIndex);
        // Relocations that the linker left for other tools are not loaded.
        if(section != nullptr && table.sectionIndex != 0 && (section->flags & section_flag::alloc) == 0)
        {
            continue;
        }
        for(const Relocation& relocation : table.relocations)
        {
            // The first one of MIPS is empty.
            if(relocation.info != 0)
            {
                check(relocation.offset);
            }
        }
        std::ranges::for_each(table.places, check);
    }
}

} // namespace

void checkDynamic(const Image& image, const std::vector<RelocationTable>& tables,
                  std::vector<Violation>& violations, Warnings& warnings)
{
    Report report(violations, "Dynamic linking");
    const DynamicTable dynamic = readDynamic(image, warnings);
    if(dynamic.entries.empty() || image.segments().empty())
    {
        return;
    }
    const auto has = [&](std::uint64_t tag)
    {
        return dynamic.find(tag).has_value();
    };
    for(const std::uint64_t tag : {dynamic_tag::stringTable, dynamic_tag::symbolTable,
                                   dynamic_tag::stringTableSize, dynamic_tag::symbolEntrySize})
    {
        report.require(has(tag), "a mandatory entry is missing",
                       [&]
                       {
                           return tagPlace(tag);
                       });
    }
    report.require(has(dynamic_tag::hash) || has(dynamic_tag::gnuHash) || has(dynamic_tag::symbolTableSize),
                   "nothing says how many symbols there are");
    for(const Companion& pair : companions)
    {
        report.require(!has(pair.tag) || has(pair.needed), "an entry needs another one that is missing",
                       [&]
                       {
                           return std::format("{} without {}", tagPlace(pair.tag), tagPlace(pair.needed));
                       });
    }
    for(const EntrySize& entry : entrySizes)
    {
        const std::uint64_t expected = image.is64() ? entry.size64 : entry.size32;
        report.require(dynamic.find(entry.tag).value_or(expected) == expected,
                       "the size of an entry is wrong",
                       [&]
                       {
                           return tagPlace(entry.tag);
                       });
    }
    const LoadedSegments loaded(image);
    for(const std::uint64_t tag : addressTags)
    {
        const auto address = dynamic.find(tag);
        report.require(!address || loaded.find(*address) != nullptr,
                       "an entry has an address outside of the loaded segments",
                       [&]
                       {
                           return tagPlace(tag);
                       });
    }
    const std::uint64_t pltType = dynamic.find(dynamic_tag::pltRel).value_or(dynamic_tag::rela);
    report.require(pltType == dynamic_tag::rela || pltType == dynamic_tag::rel,
                   "the type of the relocations for functions is wrong");
    checkTextRelocations(image, loaded, dynamic, tables, report);
}

} // namespace elf
