#include "decode_all.h"

/// The input is the file.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    elf::ElfDecoder file;
    file.parse({data, data + size});
    decodeAll(file);
    return 0;
}
