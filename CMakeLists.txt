cmake_minimum_required(VERSION 4.1)
project(C)

set(CMAKE_C_STANDARD 17)

#link_libraries(sqlite3)

add_executable(main
        main.c
        store/thing.c
        sqlite3.c
        mount/mount.c
        mount/mount.h
        network/server.c
        network/http_handler.c
        network/ws_handler.c
        network/json_parse.c
        network/db_queries.c
        network/net_utils.c
        network/thread_pool.c
        network/telemetry.c
        network/thing_browser.c)

target_link_libraries(main PRIVATE ws2_32)
