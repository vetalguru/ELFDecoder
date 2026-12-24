#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "elfdecoder.h"

/// Names for the numbers in an ELF file, without the prefix that they have in the standard: "LOAD" for
/// PT_LOAD. A number without a known name is shown as it is, like "0x70000001" or "RELOC_250".
namespace elf
{

std::string osAbiName(std::uint8_t osAbi);
std::string fileTypeName(std::uint16_t type);
std::string machineName(std::uint16_t machine);

std::string segmentTypeName(std::uint32_t type, std::uint16_t machine);
/// Three characters, like "R-X".
std::string segmentFlags(std::uint32_t flags);

std::string sectionTypeName(std::uint32_t type, std::uint16_t machine);
/// One letter for each flag, the same letters as in readelf.
std::string sectionFlags(std::uint64_t flags);
std::string compressionName(std::uint32_t type);

std::string symbolTypeName(std::uint8_t type, std::uint16_t machine);
std::string symbolBindingName(std::uint8_t binding);
std::string symbolVisibilityName(std::uint8_t visibility);
/// Index of the section of a symbol, or "UND", "ABS" or "COM".
std::string symbolSectionName(const Symbol& symbol);

std::string dynamicTagName(std::uint64_t tag, std::uint16_t machine);
/// Value of an entry of the dynamic section: text, flags, a size or an address.
std::string dynamicValueText(const DynamicEntry& entry, std::uint16_t machine);

/// Three names joined by "/" for a relocation of 64-bit MIPS that has three steps.
std::string relocationTypeName(std::uint32_t type, std::uint16_t machine);

std::string noteTypeName(const Note& note, std::uint16_t fileType);
/// What a note says, for the notes of GNU, Go and systemd. Hexadecimal bytes for others.
std::string noteText(const Note& note, const FileHeader& header);

} // namespace elf
