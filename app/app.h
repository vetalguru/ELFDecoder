#pragma once

#include <istream>
#include <ostream>
#include <string>
#include <vector>

namespace app
{

/// Standard streams of the program, replaceable in tests.
struct Streams
{
    std::istream& in;
    std::ostream& out;
    std::ostream& err;
};

/// Runs the program with the arguments after its name. Returns the exit code: 0 if all files were decoded, 1
/// if one is damaged or cannot be read, 2 for wrong arguments.
int run(const std::vector<std::string>& arguments, const Streams& streams);

/// Version with the commit that the program was built from, like "1.0.0 (a1b2c3d)".
std::string versionText();

} // namespace app
