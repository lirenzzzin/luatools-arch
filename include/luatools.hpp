#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <mutex>

namespace luatools {

namespace fs = std::filesystem;

using AppId   = std::uint32_t;
using DepotId = std::uint32_t;

struct DepotEntry {
    DepotId     depot_id;
    std::string manifest_id;
    std::string decryption_key;
    std::uint32_t priority = 0;
};

struct AppEntry {
    AppId                     app_id;
    bool                      disable_updates = false;
    std::string               name_override;
    std::vector<DepotEntry>   depots;
    std::unordered_set<AppId> dlc;
};

class Registry {
public:
    static Registry& instance();

    void                         add_app(const AppEntry& app);
    void                         set_manifest(DepotId depot, std::string manifest, std::uint32_t priority);
    void                         set_decryption_key(DepotId depot, std::string key);
    void                         add_dlc(AppId app, AppId dlc);
    bool                         is_owned(AppId app) const;
    bool                         is_dlc_installed(AppId app, AppId dlc) const;
    std::optional<DepotEntry>    depot_for(DepotId depot) const;
    std::vector<AppId>           all_apps() const;

    void clear();

private:
    Registry() = default;
    mutable std::mutex                       mtx_;
    std::unordered_map<AppId, AppEntry>      apps_;
    std::unordered_map<DepotId, DepotEntry>  depots_;
};

struct SteamPaths {
    fs::path steam_root;
    fs::path stplug_in;
    fs::path depotcache;
    fs::path appcache;

    static SteamPaths resolve();
};

} // namespace luatools
