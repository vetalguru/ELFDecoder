#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>

#include "dynamic.h"
#include "elfdecoder.h"
#include "image.h"

namespace elf
{

struct Version
{
    std::string_view name;
    /// Defined by this file, not needed from another one.
    bool defined = false;
};

/// GNU symbol versions by their numbers.
using Versions = std::unordered_map<std::uint16_t, Version>;

/// Versions from the sections of a file.
Versions readVersions(const Image& image, Warnings& warnings);

/// Versions from the dynamic segment, for a file without sections.
Versions readVersions(const Image& image, const DynamicTable& dynamic, Warnings& warnings);

} // namespace elf
