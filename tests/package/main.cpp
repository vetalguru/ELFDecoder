#include <elfdecoder.h>
#include <iostream>

/// Prints the libraries that a program needs.
int main(int argc, char* argv[])
{
    const elf::ElfDecoder file(argc > 1 ? argv[1] : "");
    if(!file.isParsed())
    {
        std::cerr << file.error() << '\n';
        return 1;
    }
    elf::Warnings warnings;
    for(const elf::DynamicEntry& entry : file.dynamicEntries(warnings))
    {
        if(entry.tag == elf::dynamic_tag::needed && entry.text)
        {
            std::cout << *entry.text << '\n';
        }
    }
    return 0;
}
