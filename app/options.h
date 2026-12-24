#pragma once

#include <stdexcept>
#include <string>
#include <vector>

namespace app
{

struct Options
{
    bool header = false;
    bool segments = false;
    bool sections = false;
    bool groups = false;
    bool symbols = false;
    bool dynamic = false;
    bool relocations = false;
    bool notes = false;
    bool hashes = false;
    /// Show the whole content of the file as characters.
    bool dump = false;
    bool help = false;
    bool version = false;
    /// "-" is the standard input.
    std::vector<std::string> files;
};

/// Wrong arguments. The text is for the user.
class UsageError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/// Parses the arguments after the program name. Throws UsageError.
Options parseOptions(const std::vector<std::string>& arguments);

/// Text for --help.
std::string helpText();

} // namespace app
