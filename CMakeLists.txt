# Swain Shell. The tests are built only when this is the top-level project.
cmake_minimum_required(VERSION 3.16)
project(swash LANGUAGES CXX)

add_library(swash STATIC
    src/check.cpp
    src/evaluate.cpp
    src/geo.cpp
    src/help.cpp
    src/lexer.cpp
    src/locate.cpp
    src/parser.cpp
    src/print.cpp
    src/session.cpp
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
    foreach(test parser session)
        add_executable(swash_${test}_test tests/${test}_test.cpp)
        target_link_libraries(swash_${test}_test PRIVATE swash)
        target_compile_definitions(swash_${test}_test PRIVATE
            SWASH_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
        add_test(NAME ${test} COMMAND swash_${test}_test)
    endforeach()
endif()
