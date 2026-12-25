#include <algorithm>
#include <array>
#include <format>
#include <numeric>

#include "check.h"

namespace elf
{

namespace
{

/// A section whose name says what it is.
struct SpecialSection
{
    std::string_view name;
    std::uint32_t type;
    /// Flags that it must have.
    std::uint64_t flags;
};

constexpr std::uint64_t write = section_flag::write;
constexpr std::uint64_t alloc = section_flag::alloc;
constexpr std::uint64_t code = section_flag::code;
constexpr std::uint64_t threadLocal = section_flag::threadLocal;
constexpr std::uint32_t programBits = section_type::programBits;

constexpr auto specialSections = std::to_array<SpecialSection>({
    {".bss", section_type::noBits, alloc | write},
    {".comment", programBits, 0},
    {".data", programBits, alloc | write},
    {".data1", programBits, alloc | write},
    {".debug", programBits, 0},
    {".dynamic", section_type::dynamic, alloc},
    {".dynstr", section_type::stringTable, alloc},
    {".dynsym", section_type::dynamicSymbols, alloc},
    {".fini", programBits, alloc | code},
    {".fini_array", section_type::finiArray, alloc | write},
    {".hash", section_type::hash, alloc},
    {".init", programBits, alloc | code},
    {".init_array", section_type::initArray, alloc | write},
    {".interp", programBits, 0},
    {".line", programBits, 0},
    {".note", section_type::note, 0},
    {".preinit_array", section_type::preInitArray, alloc | write},
    {".rodata", programBits, alloc},
    {".rodata1", programBits, alloc},
    {".shstrtab", section_type::stringTable, 0},
    {".strtab", section_type::stringTable, 0},
    {".symtab", section_type::symbolTable, 0},
    {".symtab_shndx", section_type::extendedIndexes, 0},
    {".tbss", section_type::noBits, alloc | write | threadLocal},
    {".tdata", programBits, alloc | write | threadLocal},
    {".tdata1", programBits, alloc | write | threadLocal},
    {".text", programBits, alloc | code},
});

/// Checks the headers of the sections, and what does not need more than one of them.
class SectionChecker
{
public:
    SectionChecker(const Image& image, std::vector<Violation>& violations)
        : m_image(image)
        , m_report(violations, "Sections")
        , m_strings(violations, "String table")
    {
        // A file with only the debug information has the headers of the others, but not their content.
        const auto text = std::ranges::find(image.sections(), ".text", &Section::name);
        m_debugOnly = text != image.sections().end() && text->type == section_type::noBits;
    }

    void check()
    {
        // The first header is not a section.
        for(m_index = 1; m_index < m_image.sections().size(); ++m_index)
        {
            const Section& section = m_image.sections()[m_index];
            // The other members of an unused header are undefined.
            if(section.type == 0)
            {
                continue;
            }
            checkHeader(section);
            checkFlags(section);
            checkLinks(section);
            checkName(section);
            if(section.type == section_type::stringTable)
            {
                checkStrings(section);
            }
        }
        checkOverlap();
    }

private:
    void require(bool good, std::string_view problem) { require(m_report, good, problem); }

    void require(Report& report, bool good, std::string_view problem) const
    {
        report.require(good, problem,
                       [this]
                       {
                           return sectionPlace(m_image, m_index);
                       });
    }

    [[nodiscard]] bool isRelocatable() const { return m_image.header().type == file_type::relocatable; }

    [[nodiscard]] bool isType(std::uint32_t index, std::uint32_t type) const
    {
        const Section* const section = m_image.findSection(index);
        return section != nullptr && section->type == type;
    }

    [[nodiscard]] bool isSymbolTable(std::uint32_t index) const
    {
        return isType(index, section_type::symbolTable) || isType(index, section_type::dynamicSymbols);
    }

    void checkHeader(const Section& section)
    {
        constexpr std::uint32_t reserved = 10;
        constexpr std::uint32_t firstSystemType = 0x60000000;
        require(section.type != reserved &&
                    (section.type <= section_type::relr || section.type >= firstSystemType),
                "the type of a section is reserved");
        require(isAlignment(section.alignment), "the alignment of a section is not a power of two");
        require(!isAlignment(section.alignment) || isAligned(section.address, section.alignment),
                "the address of a section does not match its alignment");
        require(section.type == section_type::noBits ||
                    m_image.sectionContent(section).size() == section.size,
                "a section goes past the end of the file");
        for(const std::uint32_t type : {section_type::symbolTable, section_type::dynamicSymbols,
                                        section_type::hash, section_type::dynamic})
        {
            if(section.type == type)
            {
                const auto same = std::ranges::find(m_image.sections(), type, &Section::type);
                require(&*same == &section,
                        "there is more than one section of a type that may be there once");
            }
        }
    }

    void checkFlags(const Section& section)
    {
        // The highest ones belong to the system and to the processor.
        constexpr std::uint64_t known = 0xfff00ff7;
        require((section.flags & ~known) == 0, "a section has reserved flags");
        const bool isAllocated = (section.flags & alloc) != 0;
        require((section.flags & threadLocal) == 0 || isAllocated,
                "thread-local data is not in the memory image");
        if((section.flags & section_flag::merge) != 0 && (section.flags & section_flag::strings) == 0)
        {
            require(section.entrySize != 0 && section.size % section.entrySize == 0,
                    "a section to merge has no valid size of its entries");
        }
        if((section.flags & section_flag::compressed) != 0)
        {
            require(!isAllocated && section.type != section_type::noBits,
                    "a section that is loaded or has no content is compressed");
        }
        require(section.type != section_type::relr || !isRelocatable(),
                "an object file has compact relative relocations");
    }

    void checkLinks(const Section& section)
    {
        const std::size_t count = m_image.sections().size();
        require(section.link < count, "the link of a section is not a section");
        require((section.flags & section_flag::infoLink) == 0 || section.info < count,
                "the info of a section is not a section");
        const std::string_view wrongLink = "a section is linked to one of a wrong type";
        switch(section.type)
        {
        case section_type::dynamic:
        case section_type::symbolTable:
        case section_type::dynamicSymbols:
            require(isType(section.link, section_type::stringTable) || m_debugOnly, wrongLink);
            break;
        case section_type::hash:
        case section_type::group:
        case section_type::extendedIndexes:
            require(isSymbolTable(section.link) || m_debugOnly, wrongLink);
            break;
        case section_type::rel:
        case section_type::rela:
            // A static program has relocations without symbols.
            require((section.link == 0 && !isRelocatable()) || isSymbolTable(section.link) || m_debugOnly,
                    wrongLink);
            require(section.info < count && (section.info != 0 || !isRelocatable()),
                    "relocations are for a section that does not exist");
            break;
        default:
            break;
        }
    }

    void checkName(const Section& section)
    {
        const auto* const special = std::ranges::find(specialSections, section.name, &SpecialSection::name);
        if(special == specialSections.end() || m_debugOnly)
        {
            return;
        }
        require(section.type == special->type, "a section has another type than its name says");
        require((section.flags & special->flags) == special->flags,
                "a section does not have the flags that its name says");
    }

    void checkStrings(const Section& section)
    {
        const Bytes content = m_image.sectionContent(section);
        if(!content.empty())
        {
            require(m_strings, content.front() == 0, "a string table does not start with a zero byte");
            require(m_strings, content.back() == 0, "a string table does not end with a zero byte");
        }
    }

    /// No byte of a file is in two sections.
    void checkOverlap()
    {
        std::vector<std::size_t> order(m_image.sections().size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::erase_if(order,
                      [this](std::size_t index)
                      {
                          const Section& section = m_image.sections()[index];
                          return section.type == 0 || section.type == section_type::noBits ||
                                 section.size == 0;
                      });
        std::ranges::stable_sort(order, {},
                                 [this](std::size_t index)
                                 {
                                     return m_image.sections()[index].offset;
                                 });
        std::uint64_t end = 0;
        for(const std::size_t index : order)
        {
            const Section& section = m_image.sections()[index];
            m_index = index;
            require(section.offset >= end, "a section overlaps with another one");
            // A wrong size can be so large that the end does not fit.
            end = std::max(end, section.offset + std::min(section.size, ~section.offset));
        }
    }

    const Image& m_image;
    Report m_report;
    Report m_strings;
    std::size_t m_index = 0;
    bool m_debugOnly = false;
};

} // namespace

void checkSections(const Image& image, std::vector<Violation>& violations)
{
    SectionChecker(image, violations).check();
}

void checkGroups(const Image& image, std::vector<Violation>& violations)
{
    Report report(violations, "Section groups");
    // The group of each section, 0 if it has none.
    std::vector<std::size_t> groups(image.sections().size());
    for(std::size_t index = 1; index < image.sections().size(); ++index)
    {
        const Section& section = image.sections()[index];
        if(section.type != section_type::group)
        {
            continue;
        }
        const auto place = [&]
        {
            return sectionPlace(image, index);
        };
        report.require(image.header().type == file_type::relocatable,
                       "a file that is not an object file has a group", place);
        report.require(section.flags == 0, "the section of a group has flags", place);
        ByteReader reader = image.reader(image.sectionContent(section));
        if(reader.remaining() < 4)
        {
            continue;
        }
        constexpr std::uint32_t knownFlags = 0xfff00001;
        report.require((reader.u32() & ~knownFlags) == 0, "a group has reserved flags", place);
        while(reader.remaining() >= 4)
        {
            const std::uint32_t member = reader.u32();
            const auto memberPlace = [&]
            {
                return sectionPlace(image, member);
            };
            const bool exists = member != 0 && member < groups.size();
            report.require(exists, "a member of a group does not exist", place);
            if(!exists)
            {
                continue;
            }
            report.require(index < member, "a group stands after its members", place);
            report.require(groups[member] == 0, "a section is in more than one group", memberPlace);
            report.require((image.sections()[member].flags & section_flag::group) != 0,
                           "a member of a group does not have the flag for it", memberPlace);
            groups[member] = index;
        }
    }
    for(std::size_t index = 1; index < image.sections().size(); ++index)
    {
        const bool isMember = (image.sections()[index].flags & section_flag::group) != 0;
        report.require(!isMember || groups[index] != 0, "a section has the flag of a group but is in none",
                       [&]
                       {
                           return sectionPlace(image, index);
                       });
    }
}

} // namespace elf
