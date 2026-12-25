#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "elfdecoder.h"

/// Names for the numbers in an ELF file, without the prefix that they have in the standard: "LOAD" for
/// PT_LOAD. A number without a known name is shown as it is, like "0x70000001" or "RELOC_250".
namespace elf
{

std::string osAbiName(std::uint8_t osAbi, std::uint16_t machine);
std::string fileTypeName(std::uint16_t type);
std::string machineName(std::uint16_t machine);
/// What the flags in the ELF header say, which each processor defines. Empty if there are none.
std::string processorFlags(std::uint32_t flags, std::uint16_t machine);

std::string segmentTypeName(std::uint32_t type, std::uint16_t machine);
/// Three characters, like "R-X", and a number for the flags of the system or the processor.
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
/// What a note says, if it is one of the usual ones. Hexadecimal bytes for others.
std::string noteText(const Note& note, const FileHeader& header);
/// More lines for a note in a core dump: registers, mapped files and so on.
std::vector<std::string> noteDetails(const Note& note, const FileHeader& header);

/// Name and value of an attribute, like "Tag_CPU_arch: v7". The value is a number if its meaning is not
/// known.
std::string attributeText(const Attribute& attribute, std::string_view vendor, std::uint16_t machine);

} // namespace elf
