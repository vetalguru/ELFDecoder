#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "elfdecoder.h"

namespace elf
{

/// A rule of the standard that a file does not follow.
struct Violation
{
    /// Chapter of the System V ABI with the rule.
    std::string_view chapter;
    /// What is wrong.
    std::string_view problem;
    /// The first place with the problem. Empty if it is about the whole file.
    std::string place;
    /// Number of places.
    std::uint64_t count = 0;
};

/// Compares a file with the rules of the System V ABI, version 4.3. Problems with decoding the tables are
/// appended to `warnings`.
///
/// Rules that only the program that made the file could follow, like how symbols are resolved, are not
/// checked. The GNU hash table counts as a hash table, although the standard has only its own.
std::vector<Violation> checkFile(const ElfDecoder& file, Warnings& warnings);

} // namespace elf
