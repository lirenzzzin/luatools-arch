// LD_PRELOAD entry. Kicks off:
//   1. logger config
//   2. path resolution
//   3. hook installation (deferred — steamclient.so loads after main)
//   4. script load + watcher
//
// Because steamclient.so is dlopen'd by the steam process after startup, we
// install hooks lazily: a deferred thread polls dl_iterate_phdr until the
// module appears, then installs and exits.

#include "luatools.hpp"
#include "logger.hpp"
#include "pattern_scan.hpp"
#include "steam_interfaces.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <thread>
#include <unistd.h>

namespace luatools {
    std::size_t load_all_scripts(const SteamPaths& paths);
    void        stage_manifests_from_stplug(const SteamPaths& paths);
    void        start_watcher(const SteamPaths& paths);
    void        stop_watcher();
}

namespace {

std::atomic<bool> g_init{false};

void configure_logger_from_env() {
    const char* v = std::getenv("LUATOOLS_LOG");
    if (!v) return;
    using L = luatools::log::Level;
    if (!std::strcmp(v, "trace")) luatools::log::set_level(L::Trace);
    else if (!std::strcmp(v, "debug")) luatools::log::set_level(L::Debug);
    else if (!std::strcmp(v, "info"))  luatools::log::set_level(L::Info);
    else if (!std::strcmp(v, "warn"))  luatools::log::set_level(L::Warn);
    else if (!std::strcmp(v, "error")) luatools::log::set_level(L::Error);
}

void apply_probe_env() {
    const char* v = std::getenv("LUATOOLS_PROBE");
    if (!v) return;
    using C = luatools::steam::TargetClass;
    std::string s(v);
    for (std::size_t p = 0; p < s.size(); ) {
        auto comma = s.find(',', p);
        auto tok = s.substr(p, (comma == std::string::npos ? s.size() : comma) - p);
        if      (tok == "user")       luatools::steam::enable_probe(C::User);
        else if (tok == "appmanager") luatools::steam::enable_probe(C::AppManager);
        else if (tok == "apps")       luatools::steam::enable_probe(C::Apps);
        else if (tok == "billing")    luatools::steam::enable_probe(C::Billing);
        if (comma == std::string::npos) break;
        p = comma + 1;
    }
}

void defer_hook_install() {
    std::thread([]{
        using namespace std::chrono_literals;
        for (int tries = 0; tries < 300; ++tries) {
            auto m = luatools::scan::find_module("steamclient.so");
            if (m.text_size) {
                if (luatools::steam::install_hooks()) {
                    apply_probe_env();
                    return;
                }
            }
            std::this_thread::sleep_for(100ms);
        }
        LT_ERROR("gave up waiting for steamclient.so after 30s");
    }).detach();
}

} // namespace

extern "C" __attribute__((constructor(65535)))
void luatools_init() {
    if (g_init.exchange(true)) return;

    configure_logger_from_env();
    LT_INFO("luatools preload active (pid={})", static_cast<int>(getpid()));

    auto paths = luatools::SteamPaths::resolve();
    LT_INFO("steam root: {}", paths.steam_root.string());

    luatools::stage_manifests_from_stplug(paths);
    luatools::load_all_scripts(paths);
    luatools::start_watcher(paths);

    defer_hook_install();
}

extern "C" __attribute__((destructor))
void luatools_fini() {
    luatools::stop_watcher();
    luatools::steam::remove_hooks();
    LT_INFO("luatools unloaded");
}
