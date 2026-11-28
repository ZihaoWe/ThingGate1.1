cmake_minimum_required(VERSION 3.16)
project(IoT3503 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)
if(WIN32)
    set(SERVER_SOURCE network/server.c)
else()
    set(SERVER_SOURCE network/server_posix.c)
endif()

add_executable(main
        main.c
        store/thing.c
        sqlite3.c
        mount/mount.c
        mount/mount.h
        ${SERVER_SOURCE}
        network/platform.c
        network/http_handler.c
        network/ws_handler.c
        network/json_parse.c
        network/db_queries.c
        network/net_utils.c
        network/thread_pool.c
        network/telemetry.c
        network/thing_browser.c)

target_link_libraries(main PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_include_directories(main PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(WIN32)
    target_compile_definitions(main PRIVATE _WIN32_WINNT=0x0600)
    target_link_libraries(main PRIVATE ws2_32)
else()
    target_compile_definitions(main PRIVATE _POSIX_C_SOURCE=200809L)
    target_link_libraries(main PRIVATE m)
endif()
if(MSVC)
    target_compile_options(main PRIVATE /utf-8)
endif()
