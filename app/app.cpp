#include "app.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <format>
#include <iterator>
#include <string_view>

#include "build_version.h"
#include "elfdecoder.h"
#include "options.h"
#include "printer.h"
#include "text.h"

namespace app
{

namespace
{

/// Shows one file. Returns false if it could not be decoded completely.
bool show(const std::string& path, const Options& options, const Streams& streams)
{
    const bool standardInput = path == "-";
    const std::string name = standardInput ? "standard input" : printable(path);
    elf::ElfDecoder file;
    if(standardInput)
    {
        file.parse({std::istreambuf_iterator<char>(streams.in), std::istreambuf_iterator<char>()});
    }
    else
    {
        file.open(path);
    }
    if(!file.isParsed())
    {
        streams.err << std::format("ELFDecoder: {}: {}\n", name, file.error());
        return false;
    }

    if(options.files.size() > 1)
    {
        streams.out << (path == options.files.front() ? "" : "\n") << "File: " << name << '\n';
    }
    elf::Warnings warnings = file.warnings();
    print(file, options, streams.out, warnings);
    // The same table can be needed for several parts.
    std::ranges::sort(warnings);
    const auto repeated = std::ranges::unique(warnings);
    warnings.erase(repeated.begin(), repeated.end());
    for(const std::string& warning : warnings)
    {
        streams.err << std::format("ELFDecoder: {}: {}\n", name, printable(warning));
    }
    return warnings.empty();
}

} // namespace

std::string versionText()
{
    const std::string_view commit = ELFDECODER_COMMIT;
    // cppcheck-suppress knownConditionTrueFalse ; it depends on where the sources came from
    return ELFDECODER_VERSION + (commit.empty() ? "" : std::format(" ({})", commit));
}

int run(const std::vector<std::string>& arguments, const Streams& streams)
{
    try
    {
        const Options options = parseOptions(arguments);
        if(options.help || options.version)
        {
            streams.out << (options.help ? helpText() : "ELFDecoder " + versionText() + "\n");
            return 0;
        }
        bool complete = true;
        for(const std::string& path : options.files)
        {
            complete = show(path, options, streams) && complete;
        }
        if(!streams.out.flush())
        {
            streams.err << "ELFDecoder: cannot write the output\n";
            return 1;
        }
        return complete ? 0 : 1;
    }
    catch(const UsageError& problem)
    {
        streams.err << "ELFDecoder: " << printable(problem.what()) << "\nSee ELFDecoder --help\n";
        return 2;
    }
    catch(const std::exception& problem)
    {
        streams.err << "ELFDecoder: " << problem.what() << '\n';
        return 1;
    }
}

} // namespace app
