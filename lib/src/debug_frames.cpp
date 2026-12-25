#include <algorithm>
#include <format>

#include "debug_reader.h"

namespace elf
{

namespace
{

/// A pointer in .eh_frame is not there.
constexpr std::uint8_t omitted = 0xff;

/// Where the pointers of a section are counted from.
struct PointerBase
{
    std::uint64_t section = 0;
    std::uint64_t data = 0;
};

/// Reads a pointer that is written in one of the ways of DW_EH_PE_...
std::optional<std::uint64_t> readPointer(DebugReader& reader, std::uint8_t encoding, const PointerBase& base)
{
    if(encoding == omitted)
    {
        return std::nullopt;
    }
    const std::uint64_t place = base.section + reader.position();
    constexpr std::uint8_t aligned = 0x50;
    if(encoding == aligned)
    {
        reader.take((reader.addressSize - place % reader.addressSize) % reader.addressSize);
        return reader.address();
    }
    std::uint64_t value = 0;
    switch(encoding & 0x0fU)
    {
    case 0x0:
    case 0x8:
        value = reader.address();
        break;
    case 0x1:
        value = reader.uleb128();
        break;
    case 0x2:
        value = reader.u16();
        break;
    case 0x3:
        value = reader.u32();
        break;
    case 0x4:
    case 0xc:
        value = reader.u64();
        break;
    case 0x9:
        value = static_cast<std::uint64_t>(reader.sleb128());
        break;
    case 0xa:
        value = static_cast<std::uint64_t>(std::int64_t{static_cast<std::int16_t>(reader.u16())});
        break;
    case 0xb:
        value = static_cast<std::uint64_t>(std::int64_t{static_cast<std::int32_t>(reader.u32())});
        break;
    default:
        throw DebugError(std::format("the pointer encoding {:#x} is not known", encoding));
    }
    constexpr std::uint8_t application = 0x70;
    constexpr std::uint8_t fromPlace = 0x10;
    constexpr std::uint8_t fromData = 0x30;
    if((encoding & application) == fromPlace)
    {
        value += place;
    }
    else if((encoding & application) == fromData)
    {
        value += base.data;
    }
    return value & (~std::uint64_t{0} >> (64U - 8U * reader.addressSize));
}

/// Reads .eh_frame, which programs use to handle exceptions, and .debug_frame. They are nearly the same.
class FrameReader
{
public:
    FrameReader(const DebugInfo::Sections& sections, const DebugSection& section)
        : m_sections(sections)
        , m_section(section)
        , m_isLoaded(!section.name.starts_with(".debug"))
    {
        m_base.section = section.address;
    }

    std::vector<CallFrame> read(Warnings& warnings)
    {
        std::vector<CallFrame> frames;
        forEachUnit(m_sections, m_section, warnings,
                    [&](DebugReader& reader, std::uint64_t start)
                    {
                        CallFrame frame;
                        frame.offset = start;
                        readFrame(reader, frame);
                        frames.push_back(frame);
                    });
        return frames;
    }

private:
    void readFrame(DebugReader& reader, CallFrame& frame)
    {
        const std::uint64_t place = reader.position();
        // In .eh_frame it always has 4 bytes, except after a size of 8 bytes on some systems.
        const std::uint64_t id = m_isLoaded ? reader.u32() : reader.offset();
        const std::uint64_t commonId = reader.offsetSize == 8 ? ~std::uint64_t{0} : 0xffffffff;
        if(id == (m_isLoaded ? 0 : commonId))
        {
            frame.isCommon = true;
            readCommon(reader, frame);
            m_commons.insert_or_assign(frame.offset, frame);
        }
        else
        {
            frame.common = m_isLoaded ? place - id : id;
            readFunction(reader, frame);
        }
        frame.instructionsAddress = m_base.section + reader.position();
        frame.instructions = reader.take(reader.remaining());
    }

    void readCommon(DebugReader& reader, CallFrame& frame) const
    {
        frame.version = reader.u8();
        if(frame.version != 1 && frame.version != 3 && frame.version != 4)
        {
            throw DebugError(std::format("version {} is not supported", frame.version));
        }
        frame.augmentation = reader.text();
        if(frame.version == 4)
        {
            reader.setAddressSize(reader.u8());
            // The size of a segment selector.
            reader.u8();
        }
        frame.addressSize = reader.addressSize;
        // Data of the first GNU compilers.
        if(frame.augmentation == "eh")
        {
            reader.address();
        }
        frame.codeAlignment = reader.uleb128();
        frame.dataAlignment = reader.sleb128();
        frame.returnRegister = frame.version == 1 ? reader.u8() : reader.uleb128();
        if(frame.augmentation.starts_with('z'))
        {
            const std::uint64_t size = reader.uleb128();
            const std::uint64_t end = reader.position() + size;
            readAugmentation(reader, frame);
            reader.seek(end);
        }
    }

    void readAugmentation(DebugReader& reader, CallFrame& frame) const
    {
        for(const char letter : frame.augmentation.substr(1))
        {
            switch(letter)
            {
            case 'R':
                frame.pointerEncoding = reader.u8();
                break;
            case 'P':
                frame.personality = readPointer(reader, reader.u8(), m_base);
                break;
            case 'L':
                frame.handlerEncoding = reader.u8();
                break;
            case 'S': // for a signal handler
            case 'B': // return addresses are signed with the other key
            case 'G': // the stack has memory tags
                break;
            default:
                // The size of what an unknown letter adds is not known.
                return;
            }
        }
    }

    void readFunction(DebugReader& reader, CallFrame& frame) const
    {
        const auto common = m_commons.find(frame.common);
        if(common == m_commons.end())
        {
            throw DebugError(std::format("its common part at {:#x} is not there", frame.common));
        }
        const CallFrame& parent = common->second;
        reader.addressSize = parent.addressSize;
        const std::uint8_t encoding = m_isLoaded ? parent.pointerEncoding : 0;
        frame.start = readPointer(reader, encoding, m_base).value_or(0);
        // The size is not counted from anywhere.
        frame.size = readPointer(reader, encoding & 0x0fU, {}).value_or(0);
        if(parent.augmentation.starts_with('z'))
        {
            const std::uint64_t size = reader.uleb128();
            const std::uint64_t end = reader.position() + size;
            if(size != 0)
            {
                frame.handlerData = readPointer(reader, parent.handlerEncoding, m_base);
            }
            reader.seek(end);
        }
    }

    const DebugInfo::Sections& m_sections;
    const DebugSection& m_section;
    bool m_isLoaded;
    PointerBase m_base;
    std::map<std::uint64_t, CallFrame> m_commons;
};

/// Shows the instructions of a call frame.
class FrameText
{
public:
    FrameText(const CallFrame& frame, const CallFrame& common, const FileHeader& header)
        : m_common(common)
        , m_header(header)
        , m_reader(frame.instructions, header.byteOrder)
        , m_base{.section = frame.instructionsAddress}
        , m_address(frame.start)
    {
        m_reader.addressSize = common.addressSize;
        m_unit.addressSize = common.addressSize;
        m_unit.version = 5;
    }

    std::vector<std::string> lines()
    {
        std::vector<std::string> result;
        try
        {
            while(m_reader.remaining() > 0)
            {
                result.push_back(next());
            }
        }
        catch(const std::exception&)
        {
            result.emplace_back("<corrupt>");
        }
        return result;
    }

private:
    std::string next()
    {
        const std::uint8_t opcode = m_reader.u8();
        // Three instructions have an operand in the opcode.
        constexpr std::uint8_t high = 0xc0;
        const std::uint8_t operand = opcode & 0x3fU;
        const std::uint8_t instruction = (opcode & high) != 0 ? opcode & high : opcode;
        constexpr std::uint8_t windowSave = 0x2d;
        const std::string name = instruction == windowSave && m_header.machine == machine::aarch64
                                     ? "AARCH64_negate_ra_state"
                                     : debugName(DebugNumber::CallFrameInstruction, instruction);
        const std::string text = operands(instruction, operand);
        return text.empty() ? name : name + ": " + text;
    }

    std::string operands(std::uint8_t instruction, std::uint8_t operand)
    {
        switch(instruction)
        {
        case 0x40: // advance_loc
            return advance(operand);
        case 0x80: // offset
            return saved(operand, offset(m_reader.uleb128()));
        case 0xc0: // restore
            return registerName(operand);
        case 0x01: // set_loc
            m_address = readPointer(m_reader, m_common.pointerEncoding, m_base).value_or(0);
            return std::format("{:#x}", m_address);
        case 0x02:
            return advance(m_reader.u8());
        case 0x03:
            return advance(m_reader.u16());
        case 0x04:
            return advance(m_reader.u32());
        case 0x1d: // MIPS_advance_loc8
            return advance(m_reader.u64());
        case 0x05: // offset_extended
        {
            const std::uint64_t number = m_reader.uleb128();
            return saved(number, offset(m_reader.uleb128()));
        }
        case 0x11: // offset_extended_sf
        {
            const std::uint64_t number = m_reader.uleb128();
            return saved(number, offset(static_cast<std::uint64_t>(m_reader.sleb128())));
        }
        case 0x2f: // GNU_negative_offset_extended
        {
            const std::uint64_t number = m_reader.uleb128();
            return saved(number, -offset(m_reader.uleb128()));
        }
        case 0x14: // val_offset
        {
            const std::uint64_t number = m_reader.uleb128();
            return std::format("{} is cfa{:+}", registerName(number), offset(m_reader.uleb128()));
        }
        case 0x15: // val_offset_sf
        {
            const std::uint64_t number = m_reader.uleb128();
            return std::format("{} is cfa{:+}", registerName(number),
                               offset(static_cast<std::uint64_t>(m_reader.sleb128())));
        }
        case 0x06: // restore_extended
        case 0x07: // undefined
        case 0x08: // same_value
        case 0x0d: // def_cfa_register
            return registerName(m_reader.uleb128());
        case 0x09: // register
        {
            const std::uint64_t number = m_reader.uleb128();
            return std::format("{} in {}", registerName(number), registerName(m_reader.uleb128()));
        }
        case 0x0c: // def_cfa
        {
            const std::uint64_t number = m_reader.uleb128();
            return std::format("{} +{}", registerName(number), m_reader.uleb128());
        }
        case 0x12: // def_cfa_sf
        {
            const std::uint64_t number = m_reader.uleb128();
            return std::format("{} {:+}", registerName(number),
                               offset(static_cast<std::uint64_t>(m_reader.sleb128())));
        }
        case 0x0e: // def_cfa_offset
            return std::format("{:+}", static_cast<std::int64_t>(m_reader.uleb128()));
        case 0x2e: // GNU_args_size
            return std::format("+{}", m_reader.uleb128());
        case 0x13: // def_cfa_offset_sf
            return std::format("{:+}", offset(static_cast<std::uint64_t>(m_reader.sleb128())));
        case 0x0f: // def_cfa_expression
            return expression();
        case 0x10: // expression
        case 0x16: // val_expression
        {
            const std::uint64_t number = m_reader.uleb128();
            return std::format("{} {}", registerName(number), expression());
        }
        case 0x00: // nop
        case 0x0a: // remember_state
        case 0x0b: // restore_state
        case 0x2d: // GNU_window_save
            return {};
        default:
            throw DebugError("an unknown instruction");
        }
    }

    std::string advance(std::uint64_t distance)
    {
        const std::uint64_t bytes = distance * m_common.codeAlignment;
        m_address += bytes;
        return std::format("{} to {:#x}", bytes, m_address);
    }

    [[nodiscard]] std::int64_t offset(std::uint64_t factor) const
    {
        return static_cast<std::int64_t>(factor * static_cast<std::uint64_t>(m_common.dataAlignment));
    }

    [[nodiscard]] std::string registerName(std::uint64_t number) const
    {
        return debugRegisterName(number, m_header.machine);
    }

    [[nodiscard]] std::string saved(std::uint64_t number, std::int64_t offset) const
    {
        return std::format("{} at cfa{:+}", registerName(number), offset);
    }

    std::string expression()
    {
        return "(" + expressionText(m_reader.take(m_reader.uleb128()), m_unit, m_header) + ")";
    }

    const CallFrame& m_common;
    const FileHeader& m_header;
    DebugReader m_reader;
    PointerBase m_base;
    std::uint64_t m_address;
    DebugUnit m_unit;
};

} // namespace

std::vector<CallFrameTable> DebugInfo::callFrames(Warnings& warnings) const
{
    std::vector<CallFrameTable> tables;
    for(const std::string_view name : {".eh_frame", ".debug_frame"})
    {
        for(const DebugSection* section : m_sections->findAll(name))
        {
            tables.push_back(
                {.section = section->name, .frames = FrameReader(*m_sections, *section).read(warnings)});
        }
    }
    return tables;
}

std::optional<CallFrameIndex> DebugInfo::callFrameIndex(Warnings& warnings) const
{
    const auto found = m_sections->findAll(".eh_frame_hdr");
    if(found.empty())
    {
        return std::nullopt;
    }
    const DebugSection& section = *found.front();
    CallFrameIndex index;
    try
    {
        DebugReader reader = m_sections->reader(section.bytes);
        reader.addressSize = m_sections->addressSize();
        const std::uint8_t version = reader.u8();
        if(version != 1)
        {
            throw DebugError(std::format("version {} is not supported", version));
        }
        const std::uint8_t frameEncoding = reader.u8();
        const std::uint8_t countEncoding = reader.u8();
        const std::uint8_t tableEncoding = reader.u8();
        const PointerBase base{.section = section.address, .data = section.address};
        index.frames = readPointer(reader, frameEncoding, base).value_or(0);
        const std::uint64_t count = readPointer(reader, countEncoding, base).value_or(0);
        for(std::uint64_t i = 0; i < count && tableEncoding != omitted; ++i)
        {
            CallFrameIndex::Entry entry;
            entry.address = readPointer(reader, tableEncoding, base).value_or(0);
            entry.frame = readPointer(reader, tableEncoding, base).value_or(0);
            index.entries.push_back(entry);
        }
    }
    catch(const DebugError& problem)
    {
        warnings.push_back(debugProblem(section.name, 0, problem.what()));
    }
    catch(const std::out_of_range&)
    {
        warnings.push_back(debugProblem(section.name, 0, "the table is cut off"));
    }
    return index;
}

std::vector<std::string> callFrameInstructions(const CallFrame& frame, const CallFrame& common,
                                               const FileHeader& header)
{
    return FrameText(frame, common, header).lines();
}

} // namespace elf
