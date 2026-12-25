#include "elfarchive.h"

#include <gtest/gtest.h>

#include <format>

#include "elf_builder.h"

using elf::Archive;
using elf::Warnings;

namespace
{

/// A member with its header, padded to an even size.
Content member(std::string_view name, const Content& content, std::string_view end = "`\n")
{
    const std::string header = std::format("{:<16}{:<12}{:<6}{:<6}{:<8}{:<10}{}", name, 1700000000, 1000, 100,
                                           "100644", content.size(), end);
    return join({bytes(header), content, Content(content.size() % 2, '\n')});
}

Archive parse(const std::vector<Content>& parts, std::string_view magic = "!<arch>\n")
{
    std::vector<Content> all{bytes(magic)};
    all.insert(all.end(), parts.begin(), parts.end());
    Archive archive;
    EXPECT_TRUE(archive.parse(join(all)));
    return archive;
}

Writer big(elf::Class fileClass = elf::Class::Elf32)
{
    return Writer(Layout{fileClass, elf::ByteOrder::Big});
}

/// Names of the symbols and of the members that have them.
std::vector<std::string> symbols(const Archive& archive)
{
    std::vector<std::string> result;
    for(const elf::ArchiveSymbol& symbol : archive.symbols())
    {
        const elf::ArchiveMember* const found = archive.findMember(symbol.member);
        result.push_back(std::string(symbol.name) + " " + std::string(found != nullptr ? found->name : "?"));
    }
    return result;
}

using Names = std::vector<std::string>;

} // namespace

TEST(Archive, Gnu)
{
    const Content index = join({big().u32(3).u32(184).u32(248).u32(7), bytes({"one\0two\0lost\0", 13})});
    const Content names = bytes("a_long_name_of_a_file.o/\n");
    const Archive archive = parse(
        {member("/", index), member("//", names), member("/0", bytes("abc")), member("b.o/", bytes("12"))});
    ASSERT_EQ(archive.members().size(), 2U);
    const elf::ArchiveMember& first = archive.members()[0];
    EXPECT_EQ(first.name, "a_long_name_of_a_file.o");
    EXPECT_EQ(first.size, 3U);
    EXPECT_EQ(first.modificationTime, 1700000000U);
    EXPECT_EQ(first.user, 1000U);
    EXPECT_EQ(first.group, 100U);
    EXPECT_EQ(first.mode, 0100644U);
    EXPECT_EQ(Content(first.content.begin(), first.content.end()), bytes("abc"));
    EXPECT_EQ(archive.members()[1].name, "b.o");
    EXPECT_FALSE(archive.isThin());
    EXPECT_EQ(symbols(archive), (Names{"one a_long_name_of_a_file.o", "two b.o", "lost ?"}));
    EXPECT_EQ(archive.warnings(), Warnings{});
}

TEST(Archive, LargeIndex)
{
    const Content index = join({big(elf::Class::Elf64).u64(1).u64(8 + 60 + 20), bytes({"one\0", 4})});
    EXPECT_EQ(symbols(parse({member("/SYM64/", index), member("x.o/", {})})), Names{"one x.o"});
}

TEST(Archive, Thin)
{
    const Archive archive =
        parse({member("//", bytes("dir/x.o/\n")), bytes(std::format("{:<48}{:<10}`\n", "/0", 1234)),
               bytes(std::format("{:<48}{:<10}`\n", "y.o/", 5))},
              "!<thin>\n");
    EXPECT_TRUE(archive.isThin());
    ASSERT_EQ(archive.members().size(), 2U);
    EXPECT_EQ(archive.members()[0].name, "dir/x.o");
    EXPECT_EQ(archive.members()[0].size, 1234U);
    EXPECT_TRUE(archive.members()[0].content.empty());
    EXPECT_EQ(archive.members()[1].name, "y.o");
    EXPECT_EQ(archive.warnings(), Warnings{});
}

TEST(Archive, Bsd)
{
    const Content names = bytes({"one\0two\0", 8});
    for(const elf::ByteOrder order : {elf::ByteOrder::Little, elf::ByteOrder::Big})
    {
        const Writer writer(Layout{elf::Class::Elf32, order});
        const Content index =
            join({Writer(writer).u32(16).u32(4).u32(100).u32(99).u32(100).u32(names.size()), names});
        const Archive archive =
            parse({member("__.SYMDEF SORTED", index),
                   member("#1/20", join({bytes({"file with spaces.o\0\0", 20}), bytes("abc")}))});
        EXPECT_EQ(symbols(archive), (Names{"two file with spaces.o", "<corrupt> file with spaces.o"}));
        EXPECT_EQ(archive.members().at(0).size, 3U);
        EXPECT_EQ(archive.warnings(), Warnings{});
    }
    const Content index = join({Writer(Layout{}).u64(16).u64(0).u64(116).u64(names.size()), names});
    EXPECT_EQ(symbols(parse({member("__.SYMDEF_64", index), member("x.o", {})})), Names{"one ?"});
}

TEST(Archive, Damaged)
{
    Archive archive;
    EXPECT_FALSE(archive.parse(bytes("!<arch>")));
    EXPECT_FALSE(archive.parse({}));
    EXPECT_TRUE(archive.parse(bytes("!<arch>\n")));
    EXPECT_TRUE(archive.members().empty());

    const auto warnings = [](const std::vector<Content>& parts)
    {
        return parse(parts).warnings();
    };
    EXPECT_EQ(warnings({member("x.o/", {}, "??")}),
              Warnings{"the header of the member at offset 0x8 is damaged"});
    EXPECT_EQ(warnings({bytes("rest")}), Warnings{"the archive is cut off"});
    EXPECT_EQ(warnings({bytes(std::format("{:<48}{:<10}`\nabc", "x.o/", 100))}),
              Warnings{"the member at offset 0x8 goes past the end of the archive"});
    EXPECT_EQ(warnings({member("/7", {})}), Warnings{"the member at offset 0x8 has no name"});
    const std::string index = "the symbol index of the archive ";
    EXPECT_EQ(warnings({member("/", {})}), Warnings{});
    EXPECT_EQ(warnings({member("/", big().u32(2).u32(0))}), Warnings{index + "is damaged"});
    EXPECT_EQ(warnings({member("/", join({big().u32(1).u32(0), bytes("ab")}))}),
              Warnings{index + "has too few names"});
    EXPECT_EQ(warnings({member("/", big().u32(1).u32(0))}), Warnings{index + "has too few names"});
    EXPECT_EQ(warnings({member("__.SYMDEF", bytes("1234"))}), Warnings{index + "is damaged"});
    EXPECT_EQ(warnings({member("__.SYMDEF", bytes("123456789"))}), Warnings{index + "is damaged"});
}
