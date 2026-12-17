#include "luatools.hpp"
#include "logger.hpp"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include <cstring>
#include <string>

namespace luatools {

namespace {

// The per-script accumulator lets `addappid(id)` + `setManifestid(d,m)` land
// on the same AppEntry even though LuaTools scripts call them separately.
struct ScriptCtx {
    AppEntry current;
    bool     has_current = false;
};

ScriptCtx& ctx(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, "luatools.ctx");
    auto* p = static_cast<ScriptCtx*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return *p;
}

void commit(ScriptCtx& c) {
    if (!c.has_current) return;
    Registry::instance().add_app(c.current);
    c.current = {};
    c.has_current = false;
}

std::string hex_to_str(lua_State* L, int idx) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, idx, &len);
    return std::string(s, len);
}

// addappid(appid [, disable_updates [, decryption_key]])
int l_addappid(lua_State* L) {
    auto& c = ctx(L);
    commit(c);

    AppId id = static_cast<AppId>(luaL_checkinteger(L, 1));

    // LUATOOLS_ONLY_APPS="id1,id2,..." — filter: register only these appids.
    // Lets us bisect whether many fake-owned entries break Steam's enum loop.
    if (const char* only = std::getenv("LUATOOLS_ONLY_APPS"); only && *only) {
        std::string s(only);
        std::size_t p = 0; bool keep = false;
        while (p < s.size()) {
            std::size_t c2 = s.find(',', p);
            std::string tok = s.substr(p, (c2 == std::string::npos ? s.size() : c2) - p);
            if (static_cast<AppId>(std::strtoul(tok.c_str(), nullptr, 10)) == id) { keep = true; break; }
            if (c2 == std::string::npos) break;
            p = c2 + 1;
        }
        if (!keep) {
            c.has_current = false;
            return 0;
        }
    }

    c.current.app_id = id;
    c.has_current = true;

    if (lua_isinteger(L, 2) || lua_isboolean(L, 2)) {
        c.current.disable_updates = lua_toboolean(L, 2) != 0;
    }
    if (lua_isstring(L, 3)) {
        DepotEntry self_depot;
        self_depot.depot_id = id;
        self_depot.decryption_key = hex_to_str(L, 3);
        c.current.depots.push_back(self_depot);
    }
    LT_DEBUG("lua addappid({}, upd={})", id, !c.current.disable_updates);
    return 0;
}

// setManifestid(depotid, manifestid [, priority])
int l_setManifestid(lua_State* L) {
    DepotId     depot   = static_cast<DepotId>(luaL_checkinteger(L, 1));
    std::string manifest = luaL_checkstring(L, 2);
    std::uint32_t prio   = lua_isinteger(L, 3) ? static_cast<std::uint32_t>(lua_tointeger(L, 3)) : 0;

    auto& c = ctx(L);
    if (c.has_current) {
        DepotEntry e{ depot, manifest, {}, prio };
        c.current.depots.push_back(e);
    }
    Registry::instance().set_manifest(depot, manifest, prio);
    LT_DEBUG("lua setManifestid({}, {}, prio={})", depot, manifest, prio);
    return 0;
}

// decryptionkey(depotid, hex_key)
int l_decryptionkey(lua_State* L) {
    DepotId depot = static_cast<DepotId>(luaL_checkinteger(L, 1));
    std::string key = hex_to_str(L, 2);

    auto& c = ctx(L);
    if (c.has_current) {
        for (auto& d : c.current.depots) {
            if (d.depot_id == depot) { d.decryption_key = key; return 0; }
        }
        c.current.depots.push_back({depot, {}, key, 0});
    }
    Registry::instance().set_decryption_key(depot, std::move(key));
    return 0;
}

// addlicense(appid)  — treat as plain addappid with no depots
int l_addlicense(lua_State* L) {
    AppId id = static_cast<AppId>(luaL_checkinteger(L, 1));
    AppEntry a; a.app_id = id;
    Registry::instance().add_app(a);
    LT_DEBUG("lua addlicense({})", id);
    return 0;
}

// queuedlc(parent_appid, dlc_appid)
int l_queuedlc(lua_State* L) {
    AppId parent = static_cast<AppId>(luaL_checkinteger(L, 1));
    AppId dlc    = static_cast<AppId>(luaL_checkinteger(L, 2));
    Registry::instance().add_dlc(parent, dlc);
    LT_DEBUG("lua queuedlc({} <- {})", parent, dlc);
    return 0;
}

// downloadapp(appid) — triggered post-load to nudge the client; stubbed here,
// real work happens through steamclient hooks.
int l_downloadapp(lua_State* L) {
    AppId id = static_cast<AppId>(luaL_checkinteger(L, 1));
    LT_INFO("lua downloadapp({}) queued", id);
    return 0;
}

// addtoken(packageid_or_appid, hex_token) — Luie-generated LuaTools emit this
// for package access tokens; stored opaquely in the registry for reference.
// No hook consumes them in this build (CClientApps internal path), but we
// accept the call so Luie scripts load without error.
int l_addtoken(lua_State* L) {
    AppId id = static_cast<AppId>(luaL_checkinteger(L, 1));
    std::string tok = luaL_checkstring(L, 2);
    LT_DEBUG("lua addtoken({}, {} bytes)", id, tok.size());
    // Register as a plain ownership entry so the id is recognized.
    AppEntry a; a.app_id = id;
    Registry::instance().add_app(a);
    return 0;
}

// setAppInfo(appid, key, value) — persisted name/overrides.
int l_setAppInfo(lua_State* L) {
    AppId id   = static_cast<AppId>(luaL_checkinteger(L, 1));
    std::string k = luaL_checkstring(L, 2);
    std::string v = luaL_checkstring(L, 3);
    if (k == "name") {
        AppEntry a; a.app_id = id; a.name_override = v;
        Registry::instance().add_app(a);
    }
    return 0;
}

const luaL_Reg kFuncs[] = {
    {"addappid",      l_addappid},
    {"setManifestid", l_setManifestid},
    {"decryptionkey", l_decryptionkey},
    {"addlicense",    l_addlicense},
    {"queuedlc",      l_queuedlc},
    {"downloadapp",   l_downloadapp},
    {"addtoken",      l_addtoken},
    {"setAppInfo",    l_setAppInfo},
    {nullptr, nullptr}
};

} // namespace

void register_lua_api(lua_State* L) {
    auto* c = static_cast<ScriptCtx*>(lua_newuserdata(L, sizeof(ScriptCtx)));
    new (c) ScriptCtx{};
    lua_setfield(L, LUA_REGISTRYINDEX, "luatools.ctx");

    for (const auto* r = kFuncs; r->name; ++r) {
        lua_pushcfunction(L, r->func);
        lua_setglobal(L, r->name);
    }
}

void finalize_lua_script(lua_State* L) {
    auto& c = ctx(L);
    commit(c);
}

} // namespace luatools
