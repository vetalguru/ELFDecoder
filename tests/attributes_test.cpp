#include <gtest/gtest.h>

#include "elf_builder.h"
#include "elfnames.h"

using elf::AttributeGroup;
using elf::Warnings;

namespace machine = elf::machine;

namespace
{

constexpr std::uint32_t gnuAttributes = 0x6ffffff5;
constexpr std::uint32_t processorAttributes = 0x70000003;

struct Decoded
{
    std::vector<std::string> lines;
    Warnings warnings;
};

/// The attributes in the sections of a file, one line for each, after a line for each group.
Decoded decode(const ElfBuilder& builder)
{
    elf::ElfDecoder file;
    EXPECT_TRUE(file.parse(builder.build()));
    Decoded result;
    for(const AttributeGroup& group : file.attributes(result.warnings))
    {
        std::string title = std::to_string(static_cast<int>(group.scope)) + " " + std::string(group.vendor);
        for(const std::uint64_t index : group.indexes)
        {
            title += " " + std::to_string(index);
        }
        result.lines.push_back(title);
        for(const elf::Attribute& attribute : group.attributes)
        {
            result.lines.push_back(attributeText(attribute, group.vendor, builder.machine));
        }
    }
    return result;
}

/// A part with its size in front.
Content part(const Writer& writer, std::size_t before, const Content& content)
{
    return join({Writer(writer).u32(before + 4 + content.size()), content});
}

/// Attributes of one vendor for the whole file.
Content attributes(const Writer& writer, std::string_view vendor, const Content& tags)
{
    const Content name = join({bytes(vendor), Content(1)});
    return join({bytes("A"), part(writer, 0, join({name, bytes("\x01"), part(writer, 1, tags)}))});
}

Decoded decode(std::uint16_t machine, std::uint32_t type, std::string_view vendor, const Content& tags,
               Layout layout = {})
{
    ElfBuilder builder(layout);
    builder.machine = machine;
    builder.section({.name = ".x", .type = type, .content = attributes(builder.writer(), vendor, tags)});
    Decoded result = decode(builder);
    EXPECT_EQ(result.warnings, Warnings{});
    return result;
}

using Lines = std::vector<std::string>;

} // namespace

TEST(Attributes, Arm)
{
    const Content tags{5, 'x', 0, 6, 10, 6, 99, 7, 'A', 7, 1, 32, 1, 'g', 0, 34, 1, 0xc8, 1, 3, 65, 'y', 0};
    EXPECT_EQ(
        decode(machine::arm, processorAttributes, "aeabi", tags).lines,
        (Lines{"1 aeabi", "Tag_CPU_name: \"x\"", "Tag_CPU_arch: v7", "Tag_CPU_arch: 99",
               "Tag_CPU_arch_profile: Application", "Tag_CPU_arch_profile: 1", "Tag_compatibility: 1 \"g\"",
               "Tag_CPU_unaligned_access: v6", "Tag_unknown_200: 3", "Tag_also_compatible_with: \"y\""}));
}

TEST(Attributes, OtherMachines)
{
    const Layout big{elf::Class::Elf32, elf::ByteOrder::Big};
    EXPECT_EQ(decode(machine::riscV, processorAttributes, "riscv", {4, 16, 5, 'r', 'v', 0, 32, 1}).lines,
              (Lines{"1 riscv", "Tag_RISCV_stack_align: 16", "Tag_RISCV_arch: \"rv\"", "Tag_unknown_32: 1"}));
    EXPECT_EQ(decode(machine::arcCompact2, 0x70000001, "ARC", {7, 'x', 0, 9, 4, 12, 1, 13, 0}).lines,
              (Lines{"1 ARC", "Tag_ARC_CPU_name: \"x\"", "Tag_ARC_ABI_osver: v4", "Tag_ARC_ABI_tls: r25",
                     "Tag_ARC_ABI_enumsize: default"}));
    EXPECT_EQ(decode(machine::tiC6000, processorAttributes, "c6xabi", {4, 8, 4, 2}).lines,
              (Lines{"1 c6xabi", "Tag_ISA: C674x", "Tag_ISA: 2"}));
    EXPECT_EQ(decode(machine::msp430, processorAttributes, "mspabi", {8, 3}).lines,
              (Lines{"1 mspabi", "Tag_Data_Model: Restricted Large"}));
    EXPECT_EQ(decode(machine::ppc, gnuAttributes, "gnu", {4, 5, 32, 0, 0}, big).lines,
              (Lines{"1 gnu", "Tag_GNU_Power_ABI_FP: hard float, 128-bit IBM long double",
                     "Tag_unknown_32: 0 \"\""}));
    EXPECT_EQ(decode(machine::sparcV9, gnuAttributes, "gnu", {4, 0, 4, 0x81, 0x84, 1, 8, 1}).lines,
              (Lines{"1 gnu", "Tag_GNU_Sparc_HWCAPS: 0", "Tag_GNU_Sparc_HWCAPS: mul32|0x200|fjfmau",
                     "Tag_GNU_Sparc_HWCAPS2: fjathplus"}));
    EXPECT_EQ(decode(machine::amd64, gnuAttributes, "other", {4, 5}).lines,
              (Lines{"1 other", "Tag_unknown_4: 5"}));
}

/// 64-bit ARM has another format.
TEST(Attributes, Arm64)
{
    ElfBuilder builder;
    builder.machine = machine::aarch64;
    const Writer writer = builder.writer();
    const Content numbers = join({bytes({"aeabi_feature_and_bits\0", 23}), {1, 0, 0, 1, 1, 0}});
    const Content texts = join({bytes({"private\0", 8}), {0, 1, 3, 'x', 0}});
    builder.section({.type = processorAttributes,
                     .content = join({bytes("A"), part(writer, 0, numbers), part(writer, 0, texts)})});
    const Decoded result = decode(builder);
    EXPECT_EQ(result.warnings, Warnings{});
    EXPECT_EQ(result.lines, (Lines{"1 aeabi_feature_and_bits", "Tag_Feature_BTI: yes", "Tag_Feature_PAC: no",
                                   "1 private", "Tag_unknown_3: \"x\""}));
}

/// Attributes for parts of a file, and a scope that nobody knows.
TEST(Attributes, Scopes)
{
    ElfBuilder builder;
    builder.machine = machine::arm;
    const Writer writer = builder.writer();
    const Content content = join({bytes({"aeabi\0", 6}),
                                  {2},
                                  part(writer, 1, {3, 0x80, 1, 0, 8, 1}),
                                  {9},
                                  part(writer, 1, {1}),
                                  {3},
                                  part(writer, 1, {7, 0})});
    builder.section({.type = processorAttributes, .content = join({bytes("A"), part(writer, 0, content)})});
    const Decoded result = decode(builder);
    EXPECT_EQ(result.warnings, Warnings{});
    EXPECT_EQ(result.lines, (Lines{"2 aeabi 3 128", "Tag_ARM_ISA_use: Yes", "3 aeabi 7"}));
}

TEST(Attributes, Mips)
{
    const Layout big{elf::Class::Elf32, elf::ByteOrder::Big};
    ElfBuilder builder(big);
    builder.machine = machine::mips;
    builder.section(
        {.type = 0x7000002a,
         .content =
             builder.writer().u16(0).u8(32).u8(2).u8(1).u8(2).u8(0).u8(5).u32(1).u32(0x801).u32(1).u32(0)});
    builder.section(
        {.type = 0x70000006, .content = builder.writer().u32(1).u32(2).u32(3).u32(4).u32(5).u32(6)});
    EXPECT_EQ(decode(builder).lines,
              (Lines{"1 MIPS ABI flags", "Version: 0", "ISA level: 32", "ISA revision: 2", "GPR size: 32",
                     "CPR1 size: 64", "CPR2 size: 0", "FP ABI: Hard float (32-bit CPU, Any FPU)",
                     "ISA extension: RMI XLR", "ASEs: DSP|microMIPS", "Flags 1: 0x1", "Flags 2: 0x0",
                     "1 MIPS register information", "General registers: 0x1", "Coprocessor 0 registers: 0x2",
                     "Coprocessor 1 registers: 0x3", "Coprocessor 2 registers: 0x4",
                     "Coprocessor 3 registers: 0x5", "gp value: 0x6"}));
}

TEST(Attributes, MipsOptions)
{
    ElfBuilder builder;
    builder.machine = machine::mips;
    const auto registers = [&](std::uint32_t mask)
    {
        return builder.writer().u8(1).u8(40).u16(0).u32(0).u32(mask).u32(0).u32(0).u32(0).u32(0).u32(0).u64(
            9);
    };
    const Content other = builder.writer().u8(2).u8(8).u16(0).u32(0);
    const auto options =
        builder.section({.type = 0x7000000d, .content = join({registers(1), other, registers(6)})});
    EXPECT_EQ(decode(builder).lines,
              (Lines{"1 MIPS register information", "General registers: 0x7", "Coprocessor 0 registers: 0x0",
                     "Coprocessor 1 registers: 0x0", "Coprocessor 2 registers: 0x0",
                     "Coprocessor 3 registers: 0x0", "gp value: 0x9"}));
    builder.at(options).content = other;
    EXPECT_EQ(decode(builder).lines, Lines{});
    builder.at(options).content = Content(8);
    EXPECT_EQ(decode(builder).warnings.size(), 1U);
}

TEST(Attributes, Damaged)
{
    ElfBuilder builder;
    builder.machine = machine::arm;
    const Content good = attributes(builder.writer(), "aeabi", {4, 'x', 0});
    const auto section = builder.section({.name = ".x", .type = processorAttributes, .content = good});
    for(std::size_t size = 2; size < good.size(); ++size)
    {
        builder.at(section).content = Content(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size));
        EXPECT_EQ(decode(builder).warnings, Warnings{"the attributes in \".x\" are damaged"}) << size;
    }
    builder.at(section).content = {'A', 3, 0, 0, 0};
    EXPECT_EQ(decode(builder).warnings, Warnings{"the attributes in \".x\" are damaged"});
    builder.at(section).content = {'B', 3, 0, 0, 0};
    EXPECT_EQ(decode(builder).warnings, Warnings{"the attributes in \".x\" have an unknown version"});
}
