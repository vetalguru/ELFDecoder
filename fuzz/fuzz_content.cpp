#include <cstdlib>

#include "decode_all.h"
#include "elfarchive.h"

/// The input is the file, or an archive.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    elf::ElfDecoder file;
    file.parse({data, data + size});
    decodeAll(file);
    elf::Archive archive;
    archive.parse({data, data + size});
    for(const elf::ArchiveMember& member : archive.members())
    {
        file.parse({member.content.begin(), member.content.end()});
        decodeAll(file);
    }
    std::size_t found = 0;
    for(const elf::ArchiveSymbol& symbol : archive.symbols())
    {
        found += archive.findMember(symbol.member) != nullptr ? 1U : 0U;
    }
    if(found > archive.symbols().size())
    {
        std::abort();
    }
    return 0;
}
