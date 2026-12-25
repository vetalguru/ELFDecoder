#pragma once

#include <cstdint>

#include "elfdecoder.h"

namespace elf
{

/// The checksum of Zstandard data: XXH64 with the seed 0.
std::uint64_t xxHash64(Bytes data);

} // namespace elf
