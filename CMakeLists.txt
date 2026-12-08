cmake_minimum_required(VERSION 3.14)
project(HuffmanCompressor VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(Threads REQUIRED)

# ---- core engine (static library) ----
add_library(huffman_core STATIC src/huffman.cpp)
target_include_directories(huffman_core PUBLIC src)

# ---- command-line tool + benchmark harness ----
add_executable(huffman src/main_cli.cpp)
target_link_libraries(huffman PRIVATE huffman_core)

# ---- web server (REST API + static files) ----
add_executable(huffman_server src/server.cpp src/http.cpp)
target_link_libraries(huffman_server PRIVATE huffman_core Threads::Threads)

# ---- unit tests ----
add_executable(test_huffman tests/test_huffman.cpp)
target_link_libraries(test_huffman PRIVATE huffman_core)

if(WIN32)
  target_link_libraries(huffman PRIVATE psapi)
  target_link_libraries(huffman_server PRIVATE ws2_32 psapi)
endif()

enable_testing()
add_test(NAME unit_tests COMMAND test_huffman WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
