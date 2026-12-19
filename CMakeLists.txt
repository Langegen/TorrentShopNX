cmake_minimum_required(VERSION 3.16)

project(TorrentShopNX C CXX)

set(CMAKE_C_USE_RESPONSE_FILE_FOR_INCLUDES 0)
set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_INCLUDES 0)
set(CMAKE_C_RESPONSE_FILE_FLAG "")
set(CMAKE_CXX_RESPONSE_FILE_FLAG "")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

# Platform defaults
if (NOT DEFINED PLATFORM_DESKTOP AND NOT DEFINED PLATFORM_SWITCH)
    set(PLATFORM_DESKTOP ON CACHE BOOL "Build for Desktop" FORCE)
endif ()

# Borealis library configuration
set(BOREALIS_LIBRARY "${CMAKE_CURRENT_SOURCE_DIR}/_external/borealis/library")
set(USE_LIBROMFS OFF CACHE BOOL "Use LibRomFS" FORCE)
set(USE_SHARED_LIB OFF CACHE BOOL "Use shared libraries" FORCE)
set(USE_SYSTEM_FMT OFF CACHE BOOL "Use system fmt" FORCE)
set(USE_SYSTEM_TINYXML2 OFF CACHE BOOL "Use system tinyxml2" FORCE)
set(USE_SYSTEM_TWEENY OFF CACHE BOOL "Use system tweeny" FORCE)

if (WIN32 OR MINGW OR MSYS)
    set(GLFW_BUILD_WIN32 ON CACHE BOOL "" FORCE)
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_X11 OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
endif ()

include("${BOREALIS_LIBRARY}/cmake/commonOption.cmake")
include("${BOREALIS_LIBRARY}/cmake/toolchain.cmake")

add_subdirectory("${BOREALIS_LIBRARY}" borealis_lib EXCLUDE_FROM_ALL)

if (TARGET glfw)
    target_compile_definitions(glfw PRIVATE _GLFW_WIN32 _WIN32)
endif ()

# Collect all sources from the source tree
file(GLOB_RECURSE APP_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/source/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/*.cpp"
)

add_executable(TorrentShopNX ${APP_SOURCES})
set_target_properties(TorrentShopNX PROPERTIES LINKER_LANGUAGE CXX)

# Include directories
target_include_directories(TorrentShopNX PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/source"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/ui"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/catalog"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/download"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/installer"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/net"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/utils"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/datasource"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/buffer"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/config"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/pctest/deps/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/_external/libarchive-switch/include"
    "${BOREALIS_LIBRARY}/include"
    "${BOREALIS_LIBRARY}/include/borealis/extern"
    "${BOREALIS_LIBRARY}/include/borealis/extern/nanovg"
    "${BOREALIS_LIBRARY}/lib/extern/fmt/include"
    "${BOREALIS_LIBRARY}/lib/extern/tweeny/include"
    "${BOREALIS_LIBRARY}/lib/extern/yoga"
)

# Compiler definitions
target_compile_definitions(TorrentShopNX PRIVATE
    TSNX_USE_CUSTOM_ENGINE=1
    POSIX=1
    YG_ENABLE_EVENTS=1
)
if (WIN32)
    # cpp-httplib needs Windows 10 APIs (CreateFile2); MinGW defaults to an older target.
    target_compile_definitions(TorrentShopNX PRIVATE _WIN32_WINNT=0x0A00)
    target_include_directories(TorrentShopNX PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/pctest/compat")
endif ()

# Dependencies
target_link_directories(TorrentShopNX PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/pctest/deps/lib"
)

target_link_libraries(TorrentShopNX PRIVATE
    -Wl,--start-group
    borealis
    curl
    mbedtls
    mbedx509
    mbedcrypto
    archive
    bz2
    lzma
    lz4
    zstd
    expat
    crypto
    crypt32
    winmm
    dbghelp
    iconv
    z
    pthread
    stdc++
    -Wl,--end-group
)

# PC window with only the homebrew store screens (no torrent engine, no
# libarchive): cmake --build build_pc --target homebrew_ui. See pctest/homebrew_ui/main.cpp.
set(HB_UI_SOURCES
    pctest/homebrew_ui/main.cpp
    pctest/homebrew_ui/harness_backend.cpp
    source/ui/SectionTabBar.cpp
    source/ui/VectorIcons.cpp
    source/ui/BannerArtCache.cpp
    source/ui/HubComponents.cpp
    source/ui/VirtualKeyboard.cpp
    source/ui/homebrew/HomebrewView.cpp
    source/ui/homebrew/HomebrewDetailView.cpp
    source/ui/homebrew/SysmodulesView.cpp
    source/catalog/sysmodules.cpp
    source/ui/EmptyState.cpp
    source/ui/dashboard/DashboardIcon.cpp
    source/ui/ThemeManager.cpp
    source/ui/label.cpp
    source/utils/arabic_shaper.cpp
    source/config/config.cpp
    source/utils/log.cpp
    source/catalog/homebrew_package.cpp
    source/catalog/homebrew_catalog.cpp
    source/catalog/homebrew_installer.cpp
    source/catalog/homebrew_view_model.cpp
    source/utils/hash_utils.cpp
    source/utils/zip_reader.cpp
)
add_executable(homebrew_ui EXCLUDE_FROM_ALL ${HB_UI_SOURCES})
target_include_directories(homebrew_ui PRIVATE $<TARGET_PROPERTY:TorrentShopNX,INCLUDE_DIRECTORIES>)
target_compile_definitions(homebrew_ui PRIVATE $<TARGET_PROPERTY:TorrentShopNX,COMPILE_DEFINITIONS>)
target_link_libraries(homebrew_ui PRIVATE -Wl,--start-group borealis z pthread stdc++ winmm -Wl,--end-group)
add_custom_command(TARGET homebrew_ui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        "$<TARGET_FILE_DIR:homebrew_ui>/resources"
)

# Standalone retro catalog v2 verification test:
# cmake --build build_pc --target test_retro_catalog_v2
file(GLOB RETRO_V2_7ZSDK "${CMAKE_CURRENT_SOURCE_DIR}/source/7zsdk/*.c")
set(RETRO_V2_TEST_SOURCES
    pctest/test_retro_catalog_v2.cpp
    source/catalog/retro_catalog_normalizer.cpp
    source/catalog/retro_layout.cpp
    source/catalog/retro_catalog_manager.cpp
    source/catalog/installed_retro_games.cpp
    source/catalog/game_stats_manager.cpp
    source/config/config.cpp
    source/utils/log.cpp
    source/utils/archive_utils.cpp
    source/utils/archive_peek.cpp
    source/utils/big_file.cpp
    source/utils/extraction_journal.cpp
    source/utils/file_ops.cpp
    source/utils/hash_utils.cpp
    source/utils/switch_utils.cpp
    source/utils/ui_watchdog.cpp
    source/utils/zip_reader.cpp
    source/utils/sevenzip_utils.cpp
    source/installer/nexus_usb_client.cpp
    source/net/http_client.cpp
    ${RETRO_V2_7ZSDK}
)
add_executable(test_retro_catalog_v2 EXCLUDE_FROM_ALL ${RETRO_V2_TEST_SOURCES})
target_include_directories(test_retro_catalog_v2 PRIVATE $<TARGET_PROPERTY:TorrentShopNX,INCLUDE_DIRECTORIES>)
target_compile_definitions(test_retro_catalog_v2 PRIVATE $<TARGET_PROPERTY:TorrentShopNX,COMPILE_DEFINITIONS>)
target_link_directories(test_retro_catalog_v2 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/pctest/deps/lib")
target_link_libraries(test_retro_catalog_v2 PRIVATE $<TARGET_PROPERTY:TorrentShopNX,LINK_LIBRARIES>)

# Copy resources to the build directory so Borealis finds XML, images, fonts, i18n
add_custom_command(TARGET TorrentShopNX POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        "$<TARGET_FILE_DIR:TorrentShopNX>/resources"
    COMMENT "Copying resources directory to build target folder..."
)
