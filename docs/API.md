# LuaTools API — Arch Port

The Lua surface accepted by scripts in `~/.local/share/Steam/config/stplug-in/`.
Signatures are bytecode-compatible with LuaTools-Windows; behavior differs only
where the Linux client disagrees with the Windows client on an edge case.

## Core

### `addappid(appid [, disable_updates [, decryption_key_hex]])`
Declares ownership of `appid`. `disable_updates` is a truthy flag forwarded
to the update scheduler. `decryption_key_hex` is a 64-char lowercase hex string
representing the depot key for `appid` when the depot id equals the app id.

### `setManifestid(depotid, manifestid [, priority])`
Pins the manifest for `depotid`. Multiple manifests per depot are allowed and
resolved by descending `priority`. Does not require a prior `addappid` — the
depot can be a floating manifest declared for DLC.

### `decryptionkey(depotid, hex_key)`
Standalone decryption-key registration. Use when depot id differs from app id.

### `addlicense(appid)`
Shorthand for `addappid(appid)` with no updates flag. Marks the app as owned
without touching any depot.

### `queuedlc(parent_appid, dlc_appid)`
Declares DLC ownership. `IsAppDlcInstalled` on the client returns true for
the pair.

### `downloadapp(appid)`
Advisory — signals the backend to trigger a download post-load. The Linux
client performs the actual download through the normal install flow once
ownership is granted.

### `setAppInfo(appid, key, value)`
Metadata override. `key = "name"` is the only key honored in this build.

## Lifecycle

1. The preload constructor scans `stplug-in/` on process start.
2. Each `.lua` file runs in its own fresh `lua_State` with the API above
   registered as globals.
3. A per-script accumulator groups `addappid` → `setManifestid` →
   `decryptionkey` calls into a single `AppEntry` committed when the next
   `addappid` or EOF is hit.
4. Any co-located `.manifest` file is copied into `appcache/depotcache/`.
5. An inotify watcher reloads the registry on file change.

## Example

```lua
addappid(1091500, 1)
addappid(1091500, 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")

setManifestid(1091501, "7902697091115087891", 0)
setManifestid(1091502, "4825328604792106392", 0)

decryptionkey(1091501, "f1d2d2f924e986ac86fdf7b36c94bcdf32beec15af1ac2d55e1aae3d7c2a7eaa")
decryptionkey(1091502, "3c363836cf4e16666669a25da280a1865c2d2874c9a0e5a2a52c1b5e4e32d6b5")

queuedlc(1091500, 1234567)

downloadapp(1091500)
```

## Environment

| Variable         | Default | Meaning |
|------------------|---------|---------|
| `LUATOOLS_LOG`   | `info`  | `trace`, `debug`, `info`, `warn`, `error` |
| `STEAM_BIN`      | `steam` | Steam binary to exec from `luatools-launch` |
