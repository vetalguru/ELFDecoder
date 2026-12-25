#include <array>
#include <string_view>

#include "elfconstants.h"
#include "elfnames.h"

/// The first three bytes choose the kind of file and of note, the others are the content of the note.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    struct Kind
    {
        std::string_view owner;
        std::uint32_t type;
        std::uint16_t fileType;
    };
    static constexpr std::array<Kind, 8> kinds{{{"CORE", 1, elf::file_type::core},
                                                {"CORE", 3, elf::file_type::core},
                                                {"CORE", 6, elf::file_type::core},
                                                {"CORE", 0x46494c45, elf::file_type::core},
                                                {"CORE", 0x53494749, elf::file_type::core},
                                                {"GNU", 1, elf::file_type::executable},
                                                {"GNU", 5, elf::file_type::executable},
                                                {"stapsdt", 3, elf::file_type::executable}}};
    static constexpr std::array machines{elf::machine::i386,      elf::machine::amd64, elf::machine::arm,
                                         elf::machine::aarch64,   elf::machine::riscV, elf::machine::s390,
                                         elf::machine::loongArch, elf::machine::ppc,   elf::machine::mips,
                                         elf::machine::m68k};
    if(size < 3)
    {
        return 0;
    }
    const Kind& kind = kinds.at(data[0] % kinds.size());
    elf::FileHeader header;
    header.type = kind.fileType;
    header.machine = machines.at(data[1] % machines.size());
    header.fileClass = (data[2] & 1U) != 0 ? elf::Class::Elf64 : elf::Class::Elf32;
    header.byteOrder = (data[2] & 2U) != 0 ? elf::ByteOrder::Big : elf::ByteOrder::Little;
    header.flags = data[2];
    const elf::Note note{.owner = kind.owner, .type = kind.type, .description = {data + 3, size - 3}};
    noteText(note, header);
    noteDetails(note, header);
    return 0;
}
