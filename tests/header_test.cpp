#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <thread>

#include "byte_reader.h"
#include "elf_builder.h"
#include "elfdecoder.h"
#include "layouts.h"

using elf::ByteOrder;
using elf::Class;
using elf::ElfDecoder;

namespace
{

/// A file that is deleted at the end of a test.
class TemporaryFile
{
public:
    TemporaryFile()
    {
        const auto* test = testing::UnitTest::GetInstance()->current_test_info();
        path = testing::TempDir() + "elfdecoder_" + test->name();
        std::filesystem::remove(path);
    }
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile(TemporaryFile&&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    TemporaryFile& operator=(TemporaryFile&&) = delete;
    ~TemporaryFile() { std::filesystem::remove(path); }

    std::string path;
};

void writeFile(const std::string& path, const Content& content)
{
    std::ofstream file(path, std::ios::binary);
    for(const std::uint8_t byte : content)
    {
        file.put(static_cast<char>(byte));
    }
}

} // namespace

// For the tests in all files.
INSTANTIATE_TEST_SUITE_P(Layouts, AllLayouts, allLayouts(), layoutName);

TEST_P(AllLayouts, Headers)
{
    ElfBuilder builder(GetParam());
    builder.osAbi = 3;
    const auto text = builder.section({.name = ".text",
                                       .content = bytes("code"),
                                       .flags = 6,
                                       .address = 0x4000,
                                       .link = 7,
                                       .info = 8,
                                       .alignment = 16,
                                       .entrySize = 2});
    builder.segment(elf::segment_type::load, text, 0x1000);
    const ElfDecoder file = decode(builder);

    const bool is64 = GetParam().is64();
    const elf::FileHeader& header = file.header();
    EXPECT_EQ(header.fileClass, GetParam().fileClass);
    EXPECT_EQ(header.byteOrder, GetParam().byteOrder);
    EXPECT_EQ(header.identification[1], 'E');
    EXPECT_EQ(header.osAbi, 3);
    EXPECT_EQ(header.abiVersion, 0);
    EXPECT_EQ(header.type, elf::file_type::sharedObject);
    EXPECT_EQ(header.machine, elf::machine::amd64);
    EXPECT_EQ(header.version, 1U);
    EXPECT_EQ(header.entry, 0x1234U);
    EXPECT_EQ(header.flags, 0x5678U);
    EXPECT_EQ(header.headerSize, is64 ? 64 : 52);
    EXPECT_EQ(header.segmentsOffset, header.headerSize);
    EXPECT_EQ(header.segmentEntrySize, is64 ? 56 : 32);
    EXPECT_EQ(header.sectionEntrySize, is64 ? 64 : 40);
    EXPECT_EQ(header.sectionCount, 3U);
    EXPECT_EQ(header.sectionNamesIndex, 2U);

    ASSERT_EQ(file.segments().size(), 1U);
    const elf::Segment& segment = file.segments()[0];
    EXPECT_EQ(segment.type, elf::segment_type::load);
    EXPECT_EQ(segment.flags, 4U);
    EXPECT_EQ(segment.offset, is64 ? 120U : 84U);
    EXPECT_EQ(segment.virtualAddress, 0x4000U);
    EXPECT_EQ(segment.physicalAddress, 0x4000U);
    EXPECT_EQ(segment.fileSize, 4U);
    EXPECT_EQ(segment.memorySize, 4U);
    EXPECT_EQ(segment.alignment, 0x1000U);

    ASSERT_EQ(file.sections().size(), 3U);
    const elf::Section& section = file.sections()[text];
    EXPECT_EQ(section.name, ".text");
    EXPECT_EQ(section.type, 1U);
    EXPECT_EQ(section.flags, 6U);
    EXPECT_EQ(section.address, 0x4000U);
    EXPECT_EQ(section.offset, segment.offset);
    EXPECT_EQ(section.size, 4U);
    EXPECT_EQ(section.link, 7U);
    EXPECT_EQ(section.info, 8U);
    EXPECT_EQ(section.alignment, 16U);
    EXPECT_EQ(section.entrySize, 2U);
    const elf::Bytes content = file.sectionContent(section);
    EXPECT_EQ(Content(content.begin(), content.end()), bytes("code"));
    EXPECT_TRUE(file.warnings().empty());
}

TEST(Decoder, StartsEmpty)
{
    const ElfDecoder file;
    EXPECT_FALSE(file.isParsed());
    EXPECT_TRUE(file.content().empty());
    elf::Warnings warnings;
    EXPECT_TRUE(file.symbolTables(warnings).empty());
    EXPECT_TRUE(file.relocationTables(warnings).empty());
    EXPECT_TRUE(file.dynamicEntries(warnings).empty());
    EXPECT_TRUE(file.noteTables(warnings).empty());
    EXPECT_TRUE(file.sectionGroups(warnings).empty());
    EXPECT_TRUE(file.hashTables(warnings).empty());
    EXPECT_FALSE(file.interpreter(warnings));
    EXPECT_TRUE(warnings.empty());
}

TEST(Decoder, OpensFile)
{
    const ElfDecoder file(ELFDECODER_SAMPLES "/simple.bin");
    EXPECT_TRUE(file.isParsed()) << file.error();
    EXPECT_EQ(file.header().machine, elf::machine::amd64);
}

TEST(Decoder, ForgetsPreviousFile)
{
    ElfDecoder file(ELFDECODER_SAMPLES "/simple.bin");
    ASSERT_TRUE(file.isParsed());
    EXPECT_FALSE(file.open(__FILE__));
    EXPECT_FALSE(file.isParsed());
    EXPECT_EQ(file.error(), "Not an ELF file");
    EXPECT_TRUE(file.sections().empty());
    EXPECT_TRUE(file.content().empty());
    EXPECT_TRUE(file.open(ELFDECODER_SAMPLES "/simple.bin"));
    EXPECT_TRUE(file.isParsed());
    EXPECT_EQ(file.error(), "");
}

TEST(Decoder, CopyKeepsContent)
{
    ElfDecoder copy;
    {
        const ElfDecoder file(ELFDECODER_SAMPLES "/simple.bin");
        copy = file;
    }
    EXPECT_EQ(copy.sections().at(1).name, ".interp");
}

TEST(Decoder, FileErrors)
{
    EXPECT_EQ(ElfDecoder("").error(), "No such file or directory");
    EXPECT_EQ(ElfDecoder("WRONG_FILE_NAME").error(), "No such file or directory");
    EXPECT_EQ(ElfDecoder(testing::TempDir()).error(), "Is a directory");
    EXPECT_EQ(ElfDecoder("/dev/zero").error(), "Is a device");
    EXPECT_EQ(ElfDecoder(std::string(5000, 'a')).error(), "File name too long");
}

TEST(Decoder, UnreadableFile)
{
    // Address 0 of the process is not mapped, so reading fails.
    EXPECT_EQ(ElfDecoder("/proc/self/mem").error(), "Cannot read the file");
}

TEST(Decoder, ForbiddenFile)
{
    const TemporaryFile temporary;
    writeFile(temporary.path, ElfBuilder().build());
    std::filesystem::permissions(temporary.path, std::filesystem::perms::none);
    if(std::ifstream(temporary.path))
    {
        GTEST_SKIP() << "nothing is forbidden for root";
    }
    EXPECT_EQ(ElfDecoder(temporary.path).error(), "Permission denied");
}

TEST(Decoder, Pipe)
{
    const TemporaryFile temporary;
    ASSERT_EQ(mkfifo(temporary.path.c_str(), 0600), 0);
    std::thread writer(writeFile, temporary.path, ElfBuilder().build());
    const ElfDecoder file(temporary.path);
    writer.join();
    EXPECT_TRUE(file.isParsed()) << file.error();
}

#if !defined(__SANITIZE_ADDRESS__) && !defined(ELFDECODER_SANITIZE)
TEST(Decoder, HugeFile)
{
    const TemporaryFile temporary;
    writeFile(temporary.path, {});
    std::error_code problem;
    // Nothing is stored for it on the disk.
    std::filesystem::resize_file(temporary.path, std::uintmax_t{1} << 43U, problem);
    if(problem)
    {
        GTEST_SKIP() << "no such large files here: " << problem.message();
    }
    EXPECT_EQ(ElfDecoder(temporary.path).error(), "The file is too large");
}
#endif

TEST(Decoder, NotElf)
{
    const auto error = [](Content content)
    {
        ElfDecoder file;
        EXPECT_FALSE(file.parse(std::move(content)));
        EXPECT_FALSE(file.isParsed());
        return file.error();
    };
    EXPECT_EQ(error({}), "Not an ELF file");
    EXPECT_EQ(error(bytes("\x7f"
                          "EL")),
              "Not an ELF file");
    EXPECT_EQ(error(bytes("MZ this is another format")), "Not an ELF file");
    EXPECT_EQ(error(bytes("\x7f"
                          "ELF")),
              "The ELF header is cut off");

    Content content = ElfBuilder().build();
    content.resize(63);
    EXPECT_EQ(error(content), "The ELF header is cut off");
    content[4] = 0;
    EXPECT_EQ(error(content), "Unknown ELF class 0");
    content[4] = 1;
    content[5] = 3;
    EXPECT_EQ(error(content), "Unknown ELF data encoding 3");
    content[5] = 1;
    content.resize(51);
    EXPECT_EQ(error(content), "The ELF header is cut off");
}

TEST(Decoder, UnknownVersion)
{
    Content content = ElfBuilder().build();
    content[6] = 2;
    ElfDecoder file;
    ASSERT_TRUE(file.parse(content));
    EXPECT_EQ(file.warnings(),
              elf::Warnings{"unknown ELF version 2 in the identification and 1 in the header"});
}

TEST(Decoder, CutFile)
{
    ElfBuilder builder;
    const auto text = builder.section({.name = ".text", .content = Content(100)});
    builder.segment(elf::segment_type::load, text);
    builder.segment(elf::segment_type::load, text);
    const Content whole = builder.build();

    // The headers of the sections are at the end.
    Content content = whole;
    content.resize(content.size() - 1);
    ElfDecoder file;
    ASSERT_TRUE(file.parse(content));
    EXPECT_EQ(file.sections().size(), 2U);
    EXPECT_EQ(
        file.warnings(),
        (elf::Warnings{"the section header table goes past the end of the file: 2 of 3 headers are there",
                       "the names of the sections are in section 2, which is not there"}));

    content.resize(64 + 56);
    ASSERT_TRUE(file.parse(content));
    EXPECT_TRUE(file.sections().empty());
    EXPECT_EQ(file.segments().size(), 1U);
    EXPECT_EQ(file.warnings().back(),
              "the program header table goes past the end of the file: 1 of 2 headers are there");

    // Any other length does not matter for the headers, but must not break anything.
    for(std::size_t size = 0; size <= whole.size(); ++size)
    {
        file.parse(Content(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size)));
        EXPECT_EQ(file.isParsed(), size >= 64);
    }
}

TEST(Decoder, WrongHeaderSizes)
{
    ElfBuilder builder;
    builder.segment(elf::segment_type::load, builder.section({.name = ".text"}));
    Content content = builder.build();
    content[54] = 55;
    content[58] = 63;
    ElfDecoder file;
    ASSERT_TRUE(file.parse(content));
    EXPECT_EQ(file.warnings(), (elf::Warnings{"section headers of 63 bytes are too short",
                                              "program headers of 55 bytes are too short"}));
}

TEST(Decoder, SectionsWithoutOffset)
{
    ElfBuilder builder;
    builder.withSections = false;
    builder.sectionCount = 5;
    EXPECT_EQ(decode(builder).warnings(), elf::Warnings{"5 sections, but no offset of their headers"});
}

TEST(Decoder, SectionNames)
{
    ElfBuilder builder;
    builder.section({.name = ".text"});
    builder.withSectionNames = false;
    ElfDecoder file = decode(builder);
    EXPECT_EQ(file.sections().at(1).name, "");
    EXPECT_TRUE(file.warnings().empty());

    // A section that is not a string table: every name is outside of it but the empty one.
    builder.sectionNames = 1;
    file = decode(builder);
    EXPECT_EQ(file.sections().at(1).name, "<corrupt>");
    EXPECT_EQ(file.warnings(), elf::Warnings{"1 sections have names outside of the string table"});
}

/// A file with more than 65279 sections or 65534 segments keeps the numbers in its first section.
TEST_P(AllLayouts, NumbersInFirstSection)
{
    ElfBuilder builder(GetParam());
    const auto text = builder.section({.name = ".text", .content = bytes("code")});
    builder.segment(elf::segment_type::load, text);
    builder.segment(elf::segment_type::note, text);
    builder.sectionCount = 0;
    builder.segmentCount = 0xffff;
    builder.sectionNames = 0xffff;
    builder.at(0).size = 3;
    builder.at(0).info = 2;
    builder.at(0).link = 2;
    const ElfDecoder file = decode(builder);
    EXPECT_TRUE(file.warnings().empty());
    EXPECT_EQ(file.header().sectionCount, 3U);
    EXPECT_EQ(file.header().segmentCount, 2U);
    EXPECT_EQ(file.header().sectionNamesIndex, 2U);
    EXPECT_EQ(file.sections().at(text).name, ".text");
    EXPECT_EQ(file.segments().size(), 2U);
}

TEST(Decoder, NumbersInLostSection)
{
    ElfBuilder builder;
    builder.sectionCount = 0;
    Content content = builder.build();
    content.resize(64);
    ElfDecoder file;
    ASSERT_TRUE(file.parse(content));
    EXPECT_EQ(
        file.warnings(),
        elf::Warnings{"the section header table goes past the end of the file: 0 of 1 headers are there"});
}

TEST(Decoder, HugeNumbersInFirstSection)
{
    ElfBuilder builder;
    builder.sectionCount = 0;
    builder.at(0).size = ~std::uint64_t{0};
    const ElfDecoder file = decode(builder);
    EXPECT_EQ(file.sections().size(), 2U);
    EXPECT_EQ(file.warnings().size(), 1U);
}

TEST(Decoder, SectionOutsideOfFile)
{
    ElfBuilder builder;
    const auto cut = builder.section({.name = "cut", .content = bytes("1234"), .size = ~std::uint64_t{0}});
    const auto empty = builder.section({.name = "empty", .type = elf::section_type::noBits, .size = 100});
    const ElfDecoder file = decode(builder);
    EXPECT_GE(file.sectionContent(file.sections().at(cut)).size(), 4U);
    EXPECT_TRUE(file.sectionContent(file.sections().at(empty)).empty());
}

TEST_P(AllLayouts, CompressedSection)
{
    ElfBuilder builder(GetParam());
    Writer header = builder.writer();
    header.u32(1);
    if(GetParam().is64())
    {
        header.u32(0);
    }
    header.word(1000).word(8);
    const auto packed =
        builder.section({.name = "packed", .content = header, .flags = elf::section_flag::compressed});
    const auto cut =
        builder.section({.name = "cut", .content = bytes("1"), .flags = elf::section_flag::compressed});
    const auto plain = builder.section({.name = "plain", .content = header});
    const ElfDecoder file = decode(builder);
    const auto compression = file.compression(file.sections().at(packed));
    ASSERT_TRUE(compression);
    EXPECT_EQ(compression->type, 1U);
    EXPECT_EQ(compression->size, 1000U);
    EXPECT_EQ(compression->alignment, 8U);
    EXPECT_FALSE(file.compression(file.sections().at(cut)));
    EXPECT_FALSE(file.compression(file.sections().at(plain)));
}

TEST(Decoder, Interpreter)
{
    ElfBuilder builder;
    const auto path =
        builder.section({.name = ".interp", .content = Content{'/', 'l', 'd', 0}, .address = 0x100});
    builder.segment(elf::segment_type::interpreter, path);
    elf::Warnings warnings;
    EXPECT_EQ(decode(builder).interpreter(warnings), "/ld");
    EXPECT_TRUE(warnings.empty());

    builder.at(path).content = bytes("/ld");
    // The table of the headers follows, so the text has an end only by chance.
    builder.at(path).size = 3;
    EXPECT_FALSE(decode(builder).interpreter(warnings));
    EXPECT_EQ(warnings, elf::Warnings{"the path of the interpreter has no end"});

    warnings.clear();
    builder.at(path).size = 100000;
    EXPECT_TRUE(decode(builder).interpreter(warnings));
    EXPECT_EQ(warnings, elf::Warnings{"segment INTERP goes past the end of the file"});

    // A file with debug information only: the content is in the program.
    warnings.clear();
    builder.at(path).type = elf::section_type::noBits;
    EXPECT_FALSE(decode(builder).interpreter(warnings));
    EXPECT_TRUE(warnings.empty());
}

TEST(ByteReader, DoesNotReadPastTheEnd)
{
    const Content content{1, 2, 3};
    elf::ByteReader reader(content, ByteOrder::Big, Class::Elf32);
    EXPECT_EQ(reader.u16(), 0x102);
    EXPECT_THROW(reader.u16(), std::out_of_range);
    EXPECT_EQ(reader.u8(), 3);
    EXPECT_EQ(reader.remaining(), 0U);
}
