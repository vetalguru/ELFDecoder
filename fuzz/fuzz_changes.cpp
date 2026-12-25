#include "changed_file.h"
#include "decode_all.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    static const auto files = readFiles(ELFDECODER_TEST_DATA);
    elf::ElfDecoder file;
    file.parse(changedFile(files, {data, size}));
    decodeAll(file);
    return 0;
}
