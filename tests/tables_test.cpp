#include <gtest/gtest.h>

#include <algorithm>

#include "elf_builder.h"
#include "elfdecoder.h"
#include "layouts.h"

namespace dynamic_tag = elf::dynamic_tag;
namespace section_type = elf::section_type;
namespace segment_type = elf::segment_type;
using elf::ElfDecoder;
using elf::Warnings;

namespace
{

constexpr std::uint8_t globalFunction = 0x12;
constexpr std::uint8_t localSection = 0x03;

/// A file with a dynamic symbol table: "first" is needed from elsewhere, "second" is defined.
struct SymbolFile
{
    explicit SymbolFile(Layout layout)
        : builder(layout)
    {
        strings = builder.section({.name = ".dynstr", .type = 3, .content = bytes(text), .address = 0x1000});
        symbols =
            builder.section({.name = ".dynsym",
                             .type = section_type::dynamicSymbols,
                             .content = join({builder.symbol(0, 0, 0), builder.symbol(1, globalFunction, 0),
                                              builder.symbol(7, globalFunction, 1, 0x1234, 56, 0x83)}),
                             .address = 0x2000,
                             .link = strings,
                             .info = 1});
    }

    static constexpr std::string_view text{"\0first\0second\0V_1\0V_2\0lib.so\0", 29};
    static constexpr std::uint32_t version1 = 14;
    static constexpr std::uint32_t version2 = 18;
    static constexpr std::uint32_t library = 22;

    ElfBuilder builder;
    std::uint32_t strings = 0;
    std::uint32_t symbols = 0;
};

/// Adds numbers of versions for the three symbols, a definition of V_1 and a need for V_2.
struct VersionFile : SymbolFile
{
    explicit VersionFile(Layout layout)
        : SymbolFile(layout)
    {
        numbers = builder.section({.name = ".gnu.version",
                                   .type = section_type::gnuVersions,
                                   .content = builder.writer().u16(0).u16(3).u16(2),
                                   .address = 0x3000,
                                   .link = symbols});
        Writer table = builder.writer();
        // The name of the file itself, then the version.
        table.u16(1).u16(1).u16(1).u16(1).u32(0).u32(20).u32(28).u32(library).u32(0);
        table.u16(1).u16(0).u16(2).u16(1).u32(0).u32(20).u32(0).u32(version1).u32(0);
        definitions = builder.section({.name = ".gnu.version_d",
                                       .type = section_type::gnuVersionDefinitions,
                                       .content = table,
                                       .address = 0x4000,
                                       .link = strings,
                                       .info = 2});
        needs = builder.section({.name = ".gnu.version_r",
                                 .type = section_type::gnuVersionNeeds,
                                 .content = builder.writer()
                                                .u16(1)
                                                .u16(1)
                                                .u32(library)
                                                .u32(16)
                                                .u32(0)
                                                .u32(0)
                                                .u16(0)
                                                .u16(3)
                                                .u32(version2)
                                                .u32(0),
                                 .address = 0x5000,
                                 .link = strings,
                                 .info = 1});
    }

    std::uint32_t numbers = 0;
    std::uint32_t definitions = 0;
    std::uint32_t needs = 0;
};

/// The same file without the headers of its sections: everything has to be found through the dynamic segment.
struct SegmentFile : VersionFile
{
    explicit SegmentFile(Layout layout)
        : VersionFile(layout)
    {
        for(const std::uint32_t section : {strings, symbols, numbers, definitions, needs})
        {
            builder.segment(segment_type::load, section);
        }
        table = builder.section({.name = ".dynamic", .type = section_type::dynamic, .link = strings});
        builder.segment(segment_type::dynamic, table);
        builder.withSections = false;
    }

    /// Decodes the file with more entries in the dynamic section.
    ElfDecoder decodeWith(std::vector<std::pair<std::uint64_t, std::uint64_t>> entries)
    {
        entries.insert(entries.begin(), {{dynamic_tag::stringTable, 0x1000},
                                         {dynamic_tag::stringTableSize, text.size()},
                                         {dynamic_tag::symbolTable, 0x2000}});
        entries.emplace_back(dynamic_tag::null, 0);
        builder.at(table).content = builder.dynamic(entries);
        return decode(builder);
    }

    std::uint32_t table = 0;
};

std::vector<std::string_view> names(const elf::SymbolTable& table)
{
    std::vector<std::string_view> result;
    std::ranges::transform(table.symbols, std::back_inserter(result), &elf::Symbol::name);
    return result;
}

const std::vector<std::string_view> expectedNames{"", "first", "second"};

} // namespace

TEST_P(AllLayouts, Symbols)
{
    Warnings warnings;
    const ElfDecoder file = decode(SymbolFile(GetParam()).builder);
    const auto tables = file.symbolTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    EXPECT_EQ(tables[0].section, ".dynsym");
    EXPECT_EQ(names(tables[0]), expectedNames);
    const elf::Symbol& symbol = tables[0].symbols[2];
    EXPECT_EQ(symbol.value, 0x1234U);
    EXPECT_EQ(symbol.size, 56U);
    EXPECT_EQ(symbol.type, 2);
    EXPECT_EQ(symbol.binding, 1);
    EXPECT_EQ(symbol.visibility, 3);
    EXPECT_EQ(symbol.other, 0x80);
    EXPECT_EQ(symbol.section, 1U);
    EXPECT_FALSE(symbol.special);
    EXPECT_EQ(symbol.version, "");
    EXPECT_TRUE(warnings.empty());
}

TEST_P(AllLayouts, SymbolVersions)
{
    VersionFile data(GetParam());
    Warnings warnings;
    ElfDecoder file = decode(data.builder);
    auto tables = file.symbolTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    EXPECT_TRUE(warnings.empty());
    const auto& symbols = tables[0].symbols;
    EXPECT_EQ(symbols[0].version, "");
    EXPECT_EQ(symbols[1].version, "V_2");
    EXPECT_FALSE(symbols[1].defaultVersion);
    EXPECT_EQ(symbols[2].version, "V_1");
    EXPECT_TRUE(symbols[2].defaultVersion);

    // The highest bit marks a version that is kept only for old programs. Version 1 means that there is none.
    data.builder.at(data.numbers).content = data.builder.writer().u16(0).u16(1).u16(0x8002);
    file = decode(data.builder);
    tables = file.symbolTables(warnings);
    EXPECT_EQ(tables.at(0).symbols[1].version, "");
    EXPECT_EQ(tables.at(0).symbols[2].version, "V_1");
    EXPECT_FALSE(tables.at(0).symbols[2].defaultVersion);
}

TEST_P(AllLayouts, DamagedVersions)
{
    const auto check = [](const VersionFile& data)
    {
        Warnings warnings;
        const ElfDecoder file = decode(data.builder);
        const auto tables = file.symbolTables(warnings);
        EXPECT_EQ(names(tables.at(0)), expectedNames);
        return std::ranges::find(warnings, "the symbol versions are damaged") != warnings.end();
    };
    const VersionFile whole(GetParam());
    EXPECT_FALSE(check(whole));
    for(const std::uint32_t section : {whole.definitions, whole.needs})
    {
        VersionFile data(GetParam());
        Content& content = data.builder.at(section).content;
        const Content before = content;
        for(std::size_t size = 0; size < before.size(); ++size)
        {
            content.assign(before.begin(), before.begin() + static_cast<std::ptrdiff_t>(size));
            EXPECT_TRUE(check(data)) << size;
        }
        // Every name outside of the string table, and every distance too large.
        content.assign(before.size(), 0x7e);
        EXPECT_TRUE(check(data));
    }
    VersionFile data(GetParam());
    data.builder.at(data.needs).link = 0;
    EXPECT_TRUE(check(data));
    data.builder.at(data.needs).link = 1000;
    EXPECT_TRUE(check(data));
    // The name of the needed version only.
    data = VersionFile(GetParam());
    data.builder.at(data.needs).content =
        data.builder.writer().u16(1).u16(1).u32(0).u32(16).u32(0).u32(0).u16(0).u16(3).u32(5000).u32(0);
    EXPECT_TRUE(check(data));
}

/// Records that point to each other's place would be read again and again.
TEST(Tables, OverlappingVersions)
{
    VersionFile data{Layout{}};
    Writer table = data.builder.writer();
    for(int i = 0; i < 1000; ++i)
    {
        // Each record says that 65535 versions start at its own end.
        table.u16(1).u16(0xffff).u32(0).u32(16).u32(16);
    }
    data.builder.at(data.needs).content = table;
    data.builder.at(data.needs).info = 0xffffffff;
    Warnings warnings;
    EXPECT_EQ(decode(data.builder).symbolTables(warnings).size(), 1U);
    EXPECT_EQ(warnings, Warnings{"the symbol versions are damaged"});
}

TEST_P(AllLayouts, VersionLists)
{
    VersionFile data(GetParam());
    Writer needs = data.builder.writer();
    // Two versions from the first library, one from the second.
    needs.u16(1).u16(2).u32(0).u32(16).u32(48);
    needs.u32(0).u16(0).u16(5).u32(SymbolFile::version1).u32(16);
    needs.u32(0).u16(0).u16(6).u32(SymbolFile::version2).u32(0);
    needs.u16(1).u16(1).u32(0).u32(16).u32(0);
    needs.u32(0).u16(0).u16(3).u32(SymbolFile::library).u32(0);
    data.builder.at(data.needs).content = needs;
    data.builder.at(data.needs).info = 2;
    data.builder.at(data.numbers).content = data.builder.writer().u16(5).u16(3).u16(6);
    Warnings warnings;
    const ElfDecoder file = decode(data.builder);
    const auto tables = file.symbolTables(warnings);
    EXPECT_TRUE(warnings.empty());
    EXPECT_EQ(tables.at(0).symbols[0].version, "V_1");
    EXPECT_EQ(tables.at(0).symbols[1].version, "lib.so");
    EXPECT_EQ(tables.at(0).symbols[2].version, "V_2");
}

TEST_P(AllLayouts, SymbolSections)
{
    ElfBuilder builder(GetParam());
    const auto strings = builder.section({.name = ".strtab", .type = 3, .content = Content(1)});
    const Content entries =
        join({builder.symbol(0, 0, 0), builder.symbol(0, localSection, 1),
              builder.symbol(0, localSection, 0xffff), builder.symbol(0, 0, 0xfff1),
              builder.symbol(0, localSection, 77), builder.symbol(0, localSection, 0xffff)});
    const auto table = builder.section(
        {.name = ".symtab", .type = section_type::symbolTable, .content = entries, .link = strings});
    builder.section({.name = ".symtab_shndx",
                     .type = section_type::extendedIndexes,
                     .content = builder.writer().u32(0).u32(0).u32(table).u32(0).u32(0),
                     .link = table});
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto tables = file.symbolTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    const auto& symbols = tables[0].symbols;
    EXPECT_EQ(symbols[1].name, ".strtab");
    EXPECT_EQ(symbols[2].name, ".symtab");
    EXPECT_EQ(symbols[2].section, table);
    EXPECT_FALSE(symbols[2].special);
    EXPECT_TRUE(symbols[3].special);
    EXPECT_EQ(symbols[3].section, elf::section_index::absolute);
    EXPECT_EQ(symbols[4].name, "");
    // The table with the indexes is too short for the last one.
    EXPECT_TRUE(symbols[5].special);
    EXPECT_EQ(warnings, Warnings{"section \".symtab\": the sections of 1 symbols are not known"});
}

TEST_P(AllLayouts, DamagedSymbols)
{
    SymbolFile data(GetParam());
    data.builder.at(data.symbols).link = 1000;
    Warnings warnings;
    EXPECT_EQ(names(decode(data.builder).symbolTables(warnings).at(0)),
              (std::vector<std::string_view>{"", "<corrupt>", "<corrupt>"}));
    EXPECT_EQ(warnings, Warnings{"section \".dynsym\": 2 symbols have names outside of the string table"});

    // The last string has no end.
    warnings.clear();
    data = SymbolFile(GetParam());
    data.builder.at(data.strings).content = bytes(std::string_view("\0first\0second", 13));
    EXPECT_EQ(names(decode(data.builder).symbolTables(warnings).at(0)),
              (std::vector<std::string_view>{"", "first", "<corrupt>"}));

    // One byte too much, and entries of another size.
    warnings.clear();
    data = SymbolFile(GetParam());
    data.builder.at(data.symbols).content.push_back(0);
    data.builder.at(data.symbols).entrySize = 7;
    const ElfDecoder file = decode(data.builder);
    EXPECT_EQ(names(file.symbolTables(warnings).at(0)), expectedNames);
    EXPECT_EQ(warnings,
              Warnings{GetParam().is64() ? "section \".dynsym\" of 73 bytes with entries of 7 bytes: "
                                           "expected 24 bytes for each"
                                         : "section \".dynsym\" of 49 bytes with entries of 7 bytes: "
                                           "expected 16 bytes for each"});

    warnings.clear();
    data = SymbolFile(GetParam());
    data.builder.at(data.symbols).size = 100000;
    EXPECT_GE(decode(data.builder).symbolTables(warnings).at(0).symbols.size(), 3U);
    EXPECT_EQ(warnings.at(0), "section \".dynsym\" goes past the end of the file");
}

/// Many headers for the same table must not take more memory than the file has bytes.
TEST(Tables, OverlappingTables)
{
    ElfBuilder builder;
    const auto big = builder.section({.name = "big", .content = Content(100000)});
    ASSERT_EQ(big, 1U);
    for(int i = 0; i < 20; ++i)
    {
        for(const std::uint32_t type : {section_type::symbolTable, section_type::rela, section_type::note,
                                        section_type::hash, section_type::group})
        {
            builder.section({.name = "t", .type = type, .link = 2, .size = 100000});
        }
    }
    Content content = builder.build();
    // Let every section start where the big one does.
    ElfDecoder file;
    ASSERT_TRUE(file.parse(content));
    const std::uint64_t headers = file.header().sectionsOffset;
    for(std::size_t i = 2; i + 1 < file.sections().size(); ++i)
    {
        const auto from = content.begin() + static_cast<std::ptrdiff_t>(headers + 64 + 24);
        std::copy(from, from + 8, content.begin() + static_cast<std::ptrdiff_t>(headers + 64 * i + 24));
    }
    ASSERT_TRUE(file.parse(content));

    const auto countOverlaps = [](const Warnings& warnings)
    {
        return std::ranges::count_if(warnings,
                                     [](const std::string& text)
                                     {
                                         return contains(text, "overlap");
                                     });
    };
    Warnings warnings;
    const auto symbols = file.symbolTables(warnings);
    EXPECT_EQ(symbols.size(), 20U);
    EXPECT_EQ(symbols[0].symbols.size(), 100000U / 24);
    EXPECT_TRUE(symbols[1].symbols.empty());
    EXPECT_EQ(countOverlaps(warnings), 19);
    warnings.clear();
    EXPECT_EQ(file.relocationTables(warnings).size(), 1U);
    EXPECT_EQ(countOverlaps(warnings), 19);
    warnings.clear();
    EXPECT_EQ(file.noteTables(warnings).size(), 1U);
    EXPECT_EQ(countOverlaps(warnings), 19);
    warnings.clear();
    EXPECT_EQ(file.hashTables(warnings).size(), 1U);
    EXPECT_EQ(warnings.size(), 19U);
    warnings.clear();
    EXPECT_EQ(file.sectionGroups(warnings).size(), 1U);
}

TEST_P(AllLayouts, DynamicSection)
{
    ElfBuilder builder(GetParam());
    const auto strings = builder.section(
        {.name = ".dynstr", .type = 3, .content = bytes(SymbolFile::text), .address = 0x1000});
    const auto table =
        builder.section({.name = ".dynamic",
                         .type = section_type::dynamic,
                         .content = builder.dynamic({{dynamic_tag::needed, SymbolFile::library},
                                                     {dynamic_tag::flags, 8},
                                                     {dynamic_tag::runPath, 5000},
                                                     {dynamic_tag::null, 0},
                                                     {dynamic_tag::needed, 1}}),
                         .link = strings});
    const auto check = [&]
    {
        Warnings warnings;
        const ElfDecoder file = decode(builder);
        const auto entries = file.dynamicEntries(warnings);
        ASSERT_EQ(entries.size(), 4U);
        EXPECT_EQ(entries[0].tag, dynamic_tag::needed);
        EXPECT_EQ(entries[0].text, "lib.so");
        EXPECT_EQ(entries[1].value, 8U);
        EXPECT_FALSE(entries[1].text);
        EXPECT_FALSE(entries[2].text);
        EXPECT_EQ(warnings, Warnings{"the dynamic section has 1 strings outside of its string table"});
    };
    check();

    // Through the segments. The size of the string table is left out, so it goes up to the end of its
    // segment.
    builder.at(table).content = join({builder.dynamic({{dynamic_tag::needed, SymbolFile::library},
                                                       {dynamic_tag::flags, 8},
                                                       {dynamic_tag::runPath, 5000},
                                                       {dynamic_tag::stringTable, 0x1000}})});
    builder.segment(segment_type::load, strings);
    builder.segment(segment_type::dynamic, table);
    Warnings warnings;
    ElfDecoder file = decode(builder);
    EXPECT_EQ(file.dynamicEntries(warnings).at(0).text, "lib.so");
    EXPECT_EQ(warnings, (Warnings{"the dynamic section has no NULL entry at its end",
                                  "the dynamic section has 1 strings outside of its string table"}));

    // A file with debug information only has the header of the segment, but not the content.
    builder.at(table).type = section_type::noBits;
    warnings.clear();
    file = decode(builder);
    EXPECT_TRUE(file.dynamicEntries(warnings).empty());
    EXPECT_TRUE(warnings.empty());
}

TEST(Tables, DynamicSectionWithoutStrings)
{
    ElfBuilder builder;
    builder.section({.name = ".dynamic",
                     .type = section_type::dynamic,
                     .content = builder.dynamic({{dynamic_tag::needed, 1}, {dynamic_tag::null, 0}}),
                     .link = 1000});
    Warnings warnings;
    EXPECT_FALSE(decode(builder).dynamicEntries(warnings).at(0).text);
    EXPECT_EQ(warnings.size(), 1U);
}

TEST_P(AllLayouts, SymbolsWithoutSections)
{
    SegmentFile data(GetParam());
    const std::uint64_t entrySize = GetParam().is64() ? 24 : 16;
    const std::vector<std::pair<std::uint64_t, std::uint64_t>> versions{
        {dynamic_tag::versions, 0x3000},          {dynamic_tag::versionDefinitions, 0x4000},
        {dynamic_tag::versionDefinitionCount, 2}, {dynamic_tag::versionNeeds, 0x5000},
        {dynamic_tag::versionNeedCount, 1},       {dynamic_tag::symbolTableSize, 3 * entrySize}};
    Warnings warnings;
    ElfDecoder file = data.decodeWith(versions);
    auto tables = file.symbolTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    EXPECT_EQ(tables[0].section, "");
    EXPECT_EQ(names(tables[0]), expectedNames);
    EXPECT_EQ(tables[0].symbols[1].version, "V_2");
    EXPECT_EQ(tables[0].symbols[2].version, "V_1");
    EXPECT_TRUE(warnings.empty());

    for(const std::uint64_t size :
        {std::uint64_t{0x7fffffff}, GetParam().is64() ? ~std::uint64_t{0} : 0xffffffff})
    {
        warnings.clear();
        file = data.decodeWith({{dynamic_tag::symbolTableSize, size}});
        tables = file.symbolTables(warnings);
        EXPECT_EQ(names(tables.at(0)), expectedNames);
        EXPECT_EQ(warnings, Warnings{"the dynamic symbol table goes past the end of its segment"});
    }

    // MIPS has a tag of its own. The largest number would not fit when it is multiplied.
    warnings.clear();
    data.builder.machine = elf::machine::mips;
    file = data.decodeWith({{dynamic_tag::mipsSymbolCount, 2}});
    EXPECT_EQ(file.symbolTables(warnings).at(0).symbols.size(), 2U);
    EXPECT_TRUE(warnings.empty());
    file = data.decodeWith({{dynamic_tag::mipsSymbolCount, ~std::uint64_t{0}}});
    EXPECT_EQ(file.symbolTables(warnings).at(0).symbols.size(), 3U);
    EXPECT_EQ(warnings.size(), 1U);
    file = data.decodeWith({});
    EXPECT_EQ(file.symbolTables(warnings).at(0).symbols.size(), 0U);
}

TEST_P(AllLayouts, SymbolCountFromHash)
{
    SegmentFile data(GetParam());
    ElfBuilder& builder = data.builder;
    const auto hash = builder.section({.name = ".hash", .address = 0x6000});
    builder.segment(segment_type::load, hash);
    const auto countWith = [&](std::uint64_t tag, const Content& table)
    {
        builder.at(hash).content = table;
        Warnings warnings;
        const ElfDecoder file = data.decodeWith({{tag, 0x6000}});
        return file.symbolTables(warnings).at(0).symbols.size();
    };
    EXPECT_EQ(countWith(dynamic_tag::hash, builder.writer().u32(1).u32(3).u32(1).u32(0).u32(2).u32(0)), 3U);

    const auto gnuTable = [&](std::uint32_t bucket)
    {
        Writer table = builder.writer();
        table.u32(1).u32(1).u32(1).u32(0).word(0).u32(bucket).u32(8).u32(9);
        return Content(table);
    };
    EXPECT_EQ(countWith(dynamic_tag::gnuHash, gnuTable(1)), 3U);
    // Nothing is in the table. The string table is not after the symbols, so nothing shows their number.
    EXPECT_EQ(countWith(dynamic_tag::gnuHash, gnuTable(0)), 0U);
    // Linkers put the strings right after the symbols.
    builder.at(data.symbols).address = 0x1000 - 2 * builder.symbol(0, 0, 0).size();
    builder.at(data.table).content.clear();
    const auto start = builder.at(data.symbols).address;
    builder.at(data.table).content = builder.dynamic({{dynamic_tag::stringTable, 0x1000},
                                                      {dynamic_tag::stringTableSize, SymbolFile::text.size()},
                                                      {dynamic_tag::symbolTable, start},
                                                      {dynamic_tag::null, 0}});
    Warnings warnings;
    EXPECT_EQ(decode(builder).symbolTables(warnings).at(0).symbols.size(), 2U);
}

/// Some tools write a string table that starts in one segment and ends in the next one.
TEST_P(AllLayouts, StringsInTwoSegments)
{
    const auto needed = [](std::uint64_t secondAddress)
    {
        ElfBuilder builder(GetParam());
        builder.withSections = false;
        builder.segment(segment_type::load,
                        builder.section({.content = builder.writer().u8(0).bytes("lib"), .address = 0x1000}));
        builder.segment(segment_type::load, builder.section({.content = builder.writer().bytes("c.so").u8(0),
                                                             .address = secondAddress}));
        builder.segment(segment_type::dynamic,
                        builder.section({.content = builder.dynamic({{dynamic_tag::stringTable, 0x1000},
                                                                     {dynamic_tag::stringTableSize, 9},
                                                                     {dynamic_tag::needed, 1},
                                                                     {dynamic_tag::null, 0}})}));
        Warnings warnings;
        const ElfDecoder file = decode(builder);
        // The text belongs to the file.
        return std::string(file.dynamicEntries(warnings).at(2).text.value_or("none"));
    };
    EXPECT_EQ(needed(0x1004), "libc.so");
    EXPECT_EQ(needed(0x2000), "none");
}

TEST_P(AllLayouts, NoSymbolsWithoutSections)
{
    ElfBuilder builder(GetParam());
    builder.withSections = false;
    builder.segment(segment_type::dynamic,
                    builder.section({.content = builder.dynamic({{dynamic_tag::null, 0}})}));
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    EXPECT_TRUE(file.symbolTables(warnings).empty());
    EXPECT_TRUE(file.relocationTables(warnings).empty());
    EXPECT_TRUE(file.hashTables(warnings).empty());
    EXPECT_TRUE(warnings.empty());
}

TEST_P(AllLayouts, Relocations)
{
    using Kind = elf::RelocationTable::Kind;
    const bool is64 = GetParam().is64();
    SymbolFile data(GetParam());
    // cppcheck-suppress constVariableReference ; sections are added to it
    ElfBuilder& builder = data.builder;
    const auto info = [&](std::uint64_t symbol, std::uint64_t type)
    {
        return is64 ? symbol << 32U | type : symbol << 8U | type;
    };
    builder.section({.name = ".rela.dyn",
                     .type = section_type::rela,
                     .content = builder.writer()
                                    .word(0x10)
                                    .word(info(2, 6))
                                    .word(~std::uint64_t{0} - 3)
                                    .word(0x20)
                                    .word(info(0, 8))
                                    .word(0x30),
                     .link = data.symbols});
    builder.section({.name = ".rel.text",
                     .type = section_type::rel,
                     .content = builder.writer().word(0x40).word(info(1, 7)).word(0x50).word(info(9, 7)),
                     .link = data.symbols,
                     .info = data.strings});
    builder.section({.name = ".rela.plt",
                     .type = section_type::rela,
                     .content = builder.writer().word(1).word(37).word(2)});
    builder.section({.name = ".rel.empty", .type = section_type::rel});
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto tables = file.relocationTables(warnings);
    ASSERT_EQ(tables.size(), 3U);

    EXPECT_EQ(tables[0].section, ".rela.dyn");
    EXPECT_EQ(tables[0].target, "");
    EXPECT_EQ(tables[0].kind, Kind::Rela);
    ASSERT_EQ(tables[0].relocations.size(), 2U);
    const elf::Relocation& first = tables[0].relocations[0];
    EXPECT_EQ(first.offset, 0x10U);
    EXPECT_EQ(first.type, 6U);
    EXPECT_EQ(first.symbol, 2U);
    EXPECT_EQ(first.info, info(2, 6));
    EXPECT_EQ(first.addend, -4);
    ASSERT_NE(tables[0].findSymbol(first), nullptr);
    EXPECT_EQ(tables[0].findSymbol(first)->name, "second");
    EXPECT_EQ(tables[0].relocations[1].addend, 0x30);
    EXPECT_EQ(tables[0].findSymbol(tables[0].relocations[1]), nullptr);

    EXPECT_EQ(tables[1].kind, Kind::Rel);
    EXPECT_EQ(tables[1].target, ".dynstr");
    EXPECT_EQ(tables[1].relocations[0].offset, 0x40U);
    EXPECT_EQ(tables[1].relocations[0].addend, 0);
    EXPECT_EQ(tables[1].findSymbol(tables[1].relocations[0])->name, "first");
    EXPECT_EQ(tables[1].findSymbol(tables[1].relocations[1]), nullptr);
    EXPECT_EQ(tables[2].symbols, nullptr);
    EXPECT_EQ(warnings, Warnings{"relocations \".rel.text\": 1 of them refer to symbols that are not there"});
}

TEST_P(AllLayouts, CompactRelocations)
{
    const bool is64 = GetParam().is64();
    const std::uint64_t word = is64 ? 8 : 4;
    const std::uint64_t highest = is64 ? std::uint64_t{1} << 63U : 0x80000000U;
    ElfBuilder builder(GetParam());
    // An address, two sets of bits after it, another address.
    builder.section(
        {.name = ".relr.dyn",
         .type = section_type::relr,
         .content = builder.writer().word(0x1000).word(highest | 0b1011).word(0b11).word(0x5000)});
    Warnings warnings;
    const auto tables = decode(builder).relocationTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    EXPECT_EQ(tables[0].kind, elf::RelocationTable::Kind::Relr);
    EXPECT_TRUE(tables[0].relocations.empty());
    const std::uint64_t bits = word * 8 - 1;
    EXPECT_EQ(tables[0].places,
              (std::vector<std::uint64_t>{0x1000, 0x1000 + word, 0x1000 + 3 * word, 0x1000 + bits * word,
                                          0x1000 + (bits + 1) * word, 0x5000}));
    EXPECT_TRUE(warnings.empty());

    // An address does not get longer than it can be.
    ElfBuilder wrapped(GetParam());
    const std::uint64_t last = ~(word - 1);
    wrapped.section(
        {.name = ".relr.dyn", .type = section_type::relr, .content = wrapped.writer().word(last).word(0b11)});
    EXPECT_EQ(decode(wrapped).relocationTables(warnings).at(0).places,
              (std::vector<std::uint64_t>{is64 ? last : last & 0xffffffffU, 0}));
}

TEST_P(AllLayouts, RelocationsOfOneMachine)
{
    const bool is64 = GetParam().is64();
    ElfBuilder builder(GetParam());
    builder.machine = elf::machine::mips;
    // A symbol and four single bytes in a 64-bit file.
    const Content content = is64 ? builder.writer().word(0x10).u32(0).u8(0).u8(1).u8(18).u8(3).word(5)
                                 : builder.writer().word(0x10).word(3).word(5);
    builder.section({.name = ".rela.dyn", .type = section_type::rela, .content = content});
    Warnings warnings;
    elf::Relocation relocation = decode(builder).relocationTables(warnings).at(0).relocations.at(0);
    EXPECT_EQ(relocation.type, is64 ? 0x011203U : 3U);
    EXPECT_EQ(relocation.info, relocation.type);
    EXPECT_EQ(relocation.addend, 5);

    ElfBuilder sparc(GetParam());
    sparc.machine = elf::machine::sparcV9;
    sparc.section({.name = ".rela.dyn",
                   .type = section_type::rela,
                   .content = sparc.writer().word(0x10).word(is64 ? 0xfffffe21 : 0x21).word(5)});
    relocation = decode(sparc).relocationTables(warnings).at(0).relocations.at(0);
    EXPECT_EQ(relocation.type, 0x21U);
    EXPECT_EQ(relocation.secondAddend, is64 ? -2 : 0);
    EXPECT_TRUE(warnings.empty());
}

TEST_P(AllLayouts, RelocationsWithoutSections)
{
    SegmentFile data(GetParam());
    ElfBuilder& builder = data.builder;
    const std::uint64_t word = GetParam().is64() ? 8 : 4;
    const std::uint64_t symbol = GetParam().is64() ? std::uint64_t{2} << 32U : 0x200;
    const auto table = builder.section(
        {.content = builder.writer().word(0x10).word(symbol | 6).word(1).word(0x20).word(symbol | 7).word(2),
         .address = 0x6000});
    const auto compact = builder.section({.content = builder.writer().word(0x30), .address = 0x7000});
    builder.segment(segment_type::load, table);
    builder.segment(segment_type::load, compact);
    const std::uint64_t symbolsSize = builder.at(data.symbols).content.size();
    Warnings warnings;
    // The whole table is also counted in the first one, as on SPARC.
    ElfDecoder file = data.decodeWith({{dynamic_tag::symbolTableSize, symbolsSize},
                                       {dynamic_tag::rela, 0x6000},
                                       {dynamic_tag::relaSize, 6 * word},
                                       {dynamic_tag::jumpRel, 0x6000 + 3 * word},
                                       {dynamic_tag::pltRelSize, 3 * word},
                                       {dynamic_tag::pltRel, dynamic_tag::rela},
                                       {dynamic_tag::relr, 0x7000},
                                       {dynamic_tag::relrSize, word}});
    auto tables = file.relocationTables(warnings);
    ASSERT_EQ(tables.size(), 3U);
    EXPECT_EQ(tables[0].section, "DT_RELR");
    EXPECT_EQ(tables[0].places, std::vector<std::uint64_t>{0x30});
    EXPECT_EQ(tables[1].section, "DT_RELA");
    ASSERT_EQ(tables[1].relocations.size(), 1U);
    EXPECT_EQ(tables[1].findSymbol(tables[1].relocations[0])->name, "second");
    EXPECT_EQ(tables[2].section, "DT_JMPREL");
    ASSERT_EQ(tables[2].relocations.size(), 1U);
    EXPECT_EQ(tables[2].relocations[0].addend, 2);
    EXPECT_TRUE(warnings.empty());

    file = data.decodeWith({{dynamic_tag::symbolTableSize, symbolsSize},
                            {dynamic_tag::rel, 0x6000},
                            {dynamic_tag::relSize, 1000},
                            {dynamic_tag::jumpRel, 0x9000},
                            {dynamic_tag::pltRelSize, 8}});
    tables = file.relocationTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    EXPECT_EQ(tables[0].section, "DT_REL");
    EXPECT_EQ(tables[0].relocations.size(), 3U);
    EXPECT_EQ(warnings.at(0), "the table of 1000 bytes at address 0x6000 is not in the file");
    EXPECT_EQ(warnings.back(), "the table of 8 bytes at address 0x9000 is not in the file");
}

TEST_P(AllLayouts, Notes)
{
    ElfBuilder builder(GetParam());
    const auto note = [&](std::size_t padding, std::string_view text)
    {
        Writer writer = builder.writer();
        writer.u32(4).u32(text.size()).u32(3).bytes(std::string_view("GNU\0", 4)).bytes(text);
        return Content(writer.bytes(std::string(padding, '\0')));
    };
    builder.section({.name = ".note.a",
                     .type = section_type::note,
                     .content = join({note(3, "12345"), note(0, "1234")}),
                     .alignment = 4});
    builder.section({.name = ".note.b",
                     .type = section_type::note,
                     .content = join({note(4, "1234"), note(0, "12345678")}),
                     .alignment = 8});
    builder.section(
        {.name = ".note.c", .type = section_type::note, .content = builder.writer().u32(0).u32(0).u32(9)});
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto tables = file.noteTables(warnings);
    EXPECT_TRUE(warnings.empty());
    ASSERT_EQ(tables.size(), 3U);
    EXPECT_EQ(tables[0].section, ".note.a");
    EXPECT_EQ(tables[0].offset, file.sections().at(1).offset);
    ASSERT_EQ(tables[0].notes.size(), 2U);
    EXPECT_EQ(tables[0].notes[0].owner, "GNU");
    EXPECT_EQ(tables[0].notes[0].type, 3U);
    EXPECT_EQ(tables[0].notes[0].description.size(), 5U);
    EXPECT_EQ(tables[0].notes[1].description.size(), 4U);
    ASSERT_EQ(tables[1].notes.size(), 2U);
    EXPECT_EQ(tables[1].notes[1].description.size(), 8U);
    EXPECT_EQ(tables[2].notes.at(0).owner, "");
}

TEST_P(AllLayouts, NotesInSegments)
{
    ElfBuilder builder(GetParam());
    const auto notes = builder.section(
        {.content = builder.writer().u32(2).u32(1).u32(3).bytes(std::string_view("A\0\0\0B", 5)),
         .address = 0x1000});
    builder.segment(segment_type::load, notes);
    builder.segment(segment_type::note, notes, 4);
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto tables = file.noteTables(warnings);
    ASSERT_EQ(tables.size(), 1U);
    EXPECT_EQ(tables[0].section, "");
    EXPECT_EQ(tables[0].notes.at(0).owner, "A");
    EXPECT_TRUE(warnings.empty());

    builder.at(notes).type = section_type::noBits;
    EXPECT_TRUE(decode(builder).noteTables(warnings).empty());
}

TEST(Tables, DamagedNotes)
{
    const auto check = [](const Content& content)
    {
        ElfBuilder builder;
        builder.section({.name = ".note", .type = section_type::note, .content = content});
        Warnings warnings;
        EXPECT_TRUE(decode(builder).noteTables(warnings).at(0).notes.empty());
        EXPECT_EQ(warnings, Warnings{"the note at offset 0x40 is damaged"});
    };
    const Writer writer{Layout{}};
    check(Writer(writer).u32(4).u32(100).u32(1).bytes(std::string_view("GNU\0", 4)));
    check(Writer(writer).u32(0xffffffff).u32(0xffffffff).u32(1));
    check(Writer(writer).u32(4).u32(0).u32(1).bytes("GNUX"));
}

TEST_P(AllLayouts, Groups)
{
    SymbolFile data(GetParam());
    ElfBuilder& builder = data.builder;
    const auto group = builder.section({.name = ".group",
                                        .type = section_type::group,
                                        .content = builder.writer().u32(1).u32(1).u32(2),
                                        .link = data.symbols,
                                        .info = 2});
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto groups = file.sectionGroups(warnings);
    ASSERT_EQ(groups.size(), 1U);
    EXPECT_EQ(groups[0].section, ".group");
    EXPECT_EQ(groups[0].signature, "second");
    EXPECT_EQ(groups[0].flags, 1U);
    EXPECT_EQ(groups[0].members, (std::vector<std::uint32_t>{1, 2}));
    EXPECT_TRUE(warnings.empty());

    const Warnings damaged{"the section group \".group\" is damaged"};
    builder.at(group).info = 3;
    EXPECT_TRUE(decode(builder).sectionGroups(warnings).empty());
    EXPECT_EQ(warnings, damaged);
    warnings.clear();
    builder.at(group).link = data.strings;
    EXPECT_TRUE(decode(builder).sectionGroups(warnings).empty());
    EXPECT_EQ(warnings, damaged);
    warnings.clear();
    builder.at(group).content.clear();
    EXPECT_TRUE(decode(builder).sectionGroups(warnings).empty());
    EXPECT_EQ(warnings, damaged);
}

TEST_P(AllLayouts, HashTables)
{
    ElfBuilder builder(GetParam());
    // Two buckets: 3 -> 1 and an empty one.
    const Content standard = builder.writer().u32(2).u32(4).u32(3).u32(0).u32(0).u32(0).u32(0).u32(1);
    const auto section = builder.section({.name = ".hash", .type = section_type::hash, .content = standard});
    // The first symbol in the table is 2. Three buckets: 2 and 3, none, 4.
    const Content gnu =
        builder.writer().u32(3).u32(2).u32(1).u32(5).word(0).u32(2).u32(0).u32(4).u32(10).u32(11).u32(13);
    const auto gnuSection =
        builder.section({.name = ".gnu.hash", .type = section_type::gnuHash, .content = gnu});
    Warnings warnings;
    const auto tables = decode(builder).hashTables(warnings);
    ASSERT_EQ(tables.size(), 2U);
    EXPECT_EQ(tables[0].bucketSizes, (std::vector<std::uint32_t>{2, 0}));
    EXPECT_FALSE(tables[0].gnu);
    EXPECT_EQ(tables[1].bucketSizes, (std::vector<std::uint32_t>{2, 0, 1}));
    EXPECT_TRUE(tables[1].gnu);
    EXPECT_TRUE(warnings.empty());

    const auto isDamaged = [&](std::uint32_t index, const Content& content)
    {
        ElfBuilder changed = builder;
        changed.at(index).content = content;
        Warnings problems;
        const std::size_t count = decode(changed).hashTables(problems).size();
        EXPECT_EQ(count, problems.empty() ? 2U : 1U);
        return !problems.empty();
    };
    for(std::size_t size = 0; size < standard.size(); size += 4)
    {
        EXPECT_TRUE(
            isDamaged(section, {standard.begin(), standard.begin() + static_cast<std::ptrdiff_t>(size)}));
    }
    for(std::size_t size = 0; size < gnu.size(); size += 4)
    {
        EXPECT_TRUE(isDamaged(gnuSection, {gnu.begin(), gnu.begin() + static_cast<std::ptrdiff_t>(size)}));
    }
    // A loop, an index that is too large, and one before the first symbol.
    EXPECT_TRUE(isDamaged(section, builder.writer().u32(1).u32(3).u32(1).u32(0).u32(2).u32(1)));
    EXPECT_TRUE(isDamaged(section, builder.writer().u32(1).u32(2).u32(5).u32(0).u32(0)));
    EXPECT_TRUE(isDamaged(gnuSection, builder.writer().u32(1).u32(5).u32(0).u32(0).u32(4).u32(1)));
    // Two buckets with the same chain.
    EXPECT_TRUE(isDamaged(gnuSection, builder.writer().u32(2).u32(1).u32(0).u32(0).u32(1).u32(1).u32(1)));
}

/// Two machines have numbers of 8 bytes in the table, if the file has 64 bits.
TEST_P(AllLayouts, HashTableOfS390)
{
    ElfBuilder builder(GetParam());
    builder.machine = elf::machine::s390;
    builder.section({.name = ".hash",
                     .type = section_type::hash,
                     .content = builder.writer().word(1).word(2).word(1).word(0).word(0)});
    Warnings warnings;
    EXPECT_EQ(decode(builder).hashTables(warnings).at(0).bucketSizes, std::vector<std::uint32_t>{1});
}

TEST_P(AllLayouts, HashTablesWithoutSections)
{
    SegmentFile data(GetParam());
    const auto hash = data.builder.section(
        {.content = data.builder.writer().u32(1).u32(3).u32(1).u32(0).u32(2).u32(0), .address = 0x6000});
    const auto gnu = data.builder.section(
        {.content = data.builder.writer().u32(1).u32(1).u32(0).u32(0).u32(1).u32(9), .address = 0x7000});
    data.builder.segment(segment_type::load, hash);
    data.builder.segment(segment_type::load, gnu);
    Warnings warnings;
    const ElfDecoder file = data.decodeWith({{dynamic_tag::hash, 0x6000}, {dynamic_tag::gnuHash, 0x7000}});
    const auto tables = file.hashTables(warnings);
    ASSERT_EQ(tables.size(), 2U);
    EXPECT_EQ(tables[0].section, "DT_HASH");
    EXPECT_EQ(tables[0].bucketSizes, std::vector<std::uint32_t>{2});
    EXPECT_EQ(tables[1].section, "DT_GNU_HASH");
    EXPECT_EQ(tables[1].bucketSizes, std::vector<std::uint32_t>{1});
    EXPECT_TRUE(warnings.empty());
}
