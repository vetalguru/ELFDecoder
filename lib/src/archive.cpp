#include <algorithm>
#include <charconv>
#include <format>
#include <system_error>

#include "elfarchive.h"
#include "image.h"

namespace elf
{

namespace
{

constexpr std::string_view magic = "!<arch>\n";
constexpr std::string_view thinMagic = "!<thin>\n";
constexpr std::size_t headerSize = 60;

std::string_view asText(Bytes bytes)
{
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as characters
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

/// A number written as text with spaces after it. An empty one is 0.
template <typename Number>
Number parseNumber(std::string_view text, int base)
{
    Number number = 0;
    std::from_chars(text.data(), text.data() + text.size(), number, base);
    return number;
}

std::string_view withoutSpaces(std::string_view text)
{
    return text.substr(0, text.find_last_not_of(' ') + 1);
}

} // namespace

bool Archive::isArchive(Bytes content)
{
    const std::string_view start = asText(content.first(std::min(content.size(), magic.size())));
    return start == magic || start == thinMagic;
}

bool Archive::parse(std::vector<std::uint8_t> content)
{
    *this = Archive();
    if(!isArchive(content))
    {
        return false;
    }
    m_content = std::make_shared<const std::vector<std::uint8_t>>(std::move(content));
    const Bytes data = *m_content;
    m_thin = asText(data.first(thinMagic.size())) == thinMagic;
    // GNU keeps names that do not fit into the header in one member.
    Bytes longNames;
    std::uint64_t position = magic.size();
    while(position + headerSize <= data.size())
    {
        const std::string_view header = asText(clip(data, position, headerSize));
        if(!header.ends_with("`\n"))
        {
            m_warnings.push_back(
                std::format("the header of the member at offset {:#x} is damaged", position));
            return true;
        }
        ArchiveMember member;
        member.offset = position;
        member.modificationTime = parseNumber<std::uint64_t>(header.substr(16, 12), 10);
        member.user = parseNumber<std::uint32_t>(header.substr(28, 6), 10);
        member.group = parseNumber<std::uint32_t>(header.substr(34, 6), 10);
        member.mode = parseNumber<std::uint32_t>(header.substr(40, 8), 8);
        member.size = parseNumber<std::uint64_t>(header.substr(48, 10), 10);
        std::string_view name = withoutSpaces(header.substr(0, 16));
        const bool special = name == "/" || name == "//" || name == "/SYM64/";
        const bool stored = !m_thin || special;
        member.content = stored ? clip(data, position + headerSize, member.size) : Bytes();
        if(stored && member.content.size() < member.size)
        {
            m_warnings.push_back(
                std::format("the member at offset {:#x} goes past the end of the archive", position));
        }
        // Members start at even offsets.
        position += headerSize + (stored ? member.size + member.size % 2 : 0);

        if(name == "//")
        {
            longNames = member.content;
            continue;
        }
        if(special)
        {
            readSymbols(member.content, name == "/" ? 4 : 8);
            continue;
        }
        constexpr std::string_view bsdLongName = "#1/";
        if(name.starts_with(bsdLongName))
        {
            // The name is in front of the content.
            const Bytes bytes =
                clip(member.content, 0, parseNumber<std::uint64_t>(name.substr(bsdLongName.size()), 10));
            member.content = member.content.subspan(bytes.size());
            member.size = member.content.size();
            name = asText(bytes);
            name = name.substr(0, name.find('\0'));
        }
        else if(name.starts_with('/'))
        {
            const auto start = parseNumber<std::uint64_t>(name.substr(1), 10);
            name = asText(clip(longNames, start, longNames.size()));
            name = name.substr(0, name.find('\n'));
            if(name.empty())
            {
                m_warnings.push_back(std::format("the member at offset {:#x} has no name", member.offset));
            }
        }
        if(name.starts_with("__.SYMDEF"))
        {
            readBsdSymbols(member.content, name.starts_with("__.SYMDEF_64") ? 8 : 4);
            continue;
        }
        member.name = name.ends_with('/') ? name.substr(0, name.size() - 1) : name;
        m_members.push_back(member);
    }
    if(position < data.size())
    {
        m_warnings.emplace_back("the archive is cut off");
    }
    return true;
}

/// The number of symbols, an offset for each of them, and then their names. All numbers are in big-endian
/// order.
void Archive::readSymbols(Bytes index, std::size_t numberSize)
{
    ByteReader reader(index, ByteOrder::Big, numberSize == 8 ? Class::Elf64 : Class::Elf32);
    if(reader.remaining() < numberSize)
    {
        return;
    }
    const std::uint64_t count = reader.word();
    if(count > reader.remaining() / numberSize)
    {
        m_warnings.emplace_back("the symbol index of the archive is damaged");
        return;
    }
    const Bytes names = index.subspan(static_cast<std::size_t>((count + 1) * numberSize));
    std::uint64_t position = 0;
    for(std::uint64_t i = 0; i < count; ++i)
    {
        const auto name = position < names.size() ? findString(names, position) : std::nullopt;
        if(!name)
        {
            m_warnings.emplace_back("the symbol index of the archive has too few names");
            return;
        }
        m_symbols.push_back({.name = *name, .member = reader.word()});
        position += name->size() + 1;
    }
}

/// The size of a list, pairs of a name and an offset, the size of the names, and then the names. The numbers
/// are in the order of the machine that made the archive, so the size has to tell which order makes sense.
void Archive::readBsdSymbols(Bytes index, std::size_t numberSize)
{
    const Class numbers = numberSize == 8 ? Class::Elf64 : Class::Elf32;
    for(const ByteOrder order : {ByteOrder::Little, ByteOrder::Big})
    {
        ByteReader reader(index, order, numbers);
        if(reader.remaining() < 2 * numberSize)
        {
            break;
        }
        const std::uint64_t size = reader.word();
        if(size % (2 * numberSize) != 0 || size > reader.remaining() - numberSize)
        {
            continue;
        }
        ByteReader pairs(reader.take(static_cast<std::size_t>(size)), order, numbers);
        const Bytes names = index.subspan(static_cast<std::size_t>(size) + 2 * numberSize);
        while(pairs.remaining() > 0)
        {
            const std::uint64_t name = pairs.word();
            const std::uint64_t member = pairs.word();
            m_symbols.push_back({.name = findString(names, name).value_or("<corrupt>"), .member = member});
        }
        return;
    }
    m_warnings.emplace_back("the symbol index of the archive is damaged");
}

const ArchiveMember* Archive::findMember(std::uint64_t offset) const
{
    // The members are in the order of their offsets.
    const auto member = std::ranges::lower_bound(m_members, offset, {}, &ArchiveMember::offset);
    return member != m_members.end() && member->offset == offset ? &*member : nullptr;
}

} // namespace elf
