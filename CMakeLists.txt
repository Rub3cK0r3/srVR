cmake_minimum_required(VERSION 3.21)
project(srVR LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(srVR
    src/main.cpp
    src/server.cpp
    src/arena.cpp
)
target_include_directories(srVR PRIVATE include)
target_compile_options(srVR PRIVATE
    -Wall -Wextra -Werror -pedantic
    -fno-exceptions -fno-rtti
)