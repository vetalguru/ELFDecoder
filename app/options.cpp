#include "options.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

namespace app
{

namespace
{

/// Whether "--all" shows this part too.
enum class InAll : std::uint8_t
{
    No,
    Yes,
};

struct Option
{
    char letter;
    std::string_view name;
    std::string_view help;
    /// What to switch on, if the option has no value.
    bool Options::*member = nullptr;
    InAll inAll = InAll::No;
    /// Where to put the value of an option that has one.
    std::vector<std::string> Options::*values = nullptr;
    std::string_view valueName;
};

constexpr auto allOptions = std::to_array<Option>({
    {'h', "header", "ELF header; the default if nothing is chosen", &Options::header, InAll::Yes},
    {'l', "segments", "program headers and the sections in them", &Options::segments, InAll::Yes},
    {'S', "sections", "section headers", &Options::sections, InAll::Yes},
    {'g', "groups", "section groups", &Options::groups, InAll::Yes},
    {'s', "symbols", "symbol tables", &Options::symbols, InAll::Yes},
    {'d', "dynamic", "dynamic section: needed libraries, search paths, flags", &Options::dynamic, InAll::Yes},
    {'r', "relocations", "relocations", &Options::relocations, InAll::Yes},
    {'n', "notes", "notes: build ID, ABI, package metadata", &Options::notes, InAll::Yes},
    {'I', "hash", "symbol hash tables", &Options::hashes, InAll::Yes},
    {'i', "init", "functions called at the start and at the end", &Options::functionArrays, InAll::Yes},
    {'A', "attributes", "what the compiler says about the code: processor, ABI", &Options::attributes,
     InAll::Yes},
    {'a', "all", "all of the above", &Options::all},
    {.letter = 'x',
     .name = "hex",
     .help = "a section as hexadecimal bytes, unpacked if it is compressed",
     .values = &Options::hexSections,
     .valueName = "section"},
    {.letter = 'p',
     .name = "strings",
     .help = "the strings in a section, unpacked if it is compressed",
     .values = &Options::textSections,
     .valueName = "section"},
    {.letter = 'w',
     .name = "debug",
     .help = "a kind of debug information, see below",
     .values = &Options::debugParts,
     .valueName = "kind"},
    {'t', "archive", "for a static library: its members and its symbol index", &Options::archive},
    {'C', "check", "rules of the standard that the file does not follow", &Options::check},
    {'c', "dump", "the whole file as characters, control characters by their names", &Options::dump},
    {'H', "help", "this help", &Options::help},
    {'V', "version", "version of the program", &Options::version},
});

constexpr auto partNames = std::to_array<std::string_view>(
    {"all", "info", "lines", "frames", "ranges", "locations", "macros", "names", "addresses", "units"});

/// Goes through the arguments one after another.
class Parser
{
public:
    explicit Parser(const std::vector<std::string>& arguments)
        : m_arguments(arguments)
    {
    }

    Options parse()
    {
        bool onlyFiles = false;
        while(m_next < m_arguments.size())
        {
            const std::string& argument = m_arguments[m_next++];
            if(onlyFiles || argument == "-" || !argument.starts_with('-'))
            {
                m_options.files.push_back(argument);
            }
            else if(argument == "--")
            {
                onlyFiles = true;
            }
            else if(argument.starts_with("--"))
            {
                parseLong(argument);
            }
            else
            {
                parseShort(argument);
            }
        }
        return std::move(m_options);
    }

private:
    /// "--name", "--name=value" or "--name value".
    void parseLong(const std::string& argument)
    {
        const std::size_t end = argument.find('=');
        const std::string name = argument.substr(0, end);
        const Option& option = find(name,
                                    [&](const Option& candidate)
                                    {
                                        return candidate.name == std::string_view(name).substr(2);
                                    });
        const bool withValue = end != std::string::npos;
        if(withValue && option.values == nullptr)
        {
            throw UsageError(std::format("option \"{}\" has no value", name));
        }
        enable(option, name, withValue ? std::optional(argument.substr(end + 1)) : std::nullopt);
    }

    /// "-abc", "-xvalue" or "-x value".
    void parseShort(const std::string& argument)
    {
        for(std::size_t i = 1; i < argument.size(); ++i)
        {
            const std::string name = std::string("-") + argument[i];
            const Option& option = find(name,
                                        [&](const Option& candidate)
                                        {
                                            return candidate.letter == argument[i];
                                        });
            const bool withValue = option.values != nullptr && i + 1 < argument.size();
            enable(option, name, withValue ? std::optional(argument.substr(i + 1)) : std::nullopt);
            if(withValue)
            {
                return;
            }
        }
    }

    template <typename Predicate>
    static const Option& find(const std::string& name, Predicate matches)
    {
        const auto* const option = std::ranges::find_if(allOptions, matches);
        if(option == allOptions.end())
        {
            throw UsageError(std::format("unknown option \"{}\"", name));
        }
        return *option;
    }

    void enable(const Option& option, const std::string& name, const std::optional<std::string>& value)
    {
        if(option.member != nullptr)
        {
            m_options.*option.member = true;
            return;
        }
        if(!value && m_next == m_arguments.size())
        {
            throw UsageError(std::format("option \"{}\" needs a value", name));
        }
        (m_options.*option.values).push_back(value ? *value : m_arguments[m_next++]);
    }

    const std::vector<std::string>& m_arguments;
    std::size_t m_next = 0;
    Options m_options;
};

} // namespace

Options parseOptions(const std::vector<std::string>& arguments)
{
    Options options = Parser(arguments).parse();
    if(options.files.empty() && !options.help && !options.version)
    {
        throw UsageError("no file to decode");
    }
    bool nothing = true;
    for(const Option& option : allOptions)
    {
        if(option.member != nullptr)
        {
            options.*option.member |= options.all && option.inAll == InAll::Yes;
            nothing = nothing && !(options.*option.member);
        }
        else
        {
            nothing = nothing && (options.*option.values).empty();
        }
    }
    options.header |= nothing;
    for(const std::string& part : options.debugParts)
    {
        if(std::ranges::find(partNames, part) == partNames.end())
        {
            throw UsageError(std::format("there is no debug information \"{}\"", part));
        }
    }
    return options;
}

std::string helpText()
{
    std::string text = "Usage: ELFDecoder [options] <file>...\n\n"
                       "Shows what is in ELF files. \"-\" stands for the standard input.\n\n";
    for(const Option& option : allOptions)
    {
        const std::string value = option.values != nullptr ? std::format("=<{}>", option.valueName) : "";
        const std::string name = std::string(option.name) + value;
        text += std::format("  -{}, --{:<18} {}\n", option.letter, name, option.help);
    }
    text += "\nA section is given by its name or its number.\n\nKinds of debug information:";
    for(const std::string_view part : partNames)
    {
        text += " " + std::string(part);
    }
    text += ".\n"
            "\nThe exit code is 0 if everything was decoded, 1 if a file is damaged, cannot be read, or\n"
            "does not follow the rules with --check, and 2 if the arguments are wrong.\n";
    return text;
}

} // namespace app
