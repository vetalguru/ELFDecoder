#include "unpack.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <functional>
#include <iterator>

#include "elf_builder.h"
#include "xxhash.h"

using elf::UnpackError;
using elf::unpackZlib;
using elf::unpackZstd;

namespace
{

// The same data as in tools/make_packed_files.py.

std::vector<std::uint32_t> numberList(std::size_t count, std::uint32_t seed)
{
    std::vector<std::uint32_t> numbers(count);
    for(std::uint32_t& number : numbers)
    {
        seed = (seed * 1103515245U + 12345U) % 0x80000000U;
        number = seed >> 16U;
    }
    return numbers;
}

Content makeText(std::size_t size, std::uint32_t seed)
{
    constexpr std::string_view letters = "etaoinshr ldcumfpgwybvk\n";
    Content result;
    for(const std::uint32_t number : numberList(size, seed))
    {
        result.push_back(static_cast<std::uint8_t>(letters[std::min(number % 24, number / 24 % 24)]));
    }
    return result;
}

Content makeNoise(std::size_t size, std::uint32_t seed)
{
    Content result;
    for(const std::uint32_t number : numberList(size, seed))
    {
        result.push_back(static_cast<std::uint8_t>(number));
    }
    return result;
}

Content makeRepeated(std::size_t size, std::uint32_t seed)
{
    const Content piece = makeText(400, seed);
    Content result;
    for(const std::uint32_t number : numberList(size, seed + 1))
    {
        if(result.size() >= size)
        {
            break;
        }
        const elf::Bytes part = elf::Bytes(piece).subspan(number % 300, number / 300 % 90 + 4);
        result.insert(result.end(), part.begin(), part.end());
    }
    result.resize(size);
    return result;
}

struct Packed
{
    std::string name;
    std::function<Content()> make;
};

Content read(const std::string& name)
{
    std::ifstream file(ELFDECODER_TEST_DATA "/packed/" + name, std::ios::binary);
    EXPECT_TRUE(file) << name;
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

Content unpack(const std::string& name, elf::Bytes data, std::size_t size)
{
    return name.ends_with(".zlib") ? unpackZlib(data, size) : unpackZstd(data, size);
}

class PackedFiles : public testing::TestWithParam<Packed>
{
};

std::string reason(const std::function<Content(elf::Bytes, std::size_t)>& function, const Content& data,
                   std::size_t size = 100)
{
    try
    {
        function(data, size);
    }
    catch(const UnpackError& problem)
    {
        return problem.what();
    }
    return "none";
}

std::string zlibReason(const Content& data, std::size_t size = 100)
{
    Content whole{0x78, 0x9c};
    whole.insert(whole.end(), data.begin(), data.end());
    return reason(unpackZlib, whole, size);
}

/// The reason for a frame without a size and a checksum, with the given blocks.
std::string zstdReason(const Content& blocks, std::size_t size = 100)
{
    Content whole{0x28, 0xb5, 0x2f, 0xfd, 0, 0};
    whole.insert(whole.end(), blocks.begin(), blocks.end());
    return reason(unpackZstd, whole, size);
}

/// The last block of a frame, a compressed one.
Content block(const Content& data)
{
    const std::size_t header = data.size() << 3U | 5U;
    Content result{static_cast<std::uint8_t>(header), static_cast<std::uint8_t>(header >> 8U), 0};
    result.insert(result.end(), data.begin(), data.end());
    return result;
}

} // namespace

INSTANTIATE_TEST_SUITE_P(Files, PackedFiles,
                         testing::Values(Packed{"empty.zlib",
                                                []
                                                {
                                                    return Content();
                                                }},
                                         Packed{"stored.zlib",
                                                []
                                                {
                                                    return makeNoise(3000, 1);
                                                }},
                                         Packed{"fixed.zlib",
                                                []
                                                {
                                                    return makeText(3000, 2);
                                                }},
                                         Packed{"text.zlib",
                                                []
                                                {
                                                    return makeText(20000, 3);
                                                }},
                                         Packed{"repeated.zlib",
                                                []
                                                {
                                                    return makeRepeated(50000, 4);
                                                }},
                                         Packed{"zeros.zlib",
                                                []
                                                {
                                                    return Content(100000);
                                                }},
                                         Packed{"empty.zst",
                                                []
                                                {
                                                    return Content();
                                                }},
                                         Packed{"short.zst",
                                                []
                                                {
                                                    return makeText(10, 5);
                                                }},
                                         Packed{"noise.zst",
                                                []
                                                {
                                                    return makeNoise(3000, 6);
                                                }},
                                         Packed{"text.zst",
                                                []
                                                {
                                                    return makeText(20000, 7);
                                                }},
                                         Packed{"small-text.zst",
                                                []
                                                {
                                                    return makeText(300, 8);
                                                }},
                                         Packed{"repeated.zst",
                                                []
                                                {
                                                    return makeRepeated(300000, 9);
                                                }},
                                         Packed{"fast.zst",
                                                []
                                                {
                                                    return makeRepeated(300000, 10);
                                                }},
                                         Packed{"zeros.zst",
                                                []
                                                {
                                                    return Content(200000);
                                                }}),
                         [](const auto& file)
                         {
                             std::string name = file.param.name;
                             std::ranges::replace_if(
                                 name,
                                 [](char c)
                                 {
                                     return c == '.' || c == '-';
                                 },
                                 '_');
                             return name;
                         });

TEST_P(PackedFiles, Unpacks)
{
    const Content expected = GetParam().make();
    // Not EXPECT_EQ, which would print all of it.
    EXPECT_TRUE(unpack(GetParam().name, read(GetParam().name), expected.size()) == expected);
}

TEST_P(PackedFiles, WrongSize)
{
    const Content data = read(GetParam().name);
    const std::size_t size = GetParam().make().size();
    EXPECT_THROW(unpack(GetParam().name, data, size + 1), UnpackError);
    if(size != 0)
    {
        EXPECT_THROW(unpack(GetParam().name, data, size - 1), UnpackError);
    }
}

TEST_P(PackedFiles, CutOff)
{
    const Content data = read(GetParam().name);
    const std::size_t size = GetParam().make().size();
    const std::size_t step = data.size() / 50 + 1;
    for(std::size_t length = 0; length < data.size(); length += step)
    {
        EXPECT_THROW(unpack(GetParam().name, elf::Bytes(data).first(length), size), UnpackError) << length;
    }
}

/// Damaged data is found by the checksum at the latest. Without one it can give another result of the same
/// size.
TEST_P(PackedFiles, Damaged)
{
    const Content data = read(GetParam().name);
    const Content expected = GetParam().make();
    const std::size_t step = data.size() / 50 + 1;
    for(std::size_t i = 0; i < data.size(); i += step)
    {
        for(const std::uint8_t change : std::array<std::uint8_t, 4>{0x01, 0x10, 0x80, 0xff})
        {
            Content damaged = data;
            damaged[i] ^= change;
            try
            {
                EXPECT_EQ(unpack(GetParam().name, damaged, expected.size()).size(), expected.size());
            }
            catch(const UnpackError&)
            {
                continue;
            }
        }
    }
}

TEST(Zlib, Damaged)
{
    EXPECT_EQ(reason(unpackZlib, {0x79, 0x9c}), "it has no zlib header");
    EXPECT_EQ(reason(unpackZlib, {0x78, 0x9d}), "it has no zlib header");
    EXPECT_EQ(reason(unpackZlib, {0x78, 0xbb}), "it has no zlib header");
    EXPECT_EQ(zlibReason({0x07}), "it has a block of a wrong type");
    EXPECT_EQ(zlibReason({0x01, 1, 0, 0, 0}), "it has a wrong size of a block");
    EXPECT_EQ(zlibReason({0x01, 0, 0, 0xff, 0xff, 0, 0, 0, 2}, 0), "its checksum is wrong");
    // The fixed codes 286 and 30 stand for nothing, and a distance cannot lead before the start.
    EXPECT_EQ(zlibReason({0x1b, 0x03}), "it has a wrong length");
    EXPECT_EQ(zlibReason({0x03, 0x3e, 0, 0}), "it has a wrong code");
    EXPECT_EQ(zlibReason({0x03, 0x02, 0, 0}), "it refers to data before its start");
}

namespace
{

/// Writes bits from the lowest one of each byte up.
struct Bits
{
    Content bytes;
    std::size_t count = 0;

    /// Bits as text, the first one first.
    Bits& add(std::string_view bits)
    {
        for(const char bit : bits)
        {
            if(count % 8 == 0)
            {
                bytes.push_back(0);
            }
            bytes.back() |= static_cast<std::uint8_t>((bit == '1' ? 1U : 0U) << (count % 8));
            ++count;
        }
        return *this;
    }
};

} // namespace

/// Codes in the data itself, with mistakes that no compressor makes.
TEST(Zlib, WrongCodes)
{
    // The last block, with 257 or 258 lengths of literals, 32 of distances, and the lengths of the code for
    // lengths in the order 16, 17, 18, 0, 8, ...
    Bits repeats;
    repeats
        .add("1"
             "01"
             "00000"
             "00000"
             "0000")
        .add("100"
             "000"
             "000"
             "100")
        .add("1"
             "00");
    EXPECT_EQ(zlibReason(repeats.bytes), "it repeats a code length before the first one");

    // 1 takes the bit 0, 0 takes 10 and 18, which stands for 11 and more zeros, takes 11.
    Bits distance;
    distance
        .add("1"
             "01"
             "10000"
             "11111"
             "0111")
        .add("000"
             "000"
             "010"
             "010");
    for(int i = 0; i < 13; ++i)
    {
        distance.add("000");
    }
    distance.add("100");
    distance.add("0")
        .add("11"
             "1111111")
        .add("11"
             "1101011")
        .add("0")
        .add("11"
             "1100100")
        .add("0")
        .add("10");
    // The literal 257, a length of 3, then the distance 30.
    distance.add("1"
                 "0"
                 "0000000000000000");
    EXPECT_EQ(zlibReason(distance.bytes), "it has a wrong distance");
}

TEST(Zstd, Damaged)
{
    EXPECT_EQ(reason(unpackZstd, {1, 2, 3, 4}), "it has no Zstandard header");
    EXPECT_EQ(reason(unpackZstd, {0x28, 0xb5, 0x2f, 0xfd, 1, 0, 9}), "it needs a dictionary");
    EXPECT_EQ(zstdReason({7, 0, 0}), "it has a block of a wrong type");
    EXPECT_EQ(zstdReason({0xff, 0xff, 0xff}), "it has a block that is too large");
    EXPECT_EQ(zstdReason(block({})), "it is cut off");
    EXPECT_EQ(zstdReason(block({3, 0, 0})), "it uses a Huffman code again before the first one");
    // Three literals and a sequence.
    EXPECT_EQ(zstdReason(block({0x18, 1, 2, 3, 1, 0xfc})), "it uses a table again before the first one");
    EXPECT_EQ(zstdReason(block({0x18, 1, 2, 3, 1, 0x54, 99})), "it has a wrong code of a sequence");
    EXPECT_EQ(zstdReason(block({0x18, 1, 2, 3, 1, 0x80, 0x0f})), "it has a table that is too large");
    EXPECT_EQ(zstdReason(block({0x18, 1, 2, 3, 1, 0})), "a stream in it has no end mark");
    // No literals and a number of sequences of three bytes.
    EXPECT_EQ(zstdReason(block({0, 0xff, 0, 0, 0, 0})), "a stream in it has no end mark");
    // Weights of a Huffman code that never end, and a table of only zeros for them.
    EXPECT_EQ(zstdReason(block({0x32, 0x40, 1, 4, 0xf0, 3, 0, 4})), "it has too many Huffman weights");
    EXPECT_EQ(zstdReason(block({0x32, 0xc0, 1, 6, 0x10, 0xfe, 0xff, 0xff, 0xff, 0xff})),
              "it has a wrong table");
}

/// Parts that the usual compressors do not write for such small data.
TEST(Zstd, RareForms)
{
    // Skipped data, then a frame with a raw block and one byte repeated.
    const Content skipped{0x5a, 0x2a, 0x4d, 0x18, 2, 0, 0, 0, 9, 9};
    const Content frame{0x28, 0xb5, 0x2f, 0xfd, 0, 0, 16, 0, 0, 'a', 'b', 27, 0, 0, 'c'};
    EXPECT_EQ(unpackZstd(join({skipped, frame, skipped}), 5), bytes("abccc"));
    // Literals that repeat one byte, with a size of 1, 2 and 3 bytes, and no sequences.
    const auto repeated = [](const Content& header)
    {
        return join({{0x28, 0xb5, 0x2f, 0xfd, 0, 0}, block(join({header, {'x', 0}}))});
    };
    EXPECT_EQ(unpackZstd(repeated({5U << 3U | 1U}), 5), Content(5, 'x'));
    EXPECT_EQ(unpackZstd(repeated({5U << 4U | 5U, 1}), 21), Content(21, 'x'));
    EXPECT_EQ(unpackZstd(repeated({5U << 4U | 13U, 0, 1}), 4101), Content(4101, 'x'));
    // A Huffman code with weights that are not packed: the bytes 0 and 1 take one bit each.
    const Content direct = block({0x32, 0xc0, 0, 0x80, 0x10, 0x0d, 0});
    EXPECT_EQ(unpackZstd(join({{0x28, 0xb5, 0x2f, 0xfd, 0, 0}, direct}), 3), (Content{1, 0, 1}));
}

TEST(XxHash, KnownValues)
{
    EXPECT_EQ(elf::xxHash64({}), 0xef46db3751d8e999U);
    EXPECT_EQ(elf::xxHash64(bytes("abc")), 0x44bc2cf5ad770999U);
}
