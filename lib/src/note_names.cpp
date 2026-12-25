#include <algorithm>
#include <array>
#include <format>
#include <span>

#include "byte_reader.h"
#include "core_notes.h"
#include "elfnames.h"
#include "image.h"

namespace elf
{

namespace
{

struct NoteName
{
    std::string_view owner;
    std::uint32_t type;
    std::string_view name;
};

constexpr std::uint32_t abiTag = 1;
constexpr std::uint32_t buildId = 3;
constexpr std::uint32_t goldVersion = 4;
constexpr std::uint32_t properties = 5;
constexpr std::uint32_t goBuildId = 4;
constexpr std::uint32_t stapProbe = 3;
constexpr std::uint32_t packageMetadata = 0xcafe1a7e;
constexpr std::uint32_t dlopenMetadata = 0x407c0c0a;

constexpr auto noteNames = std::to_array<NoteName>({
    {"GNU", abiTag, "ABI tag"},
    {"GNU", 2, "hardware capabilities"},
    {"GNU", buildId, "build ID"},
    {"GNU", goldVersion, "gold version"},
    {"GNU", properties, "properties"},
    {"Go", goBuildId, "Go build ID"},
    {"FDO", packageMetadata, "package metadata"},
    {"FDO", dlopenMetadata, "dlopen metadata"},
    {"stapsdt", stapProbe, "SystemTap probe"},
    {"Linux", 0x100, "build salt"},
    {"Linux", 0x101, "LTO info"},
    {"Android", 1, "ABI tag"},
    {"Android", 4, "memory tagging"},
    {"FreeBSD", 1, "ABI tag"},
    {"FreeBSD", 2, "no init"},
    {"FreeBSD", 3, "architecture"},
    {"FreeBSD", 4, "feature control"},
    {"NetBSD", 1, "ABI tag"},
    {"NetBSD", 3, "PaX"},
    {"NetBSD", 5, "architecture"},
    {"OpenBSD", 1, "ABI tag"},
    {"Xen", 1, "entry point"},
    {"Xen", 2, "hypercall page"},
    {"Xen", 3, "virtual base"},
    {"Xen", 4, "physical offset"},
    {"Xen", 5, "Xen version"},
    {"Xen", 6, "guest system"},
    {"Xen", 7, "guest version"},
    {"Xen", 8, "loader"},
    {"Xen", 9, "PAE mode"},
    {"Xen", 10, "features"},
    {"Xen", 11, "BSD symbol table"},
    {"Xen", 12, "hypervisor start"},
    {"Xen", 13, "L1 valid mask"},
    {"Xen", 14, "suspend cancel"},
    {"Xen", 15, "initial P2M"},
    {"Xen", 16, "module start"},
    {"Xen", 17, "supported features"},
    {"Xen", 18, "32-bit entry point"},
});

/// Notes in core dumps.
constexpr auto coreNoteNames = std::to_array<NoteName>({
    {"CORE", 1, "PRSTATUS"},
    {"CORE", 2, "FPREGSET"},
    {"CORE", 3, "PRPSINFO"},
    {"CORE", 4, "TASKSTRUCT"},
    {"CORE", 6, "AUXV"},
    {"CORE", 0x46494c45, "FILE"},
    {"CORE", 0x53494749, "SIGINFO"},
    {"LINUX", 0x46e62b7f, "PRXFPREG"},
    {"LINUX", 0x100, "PPC_VMX"},
    {"LINUX", 0x101, "PPC_SPE"},
    {"LINUX", 0x102, "PPC_VSX"},
    {"LINUX", 0x103, "PPC_TAR"},
    {"LINUX", 0x104, "PPC_PPR"},
    {"LINUX", 0x105, "PPC_DSCR"},
    {"LINUX", 0x106, "PPC_EBB"},
    {"LINUX", 0x107, "PPC_PMU"},
    {"LINUX", 0x108, "PPC_TM_CGPR"},
    {"LINUX", 0x109, "PPC_TM_CFPR"},
    {"LINUX", 0x10a, "PPC_TM_CVMX"},
    {"LINUX", 0x10b, "PPC_TM_CVSX"},
    {"LINUX", 0x10c, "PPC_TM_SPR"},
    {"LINUX", 0x10d, "PPC_TM_CTAR"},
    {"LINUX", 0x10e, "PPC_TM_CPPR"},
    {"LINUX", 0x10f, "PPC_TM_CDSCR"},
    {"LINUX", 0x110, "PPC_PKEY"},
    {"LINUX", 0x111, "PPC_DEXCR"},
    {"LINUX", 0x112, "PPC_HASHKEYR"},
    {"LINUX", 0x200, "386_TLS"},
    {"LINUX", 0x201, "386_IOPERM"},
    {"LINUX", 0x202, "X86_XSTATE"},
    {"LINUX", 0x204, "X86_SHSTK"},
    {"LINUX", 0x205, "X86_XSAVE_LAYOUT"},
    {"LINUX", 0x300, "S390_HIGH_GPRS"},
    {"LINUX", 0x301, "S390_TIMER"},
    {"LINUX", 0x302, "S390_TODCMP"},
    {"LINUX", 0x303, "S390_TODPREG"},
    {"LINUX", 0x304, "S390_CTRS"},
    {"LINUX", 0x305, "S390_PREFIX"},
    {"LINUX", 0x306, "S390_LAST_BREAK"},
    {"LINUX", 0x307, "S390_SYSTEM_CALL"},
    {"LINUX", 0x308, "S390_TDB"},
    {"LINUX", 0x309, "S390_VXRS_LOW"},
    {"LINUX", 0x30a, "S390_VXRS_HIGH"},
    {"LINUX", 0x30b, "S390_GS_CB"},
    {"LINUX", 0x30c, "S390_GS_BC"},
    {"LINUX", 0x30d, "S390_RI_CB"},
    {"LINUX", 0x30e, "S390_PV_CPU_DATA"},
    {"LINUX", 0x400, "ARM_VFP"},
    {"LINUX", 0x401, "ARM_TLS"},
    {"LINUX", 0x402, "ARM_HW_BREAK"},
    {"LINUX", 0x403, "ARM_HW_WATCH"},
    {"LINUX", 0x404, "ARM_SYSTEM_CALL"},
    {"LINUX", 0x405, "ARM_SVE"},
    {"LINUX", 0x406, "ARM_PAC_MASK"},
    {"LINUX", 0x407, "ARM_PACA_KEYS"},
    {"LINUX", 0x408, "ARM_PACG_KEYS"},
    {"LINUX", 0x409, "ARM_TAGGED_ADDR_CTRL"},
    {"LINUX", 0x40a, "ARM_PAC_ENABLED_KEYS"},
    {"LINUX", 0x40b, "ARM_SSVE"},
    {"LINUX", 0x40c, "ARM_ZA"},
    {"LINUX", 0x40d, "ARM_ZT"},
    {"LINUX", 0x40e, "ARM_FPMR"},
    {"LINUX", 0x40f, "ARM_POE"},
    {"LINUX", 0x410, "ARM_GCS"},
    {"LINUX", 0x700, "VMCOREDD"},
    {"LINUX", 0x800, "MIPS_DSP"},
    {"LINUX", 0x801, "MIPS_FP_MODE"},
    {"LINUX", 0x802, "MIPS_MSA"},
    {"LINUX", 0x900, "RISCV_CSR"},
    {"LINUX", 0x901, "RISCV_VECTOR"},
    {"LINUX", 0xa00, "LOONGARCH_CPUCFG"},
    {"LINUX", 0xa01, "LOONGARCH_CSR"},
    {"LINUX", 0xa02, "LOONGARCH_LSX"},
    {"LINUX", 0xa03, "LOONGARCH_LASX"},
    {"LINUX", 0xa04, "LOONGARCH_LBT"},
    {"LINUX", 0xa05, "LOONGARCH_HW_BREAK"},
    {"LINUX", 0xa06, "LOONGARCH_HW_WATCH"},
});

std::string hexText(Bytes data)
{
    std::string result;
    result.reserve(data.size() * 2);
    for(const std::uint8_t byte : data)
    {
        result += std::format("{:02x}", byte);
    }
    return result;
}

/// Text up to the first zero byte, or all of it.
std::string plainText(Bytes data)
{
    return {data.begin(), std::ranges::find(data, std::uint8_t{0})};
}

std::string abiTagText(ByteReader reader)
{
    static constexpr std::array<std::string_view, 6> systems{"Linux",   "Hurd",   "Solaris",
                                                             "FreeBSD", "NetBSD", "Syllable"};
    const std::uint32_t system = reader.u32();
    const std::uint32_t major = reader.u32();
    const std::uint32_t minor = reader.u32();
    const std::uint32_t patch = reader.u32();
    return std::format("{} {}.{}.{}", system < systems.size() ? systems.at(system) : "unknown system", major,
                       minor, patch);
}

struct PropertyBit
{
    std::uint32_t bit;
    std::string_view name;
};

std::string bitNames(std::span<const PropertyBit> names, std::uint32_t bits)
{
    std::string result;
    for(const PropertyBit& name : names)
    {
        if((bits & name.bit) != 0)
        {
            result += (result.empty() ? "" : " ") + std::string(name.name);
            bits &= ~name.bit;
        }
    }
    if(bits != 0 || result.empty())
    {
        result += std::format("{}{:#x}", result.empty() ? "" : " ", bits);
    }
    return result;
}

std::string propertyText(std::uint32_t type, Bytes data, const FileHeader& header)
{
    static constexpr auto x86Features =
        std::to_array<PropertyBit>({{1, "IBT"}, {2, "SHSTK"}, {4, "LAM_U48"}, {8, "LAM_U57"}});
    static constexpr std::array<PropertyBit, 4> x86Levels{
        {{1, "x86-64-baseline"}, {2, "x86-64-v2"}, {4, "x86-64-v3"}, {8, "x86-64-v4"}}};
    static constexpr auto x86Registers = std::to_array<PropertyBit>({
        {0x1, "x86"},
        {0x2, "x87"},
        {0x4, "MMX"},
        {0x8, "XMM"},
        {0x10, "YMM"},
        {0x20, "ZMM"},
        {0x40, "FXSR"},
        {0x80, "XSAVE"},
        {0x100, "XSAVEOPT"},
        {0x200, "XSAVEC"},
        {0x400, "TMM"},
        {0x800, "MASK"},
    });
    static constexpr auto armFeatures = std::to_array<PropertyBit>({{1, "BTI"}, {2, "PAC"}, {4, "GCS"}});
    static constexpr auto riscVFeatures =
        std::to_array<PropertyBit>({{1, "CFI_LP_UNLABELED"}, {2, "CFI_SS"}, {4, "CFI_LP_FUNC_SIG"}});
    static constexpr auto needed = std::to_array<PropertyBit>({{1, "indirect external access"}});
    constexpr std::uint16_t x86 = machine::amd64;
    constexpr std::uint16_t any = 0;
    struct Property
    {
        std::uint16_t machine;
        std::uint32_t type;
        std::string_view name;
        std::span<const PropertyBit> bits;
    };
    static constexpr auto known = std::to_array<Property>({
        {any, 0xb0008000, "needed", needed},
        {x86, 0xc0000002, "x86 feature", x86Features},
        {x86, 0xc0008001, "x86 feature needed", x86Registers},
        {x86, 0xc0010001, "x86 feature used", x86Registers},
        {x86, 0xc0008002, "x86 ISA needed", x86Levels},
        {x86, 0xc0010002, "x86 ISA used", x86Levels},
        {machine::aarch64, 0xc0000000, "AArch64 feature", armFeatures},
        {machine::riscV, 0xc0000000, "RISC-V feature", riscVFeatures},
    });
    constexpr std::uint32_t stackSize = 1;
    constexpr std::uint32_t noCopyOnProtected = 2;
    if(type == stackSize && data.size() == (header.fileClass == Class::Elf64 ? 8U : 4U))
    {
        return std::format("stack size: {:#x}", ByteReader(data, header.byteOrder, header.fileClass).word());
    }
    if(type == noCopyOnProtected && data.empty())
    {
        return "no copy on protected";
    }
    const std::uint16_t machine = header.machine == machine::i386 ? x86 : header.machine;
    const auto* const property = std::ranges::find_if(
        known,
        [&](const Property& candidate)
        {
            return candidate.type == type && (candidate.machine == any || candidate.machine == machine);
        });
    if(property == known.end() || data.size() != 4)
    {
        return std::format("{:#x}: {}", type, hexText(data));
    }
    return std::format("{}: {}", property->name,
                       bitNames(property->bits, ByteReader(data, header.byteOrder, header.fileClass).u32()));
}

/// A list of numbered properties. Returns nothing if it is damaged.
std::string propertiesText(Bytes data, const FileHeader& header)
{
    const std::size_t alignment = header.fileClass == Class::Elf64 ? 8 : 4;
    std::string result;
    while(data.size() >= 8)
    {
        ByteReader reader(data, header.byteOrder, header.fileClass);
        const std::uint32_t type = reader.u32();
        const std::uint64_t size = reader.u32();
        const Bytes value = clip(data, 8, size);
        if(value.size() < size)
        {
            return {};
        }
        result += (result.empty() ? "" : ", ") + propertyText(type, value, header);
        data = clip(data, 8 + (size + alignment - 1) / alignment * alignment, data.size());
    }
    return result;
}

/// A place in a program where SystemTap can look at it. Empty if the note is damaged.
std::string probeText(Bytes data, const FileHeader& header)
{
    const std::size_t numbersSize = header.fileClass == Class::Elf64 ? 24 : 12;
    if(data.size() < numbersSize)
    {
        return {};
    }
    ByteReader reader(data, header.byteOrder, header.fileClass);
    const std::uint64_t location = reader.word();
    const std::uint64_t base = reader.word();
    const std::uint64_t semaphore = reader.word();
    std::array<std::string_view, 3> texts;
    std::uint64_t position = numbersSize;
    for(std::string_view& text : texts)
    {
        const auto found = position < data.size() ? findString(data, position) : std::nullopt;
        if(!found)
        {
            return {};
        }
        text = *found;
        position += text.size() + 1;
    }
    return std::format("{}:{} at {:#x}, base {:#x}, semaphore {:#x}, arguments: {}", texts[0], texts[1],
                       location, base, semaphore, texts[2]);
}

} // namespace

std::string noteTypeName(const Note& note, std::uint16_t fileType)
{
    const std::span<const NoteName> names = fileType == file_type::core
                                                ? std::span<const NoteName>(coreNoteNames)
                                                : std::span<const NoteName>(noteNames);
    const auto found = std::ranges::find_if(names,
                                            [&](const NoteName& name)
                                            {
                                                return name.owner == note.owner && name.type == note.type;
                                            });
    return found != names.end() ? std::string(found->name) : std::format("{:#x}", note.type);
}

std::string noteText(const Note& note, const FileHeader& header)
{
    std::string text;
    if(header.type == file_type::core)
    {
        const auto core = coreNoteText(note, header);
        return core ? core->summary : std::format("{} bytes", note.description.size());
    }
    if(note.owner == "GNU" && note.type == abiTag && note.description.size() == 16)
    {
        text = abiTagText(ByteReader(note.description, header.byteOrder, header.fileClass));
    }
    else if(note.owner == "GNU" && note.type == properties)
    {
        text = propertiesText(note.description, header);
    }
    else if((note.owner == "GNU" && note.type == goldVersion) ||
            (note.owner == "Go" && note.type == goBuildId) ||
            (note.owner == "FDO" && (note.type == packageMetadata || note.type == dlopenMetadata)))
    {
        text = plainText(note.description);
    }
    else if(note.owner == "stapsdt" && note.type == stapProbe)
    {
        text = probeText(note.description, header);
    }
    return text.empty() ? hexText(note.description) : text;
}

std::vector<std::string> noteDetails(const Note& note, const FileHeader& header)
{
    const auto core = header.type == file_type::core ? coreNoteText(note, header) : std::nullopt;
    return core ? core->details : std::vector<std::string>();
}

} // namespace elf
