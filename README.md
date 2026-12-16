# luatools-arch

Native Arch Linux port of Steam LuaTools. Hooks `steamclient.so`'s
`IClient*Map` vtables and feeds game-side ownership queries from `.lua`
scripts in `~/.local/share/Steam/config/stplug-in/`.

- `LD_PRELOAD` shared library, no kernel component
- Embedded Lua 5.5 runtime, bytecode-compatible with LuaTools-Windows
- Vtable patching with statically resolved slot indices
- Hot-reload via `inotify`
- `.manifest` staging into `appcache/depotcache/`

## What it does

When a game calls `ISteamApps::BIsSubscribedApp()` /
`BIsDlcInstalled()` / `BIsAppInstalled()` through the Steamworks SDK,
the call flows through `CSteamApps` to `IClientAppManagerMap` /
`IClientUserMap` wrappers in `steamclient.so`. `luatools-arch` patches
those wrappers so apps declared in your `.lua` scripts report as owned
and installed. The game launches believing you own it.

Scripts next to a `.manifest` file get the manifest staged into
`appcache/depotcache/` so Steam's downloader picks it up on next scan.

## What it does NOT do

- **Make games appear in the Steam library UI.** The client's library
  panel queries the signed license cache via the concrete `CClientUser`
  / `CClientAppManager` classes. Those are stripped of both symbols and
  RTTI in `steamclient.so` and `steamservice.so`, so the typeinfo-chain
  resolution used here doesn't reach them. Full client-side ownership
  needs Ghidra-level static analysis on the concrete classes — out of
  scope for this project.

- **Download games.** The install trigger lives behind the same
  client-side gate. Launch with `steam -applaunch <appid>` once the
  game is marked owned at the game layer; for content itself, use an
  external depot downloader and drop the result into `steamapps/common/`.

- **Decrypt depot data.** `BGetAppDecryptionKey` is internal to
  `CClientUser` and not exposed as a Map thunk; keys you put in the
  `.lua` are registered but not consumed by any hook in this build.
  Use them as reference data; actual decryption still happens inside
  Steam via its normal path.

- **Hide you from Steam.** No stealth. Steam knows what the preload
  library is doing. Use with an account you don't care about.

## Hooks installed

Resolved against `steamclient.so` BuildID `b3d41995` (12 Nov 2026
x86_64 build, SHA-256
`744bfba676ac5155b8075f22cca7030d90a166761b2f5f17e54a7410d9ad8b92`):

| Class / Method                                 | Vtable Slot |
|------------------------------------------------|:-----------:|
| `IClientUserMap::BIsSubscribedApp`             | 182         |
| `IClientAppManagerMap::GetAppInstallState`     | 4           |
| `IClientAppManagerMap::IsAppDlcInstalled`      | 9           |
| `IClientAppManagerMap::BIsDlcEnabled`          | 11          |
| `IClientAppManagerMap::BIsAppUpToDate`         | 21          |
| `IClientAppManagerMap::GetInstalledDepots`     | 30          |
| `IClientAppsMap::GetDLCCount`                  | 8           |
| `IClientAppsMap::BGetDLCDataByIndex`           | 9           |
| `IClientBillingMap::HasActiveLicense`          | 1           |
| `IClientBillingMap::RequestFreeLicenseForApps` | 6           |

Updated for a new Steam release with:

```bash
luatools-resolve ~/.local/share/Steam/linux64/steamclient.so
```

Paste the output over `kVTables[]` and `kSlots[]` in
`include/steam_interfaces.hpp` and rebuild.

## Install

Dependencies: GCC/Clang with C++20, CMake >= 3.25, Lua 5.5 (or 5.4),
Python 3 (for the resolver).

```bash
sudo pacman -S --needed base-devel cmake lua python
git clone <this repo> luatools-arch
cd luatools-arch
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Arch package:

```bash
makepkg -si
```

Installs to `/usr/lib/luatools/libluatools.so`, with
`luatools-launch` and `luatools-resolve` on `$PATH`.

## Use

Drop `.lua` scripts (bytecode-compatible with LuaTools-Windows) into
`~/.local/share/Steam/config/stplug-in/`. Manifests sitting next to
them are picked up.

```lua
-- example.lua
addappid(400, 1)
setManifestid(401, "1234567890123456789", 0)
decryptionkey(401, "f1d2d2f924e986ac86fdf7b36c94bcdf32beec15af1ac2d55e1aae3d7c2a7eaa")
queuedlc(400, 401)
downloadapp(400)
```

Launch Steam through the wrapper:

```bash
luatools-launch
```

Or wire the preload manually:

```bash
LD_PRELOAD=/usr/lib/luatools/libluatools.so steam
```

Debug:

```bash
LUATOOLS_LOG=debug luatools-launch
```

Once Steam is up, start the game by app id:

```bash
steam -applaunch 400
```

## Lua API

See [`docs/API.md`](docs/API.md). Core functions:

| Function                                                  | Purpose                                           |
|-----------------------------------------------------------|---------------------------------------------------|
| `addappid(id [, disable_updates [, decryption_key]])`     | Declare ownership of `id`                         |
| `setManifestid(depotid, manifestid [, priority])`         | Pin a manifest for a depot                        |
| `decryptionkey(depotid, hex_key)`                         | Register a depot key (64-char hex)                |
| `addlicense(appid)`                                       | Shorthand: ownership without depots               |
| `queuedlc(parent_appid, dlc_appid)`                       | Declare DLC ownership                             |
| `downloadapp(appid)`                                      | Advise backend to trigger download post-load      |
| `setAppInfo(appid, key, value)`                           | Metadata override (`key = "name"` honored)        |

## Environment

| Var              | Meaning                                                   |
|------------------|-----------------------------------------------------------|
| `LUATOOLS_LOG`   | `trace` / `debug` / `info` / `warn` / `error`             |
| `LUATOOLS_SLOTS` | `name:idx,...` per-method slot overrides                  |
| `LUATOOLS_PROBE` | `user,appmanager,apps,billing` — wrap vtable in logger    |

## How it was built

1. **Vtable discovery.** Walk `.data.rel.ro` for triples
   `[offset_to_top=0, typeinfo!=0, slot0 -> .text]`. Read the
   typeinfo's Itanium mangled name. Keep only `IClient<Foo>Map`.

2. **Method name decode.** For each slot's wrapper, scan the first
   0x400 bytes:
   - Any `lea r64, [rip + disp32]` landing in `.rodata` → cache the
     C-string it loads in a 6-entry ring.
   - On the first `call rel32`, the most recent method-shaped string
     is the method name.
   - Shape rule: non-empty, starts with letter / underscore, no
     `/ %` or whitespace, doesn't start with `IClient`.

3. **Emit.** `scripts/luatools-resolve` writes
   C++ initializer lists ready to paste into
   `include/steam_interfaces.hpp`.

4. **Patch.** At runtime, the preload constructor waits for
   `steamclient.so` to load, then writes detour pointers over the
   resolved vtable slots.

Validated against the approach used by SLSsteam-Plus
(`src/vtablescan.cpp`), ported from 32-bit `lea` decoding to x86_64
REX+lea.

## Project layout

```
luatools-arch/
├── CMakeLists.txt
├── PKGBUILD
├── scripts/
│   ├── luatools-launch         # LD_PRELOAD wrapper around steam
│   └── luatools-resolve        # regenerate slot tables from a .so
├── include/
│   ├── luatools.hpp            # Registry, SteamPaths, AppEntry
│   ├── logger.hpp              # std::format-based
│   ├── pattern_scan.hpp        # module + text pattern scan
│   └── steam_interfaces.hpp    # kVTables[] + kSlots[]
├── src/
│   ├── entry.cpp               # __attribute__((constructor)) LD_PRELOAD
│   ├── logger.cpp
│   ├── registry.cpp            # thread-safe ownership state
│   ├── manifest_io.cpp         # stplug-in/ -> depotcache/
│   ├── lua_api.cpp             # addappid, setManifestid, decryptionkey, ...
│   ├── lua_runtime.cpp         # per-script Lua state + loader
│   ├── script_watcher.cpp      # inotify hot-reload
│   ├── inline_hook.cpp         # x86_64 inline trampoline (fallback)
│   ├── pattern_scan.cpp        # dl_iterate_phdr + pattern-mask
│   └── steam_hooks.cpp         # vtable patching + probe mode
└── docs/
    ├── API.md
    └── HOOK-PATTERNS.md
```

## Status (as of 2026-12-16)

What works end-to-end:

- **Injection via `LD_AUDIT`.** Steam's `_v2-entry-point` strips
  `LD_PRELOAD` before the client exec, but pressure-vessel propagates
  `LD_AUDIT` via its bwrap `--ld-audit` argument, so our auditor
  survives the container handoff.
- **Vendored Lua 5.5.1.** The SteamRT3 container does not expose host
  `liblua.so`, so Lua is statically linked into `libluatools.so`.
  No runtime Lua dependency.
- **Lua script loading.** 668-call Borderlands 2 `.lua` (`addappid`,
  `setManifestid`, `addtoken`, `decryptionkey`, `addlicense`) parses
  cleanly; 450+ apps register per script.
- **Vtable resolution.** Live typeinfo-chain scan in the loaded
  process locates the real `.data.rel.ro` vtables for
  `IClientUserMap`, `IClientAppManagerMap`, `IClientAppsMap`,
  `IClientBillingMap`. The committed RVAs point to the first method
  slot (vtable base + 16, past offset_to_top + typeinfo_ptr).
- **Hook install.** 9/9 detours install with valid original function
  pointers that fall inside `.text`.

What is pending:

- **Steam hangs after hooks install** before spawning
  `steamwebhelper`. Process stays in `S` (sleeping) state, loads real
  `appmanifest_*.acf` entries, then blocks. Cause not yet confirmed —
  most likely one detour returning a value that breaks the client's
  app-list enumeration loop (callers probably call `BIsSubscribedApp`
  for every appid 0..N and we now return true for a 450-appid range
  the client never expected). Set `LUATOOLS_NO_HOOKS=1` to bypass the
  patches and confirm Steam boots fully with just the Lua registry
  populated.

### Known limitations

- **Single Steam SDK build supported at a time.** Slot indices are
  baked at compile time. When Steam updates and slot indices drift,
  rerun `luatools-resolve` and rebuild — or re-derive live via the
  typeinfo scan documented in `docs/HOOK-PATTERNS.md`.
- **x86_64 only.** The 32-bit Steam client is handled by
  [SLSsteam-Plus](https://github.com/Hintay/SLSsteam-Plus); this
  project does not target `linux32/steamclient.so`.
- **Game-side only.** Client UI library listing is out of scope — see
  "What it does NOT do".
- **No crash-safety in probe mode.** Wrapping every slot with a
  logging trampoline is a diagnostic tool; expect weird behavior from
  Steam while it's on. Use it to identify slots, then disable.

## Credits

- [SLSsteam-Plus](https://github.com/Hintay/SLSsteam-Plus) — 32-bit
  Linux Steam client mod, source of the vtable-scan + wrapper-parse
  technique ported here to 64-bit.
- [OpenSteamTool](https://github.com/OpenSteam001/OpenSteamTool) —
  Lua loader surface and IPC spec architecture.
- [Open Steamworks](https://github.com/SteamRE/open-steamworks) —
  reverse-engineered Steam interface declarations.
- [vapor-forge](https://github.com/Hintay/vapor-forge) — active Rust
  successor to SLSsteam-Plus.

## License

MIT. See `LICENSE`.
