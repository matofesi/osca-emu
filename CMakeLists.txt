cmake_minimum_required(VERSION 3.20)
project(osca_emu VERSION 0.4.0 LANGUAGES C CXX)
# Release date of this version (AppStream metainfo, shown by flatpak / software centres).
set(OSCA_RELEASE_DATE "2026-12-27")
configure_file(packaging/io.github.osca_emu.metainfo.xml.in ${CMAKE_CURRENT_BINARY_DIR}/io.github.osca_emu.metainfo.xml @ONLY)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(OSCA_BUILD_APP   "Build the SDL2/ImGui emulator application" ON)
option(OSCA_BUILD_TESTS "Build the test programs" ON)

set(THIRD_PARTY ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# Warnings for our own code only (third-party sources are compiled without them).
set(OSCA_WARNINGS -Wall -Wextra -Wshadow -Wno-unused-parameter)

# ---------------------------------------------------------------------------
# Z80 core (floooh/chips z80.h, zlib licence). Compiled as C: its register
# unions use anonymous structs, which are standard C11 but only a compiler
# extension in C++.
# ---------------------------------------------------------------------------
add_library(z80 STATIC core/z80_impl.c)
target_include_directories(z80 PUBLIC ${THIRD_PARTY}/chips)

# ---------------------------------------------------------------------------
# Emulator core: no SDL / ImGui dependency.
# ---------------------------------------------------------------------------
add_library(osca_core STATIC
  core/machine.cpp
  core/video.cpp
  core/blitter.cpp
  core/audio.cpp
  core/linedraw.cpp
  core/ps2.cpp
  core/ps2_text.cpp
  core/sd_card.cpp
  core/sd_host.cpp
  core/fat_image.cpp
  core/fast_run.cpp
  core/serial.cpp
  debug/disasm.cpp
  debug/symbols.cpp
  debug/png.cpp
)
target_include_directories(osca_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(osca_core PUBLIC z80)
target_compile_options(osca_core PRIVATE ${OSCA_WARNINGS})

# ---------------------------------------------------------------------------
# Windowless runner (boot, run N frames, dump screen) - no SDL needed.
# ---------------------------------------------------------------------------
add_executable(osca_headless app/headless.cpp app/paths.cpp app/serial_pty.cpp app/serial_sender.cpp)
target_link_libraries(osca_headless PRIVATE osca_core)
target_compile_options(osca_headless PRIVATE ${OSCA_WARNINGS})
target_compile_definitions(osca_headless PRIVATE OSCA_VERSION="${PROJECT_VERSION}")
if(WIN32)
  # Known folders (paths.cpp); the C / C++ runtime linked in, so only SDL2.dll ships alongside.
  enable_language(RC)
  target_sources(osca_headless PRIVATE packaging/windows/osca.rc)  # manifest: UTF-8 file names
  target_link_libraries(osca_headless PRIVATE shell32 ole32)
  target_link_options(osca_headless PRIVATE -static)
endif()

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
if(OSCA_BUILD_APP)
  find_package(SDL2 REQUIRED CONFIG)

  set(IMGUI_DIR ${THIRD_PARTY}/imgui)
  add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer2.cpp
  )
  target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
  target_link_libraries(imgui PUBLIC SDL2::SDL2)

  # System file dialog: XDG desktop portal over D-Bus (no GTK; works in the Flatpak too).
  set(NFD_PORTAL ON CACHE BOOL "" FORCE)
  set(NFD_WAYLAND OFF CACHE BOOL "" FORCE)  # only for attaching the dialog to our window
  set(NFD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(NFD_INSTALL OFF CACHE BOOL "" FORCE)
  add_subdirectory(${THIRD_PARTY}/nfd EXCLUDE_FROM_ALL)

  add_executable(osca
    app/main.cpp
    app/file_dialog.cpp
    app/keymap.cpp
    app/ui_debugger.cpp
    app/paths.cpp
    app/serial_pty.cpp
    app/serial_sender.cpp
    app/sd_browser.cpp
  )
  if(WIN32)
    target_link_libraries(osca PRIVATE SDL2::SDL2main)  # WinMain -> main; before SDL2 itself
  endif()
  target_link_libraries(osca PRIVATE osca_core imgui SDL2::SDL2 nfd)
  target_compile_options(osca PRIVATE ${OSCA_WARNINGS})
  target_compile_definitions(osca PRIVATE OSCA_VERSION="${PROJECT_VERSION}")
  if(WIN32)
    enable_language(RC)
    target_sources(osca PRIVATE packaging/windows/osca.rc)
    set_target_properties(osca PROPERTIES WIN32_EXECUTABLE ON)  # GUI program: no console window
    target_link_libraries(osca PRIVATE shell32 ole32)
    target_link_options(osca PRIVATE -static)  # SDL2 stays a DLL (linked by full path)
  endif()
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(OSCA_BUILD_TESTS)
  enable_testing()

  add_executable(osca_tests
    tests/test_main.cpp
    tests/test_machine.cpp
    tests/test_bus.cpp
    tests/test_devices.cpp
    tests/test_ps2.cpp
    tests/test_sd.cpp
    tests/test_fat.cpp
    tests/test_fast_run.cpp
    tests/test_video.cpp
    tests/test_linedraw.cpp
  tests/test_audio.cpp
  tests/test_debug.cpp
  )
  target_link_libraries(osca_tests PRIVATE osca_core)
  if(WIN32)
    target_link_options(osca_tests PRIVATE -static)
  endif()
  target_compile_options(osca_tests PRIVATE ${OSCA_WARNINGS})
  add_test(NAME unit COMMAND osca_tests)

  # Z80 instruction exercisers (ZEXDOC / ZEXALL by Frank Cringle, GPL - test data only).
  add_executable(z80_zex tests/z80_zex.cpp)
  target_link_libraries(z80_zex PRIVATE z80)
  target_compile_options(z80_zex PRIVATE ${OSCA_WARNINGS})
  add_test(NAME zexdoc COMMAND z80_zex ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/zexdoc.com)
  add_test(NAME zexall COMMAND z80_zex ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/zexall.com)
  set_tests_properties(zexdoc zexall PROPERTIES LABELS slow TIMEOUT 1800)
endif()

# ---------------------------------------------------------------------------
# Install: cmake --install build [--prefix ~/.local]   (default prefix /usr/local)
# Program data goes to <prefix>/share/osca-emu, where the emulator looks for it.
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS osca_headless RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(OSCA_BUILD_APP)
  install(TARGETS osca RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES packaging/io.github.osca_emu.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES packaging/io.github.osca_emu.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.osca_emu.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
endif()
install(PROGRAMS tools/v6-send tools/mksdimg.sh DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/rom_617.bin data/FLOSv614.OSF data/FLOS_variables.symbol data/OSCA_hardware_equates.asm
        DESTINATION ${CMAKE_INSTALL_DATADIR}/osca-emu)
install(DIRECTORY data/commands DESTINATION ${CMAKE_INSTALL_DATADIR}/osca-emu)
