#include "text.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>

namespace app
{

namespace
{

/// Length of the UTF-8 character at the start of the text if it can be shown as it is, otherwise 0.
std::size_t printableLength(std::string_view text)
{
    const auto byte = [&](std::size_t index)
    {
        return static_cast<std::uint8_t>(text[index]);
    };
    const std::uint8_t first = byte(0);
    if(first < 0x80)
    {
        return first >= 0x20 && first != 0x7f && first != '\\' ? 1 : 0;
    }
    // One bit for each byte of the character.
    const auto length = static_cast<std::size_t>(std::countl_one(first));
    if(first < 0xc2 || first > 0xf4 || text.size() < length)
    {
        return 0;
    }
    std::uint32_t code = first & (0x7fU >> length);
    for(std::size_t i = 1; i < length; ++i)
    {
        if((byte(i) & 0xc0U) != 0x80)
        {
            return 0;
        }
        code = code << 6U | (byte(i) & 0x3fU);
    }
    constexpr std::array<std::uint32_t, 5> smallest{0, 0, 0x80, 0x800, 0x10000};
    const auto between = [code](std::uint32_t low, std::uint32_t high)
    {
        return code >= low && code <= high;
    };
    const bool valid = code >= smallest.at(length) && code <= 0x10ffff && !between(0xd800, 0xdfff);
    // Control characters, line separators, and characters that are not seen or change the direction of the
    // text.
    const bool harmful = between(0x80, 0x9f) || code == 0xad || code == 0x61c || between(0x200b, 0x200f) ||
                         between(0x2028, 0x202e) || between(0x2060, 0x206f) || code == 0xfeff ||
                         between(0xfff9, 0xfffb) || between(0xe0000, 0xe007f);
    return valid && !harmful ? length : 0;
}

} // namespace

std::string printable(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    while(!text.empty())
    {
        const std::size_t length = printableLength(text);
        if(length != 0)
        {
            result += text.substr(0, length);
            text.remove_prefix(length);
            continue;
        }
        result +=
            text.front() == '\\' ? "\\\\" : std::format("\\x{:02x}", static_cast<std::uint8_t>(text.front()));
        text.remove_prefix(1);
    }
    return result;
}

std::string dumpText(std::string_view content)
{
    static constexpr std::array<std::string_view, 32> names{
        ".",     "[SOH]", "[STX]", "[ETX]", "[EOT]", "[ENQ]", "[ACK]", "[BEL]", "[BS]",  "[HT]",  "[LF]",
        "[VT]",  "[FF]",  "[CR]",  "[SO]",  "[SI]",  "[DLE]", "[DC1]", "[DC2]", "[DC3]", "[DC4]", "[NAK]",
        "[SYN]", "[ETB]", "[CAN]", "[EM]",  "[SUB]", "[ESC]", "[FS]",  "[GS]",  "[RS]",  "[US]"};
    std::string result;
    result.reserve(content.size() * 2);
    for(const char character : content)
    {
        const auto byte = static_cast<std::uint8_t>(character);
        if(byte < names.size())
        {
            result += names.at(byte);
        }
        else if(byte == 0x7f)
        {
            result += "[DEL]";
        }
        else
        {
            result += character;
        }
    }
    return result + "\n";
}

std::string hexText(std::span<const std::uint8_t> bytes, std::uint64_t address)
{
    constexpr std::size_t width = 16;
    std::string result;
    result.reserve((bytes.size() / width + 1) * 65);
    while(!bytes.empty())
    {
        const auto row = bytes.first(std::min(width, bytes.size()));
        std::string characters;
        result += std::format("  {:#010x} ", address);
        for(std::size_t i = 0; i < width; ++i)
        {
            result += i < row.size() ? std::format("{:02x}", row[i]) : "  ";
            result += i % 4 == 3 ? " " : "";
        }
        for(const std::uint8_t byte : row)
        {
            characters += byte >= 0x20 && byte < 0x7f ? static_cast<char>(byte) : '.';
        }
        result += characters + "\n";
        bytes = bytes.subspan(row.size());
        address += row.size();
    }
    return result;
}

} // namespace app
