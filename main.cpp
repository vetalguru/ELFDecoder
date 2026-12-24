#include <iostream>

#include "app.h"

// NOLINTNEXTLINE(bugprone-exception-escape): only making the arguments can throw
int main(int argc, char* argv[])
{
    std::ios::sync_with_stdio(false);
    return app::run({argv + 1, argv + argc}, {.in = std::cin, .out = std::cout, .err = std::cerr});
}
