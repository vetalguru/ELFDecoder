#include <gtest/gtest.h>

#include <format>
#include <sstream>

#include "app.h"
#include "elf_builder.h"
#include "layouts.h"
#include "options.h"

using app::Options;
using app::parseOptions;
using app::UsageError;

namespace
{

const std::string sample = ELFDECODER_SAMPLES "/simple.bin";
const std::string library = std::string(ELFDECODER_TEST_DATA) + "/arm.so";

struct Result
{
    int code = 0;
    std::string out;
    std::string err;
};

Result run(const std::vector<std::string>& arguments, const std::string& input = "")
{
    std::istringstream in(input);
    std::ostringstream out;
    std::ostringstream err;
    Result result;
    result.code = app::run(arguments, {.in = in, .out = out, .err = err});
    result.out = out.str();
    result.err = err.str();
    return result;
}

Result runWith(const std::vector<std::string>& arguments, const ElfBuilder& builder)
{
    const Content content = builder.build();
    return run(arguments, {content.begin(), content.end()});
}

/// Accepts nothing, like a full disk.
class FullBuffer : public std::streambuf
{
};

} // namespace

TEST(Options, Short)
{
    const Options options = parseOptions({"-lS", "-d", "a", "b"});
    EXPECT_TRUE(options.segments);
    EXPECT_TRUE(options.sections);
    EXPECT_TRUE(options.dynamic);
    EXPECT_FALSE(options.header);
    EXPECT_FALSE(options.symbols);
    EXPECT_EQ(options.files, (std::vector<std::string>{"a", "b"}));
}

TEST(Options, Long)
{
    const Options options = parseOptions({"--symbols", "a", "--relocations", "--notes", "--dump"});
    EXPECT_TRUE(options.symbols);
    EXPECT_TRUE(options.relocations);
    EXPECT_TRUE(options.notes);
    EXPECT_TRUE(options.dump);
    EXPECT_FALSE(options.header);
}

TEST(Options, Values)
{
    const Options options = parseOptions(
        {"-Sx.text", "-x", ".data", "--hex", "-1", "--strings=a=b", "--strings", "", "-ip", "7", "file"});
    EXPECT_EQ(options.hexSections, (std::vector<std::string>{".text", ".data", "-1"}));
    EXPECT_EQ(options.textSections, (std::vector<std::string>{"a=b", "", "7"}));
    EXPECT_EQ(options.files, std::vector<std::string>{"file"});
    EXPECT_TRUE(options.sections && options.functionArrays);
    EXPECT_FALSE(options.header);
    EXPECT_FALSE(parseOptions({"-x", "1", "file"}).header);
}

TEST(Options, All)
{
    const Options options = parseOptions({"-a", "a"});
    EXPECT_TRUE(options.header && options.segments && options.sections && options.groups && options.symbols &&
                options.dynamic && options.relocations && options.notes && options.hashes &&
                options.functionArrays);
    EXPECT_FALSE(options.dump);
}

TEST(Options, HeaderIsDefault)
{
    EXPECT_TRUE(parseOptions({"a"}).header);
}

TEST(Options, FilesThatLookLikeOptions)
{
    EXPECT_EQ(parseOptions({"-", "--", "-a", "--"}).files, (std::vector<std::string>{"-", "-a", "--"}));
}

TEST(Options, Wrong)
{
    EXPECT_THROW(parseOptions({}), UsageError);
    EXPECT_THROW(parseOptions({"-a"}), UsageError);
    EXPECT_THROW(parseOptions({"-x", "a"}), UsageError);
    EXPECT_THROW(parseOptions({"-ax", "a"}), UsageError);
    EXPECT_THROW(parseOptions({"--sym", "a"}), UsageError);
    EXPECT_THROW(parseOptions({"--all=1", "a"}), UsageError);
    EXPECT_THROW(parseOptions({"a", "-x"}), UsageError);
    EXPECT_THROW(parseOptions({"a", "--strings"}), UsageError);
}

TEST(App, Help)
{
    const Result result = run({"--help"});
    EXPECT_EQ(result.code, 0);
    EXPECT_TRUE(result.out.starts_with("Usage: ELFDecoder [options] <file>..."));
    EXPECT_TRUE(contains(result.out, "-s, --symbols"));
}

TEST(App, Version)
{
    const Result result = run({"-V"});
    EXPECT_EQ(result.code, 0);
    EXPECT_EQ(result.out, "ELFDecoder " + app::versionText() + "\n");
}

TEST(App, WrongOption)
{
    const Result result = run({"--wrong\x1b", sample});
    EXPECT_EQ(result.code, 2);
    EXPECT_EQ(result.out, "");
    EXPECT_EQ(result.err, "ELFDecoder: unknown option \"--wrong\\x1b\"\nSee ELFDecoder --help\n");
}

TEST(App, Header)
{
    const Result result = run({sample});
    EXPECT_EQ(result.code, 0);
    EXPECT_EQ(result.err, "");
    EXPECT_TRUE(result.out.starts_with("ELF header\n  Magic: "));
    EXPECT_TRUE(contains(result.out, "DYN (position-independent executable)"));
    EXPECT_FALSE(contains(result.out, "Symbols"));
}

TEST(App, PartsAreSeparated)
{
    const Result result = run({"-nd", sample});
    EXPECT_TRUE(result.out.starts_with("Dynamic section: "));
    EXPECT_TRUE(contains(result.out, "\n\nNotes in .note.gnu.property: 1\n"));
}

TEST(App, SeveralFiles)
{
    const Result result = run({sample, "WRONG_FILE_NAME", library});
    EXPECT_EQ(result.code, 1);
    EXPECT_EQ(result.err, "ELFDecoder: WRONG_FILE_NAME: No such file or directory\n");
    EXPECT_TRUE(result.out.starts_with("File: " + sample + "\nELF header\n"));
    EXPECT_TRUE(contains(result.out, "\n\nFile: " + library + "\nELF header\n"));
}

TEST(App, StandardInput)
{
    EXPECT_EQ(run({"-"}, "text").err, "ELFDecoder: standard input: Not an ELF file\n");
    EXPECT_EQ(runWith({"-"}, ElfBuilder()).code, 0);
}

TEST(App, EmptyFile)
{
    ElfBuilder builder;
    builder.withSections = false;
    const Result result = runWith({"-a", "-"}, builder);
    EXPECT_EQ(result.code, 0);
    EXPECT_TRUE(contains(result.out, "DYN (shared object)"));
    EXPECT_TRUE(
        result.out.ends_with("Program headers: 0\n\nSections: 0\n\nSection groups: 0\n\nSymbols: none\n\n"
                             "Dynamic section: 0 entries\n\nRelocations: none\n\nNotes: none\n\n"
                             "Hash tables: none\n\nFunctions called at the start and at the end: none\n\n"
                             "Attributes: none\n"));
}

/// The same problem is found for symbols and for relocations, but shown once.
TEST(App, Warnings)
{
    ElfBuilder builder;
    const auto symbols =
        builder.section({.name = ".symtab",
                         .type = elf::section_type::symbolTable,
                         .content = join({builder.symbol(0, 0, 0), builder.symbol(5, 0, 0)})});
    builder.section(
        {.name = ".rela.x",
         .type = elf::section_type::rela,
         .content = builder.writer().u64(1).u64(0x900000001).u64(1).u64(1).u64(0x100000001).u64(1),
         .link = symbols});
    const Result result = runWith({"-sr", "-"}, builder);
    EXPECT_EQ(result.code, 1);
    EXPECT_EQ(
        result.err,
        "ELFDecoder: standard input: relocations \".rela.x\": 1 of them refer to symbols that are not there\n"
        "ELFDecoder: standard input: section \".symtab\": 1 symbols have names outside of the string "
        "table\n");
    EXPECT_TRUE(contains(result.out, "R_X86_64_64              <corrupt symbol 9> + 1\n"));
    EXPECT_TRUE(contains(result.out, "R_X86_64_64              0000000000000000 <corrupt> + 1\n"));
}

/// Names from a file cannot control the terminal.
TEST(App, HarmfulNames)
{
    ElfBuilder builder;
    const auto strings = builder.section(
        {.name = "\x1b[2J", .type = 3, .content = bytes(std::string_view("\0\x1b]0;name\0sig\n\0", 15))});
    const auto symbols = builder.section({.name = ".sym\r",
                                          .type = elf::section_type::symbolTable,
                                          .content = join({builder.symbol(0, 0, 0), builder.symbol(1, 0, 0)}),
                                          .link = strings});
    builder.section({.name = "group\x1b",
                     .type = elf::section_type::group,
                     .content = builder.writer().u32(0x100001).u32(strings).u32(1000),
                     .link = symbols,
                     .info = 1});
    builder.section(
        {.name = "note\x1b",
         .type = elf::section_type::note,
         .content = builder.writer().u32(4).u32(4).u32(4).bytes(std::string_view("Go\x1b\0\x1b[1m", 8))});
    builder.section({.name = "hash\x1b", .type = elf::section_type::hash, .content = bytes("12")});
    builder.section(
        {.name = "rel\x1b", .type = elf::section_type::relr, .content = builder.writer().u64(16), .info = 1});
    const Result result = runWith({"-a", "-"}, builder);
    EXPECT_EQ(result.code, 1);
    for(const std::string& text : {result.out, result.err})
    {
        EXPECT_FALSE(contains(text, "\x1b"));
        EXPECT_FALSE(contains(text, "\r"));
    }
    EXPECT_TRUE(contains(
        result.out, "group\\x1b [\\x1b]0;name] COMDAT 0x100000\n        1 \\x1b[2J\n     1000 <corrupt>\n"));
    EXPECT_TRUE(contains(result.out, "Relocations in rel\\x1b: 1 relative\n  0000000000000010\n"));
    EXPECT_TRUE(contains(result.err, "the hash table \"hash\\x1b\" is damaged"));
}

TEST(App, SectionContent)
{
    ElfBuilder builder;
    builder.section({.name = ".same", .content = bytes({"\0one\0\0two\x1b[1m\0end", 17}), .address = 0x1230});
    builder.section({.name = ".same", .content = bytes("0123456789abcdef")});
    const Result hex = runWith({"-x", ".same", "-"}, builder);
    EXPECT_EQ(hex.code, 0);
    EXPECT_EQ(hex.out, "Content of .same: 17 bytes\n"
                       "  0x00001230 006f6e65 00007477 6f1b5b31 6d00656e .one..two.[1m.en\n"
                       "  0x00001240 64                                  d\n"
                       "Content of .same: 16 bytes\n"
                       "  0x00000000 30313233 34353637 38396162 63646566 0123456789abcdef\n");
    const Result text = runWith({"-p", "1", "-"}, builder);
    EXPECT_EQ(text.out, "Strings in .same: 17 bytes\n"
                        "  [     1] one\n  [     6] two\\x1b[1m\n  [     e] end\n");
    const Result both = runWith({"--hex=2", "--strings=2", "-"}, builder);
    EXPECT_TRUE(contains(both.out, "abcdef\n\nStrings in .same"));
    for(const std::string name : {"9", "1x", "", ".none"})
    {
        const Result wrong = runWith({"-x", name, "-"}, builder);
        EXPECT_EQ(wrong.code, name.empty() ? 0 : 1);
        EXPECT_EQ(wrong.err,
                  name.empty() ? "" : "ELFDecoder: standard input: there is no section \"" + name + "\"\n");
    }
}

TEST(App, FunctionArrays)
{
    ElfBuilder builder;
    builder.section({.name = ".preinit_array",
                     .type = elf::section_type::preInitArray,
                     .content = builder.writer().u64(0x1230)});
    const Result result = runWith({"-i", "-"}, builder);
    EXPECT_EQ(result.code, 0);
    EXPECT_TRUE(contains(result.out, "before the libraries start")) << result.out;
    EXPECT_TRUE(contains(result.out, "1230")) << result.out;
}

TEST(App, Check)
{
    const Result good = run({"-C", library});
    EXPECT_EQ(good.code, 0);
    EXPECT_EQ(good.out, "Rules of the System V ABI that are not followed: 0\n");
    ElfBuilder builder;
    builder.section({.name = "a\x1b", .alignment = 3});
    builder.section({.name = "b", .alignment = 5});
    const Result bad = runWith({"-C", "-"}, builder);
    EXPECT_EQ(bad.code, 1);
    EXPECT_EQ(
        bad.out,
        "Rules of the System V ABI that are not followed: 2\n"
        "  ELF header: a program or a library has no program headers\n"
        "  Sections: the alignment of a section is not a power of two: section 1 (a\\x1b) and 1 more\n");
    EXPECT_EQ(bad.err, "");
}

TEST(App, CoreNotes)
{
    ElfBuilder builder;
    builder.type = elf::file_type::core;
    builder.section(
        {.name = "note0",
         .type = elf::section_type::note,
         .content = builder.writer().u32(5).u32(16).u32(6).bytes({"CORE\0\0\0\0", 8}).u64(6).u64(4096)});
    EXPECT_EQ(runWith({"-n", "-"}, builder).out,
              "Notes in note0: 1\n  CORE, AUXV: 1 entries\n      PAGESZ             0x1000\n");
}

TEST(App, Attributes)
{
    ElfBuilder builder;
    builder.machine = elf::machine::arm;
    builder.section({.name = ".x",
                     .type = 0x70000003,
                     .content = join({bytes({"A\x14\0\0\0aeabi\0\x02\x0a\0\0\0\x01\x02\0\x08\x01", 21})})});
    EXPECT_EQ(runWith({"-A", "-"}, builder).out,
              "Attributes in .x by aeabi for sections 1 2: 1\n  Tag_ARM_ISA_use: Yes\n");
    builder.at(1).content[11] = 3;
    EXPECT_TRUE(
        runWith({"-A", "-"}, builder).out.starts_with("Attributes in .x by aeabi for symbols 1 2: 1\n"));
}

TEST(App, Archive)
{
    const Content content = ElfBuilder().build();
    std::string object(content.begin(), content.end());
    object.resize(object.size() + object.size() % 2);
    const auto member = [](const std::string& name, std::size_t size)
    {
        return std::format("{:<16}{:<24}{:<8}{:<10}`\n", name, 0, "644", size);
    };
    // An index with one symbol of the first member and one of nobody.
    const std::string index("\0\0\0\2\0\0\0\x58\0\0\0\0a\0b\0\0\0\0\0", 20);
    const std::string archive = "!<arch>\n" + member("/", index.size()) + index +
                                member("x.o/", object.size()) + object + member("text/", 2) + "no";
    const Result list = run({"-t", "-"}, archive);
    EXPECT_EQ(list.code, 0);
    EXPECT_EQ(list.out, std::format("Members: 2\n  Offset     Size       Mode   Name\n"
                                    "  0x00000058 {:<10} 644    x.o\n  {:#010x} 2          644    text\n"
                                    "Symbol index: 2\n  a in x.o\n  b in <corrupt>\n",
                                    object.size(), 0x58 + 60 + object.size()));
    const Result files = run({"-hS", "-"}, archive);
    EXPECT_EQ(files.code, 1);
    EXPECT_TRUE(files.out.starts_with("File: standard input(x.o)\nELF header\n"));
    EXPECT_EQ(files.err, "ELFDecoder: standard input(text): Not an ELF file\n");
    const Result both = run({"-tx", "1", "-", sample}, archive + "!");
    EXPECT_EQ(both.code, 1);
    EXPECT_TRUE(both.out.starts_with("File: standard input\nMembers: 2\n"));
    EXPECT_TRUE(contains(both.out, "\n\nFile: standard input(x.o)\n"));
    EXPECT_TRUE(contains(both.err, "ELFDecoder: standard input: the archive is cut off\n"));
    EXPECT_TRUE(contains(both.err, "simple.bin: Not a static library\n"));

    const std::string thin = "!<thin>\n" + member("x.o/", 1000);
    EXPECT_TRUE(run({"-tp1", "-"}, thin).out.starts_with("Members: 1, their content is in other files\n"));
    EXPECT_EQ(run({"-t", "-"}, "!<arch>\n").out, "Members: 0\nSymbol index: 0\n");
    EXPECT_EQ(
        run({"-h", "-"}, thin).err,
        "ELFDecoder: standard input: a thin archive has only the names of its files, decode them instead\n");
}

TEST(App, PackedContent)
{
    const std::string object = std::string(ELFDECODER_TEST_DATA) + "/x86_64.o";
    const Result result = run({"-p.debug_str", object});
    EXPECT_EQ(result.code, 0);
    EXPECT_TRUE(result.out.starts_with("Strings in .debug_str: ")) << result.out;
    EXPECT_TRUE(contains(result.out, " in the file\n"));
    EXPECT_TRUE(contains(result.out, "useCounter"));
    ElfBuilder builder;
    builder.section({.name = "wrong", .content = bytes("1"), .flags = elf::section_flag::compressed});
    EXPECT_EQ(runWith({"-x1", "-"}, builder).code, 1);
}

TEST(App, Dump)
{
    const Result result = run({"--dump", sample});
    EXPECT_EQ(result.code, 0);
    EXPECT_TRUE(result.out.starts_with("[DEL]ELF[STX][SOH][SOH]........."));
    EXPECT_FALSE(contains(result.out, "ELF header"));
}

TEST(App, CannotWrite)
{
    std::istringstream in;
    FullBuffer buffer;
    std::ostream out(&buffer);
    std::ostringstream err;
    EXPECT_EQ(app::run({sample}, {.in = in, .out = out, .err = err}), 1);
    EXPECT_EQ(err.str(), "ELFDecoder: cannot write the output\n");
}

TEST(App, UnexpectedError)
{
    std::istringstream in;
    FullBuffer buffer;
    std::ostream out(&buffer);
    out.exceptions(std::ios::badbit);
    std::ostringstream err;
    EXPECT_EQ(app::run({sample}, {.in = in, .out = out, .err = err}), 1);
    EXPECT_TRUE(err.str().starts_with("ELFDecoder: "));
}

/// An executable that needs more than one line of each kind: an interpreter, a compact table, another group
/// flag.
TEST(App, Interpreter)
{
    ElfBuilder builder({elf::Class::Elf32, elf::ByteOrder::Big});
    const auto path = builder.section({.name = ".interp", .content = bytes(std::string_view("/ld\n\0", 5))});
    builder.segment(elf::segment_type::interpreter, path);
    const Result result = runWith({"-l", "-"}, builder);
    EXPECT_TRUE(
        contains(result.out, "Interpreter: /ld\\x0a\nSections in the segments:\n    0 INTERP .interp\n"))
        << result.out;
}
