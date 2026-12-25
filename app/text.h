#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace app
{

/// Makes text from a file safe to show. A file can have a name in it that is a command for the terminal, or
/// that reverses the direction of the text after it.
///
/// Printable characters stay, others are shown as \xNN for each byte. A backslash is doubled.
std::string printable(std::string_view text);

/// The bytes as characters. Control characters are shown by their names, like [ESC], and a zero byte as a
/// dot.
std::string dumpText(std::string_view content);

/// Lines of 16 bytes: the address, the bytes in groups of four, and the characters.
std::string hexText(std::span<const std::uint8_t> bytes, std::uint64_t address);

} // namespace app
