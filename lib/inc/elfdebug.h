#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "elfdecoder.h"

/// Debug information in the DWARF format, versions 2 to 5, as compilers write it: also split into .dwo files,
/// and with the extensions of GNU and LLVM.
namespace elf
{

/// Header of a unit: mostly one source file, or a type.
struct DebugUnit
{
    /// Section with the unit, and where it starts there.
    std::string_view section;
    std::uint64_t offset = 0;
    /// Tells apart sections with the same name, which an object file can have.
    std::size_t sectionNumber = 0;
    /// With the header.
    std::uint64_t size = 0;
    std::uint16_t version = 0;
    /// 4 or 8 bytes for offsets.
    std::uint8_t offsetSize = 4;
    std::uint8_t addressSize = 0;
    /// DW_UT_..., also for the versions that do not store it.
    std::uint8_t type = 0;
    /// Where its abbreviations start.
    std::uint64_t abbreviations = 0;
    /// Signature of a type unit, or the number that connects a skeleton with its .dwo file.
    std::optional<std::uint64_t> signature;
    /// The entry of the type in a type unit, from the start of the unit.
    std::uint64_t typeOffset = 0;
    /// Where the first entry starts in the section.
    std::uint64_t entries = 0;
    /// The unit is in a .dwo or .dwp file, so its addresses are in another file.
    bool isSplit = false;

    /// Where the parts of other sections start that belong to this unit.
    std::uint64_t addressBase = 0;
    std::uint64_t stringOffsetsBase = 0;
    std::uint64_t rangeListsBase = 0;
    std::uint64_t locationListsBase = 0;
    /// The address that ranges are counted from.
    std::uint64_t lowAddress = 0;
    /// The line table, if there is one.
    std::optional<std::uint64_t> lineTable;
    /// The table of macros in .debug_macro, if there is one.
    std::optional<std::uint64_t> macroTable;
};

struct DebugValue
{
    enum class Kind : std::uint8_t
    {
        Address,
        /// An index of an address that is in another file.
        AddressIndex,
        Unsigned,
        Signed,
        Flag,
        Text,
        /// An index or an offset of a text that is in another file.
        MissingText,
        /// Bytes without a known meaning.
        Block,
        Expression,
        /// Offset of another entry in the same section.
        Reference,
        /// Offset of an entry in the supplementary file that dwz makes.
        SupplementaryReference,
        /// Signature of a type unit.
        Signature,
        /// Offset in another section: of a line table, a list of ranges and so on.
        Offset,
    };

    Kind kind = Kind::Unsigned;
    /// A signed number is kept in two's complement.
    std::uint64_t number = 0;
    std::string_view text;
    Bytes bytes;
};

struct DebugAttribute
{
    std::uint64_t name = 0;
    std::uint64_t form = 0;
    DebugValue value;
};

/// A variable, function, type and so on.
struct DebugEntry
{
    /// Where it is in the section.
    std::uint64_t offset = 0;
    std::uint64_t depth = 0;
    std::uint64_t tag = 0;
    std::vector<DebugAttribute> attributes;

    [[nodiscard]] const DebugValue* find(std::uint64_t attribute) const;
};

/// A part of the memory. For a list of locations, also how to find a variable there.
struct DebugRange
{
    enum class Kind : std::uint8_t
    {
        Range,
        /// The next ranges are counted from `start`.
        Base,
        /// For all addresses that are not in another range.
        Default,
        /// Indexes of addresses that are in another file, or an index and a length.
        Indexes,
        IndexAndLength,
        BaseIndex,
    };

    Kind kind = Kind::Range;
    std::uint64_t start = 0;
    /// The first address after the range.
    std::uint64_t end = 0;
    Bytes expression;
};

/// The ranges that one attribute refers to.
struct DebugRangeList
{
    std::string_view section;
    std::uint64_t offset = 0;
    /// The unit with the attribute, an index in DebugInfo::units().
    std::size_t unit = 0;
    std::vector<DebugRange> ranges;
};

/// A table that says which line of the source each instruction is from.
struct DebugLineTable
{
    struct File
    {
        std::string_view name;
        std::uint64_t directory = 0;
        std::uint64_t modificationTime = 0;
        std::uint64_t size = 0;
        /// MD5 of the source, or empty.
        Bytes checksum;
    };

    std::string_view section;
    std::uint64_t offset = 0;
    /// With the header.
    std::uint64_t size = 0;
    std::uint16_t version = 0;
    std::uint8_t offsetSize = 4;
    std::uint8_t addressSize = 0;
    std::uint8_t instructionSize = 1;
    std::uint8_t operationsInInstruction = 1;
    bool startsStatement = true;
    std::int8_t lineBase = 0;
    std::uint8_t lineRange = 0;
    std::uint8_t firstSpecialOpcode = 0;
    /// Number of operands for the opcodes from 1 on.
    Bytes opcodeLengths;
    std::vector<std::string_view> directories;
    std::vector<File> files;
    Bytes program;

    /// Name of a file by its number, with its directory if that is not the one of the unit. Files are counted
    /// from 0 in version 5 and from 1 before. Empty if there is no such file.
    [[nodiscard]] std::string fileName(std::uint64_t number) const;
};

struct DebugLine
{
    std::uint64_t address = 0;
    std::uint64_t file = 1;
    std::uint64_t line = 1;
    std::uint64_t column = 0;
    std::uint64_t discriminator = 0;
    std::uint64_t instructionSet = 0;
    /// Number of an operation inside of the instruction, for processors with very long ones.
    std::uint64_t operation = 0;
    bool isStatement = false;
    bool startsBlock = false;
    bool endsPrologue = false;
    bool startsEpilogue = false;
    /// The address after the last instruction. Then the table starts again.
    bool endsSequence = false;
};

/// How to find the caller and the saved registers, for one function or common for several.
struct CallFrame
{
    /// Where it is in the section.
    std::uint64_t offset = 0;
    /// Common part of others: a CIE in terms of the standard. The others are FDE.
    bool isCommon = false;

    // Only in a common part.
    std::uint8_t version = 0;
    std::string_view augmentation;
    std::uint8_t addressSize = 0;
    std::uint64_t codeAlignment = 1;
    std::int64_t dataAlignment = 1;
    std::uint64_t returnRegister = 0;
    /// How the pointers in .eh_frame are written: DW_EH_PE_...
    std::uint8_t pointerEncoding = 0;
    std::uint8_t handlerEncoding = 0xff;
    /// Function that handles exceptions.
    std::optional<std::uint64_t> personality;

    // Only for a function.
    std::uint64_t common = 0;
    std::uint64_t start = 0;
    std::uint64_t size = 0;
    /// Data for the function that handles exceptions.
    std::optional<std::uint64_t> handlerData;

    Bytes instructions;
    /// Where they are in the memory. Addresses can be counted from here.
    std::uint64_t instructionsAddress = 0;
};

struct CallFrameTable
{
    std::string_view section;
    std::vector<CallFrame> frames;
};

/// The sorted table in .eh_frame_hdr.
struct CallFrameIndex
{
    struct Entry
    {
        std::uint64_t address = 0;
        std::uint64_t frame = 0;
    };

    std::uint64_t frames = 0;
    std::vector<Entry> entries;
};

/// Addresses that belong to a unit, from .debug_aranges.
struct DebugAddressSet
{
    std::uint64_t offset = 0;
    std::uint64_t unit = 0;
    /// Start and length.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
};

/// An index of names, from .debug_pubnames and the sections like it.
struct DebugNameSet
{
    struct Name
    {
        std::string_view name;
        /// The entry, from the start of the unit.
        std::uint64_t entry = 0;
        /// Kind and visibility, only in the GNU tables.
        std::uint8_t flags = 0;
    };

    std::string_view section;
    std::uint64_t offset = 0;
    std::uint64_t unit = 0;
    std::vector<Name> names;
};

/// The index of names of DWARF 5, .debug_names.
struct DebugNameIndex
{
    struct Entry
    {
        std::uint64_t offset = 0;
        std::uint64_t tag = 0;
        /// DW_IDX_... and a number.
        std::vector<std::pair<std::uint64_t, std::uint64_t>> values;
    };
    struct Name
    {
        std::string_view name;
        std::uint32_t hash = 0;
        std::vector<Entry> entries;
    };

    std::uint64_t offset = 0;
    std::string_view augmentation;
    std::uint32_t buckets = 0;
    std::vector<std::uint64_t> units;
    std::vector<std::uint64_t> typeUnits;
    std::vector<std::uint64_t> foreignTypeUnits;
    std::vector<Name> names;
};

/// Definitions of the preprocessor, from .debug_macro or .debug_macinfo.
struct DebugMacroTable
{
    struct Macro
    {
        enum class Kind : std::uint8_t
        {
            Define,
            Undefine,
            StartFile,
            EndFile,
            /// Another table, at `number`.
            Import,
            Vendor,
        };

        Kind kind = Kind::Define;
        std::uint64_t line = 0;
        /// Of a file or a table.
        std::uint64_t number = 0;
        std::string_view text;
    };

    std::string_view section;
    std::uint64_t offset = 0;
    std::uint16_t version = 0;
    std::optional<std::uint64_t> lineTable;
    std::vector<Macro> macros;
};

/// Addresses for the units of split debug information, from .debug_addr.
struct DebugAddressTable
{
    std::uint64_t offset = 0;
    std::uint16_t version = 0;
    std::vector<std::uint64_t> addresses;
};

/// The units in a .dwp file, from .debug_cu_index or .debug_tu_index.
struct DebugPackageIndex
{
    struct Part
    {
        /// DW_SECT_..., and where the part for the unit is in that section.
        std::uint32_t section = 0;
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };
    struct Unit
    {
        std::uint64_t signature = 0;
        std::vector<Part> parts;
    };

    std::string_view section;
    std::uint32_t version = 0;
    std::vector<Unit> units;
};

/// Decodes the debug information of a file.
///
/// As with ElfDecoder, the content is untrusted. Results point into the file or into unpacked sections that
/// belong to this object, so they are valid as long as it exists and the file is open.
class DebugInfo
{
public:
    /// Unpacks the sections and applies the relocations of an object file.
    DebugInfo(const ElfDecoder& file, Warnings& warnings);

    [[nodiscard]] const std::vector<DebugUnit>& units() const { return m_units; }
    [[nodiscard]] const std::vector<DebugLineTable>& lineTables() const { return m_lineTables; }
    /// The line table at an offset, or nullptr.
    [[nodiscard]] const DebugLineTable* findLineTable(std::uint64_t offset, bool isSplit) const;

    /// Goes through all entries of a unit in the order of the file. An entry with depth N belongs to the last
    /// one before it with depth N - 1.
    void visitEntries(const DebugUnit& unit, const std::function<void(const DebugEntry&)>& visitor,
                      Warnings& warnings) const;
    /// Name of the entry at an offset, empty if it has none.
    [[nodiscard]] std::string_view entryName(const DebugUnit& unit, std::uint64_t offset) const;

    /// Goes through the rows of a line table.
    void visitLines(const DebugLineTable& table, const std::function<void(const DebugLine&)>& visitor,
                    Warnings& warnings) const;

    // These are decoded at each call.

    /// The lists that the entries of all units refer to.
    [[nodiscard]] std::vector<DebugRangeList> rangeLists(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugRangeList> locationLists(Warnings& warnings) const;
    [[nodiscard]] std::vector<CallFrameTable> callFrames(Warnings& warnings) const;
    [[nodiscard]] std::optional<CallFrameIndex> callFrameIndex(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugAddressSet> addressSets(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugNameSet> nameSets(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugNameIndex> nameIndexes(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugMacroTable> macroTables(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugAddressTable> addressTables(Warnings& warnings) const;
    [[nodiscard]] std::vector<DebugPackageIndex> packageIndexes(Warnings& warnings) const;

    /// Parts of the class that the sources share.
    struct Sections;

private:
    std::shared_ptr<const Sections> m_sections;
    std::vector<DebugLineTable> m_lineTables;
    std::vector<DebugUnit> m_units;
};

/// Kinds of numbers in the debug information that have names.
enum class DebugNumber : std::uint8_t
{
    Tag,
    Attribute,
    Form,
    Language,
    Encoding,
    Operation,
    CallFrameInstruction,
    UnitType,
    CallingConvention,
    Inline,
    Access,
    Visibility,
    Virtuality,
    IdentifierCase,
    ArrayOrder,
    DecimalSign,
    Endianity,
    Defaulted,
    LineContent,
    IndexAttribute,
    PackageSection,
};

/// Name of a number without its prefix, like "base_type" for DW_TAG_base_type. The number if it is not known.
std::string debugName(DebugNumber kind, std::uint64_t number);

/// Name of a register as the debug information counts them: "r7 (rsp)".
std::string debugRegisterName(std::uint64_t number, std::uint16_t machine);

/// The operations of an expression, separated by "; ".
std::string expressionText(Bytes expression, const DebugUnit& unit, const FileHeader& header);

/// Value of an attribute. References and offsets are shown as numbers.
std::string debugValueText(const DebugAttribute& attribute, const DebugUnit& unit, const FileHeader& header);

/// The instructions of a call frame, one in a string. `common` is the common part that it belongs to.
std::vector<std::string> callFrameInstructions(const CallFrame& frame, const CallFrame& common,
                                               const FileHeader& header);

} // namespace elf
