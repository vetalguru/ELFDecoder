#include <algorithm>
#include <array>
#include <format>
#include <span>

#include "debug_reader.h"

namespace elf
{

namespace
{

/// Names of registers, from one number on.
struct RegisterNames
{
    std::uint16_t machine;
    std::uint16_t first;
    std::span<const std::string_view> names;
};

constexpr auto amd64General =
    std::to_array<std::string_view>({"rax", "rdx", "rcx", "rbx", "rsi", "rdi", "rbp", "rsp", "r8", "r9",
                                     "r10", "r11", "r12", "r13", "r14", "r15", "rip"});
constexpr auto amd64Special =
    std::to_array<std::string_view>({"rflags", "es", "cs", "ss", "ds", "fs", "gs", "", "", "fs.base",
                                     "gs.base", "", "", "tr", "ldtr", "mxcsr", "fcw", "fsw"});
constexpr auto i386General = std::to_array<std::string_view>(
    {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "eip", "eflags"});
constexpr auto i386Special = std::to_array<std::string_view>(
    {"fcw", "fsw", "mxcsr", "es", "cs", "ss", "ds", "fs", "gs", "", "", "tr", "ldtr"});
constexpr auto aarch64Special = std::to_array<std::string_view>({"sp", "", "elr"});
constexpr auto aarch64Vectors = std::to_array<std::string_view>({"vg", "ffr"});
constexpr auto riscVGeneral = std::to_array<std::string_view>(
    {"zero", "ra",  "sp",  "gp",  "tp",  "t0",  "t1",   "t2",   "s0",  "s1",  "a0",   "a1",  "a2",
     "a3",   "a4",  "a5",  "a6",  "a7",  "s2",  "s3",   "s4",   "s5",  "s6",  "s7",   "s8",  "s9",
     "s10",  "s11", "t3",  "t4",  "t5",  "t6",  "ft0",  "ft1",  "ft2", "ft3", "ft4",  "ft5", "ft6",
     "ft7",  "fs0", "fs1", "fa0", "fa1", "fa2", "fa3",  "fa4",  "fa5", "fa6", "fa7",  "fs2", "fs3",
     "fs4",  "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11"});
constexpr auto s390Registers = std::to_array<std::string_view>(
    {"f0", "f2", "f4", "f6", "f1", "f3", "f5", "f7", "f8", "f10", "f12", "f14", "f9", "f11", "f13", "f15"});
constexpr auto s390Special =
    std::to_array<std::string_view>({"pswm", "pswa", "",    "",    "v16", "v18", "v20", "v22", "v17", "v19",
                                     "v21",  "v23",  "v24", "v26", "v28", "v30", "v25", "v27", "v29", "v31"});
constexpr auto armSpecial = std::to_array<std::string_view>({"sp", "lr", "pc"});

constexpr auto registerNames = std::to_array<RegisterNames>({
    {machine::amd64, 0, amd64General},
    {machine::amd64, 49, amd64Special},
    {machine::i386, 0, i386General},
    {machine::i386, 37, i386Special},
    {machine::aarch64, 31, aarch64Special},
    {machine::aarch64, 46, aarch64Vectors},
    {machine::riscV, 0, riscVGeneral},
    {machine::s390, 16, s390Registers},
    {machine::s390, 64, s390Special},
    {machine::arm, 13, armSpecial},
});

/// Registers with a number in the name.
struct RegisterRange
{
    std::uint16_t machine;
    std::uint16_t first;
    std::uint16_t count;
    std::string_view prefix;
    std::uint16_t firstName = 0;
};

constexpr auto registerRanges = std::to_array<RegisterRange>({
    {machine::amd64, 17, 16, "xmm"},     {machine::amd64, 33, 8, "st"},     {machine::amd64, 41, 8, "mm"},
    {machine::amd64, 67, 16, "xmm", 16}, {machine::amd64, 118, 8, "k"},     {machine::i386, 11, 8, "st"},
    {machine::i386, 21, 8, "xmm"},       {machine::i386, 29, 8, "mm"},      {machine::i386, 93, 8, "k"},
    {machine::aarch64, 0, 31, "x"},      {machine::aarch64, 48, 16, "p"},   {machine::aarch64, 64, 32, "v"},
    {machine::aarch64, 96, 32, "z"},     {machine::riscV, 96, 32, "v"},     {machine::s390, 32, 16, "cr"},
    {machine::s390, 48, 16, "a"},        {machine::loongArch, 32, 32, "f"}, {machine::ppc, 32, 32, "f"},
    {machine::ppc64, 32, 32, "f"},
});

/// What follows an operation: one letter for each operand.
///
/// a: address, A: index of an address, 1 2 4 8: number of so many bytes, U: any number, s w l q: the same
/// four sizes with a sign, S: any number with a sign, R: register, T: type in the unit, F: entry in the unit
/// with 2 bytes, G: with 4 bytes, D: entry anywhere, B: bytes with their size, E: expression with its size,
/// C: bytes with a size of one byte
struct OperandRule
{
    std::uint8_t first;
    std::uint8_t last;
    std::string_view operands;
};

constexpr auto operandRules = std::to_array<OperandRule>({
    {0x03, 0x03, "a"},  {0x08, 0x08, "1"},  {0x09, 0x09, "s"},  {0x0a, 0x0a, "2"},  {0x0b, 0x0b, "w"},
    {0x0c, 0x0c, "4"},  {0x0d, 0x0d, "l"},  {0x0e, 0x0e, "8"},  {0x0f, 0x0f, "q"},  {0x10, 0x10, "U"},
    {0x11, 0x11, "S"},  {0x15, 0x15, "1"},  {0x23, 0x23, "U"},  {0x28, 0x28, "w"},  {0x2f, 0x2f, "w"},
    {0x70, 0x8f, "S"},  {0x90, 0x90, "R"},  {0x91, 0x91, "S"},  {0x92, 0x92, "RS"}, {0x93, 0x93, "U"},
    {0x94, 0x95, "1"},  {0x98, 0x98, "F"},  {0x99, 0x99, "G"},  {0x9a, 0x9a, "D"},  {0x9d, 0x9d, "UU"},
    {0x9e, 0x9e, "B"},  {0xa0, 0xa0, "DS"}, {0xa1, 0xa2, "A"},  {0xa3, 0xa3, "E"},  {0xa4, 0xa4, "TC"},
    {0xa5, 0xa5, "RT"}, {0xa6, 0xa7, "1T"}, {0xa8, 0xa9, "T"},  {0xf2, 0xf2, "DS"}, {0xf3, 0xf3, "E"},
    {0xf4, 0xf4, "TC"}, {0xf5, 0xf5, "RT"}, {0xf6, 0xf6, "1T"}, {0xf7, 0xf7, "T"},  {0xf9, 0xf9, "T"},
    {0xfa, 0xfa, "G"},  {0xfb, 0xfc, "A"},  {0xfd, 0xfd, "D"},
});

std::string bytesText(Bytes bytes)
{
    std::string result;
    for(const std::uint8_t byte : bytes)
    {
        result += std::format("{:02x}", byte);
    }
    return result;
}

/// Shows an expression. Expressions can be inside of each other, forged ones without an end.
class ExpressionText
{
public:
    ExpressionText(const DebugUnit& unit, const FileHeader& header)
        : m_unit(unit)
        , m_header(header)
    {
    }

    [[nodiscard]] std::string text(Bytes expression, int level = 0) const
    {
        constexpr int maxLevel = 8;
        if(level > maxLevel)
        {
            return "...";
        }
        std::string result;
        try
        {
            DebugReader reader(expression, m_header.byteOrder);
            reader.offsetSize = m_unit.offsetSize;
            reader.addressSize = m_unit.addressSize;
            while(reader.remaining() > 0)
            {
                result += result.empty() ? "" : "; ";
                result += next(reader, level);
            }
        }
        catch(const std::exception&)
        {
            result += "<corrupt>";
        }
        return result;
    }

private:
    std::string next(DebugReader& reader, int level) const
    {
        const std::uint8_t operation = reader.u8();
        std::string result = debugName(DebugNumber::Operation, operation);
        // The registers 0 to 31 have an operation each, and another one with an offset.
        constexpr std::uint8_t firstRegister = 0x50;
        constexpr std::uint8_t firstBased = 0x70;
        constexpr std::uint8_t afterRegisters = 0x90;
        if(operation >= firstRegister && operation < afterRegisters)
        {
            const auto number =
                static_cast<unsigned>(operation - (operation < firstBased ? firstRegister : firstBased));
            const std::string name = debugRegisterName(number, m_header.machine);
            const std::size_t start = name.find(' ');
            result += start != std::string::npos ? name.substr(start) : "";
        }
        const auto* const rule =
            std::ranges::find_if(operandRules,
                                 [&](const OperandRule& candidate)
                                 {
                                     return operation >= candidate.first && operation <= candidate.last;
                                 });
        if(rule == operandRules.end())
        {
            // Without operands, or not known: then it is not known where the next one starts.
            if(!isWithoutOperands(operation))
            {
                reader.take(reader.remaining());
                return result + " ...";
            }
            return result;
        }
        std::string_view separator = ": ";
        for(const char operand : rule->operands)
        {
            result += separator;
            result += operandText(reader, operand, level);
            separator = " ";
        }
        return result;
    }

    static bool isWithoutOperands(std::uint8_t operation)
    {
        constexpr std::uint8_t firstVendor = 0xe0;
        constexpr std::uint8_t threadLocalAddress = 0xe0;
        constexpr std::uint8_t notInitialized = 0xf0;
        const std::string name = debugName(DebugNumber::Operation, operation);
        return operation == threadLocalAddress || operation == notInitialized ||
               (operation < firstVendor && !name.starts_with("0x"));
    }

    std::string operandText(DebugReader& reader, char operand, int level) const
    {
        const auto isSigned = [](auto number)
        {
            return std::to_string(number);
        };
        switch(operand)
        {
        case 'a':
            return std::format("{:#x}", reader.address());
        case 'A':
            return std::format("index {}", reader.uleb128());
        case '1':
            return std::to_string(reader.u8());
        case '2':
            return std::to_string(reader.u16());
        case '4':
            return std::to_string(reader.u32());
        case '8':
            return std::to_string(reader.u64());
        case 'U':
            return std::to_string(reader.uleb128());
        case 's':
            return isSigned(static_cast<std::int8_t>(reader.u8()));
        case 'w':
            return isSigned(static_cast<std::int16_t>(reader.u16()));
        case 'l':
            return isSigned(static_cast<std::int32_t>(reader.u32()));
        case 'q':
            return isSigned(static_cast<std::int64_t>(reader.u64()));
        case 'S':
            return std::to_string(reader.sleb128());
        case 'R':
            return debugRegisterName(reader.uleb128(), m_header.machine);
        case 'T':
        {
            // 0 stands for the generic type.
            const std::uint64_t type = reader.uleb128();
            return type != 0 ? std::format("<{:#x}>", m_unit.offset + type) : "generic";
        }
        case 'F':
            return std::format("<{:#x}>", m_unit.offset + reader.u16());
        case 'G':
            return std::format("<{:#x}>", m_unit.offset + reader.u32());
        case 'D':
            return std::format("<{:#x}>", m_unit.version == 2 ? reader.address() : reader.offset());
        case 'B':
            return bytesText(reader.take(reader.uleb128()));
        case 'C':
            return bytesText(reader.take(reader.u8()));
        default:
            return "(" + text(reader.take(reader.uleb128()), level + 1) + ")";
        }
    }

    const DebugUnit& m_unit;
    const FileHeader& m_header;
};

/// Attributes whose numbers have names.
std::optional<DebugNumber> findNames(std::uint64_t attribute)
{
    struct Names
    {
        std::uint64_t attribute;
        DebugNumber kind;
    };
    static constexpr auto names = std::to_array<Names>({
        {0x09, DebugNumber::ArrayOrder},
        {0x13, DebugNumber::Language},
        {0x17, DebugNumber::Visibility},
        {0x20, DebugNumber::Inline},
        {0x32, DebugNumber::Access},
        {0x36, DebugNumber::CallingConvention},
        {0x3e, DebugNumber::Encoding},
        {0x42, DebugNumber::IdentifierCase},
        {0x4c, DebugNumber::Virtuality},
        {0x5e, DebugNumber::DecimalSign},
        {0x65, DebugNumber::Endianity},
        {0x8b, DebugNumber::Defaulted},
    });
    const auto* const found = std::ranges::find(names, attribute, &Names::attribute);
    return found != names.end() ? std::optional(found->kind) : std::nullopt;
}

} // namespace

std::string debugRegisterName(std::uint64_t number, std::uint16_t machine)
{
    std::string name;
    for(const RegisterNames& names : registerNames)
    {
        if(names.machine == machine && number >= names.first && number - names.first < names.names.size())
        {
            name = names.names[static_cast<std::size_t>(number - names.first)];
        }
    }
    for(const RegisterRange& range : registerRanges)
    {
        if(range.machine == machine && number >= range.first && number - range.first < range.count)
        {
            name = std::format("{}{}", range.prefix, number - range.first + range.firstName);
        }
    }
    return name.empty() ? std::format("r{}", number) : std::format("r{} ({})", number, name);
}

std::string expressionText(Bytes expression, const DebugUnit& unit, const FileHeader& header)
{
    return ExpressionText(unit, header).text(expression);
}

std::string debugValueText(const DebugAttribute& attribute, const DebugUnit& unit, const FileHeader& header)
{
    using Kind = DebugValue::Kind;
    const DebugValue& value = attribute.value;
    switch(value.kind)
    {
    case Kind::Address:
    case Kind::Offset:
        return std::format("{:#x}", value.number);
    case Kind::AddressIndex:
        return std::format("address {} in another file", value.number);
    case Kind::Unsigned:
    case Kind::Signed:
    {
        if(const auto names = findNames(attribute.name))
        {
            return debugName(*names, value.number);
        }
        // Sizes of code are easier to read like the addresses.
        if(attribute.name == debug_attribute::highAddress)
        {
            return std::format("{:#x}", value.number);
        }
        return value.kind == Kind::Signed ? std::to_string(static_cast<std::int64_t>(value.number))
                                          : std::to_string(value.number);
    }
    case Kind::Flag:
        return value.number != 0 ? "yes" : "no";
    case Kind::Text:
        return std::format("\"{}\"", value.text);
    case Kind::MissingText:
        return std::format("text {:#x} in another file", value.number);
    case Kind::Block:
        return bytesText(value.bytes);
    case Kind::Expression:
        return "(" + expressionText(value.bytes, unit, header) + ")";
    case Kind::Reference:
        return std::format("<{:#x}>", value.number);
    case Kind::SupplementaryReference:
        return std::format("<{:#x}> in another file", value.number);
    case Kind::Signature:
        break;
    }
    return std::format("signature {:#018x}", value.number);
}

} // namespace elf
