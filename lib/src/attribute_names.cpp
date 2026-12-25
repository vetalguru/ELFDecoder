#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <span>

#include "attributes.h"
#include "elfnames.h"

namespace elf
{

namespace
{

/// Who defines the meaning of a tag.
enum class Owner : std::uint8_t
{
    Arm,
    RiscV,
    GnuPower,
    GnuMips,
    GnuS390,
    GnuM68k,
    GnuSparc,
    Arc,
    C6000,
    Arm64Features,
    Arm64Pointers,
    Msp430,
    MipsFlags,
    MipsRegisters,
};

struct TagName
{
    Owner owner;
    std::uint64_t tag;
    std::string_view name;
    /// What the numbers from 0 on mean, separated by "|". Or a prefix for all of them after a "=".
    std::string_view values;
};

// The names are those of readelf.
constexpr auto tagNames = std::to_array<TagName>({
    {Owner::Arm, 4, "Tag_CPU_raw_name", ""},
    {Owner::Arm, 5, "Tag_CPU_name", ""},
    {Owner::Arm, 6, "Tag_CPU_arch",
     "Pre-v4|v4|v4T|v5T|v5TE|v5TEJ|v6|v6KZ|v6T2|v6K|v7|v6-M|v6S-M|v7E-M|v8|v8-R|v8-M.baseline|v8-M.mainline|"
     "v8.1-A|v8.2-A|v8.3-A|v8.1-M.mainline|v9"},
    {Owner::Arm, 7, "Tag_CPU_arch_profile", ""},
    {Owner::Arm, 8, "Tag_ARM_ISA_use", "No|Yes"},
    {Owner::Arm, 9, "Tag_THUMB_ISA_use", "No|Thumb-1|Thumb-2|Yes"},
    {Owner::Arm, 10, "Tag_FP_arch",
     "No|VFPv1|VFPv2|VFPv3|VFPv3-D16|VFPv4|VFPv4-D16|FP for ARMv8|FPv5/FP-D16 for ARMv8"},
    {Owner::Arm, 11, "Tag_WMMX_arch", "No|WMMXv1|WMMXv2"},
    {Owner::Arm, 12, "Tag_Advanced_SIMD_arch",
     "No|NEONv1|NEONv1 with Fused-MAC|NEON for ARMv8|NEON for ARMv8.1"},
    {Owner::Arm, 13, "Tag_PCS_config",
     "None|Bare platform|Linux application|Linux DSO|PalmOS 2004|PalmOS (reserved)|SymbianOS 2004|SymbianOS "
     "(reserved)"},
    {Owner::Arm, 14, "Tag_ABI_PCS_R9_use", "V6|SB|TLS|Unused"},
    {Owner::Arm, 15, "Tag_ABI_PCS_RW_data", "Absolute|PC-relative|SB-relative|None"},
    {Owner::Arm, 16, "Tag_ABI_PCS_RO_data", "Absolute|PC-relative|None"},
    {Owner::Arm, 17, "Tag_ABI_PCS_GOT_use", "None|direct|GOT-indirect"},
    {Owner::Arm, 18, "Tag_ABI_PCS_wchar_t", "None||2||4"},
    {Owner::Arm, 19, "Tag_ABI_FP_rounding", "Unused|Needed"},
    {Owner::Arm, 20, "Tag_ABI_FP_denormal", "Unused|Needed|Sign only"},
    {Owner::Arm, 21, "Tag_ABI_FP_exceptions", "Unused|Needed"},
    {Owner::Arm, 22, "Tag_ABI_FP_user_exceptions", "Unused|Needed"},
    {Owner::Arm, 23, "Tag_ABI_FP_number_model", "Unused|Finite|RTABI|IEEE 754"},
    {Owner::Arm, 24, "Tag_ABI_align_needed",
     "None|8-byte|4-byte||8-byte and up to 16-byte extended|8-byte and up to 32-byte extended|8-byte and up "
     "to 64-byte extended|8-byte and up to 128-byte extended|8-byte and up to 256-byte extended|8-byte and "
     "up to 512-byte extended|8-byte and up to 1024-byte extended|8-byte and up to 2048-byte extended|8-byte "
     "and up to 4096-byte extended"},
    {Owner::Arm, 25, "Tag_ABI_align_preserved",
     "None|8-byte, except leaf SP|8-byte||8-byte and up to 16-byte extended|8-byte and up to 32-byte "
     "extended|8-byte and up to 64-byte extended|8-byte and up to 128-byte extended|8-byte and up to "
     "256-byte extended|8-byte and up to 512-byte extended|8-byte and up to 1024-byte extended|8-byte and up "
     "to 2048-byte extended|8-byte and up to 4096-byte extended"},
    {Owner::Arm, 26, "Tag_ABI_enum_size", "Unused|small|int|forced to int"},
    {Owner::Arm, 27, "Tag_ABI_HardFP_use", "As Tag_FP_arch|SP only|Reserved|Deprecated"},
    {Owner::Arm, 28, "Tag_ABI_VFP_args", "AAPCS|VFP registers|custom|compatible"},
    {Owner::Arm, 29, "Tag_ABI_WMMX_args", "AAPCS|WMMX registers|custom"},
    {Owner::Arm, 30, "Tag_ABI_optimization_goals",
     "None|Prefer Speed|Aggressive Speed|Prefer Size|Aggressive Size|Prefer Debug|Aggressive Debug"},
    {Owner::Arm, 31, "Tag_ABI_FP_optimization_goals",
     "None|Prefer Speed|Aggressive Speed|Prefer Size|Aggressive Size|Prefer Accuracy|Aggressive Accuracy"},
    {Owner::Arm, 32, "Tag_compatibility", ""},
    {Owner::Arm, 34, "Tag_CPU_unaligned_access", "None|v6"},
    {Owner::Arm, 36, "Tag_FP_HP_extension", "Not Allowed|Allowed"},
    {Owner::Arm, 38, "Tag_ABI_FP_16bit_format", "None|IEEE 754|Alternative Format"},
    {Owner::Arm, 42, "Tag_MPextension_use", "Not Allowed|Allowed"},
    {Owner::Arm, 44, "Tag_DIV_use",
     "Allowed in Thumb-ISA, v7-R or v7-M|Not allowed|Allowed in v7-A with integer division extension"},
    {Owner::Arm, 46, "Tag_DSP_extension", "Follow architecture|Allowed"},
    {Owner::Arm, 48, "Tag_MVE_arch", "No MVE|MVE Integer only|MVE Integer and FP"},
    {Owner::Arm, 50, "Tag_PAC_extension",
     "No PAC/AUT instructions|PAC/AUT instructions permitted in the NOP space|PAC/AUT instructions permitted "
     "in the NOP and in the non-NOP space"},
    {Owner::Arm, 52, "Tag_BTI_extension",
     "BTI instructions not permitted|BTI instructions permitted in the NOP space|BTI instructions permitted "
     "in the NOP and in the non-NOP space"},
    {Owner::Arm, 64, "Tag_nodefaults", ""},
    {Owner::Arm, 65, "Tag_also_compatible_with", ""},
    {Owner::Arm, 66, "Tag_T2EE_use", "Not Allowed|Allowed"},
    {Owner::Arm, 67, "Tag_conformance", ""},
    {Owner::Arm, 68, "Tag_Virtualization_use",
     "Not Allowed|TrustZone|Virtualization Extensions|TrustZone and Virtualization Extensions"},
    {Owner::Arm, 70, "Tag_MPextension_use_legacy", "Not Allowed|Allowed"},
    {Owner::Arm, 74, "Tag_BTI_use",
     "Compiled without branch target enforcement|Compiled with branch target enforcement"},
    {Owner::Arm, 76, "Tag_PACRET_use",
     "Compiled without return address signing and authentication|Compiled with return address signing and "
     "authentication"},
    {Owner::RiscV, 4, "Tag_RISCV_stack_align", ""},
    {Owner::RiscV, 5, "Tag_RISCV_arch", ""},
    {Owner::RiscV, 6, "Tag_RISCV_unaligned_access", "No unaligned access|Unaligned access"},
    {Owner::RiscV, 8, "Tag_RISCV_priv_spec", ""},
    {Owner::RiscV, 10, "Tag_RISCV_priv_spec_minor", ""},
    {Owner::RiscV, 12, "Tag_RISCV_priv_spec_revision", ""},
    {Owner::RiscV, 14, "Tag_RISCV_atomic_abi", "UNKNOWN|A6C|A6S|A7"},
    {Owner::RiscV, 16, "Tag_RISCV_x3_reg_usage", "UNKNOWN|GP|SCS|TMP"},
    {Owner::GnuPower, 4, "Tag_GNU_Power_ABI_FP",
     "unspecified hard/soft float, unspecified long double|hard float, unspecified long double|soft float, "
     "unspecified long double|single-precision hard float, unspecified long double|unspecified hard/soft "
     "float, 128-bit IBM long double|hard float, 128-bit IBM long double|soft float, 128-bit IBM long "
     "double|single-precision hard float, 128-bit IBM long double|unspecified hard/soft float, 64-bit long "
     "double|hard float, 64-bit long double|soft float, 64-bit long double|single-precision hard float, "
     "64-bit long double|unspecified hard/soft float, 128-bit IEEE long double|hard float, 128-bit IEEE long "
     "double|soft float, 128-bit IEEE long double|single-precision hard float, 128-bit IEEE long double"},
    {Owner::GnuPower, 8, "Tag_GNU_Power_ABI_Vector", "unspecified|generic|AltiVec|SPE"},
    {Owner::GnuPower, 12, "Tag_GNU_Power_ABI_Struct_Return", "unspecified|r3/r4|memory"},
    {Owner::GnuMips, 4, "Tag_GNU_MIPS_ABI_FP",
     "Hard or soft float|Hard float (double precision)|Hard float (single precision)|Soft float|Hard float "
     "(MIPS32r2 64-bit FPU 12 callee-saved)|Hard float (32-bit CPU, Any FPU)|Hard float (32-bit CPU, 64-bit "
     "FPU)|Hard float compat (32-bit CPU, 64-bit FPU)|NaN 2008 compatibility"},
    {Owner::GnuMips, 8, "Tag_GNU_MIPS_ABI_MSA", "Any MSA or not|128-bit MSA"},
    {Owner::GnuS390, 8, "Tag_GNU_S390_ABI_Vector", "any|software|hardware"},
    {Owner::GnuM68k, 4, "Tag_GNU_M68K_ABI_FP", "unspecified hard/soft float|hard float|soft float"},
    {Owner::GnuSparc, 4, "Tag_GNU_Sparc_HWCAPS", ""},
    {Owner::GnuSparc, 8, "Tag_GNU_Sparc_HWCAPS2", ""},
    {Owner::Arc, 4, "Tag_ARC_PCS_config",
     "Absent/Non standard|Bare metal/mwdt|Bare metal/newlib|Linux/uclibc|Linux/glibc"},
    {Owner::Arc, 5, "Tag_ARC_CPU_base", "Absent|ARC6xx|ARC7xx|ARCEM|ARCHS"},
    {Owner::Arc, 6, "Tag_ARC_CPU_variation",
     "Absent|Core1|Core2|Core3|Core4|Core5|Core6|Core7|Core8|Core9|Core10|Core11|Core12|Core13|Core14|"
     "Core15"},
    {Owner::Arc, 7, "Tag_ARC_CPU_name", ""},
    {Owner::Arc, 8, "Tag_ARC_ABI_rf16", "no|yes"},
    {Owner::Arc, 9, "Tag_ARC_ABI_osver", "=v"},
    {Owner::Arc, 10, "Tag_ARC_ABI_sda", "Absent|MWDT|GNU"},
    {Owner::Arc, 11, "Tag_ARC_ABI_pic", "Absent|MWDT|GNU"},
    {Owner::Arc, 12, "Tag_ARC_ABI_tls", "none|r25"},
    {Owner::Arc, 13, "Tag_ARC_ABI_enumsize", "default|smallest"},
    {Owner::Arc, 14, "Tag_ARC_ABI_exceptions", "default|OPTFP"},
    {Owner::Arc, 15, "Tag_ARC_ABI_double_size", ""},
    {Owner::Arc, 16, "Tag_ARC_ISA_config", ""},
    {Owner::Arc, 17, "Tag_ARC_ISA_apex", ""},
    {Owner::Arc, 18, "Tag_ARC_ISA_mpy_option", ""},
    {Owner::Arc, 20, "Tag_ARC_ATR_version", ""},
    {Owner::C6000, 4, "Tag_ISA", "None|C62x||C67x|C67x+||C64x|C64x+|C674x"},
    {Owner::C6000, 6, "Tag_ABI_wchar_t", "Not used|2 bytes|4 bytes"},
    {Owner::C6000, 8, "Tag_ABI_stack_align_needed", "8-byte|16-byte"},
    {Owner::C6000, 10, "Tag_ABI_stack_align_preserved", "8-byte|16-byte"},
    {Owner::C6000, 12, "Tag_ABI_DSBT", "DSBT addressing not used|DSBT addressing used"},
    {Owner::C6000, 14, "Tag_ABI_PID",
     "Data addressing position-dependent|Data addressing position-independent, GOT near DP|Data addressing "
     "position-independent, GOT far from DP"},
    {Owner::C6000, 16, "Tag_ABI_PIC",
     "Code addressing position-dependent|Code addressing position-independent"},
    {Owner::C6000, 18, "Tag_ABI_array_object_alignment", "8-byte|4-byte|16-byte"},
    {Owner::C6000, 20, "Tag_ABI_array_object_align_expected", "8-byte|4-byte|16-byte"},
    {Owner::C6000, 32, "Tag_ABI_compatibility", ""},
    {Owner::C6000, 67, "Tag_ABI_conformance", ""},
    {Owner::Arm64Features, 0, "Tag_Feature_BTI", "no|yes"},
    {Owner::Arm64Features, 1, "Tag_Feature_PAC", "no|yes"},
    {Owner::Arm64Features, 2, "Tag_Feature_GCS", "no|yes"},
    {Owner::Arm64Pointers, 1, "Tag_PAuth_Platform", ""},
    {Owner::Arm64Pointers, 2, "Tag_PAuth_Schema", ""},
    {Owner::Msp430, 4, "Tag_ISA", "None|MSP430|MSP430X"},
    {Owner::Msp430, 6, "Tag_Code_Model", "None|Small|Large"},
    {Owner::Msp430, 8, "Tag_Data_Model", "None|Small|Large|Restricted Large"},
    // Not tags, but fields of tables that MIPS has for the same purpose. They are numbered from 0.
    {Owner::MipsFlags, 0, "Version", ""},
    {Owner::MipsFlags, 1, "ISA level", ""},
    {Owner::MipsFlags, 2, "ISA revision", ""},
    {Owner::MipsFlags, 3, "GPR size", "0|32|64|128"},
    {Owner::MipsFlags, 4, "CPR1 size", "0|32|64|128"},
    {Owner::MipsFlags, 5, "CPR2 size", "0|32|64|128"},
    {Owner::MipsFlags, 6, "FP ABI",
     "Hard or soft float|Hard float (double precision)|Hard float (single precision)|Soft float|Hard float "
     "(MIPS32r2 64-bit FPU 12 callee-saved)|Hard float (32-bit CPU, Any FPU)|Hard float (32-bit CPU, 64-bit "
     "FPU)|Hard float compat (32-bit CPU, 64-bit FPU)|NaN 2008 compatibility"},
    {Owner::MipsFlags, 7, "ISA extension",
     "None|RMI XLR|Cavium Networks Octeon2|Cavium Networks OcteonP||Cavium Networks Octeon|Toshiba "
     "R5900|MIPS R4650|LSI R4010|NEC VR4100|Toshiba R3900|MIPS R10000|Broadcom SB-1|NEC VR4111/VR4181|NEC "
     "VR4120|NEC VR5400|NEC VR5500|ST Microelectronics Loongson 2E|ST Microelectronics Loongson 2F|Cavium "
     "Networks Octeon3|Imagination interAptiv MR2"},
    {Owner::MipsFlags, 8, "ASEs",
     "DSP|DSP R2|EVA|MCU|MDMX|MIPS-3D|MT|SmartMIPS|VZ|MSA|MIPS16|microMIPS|XPA|DSP "
     "R3|MIPS16e2|CRC||GINV|Loongson MMI|Loongson CAM|Loongson EXT|Loongson EXT2"},
    {Owner::MipsFlags, 9, "Flags 1", ""},
    {Owner::MipsFlags, 10, "Flags 2", ""},
    {Owner::MipsRegisters, 0, "General registers", ""},
    {Owner::MipsRegisters, 1, "Coprocessor 0 registers", ""},
    {Owner::MipsRegisters, 2, "Coprocessor 1 registers", ""},
    {Owner::MipsRegisters, 3, "Coprocessor 2 registers", ""},
    {Owner::MipsRegisters, 4, "Coprocessor 3 registers", ""},
    {Owner::MipsRegisters, 5, "gp value", ""},
});

struct OwnerRule
{
    std::string_view vendor;
    std::uint16_t machine;
    Owner owner;
};

constexpr auto ownerRules = std::to_array<OwnerRule>({
    {"aeabi", machine::arm, Owner::Arm},
    {"riscv", machine::riscV, Owner::RiscV},
    {"ARC", machine::arcCompact, Owner::Arc},
    {"ARC", machine::arcCompact2, Owner::Arc},
    {"aeabi_feature_and_bits", machine::aarch64, Owner::Arm64Features},
    {"aeabi_pauthabi", machine::aarch64, Owner::Arm64Pointers},
    {"c6xabi", machine::tiC6000, Owner::C6000},
    {"mspabi", machine::msp430, Owner::Msp430},
    {"gnu", machine::ppc, Owner::GnuPower},
    {"gnu", machine::ppc64, Owner::GnuPower},
    {"gnu", machine::mips, Owner::GnuMips},
    {"gnu", machine::s390, Owner::GnuS390},
    {"gnu", machine::m68k, Owner::GnuM68k},
    {"gnu", machine::sparc, Owner::GnuSparc},
    {"gnu", machine::sparc32Plus, Owner::GnuSparc},
    {"gnu", machine::sparcV9, Owner::GnuSparc},
    {mips_vendor::abiFlags, machine::mips, Owner::MipsFlags},
    {mips_vendor::registers, machine::mips, Owner::MipsRegisters},
});

/// The part with a number of a text that is separated by "|". Empty if there is none.
std::string_view findPart(std::string_view text, std::uint64_t index)
{
    for(; index > 0 && !text.empty(); --index)
    {
        const std::size_t end = text.find('|');
        text = end != std::string_view::npos ? text.substr(end + 1) : std::string_view();
    }
    return text.substr(0, text.find('|'));
}

/// Names of the bits that are set.
std::string bitNames(std::uint64_t bits, std::string_view names)
{
    std::string result;
    for(std::uint64_t bit = 0; bit < 32; ++bit)
    {
        const std::string_view name = findPart(names, bit);
        if((bits >> bit & 1U) != 0)
        {
            result += (result.empty() ? "" : "|") +
                      (name.empty() ? std::format("{:#x}", 1U << bit) : std::string(name));
        }
    }
    return result.empty() ? "0" : result;
}

std::string numberText(const TagName& tag, std::uint64_t number)
{
    if(tag.owner == Owner::GnuSparc)
    {
        constexpr std::uint64_t firstCapabilities = 4;
        return bitNames(number,
                        tag.tag == firstCapabilities
                            ? "mul32|div32|fsmuld|v8plus|popc|vis|vis2|ASIBlkInit|fmaf||vis3|hpc|random|"
                              "trans|fjfmau|ima|cspare"
                            : "fjathplus|vis3b|adp|sparc5|mwait|xmpmul|xmont2|nsec||||fjathhpc|fjdes|fjaes");
    }
    constexpr std::uint64_t mipsExtensions = 8;
    if(tag.owner == Owner::MipsFlags && tag.tag == mipsExtensions)
    {
        return bitNames(number, tag.values);
    }
    constexpr std::uint64_t mipsFlags = 9;
    if(tag.owner == Owner::MipsRegisters || (tag.owner == Owner::MipsFlags && tag.tag >= mipsFlags))
    {
        return std::format("{:#x}", number);
    }
    constexpr std::uint64_t armProfile = 7;
    if(tag.owner == Owner::Arm && tag.tag == armProfile)
    {
        static constexpr std::array<TagName, 5> profiles{{{Owner::Arm, 0, "None", ""},
                                                          {Owner::Arm, 'A', "Application", ""},
                                                          {Owner::Arm, 'R', "Realtime", ""},
                                                          {Owner::Arm, 'M', "Microcontroller", ""},
                                                          {Owner::Arm, 'S', "Application or Realtime", ""}}};
        const auto* const profile = std::ranges::find(profiles, number, &TagName::tag);
        return profile != profiles.end() ? std::string(profile->name) : std::to_string(number);
    }
    if(tag.values.starts_with('='))
    {
        return std::format("{}{}", tag.values.substr(1), number);
    }
    const std::string_view name = findPart(tag.values, number);
    return name.empty() ? std::to_string(number) : std::string(name);
}

} // namespace

std::string attributeText(const Attribute& attribute, std::string_view vendor, std::uint16_t machine)
{
    const auto* const rule =
        std::ranges::find_if(ownerRules,
                             [&](const OwnerRule& candidate)
                             {
                                 return candidate.vendor == vendor && candidate.machine == machine;
                             });
    const auto* const tag = std::ranges::find_if(tagNames,
                                                 [&](const TagName& candidate)
                                                 {
                                                     return rule != ownerRules.end() &&
                                                            candidate.owner == rule->owner &&
                                                            candidate.tag == attribute.tag;
                                                 });
    const bool known = tag != tagNames.end();
    std::string text = known ? std::string(tag->name) : std::format("Tag_unknown_{}", attribute.tag);
    text += ":";
    if(attribute.number)
    {
        text += " " + (known ? numberText(*tag, *attribute.number) : std::to_string(*attribute.number));
    }
    if(attribute.text)
    {
        text += std::format(" \"{}\"", *attribute.text);
    }
    return text;
}

} // namespace elf
