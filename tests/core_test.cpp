#include <gtest/gtest.h>

#include "elf_builder.h"
#include "elfnames.h"

using elf::ByteOrder;
using elf::Class;

namespace machine = elf::machine;

namespace
{

constexpr std::uint32_t status = 1;
constexpr std::uint32_t process = 3;
constexpr std::uint32_t auxiliaryVector = 6;
constexpr std::uint32_t files = 0x46494c45;
constexpr std::uint32_t signalInfo = 0x53494749;

/// The lines for a note in a core dump, the first one is the summary.
std::vector<std::string> decode(const Content& content, std::uint32_t type, Layout layout,
                                std::uint16_t machine, std::uint32_t flags = 0)
{
    elf::FileHeader header;
    header.fileClass = layout.fileClass;
    header.byteOrder = layout.byteOrder;
    header.machine = machine;
    header.flags = flags;
    header.type = elf::file_type::core;
    const elf::Note note{.owner = "CORE", .type = type, .description = content};
    std::vector<std::string> lines = noteDetails(note, header);
    lines.insert(lines.begin(), noteText(note, header));
    return lines;
}

/// The fixed part of the state of a thread.
Writer startStatus(Layout layout, std::uint16_t signal, bool packed = false)
{
    Writer writer(layout);
    writer.u32(signal).u32(0).u32(0).u16(signal);
    if(!packed)
    {
        writer.u16(0);
    }
    return writer.word(0x10)
        .word(0x20)
        .u32(100)
        .u32(99)
        .u32(98)
        .u32(97)
        .word(1)
        .word(250000)
        .word(2)
        .word(3)
        .word(4)
        .word(5)
        .word(6)
        .word(7);
}

constexpr Layout little64{Class::Elf64, ByteOrder::Little};
constexpr Layout big64{Class::Elf64, ByteOrder::Big};
constexpr Layout little32{Class::Elf32, ByteOrder::Little};
constexpr Layout big32{Class::Elf32, ByteOrder::Big};

using Lines = std::vector<std::string>;

} // namespace

TEST(CoreNotes, Thread)
{
    Writer writer = startStatus(little64, 11);
    for(std::uint64_t i = 0; i < 27; ++i)
    {
        writer.u64(0x7000 + i);
    }
    const Lines lines = decode(writer.u64(1), status, little64, machine::amd64);
    ASSERT_EQ(lines.size(), 10U);
    EXPECT_EQ(lines[0], "thread 100, signal 11 (SIGSEGV)");
    EXPECT_EQ(lines[1], "parent 99, group 98, session 97, pending signals 0x10, blocked signals 0x20");
    EXPECT_EQ(lines[2], "user time 1.250000, system time 2.000003, of children 4.000005, and 6.000007");
    EXPECT_EQ(lines[3], "r15      0000000000007000  r14      0000000000007001  "
                        "r13      0000000000007002  r12      0000000000007003");
    EXPECT_EQ(lines[9], "es       0000000000007018  fs       0000000000007019  gs       000000000000701a");
}

TEST(CoreNotes, RegistersOfMachines)
{
    struct Case
    {
        Layout layout;
        std::uint16_t machine;
        int count;
        std::string_view last;
        std::uint32_t flags = 0;
    };
    // In a 32-bit file of x86-64 or MIPS N32 the registers have 64 bits.
    const std::vector<Case> cases{
        {little32, machine::i386, 17, "ss       00000011"},
        {little32, machine::arm, 18, "cpsr     00000011  orig_r0  00000012"},
        {little64, machine::aarch64, 34, "pc       0000000000000021  pstate   0000000000000022"},
        {little64, machine::riscV, 32,
         "t3       000000000000001d  t4       000000000000001e  t5       000000000000001f  "
         "t6       0000000000000020"},
        {little64, machine::loongArch, 35,
         "orig_a0  0000000000000021  era      0000000000000022  badv     0000000000000023"},
        {big32, machine::ppc, 44,
         "trap     00000029  dar      0000002a  dsisr    0000002b  result   0000002c"},
        {big64, machine::s390, 18, "r14      0000000000000011  r15      0000000000000012"},
        {big32, machine::mips, 44, "status   0000002b  cause    0000002c"},
        {big64, machine::mips, 38, "status   0000000000000025  cause    0000000000000026"},
    };
    for(const Case& expected : cases)
    {
        Writer writer = startStatus(expected.layout, 0);
        for(int i = 1; i <= expected.count; ++i)
        {
            writer.word(static_cast<std::uint64_t>(i));
        }
        const Lines lines = decode(writer, status, expected.layout, expected.machine);
        EXPECT_EQ(lines.front(), "thread 100, signal 0");
        EXPECT_EQ(lines.back(), expected.last);
        // One register less is not a whole set.
        const Content whole = writer;
        const Content cut(whole.begin(), whole.end() - 4);
        EXPECT_EQ(decode(cut, status, expected.layout, expected.machine).size(), 3U);
    }
    Writer writer = startStatus(big32, 0);
    for(int i = 1; i <= 38; ++i)
    {
        writer.u64(static_cast<std::uint64_t>(i));
    }
    const Lines lines = decode(writer, status, big32, machine::mips, 0x20);
    EXPECT_EQ(lines.back(), "status   0000000000000025  cause    0000000000000026");
    EXPECT_EQ(decode(startStatus(big32, 9, true), status, big32, machine::m68k).at(0),
              "thread 100, signal 9 (SIGKILL)");
    EXPECT_EQ(decode(Content(100), status, little64, machine::amd64), Lines{"100 bytes"});
}

/// Some machines have other numbers for signals.
TEST(CoreNotes, SignalNames)
{
    const auto name = [](std::uint16_t signal, std::uint16_t machine)
    {
        return decode(startStatus(big64, signal), status, big64, machine).at(0).substr(12);
    };
    EXPECT_EQ(name(7, machine::s390), "signal 7 (SIGBUS)");
    EXPECT_EQ(name(7, machine::mips), "signal 7");
    EXPECT_EQ(name(6, machine::mips), "signal 6 (SIGABRT)");
    EXPECT_EQ(name(17, machine::sparcV9), "signal 17");
    EXPECT_EQ(name(33, machine::s390), "signal 33");
}

TEST(CoreNotes, Process)
{
    const auto make = [](Layout layout, bool small)
    {
        Writer writer(layout);
        writer.u8(0).u8(small ? 0 : 'S').u8(0).u8(0xff);
        writer.bytes(std::string(layout.is64() ? 4 : 0, '\0')).word(0x400);
        if(small)
        {
            writer.u16(1000).u16(1001);
        }
        else
        {
            writer.u32(1000).u32(1001);
        }
        writer.u32(100).u32(99).u32(98).u32(97);
        std::string program = "sleep";
        program.resize(16);
        std::string command = "sleep 100";
        command.resize(80);
        return writer.bytes(program).bytes(command);
    };
    const std::string summary = R"(process 100, program "sleep", command "sleep 100")";
    const std::string ids = "parent 99, process group 98, session 97";
    EXPECT_EQ(decode(make(little64, false), process, little64, machine::amd64),
              (Lines{summary, "state S, nice -1, flags 0x400, user 1000, group 1001", ids}));
    EXPECT_EQ(decode(make(little32, true), process, little32, machine::i386),
              (Lines{summary, "state unknown, nice -1, flags 0x400, user 1000, group 1001", ids}));
    EXPECT_EQ(decode(Content(20), process, little32, machine::i386), Lines{"20 bytes"});
}

TEST(CoreNotes, Signal)
{
    const auto make = [](Layout layout, std::uint32_t signal, std::uint32_t second, std::uint32_t third)
    {
        Writer writer(layout);
        writer.u32(signal).u32(second).u32(third);
        writer.bytes(std::string(layout.is64() ? 4 : 0, '\0'));
        return layout.is64() ? writer.u64(0x123400000056).u64(0) : writer.u32(0x56).u32(0x78).u32(0);
    };
    EXPECT_EQ(decode(make(little64, 11, 2, 1), signalInfo, little64, machine::amd64),
              (Lines{"signal 11 (SIGSEGV), code 1, error 2", "address 0x123400000056"}));
    EXPECT_EQ(decode(make(big32, 11, 2, 1), signalInfo, big32, machine::mips),
              (Lines{"signal 11 (SIGSEGV), code 2, error 1", "address 0x56"}));
    EXPECT_EQ(decode(make(little32, 6, 0, 0xfffffffa), signalInfo, little32, machine::arm),
              (Lines{"signal 6 (SIGABRT), code -6, error 0", "sent by process 86, user 120"}));
    EXPECT_EQ(decode(make(little32, 29, 0, 1), signalInfo, little32, machine::arm),
              Lines{"signal 29 (SIGIO), code 1, error 0"});
    EXPECT_EQ(decode(make(little32, 11, 0, 0x80), signalInfo, little32, machine::arm),
              Lines{"signal 11 (SIGSEGV), code 128, error 0"});
    EXPECT_EQ(decode(Content(8), signalInfo, little32, machine::arm), Lines{"8 bytes"});
}

TEST(CoreNotes, AuxiliaryVector)
{
    const Content content = Writer(little64).u64(6).u64(4096).u64(38).u64(1).u64(1000).u64(2).u64(0).u64(0);
    EXPECT_EQ(decode(content, auxiliaryVector, little64, machine::amd64),
              (Lines{"4 entries", "PAGESZ             0x1000", "38                 0x1",
                     "1000               0x2", "NULL               0x0"}));
}

TEST(CoreNotes, Files)
{
    const Content content =
        Writer(little32).u32(2).u32(4096).u32(0x1000).u32(0x2000).u32(0).u32(0x3000).u32(0x4000).u32(1).bytes(
            {"/bin/one\0/two", 13});
    EXPECT_EQ(decode(content, files, little32, machine::arm),
              (Lines{"2 mapped files, offsets in units of 4096 bytes", "0x1000-0x2000 0x0 /bin/one",
                     "0x3000-0x4000 0x1 <corrupt>"}));
    EXPECT_EQ(decode(Content(4), files, little32, machine::arm), Lines{"4 bytes"});
    EXPECT_EQ(decode(Writer(little32).u32(1).u32(4096).u64(0), files, little32, machine::arm),
              Lines{"16 bytes"});
    EXPECT_EQ(decode(Content(4), 2, little32, machine::arm), Lines{"4 bytes"});
}
