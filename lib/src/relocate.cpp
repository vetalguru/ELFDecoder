#include "relocate.h"

#include <algorithm>
#include <array>
#include <utility>

namespace elf
{

namespace
{

enum class Action : std::uint8_t
{
    /// Symbol + addend.
    Set,
    /// Only the addend: the address that the file was linked to is already in it.
    SetAddend,
    /// Symbol + addend - place.
    SetDistance,
    /// These two change the number that is there. Machines that make code shorter when they link it write the
    /// distance between two symbols with them.
    Add,
    Subtract,
};

/// Stands in place of a size for a number in the LEB128 encoding.
constexpr std::uint8_t leb128 = 0;
/// The lowest 6 bits of a byte.
constexpr std::uint8_t sixBits = 6;

struct Rule
{
    std::uint16_t machine;
    std::uint16_t type;
    Action action;
    std::uint8_t size;
};

// Offsets in thread-local storage are handled like addresses.
constexpr auto rules = std::to_array<Rule>({
    {machine::sparc, 3, Action::Set, 4},
    {machine::sparc, 6, Action::SetDistance, 4},
    {machine::sparc, 22, Action::SetAddend, 4},
    {machine::sparc, 23, Action::Set, 4},
    {machine::sparc, 76, Action::Set, 4},
    {machine::i386, 1, Action::Set, 4},
    {machine::i386, 2, Action::SetDistance, 4},
    {machine::i386, 6, Action::Set, 4},
    {machine::i386, 8, Action::SetAddend, 4},
    {machine::i386, 32, Action::Set, 4},
    {machine::i386, 36, Action::Set, 4},
    {machine::m68k, 1, Action::Set, 4},
    {machine::m68k, 4, Action::SetDistance, 4},
    {machine::m68k, 22, Action::SetAddend, 4},
    {machine::m68k, 41, Action::Set, 4},
    {machine::mips, 2, Action::Set, 4},
    {machine::mips, 3, Action::Set, 4},
    {machine::mips, 18, Action::Set, 8},
    {machine::mips, 39, Action::Set, 4},
    {machine::mips, 41, Action::Set, 8},
    {machine::mips, 248, Action::SetDistance, 4},
    // Two steps of 64-bit MIPS: the second one makes the number 8 bytes long.
    {machine::mips, 18U << 8U | 3U, Action::Set, 8},
    {machine::paRisc, 1, Action::Set, 4},
    {machine::paRisc, 65, Action::Set, 4},
    {machine::paRisc, 80, Action::Set, 8},
    {machine::paRisc, 244, Action::Set, 4},
    {machine::ppc, 1, Action::Set, 4},
    {machine::ppc, 20, Action::Set, 4},
    {machine::ppc, 22, Action::SetAddend, 4},
    {machine::ppc, 24, Action::Set, 4},
    {machine::ppc, 26, Action::SetDistance, 4},
    {machine::ppc, 78, Action::Set, 4},
    {machine::ppc64, 1, Action::Set, 4},
    {machine::ppc64, 20, Action::Set, 8},
    {machine::ppc64, 22, Action::SetAddend, 8},
    {machine::ppc64, 26, Action::SetDistance, 4},
    {machine::ppc64, 38, Action::Set, 8},
    {machine::ppc64, 43, Action::Set, 8},
    {machine::ppc64, 44, Action::SetDistance, 8},
    {machine::ppc64, 78, Action::Set, 8},
    {machine::s390, 4, Action::Set, 4},
    {machine::s390, 5, Action::SetDistance, 4},
    {machine::s390, 12, Action::SetAddend, 8},
    {machine::s390, 22, Action::Set, 8},
    {machine::s390, 23, Action::SetDistance, 8},
    {machine::s390, 52, Action::Set, 4},
    {machine::s390, 53, Action::Set, 8},
    {machine::arm, 2, Action::Set, 4},
    {machine::arm, 3, Action::SetDistance, 4},
    {machine::arm, 21, Action::Set, 4},
    {machine::arm, 23, Action::SetAddend, 4},
    {machine::arm, 38, Action::Set, 4},
    {machine::arm, 106, Action::Set, 4},
    {machine::sh, 1, Action::Set, 4},
    {machine::sh, 2, Action::SetDistance, 4},
    {machine::sh, 146, Action::Set, 4},
    {machine::sh, 150, Action::Set, 4},
    {machine::sh, 165, Action::SetAddend, 4},
    {machine::sparcV9, 3, Action::Set, 4},
    {machine::sparcV9, 6, Action::SetDistance, 4},
    {machine::sparcV9, 22, Action::SetAddend, 8},
    {machine::sparcV9, 23, Action::Set, 4},
    {machine::sparcV9, 32, Action::Set, 8},
    {machine::sparcV9, 46, Action::SetDistance, 8},
    {machine::sparcV9, 54, Action::Set, 8},
    {machine::sparcV9, 77, Action::Set, 8},
    {machine::amd64, 1, Action::Set, 8},
    {machine::amd64, 2, Action::SetDistance, 4},
    {machine::amd64, 6, Action::Set, 8},
    {machine::amd64, 8, Action::SetAddend, 8},
    {machine::amd64, 10, Action::Set, 4},
    {machine::amd64, 11, Action::Set, 4},
    {machine::amd64, 17, Action::Set, 8},
    {machine::amd64, 21, Action::Set, 4},
    {machine::amd64, 24, Action::SetDistance, 8},
    {machine::aarch64, 1, Action::Set, 4},
    {machine::aarch64, 3, Action::SetDistance, 4},
    {machine::aarch64, 183, Action::SetAddend, 4},
    {machine::aarch64, 257, Action::Set, 8},
    {machine::aarch64, 258, Action::Set, 4},
    {machine::aarch64, 260, Action::SetDistance, 8},
    {machine::aarch64, 261, Action::SetDistance, 4},
    {machine::aarch64, 1025, Action::Set, 8},
    {machine::aarch64, 1027, Action::SetAddend, 8},
    {machine::arcCompact2, 4, Action::Set, 4},
    {machine::arcCompact2, 49, Action::SetDistance, 4},
    // R_ARC_RELATIVE is not here: the address is already in its place, the addend is not used.
    {machine::arcCompact2, 67, Action::Set, 4},
    {machine::riscV, 1, Action::Set, 4},
    {machine::riscV, 2, Action::Set, 8},
    {machine::riscV, 3, Action::SetAddend, 8},
    {machine::riscV, 8, Action::Set, 4},
    {machine::riscV, 9, Action::Set, 8},
    {machine::riscV, 33, Action::Add, 1},
    {machine::riscV, 34, Action::Add, 2},
    {machine::riscV, 35, Action::Add, 4},
    {machine::riscV, 36, Action::Add, 8},
    {machine::riscV, 37, Action::Subtract, 1},
    {machine::riscV, 38, Action::Subtract, 2},
    {machine::riscV, 39, Action::Subtract, 4},
    {machine::riscV, 40, Action::Subtract, 8},
    {machine::riscV, 52, Action::Subtract, sixBits},
    {machine::riscV, 53, Action::Set, sixBits},
    {machine::riscV, 54, Action::Set, 1},
    {machine::riscV, 55, Action::Set, 2},
    {machine::riscV, 56, Action::Set, 4},
    {machine::riscV, 57, Action::SetDistance, 4},
    {machine::riscV, 60, Action::Set, leb128},
    {machine::riscV, 61, Action::Subtract, leb128},
    {machine::loongArch, 1, Action::Set, 4},
    {machine::loongArch, 2, Action::Set, 8},
    {machine::loongArch, 3, Action::SetAddend, 8},
    {machine::loongArch, 8, Action::Set, 4},
    {machine::loongArch, 9, Action::Set, 8},
    {machine::loongArch, 47, Action::Add, 1},
    {machine::loongArch, 48, Action::Add, 2},
    {machine::loongArch, 50, Action::Add, 4},
    {machine::loongArch, 51, Action::Add, 8},
    {machine::loongArch, 52, Action::Subtract, 1},
    {machine::loongArch, 53, Action::Subtract, 2},
    {machine::loongArch, 55, Action::Subtract, 4},
    {machine::loongArch, 56, Action::Subtract, 8},
    {machine::loongArch, 99, Action::SetDistance, 4},
    {machine::loongArch, 105, Action::Add, sixBits},
    {machine::loongArch, 106, Action::Subtract, sixBits},
    {machine::loongArch, 107, Action::Add, leb128},
    {machine::loongArch, 108, Action::Subtract, leb128},
    {machine::loongArch, 109, Action::SetDistance, 8},
    {machine::alpha, 1, Action::Set, 4},
    {machine::alpha, 2, Action::Set, 8},
    {machine::alpha, 10, Action::SetDistance, 4},
    {machine::alpha, 11, Action::SetDistance, 8},
    {machine::alpha, 27, Action::SetAddend, 8},
    {machine::alpha, 33, Action::Set, 8},
});

/// A number in the content that can be changed.
class Field
{
public:
    Field(ByteOrder order, std::span<std::uint8_t> bytes, std::uint8_t size)
        : m_order(order)
        , m_size(size)
        , m_bytes(bytes)
    {
        if(size == leb128)
        {
            const auto end = std::ranges::find_if(bytes,
                                                  [](std::uint8_t byte)
                                                  {
                                                      return (byte & 0x80U) == 0;
                                                  });
            m_isWhole = end != bytes.end();
            m_bytes = bytes.first(static_cast<std::size_t>(end - bytes.begin()) + (m_isWhole ? 1 : 0));
            return;
        }
        const std::size_t bytesNeeded = size == sixBits ? 1 : size;
        m_isWhole = bytes.size() >= bytesNeeded;
        m_bytes = bytes.first(m_isWhole ? bytesNeeded : 0);
    }

    /// False if a part of it is outside of the content.
    [[nodiscard]] bool isWhole() const { return m_isWhole; }

    [[nodiscard]] std::uint64_t read() const
    {
        std::uint64_t result = 0;
        for(std::size_t i = m_bytes.size(); i-- > 0;)
        {
            result = result << shift() | (m_bytes[position(i)] & mask());
        }
        return result;
    }

    void write(std::uint64_t value)
    {
        for(std::size_t i = 0; i < m_bytes.size(); ++i)
        {
            std::uint8_t& byte = m_bytes[position(i)];
            byte = static_cast<std::uint8_t>((byte & ~mask()) | (value & mask()));
            value >>= shift();
        }
    }

private:
    [[nodiscard]] unsigned shift() const { return m_size == leb128 ? 7 : 8; }
    [[nodiscard]] unsigned mask() const
    {
        const unsigned mask = m_size == leb128 ? 0x7f : 0xff;
        return m_size == sixBits ? 0x3f : mask;
    }
    /// Place of a byte, counted from the lowest one.
    [[nodiscard]] std::size_t position(std::size_t index) const
    {
        return m_order == ByteOrder::Big && m_size != leb128 ? m_bytes.size() - 1 - index : index;
    }

    ByteOrder m_order;
    std::uint8_t m_size;
    std::span<std::uint8_t> m_bytes;
    bool m_isWhole = false;
};

std::uint64_t signExtend(std::uint64_t value, std::uint8_t size)
{
    return size == 4 ? static_cast<std::uint64_t>(std::int64_t{static_cast<std::int32_t>(value)}) : value;
}

const Rule* findRule(std::uint16_t machine, std::uint32_t type)
{
    // The rules are sorted.
    const auto key = [](const Rule& rule)
    {
        return std::pair<std::uint32_t, std::uint32_t>(rule.machine, rule.type);
    };
    static constexpr bool sorted =
        std::ranges::is_sorted(rules, {},
                               [](const Rule& rule)
                               {
                                   return std::uint32_t{rule.machine} << 16U | rule.type;
                               });
    static_assert(sorted);
    const std::pair<std::uint32_t, std::uint32_t> wanted(machine, type);
    const auto* const rule = std::ranges::lower_bound(rules, wanted, {}, key);
    return rule != rules.end() && key(*rule) == wanted ? rule : nullptr;
}

} // namespace

Relocator::Relocator(const Image& image, std::vector<RelocationTable> tables)
    : m_order(image.header().byteOrder)
    , m_machine(image.header().machine)
    , m_relocatable(image.header().type == file_type::relocatable)
    , m_tables(std::move(tables))
{
    for(const RelocationTable& table : m_tables)
    {
        // Relocations that a linker left in a program for information are already applied.
        const Section* source = image.findSection(table.sectionIndex);
        if(!m_relocatable && source != nullptr && (source->flags & section_flag::alloc) == 0)
        {
            continue;
        }
        const std::uint32_t section = m_relocatable ? table.targetIndex : 0;
        for(const Relocation& relocation : table.relocations)
        {
            m_items.push_back({.section = section, .table = &table, .relocation = &relocation});
        }
    }
    // Several relocations for the same place have to stay in their order.
    std::ranges::stable_sort(m_items, {},
                             [](const Item& item)
                             {
                                 return std::pair(item.section, item.relocation->offset);
                             });
}

std::span<const Relocator::Item> Relocator::find(std::uint32_t section, std::uint64_t start,
                                                 std::uint64_t size) const
{
    section = m_relocatable ? section : 0;
    const auto first = std::ranges::partition_point(
        m_items,
        [&](const Item& item)
        {
            return std::pair(item.section, item.relocation->offset) < std::pair(section, start);
        });
    const auto last = std::ranges::partition_point(first, m_items.end(),
                                                   [&](const Item& item)
                                                   {
                                                       return item.section == section &&
                                                              item.relocation->offset - start < size;
                                                   });
    return {first, last};
}

const Symbol* Relocator::findSymbol(std::uint32_t section, std::uint64_t place) const
{
    for(const Item& item : find(section, place, 1))
    {
        if(const Symbol* symbol = item.table->findSymbol(*item.relocation))
        {
            return symbol;
        }
    }
    return nullptr;
}

void Relocator::apply(std::uint32_t section, std::uint64_t address, std::span<std::uint8_t> content) const
{
    for(const Item& item : find(section, address, content.size()))
    {
        const Relocation& relocation = *item.relocation;
        const Rule* rule = findRule(m_machine, relocation.type);
        if(rule == nullptr)
        {
            continue;
        }
        Field field(m_order, content.subspan(static_cast<std::size_t>(relocation.offset - address)),
                    rule->size);
        if(!field.isWhole())
        {
            continue;
        }
        const Symbol* symbol = item.table->findSymbol(relocation);
        const std::uint64_t addend = item.table->kind == RelocationTable::Kind::Rela
                                         ? static_cast<std::uint64_t>(relocation.addend)
                                         : signExtend(field.read(), rule->size);
        const std::uint64_t value = (symbol != nullptr ? symbol->value : 0) + addend;
        switch(rule->action)
        {
        case Action::Set:
            field.write(value);
            break;
        case Action::SetAddend:
            field.write(addend);
            break;
        case Action::SetDistance:
            field.write(value - relocation.offset);
            break;
        case Action::Add:
            field.write(field.read() + value);
            break;
        case Action::Subtract:
            field.write(field.read() - value);
            break;
        }
    }
}

} // namespace elf
