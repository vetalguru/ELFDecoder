#pragma once

#include <ostream>

#include "elfarchive.h"
#include "elfdecoder.h"
#include "options.h"

namespace app
{

/// Shows the chosen parts of a file. Problems that are found on the way are appended to `warnings`.
/// Returns false if the file was to be checked and does not follow the rules of the standard.
bool print(const elf::ElfDecoder& file, const Options& options, std::ostream& out, elf::Warnings& warnings);

/// Whether any part of an ELF file is chosen, and not only a list of the members of an archive.
bool showsParts(const Options& options);

/// Members and symbol index of an archive.
void printArchive(const elf::Archive& archive, std::ostream& out);

} // namespace app
