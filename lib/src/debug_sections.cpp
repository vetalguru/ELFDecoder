#include <algorithm>
#include <format>

#include "debug_reader.h"
#include "relocate.h"

namespace elf
{

namespace
{

constexpr std::string_view oldPrefix = ".zdebug_";
constexpr std::string_view prefix = ".debug_";

} // namespace

bool isDebugSection(std::string_view name)
{
    return name.starts_with(prefix) || name.starts_with(oldPrefix) || name == ".eh_frame" ||
           name == ".eh_frame_hdr";
}

std::vector<const DebugSection*> DebugInfo::Sections::findAll(std::string_view name) const
{
    std::vector<const DebugSection*> result;
    for(const DebugSection& section : sections)
    {
        const bool isOld = section.name.starts_with(oldPrefix) && name.starts_with(prefix) &&
                           section.name.substr(oldPrefix.size()) == name.substr(prefix.size());
        if(section.name == name || isOld)
        {
            result.push_back(&section);
        }
    }
    return result;
}

std::string debugProblem(std::string_view section, std::uint64_t offset, std::string_view problem)
{
    return std::format("\"{}\" at {:#x}: {}", section, offset, problem);
}

void forEachUnit(const DebugInfo::Sections& sections, const DebugSection& section, Warnings& warnings,
                 const std::function<void(DebugReader&, std::uint64_t)>& read)
{
    DebugReader reader = sections.reader(section.bytes);
    while(reader.remaining() > 0)
    {
        const std::uint64_t start = reader.position();
        const auto report = [&](std::string_view problem)
        {
            warnings.push_back(debugProblem(section.name, start, problem));
        };
        std::uint64_t end = section.bytes.size();
        try
        {
            const std::uint64_t length = reader.unitLength();
            if(length > reader.remaining())
            {
                report("the unit goes past the end of the section");
            }
            else
            {
                end = reader.position() + length;
            }
            // Padding between the units.
            if(length != 0)
            {
                DebugReader unit = sections.reader(section.bytes.first(static_cast<std::size_t>(end)));
                unit.offsetSize = reader.offsetSize;
                unit.addressSize = sections.addressSize();
                unit.seek(reader.position());
                read(unit, start);
            }
        }
        catch(const DebugError& problem)
        {
            report(problem.what());
        }
        catch(const std::out_of_range&)
        {
            report("the unit is damaged");
        }
        reader.seek(end);
    }
}

} // namespace elf
