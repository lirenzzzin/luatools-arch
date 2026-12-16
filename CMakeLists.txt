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

# Vendored Lua 5.5.1 — static so libluatools.so has no runtime Lua dep.
# The Steam pressure-vessel container only exposes its own /usr/lib, so a
# dynamic liblua on the host cannot be reached at load time.
set(LUA_SRC_DIR ${CMAKE_SOURCE_DIR}/third_party/lua-5.5.1/src)
file(GLOB LUA_CORE_SOURCES
    "${LUA_SRC_DIR}/lapi.c"
    "${LUA_SRC_DIR}/lcode.c"
    "${LUA_SRC_DIR}/lctype.c"
    "${LUA_SRC_DIR}/ldebug.c"
    "${LUA_SRC_DIR}/ldo.c"
    "${LUA_SRC_DIR}/ldump.c"
    "${LUA_SRC_DIR}/lfunc.c"
    "${LUA_SRC_DIR}/lgc.c"
    "${LUA_SRC_DIR}/llex.c"
    "${LUA_SRC_DIR}/lmem.c"
    "${LUA_SRC_DIR}/lobject.c"
    "${LUA_SRC_DIR}/lopcodes.c"
    "${LUA_SRC_DIR}/lparser.c"
    "${LUA_SRC_DIR}/lstate.c"
    "${LUA_SRC_DIR}/lstring.c"
    "${LUA_SRC_DIR}/ltable.c"
    "${LUA_SRC_DIR}/ltm.c"
    "${LUA_SRC_DIR}/lundump.c"
    "${LUA_SRC_DIR}/lvm.c"
    "${LUA_SRC_DIR}/lzio.c"
    "${LUA_SRC_DIR}/lauxlib.c"
    "${LUA_SRC_DIR}/lbaselib.c"
    "${LUA_SRC_DIR}/lcorolib.c"
    "${LUA_SRC_DIR}/ldblib.c"
    "${LUA_SRC_DIR}/liolib.c"
    "${LUA_SRC_DIR}/lmathlib.c"
    "${LUA_SRC_DIR}/loadlib.c"
    "${LUA_SRC_DIR}/loslib.c"
    "${LUA_SRC_DIR}/lstrlib.c"
    "${LUA_SRC_DIR}/ltablib.c"
    "${LUA_SRC_DIR}/lutf8lib.c"
    "${LUA_SRC_DIR}/linit.c"
)
add_library(lua_static STATIC ${LUA_CORE_SOURCES})
target_include_directories(lua_static PUBLIC ${LUA_SRC_DIR})
target_compile_definitions(lua_static PRIVATE LUA_USE_LINUX LUA_USE_READLINE=0)
target_compile_options(lua_static PRIVATE
    -Wno-unused-function -Wno-unused-variable -Wno-sign-compare
    -Wno-unused-parameter -Wno-pedantic -Wno-maybe-uninitialized
    -Wno-stringop-overflow
)

add_library(luatools SHARED
    src/entry.cpp
    src/audit.cpp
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
target_link_libraries(luatools PRIVATE lua_static dl pthread)
set_target_properties(luatools PROPERTIES OUTPUT_NAME "luatools" PREFIX "lib")

install(TARGETS luatools LIBRARY DESTINATION lib/luatools)
install(PROGRAMS
    scripts/luatools-launch
    scripts/luatools-resolve
    DESTINATION bin)
install(FILES docs/API.md docs/HOOK-PATTERNS.md DESTINATION share/doc/luatools)
