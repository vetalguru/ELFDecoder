#pragma once

#include <format>
#include <sstream>

#include "app.h"
#include "elf_builder.h"
#include "elfconstants.h"
#include "elfdebug.h"

using Parts = std::vector<std::pair<std::string, Content>>;

/// A file with sections of debug information.
inline ElfBuilder fileWith(const Parts& parts, Layout layout = {},
                           std::uint16_t machine = elf::machine::amd64)
{
    ElfBuilder builder(layout);
    builder.machine = machine;
    for(const auto& [name, content] : parts)
    {
        builder.section({.name = name, .content = content});
    }
    return builder;
}

/// What the program shows for one kind of debug information, with the problems after it.
inline std::string shown(const std::string& kind, const ElfBuilder& builder)
{
    const Content content = builder.build();
    std::istringstream in(std::string(content.begin(), content.end()));
    std::ostringstream out;
    std::ostringstream err;
    app::run({"-w", kind, "-"}, {.in = in, .out = out, .err = err});
    return out.str() + err.str();
}

inline std::string shown(const std::string& kind, const Parts& parts, Layout layout = {})
{
    return shown(kind, fileWith(parts, layout));
}

/// Without the first line, which counts what follows.
inline std::string rows(const std::string& text)
{
    return text.substr(text.find('\n') + 1);
}

/// Puts the size in front.
inline Content unit(const Content& content, Layout layout = {})
{
    return join({Writer(layout).u32(content.size()), content});
}

inline Content unit64(const Content& content)
{
    return join({Writer({}).u32(0xffffffff).u64(content.size()), content});
}

/// Bytes, as most of the format consists of them.
inline Content raw(std::initializer_list<int> values)
{
    Content result;
    for(const int value : values)
    {
        result.push_back(static_cast<std::uint8_t>(value));
    }
    return result;
}
