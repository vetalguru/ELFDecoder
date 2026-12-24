#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "elfconstants.h"

namespace elf
{

struct RelocationName
{
    std::uint32_t type;
    std::string_view name;
};

/// Name of one relocation type, or an empty string.
std::string_view findRelocationName(std::uint32_t type, std::uint16_t machine);

} // namespace elf
