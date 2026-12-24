#include "changed_file.h"
#include "decode_all.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    elf::ElfDecoder file;
    file.parse(changedFile({data, size}));
    decodeAll(file);
    return 0;
}
