#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include "elfdecoder.h"
#include "options.h"
#include "printer.h"

/// Whatever is in a file, the text must be safe for a terminal.
inline void printSafely(const elf::ElfDecoder& file, const std::vector<std::string>& options)
{
    std::ostringstream out;
    elf::Warnings warnings;
    app::print(file, app::parseOptions(options), out, warnings);
    const std::string text = out.str();
    const bool safe = std::ranges::none_of(text,
                                           [](char character)
                                           {
                                               const auto byte = static_cast<std::uint8_t>(character);
                                               return (byte < 0x20 && character != '\n') || byte == 0x7f;
                                           });
    if(!safe)
    {
        std::abort();
    }
}
