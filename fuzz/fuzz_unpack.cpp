#include "unpack.h"

/// The first byte chooses the format, the next two give the size, the rest is packed data.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    if(size < 3)
    {
        return 0;
    }
    const elf::Bytes packed = elf::Bytes(data, size).subspan(3);
    const std::size_t unpackedSize = std::size_t{data[1]} << 8U | data[2];
    try
    {
        data[0] % 2 == 0 ? elf::unpackZlib(packed, unpackedSize) : elf::unpackZstd(packed, unpackedSize);
    }
    catch(const elf::UnpackError&)
    {
        return 0;
    }
    return 0;
}
