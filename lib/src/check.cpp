#include "check.h"

#include <format>

namespace elf
{

std::string sectionPlace(const Image& image, std::uint64_t index)
{
    const Section* const section = image.findSection(index);
    return std::format("section {} ({})", index, section != nullptr ? section->name : "");
}

std::vector<Violation> checkFile(const ElfDecoder& file, Warnings& warnings)
{
    const Image image(file);
    std::vector<Violation> violations;
    const std::vector<RelocationTable> relocations = file.relocationTables(warnings);
    checkHeader(image, violations);
    checkSections(image, violations);
    checkGroups(image, violations);
    checkSymbols(image, violations, warnings);
    checkHashTables(image, violations);
    checkRelocations(image, relocations, violations);
    checkSegments(image, violations);
    checkDynamic(image, relocations, violations, warnings);
    // These say themselves what is wrong with their tables.
    static_cast<void>(file.interpreter(warnings));
    static_cast<void>(file.noteTables(warnings));
    static_cast<void>(file.sectionGroups(warnings));
    static_cast<void>(file.hashTables(warnings));
    static_cast<void>(file.functionArrays(warnings));
    return violations;
}

} // namespace elf
