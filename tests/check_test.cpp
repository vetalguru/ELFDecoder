#include "elfcheck.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>

#include "elf_builder.h"
#include "layouts.h"

using elf::ElfDecoder;
using elf::Violation;
using elf::Warnings;

namespace dynamic_tag = elf::dynamic_tag;
namespace section_flag = elf::section_flag;
namespace section_type = elf::section_type;
namespace segment_type = elf::segment_type;

namespace
{

using Problems = std::vector<std::string>;

std::vector<Violation> check(const Content& content)
{
    ElfDecoder file;
    EXPECT_TRUE(file.parse(content)) << file.error();
    Warnings warnings;
    return checkFile(file, warnings);
}

Problems problems(const Content& content)
{
    Problems result;
    for(const Violation& violation : check(content))
    {
        result.emplace_back(violation.problem);
    }
    return result;
}

/// A file with nothing wrong, and its parts to spoil them.
struct Library
{
    explicit Library(Layout layout = {})
        : builder(layout)
    {
        constexpr std::uint64_t alloc = section_flag::alloc;
        const Content name = bytes({"\0one\0", 5});
        text = builder.section({.name = ".text",
                                .content = Content(16),
                                .flags = alloc | section_flag::code,
                                .address = 0x1230});
        strings = builder.section({.name = ".dynstr",
                                   .type = section_type::stringTable,
                                   .content = name,
                                   .flags = alloc,
                                   .address = 0x2000});
        symbols =
            builder.section({.name = ".dynsym",
                             .type = section_type::dynamicSymbols,
                             .content = join({builder.symbol(0, 0, 0), builder.symbol(1, 0x12, 1, 0x1230)}),
                             .flags = alloc,
                             .address = 0x3000,
                             .link = strings,
                             .info = 1});
        hash = builder.section({.name = ".hash",
                                .type = section_type::hash,
                                .content = builder.writer().u32(1).u32(2).u32(1).u32(0).u32(0),
                                .flags = alloc,
                                .address = 0x4000,
                                .link = symbols});
        relocations = builder.section({.name = ".rela.dyn",
                                       .type = section_type::rela,
                                       .content = builder.writer().word(0x7000).word(8).word(0x1000),
                                       .flags = alloc,
                                       .address = 0x5000,
                                       .link = symbols});
        dynamic = builder.section({.name = ".dynamic",
                                   .type = section_type::dynamic,
                                   .content = dynamicEntries({}),
                                   .flags = alloc | section_flag::write,
                                   .address = 0x6000,
                                   .link = strings});
        data = builder.section({.name = ".data",
                                .content = Content(16),
                                .flags = alloc | section_flag::write,
                                .address = 0x7000});
        for(const std::uint32_t section : {text, strings, symbols, hash, relocations, dynamic, data})
        {
            const std::uint32_t flags = section == data ? 6 : 4;
            builder.segment(segment_type::load, section, 1, flags);
        }
        builder.segment(segment_type::dynamic, dynamic);
    }

    /// Adds an empty section that is linked to another one.
    void add(std::uint32_t type, std::uint32_t link)
    {
        ElfBuilder::SectionData section;
        section.type = type;
        section.link = link;
        builder.section(section);
    }

    /// Entries that every library has, but with other values for some of the tags.
    [[nodiscard]] Content
    dynamicEntries(const std::vector<std::pair<std::uint64_t, std::uint64_t>>& others) const
    {
        const bool wide = builder.layout().is64();
        std::vector<std::pair<std::uint64_t, std::uint64_t>> entries{
            {dynamic_tag::hash, 0x4000},
            {dynamic_tag::stringTable, 0x2000},
            {dynamic_tag::symbolTable, 0x3000},
            {dynamic_tag::stringTableSize, 5},
            {dynamic_tag::symbolEntrySize, wide ? 24 : 16},
            {dynamic_tag::rela, 0x5000},
            {dynamic_tag::relaSize, wide ? 24 : 12},
            {dynamic_tag::relaEntrySize, wide ? 24 : 12},
        };
        for(const auto& [tag, value] : others)
        {
            const auto old = std::ranges::find(entries, tag, &std::pair<std::uint64_t, std::uint64_t>::first);
            if(old != entries.end())
            {
                entries.erase(old);
            }
            // 0 only removes the entry.
            if(value != 0)
            {
                entries.emplace_back(tag, value);
            }
        }
        entries.emplace_back(dynamic_tag::null, 0);
        return builder.dynamic(entries);
    }

    ElfBuilder builder;
    std::uint32_t text = 0;
    std::uint32_t strings = 0;
    std::uint32_t symbols = 0;
    std::uint32_t hash = 0;
    std::uint32_t relocations = 0;
    std::uint32_t dynamic = 0;
    std::uint32_t data = 0;
};

/// An object file with nothing wrong.
struct Object
{
    Object()
    {
        builder.type = elf::file_type::relocatable;
        builder.section({.name = ".group",
                         .type = section_type::group,
                         .content = builder.writer().u32(1).u32(2),
                         .link = 4,
                         .info = 1,
                         .entrySize = 4});
        builder.section({.name = ".text",
                         .content = Content(16),
                         .flags = section_flag::alloc | section_flag::code | section_flag::group});
        builder.section(
            {.name = ".strtab", .type = section_type::stringTable, .content = bytes({"\0one\0", 5})});
        builder.section({.name = ".symtab",
                         .type = section_type::symbolTable,
                         .content = join({builder.symbol(0, 0, 0), builder.symbol(1, 0x4, 0xfff1),
                                          builder.symbol(1, 0x12, 2)}),
                         .link = 3,
                         .info = 2});
        builder.section({.name = ".rela.text",
                         .type = section_type::rela,
                         .content = builder.writer().u64(16).u64(0).u64(0),
                         .link = 4,
                         .info = 2});
    }

    ElfBuilder builder;
};

constexpr std::uint32_t group = 1;
constexpr std::uint32_t code = 2;
constexpr std::uint32_t names = 3;
constexpr std::uint32_t symbolTable = 4;
constexpr std::uint32_t relocationTable = 5;

struct LibraryCase
{
    std::string_view problem;
    std::function<void(Library&)> spoil;
};

struct ObjectCase
{
    std::string_view problem;
    std::function<void(ElfBuilder&)> spoil;
};

/// Changes bytes of the ELF header, or of the first program header, which stands after it.
struct ByteCase
{
    std::string_view problem;
    std::size_t place;
    std::uint8_t value;
};

} // namespace

class CheckAllLayouts : public testing::TestWithParam<Layout>
{
};

INSTANTIATE_TEST_SUITE_P(Layouts, CheckAllLayouts, allLayouts(), layoutName);

TEST_P(CheckAllLayouts, GoodLibrary)
{
    EXPECT_EQ(problems(Library(GetParam()).builder.build()), Problems{});
}

TEST(Check, GoodObject)
{
    EXPECT_EQ(problems(Object().builder.build()), Problems{});
    EXPECT_EQ(problems(ElfBuilder().build()), Problems{"a program or a library has no program headers"});
}

TEST(Check, Header)
{
    const Content good = Library().builder.build();
    const std::vector<ByteCase> cases{
        {"the padding of the identification is not zero", 12, 1},
        {"the file has no type", 16, 0},
        {"the type is reserved", 17, 1},
        {"the file has no machine", 18, 0},
        {"the version is not 1", 20, 2},
        {"the entry point is outside of the loaded segments", 26, 1},
        {"the size of the header is wrong", 52, 65},
        {"the type of a segment is reserved", 64, 5},
        {"the type of a segment is reserved", 64, 9},
        {"a segment has reserved flags", 69, 1},
        {"a segment has more bytes in the file than in memory", 64 + 40, 8},
        {"the alignment of a segment is not a power of two", 64 + 48, 3},
        {"the address and the offset of a segment do not match its alignment", 64 + 48, 32},
        {"a segment goes past the end of the file", 64 + 13, 0x70},
        {"the loaded segments are not in the order of their addresses", 64 + 17, 0x40},
    };
    for(const ByteCase& expected : cases)
    {
        Content content = good;
        content.at(expected.place) = expected.value;
        const Problems found = problems(content);
        EXPECT_NE(std::ranges::find(found, expected.problem), found.end()) << expected.problem;
    }
    Content content = good;
    content.at(64) = 0;
    const Problems found = problems(content);
    EXPECT_EQ(std::ranges::find(found, "the type of a segment is reserved"), found.end());
}

TEST(Check, FirstSection)
{
    // The numbers in the header are in the first section only if they do not fit.
    const std::vector<std::pair<std::string_view, std::size_t>> cases{
        {"the first section header is not empty", 4},
        {"the first section header has a wrong number of sections", 32},
        {"the first section header has a wrong index of the section names", 40},
        {"the first section header has a wrong number of segments", 44}};
    const Content good = Object().builder.build();
    ElfDecoder file;
    ASSERT_TRUE(file.parse(good));
    for(const auto& [problem, field] : cases)
    {
        Content content = good;
        content.at(static_cast<std::size_t>(file.header().sectionsOffset) + field) = 1;
        EXPECT_EQ(problems(content), Problems{std::string(problem)});
    }
    Object object;
    object.builder.sectionNames = 2;
    EXPECT_EQ(problems(object.builder.build()), Problems{"the section with the names is not a string table"});
    ElfBuilder empty;
    empty.type = elf::file_type::relocatable;
    empty.withSections = false;
    EXPECT_EQ(problems(empty.build()), Problems{"an object file has no section headers"});
}

TEST(Check, Libraries)
{
    const auto setDynamic = [](const std::vector<std::pair<std::uint64_t, std::uint64_t>>& others)
    {
        return [others](Library& library)
        {
            library.builder.at(library.dynamic).content = library.dynamicEntries(others);
        };
    };
    const auto addSegment = [](std::uint32_t type, std::uint32_t flags = 4)
    {
        return [type, flags](Library& library)
        {
            library.builder.segment(type, library.data, 1, flags);
        };
    };
    const std::vector<LibraryCase> cases{
        {"the interpreter stands after a loaded segment", addSegment(segment_type::interpreter)},
        {"the segment with the program headers stands after a loaded one",
         addSegment(segment_type::programHeaders)},
        {"the segment with the program headers has another offset than the table",
         addSegment(segment_type::programHeaders)},
        {"there is more than one dynamic segment", addSegment(segment_type::dynamic)},
        {"the segment for thread-local data is not read-only", addSegment(segment_type::threadLocal, 6)},
        {"there is more than one interpreter",
         [&](Library& library)
         {
             addSegment(segment_type::interpreter)(library);
             addSegment(segment_type::interpreter)(library);
         }},
        {"there is more than one segment with the program headers",
         [&](Library& library)
         {
             addSegment(segment_type::programHeaders)(library);
             addSegment(segment_type::programHeaders)(library);
         }},
        {"there is more than one segment for thread-local data",
         [&](Library& library)
         {
             addSegment(segment_type::threadLocal)(library);
             addSegment(segment_type::threadLocal)(library);
         }},
        {"a mandatory entry is missing", setDynamic({{dynamic_tag::stringTableSize, 0}})},
        {"nothing says how many symbols there are", setDynamic({{dynamic_tag::hash, 0}})},
        {"an entry needs another one that is missing", setDynamic({{dynamic_tag::relaEntrySize, 0}})},
        {"the size of an entry is wrong", setDynamic({{dynamic_tag::relaEntrySize, 23}})},
        {"an entry has an address outside of the loaded segments", setDynamic({{dynamic_tag::init, 0x9000}})},
        {"an entry has an address outside of the loaded segments", setDynamic({{dynamic_tag::init, 0x10}})},
        {"the type of the relocations for functions is wrong", setDynamic({{dynamic_tag::pltRel, 5}})},
        {"a relocation is outside of the loaded segments",
         [](Library& library)
         {
             library.builder.at(library.relocations).content =
                 library.builder.writer().u64(0x9000).u64(8).u64(0x1230);
         }},
        {"a relocation changes a read-only segment, and TEXTREL does not say so",
         [](Library& library)
         {
             library.builder.at(library.relocations).content =
                 library.builder.writer().u64(0x1230).u64(8).u64(0x1230);
         }},
        {"a linked file has a hidden symbol that is not local",
         [](Library& library)
         {
             library.builder.at(library.symbols).content =
                 join({library.builder.symbol(0, 0, 0), library.builder.symbol(1, 0x12, 1, 0, 0, 2)});
         }},
        {"a linked file has a common symbol",
         [](Library& library)
         {
             library.builder.at(library.symbols).content =
                 join({library.builder.symbol(0, 0, 0), library.builder.symbol(1, 0x12, 0xfff2)});
         }},
        {"the hash table has another number of symbols than the symbol table",
         [](Library& library)
         {
             library.builder.at(library.hash).content =
                 library.builder.writer().u32(1).u32(3).u32(1).u32(0).u32(0).u32(0);
         }},
        {"a file that is not an object file has a group",
         [](Library& library)
         {
             library.add(section_type::group, library.symbols);
         }},
        {"there is more than one section of a type that may be there once",
         [](Library& library)
         {
             library.add(section_type::hash, library.symbols);
         }},
    };
    for(const LibraryCase& expected : cases)
    {
        Library library;
        expected.spoil(library);
        const Problems found = problems(library.builder.build());
        EXPECT_NE(std::ranges::find(found, expected.problem), found.end())
            << expected.problem << testing::PrintToString(found);
    }
}

/// These are not problems.
TEST(Check, AllowedInLibraries)
{
    Library library;
    ElfBuilder& builder = library.builder;
    // Relocations in the code, and the library says so, by a tag or by a flag.
    builder.at(library.relocations).content = builder.writer().u64(0x1230).u64(8).u64(0x1230);
    builder.at(library.dynamic).content = library.dynamicEntries({{dynamic_tag::textRel, 1}});
    EXPECT_EQ(problems(builder.build()), Problems{});
    builder.at(library.dynamic).content = library.dynamicEntries({{dynamic_tag::flags, 4}});
    EXPECT_EQ(problems(builder.build()), Problems{});
    // Relocations that are not loaded, and empty ones.
    builder.at(library.dynamic).content = library.dynamicEntries({});
    builder.at(library.relocations).flags = 0;
    EXPECT_EQ(problems(builder.build()), Problems{});
    builder.at(library.relocations).flags = section_flag::alloc;
    builder.at(library.relocations).content = Content(24);
    EXPECT_EQ(problems(builder.build()), Problems{});
    // The GNU hash table in place of the other one.
    builder.at(library.dynamic).content =
        library.dynamicEntries({{dynamic_tag::hash, 0}, {dynamic_tag::gnuHash, 0x4000}});
    EXPECT_EQ(problems(builder.build()), Problems{});
}

/// A file with the debug information of another one has only the headers of most sections.
TEST(Check, DebugFile)
{
    Library library;
    for(const std::uint32_t section : {library.text, library.strings, library.symbols, library.hash,
                                       library.relocations, library.dynamic, library.data})
    {
        ElfBuilder::SectionData& data = library.builder.at(section);
        data.type = section_type::noBits;
        data.size = data.content.size();
        data.content.clear();
    }
    library.add(section_type::hash, library.symbols);
    library.add(section_type::rela, library.symbols);
    library.add(section_type::dynamic, library.strings);
    for(const std::string& problem : problems(library.builder.build()))
    {
        EXPECT_EQ(problem.find("section"), std::string::npos) << problem;
    }
}

TEST(Check, Objects)
{
    const auto addSection = [](const ElfBuilder::SectionData& section)
    {
        return [section](ElfBuilder& builder)
        {
            builder.section(section);
        };
    };
    const auto setSymbol = [](const Content& symbol, std::uint32_t locals = 2)
    {
        return [symbol, locals](ElfBuilder& builder)
        {
            builder.at(symbolTable).content =
                join({builder.symbol(0, 0, 0), builder.symbol(1, 0x4, 0xfff1), symbol});
            builder.at(symbolTable).info = locals;
        };
    };
    const ElfBuilder writer;
    const std::vector<ObjectCase> cases{
        {"the type of a section is reserved", addSection({.type = 10})},
        {"the type of a section is reserved", addSection({.type = 40})},
        {"the alignment of a section is not a power of two", addSection({.alignment = 3})},
        {"the address of a section does not match its alignment", addSection({.address = 3, .alignment = 2})},
        {"a section goes past the end of the file", addSection({.size = 100000})},
        {"a section has reserved flags", addSection({.flags = 0x1000})},
        {"thread-local data is not in the memory image", addSection({.flags = section_flag::threadLocal})},
        {"a section to merge has no valid size of its entries", addSection({.flags = section_flag::merge})},
        {"a section to merge has no valid size of its entries",
         addSection({.content = Content(3), .flags = section_flag::merge, .entrySize = 2})},
        {"a section that is loaded or has no content is compressed",
         addSection({.flags = section_flag::alloc | section_flag::compressed})},
        {"a section that is loaded or has no content is compressed",
         addSection({.type = section_type::noBits, .flags = section_flag::compressed})},
        {"an object file has compact relative relocations", addSection({.type = section_type::relr})},
        {"the link of a section is not a section", addSection({.link = 100})},
        {"the info of a section is not a section",
         addSection({.flags = section_flag::infoLink, .info = 100})},
        {"a section is linked to one of a wrong type",
         addSection({.type = section_type::symbolTable, .link = code})},
        {"a section is linked to one of a wrong type",
         addSection({.type = section_type::hash, .link = code})},
        {"a section is linked to one of a wrong type",
         addSection({.type = section_type::rela, .info = code})},
        {"relocations are for a section that does not exist",
         addSection({.type = section_type::rela, .link = symbolTable})},
        {"relocations are for a section that does not exist",
         addSection({.type = section_type::rela, .link = symbolTable, .info = 100})},
        {"a section has another type than its name says", addSection({.name = ".bss"})},
        {"a section does not have the flags that its name says",
         addSection({.name = ".data", .flags = section_flag::alloc})},
        {"a string table does not start with a zero byte",
         addSection({.type = section_type::stringTable, .content = {1, 0}})},
        {"a string table does not end with a zero byte",
         addSection({.type = section_type::stringTable, .content = {0, 1}})},
        {"a section overlaps with another one",
         [](ElfBuilder& builder)
         {
             builder.at(code).size = 17;
         }},
        {"the section of a group has flags",
         [](ElfBuilder& builder)
         {
             builder.at(group).flags = section_flag::alloc;
         }},
        {"a group has reserved flags",
         [](ElfBuilder& builder)
         {
             builder.at(group).content = builder.writer().u32(2).u32(2);
         }},
        {"a member of a group does not exist",
         [](ElfBuilder& builder)
         {
             builder.at(group).content = builder.writer().u32(1).u32(100).u32(0);
         }},
        {"a group stands after its members",
         [](ElfBuilder& builder)
         {
             builder.section(builder.at(group));
         }},
        {"a section is in more than one group",
         [](ElfBuilder& builder)
         {
             builder.section(builder.at(group));
         }},
        {"a member of a group does not have the flag for it",
         [](ElfBuilder& builder)
         {
             builder.at(code).flags = section_flag::alloc | section_flag::code;
         }},
        {"a section has the flag of a group but is in none", addSection({.flags = section_flag::group})},
        {"the first symbol is not empty",
         [](ElfBuilder& builder)
         {
             builder.at(symbolTable).content = join({builder.symbol(0, 1, 0), builder.symbol(1, 4, 0xfff1)});
         }},
        {"the info of a symbol table is not the number of local symbols",
         setSymbol(writer.symbol(1, 0x12, 2), 3)},
        {"a local symbol stands after a global one",
         setSymbol(join({writer.symbol(1, 0x12, 2), writer.symbol(1, 0x2, 2)}), 4)},
        {"the type of a symbol is reserved", setSymbol(writer.symbol(1, 0x17, 2))},
        {"the binding of a symbol is reserved", setSymbol(writer.symbol(1, 0x32, 2))},
        {"the section of a symbol is reserved", setSymbol(writer.symbol(1, 0x12, 0xfff0))},
        {"the section of a symbol does not exist", setSymbol(writer.symbol(1, 0x12, 100))},
        {"a local symbol is protected", setSymbol(writer.symbol(1, 0x2, 2, 0, 0, 3), 3)},
        {"the symbol for a source file is not local or not absolute",
         setSymbol(writer.symbol(1, 0x14, 0xfff1))},
        {"the symbol for a source file is not local or not absolute", setSymbol(writer.symbol(1, 0x4, 2), 3)},
        {"the alignment of a common symbol is not a power of two",
         setSymbol(writer.symbol(1, 0x11, 0xfff2, 3))},
        {"a thread-local symbol is in a section for other data", setSymbol(writer.symbol(1, 0x16, 2))},
        {"a relocation is outside of its section",
         [](ElfBuilder& builder)
         {
             builder.at(relocationTable).content = builder.writer().u64(17).u64(0).u64(0);
         }},
    };
    for(const ObjectCase& expected : cases)
    {
        Object object;
        expected.spoil(object.builder);
        const Problems found = problems(object.builder.build());
        EXPECT_NE(std::ranges::find(found, expected.problem), found.end())
            << expected.problem << testing::PrintToString(found);
    }
}

TEST(Check, AllowedInObjects)
{
    Object object;
    ElfBuilder& builder = object.builder;
    builder.at(symbolTable).content = join(
        {builder.symbol(0, 0, 0), builder.symbol(1, 0x4, 0xfff1), builder.symbol(1, 0x11, 0xfff2, 16),
         builder.symbol(1, 0x12, 0xff00), builder.symbol(1, 0x1a, 2, 0, 0, 2), builder.symbol(1, 0x10, 0)});
    builder.section({.flags = section_flag::merge | section_flag::strings});
    builder.section({.type = section_type::stringTable});
    builder.section({.type = section_type::group, .link = symbolTable});
    EXPECT_EQ(problems(builder.build()), Problems{});
    // The members of an unused header have no meaning.
    builder.section({.type = 0, .link = 100, .alignment = 3});
    EXPECT_EQ(problems(builder.build()), Problems{});
}

/// The same problem is reported once, with the first place and the number of places.
TEST(Check, Places)
{
    Object object;
    object.builder.section({.name = ".a", .type = 40});
    object.builder.section({.name = ".b", .type = 41});
    const std::vector<Violation> violations = check(object.builder.build());
    ASSERT_EQ(violations.size(), 1U);
    EXPECT_EQ(violations[0].chapter, "Sections");
    EXPECT_EQ(violations[0].place, "section 6 (.a)");
    EXPECT_EQ(violations[0].count, 2U);
    object.builder.at(names).content = bytes({"\0one", 4});
    EXPECT_EQ(check(object.builder.build()).at(0).chapter, "String table");
}
