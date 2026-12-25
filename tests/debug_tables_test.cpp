#include <gtest/gtest.h>

#include "debug_builder.h"

namespace
{

/// Start of the warnings about a section.
std::string problem(const std::string& section, const std::string& text, int offset = 0)
{
    return std::format("ELFDecoder: standard input: \"{}\" at {:#x}: {}\n", section, offset, text);
}

/// A line table of version 3 without files. The special opcodes start at 14, so 13 is an unknown one.
Content lineTable(const Content& program, int lineRange = 10)
{
    return unit(join({Writer({}).u16(3).u32(21), raw({2, 1, 0xfd, lineRange, 14}),
                      raw({0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 2}), raw({0, 0, 0}), program}));
}

std::string lineRows(const Content& program, int lineRange = 10)
{
    const std::string text = shown("lines", {{".debug_line", lineTable(program, lineRange)}});
    return rows(rows(text));
}

/// A list for a variable of a unit with a base address.
std::string listRows(const std::string& kind, const Content& list, int version, const Parts& others = {},
                     bool isSplit = false)
{
    const bool isRanges = kind == "ranges";
    const std::string suffix = isSplit ? ".dwo" : "";
    const std::string oldName = isRanges ? ".debug_ranges" : ".debug_loc";
    const std::string newName = isRanges ? ".debug_rnglists" : ".debug_loclists";
    const Content declarations = raw({1, 0x11, 0, 0x11, 0x01, isRanges ? 0x55 : 0x02, 0x17, 0, 0, 0});
    const Content entry = join({raw({1}), Writer({}).u64(0x1000), Writer({}).u32(0)});
    const Content header = version >= 5
                               ? Content(Writer({}).u16(5).u8(1).u8(8).u32(0))
                               : Content(Writer({}).u16(static_cast<std::uint64_t>(version)).u32(0).u8(8));
    Parts parts{{".debug_abbrev" + suffix, declarations},
                {".debug_info" + suffix, unit(join({header, entry}))},
                {(version >= 5 ? newName : oldName) + suffix, list}};
    parts.insert(parts.end(), others.begin(), others.end());
    const std::string text = shown(kind, parts);
    // Without the line about the list, if it could be read.
    return text.find(": 1 lists") == std::string::npos
               ? rows(text)
               : text.substr(text.find('\n', text.find(" at 0x0: ")) + 1);
}

Content pair(std::uint64_t first, std::uint64_t second)
{
    return Writer({}).u64(first).u64(second);
}

std::string frameRows(const std::string& section, const Content& content, std::uint64_t address = 0,
                      std::uint16_t machine = elf::machine::amd64)
{
    ElfBuilder builder;
    builder.machine = machine;
    builder.section({.name = section, .content = content, .address = address});
    return rows(shown("frames", builder));
}

/// The common part of .debug_frame with other instructions.
std::string instructions(const Content& content, std::uint16_t machine = elf::machine::amd64)
{
    const std::string text =
        frameRows(".debug_frame", unit(join({Writer({}).u32(0xffffffff), raw({3, 0, 2, 0x78, 16}), content})),
                  0, machine);
    return rows(text);
}

/// A function in .eh_frame at 0x1000 whose pointers have the given encoding.
std::string encoded(int encoding, const Content& start, const Content& size)
{
    const Content common = unit(join({Writer({}).u32(0), raw({1, 'z', 'R', 0, 1, 0x78, 16, 1, encoding})}));
    const Content function =
        unit(join({Writer({}).u32(static_cast<std::uint64_t>(common.size()) + 4), start, size, raw({0})}));
    const std::string text = rows(frameRows(".eh_frame", join({common, function}), 0x1000));
    return text.substr(0, text.find(','));
}

} // namespace

TEST(DebugLines, StandardOpcodes)
{
    EXPECT_EQ(lineRows(raw({1})), "  0000000000000000 1:1:0 statement\n");
    // advance_pc counts instructions of 2 bytes.
    EXPECT_EQ(lineRows(raw({2, 4, 3, 5, 4, 2, 5, 7, 1})), "  0000000000000008 2:6:7 statement\n");
    EXPECT_EQ(lineRows(raw({6, 7, 10, 11, 12, 3, 1})),
              "  0000000000000000 1:1:0 block after-prologue epilogue isa-3\n");
    // const_add_pc: the address of the special opcode 255, which is 24 instructions.
    EXPECT_EQ(lineRows(raw({8, 9, 1, 1, 1})), "  0000000000000131 1:1:0 statement\n");
    // The line goes on by -3 and the rest of 25 / 10.
    EXPECT_EQ(lineRows(raw({14 + 25})), "  0000000000000004 1:3:0 statement\n");
    // The header says that an unknown opcode has two operands.
    EXPECT_EQ(lineRows(raw({13, 1, 1, 1})), "  0000000000000000 1:1:0 statement\n");
}

TEST(DebugLines, ExtendedOpcodes)
{
    EXPECT_EQ(lineRows(join({raw({0, 9, 2}), Writer({}).u64(0x1234), raw({0, 2, 4, 6, 1, 1})})),
              "  0000000000001234 1:1:0 statement discriminator-6\n  0000000000001234 1:1:0 statement\n");
    EXPECT_EQ(lineRows(raw({2, 1, 0, 1, 1, 1})),
              "  0000000000000002 1:1:0 statement end\n  0000000000000000 1:1:0 statement\n");
    // An empty one and an unknown one.
    EXPECT_EQ(lineRows(raw({0, 0, 0, 3, 0x80, 1, 1, 1})), "  0000000000000000 1:1:0 statement\n");
}

TEST(DebugLines, Damaged)
{
    EXPECT_EQ(lineRows(raw({1, 0, 9, 2})),
              "  0000000000000000 1:1:0 statement\n" + problem(".debug_line", "the line table is cut off"));
    EXPECT_EQ(lineRows(raw({14}), 0), problem(".debug_line", "its range of lines is 0"));
    EXPECT_EQ(rows(shown("lines", {{".debug_line", unit(Writer({}).u16(6))}})),
              problem(".debug_line", "version 6 is not supported"));
    EXPECT_EQ(rows(shown("lines", {{".debug_line", unit(Writer({}).u16(2).u32(50))}})),
              problem(".debug_line", "the unit is damaged"));
}

/// For processors that put several operations into one instruction.
TEST(DebugLines, Operations)
{
    const Content table = unit(join(
        {Writer({}).u16(4).u32(11), raw({16, 3, 0, 1, 1, 4}), raw({0, 1, 1}), raw({0, 0}), raw({2, 4, 1})}));
    const std::string text = shown("lines", {{".debug_line", table}});
    EXPECT_NE(text.find("instructions of 16, 3 operations in each\n  0000000000000010 1:1:0 operation-1\n"),
              std::string::npos)
        << text;
}

TEST(DebugLines, FilesOfVersion5)
{
    // Each file has a name, a directory, a time, a size, a checksum and something unknown.
    const Content files = join({raw({6, 1, 0x08, 2, 0x0b, 3, 0x0f, 4, 0x0f, 5, 0x1e, 0x70, 0x0b, 1}),
                                raw({'a', 0, 1, 77, 88}), Content(16, 0xab), raw({9})});
    const auto table = [&](const Content& entries)
    {
        const Content header = join({raw({1, 1, 1, 1, 1, 1}), raw({1, 1, 0x08, 2, '/', 0, 'd', 0}), entries});
        return unit(join({Writer({}).u16(5).u8(8).u8(0).u32(header.size()), header}));
    };
    const Parts parts{{".debug_line", table(files)}};
    const std::string text = shown("lines", parts);
    EXPECT_NE(text.find("  directory 1: d\n  file 0: a, directory 1"), std::string::npos) << text;

    elf::ElfDecoder decoder;
    ASSERT_TRUE(decoder.parse(fileWith(parts).build()));
    elf::Warnings warnings;
    const elf::DebugInfo info(decoder, warnings);
    ASSERT_EQ(info.lineTables().size(), 1);
    const elf::DebugLineTable::File& file = info.lineTables()[0].files.at(0);
    EXPECT_EQ(file.modificationTime, 77);
    EXPECT_EQ(file.size, 88);
    EXPECT_EQ(file.checksum.size(), 16);
    EXPECT_EQ(info.lineTables()[0].fileName(0), "d/a");
    EXPECT_EQ(info.lineTables()[0].fileName(1), "");
    EXPECT_NE(info.findLineTable(0, false), nullptr);
    EXPECT_EQ(info.findLineTable(0, true), nullptr);
    EXPECT_EQ(info.findLineTable(1, false), nullptr);

    EXPECT_EQ(rows(shown("lines", {{".debug_line", table(raw({0, 0xff, 0x7f}))}})),
              problem(".debug_line", "the unit is damaged"));
}

TEST(DebugLists, OldRanges)
{
    EXPECT_EQ(listRows("ranges", join({pair(0x10, 0x20), pair(~0ULL, 0x5000), pair(1, 2), pair(0, 0)}), 4),
              "  0000000000001010-0000000000001020\n  base 0000000000005000\n"
              "  0000000000005001-0000000000005002\n");
    EXPECT_EQ(listRows("locations", join({pair(1, 2), raw({1, 0, 0x55}), pair(0, 0)}), 4),
              "  0000000000001001-0000000000001002 (reg5 (rdi))\n");
    EXPECT_EQ(listRows("ranges", pair(1, 2), 4),
              problem(".debug_ranges", "the list goes past the end of the section"));
}

TEST(DebugLists, NewRanges)
{
    const Parts addresses{{".debug_addr", pair(0x7000, 0x8000)}};
    const Content list = join({raw({4, 1, 2, 1, 1, 4, 1, 2, 2, 0, 1, 3, 0, 5, 5}), Writer({}).u64(0x100),
                               raw({4, 1, 2, 6}), pair(1, 2), raw({7}), Writer({}).u64(0x10), raw({9, 0})});
    EXPECT_EQ(listRows("ranges", list, 5, addresses),
              "  0000000000001001-0000000000001002\n  base 0000000000008000\n"
              "  0000000000008001-0000000000008002\n  0000000000007000-0000000000008000\n"
              "  0000000000007000-0000000000007005\n  base 0000000000000100\n"
              "  0000000000000101-0000000000000102\n  0000000000000001-0000000000000002\n"
              "  0000000000000010-0000000000000019\n");
    EXPECT_EQ(listRows("ranges", raw({9}), 5),
              problem(".debug_rnglists", "the kind 9 of a range is not known"));
    // Without the addresses.
    EXPECT_EQ(listRows("ranges", raw({1, 1, 2, 0, 1, 3, 0, 5, 0}), 5),
              "  base address 1 in another file\n  address 0 to address 1 in another file\n"
              "  0x5 bytes from address 0 in another file\n");
}

TEST(DebugLists, NewLocations)
{
    const Content list = join({raw({9, 0, 1, 4, 1, 2, 1, 0x55, 5, 1, 0x30, 6}), Writer({}).u64(0x100),
                               raw({7}), pair(1, 2), raw({0, 8}), Writer({}).u64(0x10), raw({9, 0, 0})});
    EXPECT_EQ(listRows("locations", list, 5),
              "  0000000000001001-0000000000001002 (reg5 (rdi))\n  other addresses (lit0)\n"
              "  base 0000000000000100\n  0000000000000001-0000000000000002 ()\n"
              "  0000000000000010-0000000000000019 ()\n");
}

/// The format of GNU for .dwo files of version 4.
TEST(DebugLists, SplitLocations)
{
    const Content list = join({raw({1, 5, 2, 6, 7, 0, 0, 3, 8}), Writer({}).u32(9), raw({0, 0, 4}),
                               Writer({}).u32(1).u32(2), raw({1, 0, 0x30, 0})});
    EXPECT_EQ(listRows("locations", list, 4, {}, true),
              "  base address 5 in another file\n  address 6 to address 7 in another file ()\n"
              "  0x9 bytes from address 8 in another file ()\n  0000000000000001-0000000000000002 (lit0)\n");
    EXPECT_EQ(listRows("locations", raw({5}), 4, {}, true),
              problem(".debug_loc.dwo", "the kind 5 of a range is not known"));
}

/// Forged entries that all have a list at another place of the same bytes.
TEST(DebugLists, Overlapping)
{
    std::vector<Content> entries{Writer({}).u16(4).u32(0).u8(8)};
    std::vector<Content> list;
    for(std::uint32_t i = 0; i < 50; ++i)
    {
        entries.push_back(join({raw({1}), Writer({}).u32(std::uint64_t{16} * i)}));
        list.push_back(pair(1, 2));
    }
    list.push_back(pair(0, 0));
    const std::string text = shown("ranges", {{".debug_abbrev", raw({1, 0x0b, 0, 0x55, 0x17, 0, 0, 0})},
                                              {".debug_info", unit(join(entries))},
                                              {".debug_ranges", join(list)}});
    EXPECT_NE(text.find("the lists overlap"), std::string::npos) << text;
}

TEST(DebugFrames, Pointers)
{
    const auto name = [](const std::string& start, const std::string& end)
    {
        return "  0x11 function " + start + "-" + end;
    };
    const std::string expected = name("0000000000002000", "0000000000002010");
    const Content address = Writer({}).u64(0x2000);
    const Content size = Writer({}).u64(0x10);
    EXPECT_EQ(encoded(0x00, address, size), expected);
    EXPECT_EQ(encoded(0x08, address, size), expected);
    EXPECT_EQ(encoded(0x04, address, size), expected);
    EXPECT_EQ(encoded(0x0c, address, size), expected);
    EXPECT_EQ(encoded(0x01, raw({0x80, 0x40}), raw({0x10})), expected);
    EXPECT_EQ(encoded(0x09, raw({0x80, 0xc0, 0}), raw({0x10})), expected);
    EXPECT_EQ(encoded(0x02, raw({0, 0x20}), raw({0x10, 0})), expected);
    EXPECT_EQ(encoded(0x0a, raw({0, 0x20}), raw({0x10, 0})), expected);
    EXPECT_EQ(encoded(0x03, Writer({}).u32(0x2000), Writer({}).u32(0x10)), expected);
    // Counted from the pointer, which is at 0x1019.
    EXPECT_EQ(encoded(0x1b, Writer({}).u32(0xfffffff0), Writer({}).u32(0x10)),
              name("0000000000001009", "0000000000001019"));
    EXPECT_NE(encoded(0x05, address, size).find("the pointer encoding 0x5 is not known"), std::string::npos);
    // Bytes up to a multiple of 8, then an address. The size has the plain format.
    EXPECT_EQ(encoded(0x50, join({Content(7, 0), address}), size), expected);
}

TEST(DebugFrames, CommonParts)
{
    const auto common = [](const Content& content)
    {
        return frameRows(".eh_frame", unit(join({Writer({}).u32(0), content})));
    };
    const std::string start = "  0x0 common: version 1, augmentation ";
    const std::string end = ", code alignment 1, data alignment -8, return address in r16 (rip)";
    // Of the first GNU compilers, with a pointer.
    EXPECT_EQ(common(join({raw({1, 'e', 'h', 0}), Writer({}).u64(5), raw({1, 0x78, 16})})),
              start + "\"eh\"" + end + "\n");
    EXPECT_EQ(common(join({raw({1, 'z', 'P', 'L', 'S', 'B', 'G', 0, 1, 0x78, 16, 4, 2, 0x34, 0x12, 0xff})})),
              start + "\"zPLSBG\"" + end + ", personality 0x1234\n");
    EXPECT_EQ(common(join({raw({1, 'z', '?', 'R', 0, 1, 0x78, 16, 2, 7, 7})})),
              start + "\"z?R\"" + end + "\n");
    EXPECT_EQ(common(raw({2})), problem(".eh_frame", "version 2 is not supported"));
    EXPECT_EQ(
        frameRows(".debug_frame",
                  unit(join({Writer({}).u32(0xffffffff), raw({4, 0, 8, 0, 1, 0x78, 0x90, 1})}))),
        "  0x0 common: version 4, augmentation \"\", code alignment 1, data alignment -8, return address in "
        "r144\n");
    EXPECT_EQ(frameRows(".debug_frame", unit(Writer({}).u32(0x10).u64(1).u64(2))),
              problem(".debug_frame", "its common part at 0x10 is not there"));
    EXPECT_EQ(
        frameRows(".debug_frame", unit64(join({Writer({}).u64(~0ULL), raw({3, 0, 1, 0x78, 16})}))),
        "  0x0 common: version 3, augmentation \"\", code alignment 1, data alignment -8, return address in "
        "r16 (rip)\n");
}

TEST(DebugFrames, Instructions)
{
    EXPECT_EQ(instructions(raw({0x01, 0x34, 0x12, 0, 0, 0, 0, 0, 0})), "    set_loc: 0x1234\n");
    EXPECT_EQ(instructions(raw({0x41, 0x02, 2, 0x03, 3, 0, 0x04, 4, 0, 0, 0, 0x1d, 5, 0, 0, 0, 0, 0, 0, 0})),
              "    advance_loc: 2 to 0x2\n    advance_loc1: 4 to 0x6\n    advance_loc2: 6 to 0xc\n"
              "    advance_loc4: 8 to 0x14\n    MIPS_advance_loc8: 10 to 0x1e\n");
    EXPECT_EQ(instructions(raw({0x86, 2, 0x05, 6, 2, 0x11, 6, 0x7e, 0x2f, 6, 2})),
              "    offset: r6 (rbp) at cfa-16\n    offset_extended: r6 (rbp) at cfa-16\n"
              "    offset_extended_sf: r6 (rbp) at cfa+16\n"
              "    GNU_negative_offset_extended: r6 (rbp) at cfa+16\n");
    EXPECT_EQ(instructions(raw({0x14, 6, 2, 0x15, 6, 0x7e})),
              "    val_offset: r6 (rbp) is cfa-16\n    val_offset_sf: r6 (rbp) is cfa+16\n");
    EXPECT_EQ(instructions(raw({0xc6, 0x06, 6, 0x07, 6, 0x08, 6, 0x09, 6, 3})),
              "    restore: r6 (rbp)\n    restore_extended: r6 (rbp)\n    undefined: r6 (rbp)\n"
              "    same_value: r6 (rbp)\n    register: r6 (rbp) in r3 (rbx)\n");
    EXPECT_EQ(instructions(raw({0x0c, 7, 8, 0x12, 7, 0x7f, 0x0d, 6, 0x0e, 16, 0x13, 0x7e, 0x2e, 8})),
              "    def_cfa: r7 (rsp) +8\n    def_cfa_sf: r7 (rsp) +8\n    def_cfa_register: r6 (rbp)\n"
              "    def_cfa_offset: +16\n    def_cfa_offset_sf: +16\n    GNU_args_size: +8\n");
    EXPECT_EQ(instructions(raw({0x0f, 1, 0x30, 0x10, 6, 1, 0x31, 0x16, 6, 1, 0x32})),
              "    def_cfa_expression: (lit0)\n    expression: r6 (rbp) (lit1)\n"
              "    val_expression: r6 (rbp) (lit2)\n");
    EXPECT_EQ(instructions(raw({0x0a, 0x0b, 0x2d, 0x00})),
              "    remember_state\n    restore_state\n    GNU_window_save\n    nop\n");
    EXPECT_EQ(instructions(raw({0x2d}), elf::machine::aarch64), "    AARCH64_negate_ra_state\n");
    EXPECT_EQ(instructions(raw({0x00, 0x3f, 0x00})), "    nop\n    <corrupt>\n");
    EXPECT_EQ(instructions(raw({0x0e})), "    <corrupt>\n");
}

TEST(DebugFrames, Index)
{
    const auto index = [](const Content& content)
    {
        ElfBuilder builder;
        builder.section({.name = ".eh_frame_hdr", .content = content, .address = 0x1000});
        return shown("frames", builder);
    };
    // Two entries, counted from the start of the section.
    EXPECT_EQ(index(join({raw({1, 0x1b, 0x03, 0x3b}), Writer({}).u32(0x100).u32(2),
                          Writer({}).u32(0x10).u32(0x20).u32(0x30).u32(0x40)})),
              "Index of call frames at 0x1104: 2\n  0000000000001010 0000000000001020\n"
              "  0000000000001030 0000000000001040\nCall frames: none\n");
    EXPECT_EQ(index(raw({1, 0xff, 0xff, 0xff})), "Index of call frames at 0x0: 0\nCall frames: none\n");
    EXPECT_NE(index(raw({2, 0, 0, 0})).find("version 2 is not supported"), std::string::npos);
    EXPECT_NE(index(raw({1, 0xff, 0x02, 0x02, 5, 0, 1, 0, 2, 0, 3, 0})).find("the table is cut off"),
              std::string::npos);
}

TEST(DebugTables, AddressSets)
{
    // With segments of 2 bytes the pairs have 18 bytes, and the first one starts at 18.
    const Content segments = unit(join({Writer({}).u16(2).u32(0x40).u8(8).u8(2), Content(6, 0),
                                        Writer({}).u16(1).u64(0x100).u64(4), Content(18, 0)}));
    const std::string text = shown("ranges", {{".debug_aranges", segments}});
    EXPECT_NE(text.find("Addresses of the unit at 0x40: 1\n  0000000000000100-0000000000000104\n"),
              std::string::npos)
        << text;
}

TEST(DebugTables, NameSets)
{
    const Content set = unit(join(
        {Writer({}).u16(2).u32(0x40).u32(0x50), Writer({}).u32(0x0c), raw({'a', 0}), Writer({}).u32(0)}));
    EXPECT_NE(shown("names", {{".debug_pubnames", set}}).find("  <0x4c> a\n"), std::string::npos);
    EXPECT_NE(
        shown("names", {{".debug_pubnames", unit(Writer({}).u16(3))}}).find("version 3 is not supported"),
        std::string::npos);
}

TEST(DebugTables, NameIndex)
{
    // One unit, one name with two entries, and forms of all kinds.
    const auto index = [](const Content& declarations, const Content& pool)
    {
        const Content header = Writer({}).u16(5).u16(0).u32(1).u32(0).u32(0).u32(0).u32(1);
        return shown("names", {{".debug_str", raw({'a', 0})},
                               {".debug_names", unit(join({header, Writer({}).u32(declarations.size()).u32(0),
                                                           Writer({}).u32(0x10), Writer({}).u32(0).u32(0),
                                                           declarations, pool}))}});
    };
    const Content declarations = raw({1, 0x2e, 3, 0x13, 1, 0x21, 5, 0, 0, 0});
    const std::string text = index(declarations, join({raw({1}), Writer({}).u32(0x20), raw({0})}));
    EXPECT_NE(text.find(" a\n    subprogram die_offset 0x20 compile_unit 0x5\n"), std::string::npos) << text;
    EXPECT_NE(index(declarations, raw({9, 0})).find("the entry at 0x0 is damaged"), std::string::npos);
    // The declarations can end without a zero.
    EXPECT_NE(index(raw({1, 0x2e, 0, 0}), raw({1, 0})).find(" a\n    subprogram\n"), std::string::npos);
}

TEST(DebugTables, Macros)
{
    const auto macros = [](const std::string& section, const Content& content)
    {
        return rows(shown("macros", {{section, content}, {".debug_str", raw({'a', 0, 'b', 0})}}));
    };
    const std::string start = "Macros in .debug_macinfo at 0x0: ";
    EXPECT_EQ(macros(".debug_macinfo", raw({3, 0, 1, 1, 2, 'x', 0, 2, 3, 'x', 0, 4, 0xff, 5, 'v', 0, 0})),
              start + "5\n  line 0 start file 1 \n  line 2 define x\n  line 3 undef x\n  end file\n"
                      "  extension 0x0 v\n");
    EXPECT_EQ(macros(".debug_macinfo", raw({1, 2, 'x', 0, 9})),
              start + "1\n  line 2 define x\n" +
                  problem(".debug_macinfo", "the kind 0x9 of a macro is not known"));
    EXPECT_EQ(macros(".debug_macinfo", raw({1})), problem(".debug_macinfo", "the table is cut off"));

    // Offsets of 8 bytes, a line table, and one own kind with a number and a text.
    const Content own = join({raw({5, 0, 7}), Writer({}).u64(0x30), raw({1, 0xe5, 2, 0x0b, 0x08})});
    const std::string name = "Macros in .debug_macro at 0x0: ";
    EXPECT_EQ(macros(".debug_macro", join({own, raw({0xe5, 1, 'q', 0, 5, 1}), Writer({}).u64(2), raw({6, 2}),
                                           Writer({}).u64(0), raw({7}), Writer({}).u64(0x40), raw({0})})),
              name +
                  "4\n  extension 0xe5 \n  line 1 define b\n  line 2 undef a\n  import the table at 0x40\n");
    EXPECT_EQ(macros(".debug_macro", raw({5, 0, 0, 3, 0, 1, 1, 2, 'x', 0, 2, 3, 'x', 0, 4, 0})),
              name + "4\n  line 0 start file 1 \n  line 2 define x\n  line 3 undef x\n  end file\n");
    // Texts and tables in a supplementary file.
    EXPECT_EQ(
        macros(".debug_macro", join({raw({5, 0, 0, 8, 1, 2, 0, 0, 0, 9, 1, 2, 0, 0, 0, 10, 3, 0, 0, 0, 0})})),
        name + "3\n  line 1 define \n  line 1 undef \n  import the table at 0x3\n");
    EXPECT_EQ(macros(".debug_macro", raw({5, 0, 0, 0xe6})),
              problem(".debug_macro", "the kind 0xe6 of a macro is not known"));
    EXPECT_EQ(macros(".debug_macro", raw({3, 0, 0})), problem(".debug_macro", "version 3 is not supported"));
}

TEST(DebugTables, PackageIndex)
{
    const auto index = [](const Content& content)
    {
        return shown("units", {{".debug_cu_index", content}});
    };
    // One unit in the second of two slots, with a part of .debug_info.
    const auto content = [](std::uint32_t version, std::uint32_t row, std::uint32_t otherRow = 0)
    {
        return Content(Writer({})
                           .u32(version)
                           .u32(1)
                           .u32(1)
                           .u32(2)
                           .u64(0)
                           .u64(0x1234)
                           .u32(otherRow)
                           .u32(row)
                           .u32(1)
                           .u32(0x10)
                           .u32(0x20));
    };
    const std::string unitText = "  0x0000000000001234 info 0x10+0x20\n";
    EXPECT_NE(index(content(2, 1)).find("version 2, 1 units\n" + unitText), std::string::npos)
        << index(content(2, 1));
    EXPECT_NE(index(content(5, 1)).find("version 5, 1 units\n" + unitText), std::string::npos);
    EXPECT_NE(index(content(7, 1)).find("version 7 is not supported"), std::string::npos);
    EXPECT_NE(index(content(5, 2)).find("the hash table is damaged"), std::string::npos);
    EXPECT_NE(index(content(5, 1, 1)).find("the hash table is damaged"), std::string::npos);
    EXPECT_NE(index(raw({5, 0, 0, 0, 1})).find("the index is cut off"), std::string::npos)
        << index(raw({5, 0, 0, 0, 1}));
}

TEST(DebugTables, Addresses)
{
    // Before version 5 there is no header.
    const Parts old{{".debug_abbrev", raw({1, 0x11, 0, 0, 0, 0})},
                    {".debug_info", unit(Writer({}).u16(4).u32(0).u8(8).u8(1))},
                    {".debug_addr", pair(1, 2)}};
    EXPECT_EQ(shown("addresses", old),
              "Address tables: 1\nAddresses at 0x0: 2\n      0 0000000000000001\n      1 0000000000000002\n");
}

/// Sections that old compilers packed have another name.
TEST(DebugTables, OldNamesOfSections)
{
    const Content set = unit(join({Writer({}).u16(2).u32(0x40).u32(0x50), Writer({}).u32(0)}));
    EXPECT_NE(shown("names", {{".zdebug_pubnames", set}}).find("Names in .zdebug_pubnames"),
              std::string::npos);
}

TEST(DebugPrograms, UnknownPart)
{
    const ElfBuilder builder;
    const std::string text = shown("nothing", builder);
    EXPECT_NE(text.find("there is no debug information \"nothing\""), std::string::npos) << text;
    // Without any debug information.
    EXPECT_NE(shown("all", builder).find("Debug information: 0 units\n"), std::string::npos);
}
