#include "luatools.hpp"
#include "logger.hpp"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include <algorithm>
#include <fstream>

namespace luatools {

void register_lua_api(lua_State* L);
void finalize_lua_script(lua_State* L);
bool copy_manifest_to_depotcache(const fs::path& source, const SteamPaths& paths);

namespace {

bool run_one(const fs::path& script, const SteamPaths& paths) {
    lua_State* L = luaL_newstate();
    if (!L) {
        LT_ERROR("luaL_newstate failed for {}", script.string());
        return false;
    }
    luaL_openlibs(L);
    register_lua_api(L);

    LT_DEBUG("exec {}", script.string());
    if (luaL_dofile(L, script.string().c_str()) != LUA_OK) {
        LT_ERROR("lua error in {}: {}", script.string(), lua_tostring(L, -1));
        lua_close(L);
        return false;
    }

    finalize_lua_script(L);
    lua_close(L);

    // Co-located .manifest files next to the script get staged.
    std::error_code ec;
    for (auto& e : fs::directory_iterator(script.parent_path(), ec)) {
        if (!e.is_regular_file()) continue;
        if (e.path().extension() != ".manifest") continue;
        auto stem = e.path().stem().string();
        if (stem.find(script.stem().string()) != std::string::npos
            || stem.find('_') != std::string::npos) {
            copy_manifest_to_depotcache(e.path(), paths);
        }
    }
    return true;
}

} // namespace

std::size_t load_all_scripts(const SteamPaths& paths) {
    std::error_code ec;
    if (!fs::exists(paths.stplug_in, ec)) {
        LT_WARN("stplug-in missing at {}", paths.stplug_in.string());
        return 0;
    }

    std::vector<fs::path> scripts;
    for (auto& e : fs::directory_iterator(paths.stplug_in, ec)) {
        if (!e.is_regular_file()) continue;
        if (e.path().extension() == ".lua") scripts.push_back(e.path());
    }
    std::sort(scripts.begin(), scripts.end());

    std::size_t loaded = 0;
    for (const auto& s : scripts) {
        if (run_one(s, paths)) ++loaded;
    }
    LT_INFO("loaded {} script(s) from {}", loaded, paths.stplug_in.string());
    return loaded;
}

bool reload_script(const fs::path& script, const SteamPaths& paths) {
    return run_one(script, paths);
}

} // namespace luatools
