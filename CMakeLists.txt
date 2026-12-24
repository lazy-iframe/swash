# Swain Shell. The tests are built only when this is the top-level project.
cmake_minimum_required(VERSION 3.16)
project(swash LANGUAGES CXX)

add_library(swash STATIC
    src/lexer.cpp
    src/parser.cpp
    src/print.cpp
)
target_include_directories(swash PUBLIC include)
target_compile_features(swash PUBLIC cxx_std_17)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    if(MSVC)
        target_compile_options(swash PRIVATE /W4)
    else()
        target_compile_options(swash PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    enable_testing()
    add_executable(swash_parser_test tests/parser_test.cpp)
    target_link_libraries(swash_parser_test PRIVATE swash)
    target_compile_definitions(swash_parser_test PRIVATE
        SWASH_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
    add_test(NAME parser COMMAND swash_parser_test)
endif()
