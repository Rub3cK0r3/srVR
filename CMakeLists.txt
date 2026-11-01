cmake_minimum_required(VERSION 3.16)
project(srVR C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

find_package(Threads REQUIRED)
include(CTest)

set(SRVR_SOURCES
    src/server.c
    src/http.c
    src/router.c
    src/ev.c
)

add_executable(srVR src/main.c ${SRVR_SOURCES})
target_include_directories(srVR PRIVATE include include/net include/event_loop)
target_compile_options(srVR PRIVATE -Wall -Wextra -pedantic)
target_link_libraries(srVR PRIVATE Threads::Threads)

if(BUILD_TESTING)
    add_executable(test_epoll tests/test_epoll.c ${SRVR_SOURCES})
    target_include_directories(test_epoll PRIVATE include include/net include/event_loop)
    target_compile_options(test_epoll PRIVATE -Wall -Wextra -pedantic)
    target_link_libraries(test_epoll PRIVATE Threads::Threads)
    add_test(NAME epoll COMMAND test_epoll)
    set_tests_properties(epoll PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endif()