cmake_minimum_required(VERSION 3.16)
project(ps5filer LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(IS_PS5_TARGET OFF)
if(PROSPERO OR PS5)
    set(IS_PS5_TARGET ON)
endif()

add_compile_options(-Wall -Wextra -Werror=implicit-function-declaration)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)

pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(LIBPNG REQUIRED IMPORTED_TARGET libpng)
pkg_check_modules(LIBJPEG REQUIRED IMPORTED_TARGET libjpeg)

set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GENERATED_DIR}")

function(embed_font INPUT_FILE BASE_NAME SYMBOL_NAME OUT_C_VAR OUT_H_VAR)
    set(OUT_C "${GENERATED_DIR}/${BASE_NAME}.c")
    set(OUT_H "${GENERATED_DIR}/${BASE_NAME}.h")
    add_custom_command(
        OUTPUT "${OUT_C}" "${OUT_H}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_asset.py"
                "${INPUT_FILE}" "${OUT_C}" "${OUT_H}" "${SYMBOL_NAME}"
        DEPENDS "${INPUT_FILE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_asset.py"
        COMMENT "Embedding ${BASE_NAME}"
        VERBATIM
    )
    set(${OUT_C_VAR} "${OUT_C}" PARENT_SCOPE)
    set(${OUT_H_VAR} "${OUT_H}" PARENT_SCOPE)
endfunction()

embed_font(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/LiberationSans-Regular.ttf"
    "embedded_font_sans"
    "g_font_sans_data"
    FONT_SANS_C
    FONT_SANS_H
)

embed_font(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/LiberationSans-Bold.ttf"
    "embedded_font_sans_bold"
    "g_font_sans_bold_data"
    FONT_SANS_BOLD_C
    FONT_SANS_BOLD_H
)

embed_font(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/LiberationMono-Regular.ttf"
    "embedded_font_mono"
    "g_font_mono_data"
    FONT_MONO_C
    FONT_MONO_H
)

embed_font(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/cacert.pem"
    "embedded_cacert"
    "g_cacert_pem_data"
    CACERT_C
    CACERT_H
)

add_library(ps5filer_core STATIC
    src/platform/platform.c
    src/config/config.c
    src/fs/fs_ops.c
    src/fs/sha256.c
    src/fs/archive.c
    src/ftp/ftp_server.c
    src/torbox/torbox.c
    src/jobs/job_queue.c
    src/api/control_api.c
    "${CACERT_C}"
    "${CACERT_H}"
)
target_include_directories(ps5filer_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${GENERATED_DIR}"
)
target_link_libraries(ps5filer_core PUBLIC
    PkgConfig::CURL
    PkgConfig::JSONC
    PkgConfig::LIBARCHIVE
    Threads::Threads
)
if(IS_PS5_TARGET)
    target_compile_definitions(ps5filer_core PUBLIC PS5FILER_PS5=1)
    target_link_libraries(ps5filer_core PUBLIC kernel_sys)
endif()

add_executable(ps5filer
    src/main.c
    src/ui/font.c
    src/ui/glyphs.c
    src/ui/input.c
    src/ui/image.c
    src/ui/app.c
    src/ui/render.c
    "${FONT_SANS_C}"
    "${FONT_SANS_H}"
    "${FONT_SANS_BOLD_C}"
    "${FONT_SANS_BOLD_H}"
    "${FONT_MONO_C}"
    "${FONT_MONO_H}"
)

target_include_directories(ps5filer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${GENERATED_DIR}"
)

target_link_libraries(ps5filer PRIVATE
    ps5filer_core
    PkgConfig::SDL2
    PkgConfig::FREETYPE
    PkgConfig::LIBPNG
    PkgConfig::LIBJPEG
    Threads::Threads
    m
)

if(IS_PS5_TARGET)
    set_target_properties(ps5filer PROPERTIES OUTPUT_NAME "ps5filer.elf")
    target_compile_definitions(ps5filer PRIVATE PS5FILER_PS5=1)
    target_link_libraries(ps5filer PRIVATE kernel_sys)
else()
    include(CTest)
    if(BUILD_TESTING)
        add_executable(test_fs_ops tests/test_fs_ops.c)
        target_link_libraries(test_fs_ops PRIVATE ps5filer_core)
        add_test(NAME test_fs_ops COMMAND test_fs_ops)

        add_executable(test_ftp_server tests/test_ftp_server.c)
        target_link_libraries(test_ftp_server PRIVATE ps5filer_core)
        add_test(NAME test_ftp_server COMMAND test_ftp_server)

        add_executable(test_config_archive tests/test_config_archive.c)
        target_link_libraries(test_config_archive PRIVATE ps5filer_core)
        add_test(NAME test_config_archive COMMAND test_config_archive)

        add_executable(test_torbox_and_api tests/test_torbox_and_api.c)
        target_link_libraries(test_torbox_and_api PRIVATE ps5filer_core)
        add_test(NAME test_torbox_and_api COMMAND test_torbox_and_api)
    endif()
endif()
