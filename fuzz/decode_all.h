#pragma once

#include "elfcheck.h"
#include "elfdecoder.h"

/// Decodes every table and reads every name, so that a wrong one is found by the sanitizers.
inline std::size_t decodeAll(const elf::ElfDecoder& file)
{
    elf::Warnings warnings = file.warnings();
    std::size_t sum = 0;
    const auto read = [&sum](const auto& data)
    {
        for(const auto byte : data)
        {
            sum += static_cast<unsigned char>(byte);
        }
    };
    for(const elf::Section& section : file.sections())
    {
        read(section.name);
        if(const auto content = file.unpackedContent(section, warnings))
        {
            read(content->bytes);
        }
    }
    for(const elf::Segment& segment : file.segments())
    {
        sum += file.sectionsOf(segment).size();
    }
    read(file.interpreter(warnings).value_or(""));
    for(const elf::SymbolTable& table : file.symbolTables(warnings))
    {
        for(const elf::Symbol& symbol : table.symbols)
        {
            read(symbol.name);
            read(symbol.version);
        }
    }
    for(const elf::DynamicEntry& entry : file.dynamicEntries(warnings))
    {
        read(entry.text.value_or(""));
    }
    for(const elf::RelocationTable& table : file.relocationTables(warnings))
    {
        for(const elf::Relocation& relocation : table.relocations)
        {
            sum += table.findSymbol(relocation) != nullptr ? 1U : 0U;
        }
    }
    for(const elf::NoteTable& table : file.noteTables(warnings))
    {
        for(const elf::Note& note : table.notes)
        {
            read(note.owner);
            read(note.description);
        }
    }
    for(const elf::SectionGroup& group : file.sectionGroups(warnings))
    {
        read(group.signature);
    }
    for(const elf::FunctionArray& array : file.functionArrays(warnings))
    {
        for(const elf::FunctionArray::Function& function : array.functions)
        {
            read(function.name);
        }
    }
    for(const elf::AttributeGroup& group : file.attributes(warnings))
    {
        read(group.vendor);
        for(const elf::Attribute& attribute : group.attributes)
        {
            read(attribute.text.value_or(""));
        }
    }
    for(const elf::Violation& violation : checkFile(file, warnings))
    {
        read(violation.place);
    }
    return sum + file.hashTables(warnings).size() + warnings.size();
}
