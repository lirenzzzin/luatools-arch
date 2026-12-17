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
        return;
    }

    // la_objopen can fire before ld.so finishes R_X86_64_RELATIVE relocations
    // on .data.rel.ro, so the vtable slots read as 0x0 and patch_one aborts.
    // Retry a few times with a short delay until the live values appear.
    using namespace std::chrono_literals;
    for (int attempt = 0; attempt < 30; ++attempt) {
        if (luatools::steam::install_hooks()) return;
        luatools::steam::reset_install_flag();
        std::this_thread::sleep_for(200ms);
    }
    LT_ERROR("[audit] install_hooks gave up after retries");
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

// Only the inner `steam` binary loads steamclient.so and runs the IPC
// handlers whose vtables we patch. steamwebhelper is CEF and never resolves
// IClient*Map, and loading our audit lib into its sandboxed GPU/renderer
// children trips the seccomp filter and the GPU process launch fails
// (error 1002 in cef_log), after which CEF gives up.
bool should_audit() {
    if (const char* v = std::getenv("LUATOOLS_FORCE"); v && *v) return true;
    return self_comm() == "steam";
}

} // namespace

extern "C" {

// Exported with default visibility so ld.so finds it. The CMake build uses
// -fvisibility=hidden, so this attribute is required.
__attribute__((visibility("default")))
unsigned int la_version(unsigned int /*version*/) {
    // Must always return LAV_CURRENT. Returning 0 triggers glibc's
    // `unload_audit_module` inconsistency assertion in child processes
    // (rtld.c:887, _ns_loaded != NULL), which crashes the whole exec chain.
    // Per-process gating happens in la_objopen instead.
    //
    // Strip LD_AUDIT when we land in steamwebhelper so the CEF children
    // it execs (zygotes, GPU process, renderers, utilities) do not inherit
    // the auditor. Loading libluatools.so inside those sandboxed children
    // trips the seccomp filter and the GPU subprocess launch fails with
    // "error_code=1002 PROCESS_LAUNCH_FAILED"; after nine attempts CEF
    // kills steamwebhelper and the client loops. Only strip in the exact
    // comm "steamwebhelper" — stripping anywhere else (bash, steam.sh,
    // srt-bwrap, pv-adverb) kills the chain before the inner `steam`
    // binary ever gets our audit loaded.
    if (self_comm() == "steamwebhelper") {
        unsetenv("LD_AUDIT");
    }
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
