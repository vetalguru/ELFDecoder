#include "attributes.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <stdexcept>

#include "elfdecoder.h"
#include "image.h"

namespace elf
{

namespace
{

constexpr std::uint32_t mipsRegisters = 0x70000006;
constexpr std::uint32_t mipsOptions = 0x7000000d;
constexpr std::uint32_t mipsAbiFlags = 0x7000002a;

/// Section types of the attributes, which depend on the machine.
bool hasAttributes(const Section& section, std::uint16_t machine)
{
    if(machine == machine::mips &&
       (section.type == mipsRegisters || section.type == mipsOptions || section.type == mipsAbiFlags))
    {
        return true;
    }
    constexpr std::uint32_t gnuAttributes = 0x6ffffff5;
    constexpr std::uint32_t arcAttributes = 0x70000001;
    constexpr std::uint32_t processorAttributes = 0x70000003;
    const bool isArc = machine == machine::arcCompact || machine == machine::arcCompact2;
    const bool others = machine == machine::arm || machine == machine::riscV || machine == machine::tiC6000 ||
                        machine == machine::msp430 || machine == machine::aarch64;
    return section.type == gnuAttributes || (section.type == arcAttributes && isArc) ||
           (section.type == processorAttributes && others);
}

/// Whether the value of a tag is a text. A reader has to know it also for tags that it does not know. Mostly
/// the odd ones are, but some vendors decide it one by one for the first tags.
bool isTextTag(std::uint64_t tag, std::string_view vendor)
{
    struct Rule
    {
        std::string_view vendor;
        std::uint64_t end;
        std::array<std::uint64_t, 3> texts;
    };
    static constexpr auto rules = std::to_array<Rule>({
        {"aeabi", 32, {4, 5}},
        {"c6xabi", 32, {}},
        {"ARC", 21, {7, 16, 17}},
    });
    const auto* const rule = std::ranges::find(rules, vendor, &Rule::vendor);
    return rule != rules.end() && tag < rule->end ? std::ranges::find(rule->texts, tag) != rule->texts.end()
                                                  : tag % 2 != 0;
}

Attribute readAttribute(ByteReader& reader, std::string_view vendor)
{
    // It has a number and a text.
    constexpr std::uint64_t compatibility = 32;
    Attribute attribute;
    attribute.tag = reader.uleb128();
    const bool isText = isTextTag(attribute.tag, vendor);
    if(!isText)
    {
        attribute.number = reader.uleb128();
    }
    if(isText || (attribute.tag == compatibility && vendor != "riscv"))
    {
        attribute.text = reader.text();
    }
    return attribute;
}

/// One part with its size in front, which includes the size itself and `before` bytes in front of it.
ByteReader takePart(const Image& image, ByteReader& reader, std::size_t before)
{
    const std::size_t size = reader.u32();
    if(size < before + 4)
    {
        throw std::out_of_range("a part is shorter than its header");
    }
    return image.reader(reader.take(size - before - 4));
}

void readVendor(const Image& image, ByteReader reader, std::string_view section,
                std::vector<AttributeGroup>& groups)
{
    const std::string_view vendor = reader.text();
    while(reader.remaining() > 0)
    {
        AttributeGroup group;
        group.section = section;
        group.vendor = vendor;
        const std::uint8_t scope = reader.u8();
        ByteReader part = takePart(image, reader, 1);
        if(scope < 1 || scope > 3)
        {
            continue;
        }
        group.scope = static_cast<AttributeGroup::Scope>(scope);
        if(group.scope != AttributeGroup::Scope::File)
        {
            for(std::uint64_t index = part.uleb128(); index != 0; index = part.uleb128())
            {
                group.indexes.push_back(index);
            }
        }
        while(part.remaining() > 0)
        {
            group.attributes.push_back(readAttribute(part, vendor));
        }
        groups.push_back(std::move(group));
    }
}

/// 64-bit ARM has a format of its own: one list for each vendor, and its header says whether the values are
/// texts.
AttributeGroup readArm64Vendor(ByteReader reader, std::string_view section)
{
    AttributeGroup group{.section = section, .vendor = reader.text(), .indexes = {}, .attributes = {}};
    // Whether a linker may ignore the list.
    reader.u8();
    const bool isText = reader.u8() != 0;
    while(reader.remaining() > 0)
    {
        Attribute attribute;
        attribute.tag = reader.uleb128();
        if(isText)
        {
            attribute.text = reader.text();
        }
        else
        {
            attribute.number = reader.uleb128();
        }
        group.attributes.push_back(attribute);
    }
    return group;
}

/// The build attributes of ARM, RISC-V and GNU. Returns false if they have an unknown version.
bool readBuildAttributes(const Image& image, ByteReader reader, std::string_view section,
                         std::uint16_t machine, std::vector<AttributeGroup>& groups)
{
    if(reader.u8() != 'A')
    {
        return false;
    }
    while(reader.remaining() > 0)
    {
        const ByteReader part = takePart(image, reader, 0);
        if(machine == machine::aarch64)
        {
            groups.push_back(readArm64Vendor(part, section));
        }
        else
        {
            readVendor(image, part, section, groups);
        }
    }
    return true;
}

void addNumber(AttributeGroup& group, std::uint64_t number)
{
    Attribute attribute;
    attribute.tag = group.attributes.size();
    attribute.number = number;
    group.attributes.push_back(attribute);
}

AttributeGroup readMipsFlags(ByteReader reader, std::string_view section)
{
    AttributeGroup group{
        .section = section, .vendor = mips_vendor::abiFlags, .indexes = {}, .attributes = {}};
    addNumber(group, reader.u16());
    for(int i = 0; i < 6; ++i)
    {
        addNumber(group, reader.u8());
    }
    for(int i = 0; i < 4; ++i)
    {
        addNumber(group, reader.u32());
    }
    return group;
}

/// Bits for the registers that the code uses, and the value of the global pointer.
AttributeGroup readMipsRegisters(ByteReader reader, std::string_view section, bool wide)
{
    AttributeGroup group{
        .section = section, .vendor = mips_vendor::registers, .indexes = {}, .attributes = {}};
    addNumber(group, reader.u32());
    reader.take(wide ? 4 : 0);
    for(int i = 0; i < 4; ++i)
    {
        addNumber(group, reader.u32());
    }
    addNumber(group, wide ? reader.u64() : reader.u32());
    return group;
}

/// A list of options. Only the kind with the registers is in use. The linker keeps one for each object file:
/// together they say what the whole file uses.
void readMipsOptions(const Image& image, ByteReader reader, std::string_view section,
                     std::vector<AttributeGroup>& groups)
{
    constexpr std::size_t headerSize = 8;
    constexpr std::uint8_t registers = 1;
    std::optional<AttributeGroup> all;
    while(reader.remaining() >= headerSize)
    {
        const std::uint8_t kind = reader.u8();
        const std::size_t size = reader.u8();
        reader.take(6);
        if(size < headerSize)
        {
            throw std::out_of_range("an option is shorter than its header");
        }
        const ByteReader option = image.reader(reader.take(size - headerSize));
        if(kind != registers)
        {
            continue;
        }
        const AttributeGroup next = readMipsRegisters(option, section, image.is64());
        if(!all)
        {
            all = next;
            continue;
        }
        constexpr std::size_t masks = 5;
        for(std::size_t i = 0; i < masks; ++i)
        {
            all->attributes[i].number =
                all->attributes[i].number.value_or(0) | next.attributes[i].number.value_or(0);
        }
    }
    if(all)
    {
        groups.push_back(std::move(*all));
    }
}

} // namespace

std::vector<AttributeGroup> ElfDecoder::attributes(Warnings& warnings) const
{
    const Image image(*this);
    Budget budget(content().size());
    std::vector<AttributeGroup> groups;
    for(const Section& section : m_sections)
    {
        // The two old tables of MIPS have one entry of this size.
        const bool single = section.type == mipsRegisters || section.type == mipsAbiFlags;
        constexpr std::size_t mipsEntrySize = 24;
        const Bytes data = hasAttributes(section, m_header.machine)
                               ? image.table(section, single ? mipsEntrySize : 1, warnings)
                               : Bytes();
        if(data.empty() || !budget.take(data.size()))
        {
            continue;
        }
        try
        {
            const ByteReader reader = image.reader(data);
            switch(section.type)
            {
            case mipsRegisters:
                groups.push_back(readMipsRegisters(reader, section.name, false));
                break;
            case mipsOptions:
                readMipsOptions(image, reader, section.name, groups);
                break;
            case mipsAbiFlags:
                groups.push_back(readMipsFlags(reader, section.name));
                break;
            default:
                if(!readBuildAttributes(image, reader, section.name, m_header.machine, groups))
                {
                    warnings.push_back(
                        std::format("the attributes in \"{}\" have an unknown version", section.name));
                }
            }
        }
        catch(const std::out_of_range&)
        {
            warnings.push_back(std::format("the attributes in \"{}\" are damaged", section.name));
        }
    }
    return groups;
}

} // namespace elf
