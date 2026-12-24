#pragma once

#include <cstdint>
#include <optional>

#include "dynamic.h"
#include "elfdecoder.h"
#include "image.h"

namespace elf
{

struct HashContent
{
    std::vector<std::uint32_t> bucketSizes;
    /// Number of symbols in the symbol table, as far as the hash table shows it. The GNU table does not show
    /// it if no symbol is in it.
    std::optional<std::uint64_t> symbolCount;
};

/// Reads the hash table from the standard. Nothing if it is damaged.
std::optional<HashContent> readHash(const Image& image, Bytes data);

/// Reads the hash table of GNU systems. Nothing if it is damaged.
std::optional<HashContent> readGnuHash(const Image& image, Bytes data);

} // namespace elf
