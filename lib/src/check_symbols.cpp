#include <format>

#include "check.h"
#include "hash.h"
#include "symbols.h"

namespace elf
{

namespace
{

/// Checks the symbols of one table.
class SymbolChecker
{
public:
    SymbolChecker(const Image& image, std::uint32_t section, std::vector<Violation>& violations)
        : m_image(image)
        , m_section(image.sections()[section])
        , m_report(violations, "Symbol table")
    {
    }

    void check(const std::vector<Symbol>& symbols)
    {
        for(const Symbol& symbol : symbols)
        {
            if(m_index == 0)
            {
                require(symbol.value == 0 && symbol.size == 0 && symbol.section == 0 && symbol.type == 0 &&
                            symbol.binding == 0 && symbol.visibility == 0 && symbol.other == 0,
                        "the first symbol is not empty");
            }
            else
            {
                checkNumbers(symbol);
                checkBinding(symbol);
                checkPlace(symbol);
            }
            ++m_index;
        }
        m_report.require(
            m_section.info == m_locals, "the info of a symbol table is not the number of local symbols",
            [&]
            {
                return std::format("{}: {} instead of {}", m_section.name, m_section.info, m_locals);
            });
    }

private:
    void require(bool good, std::string_view problem)
    {
        m_report.require(good, problem,
                         [this]
                         {
                             return std::format("{}: symbol {}", m_section.name, m_index);
                         });
    }

    [[nodiscard]] bool isRelocatable() const { return m_image.header().type == file_type::relocatable; }

    void checkNumbers(const Symbol& symbol)
    {
        constexpr std::uint8_t firstSystemValue = 10;
        require(symbol.type <= symbol_type::threadLocal || symbol.type >= firstSystemValue,
                "the type of a symbol is reserved");
        require(symbol.binding <= symbol_binding::weak || symbol.binding >= firstSystemValue,
                "the binding of a symbol is reserved");
        constexpr std::uint32_t lastSystemIndex = 0xff3f;
        require(!symbol.special || symbol.section <= lastSystemIndex ||
                    symbol.section == section_index::absolute || symbol.section == section_index::common,
                "the section of a symbol is reserved");
        require(symbol.special || symbol.section < m_image.sections().size(),
                "the section of a symbol does not exist");
    }

    void checkBinding(const Symbol& symbol)
    {
        constexpr std::uint8_t internal = 1;
        constexpr std::uint8_t hidden = 2;
        constexpr std::uint8_t protectedVisibility = 3;
        if(symbol.binding == symbol_binding::local)
        {
            require(m_locals == m_index, "a local symbol stands after a global one");
            m_locals = m_index + 1;
            require(symbol.visibility != protectedVisibility, "a local symbol is protected");
        }
        else
        {
            const bool stays = symbol.visibility == internal || symbol.visibility == hidden;
            require(isRelocatable() || !stays, "a linked file has a hidden symbol that is not local");
        }
        if(symbol.type == symbol_type::file)
        {
            require(symbol.binding == symbol_binding::local && symbol.special &&
                        symbol.section == section_index::absolute,
                    "the symbol for a source file is not local or not absolute");
        }
    }

    void checkPlace(const Symbol& symbol)
    {
        if(symbol.special)
        {
            const bool isCommon = symbol.section == section_index::common;
            require(!isCommon || isRelocatable(), "a linked file has a common symbol");
            require(!isCommon || isAlignment(symbol.value),
                    "the alignment of a common symbol is not a power of two");
            return;
        }
        const Section* const section = m_image.findSection(symbol.section);
        if(symbol.section == section_index::undefined || section == nullptr || !isRelocatable())
        {
            return;
        }
        require(symbol.type != symbol_type::threadLocal || (section->flags & section_flag::threadLocal) != 0,
                "a thread-local symbol is in a section for other data");
    }

    const Image& m_image;
    const Section& m_section;
    Report m_report;
    std::uint64_t m_index = 0;
    /// One more than the index of the last local symbol. The first symbol is local.
    std::uint64_t m_locals = 1;
};

} // namespace

void checkSymbols(const Image& image, std::vector<Violation>& violations, Warnings& warnings)
{
    SymbolReader reader(image, warnings);
    for(std::uint32_t index = 0; index < image.sections().size(); ++index)
    {
        const Section& section = image.sections()[index];
        if((section.type == section_type::symbolTable || section.type == section_type::dynamicSymbols) &&
           !image.sectionContent(section).empty())
        {
            if(const auto table = reader.fromSection(index))
            {
                SymbolChecker(image, index, violations).check(table->symbols);
            }
        }
    }
}

void checkHashTables(const Image& image, std::vector<Violation>& violations)
{
    Report report(violations, "Hash table");
    for(std::size_t index = 0; index < image.sections().size(); ++index)
    {
        const Section& section = image.sections()[index];
        const Section* const symbols = image.findSection(section.link);
        if(section.type != section_type::hash || symbols == nullptr || symbols->type == section_type::noBits)
        {
            continue;
        }
        const auto hash = readHash(image, image.sectionContent(section));
        report.require(!hash || hash->symbolCount == symbols->size / (image.is64() ? 24 : 16),
                       "the hash table has another number of symbols than the symbol table",
                       [&]
                       {
                           return sectionPlace(image, index);
                       });
    }
}

void checkRelocations(const Image& image, const std::vector<RelocationTable>& tables,
                      std::vector<Violation>& violations)
{
    Report report(violations, "Relocation");
    if(image.header().type != file_type::relocatable)
    {
        return;
    }
    for(const RelocationTable& table : tables)
    {
        const Section* const target = image.findSection(table.targetIndex);
        // The offsets are for the unpacked content.
        const auto packed = target != nullptr ? image.compression(*target) : std::nullopt;
        const std::uint64_t size = target != nullptr ? target->size : 0;
        const std::uint64_t realSize = packed ? packed->size : size;
        for(const Relocation& relocation : table.relocations)
        {
            // A relocation can only mark a place, also the one after the last byte.
            report.require(target == nullptr || relocation.offset <= realSize,
                           "a relocation is outside of its section",
                           [&]
                           {
                               return std::format("{}: offset {:#x}", table.section, relocation.offset);
                           });
        }
    }
}

} // namespace elf
