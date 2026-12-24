#include <format>

#include "elfdecoder.h"
#include "image.h"
#include "symbols.h"

namespace elf
{

std::vector<SectionGroup> ElfDecoder::sectionGroups(Warnings& warnings) const
{
    const Image image(*this);
    SymbolReader symbols(image, warnings);
    Budget budget(content().size());
    std::vector<SectionGroup> groups;
    for(const Section& section : m_sections)
    {
        if(section.type != section_type::group)
        {
            continue;
        }
        const Bytes data = image.table(section, 4, warnings);
        const auto table = symbols.fromSection(section.link);
        if(data.empty() || !budget.take(data.size()) || !table || section.info >= table->symbols.size())
        {
            warnings.push_back(std::format("the section group \"{}\" is damaged", section.name));
            continue;
        }
        SectionGroup group;
        group.section = section.name;
        group.signature = table->symbols[section.info].name;
        ByteReader reader = image.reader(data);
        group.flags = reader.u32();
        while(reader.remaining() >= 4)
        {
            group.members.push_back(reader.u32());
        }
        groups.push_back(std::move(group));
    }
    return groups;
}

} // namespace elf
