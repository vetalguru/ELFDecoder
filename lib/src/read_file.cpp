#include <algorithm>
#include <array>
#include <cerrno>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "elfdecoder.h"

namespace elf
{

std::vector<std::uint8_t> readFile(const std::string& path)
try
{
    std::error_code problem;
    const std::filesystem::file_status status = std::filesystem::status(path, problem);
    if(!std::filesystem::exists(status))
    {
        throw ReadError(problem ? problem.message() : "No such file or directory");
    }
    if(std::filesystem::is_directory(status))
    {
        throw ReadError("Is a directory");
    }
    if(std::filesystem::is_character_file(status) || std::filesystem::is_block_file(status))
    {
        throw ReadError("Is a device");
    }

    errno = 0;
    std::ifstream file(path, std::ios::binary);
    if(!file)
    {
        throw ReadError(std::generic_category().message(errno));
    }
    std::vector<std::uint8_t> content;
    // Only a hint: a pipe has no size, and a file can grow. It also refuses a file that is too large before
    // reading it.
    const std::uintmax_t size = std::filesystem::file_size(path, problem);
    if(!problem)
    {
        content.reserve(static_cast<std::size_t>(std::min<std::uintmax_t>(size, content.max_size())));
    }
    std::array<char, 65536> buffer{};
    while(file.read(buffer.data(), buffer.size()), file.gcount() > 0)
    {
        content.insert(content.end(), buffer.begin(), buffer.begin() + file.gcount());
    }
    if(file.bad())
    {
        throw ReadError("Cannot read the file");
    }
    return content;
}
catch(const ReadError&)
{
    throw;
}
catch(const std::exception&)
{
    // std::bad_alloc, or std::length_error if it does not even fit into the address space.
    throw ReadError("The file is too large");
}

} // namespace elf
