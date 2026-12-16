#include "luatools.hpp"
#include "logger.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace luatools {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c){ return std::tolower(c); });
    return s;
}

} // namespace

bool copy_manifest_to_depotcache(const fs::path& source, const SteamPaths& paths) {
    std::error_code ec;
    fs::create_directories(paths.depotcache, ec);
    if (ec) {
        LT_ERROR("mkdir {}: {}", paths.depotcache.string(), ec.message());
        return false;
    }

    fs::path dest = paths.depotcache / lower(source.filename().string());
    fs::copy_file(source, dest, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        LT_ERROR("copy {} -> {}: {}", source.string(), dest.string(), ec.message());
        return false;
    }
    LT_INFO("staged manifest {}", dest.filename().string());
    return true;
}

void stage_manifests_from_stplug(const SteamPaths& paths) {
    std::error_code ec;
    if (!fs::exists(paths.stplug_in, ec)) return;

    for (const auto& entry : fs::directory_iterator(paths.stplug_in, ec)) {
        if (!entry.is_regular_file()) continue;
        auto ext = lower(entry.path().extension().string());
        if (ext != ".manifest") continue;
        copy_manifest_to_depotcache(entry.path(), paths);
    }
}

} // namespace luatools
