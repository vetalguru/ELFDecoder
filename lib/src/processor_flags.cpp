#include <algorithm>
#include <array>
#include <format>

#include "elfnames.h"

namespace elf
{

namespace
{

/// A name for the bits of `mask` if they have a value. A flag is a mask of one bit that is set.
struct FlagRule
{
    std::uint16_t machine;
    std::uint32_t mask;
    std::uint32_t value;
    std::string_view name;
};

constexpr std::uint32_t armVersionMask = 0xff000000;

// The names are those of readelf.
constexpr auto rules = std::to_array<FlagRule>({
    {machine::m68k, 0x07810000, 0x00810000, "cpu32"},
    {machine::m68k, 0x07000000, 0x01000000, "m68000"},
    {machine::m68k, 0x07000000, 0x02000000, "fido_a"},
    {machine::m68k, 0x0f, 0x01, "cf, isa A, nodiv"},
    {machine::m68k, 0x0f, 0x02, "cf, isa A"},
    {machine::m68k, 0x0f, 0x03, "cf, isa A+"},
    {machine::m68k, 0x0f, 0x04, "cf, isa B, nousp"},
    {machine::m68k, 0x0f, 0x05, "cf, isa B"},
    {machine::m68k, 0x0f, 0x06, "cf, isa C"},
    {machine::m68k, 0x0f, 0x07, "cf, isa C, nodiv"},
    {machine::m68k, 0x40, 0x40, "float"},
    {machine::m68k, 0x30, 0x10, "mac"},
    {machine::m68k, 0x30, 0x20, "emac"},
    {machine::m68k, 0x30, 0x30, "emac_b"},

    {machine::mips, 0x1, 0x1, "noreorder"},
    {machine::mips, 0x2, 0x2, "pic"},
    {machine::mips, 0x4, 0x4, "cpic"},
    {machine::mips, 0x8, 0x8, "xgot"},
    {machine::mips, 0x10, 0x10, "ugen_reserved"},
    {machine::mips, 0x20, 0x20, "abi2"},
    {machine::mips, 0x80, 0x80, "odk first"},
    {machine::mips, 0x100, 0x100, "32bitmode"},
    {machine::mips, 0x400, 0x400, "nan2008"},
    {machine::mips, 0x200, 0x200, "fp64"},
    {machine::mips, 0x00ff0000, 0x00810000, "3900"},
    {machine::mips, 0x00ff0000, 0x00820000, "4010"},
    {machine::mips, 0x00ff0000, 0x00830000, "4100"},
    {machine::mips, 0x00ff0000, 0x00840000, "allegrex"},
    {machine::mips, 0x00ff0000, 0x00850000, "4650"},
    {machine::mips, 0x00ff0000, 0x00870000, "4120"},
    {machine::mips, 0x00ff0000, 0x00880000, "4111"},
    {machine::mips, 0x00ff0000, 0x008a0000, "sb1"},
    {machine::mips, 0x00ff0000, 0x008b0000, "octeon"},
    {machine::mips, 0x00ff0000, 0x008c0000, "xlr"},
    {machine::mips, 0x00ff0000, 0x008d0000, "octeon2"},
    {machine::mips, 0x00ff0000, 0x008e0000, "octeon3"},
    {machine::mips, 0x00ff0000, 0x00910000, "5400"},
    {machine::mips, 0x00ff0000, 0x00920000, "5900"},
    {machine::mips, 0x00ff0000, 0x00930000, "interaptiv-mr2"},
    {machine::mips, 0x00ff0000, 0x00980000, "5500"},
    {machine::mips, 0x00ff0000, 0x00990000, "9000"},
    {machine::mips, 0x00ff0000, 0x00a00000, "loongson-2e"},
    {machine::mips, 0x00ff0000, 0x00a10000, "loongson-2f"},
    {machine::mips, 0x00ff0000, 0x00a20000, "gs464"},
    {machine::mips, 0x00ff0000, 0x00a30000, "gs464e"},
    {machine::mips, 0x00ff0000, 0x00a40000, "gs264e"},
    {machine::mips, 0xf000, 0x1000, "o32"},
    {machine::mips, 0xf000, 0x2000, "o64"},
    {machine::mips, 0xf000, 0x3000, "eabi32"},
    {machine::mips, 0xf000, 0x4000, "eabi64"},
    {machine::mips, 0x08000000, 0x08000000, "mdmx"},
    {machine::mips, 0x04000000, 0x04000000, "mips16"},
    {machine::mips, 0x02000000, 0x02000000, "micromips"},
    {machine::mips, 0xf0000000, 0x00000000, "mips1"},
    {machine::mips, 0xf0000000, 0x10000000, "mips2"},
    {machine::mips, 0xf0000000, 0x20000000, "mips3"},
    {machine::mips, 0xf0000000, 0x30000000, "mips4"},
    {machine::mips, 0xf0000000, 0x40000000, "mips5"},
    {machine::mips, 0xf0000000, 0x50000000, "mips32"},
    {machine::mips, 0xf0000000, 0x60000000, "mips64"},
    {machine::mips, 0xf0000000, 0x70000000, "mips32r2"},
    {machine::mips, 0xf0000000, 0x80000000, "mips64r2"},
    {machine::mips, 0xf0000000, 0x90000000, "mips32r6"},
    {machine::mips, 0xf0000000, 0xa0000000, "mips64r6"},

    {machine::paRisc, 0xffff, 0x020b, "PA-RISC 1.0"},
    {machine::paRisc, 0xffff, 0x0210, "PA-RISC 1.1"},
    {machine::paRisc, 0xffff, 0x0214, "PA-RISC 2.0"},
    {machine::paRisc, 0x00010000, 0x00010000, "trapnil"},
    {machine::paRisc, 0x00020000, 0x00020000, "ext"},
    {machine::paRisc, 0x00040000, 0x00040000, "lsb"},
    {machine::paRisc, 0x00080000, 0x00080000, "wide"},
    {machine::paRisc, 0x00100000, 0x00100000, "no kabp"},
    {machine::paRisc, 0x00400000, 0x00400000, "lazyswap"},

    {machine::ppc, 0x80000000, 0x80000000, "emb"},
    {machine::ppc, 0x00010000, 0x00010000, "relocatable"},
    {machine::ppc, 0x00008000, 0x00008000, "relocatable-lib"},
    {machine::ppc64, 0x3, 0x1, "abiv1"},
    {machine::ppc64, 0x3, 0x2, "abiv2"},
    {machine::s390, 0x1, 0x1, "highgprs"},

    {machine::arm, armVersionMask, 0x01000000, "Version1 EABI"},
    {machine::arm, armVersionMask, 0x02000000, "Version2 EABI"},
    {machine::arm, armVersionMask, 0x03000000, "Version3 EABI"},
    {machine::arm, armVersionMask, 0x04000000, "Version4 EABI"},
    {machine::arm, armVersionMask, 0x05000000, "Version5 EABI"},
    {machine::arm, 0x1, 0x1, "relocatable executable"},
    {machine::arm, 0x20, 0x20, "position independent"},
    {machine::arm, 0x00800000, 0x00800000, "BE8"},
    {machine::arm, 0x00400000, 0x00400000, "LE8"},
    // The same bits had another meaning before version 5.
    {machine::arm, armVersionMask | 0x200, 0x05000200, "soft-float ABI"},
    {machine::arm, armVersionMask | 0x400, 0x05000400, "hard-float ABI"},
    {machine::arm, armVersionMask | 0x4, 0x01000004, "sorted symbol tables"},
    {machine::arm, armVersionMask | 0x4, 0x02000004, "sorted symbol tables"},
    {machine::arm, armVersionMask | 0x8, 0x02000008, "dynamic symbols use segment index"},
    {machine::arm, armVersionMask | 0x10, 0x02000010, "mapping symbols precede others"},
    {machine::arm, armVersionMask | 0x4, 0x4, "interworking enabled"},
    {machine::arm, armVersionMask | 0x8, 0x8, "uses APCS/26"},
    {machine::arm, armVersionMask | 0x10, 0x10, "uses APCS/float"},
    {machine::arm, armVersionMask | 0x40, 0x40, "8 bit structure alignment"},
    {machine::arm, armVersionMask | 0x80, 0x80, "uses new ABI"},
    {machine::arm, armVersionMask | 0x100, 0x100, "uses old ABI"},
    {machine::arm, armVersionMask | 0x200, 0x200, "software FP"},
    {machine::arm, armVersionMask | 0x400, 0x400, "VFP"},
    {machine::arm, armVersionMask | 0x800, 0x800, "Maverick FP"},

    {machine::sh, 0x1f, 0x01, "sh1"},
    {machine::sh, 0x1f, 0x02, "sh2"},
    {machine::sh, 0x1f, 0x03, "sh3"},
    {machine::sh, 0x1f, 0x04, "sh-dsp"},
    {machine::sh, 0x1f, 0x05, "sh3-dsp"},
    {machine::sh, 0x1f, 0x06, "sh4al-dsp"},
    {machine::sh, 0x1f, 0x08, "sh3e"},
    {machine::sh, 0x1f, 0x09, "sh4"},
    {machine::sh, 0x1f, 0x0a, "sh5"},
    {machine::sh, 0x1f, 0x0b, "sh2e"},
    {machine::sh, 0x1f, 0x0c, "sh4a"},
    {machine::sh, 0x1f, 0x0d, "sh2a"},
    {machine::sh, 0x1f, 0x10, "sh4-nofpu"},
    {machine::sh, 0x1f, 0x11, "sh4a-nofpu"},
    {machine::sh, 0x1f, 0x12, "sh4-nommu-nofpu"},
    {machine::sh, 0x1f, 0x13, "sh2a-nofpu"},
    {machine::sh, 0x1f, 0x14, "sh3-nommu"},
    {machine::sh, 0x1f, 0x15, "sh2a-nofpu-or-sh4-nommu-nofpu"},
    {machine::sh, 0x1f, 0x16, "sh2a-nofpu-or-sh3-nommu"},
    {machine::sh, 0x1f, 0x17, "sh2a-or-sh4"},
    {machine::sh, 0x1f, 0x18, "sh2a-or-sh3e"},
    {machine::sh, 0x100, 0x100, "pic"},
    {machine::sh, 0x8000, 0x8000, "fdpic"},

    {machine::sparc32Plus, 0x100, 0x100, "v8+"},
    {machine::sparc32Plus, 0x200, 0x200, "ultrasparcI"},
    {machine::sparc32Plus, 0x400, 0x400, "halr1"},
    {machine::sparc32Plus, 0x800, 0x800, "ultrasparcIII"},
    {machine::sparc32Plus, 0x800000, 0x800000, "ledata"},
    {machine::sparcV9, 0x100, 0x100, "v8+"},
    {machine::sparcV9, 0x200, 0x200, "ultrasparcI"},
    {machine::sparcV9, 0x400, 0x400, "halr1"},
    {machine::sparcV9, 0x800, 0x800, "ultrasparcIII"},
    {machine::sparcV9, 0x800000, 0x800000, "ledata"},
    {machine::sparcV9, 0x3, 0x0, "tso"},
    {machine::sparcV9, 0x3, 0x1, "pso"},
    {machine::sparcV9, 0x3, 0x2, "rmo"},

    {machine::avr, 0x7f, 1, "avr:1"},
    {machine::avr, 0x7f, 2, "avr:2"},
    {machine::avr, 0x7f, 3, "avr:3"},
    {machine::avr, 0x7f, 4, "avr:4"},
    {machine::avr, 0x7f, 5, "avr:5"},
    {machine::avr, 0x7f, 6, "avr:6"},
    {machine::avr, 0x7f, 25, "avr:25"},
    {machine::avr, 0x7f, 31, "avr:31"},
    {machine::avr, 0x7f, 35, "avr:35"},
    {machine::avr, 0x7f, 51, "avr:51"},
    {machine::avr, 0x7f, 100, "avr:100"},
    {machine::avr, 0x7f, 101, "avr:101"},
    {machine::avr, 0x7f, 102, "avr:102"},
    {machine::avr, 0x7f, 103, "avr:103"},
    {machine::avr, 0x7f, 104, "avr:104"},
    {machine::avr, 0x7f, 105, "avr:105"},
    {machine::avr, 0x7f, 106, "avr:106"},
    {machine::avr, 0x7f, 107, "avr:107"},
    {machine::avr, 0x80, 0x80, "link-relax"},

    {machine::riscV, 0x1, 0x1, "RVC"},
    {machine::riscV, 0x8, 0x8, "RVE"},
    {machine::riscV, 0x10, 0x10, "TSO"},
    {machine::riscV, 0x6, 0x0, "soft-float ABI"},
    {machine::riscV, 0x6, 0x2, "single-float ABI"},
    {machine::riscV, 0x6, 0x4, "double-float ABI"},
    {machine::riscV, 0x6, 0x6, "quad-float ABI"},

    {machine::loongArch, 0x7, 0x1, "SOFT-FLOAT"},
    {machine::loongArch, 0x7, 0x2, "SINGLE-FLOAT"},
    {machine::loongArch, 0x7, 0x3, "DOUBLE-FLOAT"},
    {machine::loongArch, 0xc0, 0x00, "OBJ-v0"},
    {machine::loongArch, 0xc0, 0x40, "OBJ-v1"},

    {machine::arcCompact, 0xff, 0x2, "ARC600"},
    {machine::arcCompact, 0xff, 0x3, "ARC700"},
    {machine::arcCompact, 0xff, 0x4, "ARC601"},
    {machine::arcCompact, 0xf00, 0x000, "(ABI:legacy)"},
    {machine::arcCompact, 0xf00, 0x200, "(ABI:v2)"},
    {machine::arcCompact, 0xf00, 0x300, "v3 no-legacy-syscalls ABI"},
    {machine::arcCompact, 0xf00, 0x400, "v4 ABI"},
    {machine::arcCompact2, 0xff, 0x5, "ARC EM"},
    {machine::arcCompact2, 0xff, 0x6, "ARC HS"},
    {machine::arcCompact2, 0xf00, 0x000, "(ABI:legacy)"},
    {machine::arcCompact2, 0xf00, 0x200, "(ABI:v2)"},
    {machine::arcCompact2, 0xf00, 0x300, "v3 no-legacy-syscalls ABI"},
    {machine::arcCompact2, 0xf00, 0x400, "v4 ABI"},

    {machine::alpha, 0x1, 0x1, "32-bit addresses"},
    {machine::alpha, 0x2, 0x2, "relaxable"},
});

} // namespace

std::string processorFlags(std::uint32_t flags, std::uint16_t machine)
{
    if(flags == 0)
    {
        return "";
    }
    std::string result;
    const auto add = [&](std::string_view name)
    {
        result += (result.empty() ? "" : ", ") + std::string(name);
    };
    std::uint32_t unknown = flags;
    for(const FlagRule& rule : rules)
    {
        if(rule.machine == machine && (flags & rule.mask) == rule.value)
        {
            add(rule.name);
            unknown &= ~rule.mask;
        }
    }
    if(unknown != 0)
    {
        add(std::format("{:#x}", unknown));
    }
    return result;
}

} // namespace elf
