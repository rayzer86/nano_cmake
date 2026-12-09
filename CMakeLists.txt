cmake_minimum_required(VERSION 3.16)

project(
  nano
  VERSION 9.3.0
  DESCRIPTION "Custom CMake fork of GNU nano"
  HOMEPAGE_URL "https://github.com"
  LANGUAGES C)

set(NANO_VERSION_SUFFIX "-custom" CACHE STRING "version suffix")
set(FULL_VERSION "${PROJECT_VERSION}${NANO_VERSION_SUFFIX}")
include(GNUInstallDirs)
set(PROGRAM_PREFIX "" CACHE STRING "Prefix för installerade binärer")
set(PROGRAM_SUFFIX "" CACHE STRING "Suffix för installerade binärer")
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
#set(CMAKE_C_CLANG_TIDY clang-tidy-22)
#set(CMAKE_C_CLANG_TIDY_EXPORT_FIXES_DIR FIXES)

# --- string-settings ---
set(RCFILE_NAME
    ""
    CACHE STRING "Specify an alternate rcfile name (default: .nanorc)")

# --- Feature-flags ---
option(ENABLE_BROWSER "Enable the built-in file browser" ON)
option(ENABLE_COLOR "Enable color and syntax highlighting" ON)
option(ENABLE_COMMENT "Enable the comment/uncomment function" ON)
option(ENABLE_EXTRA "Enable the Easter egg" ON)
option(ENABLE_FORMATTER "Enable the formatting tool" ON)
option(ENABLE_HELP "Enable the built-in help texts" ON)
option(ENABLE_HISTORIES "Enable search and position histories" ON)
option(ENABLE_JUSTIFY "Enable the justify/unjustify functions" ON)
option(ENABLE_LIBMAGIC "Enable detection of file types via libmagic" OFF)
option(ENABLE_LINENUMBERS "Enable line numbering" ON)
option(ENABLE_LINTER "Enable the linting tool" ON)
option(ENABLE_MOUSE "Enable mouse support" ON)
option(ENABLE_MULTIBUFFER "Enable multiple file buffers" ON)
option(ENABLE_NANORC "Enable the use of .nanorc files" ON)
option(ENABLE_NLS "Enable Native Language Support" OFF)
option(ENABLE_OPERATINGDIR "Enable the setting of an operating directory" ON)
option(ENABLE_SPELLER "Enable the spell-checking tool" ON)
option(ENABLE_TABCOMP "Enable the tab-completion functions" ON)
option(ENABLE_UTF8 "Enable UTF-8 support" ON)
option(ENABLE_WORDCOMPLETION "Enable the word-completion function" ON)
option(ENABLE_WRAPPING "Enable all hard-wrapping of text" OFF)
option(NANO_TINY "Enable features for the sake of size" OFF)
option(ENABLE_DEBUG "Enable Debug" OFF)
option(ENABLE_LUA "Aktivera Lua-skriptstöd (nanorc.lua)" ON)
option(USE_TERMBOX2 "Ersätt ncurses med inbyggd termbox2" ON)


# Maps ENABLE_DEBUG -> DEBUG (which nano uses in code)
if(ENABLE_DEBUG)
  set(DEBUG 1)
endif()

# If RCFILE_NAME null, then undef it so nano uses ".nanorc"
if(RCFILE_NAME STREQUAL "")
  unset(RCFILE_NAME)
endif()

# deps
#set(CURSES_NEED_WIDE TRUE)
#find_package(Curses REQUIRED)
find_package(ZLIB REQUIRED)

if(ENABLE_LUA)
    find_package(Lua 5.4 REQUIRED)
endif()

if(ENABLE_LIBMAGIC)
  find_library(MAGIC_LIB magic REQUIRED)
  find_path(MAGIC_INC magic.h REQUIRED)
  set(HAVE_LIBMAGIC 1)
  set(HAVE_MAGIC_H 1)
endif()


if(USE_TERMBOX2)
  set(USE_TERMBOX2 1)
else()
  set(CURSES_NEED_WIDE TRUE)
  find_package(Curses REQUIRED)
endif()

# generate build/config.h
configure_file(${CMAKE_SOURCE_DIR}/cmake_deps/config.h.in
               ${CMAKE_BINARY_DIR}/config.h)

file(GLOB NANO_SOURCES "src/*.c")
add_executable(nano ${NANO_SOURCES})
set_target_properties(nano PROPERTIES
    OUTPUT_NAME "${PROGRAM_PREFIX}nano${PROGRAM_SUFFIX}"
)

target_include_directories(
  nano PRIVATE ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/cmake_deps
               ${CMAKE_SOURCE_DIR}/src ${CURSES_INCLUDE_DIRS} ${LUA_INCLUDE_DIR} ${MAGIC_INC})

target_compile_definitions(
  nano PRIVATE HAVE_CONFIG_H LOCALEDIR="${CMAKE_INSTALL_FULL_LOCALEDIR}"
               SYSCONFDIR="${CMAKE_INSTALL_FULL_SYSCONFDIR}")

target_link_libraries(nano PRIVATE ${CURSES_LIBRARIES} ZLIB::ZLIB ${LUA_LIBRARIES} ${MAGIC_LIB})

if(NOT MSVC AND CMAKE_BUILD_TYPE STREQUAL "Release")
  add_custom_command(TARGET nano POST_BUILD
    COMMAND "${CMAKE_STRIP}" "$<TARGET_FILE:nano>"
    COMMENT "Stripping debug symbols from nano"
  )
endif()

# Im keeping shit as close as possible, so GNUInstallDirs it is
install(TARGETS nano DESTINATION ${CMAKE_INSTALL_BINDIR})
if(EXISTS "${CMAKE_SOURCE_DIR}/syntax")
  install(
    DIRECTORY syntax/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/nano
    FILES_MATCHING
    PATTERN "*.nanorc")
endif()


