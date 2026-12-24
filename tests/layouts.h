#pragma once

#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "elf_builder.h"

/// Tests that run for 32 and 64 bits and for both byte orders.
class AllLayouts : public testing::TestWithParam<Layout>
{
};

inline auto allLayouts()
{
    using elf::ByteOrder;
    using elf::Class;
    return testing::Values(Layout{Class::Elf32, ByteOrder::Little}, Layout{Class::Elf32, ByteOrder::Big},
                           Layout{Class::Elf64, ByteOrder::Little}, Layout{Class::Elf64, ByteOrder::Big});
}

inline std::string layoutName(const testing::TestParamInfo<Layout>& info)
{
    return std::string(info.param.is64() ? "Elf64" : "Elf32") +
           (info.param.byteOrder == elf::ByteOrder::Big ? "Big" : "Little");
}

inline elf::ElfDecoder decode(const ElfBuilder& builder)
{
    elf::ElfDecoder file;
    EXPECT_TRUE(file.parse(builder.build())) << file.error();
    return file;
}

inline bool contains(std::string_view text, std::string_view part)
{
    return text.find(part) != std::string_view::npos;
}
