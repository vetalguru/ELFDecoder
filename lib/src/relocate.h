#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "elfdecoder.h"
#include "image.h"

namespace elf
{

/// Changes parts of a file as its relocations say, for a program that is loaded where it was linked to. In a
/// relocatable file all sections are at address 0.
///
/// Only the relocations are known that data needs: they write a whole number. The others, for machine code,
/// are left out.
class Relocator
{
public:
    Relocator(const Image& image, std::vector<RelocationTable> tables);
    // The items point into the tables.
    Relocator(const Relocator&) = delete;
    Relocator& operator=(const Relocator&) = delete;
    Relocator(Relocator&&) = delete;
    Relocator& operator=(Relocator&&) = delete;
    ~Relocator() = default;

    /// `section` is the index of the section with this content, or 0 if it is not known. `address` is where
    /// the content is: an address, or 0 for a section of a relocatable file.
    void apply(std::uint32_t section, std::uint64_t address, std::span<std::uint8_t> content) const;

    /// The symbol of the relocation at a place, or nullptr.
    [[nodiscard]] const Symbol* findSymbol(std::uint32_t section, std::uint64_t place) const;

private:
    struct Item
    {
        /// The section to change, 0 if the places are addresses.
        std::uint32_t section;
        const RelocationTable* table;
        const Relocation* relocation;
    };

    /// The relocations from one place up to another one.
    [[nodiscard]] std::span<const Item> find(std::uint32_t section, std::uint64_t start,
                                             std::uint64_t size) const;

    ByteOrder m_order;
    std::uint16_t m_machine;
    bool m_relocatable;
    std::vector<RelocationTable> m_tables;
    /// Sorted by section and place.
    std::vector<Item> m_items;
};

} // namespace elf
