#include "app.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

#include "build_version.h"
#include "elfarchive.h"
#include "elfdecoder.h"
#include "options.h"
#include "printer.h"
#include "text.h"

namespace app
{

namespace
{

/// The whole content of a file. Throws std::runtime_error.
std::vector<std::uint8_t> readAll(const std::string& path, std::istream& in)
{
    return path == "-" ? std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in),
                                                   std::istreambuf_iterator<char>())
                       : elf::readFile(path);
}

/// Shows files one after another.
class Viewer
{
public:
    Viewer(const Options& options, const Streams& streams)
        : m_options(options)
        , m_streams(streams)
    {
    }

    /// Shows one file, or every file in an archive.
    void show(const std::string& path)
    {
        const std::string name = path == "-" ? "standard input" : printable(path);
        try
        {
            std::vector<std::uint8_t> content = readAll(path, m_streams.in);
            if(elf::Archive::isArchive(content))
            {
                showArchive(name, std::move(content));
            }
            else if(m_options.archive)
            {
                report(name, "Not a static library");
            }
            else
            {
                showFile(name, std::move(content), m_options.files.size() > 1);
            }
        }
        catch(const elf::ReadError& problem)
        {
            report(name, problem.what());
        }
    }

    /// Whether everything could be decoded.
    [[nodiscard]] bool isComplete() const { return m_complete; }

private:
    void report(const std::string& name, const std::string& problem)
    {
        m_streams.err << std::format("ELFDecoder: {}: {}\n", name, printable(problem));
        m_complete = false;
    }

    void showName(const std::string& name)
    {
        m_streams.out << (m_first ? "" : "\n") << "File: " << name << '\n';
        m_first = false;
    }

    void showFile(const std::string& name, std::vector<std::uint8_t> content, bool withName)
    {
        elf::ElfDecoder file;
        if(!file.parse(std::move(content)))
        {
            report(name, file.error());
            return;
        }
        if(withName)
        {
            showName(name);
        }
        elf::Warnings warnings = file.warnings();
        m_complete = print(file, m_options, m_streams.out, warnings) && m_complete;
        // The same table can be needed for several parts.
        std::ranges::sort(warnings);
        const auto repeated = std::ranges::unique(warnings);
        warnings.erase(repeated.begin(), repeated.end());
        for(const std::string& warning : warnings)
        {
            report(name, warning);
        }
    }

    void showArchive(const std::string& name, std::vector<std::uint8_t> content)
    {
        elf::Archive archive;
        archive.parse(std::move(content));
        for(const std::string& warning : archive.warnings())
        {
            report(name, warning);
        }
        if(m_options.archive)
        {
            if(m_options.files.size() > 1)
            {
                showName(name);
            }
            printArchive(archive, m_streams.out);
            m_first = false;
        }
        if(!showsParts(m_options))
        {
            return;
        }
        if(archive.isThin())
        {
            report(name, "a thin archive has only the names of its files, decode them instead");
            return;
        }
        for(const elf::ArchiveMember& member : archive.members())
        {
            showFile(std::format("{}({})", name, printable(member.name)),
                     {member.content.begin(), member.content.end()}, true);
        }
    }

    const Options& m_options;
    const Streams& m_streams;
    bool m_first = true;
    bool m_complete = true;
};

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
        Viewer viewer(options, streams);
        for(const std::string& path : options.files)
        {
            viewer.show(path);
        }
        if(!streams.out.flush())
        {
            streams.err << "ELFDecoder: cannot write the output\n";
            return 1;
        }
        return viewer.isComplete() ? 0 : 1;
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
