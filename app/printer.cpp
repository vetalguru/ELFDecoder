#include "printer.h"

#include "debug_printer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "elfcheck.h"
#include "elfnames.h"
#include "text.h"

namespace app
{

namespace
{

using elf::ElfDecoder;
using elf::Warnings;

template <typename... Arguments>
void line(std::ostream& out, std::format_string<Arguments...> pattern, Arguments&&... arguments)
{
    std::string text = std::format(pattern, std::forward<Arguments>(arguments)...);
    // An empty last column leaves spaces.
    text.resize(text.find_last_not_of(' ') + 1);
    out << text << '\n';
}

/// Digits of an address.
int addressWidth(const ElfDecoder& file)
{
    return file.header().fileClass == elf::Class::Elf64 ? 16 : 8;
}

/// Name with the version of a symbol: "printf@GLIBC_2.2.5", or "name@@VERSION" for the default version.
std::string fullName(const elf::Symbol& symbol)
{
    std::string name = printable(symbol.name);
    // A symbol for the version itself has the same name.
    if(!symbol.version.empty() && symbol.version != symbol.name)
    {
        name += (symbol.defaultVersion ? "@@" : "@") + printable(symbol.version);
    }
    return name;
}

void printHeader(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const elf::FileHeader& header = file.header();
    std::string magic;
    for(const std::uint8_t byte : header.identification)
    {
        magic += std::format("{}{:02x}", magic.empty() ? "" : " ", byte);
    }
    std::string type = elf::fileTypeName(header.type);
    if(header.type == elf::file_type::sharedObject)
    {
        const auto entries = file.dynamicEntries(warnings);
        const bool executable = std::ranges::any_of(entries,
                                                    [](const elf::DynamicEntry& entry)
                                                    {
                                                        return entry.tag == elf::dynamic_tag::flags1 &&
                                                               (entry.value & elf::flags1Pie) != 0;
                                                    });
        type = executable ? "DYN (position-independent executable)" : type;
    }
    const bool is64 = header.fileClass == elf::Class::Elf64;
    const bool big = header.byteOrder == elf::ByteOrder::Big;

    line(out, "ELF header");
    line(out, "  Magic:                {}", magic);
    line(out, "  Class:                {}", is64 ? "ELF64" : "ELF32");
    line(out, "  Data encoding:        {}", big ? "big endian" : "little endian");
    line(out, "  OS/ABI:               {}, version {}", elf::osAbiName(header.osAbi, header.machine),
         header.abiVersion);
    line(out, "  Type:                 {}", type);
    line(out, "  Machine:              {}", elf::machineName(header.machine));
    line(out, "  Version:              {}", header.version);
    line(out, "  Entry point:          {:#x}", header.entry);
    const std::string flags = elf::processorFlags(header.flags, header.machine);
    line(out, "  Flags:                {:#x}{}{}", header.flags, flags.empty() ? "" : ", ", flags);
    line(out, "  Header size:          {} bytes", header.headerSize);
    line(out, "  Program headers:      {} of {} bytes at offset {}", header.segmentCount,
         header.segmentEntrySize, header.segmentsOffset);
    line(out, "  Section headers:      {} of {} bytes at offset {}", header.sectionCount,
         header.sectionEntrySize, header.sectionsOffset);
    line(out, "  Section with names:   {}", header.sectionNamesIndex);
}

void printSegments(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    // With the "0x" in front.
    const int width = addressWidth(file) + 2;
    line(out, "Program headers: {}", file.segments().size());
    if(file.segments().empty())
    {
        return;
    }
    line(out, "  {:<18} {:<10} {:<{}} {:<{}} {:<10} {:<10} {:<3} {}", "Type", "Offset", "VirtAddr", width,
         "PhysAddr", width, "FileSize", "MemSize", "Flg", "Align");
    for(const elf::Segment& segment : file.segments())
    {
        const std::string type = elf::segmentTypeName(segment.type, file.header().machine);
        const std::string flags = elf::segmentFlags(segment.flags);
        line(out, "  {:<18} {:#010x} {:#0{}x} {:#0{}x} {:#010x} {:#010x} {} {:#x}", type, segment.offset,
             segment.virtualAddress, width, segment.physicalAddress, width, segment.fileSize,
             segment.memorySize, flags, segment.alignment);
    }
    if(const auto interpreter = file.interpreter(warnings))
    {
        line(out, "Interpreter: {}", printable(*interpreter));
    }
    if(file.sections().empty())
    {
        return;
    }
    line(out, "Sections in the segments:");
    std::size_t index = 0;
    for(const elf::Segment& segment : file.segments())
    {
        std::string names;
        for(const std::uint32_t section : file.sectionsOf(segment))
        {
            names += " " + printable(file.sections()[section].name);
        }
        line(out, "  {:>3} {}{}", index++, elf::segmentTypeName(segment.type, file.header().machine), names);
    }
}

void printSections(const ElfDecoder& file, std::ostream& out, Warnings& /*warnings*/)
{
    const int width = addressWidth(file);
    line(out, "Sections: {}", file.sections().size());
    if(file.sections().empty())
    {
        return;
    }
    line(out, "  {:>5} {:<18} {:<14} {:<{}} {:<8} {:<8} {:<3} {:<4} {:>3} {:>4} {:>5}", "Nr", "Name", "Type",
         "Address", width, "Offset", "Size", "ES", "Flg", "Lk", "Inf", "Align");
    std::size_t index = 0;
    for(const elf::Section& section : file.sections())
    {
        line(out, "  {:>5} {:<18} {:<14} {:0{}x} {:08x} {:08x} {:03x} {:<4} {:>3} {:>4} {:>5}", index++,
             printable(section.name), elf::sectionTypeName(section.type, file.header().machine),
             section.address, width, section.offset, section.size, section.entrySize,
             elf::sectionFlags(section.flags), section.link, section.info, section.alignment);
        if(const auto compression = file.compression(section))
        {
            line(out, "        compressed with {}, {} bytes when unpacked, alignment {}",
                 elf::compressionName(compression->type), compression->size, compression->alignment);
        }
    }
    line(out, "Flags: W write, A alloc, X execute, M merge, S strings, I info is a section, L link order, O "
              "OS-specific\n"
              "  processing, G group, T TLS, C compressed, E exclude, o OS-specific, p processor-specific, x "
              "unknown");
}

void printGroups(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto groups = file.sectionGroups(warnings);
    line(out, "Section groups: {}", groups.size());
    for(const elf::SectionGroup& group : groups)
    {
        constexpr std::uint32_t comdat = 1;
        const std::uint32_t others = group.flags & ~comdat;
        line(out, "  {} [{}]{}{}", printable(group.section), printable(group.signature),
             (group.flags & comdat) != 0 ? " COMDAT" : "", others != 0 ? std::format(" {:#x}", others) : "");
        for(const std::uint32_t member : group.members)
        {
            const bool known = member < file.sections().size();
            line(out, "    {:>5} {}", member, known ? printable(file.sections()[member].name) : "<corrupt>");
        }
    }
}

void printSymbols(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto tables = file.symbolTables(warnings);
    if(tables.empty())
    {
        line(out, "Symbols: none");
    }
    const int width = addressWidth(file);
    for(const elf::SymbolTable& table : tables)
    {
        line(out, "Symbols in {}: {}",
             table.section.empty() ? "the dynamic segment" : printable(table.section), table.symbols.size());
        line(out, "  {:>6} {:<{}} {:>6} {:<7} {:<6} {:<9} {:>5} {}", "Num", "Value", width, "Size", "Type",
             "Bind", "Vis", "Ndx", "Name");
        std::size_t index = 0;
        for(const elf::Symbol& symbol : table.symbols)
        {
            const std::string type = elf::symbolTypeName(symbol.type, file.header().machine);
            const std::string binding = elf::symbolBindingName(symbol.binding);
            const std::string visibility = elf::symbolVisibilityName(symbol.visibility);
            const std::string section = elf::symbolSectionName(symbol);
            const std::string name = fullName(symbol);
            const std::string other = symbol.other != 0 ? std::format(" [other: {:#x}]", symbol.other) : "";
            line(out, "  {:>6} {:0{}x} {:>6} {:<7} {:<6} {:<9} {:>5} {}{}", index, symbol.value, width,
                 symbol.size, type, binding, visibility, section, name, other);
            ++index;
        }
    }
}

void printDynamic(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto entries = file.dynamicEntries(warnings);
    line(out, "Dynamic section: {} entries", entries.size());
    for(const elf::DynamicEntry& entry : entries)
    {
        line(out, "  {:<20} {}", elf::dynamicTagName(entry.tag, file.header().machine),
             printable(elf::dynamicValueText(entry, file.header().machine)));
    }
}

/// The number in hexadecimal digits after its sign: "+ 10".
std::string signedText(std::int64_t number)
{
    const auto bits = static_cast<std::uint64_t>(number);
    return std::format("{} {:x}", number < 0 ? "-" : "+", number < 0 ? 0 - bits : bits);
}

std::string relocationSymbol(const elf::RelocationTable& table, const elf::Relocation& relocation, int width)
{
    std::string text;
    if(const elf::Symbol* symbol = table.findSymbol(relocation))
    {
        const std::string name = fullName(*symbol);
        text = std::format("{:0{}x}{}{}", symbol->value, width, name.empty() ? "" : " ", name);
    }
    else if(relocation.symbol != 0)
    {
        text = std::format("<corrupt symbol {}>", relocation.symbol);
    }
    if(table.kind == elf::RelocationTable::Kind::Rela)
    {
        text += (text.empty() ? "" : " ") + signedText(relocation.addend);
        text += relocation.secondAddend != 0 ? " " + signedText(relocation.secondAddend) : "";
    }
    return text;
}

void printRelocations(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    using Kind = elf::RelocationTable::Kind;
    const auto tables = file.relocationTables(warnings);
    if(tables.empty())
    {
        line(out, "Relocations: none");
    }
    const int width = addressWidth(file);
    for(const elf::RelocationTable& table : tables)
    {
        const bool relative = table.kind == Kind::Relr;
        line(out, "Relocations in {}{}: {}{}", printable(table.section),
             table.target.empty() ? "" : " for " + printable(table.target),
             relative ? table.places.size() : table.relocations.size(), relative ? " relative" : "");
        for(const std::uint64_t place : table.places)
        {
            line(out, "  {:0{}x}", place, width);
        }
        if(relative)
        {
            continue;
        }
        line(out, "  {:<{}} {:<{}} {:<24} {}", "Offset", width, "Info", width, "Type",
             table.kind == Kind::Rela ? "Symbol value and name + addend" : "Symbol value and name");
        for(const elf::Relocation& relocation : table.relocations)
        {
            line(out, "  {:0{}x} {:0{}x} {:<24} {}", relocation.offset, width, relocation.info, width,
                 elf::relocationTypeName(relocation.type, file.header().machine),
                 relocationSymbol(table, relocation, width));
        }
    }
}

void printNotes(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto tables = file.noteTables(warnings);
    if(tables.empty())
    {
        line(out, "Notes: none");
    }
    for(const elf::NoteTable& table : tables)
    {
        line(out, "Notes in {}: {}",
             table.section.empty() ? std::format("the segment at offset {:#x}", table.offset)
                                   : printable(table.section),
             table.notes.size());
        for(const elf::Note& note : table.notes)
        {
            line(out, "  {}, {}: {}", printable(note.owner), elf::noteTypeName(note, file.header().type),
                 printable(elf::noteText(note, file.header())));
            for(const std::string& detail : elf::noteDetails(note, file.header()))
            {
                line(out, "      {}", printable(detail));
            }
        }
    }
}

void printHashes(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto tables = file.hashTables(warnings);
    if(tables.empty())
    {
        line(out, "Hash tables: none");
    }
    for(const elf::HashTable& table : tables)
    {
        std::map<std::uint32_t, std::size_t> lengths;
        std::uint64_t symbols = 0;
        for(const std::uint32_t size : table.bucketSizes)
        {
            ++lengths[size];
            symbols += size;
        }
        line(out, "Hash table {}{}: {} symbols in {} buckets", printable(table.section),
             table.gnu ? " (GNU)" : "", symbols, table.bucketSizes.size());
        for(const auto& [length, count] : lengths)
        {
            line(out, "  buckets with {} symbols: {}", length, count);
        }
    }
}

std::string_view callTime(elf::FunctionArray::Kind kind)
{
    using Kind = elf::FunctionArray::Kind;
    if(kind == Kind::PreInit)
    {
        return "before the libraries start";
    }
    return kind == Kind::Init ? "at the start" : "at the end, from the last one,";
}

void printFunctionArrays(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto arrays = file.functionArrays(warnings);
    if(arrays.empty())
    {
        line(out, "Functions called at the start and at the end: none");
    }
    const int width = addressWidth(file);
    for(const elf::FunctionArray& array : arrays)
    {
        line(out, "Functions called {} in {}: {}", callTime(array.kind), printable(array.section),
             array.functions.size());
        for(const elf::FunctionArray::Function& function : array.functions)
        {
            line(out, "  {:0{}x}: {:0{}x} {}", function.place, width, function.address, width,
                 printable(function.name));
        }
    }
}

void printAttributes(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    using Scope = elf::AttributeGroup::Scope;
    const auto groups = file.attributes(warnings);
    if(groups.empty())
    {
        line(out, "Attributes: none");
    }
    for(const elf::AttributeGroup& group : groups)
    {
        std::string indexes;
        for(const std::uint64_t index : group.indexes)
        {
            indexes += " " + std::to_string(index);
        }
        const std::string_view scope = group.scope == Scope::Section ? " for sections" : " for symbols";
        line(out, "Attributes in {} by {}{}{}: {}", printable(group.section), printable(group.vendor),
             group.scope == Scope::File ? "" : scope, indexes, group.attributes.size());
        for(const elf::Attribute& attribute : group.attributes)
        {
            line(out, "  {}", printable(elf::attributeText(attribute, group.vendor, file.header().machine)));
        }
    }
}

/// Returns whether the file follows all rules.
bool printViolations(const ElfDecoder& file, std::ostream& out, Warnings& warnings)
{
    const auto violations = elf::checkFile(file, warnings);
    line(out, "Rules of the System V ABI that are not followed: {}", violations.size());
    for(const elf::Violation& violation : violations)
    {
        const std::string others =
            violation.count > 1 ? std::format(" and {} more", violation.count - 1) : "";
        line(out, "  {}: {}{}{}{}", violation.chapter, violation.problem, violation.place.empty() ? "" : ": ",
             printable(violation.place), others);
    }
    return violations.empty();
}

/// The sections with a name, or the one with a number.
std::vector<const elf::Section*> findSections(const ElfDecoder& file, const std::string& wanted)
{
    std::vector<const elf::Section*> result;
    for(const elf::Section& section : file.sections())
    {
        if(section.name == wanted)
        {
            result.push_back(&section);
        }
    }
    std::size_t number = 0;
    const char* const end = wanted.data() + wanted.size();
    const auto parsed = std::from_chars(wanted.data(), end, number);
    if(result.empty() && parsed.ec == std::errc() && parsed.ptr == end && number < file.sections().size())
    {
        result.push_back(&file.sections()[number]);
    }
    return result;
}

/// Shows the content of the chosen sections with `show`.
template <typename Show>
void printContent(const ElfDecoder& file, const std::vector<std::string>& chosen, std::string_view title,
                  std::ostream& out, Warnings& warnings, Show show)
{
    for(const std::string& wanted : chosen)
    {
        const auto sections = findSections(file, wanted);
        if(sections.empty())
        {
            warnings.push_back(std::format("there is no section \"{}\"", wanted));
        }
        for(const elf::Section* section : sections)
        {
            const auto content = file.unpackedContent(*section, warnings);
            if(!content)
            {
                continue;
            }
            line(out, "{} {}: {} bytes{}", title, printable(section->name), content->bytes.size(),
                 content->unpacked != nullptr ? std::format(", {} in the file", section->size) : "");
            show(*section, content->bytes);
        }
    }
}

void printHex(const ElfDecoder& file, const Options& options, std::ostream& out, Warnings& warnings)
{
    printContent(file, options.hexSections, "Content of", out, warnings,
                 [&](const elf::Section& section, elf::Bytes bytes)
                 {
                     out << hexText(bytes, section.address);
                 });
}

void printStrings(const ElfDecoder& file, const Options& options, std::ostream& out, Warnings& warnings)
{
    printContent(file, options.textSections, "Strings in", out, warnings,
                 [&](const elf::Section& /*section*/, elf::Bytes bytes)
                 {
                     // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are shown as
                     // characters
                     const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                     std::size_t start = 0;
                     while(start < text.size())
                     {
                         const std::size_t end = std::min(text.find('\0', start), text.size());
                         if(end != start)
                         {
                             line(out, "  [{:6x}] {}", start, printable(text.substr(start, end - start)));
                         }
                         start = end + 1;
                     }
                 });
}

void printDump(const ElfDecoder& file, std::ostream& out, Warnings& /*warnings*/)
{
    const elf::Bytes content = file.content();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are shown as characters
    out << dumpText({reinterpret_cast<const char*>(content.data()), content.size()});
}

/// Puts an empty line between the parts.
class Separator
{
public:
    explicit Separator(std::ostream& out)
        : m_out(out)
    {
    }

    void next()
    {
        m_out << (m_first ? "" : "\n");
        m_first = false;
    }

private:
    std::ostream& m_out;
    bool m_first = true;
};

struct Part
{
    bool Options::*chosen;
    void (*print)(const ElfDecoder&, std::ostream&, Warnings&);
};

constexpr auto parts = std::to_array<Part>({
    {&Options::dump, printDump},
    {&Options::header, printHeader},
    {&Options::segments, printSegments},
    {&Options::sections, printSections},
    {&Options::groups, printGroups},
    {&Options::symbols, printSymbols},
    {&Options::dynamic, printDynamic},
    {&Options::relocations, printRelocations},
    {&Options::notes, printNotes},
    {&Options::hashes, printHashes},
    {&Options::functionArrays, printFunctionArrays},
    {&Options::attributes, printAttributes},
});

} // namespace

bool showsParts(const Options& options)
{
    return options.check || !options.debugParts.empty() || !options.hexSections.empty() ||
           !options.textSections.empty() ||
           std::ranges::any_of(parts,
                               [&](const Part& part)
                               {
                                   return options.*part.chosen;
                               });
}

void printArchive(const elf::Archive& archive, std::ostream& out)
{
    line(out, "Members: {}{}", archive.members().size(),
         archive.isThin() ? ", their content is in other files" : "");
    if(!archive.members().empty())
    {
        line(out, "  {:<10} {:<10} {:<6} Name", "Offset", "Size", "Mode");
    }
    for(const elf::ArchiveMember& member : archive.members())
    {
        line(out, "  {:#010x} {:<10} {:<6o} {}", member.offset, member.size, member.mode,
             printable(member.name));
    }
    line(out, "Symbol index: {}", archive.symbols().size());
    for(const elf::ArchiveSymbol& symbol : archive.symbols())
    {
        const elf::ArchiveMember* const member = archive.findMember(symbol.member);
        line(out, "  {} in {}", printable(symbol.name),
             member != nullptr ? printable(member->name) : "<corrupt>");
    }
}

bool print(const ElfDecoder& file, const Options& options, std::ostream& out, Warnings& warnings)
{
    Separator separator(out);
    for(const Part& part : parts)
    {
        if(options.*part.chosen)
        {
            separator.next();
            part.print(file, out, warnings);
        }
    }
    if(!options.hexSections.empty())
    {
        separator.next();
        printHex(file, options, out, warnings);
    }
    if(!options.textSections.empty())
    {
        separator.next();
        printStrings(file, options, out, warnings);
    }
    if(!options.debugParts.empty())
    {
        separator.next();
        printDebug(file, options, out, warnings);
    }
    if(!options.check)
    {
        return true;
    }
    separator.next();
    return printViolations(file, out, warnings);
}

} // namespace app
