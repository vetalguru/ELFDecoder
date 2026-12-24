#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "dynamic.h"
#include "elfdecoder.h"
#include "image.h"
#include "versions.h"

namespace elf
{

/// Reads the symbol tables of a file, each one once.
class SymbolReader
{
public:
    SymbolReader(const Image& image, Warnings& warnings)
        : m_image(image)
        , m_warnings(warnings)
        , m_budget(image.content().size())
    {
    }

    /// The table in a section, or nullptr if there is none.
    std::shared_ptr<const SymbolTable> fromSection(std::uint32_t index);

    /// The table that the dynamic segment points to, or nullptr if there is none.
    std::shared_ptr<const SymbolTable> fromDynamic(const DynamicTable& dynamic);

private:
    /// The parts of the file that make a symbol table.
    struct Source
    {
        std::string label;
        Bytes entries;
        Bytes strings;
        /// Section indexes that do not fit into a symbol.
        Bytes extendedIndexes;
        /// Number of the version for each symbol.
        Bytes versionNumbers;
    };

    [[nodiscard]] std::size_t symbolSize() const { return m_image.is64() ? 24 : 16; }
    /// Content of the first section of a type that belongs to a symbol table.
    Bytes companion(std::uint32_t type, std::uint32_t symbolTable, std::size_t entrySize);
    std::uint64_t countDynamicSymbols(const DynamicTable& dynamic) const;
    std::vector<Symbol> read(const Source& source, const Versions& versions);
    [[nodiscard]] Symbol readSymbol(ByteReader& reader, std::uint32_t& nameOffset) const;

    const Image& m_image;
    Warnings& m_warnings;
    Budget m_budget;
    std::map<std::uint32_t, std::shared_ptr<const SymbolTable>> m_tables;
    std::optional<Versions> m_versions;
};

} // namespace elf
