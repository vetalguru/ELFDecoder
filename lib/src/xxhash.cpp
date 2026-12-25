#include "xxhash.h"

#include <array>
#include <bit>

#include "byte_reader.h"

namespace elf
{

namespace
{

constexpr std::uint64_t prime1 = 0x9e3779b185ebca87;
constexpr std::uint64_t prime2 = 0xc2b2ae3d27d4eb4f;
constexpr std::uint64_t prime3 = 0x165667b19e3779f9;
constexpr std::uint64_t prime4 = 0x85ebca77c2b2ae63;
constexpr std::uint64_t prime5 = 0x27d4eb2f165667c5;

std::uint64_t mix(std::uint64_t sum, std::uint64_t input)
{
    return std::rotl(sum + input * prime2, 31) * prime1;
}

} // namespace

std::uint64_t xxHash64(Bytes data)
{
    ByteReader reader(data, ByteOrder::Little, Class::Elf64);
    std::uint64_t hash = prime5;
    constexpr std::size_t stripe = 32;
    if(data.size() >= stripe)
    {
        std::array<std::uint64_t, 4> sums{prime1 + prime2, prime2, 0, 0 - prime1};
        while(reader.remaining() >= stripe)
        {
            for(std::uint64_t& sum : sums)
            {
                sum = mix(sum, reader.u64());
            }
        }
        hash =
            std::rotl(sums[0], 1) + std::rotl(sums[1], 7) + std::rotl(sums[2], 12) + std::rotl(sums[3], 18);
        for(const std::uint64_t sum : sums)
        {
            hash = (hash ^ mix(0, sum)) * prime1 + prime4;
        }
    }
    hash += data.size();
    while(reader.remaining() >= 8)
    {
        hash = std::rotl(hash ^ mix(0, reader.u64()), 27) * prime1 + prime4;
    }
    if(reader.remaining() >= 4)
    {
        hash = std::rotl(hash ^ reader.u32() * prime1, 23) * prime2 + prime3;
    }
    while(reader.remaining() > 0)
    {
        hash = std::rotl(hash ^ reader.u8() * prime5, 11) * prime1;
    }
    hash = (hash ^ hash >> 33U) * prime2;
    hash = (hash ^ hash >> 29U) * prime3;
    return hash ^ hash >> 32U;
}

} // namespace elf
