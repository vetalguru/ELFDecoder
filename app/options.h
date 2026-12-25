#pragma once

#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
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
    bool functionArrays = false;
    bool attributes = false;
    /// For an archive: its members and its symbol index.
    bool archive = false;
    /// All of the above.
    bool all = false;
    /// Show the whole content of the file as characters.
    bool dump = false;
    /// Compare the file with the rules of the standard.
    bool check = false;
    /// Names or numbers of sections to show as hexadecimal bytes or as strings.
    std::vector<std::string> hexSections;
    std::vector<std::string> textSections;
    /// Kinds of debug information to show, like "lines", or "all".
    std::vector<std::string> debugParts;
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
