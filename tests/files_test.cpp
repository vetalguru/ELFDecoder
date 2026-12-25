#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

#include "app.h"
#include "elf_builder.h"
#include "elfdecoder.h"

namespace
{

std::string read(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    EXPECT_TRUE(file) << path;
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// Real files for several machines, made by tools/make_test_files.sh.
class RealFiles : public testing::TestWithParam<std::string>
{
protected:
    static std::string path(const std::string& extension)
    {
        return ELFDECODER_TEST_DATA "/" + GetParam() + "." + extension;
    }
};

} // namespace

INSTANTIATE_TEST_SUITE_P(Files, RealFiles,
                         testing::Values("aarch64", "arm", "i386", "mips", "mips64el", "powerpc64", "riscv64",
                                         "s390x", "sparc64"),
                         [](const auto& file)
                         {
                             return file.param;
                         });

/// The expected text is checked against readelf by compare_with_readelf.py.
TEST_P(RealFiles, WholeOutput)
{
    std::istringstream in;
    std::ostringstream out;
    std::ostringstream err;
    EXPECT_EQ(app::run({"--all", path("so")}, {.in = in, .out = out, .err = err}), 0);
    EXPECT_EQ(out.str(), read(path("txt")));
    EXPECT_EQ(err.str(), "");
}

/// Without the section headers, the dynamic segment has to lead to the same symbols and relocations.
TEST_P(RealFiles, SameWithoutSections)
{
    const elf::ElfDecoder whole(path("so"));
    ASSERT_TRUE(whole.isParsed());
    Content content(whole.content().begin(), whole.content().end());
    const bool is64 = whole.header().fileClass == elf::Class::Elf64;
    // The offset, the number and the index of the names.
    std::fill_n(content.begin() + (is64 ? 40 : 32), is64 ? 8 : 4, std::uint8_t{0});
    std::fill_n(content.begin() + (is64 ? 60 : 48), 4, std::uint8_t{0});
    elf::ElfDecoder stripped;
    ASSERT_TRUE(stripped.parse(content));
    ASSERT_TRUE(stripped.sections().empty());

    elf::Warnings warnings;
    const auto expected = whole.symbolTables(warnings).at(0);
    ASSERT_EQ(expected.section, ".dynsym");
    const auto found = stripped.symbolTables(warnings).at(0);
    ASSERT_EQ(found.symbols.size(), expected.symbols.size());
    for(std::size_t i = 0; i < expected.symbols.size(); ++i)
    {
        const elf::Symbol& symbol = expected.symbols[i];
        EXPECT_EQ(found.symbols[i].name, symbol.type == elf::symbol_type::section ? "" : symbol.name);
        EXPECT_EQ(found.symbols[i].version, symbol.version);
        EXPECT_EQ(found.symbols[i].defaultVersion, symbol.defaultVersion);
        EXPECT_EQ(found.symbols[i].value, symbol.value);
    }

    const auto places = [&](const elf::ElfDecoder& file)
    {
        std::vector<std::uint64_t> result;
        for(const elf::RelocationTable& table : file.relocationTables(warnings))
        {
            std::ranges::transform(table.relocations, std::back_inserter(result), &elf::Relocation::offset);
        }
        std::ranges::sort(result);
        return result;
    };
    EXPECT_FALSE(places(whole).empty());
    EXPECT_EQ(places(stripped), places(whole));
    EXPECT_EQ(stripped.hashTables(warnings).size(), whole.hashTables(warnings).size());
    EXPECT_EQ(stripped.noteTables(warnings).size(), whole.noteTables(warnings).size());
    EXPECT_EQ(warnings, elf::Warnings{});
}

/// No change of a single byte may lead to a crash or an endless loop.
TEST_P(RealFiles, ChangedBytes)
{
    const std::string whole = read(path("so"));
    for(std::size_t i = 0; i < whole.size(); i += 7)
    {
        std::string changed = whole;
        changed[i] = static_cast<char>(~changed[i]);
        std::istringstream in(changed);
        std::ostringstream out;
        std::ostringstream err;
        EXPECT_LE(app::run({"-a", "-"}, {.in = in, .out = out, .err = err}), 1);
    }
}

TEST(Files, Object)
{
    std::istringstream in;
    std::ostringstream out;
    std::ostringstream err;
    EXPECT_EQ(app::run({"-a", ELFDECODER_TEST_DATA "/x86_64.o"}, {.in = in, .out = out, .err = err}), 0);
    EXPECT_EQ(out.str(), read(ELFDECODER_TEST_DATA "/x86_64.txt"));
}

namespace
{

/// Debug information of several compilers in all versions, made by tools/make_debug_files.sh. The expected
/// text is checked against readelf and llvm-dwarfdump by compare_debug_info.py.
class DebugFiles : public testing::TestWithParam<std::string>
{
protected:
    static std::string path() { return ELFDECODER_TEST_DATA "/debug/" + GetParam(); }
};

} // namespace

INSTANTIATE_TEST_SUITE_P(Files, DebugFiles,
                         testing::Values("aarch64.o", "arm.o", "clang4.o", "clang5.so", "gcc2.o", "gcc3.o",
                                         "gcc4.o", "gcc5.o", "gcc5-64.o", "gcc5-views.o", "package4.dwp",
                                         "package5.dwp", "s390x.o", "sparc64.o", "split4-dwo.dwo",
                                         "split4.so", "split5-dwo.dwo", "split5.so"),
                         [](const auto& file)
                         {
                             std::string name = file.param;
                             std::ranges::replace_if(
                                 name,
                                 [](char character)
                                 {
                                     return character == '.' || character == '-';
                                 },
                                 '_');
                             return name;
                         });

TEST_P(DebugFiles, WholeOutput)
{
    std::istringstream in;
    std::ostringstream out;
    std::ostringstream err;
    EXPECT_EQ(app::run({"--debug=all", path()}, {.in = in, .out = out, .err = err}), 0);
    const std::string expected = path().substr(0, path().rfind('.')) + ".txt";
    EXPECT_EQ(out.str(), read(expected));
    EXPECT_EQ(err.str(), "");
}

TEST_P(DebugFiles, ChangedBytes)
{
    const std::string whole = read(path());
    for(std::size_t i = 0; i < whole.size(); i += 31)
    {
        std::string changed = whole;
        changed[i] = static_cast<char>(~changed[i]);
        std::istringstream in(changed);
        std::ostringstream out;
        std::ostringstream err;
        EXPECT_LE(app::run({"-w", "all", "-"}, {.in = in, .out = out, .err = err}), 1);
    }
}
