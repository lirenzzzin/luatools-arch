#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace luatools::steam {

// Vtable RVAs and slot indices resolved by scripts/luatools-resolve against
// steamclient.so BuildID b3d41995 (12 Nov 2026 x86_64 build).
//
// The resolver walks Itanium typeinfo + statically decodes each wrapper to
// map method name -> slot index. Rerun it after a Steam update to regenerate
// both tables below.

struct VTableSpec {
    const char*   class_name;     // Itanium mangled form, e.g. "14IClientUserMap"
    std::uint64_t vtable_rva;
    std::size_t   slot_count;
};

struct SlotIndex {
    const char* class_short;      // "IClientUserMap" etc, no length prefix
    const char* method;
    std::size_t slot;
};

constexpr VTableSpec kVTables[] = {
    {"14IClientUserMap",       0x2f55270, 260},
    {"20IClientAppManagerMap", 0x2f58078, 115},
    {"14IClientAppsMap",       0x2f57c40,  16},
    {"17IClientBillingMap",    0x2f56fe8,   7},
};

constexpr SlotIndex kSlots[] = {
    {"IClientUserMap",       "BIsSubscribedApp",          182},
    {"IClientAppManagerMap", "GetAppInstallState",          4},
    {"IClientAppManagerMap", "GetAppInstallDir",            5},
    {"IClientAppManagerMap", "IsAppDlcInstalled",           9},
    {"IClientAppManagerMap", "BIsDlcEnabled",              11},
    {"IClientAppManagerMap", "BIsAppUpToDate",             21},
    {"IClientAppManagerMap", "GetInstalledDepots",         30},
    {"IClientAppsMap",       "GetDLCCount",                 8},
    {"IClientAppsMap",       "BGetDLCDataByIndex",          9},
    {"IClientBillingMap",    "RequestFreeLicenseForApps",   6},
    {"IClientBillingMap",    "HasActiveLicense",            1},
};

enum class TargetClass { User, AppManager, Apps, Billing };

constexpr TargetClass class_from_name(std::string_view n) {
    if (n == "IClientUserMap")       return TargetClass::User;
    if (n == "IClientAppManagerMap") return TargetClass::AppManager;
    if (n == "IClientAppsMap")       return TargetClass::Apps;
    return TargetClass::Billing;
}

// Type aliases for detour signatures, keyed to the semantics of each method.
using BIsSubscribedApp_t   = bool (*)(void*, std::uint32_t);
using IsAppDlcInstalled_t  = bool (*)(void*, std::uint32_t, std::uint32_t);
using BIsDlcEnabled_t      = bool (*)(void*, std::uint32_t, std::uint32_t);
using BIsAppUpToDate_t     = bool (*)(void*, std::uint32_t);
using GetAppInstallState_t = std::uint32_t (*)(void*, std::uint32_t);
using GetAppInstallDir_t   = int  (*)(void*, std::uint32_t, char*, std::uint32_t);
using GetInstalledDepots_t = std::uint32_t (*)(void*, std::uint32_t, std::uint32_t*, std::uint32_t);
using GetDLCCount_t        = int  (*)(void*, std::uint32_t);
using BGetDLCDataByIndex_t = bool (*)(void*, std::uint32_t, int, std::uint32_t*, bool*, char*, int);
using HasActiveLicense_t   = bool (*)(void*, std::uint32_t);
using RequestFreeLicense_t = std::uint64_t (*)(void*, const std::uint32_t*, int);

bool install_hooks();
void remove_hooks();
void enable_probe(TargetClass cls);
void** resolve_vtable(TargetClass cls);

} // namespace luatools::steam
