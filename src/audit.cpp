// LD_AUDIT entry. Steam's _v2-entry-point strips LD_PRELOAD before the
// client exec, so our .so would fall off the preload chain mid-launch.
// LD_AUDIT is not touched by Steam and survives the container handoff.
//
// Audit libraries run in a separate link namespace from the audited
// process. That is fine for our use because:
//   * la_objopen fires for every library loaded in the main namespace,
//     including steamclient.so, with its base address — exactly what the
//     deferred-init thread needs.
//   * Vtable patching is pure address arithmetic + mprotect; neither
//     crosses namespaces.
//   * The detour functions live in this .so in the audit namespace;
//     calling them from the main namespace via a patched vtable slot
//     works because function pointers are just addresses.

#include "luatools.hpp"
#include "logger.hpp"
#include "pattern_scan.hpp"
#include "steam_interfaces.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <string>
#include <string_view>
#include <thread>
#include <unistd.h>

namespace luatools {
    std::size_t load_all_scripts(const SteamPaths& paths);
    void        stage_manifests_from_stplug(const SteamPaths& paths);
    void        start_watcher(const SteamPaths& paths);
}

namespace {

std::atomic<bool> g_audit_fired{false};
std::atomic<std::uintptr_t> g_steamclient_base{0};

void activate(std::uintptr_t base) {
    if (g_audit_fired.exchange(true)) return;

    g_steamclient_base.store(base, std::memory_order_release);
    LT_INFO("[audit] steamclient.so loaded at {:#x} — activating", base);

    // Hand the base to the hook layer so it does not have to walk the link
    // map (which is namespace-private in audit mode).
    luatools::steam::set_steamclient_base(base);

    auto paths = luatools::SteamPaths::resolve();
    LT_INFO("[audit] steam root: {}", paths.steam_root.string());
    luatools::stage_manifests_from_stplug(paths);
    luatools::load_all_scripts(paths);
    luatools::start_watcher(paths);

    if (std::getenv("LUATOOLS_NO_HOOKS")) {
        LT_INFO("[audit] LUATOOLS_NO_HOOKS set — skipping hook install");
    } else if (!luatools::steam::install_hooks()) {
        LT_ERROR("[audit] install_hooks failed");
    }
}

std::string self_comm() {
    FILE* f = std::fopen("/proc/self/comm", "r");
    if (!f) return {};
    char buf[32] = {0};
    (void)!std::fgets(buf, sizeof(buf), f);
    std::fclose(f);
    std::string s(buf);
    if (!s.empty() && s.back() == '\n') s.pop_back();
    return s;
}

bool should_audit() {
    if (const char* v = std::getenv("LUATOOLS_FORCE"); v && *v) return true;
    static const char* kAllow[] = {
        "steam", "steamwebhelper", "steamclient", "gameoverlayui"
    };
    const std::string c = self_comm();
    for (const char* a : kAllow) if (c == a) return true;
    return false;
}

} // namespace

extern "C" {

// Exported with default visibility so ld.so finds it. The CMake build uses
// -fvisibility=hidden, so this attribute is required.
__attribute__((visibility("default")))
unsigned int la_version(unsigned int /*version*/) {
    // Returning 0 trips `unload_audit_module` assertion in some glibc
    // builds — always return LAV_CURRENT and filter inside la_objopen.
    (void)self_comm;
    return LAV_CURRENT;
}

// Called for every shared object load in the main namespace. Watch for
// steamclient.so; when seen, kick activation on a worker thread so this
// callback returns promptly. Per-process gating happens here since
// la_version has to return LAV_CURRENT unconditionally.
__attribute__((visibility("default")))
unsigned int la_objopen(struct link_map* lm,
                        Lmid_t /*lmid*/,
                        uintptr_t* /*cookie*/) {
    if (!should_audit()) return 0;
    if (!lm || !lm->l_name) return 0;
    const char* n = lm->l_name;
    const char* slash = std::strrchr(n, '/');
    const char* base_name = slash ? slash + 1 : n;
    if (std::strcmp(base_name, "steamclient.so") == 0) {
        auto base = static_cast<std::uintptr_t>(lm->l_addr);
        LT_INFO("[audit] saw steamclient.so load @ {:#x}", base);
        std::thread(activate, base).detach();
    }
    return 0;
}

} // extern "C"
