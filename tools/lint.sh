#!/usr/bin/env bash
# Runs every linter over the sources. Any finding is an error.
#
# Usage: tools/lint.sh [build directory with compile_commands.json]
# The directory must be configured with clang and with -DELFDECODER_BUILD_FUZZERS=ON, so that all files are in it.
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build-clang}"

mapfile -t sources < <(git ls-files '*.cpp' ':!tests/package')
mapfile -t all < <(git ls-files '*.cpp' '*.h')

echo "clang-format"
clang-format-18 --dry-run -Werror "${all[@]}"

echo "cppcheck"
cppcheck -DELFDECODER_VERSION=\"\" -DELFDECODER_COMMIT=\"\" --enable=warning,style,performance,portability --std=c++20 --library=googletest --inline-suppr \
    --suppressions-list=.cppcheck-suppressions --error-exitcode=1 --quiet -j "$(nproc)" -I lib/inc -I lib/src -I app "${sources[@]}"

echo "clang-tidy"
printf '%s\n' "${sources[@]}" | xargs -P "$(nproc)" -n 1 clang-tidy-18 --quiet -p "$build"

echo "shellcheck"
git ls-files '*.sh' | xargs shellcheck

echo "yamllint"
yamllint --strict .
