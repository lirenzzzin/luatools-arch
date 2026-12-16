# Hook Resolution — steamclient.so

Vtable patching of `IClient*Map` classes. Base addresses come from the
Itanium RTTI chain in `.data.rel.ro`; slot indices come from statically
decoding each wrapper's method-name `lea` instruction (adapted from
SLSsteam-Plus's wrapper parser to x86_64).

## Current resolution

steamclient.so BuildID `b3d41995027a49a35a428a09c174724342d6f277`
(12 Nov 2026 x86_64 build).
SHA-256 `744bfba676ac5155b8075f22cca7030d90a166761b2f5f17e54a7410d9ad8b92`.

| Class                   | Vtable RVA  | Slots | Hooked methods                                   |
|-------------------------|-------------|-------|---------------------------------------------------|
| `IClientUserMap`        | `0x2f55270` | 260   | `BIsSubscribedApp` (182)                          |
| `IClientAppManagerMap`  | `0x2f58078` | 115   | `GetAppInstallState` (4), `IsAppDlcInstalled` (9), `BIsDlcEnabled` (11), `BIsAppUpToDate` (21), `GetInstalledDepots` (30) |
| `IClientAppsMap`        | `0x2f57c40` |  16   | `GetDLCCount` (8), `BGetDLCDataByIndex` (9)       |
| `IClientBillingMap`     | `0x2f56fe8` |   7   | `HasActiveLicense` (1), `RequestFreeLicenseForApps` (6) |

Methods tried but not present as Map-wrapper thunks in this build:

- `BGetAppDecryptionKey` — internal-only in `CClientUser`, not routed through IClientUserMap.
- `BIsAppFreeToPlayEligible` — likewise internal to `CClientBilling`.

Internal-only methods need direct inline-hooking on the concrete `CClient*`
class (stripped symbols; Ghidra required). The hooks above cover game-side
ownership, which is what matters for the LuaTools use case.

## How the resolver works

`scripts/luatools-resolve` reads the binary once and emits both tables:

1. **Vtable discovery.** Scan `.data.rel.ro` for triples
   `[offset_to_top=0, typeinfo_ptr != 0, slot0 -> .text]`. Read the
   typeinfo's name string. Keep only entries matching `<len>IClient<Foo>Map`.

2. **Per-slot wrapper parse.** For each slot's function, scan the first
   0x400 bytes:
   - Any `lea r64, [rip + disp32]` whose target lands in `.rodata` gets
     its string content cached in a 6-entry ring buffer.
   - On the first `call rel32` (opcode `E8`), the most recent
     method-shaped string in the ring is the method name.
   - Method-shape rule: non-empty, starts with letter or underscore,
     contains no slash/space/percent, doesn't start with `IClient`.

3. **Emit.** Produce C++ initializer lists for `kVTables[]` and
   `kSlots[]`, ready to paste into `include/steam_interfaces.hpp`.

Validated against the RE approach used by SLSsteam-Plus
(`src/vtablescan.cpp`), ported from 32-bit lea decoding to x86_64 REX+lea.

## Regenerating after a Steam update

```bash
luatools-resolve ~/.local/share/Steam/linux64/steamclient.so
```

Paste the output into `include/steam_interfaces.hpp`, rebuild. A new
build's slot indices may drift when Valve adds or removes methods in
these interfaces; the resolver recovers automatically.

## Env overrides

For emergency slot flips without a rebuild:

```bash
LUATOOLS_SLOTS=BIsSubscribedApp:183,IsAppDlcInstalled:10 luatools-launch
```

Override values beat the baked `kSlots[]` table at install time. Useful
when `luatools-resolve` can't be rerun — e.g., diagnosing a bad slot in
production.

## Probe mode (emergency re-identification)

```bash
LUATOOLS_PROBE=user,appmanager LUATOOLS_LOG=info luatools-launch 2> log
```

Wraps every slot of the chosen class in a logging trampoline that prints
`(self, arg1, arg2)` on invocation. Trigger a known-owned action (install
a game you own), grep the log for your app id, and the slot index is
reported inline. Use this when baked indices break and the resolver
isn't available (e.g., no filesystem access to steamclient.so).

## Env reference

| Var              | Meaning                                                   |
|------------------|-----------------------------------------------------------|
| `LUATOOLS_LOG`   | `trace`/`debug`/`info`/`warn`/`error`                     |
| `LUATOOLS_SLOTS` | `name:idx,...` — per-method slot overrides                |
| `LUATOOLS_PROBE` | `user,appmanager,apps,billing` — wrap whole vtable in log |
