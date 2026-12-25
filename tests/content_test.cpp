#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>

#include "elf_builder.h"
#include "elfdecoder.h"
#include "layouts.h"
#include "relocate.h"

namespace dynamic_tag = elf::dynamic_tag;
namespace machine = elf::machine;
namespace section_flag = elf::section_flag;
namespace section_type = elf::section_type;
namespace segment_type = elf::segment_type;
using elf::ElfDecoder;
using elf::RelocationTable;
using elf::Warnings;

INSTANTIATE_TEST_SUITE_P(Content, AllLayouts, allLayouts(), layoutName);

namespace
{

Content packed(const std::string& name)
{
    std::ifstream file(ELFDECODER_TEST_DATA "/packed/" + name, std::ios::binary);
    EXPECT_TRUE(file) << name;
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// A compressed section with the header of the standard.
Content compressed(Layout layout, std::uint32_t type, std::uint64_t size, const Content& data)
{
    Writer header(layout);
    header.u32(type);
    if(layout.is64())
    {
        header.u32(0);
    }
    header.word(size).word(1);
    return join({header, data});
}

struct Unpacked
{
    std::optional<elf::SectionContent> content;
    Warnings warnings;
};

Unpacked unpack(const ElfBuilder& builder, std::uint32_t section)
{
    const ElfDecoder file = decode(builder);
    Unpacked result;
    result.content = file.unpackedContent(file.sections().at(section), result.warnings);
    return result;
}

} // namespace

TEST_P(AllLayouts, UnpackedContent)
{
    ElfBuilder builder(GetParam());
    const auto zlib = builder.section({.name = ".debug_1",
                                       .content = compressed(GetParam(), 1, 20000, packed("text.zlib")),
                                       .flags = section_flag::compressed});
    const auto zstd = builder.section({.name = ".debug_2",
                                       .content = compressed(GetParam(), 2, 20000, packed("text.zst")),
                                       .flags = section_flag::compressed});
    Content old = bytes("ZLIB");
    old.insert(old.end(), {0, 0, 0, 0, 0, 0, 0x4e, 0x20});
    const auto oldStyle = builder.section({.name = ".zdebug_3", .content = join({old, packed("text.zlib")})});
    const auto plain = builder.section({.name = ".zdebug_4", .content = bytes("ZLIBand so on")});
    builder.at(plain).name = ".text";

    const Unpacked first = unpack(builder, zlib);
    ASSERT_TRUE(first.content);
    EXPECT_EQ(first.content->bytes.size(), 20000U);
    EXPECT_NE(first.content->unpacked, nullptr);
    const Unpacked second = unpack(builder, zstd);
    ASSERT_TRUE(second.content);
    EXPECT_EQ(second.content->bytes.size(), 20000U);
    const Unpacked third = unpack(builder, oldStyle);
    ASSERT_TRUE(third.content);
    EXPECT_TRUE(std::ranges::equal(third.content->bytes, first.content->bytes));
    const Unpacked fourth = unpack(builder, plain);
    ASSERT_TRUE(fourth.content);
    EXPECT_EQ(fourth.content->bytes.size(), 13U);
    EXPECT_EQ(fourth.content->unpacked, nullptr);
    for(const Unpacked& result : {first, second, third, fourth})
    {
        EXPECT_EQ(result.warnings, Warnings{});
    }
}

TEST_P(AllLayouts, CannotUnpack)
{
    ElfBuilder builder(GetParam());
    const auto add = [&](const std::string& name, const Content& content)
    {
        return builder.section({.name = name, .content = content, .flags = section_flag::compressed});
    };
    const auto short1 = add("short", bytes("12"));
    const auto unknown = add("unknown", compressed(GetParam(), 3, 10, bytes("1234")));
    const auto large = add("large", compressed(GetParam(), 2, 0xf0000000, bytes("1234")));
    const auto damaged = add("damaged", compressed(GetParam(), 1, 10, bytes("1234")));
    const auto outside = builder.section({.name = "outside", .content = bytes("1"), .size = 100000});
    const auto check = [&](std::uint32_t section, const std::string& warning)
    {
        const Unpacked result = unpack(builder, section);
        EXPECT_FALSE(result.content);
        EXPECT_EQ(result.warnings, Warnings{warning});
    };
    check(short1, "section \"short\" has no whole compression header");
    check(unknown, "section \"unknown\" cannot be unpacked: its compression is not known");
    check(large, "section \"large\" cannot be unpacked: a size of 4026531840 bytes is not believable");
    check(damaged, "section \"damaged\" cannot be unpacked: it has no zlib header");
    const Unpacked result = unpack(builder, outside);
    EXPECT_TRUE(result.content);
    EXPECT_EQ(result.warnings, Warnings{"section \"outside\" goes past the end of the file"});
}

TEST_P(AllLayouts, SectionsOfSegments)
{
    ElfBuilder builder(GetParam());
    constexpr std::uint64_t alloc = section_flag::alloc;
    const auto text =
        builder.section({.name = ".text", .content = Content(64), .flags = alloc, .address = 0x1000});
    const auto empty = builder.section({.name = ".empty", .flags = alloc, .address = 0x1040});
    const auto templates = builder.section({.name = ".tdata",
                                            .content = Content(16),
                                            .flags = alloc | section_flag::threadLocal,
                                            .address = 0x2000});
    const auto notes = builder.section({.name = ".note", .type = section_type::note, .content = Content(8)});
    for(const auto type : {segment_type::load, segment_type::programHeaders, segment_type::threadLocal})
    {
        builder.segment(type, text);
    }
    builder.segment(segment_type::threadLocal, templates);
    builder.segment(segment_type::note, notes);
    builder.segment(segment_type::load, notes);
    const ElfDecoder file = decode(builder);
    using Indexes = std::vector<std::uint32_t>;
    std::vector<Indexes> found;
    for(const elf::Segment& segment : file.segments())
    {
        found.push_back(file.sectionsOf(segment));
    }
    // The empty section is at the end of the segment, so it does not belong to it.
    EXPECT_EQ(empty, 2U);
    EXPECT_EQ(found, (std::vector<Indexes>{{text}, {}, {}, {templates}, {notes}, {}}));
}

/// An empty section inside of a segment belongs to it, but not where a table for one purpose starts.
TEST(Content, EmptySections)
{
    ElfBuilder builder;
    const auto first = builder.section({.name = "empty", .type = section_type::note});
    const auto second = builder.section({.name = "notes", .type = section_type::note, .content = Content(8)});
    builder.segment(segment_type::note, second);
    builder.segment(0x60000000, second);
    const ElfDecoder file = decode(builder);
    EXPECT_EQ(file.sectionsOf(file.segments().at(0)), std::vector{second});
    EXPECT_EQ(file.sectionsOf(file.segments().at(1)), (std::vector{first, second}));
}

namespace
{

struct Change
{
    std::uint16_t machine = 0;
    std::uint32_t type = 0;
    std::uint64_t symbol = 0;
    std::int64_t addend = 0;
};

/// What relocations at place 8 of a section make from 16 bytes.
Content relocated(Layout layout, const Content& before, const std::vector<Change>& changes,
                  RelocationTable::Kind kind = RelocationTable::Kind::Rela)
{
    ElfBuilder builder(layout);
    builder.machine = changes.at(0).machine;
    builder.type = elf::file_type::relocatable;
    const ElfDecoder file = decode(builder);
    auto symbols = std::make_shared<elf::SymbolTable>();
    symbols->symbols.emplace_back();
    RelocationTable table{.targetIndex = 5, .kind = kind};
    for(const Change& change : changes)
    {
        symbols->symbols.push_back({.value = change.symbol});
        table.relocations.push_back({.offset = 8,
                                     .type = change.type,
                                     .symbol = static_cast<std::uint32_t>(symbols->symbols.size() - 1),
                                     .addend = change.addend});
    }
    table.symbols = symbols;
    const elf::Relocator relocator(elf::Image(file), {table});
    // cppcheck-suppress passedByValue ; it is changed
    const auto apply = [&](std::uint32_t section, Content content)
    {
        relocator.apply(section, 0, content);
        return content;
    };
    EXPECT_EQ(apply(4, before), before);
    return apply(5, before);
}

} // namespace

TEST_P(AllLayouts, RelocatedNumbers)
{
    const Layout layout = GetParam();
    const auto number = [&](auto write)
    {
        Writer writer(layout);
        writer.u64(0);
        write(writer);
        Content content = writer;
        content.resize(16);
        return content;
    };
    const Content before = number(
        [](Writer& writer)
        {
            writer.u32(0x10).u32(0);
        });
    const Content four = number(
        [](Writer& writer)
        {
            writer.u32(0x1234).u32(0);
        });
    EXPECT_EQ(relocated(layout, before, {{machine::amd64, 10, 0x1200, 0x34}}), four);
    EXPECT_EQ(relocated(layout, before, {{machine::i386, 1, 0x1224, 0}}, RelocationTable::Kind::Rel), four);
    // The address that the file was linked to does not depend on a symbol.
    EXPECT_EQ(relocated(layout, before, {{machine::i386, 8, 99, 0x1234}}), four);
    // The distance from place 8.
    EXPECT_EQ(relocated(layout, before, {{machine::amd64, 2, 0x1200, 0x3c}}), four);
    EXPECT_EQ(relocated(layout, before, {{machine::amd64, 1, 0x1234567800000000, 0x55}}),
              number(
                  [](Writer& writer)
                  {
                      writer.u64(0x1234567800000055);
                  }));
    // A difference of two symbols.
    EXPECT_EQ(relocated(layout, before, {{machine::riscV, 35, 0x2224, 0}, {machine::riscV, 39, 0x1000, 0}}),
              four);
    // Relocations for code, and unknown ones, change nothing.
    EXPECT_EQ(relocated(layout, before, {{machine::riscV, 18, 1, 0}}), before);
    EXPECT_EQ(relocated(layout, before, {{77, 1, 1, 0}}), before);
}

TEST(Content, RelocatedParts)
{
    const Content before{0, 0, 0, 0, 0, 0, 0, 0, 0xc1, 0x82, 0x03, 0xff};
    // Only 6 bits of a byte.
    Content expected = before;
    expected[8] = 0xe0;
    EXPECT_EQ(relocated({}, before, {{machine::riscV, 53, 0x20, 0}}), expected);
    // A LEB128 number keeps its length.
    expected = before;
    expected[8] = 0x85;
    expected[9] = 0x80;
    expected[10] = 0;
    EXPECT_EQ(relocated({}, before, {{machine::riscV, 60, 7, 0}, {machine::riscV, 61, 2, 0}}), expected);
    // Numbers that are not whole.
    EXPECT_EQ(relocated({}, before, {{machine::amd64, 1, 7, 0}}), before);
    const Content endless{0, 0, 0, 0, 0, 0, 0, 0, 0x81, 0x82};
    EXPECT_EQ(relocated({}, endless, {{machine::riscV, 60, 7, 0}}), endless);
}

TEST_P(AllLayouts, FunctionArraysOfObject)
{
    ElfBuilder builder(GetParam());
    builder.type = elf::file_type::relocatable;
    builder.machine = GetParam().is64() ? machine::amd64 : machine::sparc;
    const std::uint32_t absolute = GetParam().is64() ? 1 : 3;
    const auto strings =
        builder.section({.name = ".strtab", .type = 3, .content = bytes({"\0start\0other\0", 13})});
    const auto text = builder.section({.name = ".text", .content = Content(64)});
    const auto symbols =
        builder.section({.name = ".symtab",
                         .type = section_type::symbolTable,
                         .content = join({builder.symbol(0, 0, 0), builder.symbol(0, 3, 2),
                                          builder.symbol(1, 2, 2, 0x20), builder.symbol(7, 0x10, 0)}),
                         .link = strings});
    const std::size_t size = GetParam().is64() ? 8 : 4;
    const auto array = builder.section(
        {.name = ".init_array", .type = section_type::initArray, .content = Content(3 * size)});
    const auto info = [&](std::uint64_t symbol)
    {
        return symbol << (GetParam().is64() ? 32U : 8U) | absolute;
    };
    Writer relocations = builder.writer();
    relocations.word(0).word(info(1)).word(0x20);
    relocations.word(size).word(info(3)).word(0);
    relocations.word(2 * size).word(info(1)).word(0x24);
    builder.section({.name = ".rela.init_array",
                     .type = section_type::rela,
                     .content = relocations,
                     .link = symbols,
                     .info = array});
    EXPECT_EQ(text, 2U);

    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto arrays = file.functionArrays(warnings);
    EXPECT_EQ(warnings, Warnings{});
    ASSERT_EQ(arrays.size(), 1U);
    EXPECT_EQ(arrays[0].section, ".init_array");
    EXPECT_EQ(arrays[0].kind, elf::FunctionArray::Kind::Init);
    ASSERT_EQ(arrays[0].functions.size(), 3U);
    EXPECT_EQ(arrays[0].functions[0].address, 0x20U);
    EXPECT_EQ(arrays[0].functions[0].name, "start");
    EXPECT_EQ(arrays[0].functions[1].place, size);
    EXPECT_EQ(arrays[0].functions[1].name, "other");
    EXPECT_EQ(arrays[0].functions[2].address, 0x24U);
    EXPECT_EQ(arrays[0].functions[2].name, "");
}

TEST_P(AllLayouts, FunctionArraysWithoutSections)
{
    ElfBuilder builder(GetParam());
    const auto array =
        builder.section({.content = builder.writer().word(0x10).word(0x20).word(0x30), .address = 0x1000});
    builder.segment(segment_type::load, array);
    const std::uint64_t size = GetParam().is64() ? 8 : 4;
    const auto dynamic = builder.section({.content = builder.dynamic({{dynamic_tag::preInitArray, 0x1000},
                                                                      {dynamic_tag::preInitArraySize, size},
                                                                      {dynamic_tag::finiArray, 0x1000 + size},
                                                                      {dynamic_tag::finiArraySize, 2 * size},
                                                                      {dynamic_tag::null, 0}})});
    builder.segment(segment_type::dynamic, dynamic);
    builder.withSections = false;
    Warnings warnings;
    const ElfDecoder file = decode(builder);
    const auto arrays = file.functionArrays(warnings);
    EXPECT_EQ(warnings, Warnings{});
    ASSERT_EQ(arrays.size(), 2U);
    EXPECT_EQ(arrays[0].section, "DT_PREINIT_ARRAY");
    EXPECT_EQ(arrays[0].kind, elf::FunctionArray::Kind::PreInit);
    EXPECT_EQ(arrays[0].functions.at(0).address, 0x10U);
    EXPECT_EQ(arrays[1].kind, elf::FunctionArray::Kind::Fini);
    EXPECT_EQ(arrays[1].functions.at(1).address, 0x30U);
    EXPECT_EQ(arrays[1].functions.at(1).place, 0x1000 + 2 * size);
}

/// Many sections can share their content in a forged file.
TEST(Content, OverlappingFunctionArrays)
{
    ElfBuilder builder;
    const auto content =
        builder.section({.name = ".init_array", .type = section_type::initArray, .content = Content(4000)});
    Content file = builder.build();
    ElfDecoder decoder;
    ASSERT_TRUE(decoder.parse(file));
    // The next section gets the header of the array too.
    const auto headers = static_cast<std::size_t>(decoder.header().sectionsOffset);
    std::copy_n(file.begin() + static_cast<std::ptrdiff_t>(headers + std::size_t{content} * 64), 64,
                file.begin() + static_cast<std::ptrdiff_t>(headers + (std::size_t{content} + 1) * 64));
    ASSERT_TRUE(decoder.parse(file));
    Warnings warnings;
    EXPECT_EQ(decoder.functionArrays(warnings).size(), 1U);
    ASSERT_EQ(warnings.size(), 1U);
    EXPECT_TRUE(contains(warnings[0], "are left out: they overlap with others"));
}
