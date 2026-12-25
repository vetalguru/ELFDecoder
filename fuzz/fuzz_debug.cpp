#include "changed_file.h"
#include "printed.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    static const auto files = readFiles(ELFDECODER_TEST_DATA "/debug");
    elf::ElfDecoder file;
    file.parse(changedFile(files, {data, size}));
    printSafely(file, {"--debug=all", "-"});
    return 0;
}
