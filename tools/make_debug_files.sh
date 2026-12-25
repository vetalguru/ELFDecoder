#!/usr/bin/env bash
# Builds the files in tests/data/debug: the same small program with debug information in all versions and variants.
#
# Usage: tools/make_debug_files.sh
# Needs GCC 13 with C++, its cross compiler for s390x, clang-18, llvm-dwp-18 and binutils. With other versions the
# files change, and the expected text has to be made again:
#   for file in tests/data/debug/*; do build/ELFDecoder -w all "$file" >"${file%.*}.txt"; done
set -euo pipefail
cd "$(dirname "$0")/../tests/data"
mkdir -p debug
output="$PWD/debug"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cd "$work"

cat >shapes.h <<'END'
#define SQUARE(x) ((x) * (x))
#define GONE 1
#undef GONE
enum class Color : unsigned char { Red, Green = 200 };
END
cat >program.cpp <<'END'
#include "shapes.h"
namespace shapes
{
struct Shape
{
    virtual long area() const = 0;
    unsigned flags : 3;
};
template <typename Type, int Edges = 4> struct Box final : Shape
{
    explicit Box(Type side) : m_side(side) {}
    long area() const override { return SQUARE(m_side); }

private:
    Type m_side;
};
}
extern "C" int printed(const char* text, ...);
static thread_local int count = 0;
static const double half = 0.5;
double scaled(double value) { return value * half; }
int sum(int number, const char* name)
{
    int result = 0;
    for(int i = 0; i < number; ++i)
    {
        if(i % 3 == 0)
        {
            const int square = SQUARE(i);
            result += square + printed(name, square);
        }
        ++count;
    }
    return result;
}
long areas(int side, const Color& color)
{
    const shapes::Box<int> box(side);
    const shapes::Box<long, 5> other(side + 1L);
    const shapes::Shape& shape = side > 2 ? static_cast<const shapes::Shape&>(box) : other;
    return shape.area() + (color == Color::Green ? sum(side, "green") : 0);
}
END
common=(-ffreestanding -fno-exceptions -fno-rtti -fPIC "-ffile-prefix-map=$work=/work" -c program.cpp)

gcc() { g++-13 "${common[@]}" -undef "$@"; }
clang() { clang++-18 "${common[@]}" -undef "$@"; }
library() { ld -shared -z noseparate-code -z max-page-size=4096 -z common-page-size=4096 "$@"; }

gcc -O2 -g3 -gdwarf-2 -gstrict-dwarf -o "$output/gcc2.o"
gcc -O1 -g3 -gdwarf-3 -fno-asynchronous-unwind-tables -o "$output/gcc3.o"
gcc -O2 -g3 -gdwarf-4 -fdebug-types-section -ggnu-pubnames -o "$output/gcc4.o"
gcc -O2 -g3 -gdwarf-5 -gpubnames -gz=zlib -o "$output/gcc5.o"
gcc -O2 -g -gdwarf-5 -gdwarf64 -fdebug-types-section -o "$output/gcc5-64.o"
gcc -O2 -g3 -gdwarf-5 -gvariable-location-views=incompat5 -o "$output/gcc5-views.o"
s390x-linux-gnu-g++-13 "${common[@]}" -O2 -g -gdwarf-5 -march=z13 -o "$output/s390x.o"
clang -O2 -g -gdwarf-4 -fdebug-types-section -ggnu-pubnames -fdebug-macro -o "$output/clang4.o"
clang -O2 -g -gdwarf-5 -gpubnames -fdebug-macro -gembed-source -o clang5.o
library clang5.o --eh-frame-hdr -o "$output/clang5.so"
clang -O0 -g -gdwarf-5 --target=arm-linux-gnueabihf -o "$output/arm.o"
clang -O2 -g -gdwarf-5 --target=aarch64-linux-gnu -mbranch-protection=standard -o "$output/aarch64.o"
clang -O2 -g -gdwarf-5 --target=sparc64-linux-gnu -o "$output/sparc64.o"

# Split debug information, and packages of it.
gcc -O2 -g3 -gdwarf-4 -gsplit-dwarf -ggnu-pubnames -o split4.o
gcc -O2 -g3 -gdwarf-5 -gsplit-dwarf -o split5.o
clang -O2 -g -gdwarf-5 -gsplit-dwarf -fdebug-types-section -o types5.o
for name in split4 split5; do
    library "$name.o" --eh-frame-hdr -o "$output/$name.so"
    cp "$name.dwo" "$output/$name-dwo.dwo"
done
llvm-dwp-18 split4.dwo -o "$output/package4.dwp"
llvm-dwp-18 types5.dwo -o "$output/package5.dwp"
