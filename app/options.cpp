#include "options.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

namespace app
{

namespace
{

struct Option
{
    char letter;
    std::string_view name;
    std::string_view help;
    /// What to switch on.
    std::vector<bool Options::*> members;
};

const std::vector<Option>& allOptions()
{
    static const std::vector<Option> options{
        {'h', "header", "ELF header; the default if nothing is chosen", {&Options::header}},
        {'l', "segments", "program headers", {&Options::segments}},
        {'S', "sections", "section headers", {&Options::sections}},
        {'g', "groups", "section groups", {&Options::groups}},
        {'s', "symbols", "symbol tables", {&Options::symbols}},
        {'d', "dynamic", "dynamic section: needed libraries, search paths, flags", {&Options::dynamic}},
        {'r', "relocations", "relocations", {&Options::relocations}},
        {'n', "notes", "notes: build ID, ABI, package metadata", {&Options::notes}},
        {'I', "hash", "symbol hash tables", {&Options::hashes}},
        {'a',
         "all",
         "all of the above",
         {&Options::header, &Options::segments, &Options::sections, &Options::groups, &Options::symbols,
          &Options::dynamic, &Options::relocations, &Options::notes, &Options::hashes}},
        {'c', "dump", "the whole file as characters, control characters by their names", {&Options::dump}},
        {'H', "help", "this help", {&Options::help}},
        {'V', "version", "version of the program", {&Options::version}},
    };
    return options;
}

template <typename Predicate>
void enable(Options& options, const std::string& argument, Predicate matches)
{
    const auto option = std::ranges::find_if(allOptions(), matches);
    if(option == allOptions().end())
    {
        throw UsageError(std::format("unknown option \"{}\"", argument));
    }
    for(const auto member : option->members)
    {
        options.*member = true;
    }
}

} // namespace

Options parseOptions(const std::vector<std::string>& arguments)
{
    Options options;
    bool onlyFiles = false;
    for(const std::string& argument : arguments)
    {
        if(onlyFiles || argument == "-" || !argument.starts_with('-'))
        {
            options.files.push_back(argument);
        }
        else if(argument == "--")
        {
            onlyFiles = true;
        }
        else if(argument.starts_with("--"))
        {
            enable(options, argument,
                   [name = std::string_view(argument).substr(2)](const Option& option)
                   {
                       return option.name == name;
                   });
        }
        else
        {
            for(const char letter : std::string_view(argument).substr(1))
            {
                enable(options, std::string("-") + letter,
                       [letter](const Option& option)
                       {
                           return option.letter == letter;
                       });
            }
        }
    }
    if(options.files.empty() && !options.help && !options.version)
    {
        throw UsageError("no file to decode");
    }
    constexpr std::array parts{&Options::header,  &Options::segments, &Options::sections,    &Options::groups,
                               &Options::symbols, &Options::dynamic,  &Options::relocations, &Options::notes,
                               &Options::hashes,  &Options::dump};
    options.header |= std::ranges::none_of(parts,
                                           [&](const auto part)
                                           {
                                               return options.*part;
                                           });
    return options;
}

std::string helpText()
{
    std::string text = "Usage: ELFDecoder [options] <file>...\n\n"
                       "Shows what is in ELF files. \"-\" stands for the standard input.\n\n";
    for(const Option& option : allOptions())
    {
        text += std::format("  -{}, --{:<12} {}\n", option.letter, option.name, option.help);
    }
    text += "\nThe exit code is 0 if everything was decoded, 1 if a file is damaged or cannot be read,\n"
            "and 2 if the arguments are wrong.\n";
    return text;
}

} // namespace app
