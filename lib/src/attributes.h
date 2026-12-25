#pragma once

#include <string_view>

/// Names for tables that are shown like attributes, in place of a vendor.
namespace elf::mips_vendor
{

inline constexpr std::string_view abiFlags = "MIPS ABI flags";
inline constexpr std::string_view registers = "MIPS register information";

} // namespace elf::mips_vendor
