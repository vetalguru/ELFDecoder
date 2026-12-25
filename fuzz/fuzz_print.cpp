#include <algorithm>
#include <cstdlib>
#include <sstream>

#include "changed_file.h"
#include "elfdecoder.h"
#include "options.h"
#include "printer.h"

/// Whatever is in a file, the text must be safe for a terminal.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    elf::ElfDecoder file;
    file.parse(changedFile({data, size}));
    std::ostringstream out;
    elf::Warnings warnings;
    app::print(file, app::parseOptions({"--all", "--check", "-"}), out, warnings);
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
    return 0;
}
