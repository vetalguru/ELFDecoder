# ELFDecoder

Shows what is in ELF files: programs, shared libraries, object files and core dumps of Linux and other Unix systems.
It is a C++20 library and a command-line program on top of it.

- 32 and 64 bits, both byte orders, whatever machine it runs on.
- Follows the [System V ABI](https://gabi.xinuos.com/), with the usual GNU extensions.
- Made for files that nobody vouches for: every offset and size is checked, and names cannot control the terminal.
- Needs nothing but the C++ standard library.

```console
$ ELFDecoder samples/simple.bin
ELF header
  Magic:                7f 45 4c 46 02 01 01 00 00 00 00 00 00 00 00 00
  Class:                ELF64
  Data encoding:        little endian
  OS/ABI:               System V, version 0
  Type:                 DYN (position-independent executable)
  Machine:              AMD x86-64
  ...
$ ELFDecoder --dynamic samples/simple.bin
Dynamic section: 24 entries
  NEEDED               libc.so.6
  ...
  FLAGS                BIND_NOW
  FLAGS_1              NOW PIE
```

## Usage

```
ELFDecoder [options] <file>...
```

| Option | Shows |
| --- | --- |
| `-h`, `--header` | ELF header; the default if nothing is chosen |
| `-l`, `--segments` | program headers, the interpreter, and the sections in each segment |
| `-S`, `--sections` | section headers |
| `-g`, `--groups` | section groups |
| `-s`, `--symbols` | symbol tables |
| `-d`, `--dynamic` | dynamic section: needed libraries, search paths, flags |
| `-r`, `--relocations` | relocations |
| `-n`, `--notes` | notes: build ID, ABI, package metadata |
| `-I`, `--hash` | symbol hash tables |
| `-i`, `--init` | functions called at the start and at the end |
| `-A`, `--attributes` | what the compiler says about the code: processor, floating point, ABI |
| `-a`, `--all` | all of the above |
| `-w`, `--debug=<kind>` | debug information: `info`, `lines`, `frames`, `ranges`, `locations`, `macros`, `names`, `addresses`, `units`, or `all` |
| `-x`, `--hex=<section>` | a section as hexadecimal bytes |
| `-p`, `--strings=<section>` | the strings in a section |
| `-t`, `--archive` | for a static library: its members and its symbol index |
| `-C`, `--check` | rules of the standard that the file does not follow |
| `-c`, `--dump` | the whole file as characters, control characters by their names: `[DEL]ELF[STX][SOH]` |
| `-H`, `--help` and `-V`, `--version` | help and version |

The letters are those of `readelf` where it has the same option. `-` stands for the standard input. A section is given by
its name or its number, and is unpacked if it is compressed. Of a static library, `lib.a`, every member is shown.

The exit code is 0 if everything was decoded, 1 if a file is damaged, cannot be read, or does not follow the rules with
`--check`, and 2 if the arguments are wrong.
Of a damaged file everything is shown that can be found, and what is wrong is written to the standard error.

The memory needed is limited by the size of a file and what is packed in it, the length of the output is not: a forged
file can have the same long name for each of its symbols. Run the program with a limit of time if that matters.

## What is decoded

By the chapters of the System V ABI:

| Chapter | Decoded | Not decoded |
| --- | --- | --- |
| ELF header | all fields, also numbers that do not fit and are kept in the first section, meaning of `e_flags` for 16 machines | |
| Sections | headers, all types and flags, groups, content, also of compressed sections | |
| String table | names of sections, symbols, libraries and versions | |
| Symbol table | all fields, indexes from `SHT_SYMTAB_SHNDX` | |
| Relocation | `REL`, `RELA` and the compact `RELR` | |
| Program loading | program headers, sections in the segments, interpreter, notes | |
| Dynamic linking | all tags, hash table, initialization and termination functions | |

`--check` compares a file with the rules of the standard, version 4.3: about 80 of them, from the padding of the header to
relocations in read-only memory.

```console
$ ELFDecoder --check samples/simple.bin
Rules of the System V ABI that are not followed: 1
  Symbol table: a linked file has a hidden symbol that is not local: .symtab: symbol 22 and 3 more
```

The rules were tried on 74000 files from the C libraries for 20 machines, from Ubuntu and from Rust: only 5 of them
break one, and each time the file is really so. One rule is relaxed: a GNU hash table is enough, although the standard has
only its own. Rules for a linker or a loader, like how it resolves symbols, cannot be seen in a file and are not checked.

Outside of the standard:

| Extension | Decoded |
| --- | --- |
| GNU | symbol versions, `GNU_HASH`, indirect functions, build ID, ABI tag, properties like IBT, SHSTK, BTI and PAC |
| Notes of others | build ID of Go, package metadata of systemd, probes of SystemTap, names of the notes of BSD, Xen and Android |
| Core dumps of Linux | process, threads with their registers, signal, auxiliary vector, mapped files |
| Build attributes | ARM, AArch64, RISC-V, ARC, C6000, MSP430, GNU for PowerPC, MIPS, S/390, SPARC and m68k, ABI flags and register information of MIPS |
| Static libraries | archives of GNU and BSD with long names and symbol index, thin archives without their members |
| Debug information | DWARF versions 2 to 5 with 32 and 64 bits: entries with their attributes and expressions, line tables, call frames of `.debug_frame` and `.eh_frame`, ranges, locations, macros, all indexes of names and addresses, type units, `.dwo` and `.dwp` files, extensions of GNU and LLVM |
| Processors | names of relocations for x86, x86-64, ARM, AArch64, RISC-V, PowerPC, S/390, MIPS, LoongArch, SPARC, m68k, Alpha, PA-RISC, SuperH and ARC, special relocations of 64-bit MIPS and SPARC, names of sections, segments and tags |

One difference is on purpose. The standard has 8-byte numbers in the notes of 64-bit files, but no system writes them so:
they have 4 bytes everywhere.

Files without section headers are decoded too: symbols, versions, relocations and hash tables are then found through the
dynamic segment, as the dynamic loader does it.

The debug information was compared with readelf and llvm-dwarfdump on about 1800 files, among them Node.js, Cargo,
programs of Go and the sanitizers of GCC: no difference is left that is not a mistake of the other program.

Not decoded: machine code, the exception tables `.gcc_except_table` and `.ARM.exidx`, the index `.gdb_index`, and what
dwz moves to a common file, which is shown as a reference. Of a core dump, floating-point and other special registers
are shown only with their size, and general registers only for x86, x86-64, ARM, AArch64, RISC-V, LoongArch, PowerPC,
S/390 and MIPS.

## Library

```cpp
#include <elfdecoder.h>
#include <iostream>

int main()
{
    const elf::ElfDecoder file("/bin/ls");
    if(!file.isParsed())
    {
        std::cerr << file.error() << '\n';
        return 1;
    }
    elf::Warnings warnings;
    for(const elf::SymbolTable& table : file.symbolTables(warnings))
    {
        for(const elf::Symbol& symbol : table.symbols)
        {
            std::cout << symbol.name << '\n';
        }
    }
}
```

Names point into the content of the file: they are valid as long as the decoder, or a copy of it, has the file open. They
are as they are in the file, so do not send them to a terminal unchecked. `elfnames.h` turns the numbers into names.

The other headers: `elfarchive.h` for static libraries, `elfcheck.h` for the rules of the standard, `elfdebug.h` for
debug information.

In a CMake project use `add_subdirectory`, or install the library and find it:

```cmake
find_package(elfdecoder 1.0 REQUIRED)
target_link_libraries(program PRIVATE elfdecoder::elfdecoder)
```

## Build

Needs CMake 3.22 and a C++20 compiler (GCC 13 or Clang 18). The tests need GoogleTest.

```sh
sudo apt install cmake g++ libgtest-dev
cmake -S . -B build
cmake --build build -j
ctest --test-dir build
build/ELFDecoder --all samples/simple.bin
```

`-DELFDECODER_BUILD_TESTS=OFF` leaves out the tests, `-DBUILD_SHARED_LIBS=ON` makes a shared library. The version of the
program has the commit it was built from: `ELFDecoder 1.0.0 (a1b2c3d)`.

## Checks

| What | How |
| --- | --- |
| Tests, also with real files for 10 machines | `ctest --test-dir build` |
| Same result as readelf 2.42 for any files | `tests/compare_with_readelf.py build/ELFDecoder readelf <files or directories>` |
| Same debug information as readelf and llvm-dwarfdump 18 | `tests/compare_debug_info.py build/ELFDecoder readelf llvm-dwarfdump-18 <files>` |
| Linters: clang-format, clang-tidy, cppcheck, shellcheck, yamllint, ruff | `tools/lint.sh <build directory>`, `ruff check` |
| AddressSanitizer and UndefinedBehaviorSanitizer | `-DELFDECODER_SANITIZE=ON` |
| Fuzzing with libFuzzer | `-DELFDECODER_BUILD_FUZZERS=ON`, then `tools/fuzz.sh <build directory> <seconds>` |
| Coverage | `-DELFDECODER_COVERAGE=ON`, then gcovr |

CI runs all of them. It compares the C libraries for 20 machines with readelf, more than 50000 files, and runs the tests
also on a big-endian and on a 32-bit machine.

## Project structure

```
ELFDecoder
├── lib      - library: headers in inc, sources in src
├── app      - options and output of the program
├── main.cpp - the program
├── tests    - tests, tests/data has small files for several machines and compilers
├── fuzz     - fuzzers
├── tools    - linters, fuzzing, generators
├── samples  - an ELF file to try
└── doc      - description of the format by the TIS committee, version 1.1
```

## License

[MIT](LICENSE). `doc/ELF_Format.pdf` is a document of the Tool Interface Standards committee and is not covered by it.
