#include "elfnames.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <span>

#include "relocation_names.h"

namespace elf
{

namespace
{

struct Name
{
    std::uint64_t number;
    std::string_view text;
};

/// A name that a number has only in files for one machine.
struct MachineName
{
    std::uint16_t machine;
    std::uint64_t number;
    std::string_view text;
};

std::string_view findName(std::span<const Name> names, std::uint64_t number)
{
    const auto found = std::ranges::find(names, number, &Name::number);
    return found != names.end() ? found->text : std::string_view();
}

std::string_view findName(std::span<const MachineName> names, std::uint64_t number, std::uint16_t machine)
{
    const auto found = std::ranges::find_if(names,
                                            [&](const MachineName& name)
                                            {
                                                return name.machine == machine && name.number == number;
                                            });
    return found != names.end() ? found->text : std::string_view();
}

std::string nameOrNumber(std::string_view name, std::uint64_t number)
{
    return name.empty() ? std::format("{:#x}", number) : std::string(name);
}

/// Names of the bits that are set, separated by spaces. Bits without a name are shown as one number.
std::string flagNames(std::span<const Name> names, std::uint64_t flags)
{
    std::string result;
    for(const Name& name : names)
    {
        if((flags & name.number) != 0)
        {
            result += (result.empty() ? "" : " ") + std::string(name.text);
            flags &= ~name.number;
        }
    }
    if(flags != 0 || result.empty())
    {
        result += std::format("{}{:#x}", result.empty() ? "" : " ", flags);
    }
    return result;
}

constexpr auto segmentTypes = std::to_array<Name>({
    {0, "NULL"},
    {1, "LOAD"},
    {2, "DYNAMIC"},
    {3, "INTERP"},
    {4, "NOTE"},
    {5, "SHLIB"},
    {6, "PHDR"},
    {7, "TLS"},
    {0x6474e550, "GNU_EH_FRAME"},
    {0x6474e551, "GNU_STACK"},
    {0x6474e552, "GNU_RELRO"},
    {0x6474e553, "GNU_PROPERTY"},
    {0x6474e554, "GNU_SFRAME"},
    {0x65a3dbe5, "OPENBSD_MUTABLE"},
    {0x65a3dbe6, "OPENBSD_RANDOMIZE"},
    {0x65a3dbe7, "OPENBSD_WXNEEDED"},
    {0x65a3dbe8, "OPENBSD_NOBTCFI"},
    {0x65a41be6, "OPENBSD_BOOTDATA"},
});

constexpr auto machineSegmentTypes = std::to_array<MachineName>({
    {machine::arm, 0x70000001, "EXIDX"},
    {machine::aarch64, 0x70000000, "AARCH64_ARCHEXT"},
    {machine::aarch64, 0x70000002, "AARCH64_MEMTAG_MTE"},
    {machine::mips, 0x70000000, "REGINFO"},
    {machine::mips, 0x70000001, "RTPROC"},
    {machine::mips, 0x70000002, "OPTIONS"},
    {machine::mips, 0x70000003, "ABIFLAGS"},
    {machine::paRisc, 0x70000000, "PARISC_ARCHEXT"},
    {machine::paRisc, 0x70000001, "PARISC_UNWIND"},
    {machine::riscV, 0x70000003, "RISCV_ATTRIBUTES"},
});

constexpr auto sectionTypes = std::to_array<Name>({
    {0, "NULL"},
    {1, "PROGBITS"},
    {2, "SYMTAB"},
    {3, "STRTAB"},
    {4, "RELA"},
    {5, "HASH"},
    {6, "DYNAMIC"},
    {7, "NOTE"},
    {8, "NOBITS"},
    {9, "REL"},
    {10, "SHLIB"},
    {11, "DYNSYM"},
    {14, "INIT_ARRAY"},
    {15, "FINI_ARRAY"},
    {16, "PREINIT_ARRAY"},
    {17, "GROUP"},
    {18, "SYMTAB_SHNDX"},
    {19, "RELR"},
    {0x6fff4c00, "LLVM_ODRTAB"},
    {0x6fff4c01, "LLVM_LINKER_OPTIONS"},
    {0x6fff4c03, "LLVM_ADDRSIG"},
    {0x6fff4c04, "LLVM_DEPENDENT_LIBRARIES"},
    {0x6fff4c05, "LLVM_SYMPART"},
    {0x6fff4c0a, "LLVM_BB_ADDR_MAP"},
    {0x6ffffff5, "GNU_ATTRIBUTES"},
    {0x6ffffff6, "GNU_HASH"},
    {0x6ffffff7, "GNU_LIBLIST"},
    {0x6ffffffd, "VERDEF"},
    {0x6ffffffe, "VERNEED"},
    {0x6fffffff, "VERSYM"},
});

constexpr auto machineSectionTypes = std::to_array<MachineName>({
    {machine::arm, 0x70000001, "ARM_EXIDX"},
    {machine::arm, 0x70000002, "ARM_PREEMPTMAP"},
    {machine::arm, 0x70000003, "ARM_ATTRIBUTES"},
    {machine::aarch64, 0x70000003, "AARCH64_ATTRIBUTES"},
    {machine::arcCompact, 0x70000001, "ARC_ATTRIBUTES"},
    {machine::arcCompact2, 0x70000001, "ARC_ATTRIBUTES"},
    {machine::amd64, 0x70000001, "X86_64_UNWIND"},
    {machine::riscV, 0x70000003, "RISCV_ATTRIBUTES"},
    {machine::mips, 0x70000005, "MIPS_DEBUG"},
    {machine::mips, 0x70000006, "MIPS_REGINFO"},
    {machine::mips, 0x7000000d, "MIPS_OPTIONS"},
    {machine::mips, 0x7000001e, "MIPS_DWARF"},
    {machine::mips, 0x7000002a, "MIPS_ABIFLAGS"},
    {machine::mips, 0x7000002b, "MIPS_XHASH"},
    {machine::paRisc, 0x70000000, "PARISC_EXT"},
    {machine::paRisc, 0x70000001, "PARISC_UNWIND"},
    {machine::paRisc, 0x70000002, "PARISC_DOC"},
    {machine::alpha, 0x70000001, "ALPHA_DEBUG"},
    {machine::alpha, 0x70000002, "ALPHA_REGINFO"},
});

constexpr auto dynamicTags = std::to_array<Name>({
    {0, "NULL"},
    {1, "NEEDED"},
    {2, "PLTRELSZ"},
    {3, "PLTGOT"},
    {4, "HASH"},
    {5, "STRTAB"},
    {6, "SYMTAB"},
    {7, "RELA"},
    {8, "RELASZ"},
    {9, "RELAENT"},
    {10, "STRSZ"},
    {11, "SYMENT"},
    {12, "INIT"},
    {13, "FINI"},
    {14, "SONAME"},
    {15, "RPATH"},
    {16, "SYMBOLIC"},
    {17, "REL"},
    {18, "RELSZ"},
    {19, "RELENT"},
    {20, "PLTREL"},
    {21, "DEBUG"},
    {22, "TEXTREL"},
    {23, "JMPREL"},
    {24, "BIND_NOW"},
    {25, "INIT_ARRAY"},
    {26, "FINI_ARRAY"},
    {27, "INIT_ARRAYSZ"},
    {28, "FINI_ARRAYSZ"},
    {29, "RUNPATH"},
    {30, "FLAGS"},
    {32, "PREINIT_ARRAY"},
    {33, "PREINIT_ARRAYSZ"},
    {34, "SYMTAB_SHNDX"},
    {35, "RELRSZ"},
    {36, "RELR"},
    {37, "RELRENT"},
    {39, "SYMTABSZ"},
    {0x6ffffdf5, "GNU_PRELINKED"},
    {0x6ffffdf6, "GNU_CONFLICTSZ"},
    {0x6ffffdf7, "GNU_LIBLISTSZ"},
    {0x6ffffdf8, "CHECKSUM"},
    {0x6ffffdf9, "PLTPADSZ"},
    {0x6ffffdfa, "MOVEENT"},
    {0x6ffffdfb, "MOVESZ"},
    {0x6ffffdfc, "FEATURE"},
    {0x6ffffdfd, "POSFLAG_1"},
    {0x6ffffdfe, "SYMINSZ"},
    {0x6ffffdff, "SYMINENT"},
    {0x6ffffef5, "GNU_HASH"},
    {0x6ffffef6, "TLSDESC_PLT"},
    {0x6ffffef7, "TLSDESC_GOT"},
    {0x6ffffef8, "GNU_CONFLICT"},
    {0x6ffffef9, "GNU_LIBLIST"},
    {0x6ffffefa, "CONFIG"},
    {0x6ffffefb, "DEPAUDIT"},
    {0x6ffffefc, "AUDIT"},
    {0x6ffffefd, "PLTPAD"},
    {0x6ffffefe, "MOVETAB"},
    {0x6ffffeff, "SYMINFO"},
    {0x6ffffff0, "VERSYM"},
    {0x6ffffff9, "RELACOUNT"},
    {0x6ffffffa, "RELCOUNT"},
    {0x6ffffffb, "FLAGS_1"},
    {0x6ffffffc, "VERDEF"},
    {0x6ffffffd, "VERDEFNUM"},
    {0x6ffffffe, "VERNEED"},
    {0x6fffffff, "VERNEEDNUM"},
    {0x7ffffffd, "AUXILIARY"},
    {0x7ffffffe, "USED"},
    {0x7fffffff, "FILTER"},
});

constexpr auto machineDynamicTags = std::to_array<MachineName>({
    {machine::amd64, 0x70000000, "X86_64_PLT"},
    {machine::amd64, 0x70000001, "X86_64_PLTSZ"},
    {machine::amd64, 0x70000003, "X86_64_PLTENT"},
    {machine::aarch64, 0x70000001, "AARCH64_BTI_PLT"},
    {machine::aarch64, 0x70000003, "AARCH64_PAC_PLT"},
    {machine::aarch64, 0x70000005, "AARCH64_VARIANT_PCS"},
    {machine::riscV, 0x70000001, "RISCV_VARIANT_CC"},
    {machine::ppc, 0x70000000, "PPC_GOT"},
    {machine::ppc, 0x70000001, "PPC_OPT"},
    {machine::ppc64, 0x70000000, "PPC64_GLINK"},
    {machine::ppc64, 0x70000001, "PPC64_OPD"},
    {machine::ppc64, 0x70000002, "PPC64_OPDSZ"},
    {machine::ppc64, 0x70000003, "PPC64_OPT"},
    {machine::sparc, 0x70000001, "SPARC_REGISTER"},
    {machine::sparcV9, 0x70000001, "SPARC_REGISTER"},
    {machine::alpha, 0x70000000, "ALPHA_PLTRO"},
    {machine::mips, 0x70000001, "MIPS_RLD_VERSION"},
    {machine::mips, 0x70000002, "MIPS_TIME_STAMP"},
    {machine::mips, 0x70000003, "MIPS_ICHECKSUM"},
    {machine::mips, 0x70000004, "MIPS_IVERSION"},
    {machine::mips, 0x70000005, "MIPS_FLAGS"},
    {machine::mips, 0x70000006, "MIPS_BASE_ADDRESS"},
    {machine::mips, 0x7000000a, "MIPS_LOCAL_GOTNO"},
    {machine::mips, 0x70000011, "MIPS_SYMTABNO"},
    {machine::mips, 0x70000012, "MIPS_UNREFEXTNO"},
    {machine::mips, 0x70000013, "MIPS_GOTSYM"},
    {machine::mips, 0x70000014, "MIPS_HIPAGENO"},
    {machine::mips, 0x70000016, "MIPS_RLD_MAP"},
    {machine::mips, 0x70000029, "MIPS_OPTIONS"},
    {machine::mips, 0x70000030, "MIPS_GP_VALUE"},
    {machine::mips, 0x70000032, "MIPS_PLTGOT"},
    {machine::mips, 0x70000034, "MIPS_RWPLT"},
    {machine::mips, 0x70000035, "MIPS_RLD_MAP_REL"},
    {machine::mips, 0x70000036, "MIPS_XHASH"},
});

constexpr auto dynamicFlags = std::to_array<Name>({
    {0x1, "ORIGIN"},
    {0x2, "SYMBOLIC"},
    {0x4, "TEXTREL"},
    {0x8, "BIND_NOW"},
    {0x10, "STATIC_TLS"},
});

constexpr auto dynamicFlags1 = std::to_array<Name>({
    {0x1, "NOW"},
    {0x2, "GLOBAL"},
    {0x4, "GROUP"},
    {0x8, "NODELETE"},
    {0x10, "LOADFLTR"},
    {0x20, "INITFIRST"},
    {0x40, "NOOPEN"},
    {0x80, "ORIGIN"},
    {0x100, "DIRECT"},
    {0x200, "TRANS"},
    {0x400, "INTERPOSE"},
    {0x800, "NODEFLIB"},
    {0x1000, "NODUMP"},
    {0x2000, "CONFALT"},
    {0x4000, "ENDFILTEE"},
    {0x8000, "DISPRELDNE"},
    {0x10000, "DISPRELPND"},
    {0x20000, "NODIRECT"},
    {0x40000, "IGNMULDEF"},
    {0x80000, "NOKSYMS"},
    {0x100000, "NOHDR"},
    {0x200000, "EDITED"},
    {0x400000, "NORELOC"},
    {0x800000, "SYMINTPOSE"},
    {0x1000000, "GLOBAUDIT"},
    {0x2000000, "SINGLETON"},
    {0x4000000, "STUB"},
    {flags1Pie, "PIE"},
    {0x10000000, "KMOD"},
    {0x20000000, "WEAKFILTER"},
    {0x40000000, "NOCOMMON"},
});

/// How the value of an entry of the dynamic section is meant.
bool isSize(std::uint64_t tag)
{
    static constexpr std::array sizes{
        dynamic_tag::pltRelSize, dynamic_tag::relaSize, dynamic_tag::stringTableSize,
        dynamic_tag::relSize,    dynamic_tag::relrSize, dynamic_tag::symbolTableSize,
        std::uint64_t{9},  // RELAENT
        std::uint64_t{11}, // SYMENT
        std::uint64_t{19}, // RELENT
        std::uint64_t{27}, // INIT_ARRAYSZ
        std::uint64_t{28}, // FINI_ARRAYSZ
        std::uint64_t{33}, // PREINIT_ARRAYSZ
        std::uint64_t{37}, // RELRENT
    };
    return std::ranges::find(sizes, tag) != sizes.end();
}

bool isCount(std::uint64_t tag, std::uint16_t machine)
{
    static constexpr std::array mipsCounts{
        dynamic_tag::mipsSymbolCount, std::uint64_t{0x70000001}, // RLD_VERSION
        std::uint64_t{0x7000000a},                               // LOCAL_GOTNO
        std::uint64_t{0x70000012},                               // UNREFEXTNO
        std::uint64_t{0x70000014},                               // HIPAGENO
    };
    if(machine == machine::mips && std::ranges::find(mipsCounts, tag) != mipsCounts.end())
    {
        return true;
    }
    static constexpr std::array counts{
        dynamic_tag::versionDefinitionCount, dynamic_tag::versionNeedCount,
        std::uint64_t{0x6ffffff9}, // RELACOUNT
        std::uint64_t{0x6ffffffa}, // RELCOUNT
    };
    return std::ranges::find(counts, tag) != counts.end();
}

} // namespace

std::string osAbiName(std::uint8_t osAbi)
{
    static constexpr auto names = std::to_array<Name>({
        {0, "System V"},
        {1, "HP-UX"},
        {2, "NetBSD"},
        {3, "GNU/Linux"},
        {6, "Solaris"},
        {7, "AIX"},
        {8, "IRIX"},
        {9, "FreeBSD"},
        {10, "Tru64 UNIX"},
        {11, "Novell Modesto"},
        {12, "OpenBSD"},
        {13, "OpenVMS"},
        {14, "NonStop Kernel"},
        {15, "AROS"},
        {16, "FenixOS"},
        {17, "CloudABI"},
        {18, "OpenVOS"},
        {97, "ARM"},
        {255, "standalone"},
    });
    return nameOrNumber(findName(names, osAbi), osAbi);
}

std::string fileTypeName(std::uint16_t type)
{
    static constexpr auto names = std::to_array<Name>({
        {0, "NONE (no type)"},
        {file_type::relocatable, "REL (relocatable file)"},
        {file_type::executable, "EXEC (executable)"},
        {file_type::sharedObject, "DYN (shared object)"},
        {file_type::core, "CORE (core dump)"},
    });
    return nameOrNumber(findName(names, type), type);
}

std::string machineName(std::uint16_t machine)
{
    static constexpr auto names = std::to_array<Name>({
        {0, "none"},
        {machine::sparc, "SPARC"},
        {machine::i386, "Intel 80386"},
        {machine::m68k, "Motorola 68000"},
        {machine::mips, "MIPS"},
        {machine::paRisc, "HP PA-RISC"},
        {machine::sparc32Plus, "SPARC 32+"},
        {machine::ppc, "PowerPC"},
        {machine::ppc64, "PowerPC64"},
        {machine::s390, "IBM S/390"},
        {machine::arm, "ARM"},
        {machine::sh, "Hitachi SH"},
        {machine::sparcV9, "SPARC V9"},
        {45, "ARC"},
        {50, "Intel IA-64"},
        {machine::amd64, "AMD x86-64"},
        {75, "VAX"},
        {76, "CRIS"},
        {83, "AVR"},
        {87, "V850"},
        {92, "OpenRISC"},
        {machine::arcCompact, "ARCompact"},
        {94, "Xtensa"},
        {105, "MSP430"},
        {106, "Blackfin"},
        {113, "Nios II"},
        {164, "Hexagon"},
        {machine::aarch64, "AArch64"},
        {189, "MicroBlaze"},
        {190, "NVIDIA CUDA"},
        {machine::arcCompact2, "ARCv2"},
        {224, "AMD GPU"},
        {machine::riscV, "RISC-V"},
        {247, "Linux BPF"},
        {252, "C-SKY"},
        {machine::loongArch, "LoongArch"},
        {machine::alpha, "Alpha"},
    });
    return nameOrNumber(findName(names, machine), machine);
}

std::string segmentTypeName(std::uint32_t type, std::uint16_t machine)
{
    const std::string_view name = findName(machineSegmentTypes, type, machine);
    return nameOrNumber(name.empty() ? findName(segmentTypes, type) : name, type);
}

std::string segmentFlags(std::uint32_t flags)
{
    std::string result;
    result += (flags & 4U) != 0 ? 'R' : '-';
    result += (flags & 2U) != 0 ? 'W' : '-';
    result += (flags & 1U) != 0 ? 'X' : '-';
    return result;
}

std::string sectionTypeName(std::uint32_t type, std::uint16_t machine)
{
    const std::string_view name = findName(machineSectionTypes, type, machine);
    return nameOrNumber(name.empty() ? findName(sectionTypes, type) : name, type);
}

std::string sectionFlags(std::uint64_t flags)
{
    static constexpr auto letters = std::to_array<Name>({
        {0x1, "W"},
        {0x2, "A"},
        {0x4, "X"},
        {0x10, "M"},
        {0x20, "S"},
        {0x40, "I"},
        {0x80, "L"},
        {0x100, "O"},
        {0x200, "G"},
        {0x400, "T"},
        {section_flag::compressed, "C"},
        {0x80000000, "E"},
    });
    constexpr std::uint64_t osBits = 0x0ff00000;
    constexpr std::uint64_t processorBits = 0x70000000;
    std::string result;
    for(const Name& letter : letters)
    {
        if((flags & letter.number) != 0)
        {
            result += letter.text;
            flags &= ~letter.number;
        }
    }
    result += (flags & osBits) != 0 ? "o" : "";
    result += (flags & processorBits) != 0 ? "p" : "";
    result += (flags & ~(osBits | processorBits)) != 0 ? "x" : "";
    return result;
}

std::string compressionName(std::uint32_t type)
{
    static constexpr auto names = std::to_array<Name>({{1, "ZLIB"}, {2, "ZSTD"}});
    return nameOrNumber(findName(names, type), type);
}

std::string symbolTypeName(std::uint8_t type, std::uint16_t machine)
{
    static constexpr auto names = std::to_array<Name>({
        {0, "NOTYPE"},
        {1, "OBJECT"},
        {2, "FUNC"},
        {3, "SECTION"},
        {4, "FILE"},
        {5, "COMMON"},
        {6, "TLS"},
        {10, "IFUNC"},
    });
    static constexpr auto machineNames = std::to_array<MachineName>({
        {machine::sparcV9, 13, "REGISTER"},
        {machine::paRisc, 13, "PARISC_MILLI"},
    });
    const std::string_view name = findName(machineNames, type, machine);
    return nameOrNumber(name.empty() ? findName(names, type) : name, type);
}

std::string symbolBindingName(std::uint8_t binding)
{
    static constexpr auto names =
        std::to_array<Name>({{0, "LOCAL"}, {1, "GLOBAL"}, {2, "WEAK"}, {10, "UNIQUE"}});
    return nameOrNumber(findName(names, binding), binding);
}

std::string symbolVisibilityName(std::uint8_t visibility)
{
    static constexpr auto names = std::to_array<Name>({
        {0, "DEFAULT"},
        {1, "INTERNAL"},
        {2, "HIDDEN"},
        {3, "PROTECTED"},
        {4, "EXPORTED"},
        {5, "SINGLETON"},
        {6, "ELIMINATE"},
    });
    return nameOrNumber(findName(names, visibility), visibility);
}

std::string symbolSectionName(const Symbol& symbol)
{
    if(!symbol.special)
    {
        return symbol.section == section_index::undefined ? "UND" : std::to_string(symbol.section);
    }
    static constexpr auto names =
        std::to_array<Name>({{section_index::absolute, "ABS"}, {section_index::common, "COM"}});
    return nameOrNumber(findName(names, symbol.section), symbol.section);
}

std::string dynamicTagName(std::uint64_t tag, std::uint16_t machine)
{
    const std::string_view name = findName(machineDynamicTags, tag, machine);
    return nameOrNumber(name.empty() ? findName(dynamicTags, tag) : name, tag);
}

std::string dynamicValueText(const DynamicEntry& entry, std::uint16_t machine)
{
    if(entry.text)
    {
        return std::string(*entry.text);
    }
    if(entry.tag == dynamic_tag::flags)
    {
        return flagNames(dynamicFlags, entry.value);
    }
    if(entry.tag == dynamic_tag::flags1)
    {
        return flagNames(dynamicFlags1, entry.value);
    }
    if(entry.tag == dynamic_tag::pltRel &&
       (entry.value == dynamic_tag::rel || entry.value == dynamic_tag::rela))
    {
        return dynamicTagName(entry.value, machine);
    }
    if(isSize(entry.tag))
    {
        return std::format("{} bytes", entry.value);
    }
    return isCount(entry.tag, machine) ? std::to_string(entry.value) : std::format("{:#x}", entry.value);
}

std::string relocationTypeName(std::uint32_t type, std::uint16_t machine)
{
    const auto name = [machine](std::uint32_t number)
    {
        const std::string_view known = findRelocationName(number, machine);
        return known.empty() ? std::format("RELOC_{}", number) : std::string(known);
    };
    if(machine != machine::mips)
    {
        return name(type);
    }
    // The three steps from the lowest byte up. The highest byte is a special symbol, which nothing uses.
    std::string result = name(type & 0xffU);
    const std::uint32_t second = type >> 8U & 0xffU;
    const std::uint32_t third = type >> 16U & 0xffU;
    if(second != 0 || third != 0)
    {
        result += "/" + name(second) + "/" + name(third);
    }
    return result;
}

} // namespace elf
