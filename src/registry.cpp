#include "luatools.hpp"
#include "logger.hpp"

#include <cstdlib>

namespace luatools {

Registry& Registry::instance() {
    static Registry r;
    return r;
}

void Registry::add_app(const AppEntry& app) {
    std::scoped_lock lk(mtx_);
    auto [it, inserted] = apps_.try_emplace(app.app_id, app);
    if (!inserted) {
        it->second.disable_updates = app.disable_updates || it->second.disable_updates;
        if (!app.name_override.empty()) it->second.name_override = app.name_override;
        for (const auto& d : app.depots) it->second.depots.push_back(d);
        for (auto dlc : app.dlc)         it->second.dlc.insert(dlc);
    }
    for (const auto& d : app.depots) {
        depots_[d.depot_id] = d;
    }
    LT_INFO("registered app {} ({} depots, {} dlc)", app.app_id, app.depots.size(), app.dlc.size());
}

void Registry::set_manifest(DepotId depot, std::string manifest, std::uint32_t priority) {
    std::scoped_lock lk(mtx_);
    auto& e = depots_[depot];
    e.depot_id    = depot;
    e.manifest_id = std::move(manifest);
    e.priority    = priority;
}

void Registry::set_decryption_key(DepotId depot, std::string key) {
    std::scoped_lock lk(mtx_);
    auto& e = depots_[depot];
    e.depot_id        = depot;
    e.decryption_key  = std::move(key);
}

void Registry::add_dlc(AppId app, AppId dlc) {
    std::scoped_lock lk(mtx_);
    apps_[app].app_id = app;
    apps_[app].dlc.insert(dlc);
    // DLC is an app in its own right from Steam's ownership view.
    apps_[dlc].app_id = dlc;
}

bool Registry::is_owned(AppId app) const {
    std::scoped_lock lk(mtx_);
    return apps_.contains(app);
}

bool Registry::is_dlc_installed(AppId app, AppId dlc) const {
    std::scoped_lock lk(mtx_);
    auto it = apps_.find(app);
    if (it == apps_.end()) return false;
    return it->second.dlc.contains(dlc);
}

std::optional<DepotEntry> Registry::depot_for(DepotId depot) const {
    std::scoped_lock lk(mtx_);
    auto it = depots_.find(depot);
    if (it == depots_.end()) return std::nullopt;
    return it->second;
}

std::vector<AppId> Registry::all_apps() const {
    std::scoped_lock lk(mtx_);
    std::vector<AppId> out;
    out.reserve(apps_.size());
    for (const auto& [k, _] : apps_) out.push_back(k);
    return out;
}

void Registry::clear() {
    std::scoped_lock lk(mtx_);
    apps_.clear();
    depots_.clear();
}

SteamPaths SteamPaths::resolve() {
    SteamPaths p;
    const char* home = std::getenv("HOME");
    fs::path base = home ? fs::path(home) : fs::path("/root");

    // Arch default Steam location, with symlink fallback.
    for (const auto& candidate : {
        base / ".local" / "share" / "Steam",
        base / ".steam" / "steam",
        base / ".steam" / "root",
    }) {
        if (fs::exists(candidate / "config")) {
            p.steam_root = candidate;
            break;
        }
    }

    if (p.steam_root.empty()) {
        LT_WARN("could not locate Steam root — falling back to ~/.local/share/Steam");
        p.steam_root = base / ".local" / "share" / "Steam";
    }

    p.stplug_in  = p.steam_root / "config" / "stplug-in";
    p.depotcache = p.steam_root / "appcache" / "depotcache";
    p.appcache   = p.steam_root / "appcache";
    return p;
}

} // namespace luatools
