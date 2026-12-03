cmake_minimum_required(VERSION 3.21)
project(srVR C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_executable(srVR
    src/main.c
    src/server.c
    src/arena.c
)
target_include_directories(srVR PRIVATE include)
target_compile_options(srVR PRIVATE -Wall -Wextra -Werror -pedantic)