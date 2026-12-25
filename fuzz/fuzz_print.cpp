#include "changed_file.h"
#include "printed.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    static const auto files = readFiles(ELFDECODER_TEST_DATA);
    elf::ElfDecoder file;
    file.parse(changedFile(files, {data, size}));
    printSafely(file, {"--all", "--check", "-"});
    return 0;
}
