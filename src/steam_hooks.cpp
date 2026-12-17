// Vtable patching for IClient*Map in steamclient.so.
//
// Tables in steam_interfaces.hpp hold the RVAs and slot indices resolved by
// scripts/luatools-resolve. When Steam updates, rerun that resolver and paste
// in new tables; this file does not change.

#include "luatools.hpp"
#include "logger.hpp"
#include "pattern_scan.hpp"
#include "steam_interfaces.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>
#include <unordered_set>
#include <vector>

namespace luatools::steam {

std::atomic<std::uintptr_t> g_explicit_sc_base{0};

void set_steamclient_base(std::uintptr_t base) {
    g_explicit_sc_base.store(base, std::memory_order_release);
}

std::atomic<bool> g_installed{false};

void reset_install_flag() {
    g_installed.store(false, std::memory_order_release);
}


namespace {

constexpr std::size_t kClassCount = 4;

struct LiveVTable {
    void**      base       = nullptr;
    std::size_t slot_count = 0;
};
std::array<LiveVTable, kClassCount> g_vtables{};


struct SavedSlot {
    TargetClass cls;
    std::size_t slot;
    void*       orig;
};
std::vector<SavedSlot> g_saved;

bool page_rw(void* addr, std::size_t len) {
    long pg = sysconf(_SC_PAGESIZE);
    auto a  = reinterpret_cast<std::uintptr_t>(addr);
    void* p = reinterpret_cast<void*>(a & ~(pg - 1));
    std::size_t span = ((a + len) - reinterpret_cast<std::uintptr_t>(p) + pg - 1) & ~(pg - 1);
    return mprotect(p, span, PROT_READ | PROT_WRITE) == 0;
}

bool page_rx(void* addr, std::size_t len) {
    long pg = sysconf(_SC_PAGESIZE);
    auto a  = reinterpret_cast<std::uintptr_t>(addr);
    void* p = reinterpret_cast<void*>(a & ~(pg - 1));
    std::size_t span = ((a + len) - reinterpret_cast<std::uintptr_t>(p) + pg - 1) & ~(pg - 1);
    return mprotect(p, span, PROT_READ) == 0;
}

// ---- originals ----
BIsSubscribedApp_t   orig_BIsSubscribedApp   = nullptr;
IsAppDlcInstalled_t  orig_IsAppDlcInstalled  = nullptr;
BIsDlcEnabled_t      orig_BIsDlcEnabled      = nullptr;
BIsAppUpToDate_t     orig_BIsAppUpToDate     = nullptr;
GetAppInstallState_t orig_GetAppInstallState = nullptr;
GetDLCCount_t        orig_GetDLCCount        = nullptr;
BGetDLCDataByIndex_t orig_BGetDLCDataByIndex = nullptr;
HasActiveLicense_t   orig_HasActiveLicense   = nullptr;
RequestFreeLicense_t orig_RequestFreeLicense = nullptr;
GetSubscribedApps_t           orig_GetSubscribedApps           = nullptr;
BUpdateAppOwnershipTicket_t   orig_BUpdateAppOwnershipTicket   = nullptr;
IsUserSubscribedAppInTicket_t orig_IsUserSubscribedAppInTicket = nullptr;

// ---- detours ----
bool det_BIsSubscribedApp(void* self, std::uint32_t appid) {
    if (Registry::instance().is_owned(appid)) {
        LT_TRACE("[hook] BIsSubscribedApp({}) -> true", appid);
        return true;
    }
    return orig_BIsSubscribedApp(self, appid);
}

bool det_IsAppDlcInstalled(void* self, std::uint32_t app, std::uint32_t dlc) {
    if (Registry::instance().is_dlc_installed(app, dlc)) {
        LT_TRACE("[hook] IsAppDlcInstalled({},{}) -> true", app, dlc);
        return true;
    }
    return orig_IsAppDlcInstalled(self, app, dlc);
}

bool det_BIsDlcEnabled(void* self, std::uint32_t app, std::uint32_t dlc) {
    if (Registry::instance().is_dlc_installed(app, dlc)) return true;
    return orig_BIsDlcEnabled(self, app, dlc);
}

bool det_BIsAppUpToDate(void* self, std::uint32_t appid) {
    if (Registry::instance().is_owned(appid)) return true;
    return orig_BIsAppUpToDate(self, appid);
}

std::uint32_t det_GetAppInstallState(void* self, std::uint32_t appid) {
    std::uint32_t r = orig_GetAppInstallState(self, appid);
    if (Registry::instance().is_owned(appid)) {
        // bit 0x4 is "fully installed" in observed layouts
        r |= 0x4;
    }
    return r;
}

int det_GetDLCCount(void* self, std::uint32_t appid) {
    // Not synthesized — fall through so the client's own count is authoritative.
    return orig_GetDLCCount(self, appid);
}

bool det_BGetDLCDataByIndex(void* self, std::uint32_t appid, int idx,
                            std::uint32_t* dlc_id_out, bool* available_out,
                            char* name_out, int name_cap) {
    return orig_BGetDLCDataByIndex(self, appid, idx, dlc_id_out, available_out, name_out, name_cap);
}

bool det_HasActiveLicense(void* self, std::uint32_t appid) {
    if (Registry::instance().is_owned(appid)) return true;
    return orig_HasActiveLicense(self, appid);
}

std::uint64_t det_RequestFreeLicense(void* self, const std::uint32_t* apps, int count) {
    // Pass-through: used proactively to ask Steam to grant free licenses for
    // apps already in our registry.
    return orig_RequestFreeLicense(self, apps, count);
}

// Returns the client's full owned-appid list to the UI. Append our registered
// appids that aren't already there — this is what makes the library listing
// show spoofed apps. Steam only pays attention to the first `size` entries,
// so we respect the cap.
std::uint32_t det_GetSubscribedApps(void* self, std::uint32_t* out,
                                    std::uint32_t size, std::uint8_t flag) {
    std::uint32_t count = orig_GetSubscribedApps(self, out, size, flag);
    if (!out || count >= size) return count;

    auto owned = Registry::instance().all_apps();
    std::unordered_set<std::uint32_t> seen;
    seen.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) seen.insert(out[i]);

    std::uint32_t added = 0;
    for (auto id : owned) {
        if (count >= size) break;
        if (seen.insert(id).second) {
            out[count++] = id;
            ++added;
        }
    }
    LT_TRACE("[hook] GetSubscribedApps -> {} (added {})", count, added);
    return count;
}

// Ownership-ticket update. For spoofed apps Steam would call the server and
// fail ("no license"); return 1 (success) so the install flow proceeds.
std::uint32_t det_BUpdateAppOwnershipTicket(void* self, std::uint32_t appid, bool stale) {
    if (Registry::instance().is_owned(appid)) {
        LT_TRACE("[hook] BUpdateAppOwnershipTicket({}) -> 1 (spoof)", appid);
        return 1;
    }
    return orig_BUpdateAppOwnershipTicket(self, appid, stale);
}

// Is the user subscribed to this app per the (server-signed) ownership ticket?
// For spoofed apps return 1 so the client's install path accepts them.
std::uint8_t det_IsUserSubscribedAppInTicket(void* self, std::uint32_t steamid,
                                             std::uint32_t a2, std::uint32_t a3,
                                             std::uint32_t appid) {
    if (Registry::instance().is_owned(appid)) {
        LT_TRACE("[hook] IsUserSubscribedAppInTicket({}) -> 1 (spoof)", appid);
        return 1;
    }
    return orig_IsUserSubscribedAppInTicket(self, steamid, a2, a3, appid);
}

// ---- hook table ----
struct HookTarget {
    const char*  class_short;
    const char*  method;
    void**       orig_slot;
    void*        detour;
};

const HookTarget kHooks[] = {
    {"IClientUserMap",       "BIsSubscribedApp",
        reinterpret_cast<void**>(&orig_BIsSubscribedApp),
        reinterpret_cast<void*>(det_BIsSubscribedApp)},
    {"IClientAppManagerMap", "IsAppDlcInstalled",
        reinterpret_cast<void**>(&orig_IsAppDlcInstalled),
        reinterpret_cast<void*>(det_IsAppDlcInstalled)},
    {"IClientAppManagerMap", "BIsDlcEnabled",
        reinterpret_cast<void**>(&orig_BIsDlcEnabled),
        reinterpret_cast<void*>(det_BIsDlcEnabled)},
    {"IClientAppManagerMap", "BIsAppUpToDate",
        reinterpret_cast<void**>(&orig_BIsAppUpToDate),
        reinterpret_cast<void*>(det_BIsAppUpToDate)},
    {"IClientAppManagerMap", "GetAppInstallState",
        reinterpret_cast<void**>(&orig_GetAppInstallState),
        reinterpret_cast<void*>(det_GetAppInstallState)},
    {"IClientAppsMap",       "GetDLCCount",
        reinterpret_cast<void**>(&orig_GetDLCCount),
        reinterpret_cast<void*>(det_GetDLCCount)},
    {"IClientAppsMap",       "BGetDLCDataByIndex",
        reinterpret_cast<void**>(&orig_BGetDLCDataByIndex),
        reinterpret_cast<void*>(det_BGetDLCDataByIndex)},
    {"IClientBillingMap",    "HasActiveLicense",
        reinterpret_cast<void**>(&orig_HasActiveLicense),
        reinterpret_cast<void*>(det_HasActiveLicense)},
    {"IClientBillingMap",    "RequestFreeLicenseForApps",
        reinterpret_cast<void**>(&orig_RequestFreeLicense),
        reinterpret_cast<void*>(det_RequestFreeLicense)},
    {"IClientUserMap",       "GetSubscribedApps",
        reinterpret_cast<void**>(&orig_GetSubscribedApps),
        reinterpret_cast<void*>(det_GetSubscribedApps)},
    {"IClientUserMap",       "BUpdateAppOwnershipTicket",
        reinterpret_cast<void**>(&orig_BUpdateAppOwnershipTicket),
        reinterpret_cast<void*>(det_BUpdateAppOwnershipTicket)},
    {"IClientUserMap",       "IsUserSubscribedAppInTicket",
        reinterpret_cast<void**>(&orig_IsUserSubscribedAppInTicket),
        reinterpret_cast<void*>(det_IsUserSubscribedAppInTicket)},
};

std::size_t override_for(std::string_view method);

std::size_t lookup_slot(std::string_view cls, std::string_view method) {
    if (auto ov = override_for(method); ov != static_cast<std::size_t>(-1))
        return ov;
    for (const auto& e : kSlots) {
        if (e.class_short == cls && e.method == method) return e.slot;
    }
    return static_cast<std::size_t>(-1);
}

// Per-hook runtime slot override from env, picked up by lookup_slot().
std::vector<std::pair<std::string, std::size_t>> g_overrides;

void parse_env_overrides() {
    const char* e = std::getenv("LUATOOLS_SLOTS");
    if (!e) return;
    std::string s{e};
    for (std::size_t p = 0; p < s.size(); ) {
        auto comma = s.find(',', p);
        auto tok = s.substr(p, (comma == std::string::npos ? s.size() : comma) - p);
        auto col = tok.find(':');
        if (col != std::string::npos) {
            auto name = tok.substr(0, col);
            auto idx  = static_cast<std::size_t>(std::strtoul(tok.c_str() + col + 1, nullptr, 10));
            g_overrides.emplace_back(name, idx);
            LT_INFO("env slot override: {} -> {}", name, idx);
        }
        if (comma == std::string::npos) break;
        p = comma + 1;
    }
}

std::size_t override_for(std::string_view method) {
    for (const auto& [n, idx] : g_overrides) if (n == method) return idx;
    return static_cast<std::size_t>(-1);
}

bool resolve_vtable_live(const VTableSpec& spec, LiveVTable& out) {
    std::uintptr_t base = g_explicit_sc_base.load(std::memory_order_acquire);
    if (!base) {
        auto mod = scan::find_module("steamclient.so");
        if (!mod.text_size) return false;
        base = mod.base;
    }
    out.base = reinterpret_cast<void**>(base + spec.vtable_rva);
    out.slot_count = spec.slot_count;
    return true;
}

LiveVTable* vtable_for(TargetClass cls) {
    return &g_vtables[static_cast<int>(cls)];
}

bool patch_one(const HookTarget& h) {
    auto cls = class_from_name(h.class_short);
    auto* vt = vtable_for(cls);
    if (!vt->base) return false;

    std::size_t slot = lookup_slot(h.class_short, h.method);
    if (slot == static_cast<std::size_t>(-1)) {
        LT_WARN("hook {}::{}: slot not found in kSlots[]", h.class_short, h.method);
        return false;
    }
    if (slot >= vt->slot_count) {
        LT_ERROR("hook {}::{}: slot {} beyond vtable size {}", h.class_short, h.method, slot, vt->slot_count);
        return false;
    }

    void** slot_addr = vt->base + slot;

    // Sanity check: a vtable slot MUST contain a userspace function pointer
    // (high bit cleared, canonical). Garbage bytes mean the RVA is wrong
    // and we would corrupt executable code — refuse to patch.
    auto candidate = reinterpret_cast<std::uintptr_t>(*slot_addr);
    if (candidate < 0x400000ULL || candidate >= 0x0000800000000000ULL) {
        LT_ERROR("hook {}::{}: slot[{}] = {:#x} not a function pointer — aborting patch",
                 h.class_short, h.method, slot, candidate);
        return false;
    }

    if (!page_rw(slot_addr, sizeof(void*))) {
        LT_ERROR("hook {}::{}: mprotect RW failed", h.class_short, h.method);
        return false;
    }
    *h.orig_slot = *slot_addr;
    *slot_addr   = h.detour;
    page_rx(slot_addr, sizeof(void*));

    g_saved.push_back({cls, slot, *h.orig_slot});
    LT_INFO("hooked {}::{} @ slot[{}] (orig={:p})", h.class_short, h.method, slot, *h.orig_slot);
    return true;
}

} // namespace

void** resolve_vtable(TargetClass cls) {
    return vtable_for(cls)->base;
}

bool install_hooks() {
    if (g_installed.exchange(true)) return true;

    for (std::size_t i = 0; i < std::size(kVTables); ++i) {
        if (!resolve_vtable_live(kVTables[i], g_vtables[i])) {
            LT_WARN("vtable resolve failed: {}", kVTables[i].class_name);
        } else {
            LT_INFO("vtable {} @ {:p} ({} slots expected)",
                    kVTables[i].class_name,
                    static_cast<void*>(g_vtables[i].base),
                    g_vtables[i].slot_count);
        }
    }

    parse_env_overrides();

    // LUATOOLS_SKIP="method1,method2,..." — hooks to omit for bisection.
    std::string skip_env;
    if (const char* v = std::getenv("LUATOOLS_SKIP"); v) skip_env = v;
    auto is_skipped = [&](std::string_view name) {
        std::size_t p = 0;
        while (p < skip_env.size()) {
            std::size_t c = skip_env.find(',', p);
            std::string_view tok = (c == std::string::npos)
                ? std::string_view(skip_env).substr(p)
                : std::string_view(skip_env).substr(p, c - p);
            if (tok == name) return true;
            if (c == std::string::npos) break;
            p = c + 1;
        }
        return false;
    };

    std::size_t ok = 0, skipped = 0;
    for (const auto& h : kHooks) {
        if (is_skipped(h.method)) {
            LT_INFO("skip hook {}::{} (LUATOOLS_SKIP)", h.class_short, h.method);
            ++skipped;
            continue;
        }
        if (patch_one(h)) ++ok;
    }
    LT_INFO("hooks installed: {}/{} (skipped {})", ok, std::size(kHooks), skipped);
    return ok > 0 || skipped > 0;
}

void remove_hooks() {
    for (auto& s : g_saved) {
        auto* vt = vtable_for(s.cls);
        if (!vt->base) continue;
        void** slot_addr = vt->base + s.slot;
        if (page_rw(slot_addr, sizeof(void*))) {
            *slot_addr = s.orig;
            page_rx(slot_addr, sizeof(void*));
        }
    }
    g_saved.clear();
}

// ---- probe mode (unchanged — kept for emergency re-identification) ---------
//
// Per-slot stubs that log (self, arg1, arg2) on every call. Useful if a
// Steam update breaks the baked slot indices and you need to re-identify
// methods by triggering a known-owned action.

namespace probe {

struct Entry { void* orig; const char* cls; std::size_t slot; };
std::vector<Entry> g_entries;
std::mutex          g_mtx;

extern "C" std::uint64_t probe_dispatch(std::uint64_t slot_idx,
                                        void* self, std::uint64_t a1,
                                        std::uint64_t a2) {
    Entry* e = nullptr;
    {
        std::scoped_lock lk(g_mtx);
        if (slot_idx < g_entries.size()) e = &g_entries[slot_idx];
    }
    if (!e) return 0;
    LT_INFO("[probe] {}::[{}] self={:p} a1={} a2={}",
            e->cls, e->slot, self, a1, a2);
    using Fn = std::uint64_t (*)(void*, std::uint64_t, std::uint64_t);
    return reinterpret_cast<Fn>(e->orig)(self, a1, a2);
}

std::uint8_t* emit_stub(std::size_t slot_idx) {
    constexpr std::size_t kStubSize = 32;
    auto* p = static_cast<std::uint8_t*>(
        mmap(nullptr, kStubSize, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (p == MAP_FAILED) return nullptr;
    std::size_t i = 0;
    p[i++] = 0x48; p[i++] = 0x89; p[i++] = 0xD1;
    p[i++] = 0x48; p[i++] = 0x89; p[i++] = 0xF2;
    p[i++] = 0x48; p[i++] = 0x89; p[i++] = 0xFE;
    p[i++] = 0x48; p[i++] = 0xBF;
    std::memcpy(p + i, &slot_idx, 8); i += 8;
    p[i++] = 0x48; p[i++] = 0xB8;
    auto disp = reinterpret_cast<std::uintptr_t>(&probe_dispatch);
    std::memcpy(p + i, &disp, 8); i += 8;
    p[i++] = 0xFF; p[i++] = 0xE0;
    return p;
}

void enable(TargetClass cls) {
    auto* vt = vtable_for(cls);
    if (!vt->base) return;
    const char* cls_name = [&]{
        switch (cls) {
            case TargetClass::User:       return "IClientUserMap";
            case TargetClass::AppManager: return "IClientAppManagerMap";
            case TargetClass::Apps:       return "IClientAppsMap";
            case TargetClass::Billing:    return "IClientBillingMap";
        }
        return "?";
    }();

    LT_INFO("[probe] wiring {} ({} slots)", cls_name, vt->slot_count);
    if (!page_rw(vt->base, vt->slot_count * sizeof(void*))) {
        LT_ERROR("[probe] mprotect failed");
        return;
    }
    std::scoped_lock lk(g_mtx);
    std::size_t base_idx = g_entries.size();
    for (std::size_t s = 0; s < vt->slot_count; ++s) {
        auto* stub = emit_stub(base_idx + s);
        if (!stub) break;
        g_entries.push_back({vt->base[s], cls_name, s});
        vt->base[s] = stub;
    }
    page_rx(vt->base, vt->slot_count * sizeof(void*));
}

} // namespace probe

void enable_probe(TargetClass cls) { probe::enable(cls); }

} // namespace luatools::steam
