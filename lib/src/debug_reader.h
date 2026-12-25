#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "byte_reader.h"
#include "elfdebug.h"
#include "image.h"

namespace elf
{

/// A part of the debug information that cannot be decoded. The text says why.
class DebugError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/// Reads the numbers that debug information is made of, and knows where it is.
///
/// Reading past the end throws std::out_of_range.
class DebugReader
{
public:
    DebugReader(Bytes data, ByteOrder order)
        : m_all(data)
        , m_order(order)
        , m_reader(data, order, Class::Elf64)
    {
    }

    /// Sizes of offsets and addresses, which each unit defines.
    std::uint8_t offsetSize = 4;
    std::uint8_t addressSize = 8;

    [[nodiscard]] ByteOrder order() const { return m_order; }
    [[nodiscard]] std::uint64_t position() const { return m_all.size() - m_reader.remaining(); }
    [[nodiscard]] std::uint64_t remaining() const { return m_reader.remaining(); }

    void seek(std::uint64_t position)
    {
        if(position > m_all.size())
        {
            throw std::out_of_range("a position is outside of the section");
        }
        m_reader = ByteReader(m_all.subspan(static_cast<std::size_t>(position)), m_order, Class::Elf64);
    }

    Bytes take(std::uint64_t size)
    {
        if(size > m_reader.remaining())
        {
            throw std::out_of_range("a part goes past the end");
        }
        return m_reader.take(static_cast<std::size_t>(size));
    }

    std::uint8_t u8() { return m_reader.u8(); }
    std::uint16_t u16() { return m_reader.u16(); }
    std::uint32_t u32() { return m_reader.u32(); }
    std::uint64_t u64() { return m_reader.u64(); }
    std::uint64_t uleb128() { return m_reader.uleb128(); }
    std::int64_t sleb128() { return m_reader.sleb128(); }
    std::string_view text() { return m_reader.text(); }

    /// A number of 1 to 8 bytes.
    std::uint64_t number(std::size_t size)
    {
        std::uint64_t result = 0;
        const Bytes bytes = take(size);
        for(std::size_t i = 0; i < bytes.size(); ++i)
        {
            result = result << 8U | bytes[m_order == ByteOrder::Big ? i : bytes.size() - 1 - i];
        }
        return result;
    }

    std::uint64_t offset() { return number(offsetSize); }
    std::uint64_t address() { return number(addressSize); }

    /// The size in front of a unit. It also says how large the offsets are.
    std::uint64_t unitLength()
    {
        constexpr std::uint32_t wide = 0xffffffff;
        constexpr std::uint32_t firstReserved = 0xfffffff0;
        const std::uint32_t length = u32();
        offsetSize = length == wide ? 8 : 4;
        if(length >= firstReserved && length != wide)
        {
            throw DebugError("its size is reserved");
        }
        return length == wide ? u64() : length;
    }

    /// Checks and sets the size of addresses.
    void setAddressSize(std::uint8_t size)
    {
        if(size != 2 && size != 4 && size != 8)
        {
            throw DebugError("addresses of " + std::to_string(size) + " bytes are not supported");
        }
        addressSize = size;
    }

private:
    Bytes m_all;
    ByteOrder m_order;
    ByteReader m_reader;
};

/// A section with debug information.
struct DebugSection
{
    /// Name as it is in the file.
    std::string_view name;
    std::uint64_t address = 0;
    Bytes bytes;
    /// Where the bytes are if they are not those of the file.
    std::shared_ptr<const std::vector<std::uint8_t>> storage;
};

/// One attribute in the declaration of an entry.
struct AttributeForm
{
    std::uint64_t name = 0;
    std::uint64_t form = 0;
    /// The value itself, for DW_FORM_implicit_const.
    std::int64_t constant = 0;
};

/// What entries with the same code have in common.
struct Abbreviation
{
    std::uint64_t tag = 0;
    bool hasChildren = false;
    std::vector<AttributeForm> attributes;
};

using Abbreviations = std::map<std::uint64_t, Abbreviation>;

/// Sections that the units refer to.
enum class DebugPart : std::uint8_t
{
    Declarations,
    Texts,
    LineTexts,
    TextOffsets,
    Addresses,
    /// Before version 5 and since then.
    OldRanges,
    Ranges,
    OldLocations,
    Locations,
};

inline constexpr auto debugPartNames = std::to_array<std::string_view>(
    {".debug_abbrev", ".debug_str", ".debug_line_str", ".debug_str_offsets", ".debug_addr", ".debug_ranges",
     ".debug_rnglists", ".debug_loc", ".debug_loclists"});

/// The sections, and what is found in them once.
struct DebugInfo::Sections
{
    FileHeader header;
    std::vector<DebugSection> sections;
    /// For a .o or .dwo file: abbreviations by the offset of their table.
    std::map<std::pair<bool, std::uint64_t>, Abbreviations> abbreviations;

    [[nodiscard]] DebugReader reader(Bytes bytes) const { return {bytes, header.byteOrder}; }
    [[nodiscard]] std::uint8_t addressSize() const { return header.fileClass == Class::Elf64 ? 8 : 4; }

    /// The sections with this name, also in the old compressed form ".zdebug...".
    [[nodiscard]] std::vector<const DebugSection*> findAll(std::string_view name) const;
    /// A section that the units refer to. Those of a .dwo file have their own ones: ".debug_str.dwo".
    [[nodiscard]] Bytes find(DebugPart part, bool isSplit) const
    {
        return parts.at(static_cast<std::size_t>(part)).at(isSplit ? 1 : 0);
    }

    /// The first section for each part, not split and split.
    std::array<std::array<Bytes, 2>, debugPartNames.size()> parts;
    std::array<std::array<std::string_view, 2>, debugPartNames.size()> partNames;
};

/// Whether a section has debug information, or call frames, which are nearly the same.
bool isDebugSection(std::string_view name);

/// Calls a function for each unit in a section. It gets a reader for the unit with its header, and the offset
/// of the unit. A damaged unit is left out with a warning.
void forEachUnit(const DebugInfo::Sections& sections, const DebugSection& section, Warnings& warnings,
                 const std::function<void(DebugReader&, std::uint64_t)>& read);

/// The first bytes of a section with one of its units.
DebugReader readerForUnit(const DebugInfo::Sections& sections, const DebugUnit& unit);

/// Reads the value of an attribute. Values that need other sections have only their index or offset.
/// If the form is stored with the value, it is put into the attribute.
DebugValue readForm(DebugReader& reader, AttributeForm& attribute, const DebugUnit& unit);

/// Finds what is in other sections: texts and addresses.
void resolveValue(const DebugInfo::Sections& sections, const DebugUnit& unit, std::uint64_t form,
                  DebugValue& value);

/// The index of a .dwp file.
std::vector<DebugPackageIndex> readPackageIndexes(const DebugInfo::Sections& sections, Warnings& warnings);

/// Decodes all line tables of the file.
std::vector<DebugLineTable> readLineTables(const DebugInfo::Sections& sections, Warnings& warnings);

/// "the unit at 0x10 of .debug_info: ..." for warnings.
std::string debugProblem(std::string_view section, std::uint64_t offset, std::string_view problem);

namespace debug_form
{
inline constexpr std::uint64_t string = 0x08;
inline constexpr std::uint64_t stringOffset = 0x0e;
inline constexpr std::uint64_t indirect = 0x16;
inline constexpr std::uint64_t stringIndex = 0x1a;
inline constexpr std::uint64_t implicitConstant = 0x21;
inline constexpr std::uint64_t gnuStringIndex = 0x1f02;
} // namespace debug_form

namespace debug_attribute
{
inline constexpr std::uint64_t location = 0x02;
inline constexpr std::uint64_t name = 0x03;
inline constexpr std::uint64_t lineTable = 0x10;
inline constexpr std::uint64_t lowAddress = 0x11;
inline constexpr std::uint64_t highAddress = 0x12;
inline constexpr std::uint64_t macroInfo = 0x43;
inline constexpr std::uint64_t ranges = 0x55;
inline constexpr std::uint64_t linkageName = 0x6e;
inline constexpr std::uint64_t stringOffsetsBase = 0x72;
inline constexpr std::uint64_t addressBase = 0x73;
inline constexpr std::uint64_t rangeListsBase = 0x74;
inline constexpr std::uint64_t splitId = 0x75;
inline constexpr std::uint64_t macros = 0x79;
inline constexpr std::uint64_t locationListsBase = 0x8c;
inline constexpr std::uint64_t gnuMacros = 0x2119;
inline constexpr std::uint64_t gnuSplitId = 0x2131;
inline constexpr std::uint64_t gnuRangesBase = 0x2132;
inline constexpr std::uint64_t gnuAddressBase = 0x2133;
} // namespace debug_attribute

namespace unit_type
{
inline constexpr std::uint8_t compile = 1;
inline constexpr std::uint8_t type = 2;
inline constexpr std::uint8_t partial = 3;
inline constexpr std::uint8_t skeleton = 4;
inline constexpr std::uint8_t splitCompile = 5;
inline constexpr std::uint8_t splitType = 6;
} // namespace unit_type

} // namespace elf
