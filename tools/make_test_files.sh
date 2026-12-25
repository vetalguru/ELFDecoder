#!/usr/bin/env bash
# Builds the files in tests/data: the same small library for several machines, and an object file.
#
# Usage: tools/make_test_files.sh
# Needs clang-18 and the binutils for each machine. The compiler and the linker decide about details, so with other
# versions the files change, and tests/data/*.txt have to be made again:
#   for file in tests/data/*.{so,o}; do build/ELFDecoder -a "$file" >"${file%.*}.txt"; done
set -euo pipefail
cd "$(dirname "$0")/../tests/data"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

cat >"$work/needed.c" <<'END'
int from_library(int number) { return number + 1; }
int old_function(void) { return 1; }
END
echo 'NEEDED_1.0 { old_function; }; NEEDED_2.0 { from_library; } NEEDED_1.0;' >"$work/needed.map"

cat >"$work/library.c" <<'END'
extern int from_library(int number);
extern int old_function(void);
extern int not_there(void) __attribute__((weak));
static int numbers[3] = {1, 2, 3};
int *pointers[4] = {&numbers[0], &numbers[1], &numbers[2], 0};
int zeros[16];
__attribute__((visibility("protected"))) int protected_function(void) { return zeros[1]; }
__attribute__((visibility("hidden"))) int hidden_function(void) { return numbers[0]; }
int first_version(void) { return old_function(); }
int second_version(int number)
{
    return from_library(number) + (not_there ? not_there() : 0) + hidden_function() + *pointers[number & 1];
}
__attribute__((constructor)) static void at_start(void) { zeros[2] = 1; }
__attribute__((destructor)) static void at_end(void) { zeros[2] = 0; }
__asm__(".symver first_version, function@TEST_1.0");
__asm__(".symver second_version, function@@TEST_2.0");
END
echo 'TEST_1.0 { global: pointers; zeros; protected_function; local: *; }; TEST_2.0 {} TEST_1.0;' >"$work/library.map"

build()
{
    local name="$1" target="$2" linker="$3"
    shift 3
    local compile=(clang-18 "--target=$target" "$@" -O1 -fPIC -ffreestanding -fno-asynchronous-unwind-tables -c)
    local link=("$linker-ld" -shared -z max-page-size=4096 -z common-page-size=4096 -z noseparate-code)
    "${compile[@]}" "$work/needed.c" -o "$work/needed.o"
    "${link[@]}" -soname libneeded.so --version-script "$work/needed.map" "$work/needed.o" -o "$work/libneeded.so"
    "${compile[@]}" "$work/library.c" -o "$work/library.o"
    # shellcheck disable=SC2016 # the dynamic loader expands $ORIGIN
    "${link[@]}" -soname "lib$name.so" --version-script "$work/library.map" --hash-style="$hash_style" \
        --build-id=0x0123456789abcdef -rpath '$ORIGIN/lib' -z now "$work/library.o" "$work/libneeded.so" -o "$name.so"
}

hash_style=both
build aarch64 aarch64-linux-gnu aarch64-linux-gnu -mbranch-protection=standard
build arm armv7-linux-gnueabihf arm-linux-gnueabihf
build i386 i686-linux-gnu i686-linux-gnu
build powerpc64 powerpc64-linux-gnu powerpc64-linux-gnu
build riscv64 riscv64-linux-gnu riscv64-linux-gnu
build s390x s390x-linux-gnu s390x-linux-gnu
build sparc64 sparc64-linux-gnu sparc64-linux-gnu
# The usual GNU hash table does not fit the order of symbols on MIPS.
hash_style=sysv
build mips mips-linux-gnu mips-linux-gnu
build mips64el mips64el-linux-gnuabi64 mips64el-linux-gnuabi64

# Section groups, thread-local variables, an indirect function and compressed debug information.
cat >"$work/object.cpp" <<'END'
template <typename Type> struct Counter
{
    static thread_local Type count;
    Type next() { return ++count; }
};
template <typename Type> thread_local Type Counter<Type>::count = 7;
static int plain() { return 1; }
extern "C" int (*choose())() { return plain; }
extern "C" int chosen() __attribute__((ifunc("choose")));
__attribute__((constructor(101))) static void atStart() { ++Counter<int>::count; }
int useCounter() { return Counter<int>().next() + static_cast<int>(Counter<long>().next()) + chosen(); }
END
(
    cd "$work"
    clang-18 --target=x86_64-linux-gnu -O1 -g -gz=zlib -fPIC -ffile-compilation-dir=. -c object.cpp
)
cp "$work/object.o" x86_64.o
