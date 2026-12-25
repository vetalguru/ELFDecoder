# Changelog

## 1.0.0

Everything in the standard is decoded, and what compilers and Linux add to it.

- `--debug` shows DWARF debug information, versions 2 to 5: entries, line tables, call frames, ranges, locations, macros,
  indexes, also in split files and packages. The library has it in `elfdebug.h`.
- `--hex` and `--strings` show the content of a section. Compressed sections are unpacked: zlib and Zstandard, without a
  library for it.
- `--init` shows the functions that are called at the start and at the end, with their names.
- `--segments` shows which sections are in each segment.
- `--attributes` shows build attributes: ARM, AArch64, RISC-V, ARC, C6000, MSP430, GNU, and the tables of MIPS.
- `--check` compares a file with the rules of the standard.
- Static libraries are decoded member by member. `--archive` lists the members and the symbol index.
- Notes in core dumps: process, threads with their registers, signal, auxiliary vector, mapped files.
- Meaning of the processor flags in the ELF header.
- A string table that goes on in the next segment is read to its end.
- Names for all machine numbers of the standard, and for more notes and properties.

## 0.2.0

The first version that decodes ELF files. Before, the program printed three fields of one built-in sample, and the library
took any existing path for a decoded file.

- The program takes files and options, `--help` lists them. The former output of a file as characters is `--dump`.
- 32 and 64 bits and both byte orders.
- ELF header, program headers, sections, section groups, symbols with versions, dynamic section, relocations, notes and
  hash tables.
- Files without section headers are decoded through the dynamic segment.
- `ElfDecoder::open` returns false for a path that is not an ELF file, `ElfDecoder::error` says why.
- The version of the program has the commit it was built from.
- The library is static unless `BUILD_SHARED_LIBS` is set. It can be installed and found with `find_package`.
- C++20 is needed. `utilities.h` is gone.
- MIT license.
