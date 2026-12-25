#pragma once

#include <cstdint>

/// Numbers from the System V ABI and its GNU extensions that decide how a file is decoded.
/// Numbers that only have a name to show are in names.cpp.
namespace elf
{

namespace file_type
{
inline constexpr std::uint16_t relocatable = 1;
inline constexpr std::uint16_t executable = 2;
inline constexpr std::uint16_t sharedObject = 3;
inline constexpr std::uint16_t core = 4;
} // namespace file_type

namespace machine
{
inline constexpr std::uint16_t sparc = 2;
inline constexpr std::uint16_t i386 = 3;
inline constexpr std::uint16_t m68k = 4;
inline constexpr std::uint16_t mips = 8;
inline constexpr std::uint16_t paRisc = 15;
inline constexpr std::uint16_t sparc32Plus = 18;
inline constexpr std::uint16_t ppc = 20;
inline constexpr std::uint16_t ppc64 = 21;
inline constexpr std::uint16_t s390 = 22;
inline constexpr std::uint16_t arm = 40;
inline constexpr std::uint16_t sh = 42;
inline constexpr std::uint16_t sparcV9 = 43;
inline constexpr std::uint16_t amd64 = 62;
inline constexpr std::uint16_t avr = 83;
inline constexpr std::uint16_t arcCompact = 93;
inline constexpr std::uint16_t msp430 = 105;
inline constexpr std::uint16_t tiC6000 = 140;
inline constexpr std::uint16_t aarch64 = 183;
inline constexpr std::uint16_t arcCompact2 = 195;
inline constexpr std::uint16_t amdGpu = 224;
inline constexpr std::uint16_t riscV = 243;
inline constexpr std::uint16_t loongArch = 258;
/// Not assigned by the ABI, but it is what every Alpha system uses.
inline constexpr std::uint16_t alpha = 0x9026;
} // namespace machine

namespace segment_type
{
inline constexpr std::uint32_t load = 1;
inline constexpr std::uint32_t dynamic = 2;
inline constexpr std::uint32_t interpreter = 3;
inline constexpr std::uint32_t note = 4;
inline constexpr std::uint32_t programHeaders = 6;
inline constexpr std::uint32_t threadLocal = 7;
inline constexpr std::uint32_t gnuEhFrame = 0x6474e550;
inline constexpr std::uint32_t gnuStack = 0x6474e551;
inline constexpr std::uint32_t gnuRelro = 0x6474e552;
inline constexpr std::uint32_t gnuSframe = 0x6474e554;
} // namespace segment_type

namespace section_type
{
inline constexpr std::uint32_t programBits = 1;
inline constexpr std::uint32_t symbolTable = 2;
inline constexpr std::uint32_t stringTable = 3;
inline constexpr std::uint32_t rela = 4;
inline constexpr std::uint32_t hash = 5;
inline constexpr std::uint32_t dynamic = 6;
inline constexpr std::uint32_t note = 7;
inline constexpr std::uint32_t noBits = 8;
inline constexpr std::uint32_t rel = 9;
inline constexpr std::uint32_t dynamicSymbols = 11;
inline constexpr std::uint32_t initArray = 14;
inline constexpr std::uint32_t finiArray = 15;
inline constexpr std::uint32_t preInitArray = 16;
inline constexpr std::uint32_t group = 17;
inline constexpr std::uint32_t extendedIndexes = 18;
inline constexpr std::uint32_t relr = 19;
inline constexpr std::uint32_t gnuHash = 0x6ffffff6;
inline constexpr std::uint32_t gnuVersionDefinitions = 0x6ffffffd;
inline constexpr std::uint32_t gnuVersionNeeds = 0x6ffffffe;
inline constexpr std::uint32_t gnuVersions = 0x6fffffff;
} // namespace section_type

namespace section_flag
{
inline constexpr std::uint64_t write = 0x1;
inline constexpr std::uint64_t alloc = 0x2;
inline constexpr std::uint64_t code = 0x4;
inline constexpr std::uint64_t merge = 0x10;
inline constexpr std::uint64_t strings = 0x20;
inline constexpr std::uint64_t infoLink = 0x40;
inline constexpr std::uint64_t group = 0x200;
inline constexpr std::uint64_t threadLocal = 0x400;
inline constexpr std::uint64_t compressed = 0x800;
} // namespace section_flag

namespace compression_type
{
inline constexpr std::uint32_t zlib = 1;
inline constexpr std::uint32_t zstd = 2;
} // namespace compression_type

/// Values of a section index that do not stand for a section.
namespace section_index
{
inline constexpr std::uint32_t undefined = 0;
inline constexpr std::uint32_t firstReserved = 0xff00;
inline constexpr std::uint32_t absolute = 0xfff1;
inline constexpr std::uint32_t common = 0xfff2;
/// The index did not fit and is kept elsewhere.
inline constexpr std::uint32_t extended = 0xffff;
} // namespace section_index

namespace symbol_type
{
inline constexpr std::uint8_t section = 3;
inline constexpr std::uint8_t file = 4;
inline constexpr std::uint8_t threadLocal = 6;
} // namespace symbol_type

namespace symbol_binding
{
inline constexpr std::uint8_t local = 0;
inline constexpr std::uint8_t weak = 2;
} // namespace symbol_binding

namespace dynamic_tag
{
inline constexpr std::uint64_t null = 0;
inline constexpr std::uint64_t needed = 1;
inline constexpr std::uint64_t pltRelSize = 2;
inline constexpr std::uint64_t hash = 4;
inline constexpr std::uint64_t stringTable = 5;
inline constexpr std::uint64_t symbolTable = 6;
inline constexpr std::uint64_t rela = 7;
inline constexpr std::uint64_t relaSize = 8;
inline constexpr std::uint64_t relaEntrySize = 9;
inline constexpr std::uint64_t stringTableSize = 10;
inline constexpr std::uint64_t symbolEntrySize = 11;
inline constexpr std::uint64_t init = 12;
inline constexpr std::uint64_t fini = 13;
inline constexpr std::uint64_t soName = 14;
inline constexpr std::uint64_t rPath = 15;
inline constexpr std::uint64_t rel = 17;
inline constexpr std::uint64_t relSize = 18;
inline constexpr std::uint64_t relEntrySize = 19;
inline constexpr std::uint64_t pltRel = 20;
inline constexpr std::uint64_t textRel = 22;
inline constexpr std::uint64_t jumpRel = 23;
inline constexpr std::uint64_t initArray = 25;
inline constexpr std::uint64_t finiArray = 26;
inline constexpr std::uint64_t initArraySize = 27;
inline constexpr std::uint64_t finiArraySize = 28;
inline constexpr std::uint64_t runPath = 29;
inline constexpr std::uint64_t flags = 30;
inline constexpr std::uint64_t preInitArray = 32;
inline constexpr std::uint64_t preInitArraySize = 33;
inline constexpr std::uint64_t extendedIndexes = 34;
inline constexpr std::uint64_t relrSize = 35;
inline constexpr std::uint64_t relr = 36;
inline constexpr std::uint64_t relrEntrySize = 37;
inline constexpr std::uint64_t symbolTableSize = 39;
inline constexpr std::uint64_t gnuHash = 0x6ffffef5;
inline constexpr std::uint64_t config = 0x6ffffefa;
inline constexpr std::uint64_t depAudit = 0x6ffffefb;
inline constexpr std::uint64_t audit = 0x6ffffefc;
inline constexpr std::uint64_t versions = 0x6ffffff0;
inline constexpr std::uint64_t flags1 = 0x6ffffffb;
inline constexpr std::uint64_t versionDefinitions = 0x6ffffffc;
inline constexpr std::uint64_t versionDefinitionCount = 0x6ffffffd;
inline constexpr std::uint64_t versionNeeds = 0x6ffffffe;
inline constexpr std::uint64_t versionNeedCount = 0x6fffffff;
/// For MIPS only.
inline constexpr std::uint64_t mipsSymbolCount = 0x70000011;
inline constexpr std::uint64_t auxiliary = 0x7ffffffd;
inline constexpr std::uint64_t filter = 0x7fffffff;
} // namespace dynamic_tag

/// Bit of DT_FLAGS_1 that tells a position-independent executable from a shared library.
inline constexpr std::uint64_t flags1Pie = 0x08000000;

} // namespace elf
