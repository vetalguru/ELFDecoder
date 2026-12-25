# Changelog

## Unreleased

- `--hex` and `--strings` show the content of a section. Compressed sections are unpacked: zlib and Zstandard, without a
  library for it.
- `--init` shows the functions that are called at the start and at the end, with their names.
- `--segments` shows which sections are in each segment.
- Names for all machine numbers of the standard.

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
