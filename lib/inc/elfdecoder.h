#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "elfconstants.h"

namespace elf
{

using Bytes = std::span<const std::uint8_t>;

/// What is wrong with a file that can be decoded only in part, as text for the user.
using Warnings = std::vector<std::string>;

enum class Class : std::uint8_t
{
    Elf32 = 1,
    Elf64 = 2,
};

enum class ByteOrder : std::uint8_t
{
    Little = 1,
    Big = 2,
};

struct FileHeader
{
    std::array<std::uint8_t, 16> identification{};
    Class fileClass = Class::Elf32;
    ByteOrder byteOrder = ByteOrder::Little;
    std::uint8_t osAbi = 0;
    std::uint8_t abiVersion = 0;
    std::uint16_t type = 0;
    std::uint16_t machine = 0;
    std::uint32_t version = 0;
    std::uint64_t entry = 0;
    std::uint64_t segmentsOffset = 0;
    std::uint64_t sectionsOffset = 0;
    std::uint32_t flags = 0;
    std::uint16_t headerSize = 0;
    std::uint16_t segmentEntrySize = 0;
    std::uint16_t sectionEntrySize = 0;
    /// The real numbers, also when they do not fit into the header and are kept in the first section.
    std::uint64_t segmentCount = 0;
    std::uint64_t sectionCount = 0;
    std::uint32_t sectionNamesIndex = 0;
};

/// An entry of the program header table.
struct Segment
{
    std::uint32_t type = 0;
    std::uint32_t flags = 0;
    std::uint64_t offset = 0;
    std::uint64_t virtualAddress = 0;
    std::uint64_t physicalAddress = 0;
    std::uint64_t fileSize = 0;
    std::uint64_t memorySize = 0;
    std::uint64_t alignment = 0;
};

/// An entry of the section header table.
struct Section
{
    std::string_view name;
    std::uint32_t type = 0;
    std::uint32_t link = 0;
    std::uint32_t info = 0;
    std::uint64_t flags = 0;
    std::uint64_t address = 0;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    std::uint64_t alignment = 0;
    std::uint64_t entrySize = 0;
};

/// The header in front of the content of a compressed section.
struct CompressionHeader
{
    std::uint32_t type = 0;
    std::uint64_t size = 0;
    std::uint64_t alignment = 0;
};

struct Symbol
{
    /// Name from the string table, or the name of the section for a symbol that stands for one.
    std::string_view name;
    /// GNU symbol version, empty if there is none.
    std::string_view version;
    std::uint64_t value = 0;
    std::uint64_t size = 0;
    /// Index of a section, or one of the special values if `special` is set.
    std::uint32_t section = 0;
    bool special = false;
    /// The version is the one that new programs are linked with.
    bool defaultVersion = false;
    std::uint8_t type = 0;
    std::uint8_t binding = 0;
    std::uint8_t visibility = 0;
    /// The bits of st_other that are left to the processor.
    std::uint8_t other = 0;
};

struct SymbolTable
{
    /// Section with the table. Empty if it was found through the dynamic segment.
    std::string_view section;
    std::vector<Symbol> symbols;
};

struct DynamicEntry
{
    std::uint64_t tag = 0;
    std::uint64_t value = 0;
    /// The string that the value stands for, if it stands for one: a library, a name or a path.
    std::optional<std::string_view> text;
};

struct Relocation
{
    std::uint64_t offset = 0;
    std::uint64_t info = 0;
    std::uint32_t type = 0;
    std::uint32_t symbol = 0;
    std::int64_t addend = 0;
    /// Only 64-bit SPARC has one, for R_SPARC_OLO10.
    std::int32_t secondAddend = 0;
};

struct RelocationTable
{
    enum class Kind : std::uint8_t
    {
        /// The addends are in the places to relocate.
        Rel,
        Rela,
        /// Compact table of relative relocations: only places, which are in `places`.
        Relr,
    };

    /// Section with the table. For a table found through the dynamic segment, the tag that points to it.
    std::string_view section;
    /// Section that the relocations change, if the table names one.
    std::string_view target;
    /// Indexes of these two sections, 0 if there is none.
    std::uint32_t sectionIndex = 0;
    std::uint32_t targetIndex = 0;
    Kind kind = Kind::Rela;
    std::vector<Relocation> relocations;
    std::vector<std::uint64_t> places;
    /// Table that the symbol indexes refer to, if there is one.
    std::shared_ptr<const SymbolTable> symbols;

    /// The symbol of a relocation, or nullptr if it has none or the index is wrong.
    [[nodiscard]] const Symbol* findSymbol(const Relocation& relocation) const;
};

struct Note
{
    std::string_view owner;
    std::uint32_t type = 0;
    Bytes description;
};

struct NoteTable
{
    /// Section with the notes. Empty if they were found through a segment.
    std::string_view section;
    std::uint64_t offset = 0;
    std::vector<Note> notes;
};

/// Sections that a linker keeps or drops together.
struct SectionGroup
{
    std::string_view section;
    std::string_view signature;
    std::uint32_t flags = 0;
    std::vector<std::uint32_t> members;
};

struct HashTable
{
    std::string_view section;
    /// The GNU table with a Bloom filter instead of the one from the standard.
    bool gnu = false;
    /// Symbols in each bucket.
    std::vector<std::uint32_t> bucketSizes;
};

/// Content of a section that was unpacked, or the bytes of the file if it is not compressed.
struct SectionContent
{
    Bytes bytes;
    /// Where the unpacked bytes are. Empty if they are in the file.
    std::shared_ptr<const std::vector<std::uint8_t>> unpacked;
};

/// Functions that are called when a program or a library starts or ends.
struct FunctionArray
{
    enum class Kind : std::uint8_t
    {
        /// Before the libraries are initialized. Only a program can have them.
        PreInit,
        Init,
        /// Called from the last one to the first one.
        Fini,
    };
    struct Function
    {
        /// Where the pointer is: an address, or an offset in the section of a relocatable file.
        std::uint64_t place = 0;
        /// The pointer as it is after relocation, for a program that is loaded where it was linked to.
        std::uint64_t address = 0;
        /// Empty if the file does not say it.
        std::string_view name;
    };

    /// Section with the array. For one found through the dynamic segment, the tag that points to it.
    std::string_view section;
    Kind kind = Kind::Init;
    std::vector<Function> functions;
};

/// One thing that a compiler says about the code in a file: a number, a text or both.
struct Attribute
{
    std::uint64_t tag = 0;
    std::optional<std::uint64_t> number;
    std::optional<std::string_view> text;
};

/// Attributes for a whole file, or for some sections or symbols of it.
struct AttributeGroup
{
    enum class Scope : std::uint8_t
    {
        File = 1,
        Section = 2,
        Symbol = 3,
    };

    std::string_view section;
    /// Who defines the tags: "aeabi" for ARM, "riscv", "gnu" and others.
    std::string_view vendor;
    Scope scope = Scope::File;
    /// Numbers of the sections or symbols.
    std::vector<std::uint64_t> indexes;
    std::vector<Attribute> attributes;
};

/// A file that cannot be read. The text says why.
class ReadError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/// The content of a file. Throws ReadError. Directories and devices are refused.
std::vector<std::uint8_t> readFile(const std::string& path);

/// Decodes an ELF file.
///
/// A file is untrusted: whatever is in it, decoding ends and stays inside of the file. What can be decoded of
/// a damaged file is decoded, the rest is described in warnings.
///
/// Every std::string_view and Bytes in a result points into the content of the file. It is valid as long as
/// the decoder or a copy of it has this file open.
class ElfDecoder
{
public:
    ElfDecoder() = default;
    explicit ElfDecoder(const std::string& path);

    /// Reads a file and decodes its headers. Returns false if it cannot be read or is not an ELF file, see
    /// error().
    bool open(const std::string& path);

    /// The same for the content of a file.
    bool parse(std::vector<std::uint8_t> content);

    [[nodiscard]] bool isParsed() const { return m_parsed; }
    /// Why the file could not be opened.
    [[nodiscard]] const std::string& error() const { return m_error; }
    /// What is wrong with the headers of an opened file.
    [[nodiscard]] const Warnings& warnings() const { return m_warnings; }

    [[nodiscard]] Bytes content() const;
    [[nodiscard]] const FileHeader& header() const { return m_header; }
    [[nodiscard]] const std::vector<Segment>& segments() const { return m_segments; }
    [[nodiscard]] const std::vector<Section>& sections() const { return m_sections; }

    /// Content of a section, empty if the file does not have it.
    [[nodiscard]] Bytes sectionContent(const Section& section) const;
    /// How the content of a section is compressed, if it is.
    [[nodiscard]] std::optional<CompressionHeader> compression(const Section& section) const;
    /// Content of a section, unpacked if it is compressed. Nothing if it cannot be unpacked.
    [[nodiscard]] std::optional<SectionContent> unpackedContent(const Section& section,
                                                                Warnings& warnings) const;
    /// Indexes of the sections that are inside of a segment.
    [[nodiscard]] std::vector<std::uint32_t> sectionsOf(const Segment& segment) const;

    // The tables below are decoded at each call. Problems are appended to `warnings`.

    /// Program that is started to load this one.
    [[nodiscard]] std::optional<std::string_view> interpreter(Warnings& warnings) const;
    [[nodiscard]] std::vector<SymbolTable> symbolTables(Warnings& warnings) const;
    [[nodiscard]] std::vector<DynamicEntry> dynamicEntries(Warnings& warnings) const;
    [[nodiscard]] std::vector<RelocationTable> relocationTables(Warnings& warnings) const;
    [[nodiscard]] std::vector<NoteTable> noteTables(Warnings& warnings) const;
    [[nodiscard]] std::vector<SectionGroup> sectionGroups(Warnings& warnings) const;
    [[nodiscard]] std::vector<HashTable> hashTables(Warnings& warnings) const;
    [[nodiscard]] std::vector<FunctionArray> functionArrays(Warnings& warnings) const;
    /// Build attributes of ARM, RISC-V and GNU, and the tables that MIPS has for the same.
    [[nodiscard]] std::vector<AttributeGroup> attributes(Warnings& warnings) const;

private:
    void reset();
    bool fail(std::string reason);
    void parseHeader();
    void parseSegments();
    void parseSections();

    bool m_parsed = false;
    std::string m_error;
    Warnings m_warnings;
    /// Shared by copies, because names point into it.
    std::shared_ptr<const std::vector<std::uint8_t>> m_content;
    FileHeader m_header;
    std::vector<Segment> m_segments;
    std::vector<Section> m_sections;
};

} // namespace elf
