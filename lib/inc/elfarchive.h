#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "elfdecoder.h"

namespace elf
{

/// One file in an archive.
struct ArchiveMember
{
    std::string_view name;
    /// Where its header is in the archive.
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    std::uint64_t modificationTime = 0;
    std::uint32_t user = 0;
    std::uint32_t group = 0;
    /// Type and permissions as in Unix.
    std::uint32_t mode = 0;
    /// Empty in a thin archive, which has only the names of its files.
    Bytes content;
};

/// A symbol that a member defines, from the index that the linker uses.
struct ArchiveSymbol
{
    std::string_view name;
    /// Offset of the header of the member.
    std::uint64_t member = 0;
};

/// Decodes a static library: the archive format "ar" with the extensions of GNU and BSD for long names.
///
/// It is untrusted like an ELF file, and results point into the content in the same way.
class Archive
{
public:
    static bool isArchive(Bytes content);

    /// Returns false if the content is not an archive.
    bool parse(std::vector<std::uint8_t> content);

    /// The archive keeps only the names of its files, which are next to it.
    [[nodiscard]] bool isThin() const { return m_thin; }
    [[nodiscard]] const std::vector<ArchiveMember>& members() const { return m_members; }
    [[nodiscard]] const std::vector<ArchiveSymbol>& symbols() const { return m_symbols; }
    [[nodiscard]] const Warnings& warnings() const { return m_warnings; }

    /// The member with its header at this offset, or nullptr.
    [[nodiscard]] const ArchiveMember* findMember(std::uint64_t offset) const;

private:
    void readSymbols(Bytes index, std::size_t numberSize);
    void readBsdSymbols(Bytes index, std::size_t numberSize);

    bool m_thin = false;
    std::shared_ptr<const std::vector<std::uint8_t>> m_content;
    std::vector<ArchiveMember> m_members;
    std::vector<ArchiveSymbol> m_symbols;
    Warnings m_warnings;
};

} // namespace elf
