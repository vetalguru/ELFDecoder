#include <gtest/gtest.h>

#include "elf_builder.h"
#include "elfnames.h"

namespace machine = elf::machine;

TEST(Names, Header)
{
    EXPECT_EQ(elf::osAbiName(0, machine::amd64), "System V");
    EXPECT_EQ(elf::osAbiName(3, machine::amd64), "GNU/Linux");
    EXPECT_EQ(elf::osAbiName(200, machine::amd64), "0xc8");
    EXPECT_EQ(elf::fileTypeName(elf::file_type::core), "CORE (core dump)");
    EXPECT_EQ(elf::fileTypeName(0xfe00), "0xfe00");
    EXPECT_EQ(elf::machineName(machine::riscV), "RISC-V");
    EXPECT_EQ(elf::machineName(9999), "0x270f");
}

TEST(Names, Segments)
{
    EXPECT_EQ(elf::segmentTypeName(1, machine::arm), "LOAD");
    EXPECT_EQ(elf::segmentTypeName(0x6474e551, machine::arm), "GNU_STACK");
    // The same number means something else for each machine.
    EXPECT_EQ(elf::segmentTypeName(0x70000001, machine::arm), "EXIDX");
    EXPECT_EQ(elf::segmentTypeName(0x70000001, machine::mips), "RTPROC");
    EXPECT_EQ(elf::segmentTypeName(0x70000001, machine::amd64), "0x70000001");
    EXPECT_EQ(elf::segmentFlags(0), "---");
    EXPECT_EQ(elf::segmentFlags(5), "R-X");
    EXPECT_EQ(elf::segmentFlags(0xfffffff2), "-W-+0xfffffff0");
}

TEST(Names, Sections)
{
    EXPECT_EQ(elf::sectionTypeName(1, machine::arm), "PROGBITS");
    EXPECT_EQ(elf::sectionTypeName(0x70000003, machine::arm), "ARM_ATTRIBUTES");
    EXPECT_EQ(elf::sectionTypeName(0x12345, machine::arm), "0x12345");
    EXPECT_EQ(elf::sectionFlags(0), "");
    EXPECT_EQ(elf::sectionFlags(6), "AX");
    EXPECT_EQ(elf::sectionFlags(0xfff), "WAXMSILOGTCx");
    EXPECT_EQ(elf::sectionFlags(0x80100000), "Eo");
    EXPECT_EQ(elf::sectionFlags(0x10000000), "p");
    EXPECT_EQ(elf::compressionName(2), "ZSTD");
    EXPECT_EQ(elf::compressionName(3), "0x3");
}

TEST(Names, Symbols)
{
    EXPECT_EQ(elf::symbolTypeName(10, machine::amd64), "IFUNC");
    EXPECT_EQ(elf::symbolTypeName(13, machine::sparcV9), "REGISTER");
    EXPECT_EQ(elf::symbolTypeName(13, machine::amd64), "0xd");
    EXPECT_EQ(elf::symbolBindingName(2), "WEAK");
    EXPECT_EQ(elf::symbolBindingName(9), "0x9");
    EXPECT_EQ(elf::symbolVisibilityName(6), "ELIMINATE");
    EXPECT_EQ(elf::symbolVisibilityName(7), "0x7");
    EXPECT_EQ(elf::symbolSectionName({.section = 0}), "UND");
    EXPECT_EQ(elf::symbolSectionName({.section = 0xfff1}), "65521");
    EXPECT_EQ(elf::symbolSectionName({.section = 0xfff1, .special = true}), "ABS");
    EXPECT_EQ(elf::symbolSectionName({.section = 0xfff2, .special = true}), "COM");
    EXPECT_EQ(elf::symbolSectionName({.section = 0xff00, .special = true}), "0xff00");
}

TEST(Names, Dynamic)
{
    const auto text = [](std::uint64_t tag, std::uint64_t value)
    {
        return elf::dynamicValueText({.tag = tag, .value = value}, machine::mips);
    };
    EXPECT_EQ(elf::dynamicTagName(1, machine::mips), "NEEDED");
    EXPECT_EQ(elf::dynamicTagName(0x70000001, machine::mips), "MIPS_RLD_VERSION");
    EXPECT_EQ(elf::dynamicTagName(0x70000001, machine::i386), "0x70000001");
    EXPECT_EQ(elf::dynamicValueText({.tag = 1, .value = 5, .text = "libc.so.6"}, machine::mips), "libc.so.6");
    EXPECT_EQ(text(elf::dynamic_tag::needed, 5), "0x5");
    EXPECT_EQ(text(elf::dynamic_tag::flags, 0x18), "BIND_NOW STATIC_TLS");
    EXPECT_EQ(text(elf::dynamic_tag::flags, 0), "0x0");
    EXPECT_EQ(text(elf::dynamic_tag::flags, 0x108), "BIND_NOW 0x100");
    EXPECT_EQ(text(elf::dynamic_tag::flags1, 0x08000001), "NOW PIE");
    EXPECT_EQ(text(elf::dynamic_tag::pltRel, 7), "RELA");
    EXPECT_EQ(text(elf::dynamic_tag::pltRel, 17), "REL");
    EXPECT_EQ(text(elf::dynamic_tag::pltRel, 3), "0x3");
    EXPECT_EQ(text(elf::dynamic_tag::relaSize, 24), "24 bytes");
    EXPECT_EQ(text(elf::dynamic_tag::versionNeedCount, 12), "12");
    EXPECT_EQ(text(elf::dynamic_tag::mipsSymbolCount, 12), "12");
    EXPECT_EQ(elf::dynamicValueText({.tag = elf::dynamic_tag::mipsSymbolCount, .value = 12}, machine::arm),
              "0xc");
}

TEST(Names, Relocations)
{
    EXPECT_EQ(elf::relocationTypeName(7, machine::amd64), "R_X86_64_JUMP_SLOT");
    EXPECT_EQ(elf::relocationTypeName(8, machine::i386), "R_386_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(23, machine::arm), "R_ARM_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(1027, machine::aarch64), "R_AARCH64_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(3, machine::riscV), "R_RISCV_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(22, machine::ppc), "R_PPC_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(22, machine::ppc64), "R_PPC64_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(12, machine::s390), "R_390_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(3, machine::loongArch), "R_LARCH_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(22, machine::sparc), "R_SPARC_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(22, machine::sparc32Plus), "R_SPARC_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(22, machine::sparcV9), "R_SPARC_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(22, machine::m68k), "R_68K_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(27, machine::alpha), "R_ALPHA_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(1, machine::paRisc), "R_PARISC_DIR32");
    EXPECT_EQ(elf::relocationTypeName(165, machine::sh), "R_SH_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(56, machine::arcCompact), "R_ARC_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(56, machine::arcCompact2), "R_ARC_RELATIVE");
    EXPECT_EQ(elf::relocationTypeName(250, machine::amd64), "R_X86_64_GNU_VTINHERIT");
    EXPECT_EQ(elf::relocationTypeName(252, machine::amd64), "RELOC_252");
    EXPECT_EQ(elf::relocationTypeName(1, 9999), "RELOC_1");
    EXPECT_EQ(elf::relocationTypeName(3, machine::mips), "R_MIPS_REL32");
    EXPECT_EQ(elf::relocationTypeName(0x1203, machine::mips), "R_MIPS_REL32/R_MIPS_64/R_MIPS_NONE");
    EXPECT_EQ(elf::relocationTypeName(0x051807, machine::mips), "R_MIPS_GPREL16/R_MIPS_SUB/R_MIPS_HI16");
    EXPECT_EQ(elf::relocationTypeName(0x050007, machine::mips), "R_MIPS_GPREL16/R_MIPS_NONE/R_MIPS_HI16");
}

namespace
{

struct NoteCase
{
    std::string_view owner;
    std::uint32_t type;
    Content content;
    std::string_view name;
    std::string_view text;
    std::uint16_t machine = machine::amd64;
    std::uint16_t fileType = elf::file_type::executable;
};

Writer property(Writer writer, std::uint32_t type, std::uint32_t value)
{
    return writer.u32(type).u32(4).u32(value).u32(0);
}

} // namespace

TEST(Names, Notes)
{
    const Writer writer{Layout{}};
    const std::vector<NoteCase> cases{
        {"GNU", 1, Writer(writer).u32(0).u32(3).u32(2).u32(0), "ABI tag", "Linux 3.2.0"},
        {"GNU", 1, Writer(writer).u32(77).u32(3).u32(2).u32(0), "ABI tag", "unknown system 3.2.0"},
        {"GNU", 1, bytes("\x01\x02"), "ABI tag", "0102"},
        {"GNU", 3, bytes("\xab\x01"), "build ID", "ab01"},
        {"GNU", 3, {}, "build ID", ""},
        {"GNU", 4, bytes(std::string_view("gold 1.16\0\0", 11)), "gold version", "gold 1.16"},
        {"GNU", 99, bytes("1"), "0x63", "31"},
        {"Go", 4, bytes("abc/def"), "Go build ID", "abc/def"},
        {"FDO", 0xcafe1a7e, bytes(R"({"name":"x"})"), "package metadata", R"({"name":"x"})"},
        {"FDO", 0x407c0c0a, bytes("[]"), "dlopen metadata", "[]"},
        {"FDO", 1, bytes("[]"), "0x1", "5b5d"},
        {"Other", 3, bytes("[]"), "0x3", "5b5d"},
        {"GNU", 5, property(writer, 0xc0000002, 3), "properties", "x86 feature: IBT SHSTK"},
        {"GNU", 5, property(property(writer, 0xc0008002, 0), 0xc0010002, 0x13), "properties",
         "x86 ISA needed: 0x0, x86 ISA used: x86-64-baseline x86-64-v2 0x10"},
        {"GNU", 5, property(writer, 0xc0000002, 3), "properties", "x86 feature: IBT SHSTK", machine::i386},
        {"GNU", 5, property(writer, 0xc0000000, 3), "properties", "AArch64 feature: BTI PAC",
         machine::aarch64},
        {"GNU", 5, property(writer, 0xc0000000, 3), "properties", "0xc0000000: 03000000"},
        {"GNU", 5, property(writer, 0xc0000002, 3), "properties", "0xc0000002: 03000000", machine::aarch64},
        {"GNU", 5, Writer(writer).u32(0xc0000002).u32(0), "properties", "0xc0000002: "},
        {"GNU", 5, property(writer, 0xc0000000, 5), "properties",
         "RISC-V feature: CFI_LP_UNLABELED CFI_LP_FUNC_SIG", machine::riscV},
        {"GNU", 5, property(writer, 0xb0008000, 1), "properties", "needed: indirect external access"},
        {"GNU", 5, Writer(writer).u32(1).u32(8).u64(0x100000).u32(2).u32(0), "properties",
         "stack size: 0x100000, no copy on protected"},
        {"GNU", 5, property(writer, 1, 3), "properties", "0x1: 03000000"},
        {"GNU", 5, property(writer, 2, 3), "properties", "0x2: 03000000"},
        {"stapsdt", 3, Content(23), "SystemTap probe", "0000000000000000000000000000000000000000000000"},
        {"stapsdt", 3, Content(26, 1), "SystemTap probe",
         "0101010101010101010101010101010101010101010101010101"},
        {"stapsdt", 3,
         join({Writer(writer).u64(0x10).u64(0x20).u64(0x30), bytes({"libc\0probe\0"
                                                                    "8@%rax\0",
                                                                    18})}),
         "SystemTap probe", "libc:probe at 0x10, base 0x20, semaphore 0x30, arguments: 8@%rax"},
        // The size is wrong, so the bytes are shown.
        {"GNU", 5, Writer(writer).u32(2).u32(9), "properties", "0200000009000000"},
        {"CORE", 1, Content(336), "PRSTATUS", "thread 0, signal 0", machine::amd64, elf::file_type::core},
        {"LINUX", 0x202, Content(5), "X86_XSTATE", "5 bytes", machine::amd64, elf::file_type::core},
        {"GNU", 3, Content(5), "0x3", "5 bytes", machine::amd64, elf::file_type::core},
    };
    for(const NoteCase& expected : cases)
    {
        const elf::Note note{.owner = expected.owner, .type = expected.type, .description = expected.content};
        elf::FileHeader header;
        header.fileClass = elf::Class::Elf64;
        header.machine = expected.machine;
        header.type = expected.fileType;
        EXPECT_EQ(elf::noteTypeName(note, expected.fileType), expected.name);
        EXPECT_EQ(elf::noteText(note, header), expected.text);
    }
}

/// Properties are padded to 4 bytes in a 32-bit file.
TEST(Names, PropertiesOf32Bits)
{
    const Content content = Writer(Layout{elf::Class::Elf32, elf::ByteOrder::Little})
                                .u32(0xc0000002)
                                .u32(4)
                                .u32(1)
                                .u32(0xc0010002)
                                .u32(4)
                                .u32(1);
    elf::FileHeader header;
    header.machine = machine::i386;
    EXPECT_EQ(elf::noteText({.owner = "GNU", .type = 5, .description = content}, header),
              "x86 feature: IBT, x86 ISA used: x86-64-baseline");
}
