cmake_minimum_required(VERSION 3.25)
project(luatools-arch LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(
    -Wall -Wextra -Wpedantic
    -fvisibility=hidden
    -fstack-protector-strong
    -D_FORTIFY_SOURCE=2
)

find_package(PkgConfig REQUIRED)
foreach(_m lua-5.5 lua5.5 lua-5.4 lua5.4 lua)
    pkg_check_modules(LUA IMPORTED_TARGET ${_m})
    if(LUA_FOUND)
        message(STATUS "Lua: using pkg-config module '${_m}'")
        break()
    endif()
endforeach()
if(NOT LUA_FOUND)
    message(FATAL_ERROR "No usable Lua pkg-config module found")
endif()

add_library(luatools SHARED
    src/entry.cpp
    src/logger.cpp
    src/registry.cpp
    src/manifest_io.cpp
    src/lua_api.cpp
    src/lua_runtime.cpp
    src/script_watcher.cpp
    src/inline_hook.cpp
    src/pattern_scan.cpp
    src/steam_hooks.cpp
)

target_include_directories(luatools PRIVATE include)
target_link_libraries(luatools PRIVATE PkgConfig::LUA dl pthread)
set_target_properties(luatools PROPERTIES OUTPUT_NAME "luatools" PREFIX "lib")

install(TARGETS luatools LIBRARY DESTINATION lib/luatools)
install(PROGRAMS
    scripts/luatools-launch
    scripts/luatools-resolve
    DESTINATION bin)
install(FILES docs/API.md docs/HOOK-PATTERNS.md DESTINATION share/doc/luatools)
