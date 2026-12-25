#include <gtest/gtest.h>

#include "debug_builder.h"

namespace
{

/// Declares one entry without children, with the number 1.
Content declaration(int tag, const std::vector<std::pair<int, int>>& attributes)
{
    Content result = raw({1, tag, 0});
    const auto number = [&](int value)
    {
        // Two bytes are enough for all names and forms.
        result.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
        result.push_back(static_cast<std::uint8_t>(value >> 7));
    };
    for(const auto& [name, form] : attributes)
    {
        number(name);
        number(form);
        if(form == 0x21)
        {
            result.push_back(0x7d);
        }
    }
    result.insert(result.end(), {0, 0, 0});
    return result;
}

/// A unit of version 5 with one entry.
Content newUnit(const Content& entry, int type = 1, Layout layout = {}, int addressSize = 8)
{
    return unit(join({Writer(layout).u16(5).u8(static_cast<std::uint64_t>(type)),
                      Writer(layout).u8(static_cast<std::uint64_t>(addressSize)).u32(0), raw({1}), entry}),
                layout);
}

/// The same with a version before 5.
Content oldUnit(int version, const Content& entry, int addressSize = 8)
{
    return unit(
        join({Writer({}).u16(static_cast<std::uint64_t>(version)).u32(0), raw({addressSize, 1}), entry}));
}

/// Value of an attribute with the given name and form. The number 0x3a is DW_AT_decl_file, 0x1c const_value.
std::string valueOf(int name, int form, const Content& value, const Parts& others = {}, int version = 5)
{
    Parts parts{{".debug_abbrev", declaration(0x34, {{name, form}})},
                {".debug_info", version >= 5 ? newUnit(value) : oldUnit(version, value)}};
    parts.insert(parts.end(), others.begin(), others.end());
    std::string text = shown("info", parts);
    const std::size_t start = text.find("      ");
    if(start == std::string::npos)
    {
        return text;
    }
    const std::string line = text.substr(start + 6, text.find('\n', start) - start - 6);
    return line.substr(line.find(": ") + 2);
}

constexpr int constValue = 0x1c;
constexpr int location = 0x02;

std::string expression(const Content& bytes, std::uint16_t machine = elf::machine::amd64, int version = 5,
                       int offsetSize = 4)
{
    elf::DebugUnit unit;
    unit.offset = 0x100;
    unit.version = static_cast<std::uint16_t>(version);
    unit.offsetSize = static_cast<std::uint8_t>(offsetSize);
    unit.addressSize = 8;
    elf::FileHeader header;
    header.machine = machine;
    header.byteOrder = elf::ByteOrder::Little;
    return elf::expressionText(bytes, unit, header);
}

} // namespace

TEST(DebugForms, Numbers)
{
    EXPECT_EQ(valueOf(constValue, 0x01, Writer({}).u64(0x1234)), "0x1234");
    EXPECT_EQ(valueOf(constValue, 0x0b, raw({0xff})), "255");
    EXPECT_EQ(valueOf(constValue, 0x05, raw({0x34, 0x12})), "4660");
    EXPECT_EQ(valueOf(constValue, 0x06, Writer({}).u32(70000)), "70000");
    EXPECT_EQ(valueOf(constValue, 0x07, Writer({}).u64(5000000000)), "5000000000");
    EXPECT_EQ(valueOf(constValue, 0x0d, raw({0x7f})), "-1");
    EXPECT_EQ(valueOf(constValue, 0x0f, raw({0x80, 0x01})), "128");
    EXPECT_EQ(valueOf(constValue, 0x21, {}), "-3");
    EXPECT_EQ(valueOf(0x3f, 0x0c, raw({0})), "no");
    EXPECT_EQ(valueOf(0x3f, 0x0c, raw({1})), "yes");
    EXPECT_EQ(valueOf(0x3f, 0x19, {}), "yes");
    // The form can be stored with the value.
    EXPECT_EQ(valueOf(constValue, 0x16, raw({0x0b, 7})), "7");
}

TEST(DebugForms, Bytes)
{
    EXPECT_EQ(valueOf(constValue, 0x0a, raw({2, 0xab, 0xcd})), "abcd");
    EXPECT_EQ(valueOf(constValue, 0x09, raw({2, 0xab, 0xcd})), "abcd");
    EXPECT_EQ(valueOf(constValue, 0x03, raw({2, 0, 0xab, 0xcd})), "abcd");
    EXPECT_EQ(valueOf(constValue, 0x04, raw({2, 0, 0, 0, 0xab, 0xcd})), "abcd");
    EXPECT_EQ(valueOf(constValue, 0x1e, Content(16, 0x11)), std::string(32, '1'));
    EXPECT_EQ(valueOf(location, 0x18, raw({2, 0x91, 0x7f})), "(fbreg: -1)");
    // Before version 4, and in programs of Go, only the name of the attribute says that it is an expression.
    EXPECT_EQ(valueOf(location, 0x0a, raw({1, 0x30})), "(lit0)");
    EXPECT_EQ(valueOf(location, 0x0a, raw({1, 0x30}), {}, 3), "(lit0)");
    EXPECT_EQ(valueOf(constValue, 0x0a, raw({1, 0x30}), {}, 3), "30");
}

TEST(DebugForms, Texts)
{
    const Content texts = bytes(std::string_view("one\0two\0", 8));
    EXPECT_EQ(valueOf(0x25, 0x08, bytes(std::string_view("name\0", 5))), "\"name\"");
    EXPECT_EQ(valueOf(0x25, 0x0e, Writer({}).u32(4), {{".debug_str", texts}}), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x1f, Writer({}).u32(4), {{".debug_line_str", texts}}), "\"two\"");
    // Without the section, or outside of it.
    EXPECT_EQ(valueOf(0x25, 0x0e, Writer({}).u32(4)), "text 0x4 in another file");
    EXPECT_EQ(valueOf(0x25, 0x0e, Writer({}).u32(8), {{".debug_str", texts}}), "text 0x8 in another file");
    EXPECT_EQ(valueOf(0x25, 0x0e, Writer({}).u32(4), {{".debug_str", bytes("no end")}}),
              "text 0x4 in another file");
    // In a file that dwz makes.
    EXPECT_EQ(valueOf(0x25, 0x1d, Writer({}).u32(4), {{".debug_str", texts}}), "text 0x4 in another file");
    EXPECT_EQ(valueOf(0x25, 0x1f21, Writer({}).u32(4), {{".debug_str", texts}}), "text 0x4 in another file");

    const Parts indexes{{".debug_str", texts}, {".debug_str_offsets", Writer({}).u32(0).u32(4)}};
    EXPECT_EQ(valueOf(0x25, 0x1a, raw({1}), indexes), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x1f02, raw({1}), indexes), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x25, raw({1}), indexes), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x26, raw({1, 0}), indexes), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x27, raw({1, 0, 0}), indexes), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x28, raw({1, 0, 0, 0}), indexes), "\"two\"");
    EXPECT_EQ(valueOf(0x25, 0x1a, raw({2}), indexes), "text 0x2 in another file");
    EXPECT_EQ(valueOf(0x25, 0x16, raw({0x0e, 4, 0, 0, 0}), indexes), "\"two\"");
}

TEST(DebugForms, Addresses)
{
    const Parts addresses{{".debug_addr", Writer({}).u64(0x1000).u64(0x2000)}};
    EXPECT_EQ(valueOf(constValue, 0x1b, raw({1}), addresses), "0x2000");
    EXPECT_EQ(valueOf(constValue, 0x1f01, raw({1}), addresses), "0x2000");
    EXPECT_EQ(valueOf(constValue, 0x29, raw({1}), addresses), "0x2000");
    EXPECT_EQ(valueOf(constValue, 0x2a, raw({1, 0}), addresses), "0x2000");
    EXPECT_EQ(valueOf(constValue, 0x2b, raw({1, 0, 0}), addresses), "0x2000");
    EXPECT_EQ(valueOf(constValue, 0x2c, raw({1, 0, 0, 0}), addresses), "0x2000");
    EXPECT_EQ(valueOf(constValue, 0x1b, raw({2}), addresses), "address 2 in another file");
}

TEST(DebugForms, References)
{
    EXPECT_EQ(valueOf(0x49, 0x11, raw({0x0c})), "<0xc>");
    EXPECT_EQ(valueOf(0x49, 0x12, raw({0x0c, 1})), "<0x10c>");
    EXPECT_EQ(valueOf(0x49, 0x13, Writer({}).u32(12)), "<0xc>");
    EXPECT_EQ(valueOf(0x49, 0x14, Writer({}).u64(12)), "<0xc>");
    EXPECT_EQ(valueOf(0x49, 0x15, raw({0x8c, 1})), "<0x8c>");
    EXPECT_EQ(valueOf(0x49, 0x10, Writer({}).u32(12)), "<0xc>");
    // Version 2 uses the size of an address.
    EXPECT_EQ(valueOf(0x49, 0x10, Writer({}).u64(13), {}, 2), "<0xd>");
    EXPECT_EQ(valueOf(0x49, 0x20, Writer({}).u64(0x1234)), "signature 0x0000000000001234");
    EXPECT_EQ(valueOf(0x49, 0x1c, Writer({}).u32(5)), "<0x5> in another file");
    EXPECT_EQ(valueOf(0x49, 0x24, Writer({}).u64(5)), "<0x5> in another file");
    EXPECT_EQ(valueOf(0x49, 0x1f20, Writer({}).u32(5)), "<0x5> in another file");
}

TEST(DebugForms, Offsets)
{
    EXPECT_EQ(valueOf(0x10, 0x17, Writer({}).u32(0x20)), "0x20");
    // Before version 4 a number can be an offset too.
    EXPECT_EQ(valueOf(0x10, 0x06, Writer({}).u32(0x20), {}, 3), "0x20");
    EXPECT_EQ(valueOf(0x10, 0x07, Writer({}).u64(0x20), {}, 3), "0x20");
    const Parts lists{{".debug_loclists", Writer({}).u32(0x10).u32(0x18)},
                      {".debug_rnglists", Writer({}).u32(0x20).u32(0x28)}};
    EXPECT_EQ(valueOf(location, 0x22, raw({1}), lists), "0x18");
    EXPECT_EQ(valueOf(0x55, 0x23, raw({1}), lists), "0x28");
    EXPECT_EQ(valueOf(0x55, 0x23, raw({9}), lists), "0x9");
}

TEST(DebugForms, NamesOfNumbers)
{
    EXPECT_EQ(valueOf(0x3e, 0x0b, raw({5})), "signed");
    EXPECT_EQ(valueOf(0x3e, 0x0b, raw({0x7f})), "0x7f");
    EXPECT_EQ(valueOf(0x13, 0x0b, raw({0x1c})), "Rust");
    EXPECT_EQ(valueOf(0x8b, 0x0b, raw({1})), "in_class");
    EXPECT_EQ(valueOf(0x12, 0x0b, raw({0x40})), "0x40");
}

TEST(DebugForms, Unknown)
{
    EXPECT_NE(valueOf(constValue, 0x7f, {}).find("form 0x7f is not known"), std::string::npos);
}

TEST(DebugUnits, Damaged)
{
    const Content none = declaration(0x34, {});
    const auto info = [&](const Content& content)
    {
        return rows(shown("units", {{".debug_abbrev", none}, {".debug_info", content}}));
    };
    const std::string start = "ELFDecoder: standard input: \".debug_info\" at 0x0: ";
    EXPECT_EQ(info(oldUnit(1, {})), start + "version 1 is not supported\n");
    EXPECT_EQ(info(newUnit({}, 1, {}, 3)), start + "addresses of 3 bytes are not supported\n");
    EXPECT_EQ(info(raw({1, 2})), start + "the unit is damaged\n");
    EXPECT_EQ(info(raw({4, 0, 0, 0, 5, 0})),
              start + "the unit goes past the end of the section\n" + start + "the unit is damaged\n");
    EXPECT_EQ(info(Content(8, 0)), "");
    // Without any entry.
    EXPECT_EQ(
        info(unit(Writer({}).u16(5).u8(1).u8(8).u32(0))),
        "Unit in .debug_info at 0x0: DWARF 5, compile, 12 bytes, addresses of 8, abbreviations at 0x0\n");
    EXPECT_EQ(
        info(unit64(Writer({}).u16(5).u8(1).u8(8).u64(0).u8(0))),
        "Unit in .debug_info at 0x0: DWARF 5, compile, 25 bytes, addresses of 8, abbreviations at 0x0\n");
}

TEST(DebugUnits, UnknownAbbreviation)
{
    const std::string text =
        shown("info", {{".debug_abbrev", declaration(0x34, {})}, {".debug_info", newUnit(raw({9}))}});
    EXPECT_NE(text.find("<0xc> variable\n"), std::string::npos) << text;
    EXPECT_NE(text.find("the entry at 0xd has an unknown abbreviation 9"), std::string::npos) << text;
    const std::string cut = shown("info", {{".debug_abbrev", declaration(0x34, {{constValue, 0x0b}})},
                                           {".debug_info", newUnit(raw({9, 1}))}});
    EXPECT_NE(cut.find("the last entry is cut off"), std::string::npos) << cut;
}

/// Forged units that all start at another place of the same table.
TEST(DebugUnits, OverlappingAbbreviations)
{
    Content table;
    for(int i = 0; i < 50; ++i)
    {
        table = join({raw({1, 0x34, 0, 0, 0}), table});
    }
    std::vector<Content> units;
    for(std::uint32_t i = 0; i < 40; ++i)
    {
        units.push_back(unit(Writer({}).u16(5).u8(1).u8(8).u32(std::uint64_t{5} * i).u8(0)));
    }
    const std::string text = shown("units", {{".debug_abbrev", table}, {".debug_info", join(units)}});
    EXPECT_NE(text.find("its abbreviations overlap with others"), std::string::npos) << text;
}

TEST(DebugUnits, Name)
{
    const Content table = join({raw({1, 0x34, 1, 0x03, 0x08, 0, 0}), raw({2, 0x34, 0, 0x49, 0x10, 0, 0, 0})});
    const Content first = unit(join({Writer({}).u16(5).u8(1).u8(8).u32(0), raw({1, 'a', 0})}));
    const Content second = unit(join({Writer({}).u16(5).u8(1).u8(8).u32(0), raw({2}), Writer({}).u32(0x0c),
                                      raw({2}), Writer({}).u32(0x0d), raw({2}), Writer({}).u32(0x100)}));
    const Parts parts{{".debug_abbrev", table}, {".debug_info", join({first, second})}};
    const std::string text = shown("info", parts);
    EXPECT_NE(text.find("type: <0xc> a\n"), std::string::npos) << text;
    // These are not the starts of entries.
    EXPECT_NE(text.find("type: <0xd>\n"), std::string::npos) << text;
    EXPECT_NE(text.find("type: <0x100>\n"), std::string::npos) << text;

    elf::ElfDecoder file;
    ASSERT_TRUE(file.parse(fileWith(parts).build()));
    elf::Warnings warnings;
    const elf::DebugInfo info(file, warnings);
    ASSERT_EQ(info.units().size(), 2);
    EXPECT_EQ(info.entryName(info.units()[1], 0x0c), "a");
    elf::DebugUnit other = info.units()[0];
    other.offset = 0x1000;
    EXPECT_EQ(info.entryName(other, 0x0c), "a");
    // Units of another section have no entry there.
    other.sectionNumber = 7;
    EXPECT_EQ(info.entryName(other, 0x0c), "");
    other.sectionNumber = 0;
    EXPECT_EQ(info.entryName(other, 0x0c), "");
}

/// Only the first attributes are searched for a name.
TEST(DebugUnits, NameAfterVeryManyAttributes)
{
    std::vector<std::pair<int, int>> attributes(40, {0x3f, 0x19});
    attributes.emplace_back(0x03, 0x08);
    const Parts parts{{".debug_abbrev", declaration(0x34, attributes)},
                      {".debug_info", newUnit(raw({'a', 0}))}};
    elf::ElfDecoder file;
    ASSERT_TRUE(file.parse(fileWith(parts).build()));
    elf::Warnings warnings;
    const elf::DebugInfo info(file, warnings);
    EXPECT_EQ(info.entryName(info.units().at(0), 0x0c), "");
}

TEST(DebugExpressions, Operands)
{
    EXPECT_EQ(expression(join({raw({0x03}), Writer({}).u64(0x1234)})), "addr: 0x1234");
    EXPECT_EQ(expression(raw({0x08, 0xff, 0x09, 0xff})), "const1u: 255; const1s: -1");
    EXPECT_EQ(expression(raw({0x0a, 0xff, 0xff, 0x0b, 0xff, 0xff})), "const2u: 65535; const2s: -1");
    EXPECT_EQ(expression(join({raw({0x0c}), Writer({}).u32(~0U), raw({0x0d}), Writer({}).u32(~0U)})),
              "const4u: 4294967295; const4s: -1");
    EXPECT_EQ(expression(join({raw({0x0e}), Writer({}).u64(~0ULL), raw({0x0f}), Writer({}).u64(~0ULL)})),
              "const8u: 18446744073709551615; const8s: -1");
    EXPECT_EQ(expression(raw({0x10, 0x81, 1, 0x11, 0x7e})), "constu: 129; consts: -2");
    EXPECT_EQ(expression(raw({0x28, 0xfd, 0xff})), "bra: -3");
    EXPECT_EQ(expression(raw({0x55, 0x75, 8, 0x90, 17, 0x92, 7, 0x70})),
              "reg5 (rdi); breg5 (rdi): 8; regx: r17 (xmm0); bregx: r7 (rsp) -16");
    EXPECT_EQ(expression(raw({0x55}), elf::machine::sparcV9), "reg5");
    EXPECT_EQ(expression(raw({0x93, 4, 0x94, 2, 0x9d, 3, 1})), "piece: 4; deref_size: 2; bit_piece: 3 1");
    EXPECT_EQ(expression(raw({0x9e, 2, 0xab, 0xcd, 0x9f})), "implicit_value: abcd; stack_value");
    EXPECT_EQ(expression(raw({0xe0, 0x9c, 0x96, 0xf0})),
              "GNU_push_tls_address; call_frame_cfa; nop; GNU_uninit");
    EXPECT_EQ(expression(raw({0xa1, 5, 0xa2, 6})), "addrx: index 5; constx: index 6");
}

TEST(DebugExpressions, OtherEntries)
{
    EXPECT_EQ(expression(raw({0x98, 0x10, 0})), "call2: <0x110>");
    EXPECT_EQ(expression(raw({0x99, 0x10, 0, 0, 0})), "call4: <0x110>");
    EXPECT_EQ(expression(raw({0x9a, 0x10, 0, 0, 0})), "call_ref: <0x10>");
    EXPECT_EQ(expression(raw({0xa0, 0x10, 0, 0, 0, 0x7c})), "implicit_pointer: <0x10> -4");
    // Version 2 has the size of an address there.
    EXPECT_EQ(expression(raw({0xf2, 0x10, 0, 0, 0, 0, 0, 0, 0, 4}), elf::machine::amd64, 2),
              "GNU_implicit_pointer: <0x10> 4");
    EXPECT_EQ(expression(raw({0xa3, 1, 0x55})), "entry_value: (reg5 (rdi))");
    EXPECT_EQ(expression(raw({0xa4, 0x20, 2, 1, 2})), "const_type: <0x120> 0102");
    EXPECT_EQ(expression(raw({0xa5, 17, 0x20})), "regval_type: r17 (xmm0) <0x120>");
    EXPECT_EQ(expression(raw({0xa6, 8, 0x20, 0xa8, 0})), "deref_type: 8 <0x120>; convert: generic");
}

TEST(DebugExpressions, Damaged)
{
    EXPECT_EQ(expression(raw({0x30, 0x08})), "lit0; <corrupt>");
    // Nothing is known about what follows.
    EXPECT_EQ(expression(raw({0x30, 0xef, 1, 2})), "lit0; 0xef ...");
    EXPECT_EQ(expression(raw({0x30, 0x01, 2})), "lit0; 0x1 ...");
    Content nested;
    for(int i = 0; i < 20; ++i)
    {
        nested = join({raw({0xa3, static_cast<int>(nested.size())}), nested});
    }
    EXPECT_NE(expression(nested).find("(...)"), std::string::npos);
}

TEST(DebugRegisters, Names)
{
    const auto name = [](std::uint64_t number, std::uint16_t machine)
    {
        return elf::debugRegisterName(number, machine);
    };
    EXPECT_EQ(name(7, elf::machine::amd64), "r7 (rsp)");
    EXPECT_EQ(name(16, elf::machine::amd64), "r16 (rip)");
    EXPECT_EQ(name(56, elf::machine::amd64), "r56");
    EXPECT_EQ(name(58, elf::machine::amd64), "r58 (fs.base)");
    EXPECT_EQ(name(67, elf::machine::amd64), "r67 (xmm16)");
    EXPECT_EQ(name(4, elf::machine::i386), "r4 (esp)");
    EXPECT_EQ(name(30, elf::machine::aarch64), "r30 (x30)");
    EXPECT_EQ(name(31, elf::machine::aarch64), "r31 (sp)");
    EXPECT_EQ(name(2, elf::machine::riscV), "r2 (sp)");
    EXPECT_EQ(name(17, elf::machine::s390), "r17 (f2)");
    EXPECT_EQ(name(14, elf::machine::arm), "r14 (lr)");
    EXPECT_EQ(name(~0ULL, elf::machine::amd64), "r18446744073709551615");
}
