#pragma once

#include <optional>
#include <vector>

#include "elfdecoder.h"
#include "image.h"

namespace elf
{

/// The dynamic section, and what it refers to by addresses.
struct DynamicTable
{
    std::vector<DynamicEntry> entries;
    Bytes strings;

    /// Value of the first entry with a tag.
    [[nodiscard]] std::optional<std::uint64_t> find(std::uint64_t tag) const;
};

DynamicTable readDynamic(const Image& image, Warnings& warnings);

/// What the file has for a table that starts at the address in one entry and has the size in another one.
Bytes dynamicBytes(const Image& image, const DynamicTable& dynamic, std::uint64_t addressTag,
                   std::uint64_t sizeTag, Warnings& warnings);

} // namespace elf
