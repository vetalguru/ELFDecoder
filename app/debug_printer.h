#pragma once

#include <ostream>

#include "elfdecoder.h"
#include "options.h"

namespace app
{

/// Shows the chosen kinds of debug information.
void printDebug(const elf::ElfDecoder& file, const Options& options, std::ostream& out,
                elf::Warnings& warnings);

} // namespace app
