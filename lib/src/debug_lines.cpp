#include <algorithm>
#include <format>

#include "debug_reader.h"

namespace elf
{

namespace
{

/// The kinds of numbers that describe a directory or a file since version 5.
constexpr std::uint64_t pathContent = 1;
constexpr std::uint64_t directoryContent = 2;
constexpr std::uint64_t timeContent = 3;
constexpr std::uint64_t sizeContent = 4;
constexpr std::uint64_t checksumContent = 5;

/// A list of directories or files as version 5 writes it: first which numbers each entry has, then the
/// entries.
std::vector<DebugLineTable::File> readEntries(const DebugInfo::Sections& sections, DebugReader& reader,
                                              const DebugUnit& unit)
{
    std::vector<AttributeForm> forms(reader.u8());
    for(AttributeForm& form : forms)
    {
        form.name = reader.uleb128();
        form.form = reader.uleb128();
    }
    const std::uint64_t count = reader.uleb128();
    // Every entry has a name, which is not empty.
    if(count > reader.remaining())
    {
        throw std::out_of_range("there are not so many entries");
    }
    std::vector<DebugLineTable::File> result(static_cast<std::size_t>(count));
    for(DebugLineTable::File& entry : result)
    {
        for(AttributeForm form : forms)
        {
            DebugValue value = readForm(reader, form, unit);
            resolveValue(sections, unit, form.form, value);
            switch(form.name)
            {
            case pathContent:
                entry.name = value.text;
                break;
            case directoryContent:
                entry.directory = value.number;
                break;
            case timeContent:
                entry.modificationTime = value.number;
                break;
            case sizeContent:
                entry.size = value.number;
                break;
            case checksumContent:
                entry.checksum = value.bytes;
                break;
            default:
                break;
            }
        }
    }
    return result;
}

DebugLineTable::File readOldFile(std::string_view name, DebugReader& reader)
{
    DebugLineTable::File file{.name = name, .checksum = {}};
    file.directory = reader.uleb128();
    file.modificationTime = reader.uleb128();
    file.size = reader.uleb128();
    return file;
}

DebugLineTable readTable(const DebugInfo::Sections& sections, const DebugSection& section,
                         DebugReader& reader, std::uint64_t start)
{
    DebugLineTable table;
    table.section = section.name;
    table.offset = start;
    table.size = reader.position() + reader.remaining() - start;
    table.offsetSize = reader.offsetSize;
    table.version = reader.u16();
    if(table.version < 2 || table.version > 5)
    {
        throw DebugError(std::format("version {} is not supported", table.version));
    }
    if(table.version >= 5)
    {
        reader.setAddressSize(reader.u8());
        // The size of a segment selector.
        reader.u8();
    }
    table.addressSize = reader.addressSize;
    const std::uint64_t headerLength = reader.offset();
    const std::uint64_t program = reader.position() + headerLength;
    if(headerLength > reader.remaining())
    {
        throw std::out_of_range("the header goes past the end");
    }
    table.instructionSize = reader.u8();
    if(table.version >= 4)
    {
        table.operationsInInstruction = reader.u8();
    }
    table.startsStatement = reader.u8() != 0;
    table.lineBase = static_cast<std::int8_t>(reader.u8());
    table.lineRange = reader.u8();
    table.firstSpecialOpcode = reader.u8();
    table.opcodeLengths = reader.take(table.firstSpecialOpcode > 0 ? table.firstSpecialOpcode - 1U : 0U);
    if(table.version >= 5)
    {
        DebugUnit unit;
        unit.version = table.version;
        unit.isSplit = section.name.ends_with(".dwo");
        for(const DebugLineTable::File& directory : readEntries(sections, reader, unit))
        {
            table.directories.push_back(directory.name);
        }
        table.files = readEntries(sections, reader, unit);
    }
    else
    {
        for(std::string_view name = reader.text(); !name.empty(); name = reader.text())
        {
            table.directories.push_back(name);
        }
        for(std::string_view name = reader.text(); !name.empty(); name = reader.text())
        {
            table.files.push_back(readOldFile(name, reader));
        }
    }
    reader.seek(program);
    table.program = reader.take(reader.remaining());
    return table;
}

/// The machine that the program of a line table is for.
class LineMachine
{
public:
    LineMachine(const DebugLineTable& table, DebugReader reader,
                const std::function<void(const DebugLine&)>& visitor)
        : m_table(table)
        , m_reader(reader)
        , m_visitor(visitor)
    {
        reset();
    }

    void run()
    {
        while(m_reader.remaining() > 0)
        {
            const std::uint8_t opcode = m_reader.u8();
            if(opcode >= m_table.firstSpecialOpcode)
            {
                special(opcode);
            }
            else if(opcode == 0)
            {
                extended();
            }
            else
            {
                standard(opcode);
            }
        }
    }

private:
    void reset()
    {
        m_line = DebugLine();
        m_line.isStatement = m_table.startsStatement;
    }

    void emit()
    {
        m_visitor(m_line);
        m_line.discriminator = 0;
        m_line.startsBlock = false;
        m_line.endsPrologue = false;
        m_line.startsEpilogue = false;
    }

    /// Moves on by a number of operations.
    void advance(std::uint64_t operations)
    {
        const std::uint64_t inInstruction = std::max<std::uint64_t>(m_table.operationsInInstruction, 1);
        const std::uint64_t operation = m_line.operation + operations;
        m_line.address += m_table.instructionSize * (operation / inInstruction);
        m_line.operation = operation % inInstruction;
    }

    /// Moves the address and the line in one byte.
    void special(std::uint8_t opcode)
    {
        const unsigned adjusted = opcode - m_table.firstSpecialOpcode;
        advance(adjusted / lineRange());
        m_line.line += static_cast<std::uint64_t>(std::int64_t{m_table.lineBase} + adjusted % lineRange());
        emit();
    }

    [[nodiscard]] unsigned lineRange() const
    {
        if(m_table.lineRange == 0)
        {
            throw DebugError("its range of lines is 0");
        }
        return m_table.lineRange;
    }

    void standard(std::uint8_t opcode)
    {
        switch(opcode)
        {
        case 1: // copy
            emit();
            break;
        case 2: // advance_pc
            advance(m_reader.uleb128());
            break;
        case 3: // advance_line
            m_line.line += static_cast<std::uint64_t>(m_reader.sleb128());
            break;
        case 4: // set_file
            m_line.file = m_reader.uleb128();
            break;
        case 5: // set_column
            m_line.column = m_reader.uleb128();
            break;
        case 6: // negate_stmt
            m_line.isStatement = !m_line.isStatement;
            break;
        case 7: // set_basic_block
            m_line.startsBlock = true;
            break;
        case 8: // const_add_pc: the same as the special opcode 255
            advance((255U - m_table.firstSpecialOpcode) / lineRange());
            break;
        case 9: // fixed_advance_pc
            m_line.address += m_reader.u16();
            m_line.operation = 0;
            break;
        case 10: // set_prologue_end
            m_line.endsPrologue = true;
            break;
        case 11: // set_epilogue_begin
            m_line.startsEpilogue = true;
            break;
        case 12: // set_isa
            m_line.instructionSet = m_reader.uleb128();
            break;
        default:
            // The header says how many operands to skip.
            for(int i = m_table.opcodeLengths[opcode - 1U]; i > 0; --i)
            {
                m_reader.uleb128();
            }
        }
    }

    void extended()
    {
        const std::uint64_t length = m_reader.uleb128();
        const std::uint64_t end = m_reader.position() + length;
        if(length > m_reader.remaining())
        {
            throw std::out_of_range("an opcode goes past the end");
        }
        if(length == 0)
        {
            return;
        }
        switch(m_reader.u8())
        {
        case 1: // end_sequence
            m_line.endsSequence = true;
            emit();
            reset();
            break;
        case 2: // set_address
            m_line.address =
                m_reader.number(static_cast<std::size_t>(std::min<std::uint64_t>(length - 1, 8)));
            m_line.operation = 0;
            break;
        case 4: // set_discriminator
            m_line.discriminator = m_reader.uleb128();
            break;
        default:
            break;
        }
        m_reader.seek(end);
    }

    const DebugLineTable& m_table;
    DebugReader m_reader;
    const std::function<void(const DebugLine&)>& m_visitor;
    DebugLine m_line;
};

} // namespace

std::vector<DebugLineTable> readLineTables(const DebugInfo::Sections& sections, Warnings& warnings)
{
    std::vector<DebugLineTable> tables;
    for(const std::string_view name : {".debug_line", ".debug_line.dwo"})
    {
        for(const DebugSection* section : sections.findAll(name))
        {
            forEachUnit(sections, *section, warnings,
                        [&](DebugReader& reader, std::uint64_t start)
                        {
                            tables.push_back(readTable(sections, *section, reader, start));
                        });
        }
    }
    return tables;
}

std::string DebugLineTable::fileName(std::uint64_t number) const
{
    const std::uint64_t index = version >= 5 ? number : number - 1;
    if(index >= files.size())
    {
        return {};
    }
    const File& file = files[static_cast<std::size_t>(index)];
    // The first directory is the one of the unit.
    const std::uint64_t directory = version >= 5 ? file.directory : file.directory - 1;
    const bool isOwn = file.directory == 0 || file.name.starts_with('/') || directory >= directories.size();
    return isOwn ? std::string(file.name)
                 : std::format("{}/{}", directories[static_cast<std::size_t>(directory)], file.name);
}

const DebugLineTable* DebugInfo::findLineTable(std::uint64_t offset, bool isSplit) const
{
    // Tables of the same section are sorted. An object file has more sections with this name only for types.
    const auto isOfKind = [&](const DebugLineTable& table)
    {
        return table.section.ends_with(".dwo") == isSplit;
    };
    const auto first = std::ranges::find_if(m_lineTables, isOfKind);
    const auto last = std::ranges::find_if_not(first, m_lineTables.end(), isOfKind);
    const auto found = std::ranges::lower_bound(first, last, offset, {}, &DebugLineTable::offset);
    return found != last && found->offset == offset ? &*found : nullptr;
}

void DebugInfo::visitLines(const DebugLineTable& table, const std::function<void(const DebugLine&)>& visitor,
                           Warnings& warnings) const
{
    try
    {
        LineMachine(table, m_sections->reader(table.program), visitor).run();
    }
    catch(const DebugError& problem)
    {
        warnings.push_back(debugProblem(table.section, table.offset, problem.what()));
    }
    catch(const std::out_of_range&)
    {
        warnings.push_back(debugProblem(table.section, table.offset, "the line table is cut off"));
    }
}

} // namespace elf
