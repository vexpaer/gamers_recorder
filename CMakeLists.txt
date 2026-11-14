cmake_minimum_required(VERSION 3.20)
project(gamers_recorder VERSION 0.1.3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Locate SQLite3:
# 1. If bundled amalgamation exists in third_party/sqlite/sqlite3.c, compile it statically.
# 2. Else try system SQLite3 (e.g. Linux libsqlite3-dev).
# 3. Else FetchContent official SQLite amalgamation so Windows MSVC builds with zero external dependencies.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite/sqlite3.c")
    add_library(sqlite3_static STATIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite/sqlite3.c")
    target_include_directories(sqlite3_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite")
    set(SQLITE_TARGET sqlite3_static)
else()
    find_package(SQLite3 QUIET)
    if(SQLite3_FOUND)
        set(SQLITE_TARGET SQLite::SQLite3)
    else()
        include(FetchContent)
        FetchContent_Declare(
            sqlite_amalgamation
            URL https://www.sqlite.org/2024/sqlite-amalgamation-3450100.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(sqlite_amalgamation)
        add_library(sqlite3_static STATIC "${sqlite_amalgamation_SOURCE_DIR}/sqlite3.c")
        target_include_directories(sqlite3_static PUBLIC "${sqlite_amalgamation_SOURCE_DIR}")
        set(SQLITE_TARGET sqlite3_static)
    endif()
endif()

find_package(Threads REQUIRED)

set(GAMERS_RECORDER_CORE_SOURCES
    src/core/types.cpp
    src/core/json.cpp
    src/core/config_manager.cpp
    src/storage/media_database.cpp
    src/storage/ring_buffer_manager.cpp
    src/capture/video_capture.cpp
    src/audio/wasapi_audio_engine.cpp
    src/encoding/hardware_encoder.cpp
    src/timeline/timeline_controller.cpp
    src/timeline/ipc_event_server.cpp
    src/clip/clip_editor.cpp
    src/screenshot/screenshot_manager.cpp
    src/hotkeys/hotkey_manager.cpp
    src/sharing/share_manager.cpp
    src/ui/tray_controller.cpp
    src/ui/floating_hud_window.cpp
    src/ui/main_window.cpp
    src/app/recorder_orchestrator.cpp
)

add_library(gamers_recorder_core STATIC ${GAMERS_RECORDER_CORE_SOURCES})
target_include_directories(gamers_recorder_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(gamers_recorder_core PUBLIC
    ${SQLITE_TARGET}
    Threads::Threads
)

if(WIN32)
    target_compile_definitions(gamers_recorder_core PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
        target_compile_options(gamers_recorder_core PUBLIC /utf-8)
    endif()
    target_link_libraries(gamers_recorder_core PUBLIC
        user32
        gdi32
        shell32
        comdlg32
        advapi32
        ole32
        uuid
        winhttp
        d3d11
        dxgi
        d2d1
        dwrite
        dwmapi
        wtsapi32
        ws2_32
        mfplat
        mfreadwrite
        mfuuid
    )
    set(WIN32_APP_RESOURCE "${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc")
else()
    set(WIN32_APP_RESOURCE "")
endif()

add_executable(gamers_recorder src/app/main.cpp ${WIN32_APP_RESOURCE})
target_link_libraries(gamers_recorder PRIVATE gamers_recorder_core)

add_executable(gamers_recorder_installer src/app/installer_main.cpp ${WIN32_APP_RESOURCE})
target_link_libraries(gamers_recorder_installer PRIVATE gamers_recorder_core)

if(WIN32 AND MSVC)
    # Build as true Windows GUI applications (SUBSYSTEM:WINDOWS) so no black console window pops up
    target_link_options(gamers_recorder PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
    target_link_options(gamers_recorder_installer PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
endif()

enable_testing()
add_executable(gamers_recorder_tests tests/test_gamers_recorder.cpp)
target_link_libraries(gamers_recorder_tests PRIVATE gamers_recorder_core)
add_test(NAME gamers_recorder_unit_and_e2e_tests COMMAND gamers_recorder_tests)
add_test(NAME gamers_recorder_cli_selftest COMMAND gamers_recorder --self-test)
