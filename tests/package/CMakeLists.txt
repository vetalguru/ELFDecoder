# A separate project that uses the installed library.
cmake_minimum_required(VERSION 3.22)
project(needed LANGUAGES CXX)

find_package(elfdecoder 0.2 REQUIRED)
add_executable(needed main.cpp)
target_link_libraries(needed PRIVATE elfdecoder::elfdecoder)
