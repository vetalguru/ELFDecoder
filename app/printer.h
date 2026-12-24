#pragma once

#include <ostream>

#include "elfdecoder.h"
#include "options.h"

namespace app
{

/// Shows the chosen parts of a file. Problems that are found on the way are appended to `warnings`.
void print(const elf::ElfDecoder& file, const Options& options, std::ostream& out, elf::Warnings& warnings);

} // namespace app
