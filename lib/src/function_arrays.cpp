#include <algorithm>
#include <array>
#include <format>
#include <map>

#include "dynamic.h"
#include "elfdecoder.h"
#include "image.h"
#include "relocate.h"

namespace elf
{

namespace
{

using Kind = FunctionArray::Kind;

struct ArrayType
{
    Kind kind;
    std::uint32_t sectionType;
    std::uint64_t addressTag;
    std::uint64_t sizeTag;
    std::string_view tagName;
};

constexpr std::array<ArrayType, 3> arrayTypes{{
    {Kind::PreInit, section_type::preInitArray, dynamic_tag::preInitArray, dynamic_tag::preInitArraySize,
     "DT_PREINIT_ARRAY"},
    {Kind::Init, section_type::initArray, dynamic_tag::initArray, dynamic_tag::initArraySize,
     "DT_INIT_ARRAY"},
    {Kind::Fini, section_type::finiArray, dynamic_tag::finiArray, dynamic_tag::finiArraySize,
     "DT_FINI_ARRAY"},
}};

/// Finds the name of what is at an address.
class SymbolNames
{
public:
    /// In a relocatable file every section starts at address 0, so an address needs the section with it.
    SymbolNames(const std::vector<SymbolTable>& tables, bool relocatable)
        : m_relocatable(relocatable)
    {
        for(const SymbolTable& table : tables)
        {
            for(const Symbol& symbol : table.symbols)
            {
                const bool defined = !symbol.special && symbol.section != section_index::undefined;
                if(defined && !symbol.name.empty() && symbol.type != symbol_type::section &&
                   symbol.type != symbol_type::file && !symbol.name.starts_with('$'))
                {
                    m_names.try_emplace({key(symbol.section), symbol.value}, symbol.name);
                }
            }
        }
    }

    [[nodiscard]] std::string_view find(std::uint32_t section, std::uint64_t address) const
    {
        const auto found = m_names.find({key(section), address});
        return found != m_names.end() ? found->second : std::string_view();
    }

private:
    [[nodiscard]] std::uint32_t key(std::uint32_t section) const { return m_relocatable ? section : 0; }

    bool m_relocatable;
    std::map<std::pair<std::uint32_t, std::uint64_t>, std::string_view> m_names;
};

class ArrayReader
{
public:
    ArrayReader(const ElfDecoder& file, Warnings& warnings)
        : m_image(file)
        , m_relocator(m_image, file.relocationTables(warnings))
        , m_names(file.symbolTables(warnings), file.header().type == file_type::relocatable)
    {
    }

    /// `section` is the index of the section with the array, or 0.
    void read(const ArrayType& type, std::string_view name, std::uint32_t section, std::uint64_t address,
              Bytes data)
    {
        FunctionArray array{.section = name, .kind = type.kind, .functions = {}};
        const std::size_t size = m_image.is64() ? 8 : 4;
        std::vector<std::uint8_t> content(data.begin(), data.end());
        m_relocator.apply(section, address, content);
        ByteReader reader = m_image.reader(content);
        for(std::uint64_t place = address; reader.remaining() >= size; place += size)
        {
            FunctionArray::Function function;
            function.place = place;
            function.address = reader.word();
            // A relocation says which function it is, also if it is in another file.
            const Symbol* target = m_relocator.findSymbol(section, place);
            function.name = m_names.find(target != nullptr ? target->section : 0, function.address);
            if(function.name.empty() && target != nullptr && target->type != symbol_type::section)
            {
                function.name = target->name;
            }
            array.functions.push_back(function);
        }
        arrays.push_back(std::move(array));
    }

    std::vector<FunctionArray> arrays;

private:
    Image m_image;
    Relocator m_relocator;
    SymbolNames m_names;
};

} // namespace

std::vector<FunctionArray> ElfDecoder::functionArrays(Warnings& warnings) const
{
    const Image image(*this);
    const std::size_t size = image.is64() ? 8 : 4;
    ArrayReader reader(*this, warnings);
    Budget budget(content().size());
    const auto read = [&](const ArrayType& type, std::string_view name, std::uint32_t section,
                          std::uint64_t address, Bytes data)
    {
        if(data.empty())
        {
            return;
        }
        if(!budget.take(data.size()))
        {
            warnings.push_back(
                std::format("the functions in \"{}\" are left out: they overlap with others", name));
            return;
        }
        reader.read(type, name, section, address, data);
    };
    for(std::uint32_t i = 0; i < m_sections.size(); ++i)
    {
        const Section& section = m_sections[i];
        const auto* const type = std::ranges::find(arrayTypes, section.type, &ArrayType::sectionType);
        if(type != arrayTypes.end())
        {
            read(*type, section.name, i, section.address, image.table(section, size, warnings));
        }
    }
    if(m_sections.empty())
    {
        const DynamicTable dynamic = readDynamic(image, warnings);
        for(const ArrayType& type : arrayTypes)
        {
            read(type, type.tagName, 0, dynamic.find(type.addressTag).value_or(0),
                 dynamicBytes(image, dynamic, type.addressTag, type.sizeTag, warnings));
        }
    }
    return std::move(reader.arrays);
}

} // namespace elf
