#include "debug_printer.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <utility>

#include "elfdebug.h"
#include "text.h"

namespace app
{

namespace
{

using elf::DebugInfo;
using elf::debugName;
using elf::DebugNumber;
using elf::DebugRange;
using elf::DebugUnit;
using elf::Warnings;

/// Numbers of attributes that are shown with more than their value.
constexpr std::uint64_t lowAddress = 0x11;
constexpr std::uint64_t highAddress = 0x12;
constexpr std::array<std::uint64_t, 2> fileAttributes{0x3a, 0x58};

class DebugPrinter
{
public:
    DebugPrinter(const elf::ElfDecoder& file, std::ostream& out, Warnings& warnings)
        : m_header(file.header())
        , m_info(file, warnings)
        , m_out(out)
        , m_warnings(warnings)
        , m_width(file.header().fileClass == elf::Class::Elf64 ? 16 : 8)
    {
    }

    void units()
    {
        line("Debug information: {} units", m_info.units().size());
        for(const DebugUnit& unit : m_info.units())
        {
            unitHeader(unit);
        }
        for(const elf::DebugPackageIndex& index : m_info.packageIndexes(m_warnings))
        {
            line("Index in {}: version {}, {} units", printable(index.section), index.version,
                 index.units.size());
            for(const elf::DebugPackageIndex::Unit& unit : index.units)
            {
                std::string places;
                for(const elf::DebugPackageIndex::Part& part : unit.parts)
                {
                    places +=
                        std::format(" {} {:#x}+{:#x}", debugName(DebugNumber::PackageSection, part.section),
                                    part.offset, part.size);
                }
                line("  {:#018x}{}", unit.signature, places);
            }
        }
    }

    void info()
    {
        line("Debug information: {} units", m_info.units().size());
        for(const DebugUnit& unit : m_info.units())
        {
            unitHeader(unit);
            const elf::DebugLineTable* const lines =
                unit.lineTable ? m_info.findLineTable(*unit.lineTable, unit.isSplit) : nullptr;
            m_info.visitEntries(
                unit,
                [&](const elf::DebugEntry& entry)
                {
                    printEntry(entry, unit, lines);
                },
                m_warnings);
        }
    }

    void lines()
    {
        line("Line tables: {}", m_info.lineTables().size());
        for(const elf::DebugLineTable& table : m_info.lineTables())
        {
            line("Line table in {} at {:#x}: DWARF {}, {} bytes, instructions of {}, {} operations in each",
                 printable(table.section), table.offset, table.version, table.size, table.instructionSize,
                 table.operationsInInstruction);
            // Version 5 counts from 0.
            std::size_t number = table.version >= 5 ? 0 : 1;
            for(const std::string_view directory : table.directories)
            {
                line("  directory {}: {}", number++, printable(directory));
            }
            number = table.version >= 5 ? 0 : 1;
            for(const elf::DebugLineTable::File& file : table.files)
            {
                std::string checksum;
                for(const std::uint8_t byte : file.checksum)
                {
                    checksum += std::format("{}{:02x}", checksum.empty() ? ", MD5 " : "", byte);
                }
                line("  file {}: {}, directory {}{}{}{}", number++, printable(file.name), file.directory,
                     file.modificationTime != 0 ? std::format(", changed {}", file.modificationTime) : "",
                     file.size != 0 ? std::format(", {} bytes", file.size) : "", checksum);
            }
            m_info.visitLines(
                table,
                [this](const elf::DebugLine& row)
                {
                    printLine(row);
                },
                m_warnings);
        }
    }

    void frames()
    {
        const auto tables = m_info.callFrames(m_warnings);
        for(const elf::CallFrameTable& table : tables)
        {
            line("Call frames in {}: {}", printable(table.section), table.frames.size());
            // The common parts are sorted, as all others.
            for(const elf::CallFrame& frame : table.frames)
            {
                printFrame(frame, table);
            }
        }
        if(const auto index = m_info.callFrameIndex(m_warnings))
        {
            line("Index of call frames at {:#x}: {}", index->frames, index->entries.size());
            for(const elf::CallFrameIndex::Entry& entry : index->entries)
            {
                line("  {:0{}x} {:0{}x}", entry.address, m_width, entry.frame, m_width);
            }
        }
        if(tables.empty())
        {
            line("Call frames: none");
        }
    }

    void ranges()
    {
        for(const elf::DebugAddressSet& set : m_info.addressSets(m_warnings))
        {
            line("Addresses of the unit at {:#x}: {}", set.unit, set.ranges.size());
            for(const auto& [start, size] : set.ranges)
            {
                line("  {:0{}x}-{:0{}x}", start, m_width, start + size, m_width);
            }
        }
        lists("Ranges", m_info.rangeLists(m_warnings));
    }

    void locations() { lists("Locations", m_info.locationLists(m_warnings)); }

    void macros()
    {
        const auto tables = m_info.macroTables(m_warnings);
        line("Macro tables: {}", tables.size());
        for(const elf::DebugMacroTable& table : tables)
        {
            const elf::DebugLineTable* const lines =
                table.lineTable ? m_info.findLineTable(*table.lineTable, table.section.ends_with(".dwo"))
                                : nullptr;
            line("Macros in {} at {:#x}: {}", printable(table.section), table.offset, table.macros.size());
            for(const elf::DebugMacroTable::Macro& macro : table.macros)
            {
                printMacro(macro, lines);
            }
        }
    }

    void names()
    {
        const auto sets = m_info.nameSets(m_warnings);
        const auto indexes = m_info.nameIndexes(m_warnings);
        line("Name tables: {}", sets.size() + indexes.size());
        for(const elf::DebugNameSet& set : sets)
        {
            line("Names in {} of the unit at {:#x}: {}", printable(set.section), set.unit, set.names.size());
            for(const elf::DebugNameSet::Name& name : set.names)
            {
                line("  <{:#x}> {}{}", set.unit + name.entry, printable(name.name), gnuFlags(name.flags));
            }
        }
        for(const elf::DebugNameIndex& index : indexes)
        {
            line("Index of names at {:#x}: {} names in {} buckets, {} units, {} types, {} types in other "
                 "files, \"{}\"",
                 index.offset, index.names.size(), index.buckets, index.units.size(), index.typeUnits.size(),
                 index.foreignTypeUnits.size(), printable(index.augmentation));
            for(const elf::DebugNameIndex::Name& name : index.names)
            {
                line("  {:#010x} {}", name.hash, printable(name.name));
                for(const elf::DebugNameIndex::Entry& entry : name.entries)
                {
                    std::string values;
                    for(const auto& [attribute, value] : entry.values)
                    {
                        values += std::format(" {} {:#x}", debugName(DebugNumber::IndexAttribute, attribute),
                                              value);
                    }
                    line("    {}{}", debugName(DebugNumber::Tag, entry.tag), values);
                }
            }
        }
    }

    void addresses()
    {
        const auto tables = m_info.addressTables(m_warnings);
        line("Address tables: {}", tables.size());
        for(const elf::DebugAddressTable& table : tables)
        {
            line("Addresses at {:#x}: {}", table.offset, table.addresses.size());
            std::size_t index = 0;
            for(const std::uint64_t address : table.addresses)
            {
                line("  {:>5} {:0{}x}", index++, address, m_width);
            }
        }
    }

private:
    template <typename... Values>
    void line(std::format_string<Values...> format, Values&&... values)
    {
        m_out << std::format(format, std::forward<Values>(values)...) << '\n';
    }

    void unitHeader(const DebugUnit& unit)
    {
        line("Unit in {} at {:#x}: DWARF {}, {}, {} bytes, addresses of {}, abbreviations at {:#x}{}",
             printable(unit.section), unit.offset, unit.version, debugName(DebugNumber::UnitType, unit.type),
             unit.size, unit.addressSize, unit.abbreviations,
             unit.signature ? std::format(", signature {:#018x}", *unit.signature) : "");
    }

    void printEntry(const elf::DebugEntry& entry, const DebugUnit& unit, const elf::DebugLineTable* lines)
    {
        // A forged file can have a depth of millions.
        constexpr std::uint64_t maxIndent = 32;
        const std::string indent(static_cast<std::size_t>(2 * std::min(entry.depth, maxIndent)), ' ');
        line("  {}<{:#x}> {}", indent, entry.offset, debugName(DebugNumber::Tag, entry.tag));
        for(const elf::DebugAttribute& attribute : entry.attributes)
        {
            line("  {}    {}: {}{}", indent, debugName(DebugNumber::Attribute, attribute.name),
                 printable(debugValueText(attribute, unit, m_header)),
                 explain(attribute, entry, unit, lines));
        }
    }

    /// What a number refers to: a file, an entry with a name, or an address.
    std::string explain(const elf::DebugAttribute& attribute, const elf::DebugEntry& entry,
                        const DebugUnit& unit, const elf::DebugLineTable* lines) const
    {
        using Kind = elf::DebugValue::Kind;
        const elf::DebugValue& value = attribute.value;
        if(value.kind == Kind::Reference)
        {
            const std::string name = printable(m_info.entryName(unit, value.number));
            return name.empty() ? "" : " " + name;
        }
        if(value.kind != Kind::Unsigned && value.kind != Kind::Signed)
        {
            return "";
        }
        if(lines != nullptr && std::ranges::find(fileAttributes, attribute.name) != fileAttributes.end())
        {
            const std::string name = printable(lines->fileName(value.number));
            return name.empty() ? "" : " " + name;
        }
        // Since version 4 it is mostly a size.
        const elf::DebugValue* const start = attribute.name == highAddress ? entry.find(lowAddress) : nullptr;
        return start != nullptr && start->kind == Kind::Address
                   ? std::format(" bytes, up to {:#x}", start->number + value.number)
                   : "";
    }

    void printLine(const elf::DebugLine& row)
    {
        std::string flags;
        const auto add = [&](bool isSet, std::string_view name)
        {
            flags += isSet ? " " + std::string(name) : "";
        };
        add(row.isStatement, "statement");
        add(row.startsBlock, "block");
        add(row.endsPrologue, "after-prologue");
        add(row.startsEpilogue, "epilogue");
        add(row.endsSequence, "end");
        add(row.operation != 0, std::format("operation-{}", row.operation));
        add(row.discriminator != 0, std::format("discriminator-{}", row.discriminator));
        add(row.instructionSet != 0, std::format("isa-{}", row.instructionSet));
        line("  {:0{}x} {}:{}:{}{}", row.address, m_width, row.file, row.line, row.column, flags);
    }

    void printFrame(const elf::CallFrame& frame, const elf::CallFrameTable& table)
    {
        const elf::CallFrame* common = &frame;
        if(frame.isCommon)
        {
            line("  {:#x} common: version {}, augmentation \"{}\", code alignment {}, data alignment {}, "
                 "return address in "
                 "{}{}",
                 frame.offset, frame.version, printable(frame.augmentation), frame.codeAlignment,
                 frame.dataAlignment, elf::debugRegisterName(frame.returnRegister, m_header.machine),
                 frame.personality ? std::format(", personality {:#x}", *frame.personality) : "");
        }
        else
        {
            // Nearly always it is the one before.
            const auto found =
                std::ranges::lower_bound(table.frames, frame.common, {}, &elf::CallFrame::offset);
            common = found != table.frames.end() ? &*found : &frame;
            line("  {:#x} function {:0{}x}-{:0{}x}, common at {:#x}{}", frame.offset, frame.start, m_width,
                 frame.start + frame.size, m_width, frame.common,
                 frame.handlerData ? std::format(", handler data {:#x}", *frame.handlerData) : "");
        }
        for(const std::string& instruction : callFrameInstructions(frame, *common, m_header))
        {
            line("    {}", printable(instruction));
        }
    }

    void lists(std::string_view title, const std::vector<elf::DebugRangeList>& found)
    {
        line("{}: {} lists", title, found.size());
        for(const elf::DebugRangeList& list : found)
        {
            line("{} in {} at {:#x}: {}", title, printable(list.section), list.offset, list.ranges.size());
            const DebugUnit& unit = m_info.units()[list.unit];
            for(const DebugRange& range : list.ranges)
            {
                const bool isBase =
                    range.kind == DebugRange::Kind::Base || range.kind == DebugRange::Kind::BaseIndex;
                const std::string location =
                    title == "Ranges" || isBase
                        ? ""
                        : " (" + printable(expressionText(range.expression, unit, m_header)) + ")";
                line("  {}{}", rangeText(range), location);
            }
        }
    }

    [[nodiscard]] std::string rangeText(const DebugRange& range) const
    {
        switch(range.kind)
        {
        case DebugRange::Kind::Range:
            return std::format("{:0{}x}-{:0{}x}", range.start, m_width, range.end, m_width);
        case DebugRange::Kind::Base:
            return std::format("base {:0{}x}", range.start, m_width);
        case DebugRange::Kind::Default:
            return "other addresses";
        case DebugRange::Kind::Indexes:
            return std::format("address {} to address {} in another file", range.start, range.end);
        case DebugRange::Kind::IndexAndLength:
            return std::format("{:#x} bytes from address {} in another file", range.end, range.start);
        case DebugRange::Kind::BaseIndex:
            break;
        }
        return std::format("base address {} in another file", range.start);
    }

    void printMacro(const elf::DebugMacroTable::Macro& macro, const elf::DebugLineTable* lines)
    {
        using Kind = elf::DebugMacroTable::Macro::Kind;
        switch(macro.kind)
        {
        case Kind::Define:
            line("  line {} define {}", macro.line, printable(macro.text));
            break;
        case Kind::Undefine:
            line("  line {} undef {}", macro.line, printable(macro.text));
            break;
        case Kind::StartFile:
            line("  line {} start file {} {}", macro.line, macro.number,
                 lines != nullptr ? printable(lines->fileName(macro.number)) : "");
            break;
        case Kind::EndFile:
            line("  end file");
            break;
        case Kind::Import:
            line("  import the table at {:#x}", macro.number);
            break;
        case Kind::Vendor:
            line("  extension {:#x} {}", macro.number, printable(macro.text));
            break;
        }
    }

    /// Kind of a name and whether it is seen in other files, from the GNU tables.
    static std::string gnuFlags(std::uint8_t flags)
    {
        if(flags == 0)
        {
            return "";
        }
        static constexpr std::array<std::string_view, 8> kinds{"none",  "type",   "variable", "function",
                                                               "other", "kind-5", "kind-6",   "kind-7"};
        const bool isStatic = (flags & 0x80U) != 0;
        return std::format(" ({} {})", isStatic ? "static" : "global", kinds.at(flags >> 4U & 7U));
    }

    const elf::FileHeader& m_header;
    DebugInfo m_info;
    std::ostream& m_out;
    Warnings& m_warnings;
    /// Digits of an address.
    int m_width;
};

struct Part
{
    std::string_view name;
    void (DebugPrinter::*print)();
};

constexpr auto parts = std::to_array<Part>({
    {"info", &DebugPrinter::info},
    {"lines", &DebugPrinter::lines},
    {"frames", &DebugPrinter::frames},
    {"ranges", &DebugPrinter::ranges},
    {"locations", &DebugPrinter::locations},
    {"macros", &DebugPrinter::macros},
    {"names", &DebugPrinter::names},
    {"addresses", &DebugPrinter::addresses},
    {"units", &DebugPrinter::units},
});

} // namespace

void printDebug(const elf::ElfDecoder& file, const Options& options, std::ostream& out, Warnings& warnings)
{
    DebugPrinter printer(file, out, warnings);
    const auto isChosen = [&](std::string_view name)
    {
        return std::ranges::find(options.debugParts, name) != options.debugParts.end();
    };
    for(const Part& part : parts)
    {
        if(isChosen(part.name) || isChosen("all"))
        {
            (printer.*part.print)();
        }
    }
}

} // namespace app
