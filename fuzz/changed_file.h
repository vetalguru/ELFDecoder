#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

/// Real files that the tests have.
inline std::vector<std::vector<std::uint8_t>> readFiles(const std::filesystem::path& directory)
{
    std::vector<std::filesystem::path> paths;
    for(const auto& entry : std::filesystem::directory_iterator(directory))
    {
        if(entry.is_regular_file() && entry.path().extension() != ".txt")
        {
            paths.push_back(entry.path());
        }
    }
    std::ranges::sort(paths);
    std::vector<std::vector<std::uint8_t>> files;
    for(const auto& path : paths)
    {
        std::ifstream file(path, std::ios::binary);
        files.emplace_back(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    return files;
}

/// Takes the input as a list of changes to a real file: this reaches deeper than bytes from nothing.
///
/// The first byte chooses the file, then each change has two bytes for the place, one for the number of bytes
/// to write, and the bytes.
inline std::vector<std::uint8_t> changedFile(const std::vector<std::vector<std::uint8_t>>& files,
                                             std::span<const std::uint8_t> input)
{
    if(input.empty())
    {
        return {};
    }
    std::vector<std::uint8_t> content = files[input[0] % files.size()];
    input = input.subspan(1);
    while(input.size() > 3)
    {
        const std::size_t place = (std::size_t{input[0]} << 8U | input[1]) % content.size();
        const std::size_t count =
            std::min({std::size_t{input[2]} % 9, input.size() - 3, content.size() - place});
        std::ranges::copy(input.subspan(3, count), content.begin() + static_cast<std::ptrdiff_t>(place));
        input = input.subspan(3 + count);
    }
    return content;
}
