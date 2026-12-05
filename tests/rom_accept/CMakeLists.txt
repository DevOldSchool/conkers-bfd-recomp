# ROM acceptance tests: no ROM needed, the cases are made in memory. With CONKER_TEST_US_ROM and
# CONKER_TEST_HACK_ROM set (paths to your own ROMs, never committed) it also checks the real ones.
#   cmake -S tests/rom_accept -B build/rom_accept && cmake --build build/rom_accept
#   build/rom_accept/rom_accept_test
cmake_minimum_required(VERSION 3.20)
project(rom_accept_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_executable(rom_accept_test main.cpp "${root}/src/runtime/rom_accept.cpp")
target_include_directories(rom_accept_test PRIVATE
    "${root}/src"
    "${root}/lib/N64ModernRuntime/thirdparty"
)
