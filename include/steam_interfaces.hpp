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

// RVAs point to the first METHOD slot (vtable base + 16, past offset_to_top
// and typeinfo_ptr). Resolved live via typeinfo-chain scan of the loaded
// process memory because the resolver's static output was wrong.
constexpr VTableSpec kVTables[] = {
    {"14IClientUserMap",       0x34eb820, 260},
    {"20IClientAppManagerMap", 0x34ee658, 115},
    {"14IClientAppsMap",       0x34ee218,  16},
    {"17IClientBillingMap",    0x34ed5a0,   7},
};

constexpr SlotIndex kSlots[] = {
    {"IClientUserMap",       "BIsSubscribedApp",                182},
    {"IClientUserMap",       "GetSubscribedApps",               183},
    {"IClientUserMap",       "BUpdateAppOwnershipTicket",        69},
    {"IClientUserMap",       "IsUserSubscribedAppInTicket",     119},
    {"IClientUserMap",       "GetAppOwnershipTicketExtendedData", 106},
    {"IClientAppManagerMap", "GetAppInstallState",                4},
    {"IClientAppManagerMap", "GetAppInstallDir",                  5},
    {"IClientAppManagerMap", "IsAppDlcInstalled",                 9},
    {"IClientAppManagerMap", "BIsDlcEnabled",                    11},
    {"IClientAppManagerMap", "BIsAppUpToDate",                   21},
    {"IClientAppManagerMap", "GetInstalledDepots",               30},
    {"IClientAppsMap",       "GetDLCCount",                       8},
    {"IClientAppsMap",       "BGetDLCDataByIndex",                9},
    {"IClientBillingMap",    "RequestFreeLicenseForApps",         6},
    {"IClientBillingMap",    "HasActiveLicense",                  1},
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

// IClientUserMap ownership-list / ticket surface — needed for the library UI
// to display spoofed apps and for Steam's install flow to pass licensing.
using GetSubscribedApps_t          = std::uint32_t (*)(void*, std::uint32_t*, std::uint32_t, std::uint8_t);
using BUpdateAppOwnershipTicket_t  = std::uint32_t (*)(void*, std::uint32_t, bool);
using IsUserSubscribedAppInTicket_t = std::uint8_t (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t);

bool install_hooks();
void remove_hooks();
void enable_probe(TargetClass cls);
void** resolve_vtable(TargetClass cls);

// Set when steamclient.so's base address is known from LD_AUDIT la_objopen.
// In the audit namespace dl_iterate_phdr cannot see the main namespace, so
// install_hooks must take the base this way.
void set_steamclient_base(std::uintptr_t base);

// Allow install_hooks to be retried after it returned without patching
// anything (e.g. because .data.rel.ro relocations had not yet been applied
// when la_objopen fired).
void reset_install_flag();

} // namespace luatools::steam
