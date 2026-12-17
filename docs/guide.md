# Production Tracker (`LoggingTracker`) Development Guide

A concise guide to setting up, building, and extending a hybrid **Lua + UE4SS C++ (ImGui/ImPlot)** Palworld analytics mod without hitting common pitfalls.

---

## 1. Recommended Architecture

Separate **game-object collection** from **UI rendering**:

1. **Lua Collector (`Scripts/`)**: Hooks Palworld UFunctions (`PalMapObjectItemContainerModule:OnUpdateContents`), performs an initial scan plus a low-cost periodic rescan (`RESCAN_INTERVAL_MS = 60000`) to pick up newly built facilities and prune dismantled ones, extracts `BaseCampId` and item counts (with `match_by_recipe` filtering for `PalMapObjectConvertItemModel`), accumulates positive production deltas (`diff > 0`), resets native state on save switches (`LoggingTracker_Reset`), and pushes aggregated rows directly to C++ via the in-memory bridge (`LoggingTracker_PushMetric`, zero disk I/O).
2. **C++ Dashboard & Overlay (`cpp/` -> `dlls/main.dll`)**: Stores metrics in a thread-safe ring buffer (`MetricStore`), computes smoothed `items/min` rates with downsampling (<= 300 points) supporting both cross-base totals (`Total (All Bases)`) and per-base views (`All Bases (Per Base)` / individual bases), loads item icons from `assets/icons/<item_id>.png` via Windows WIC (`IconCache`), and renders a resolution-scaled standalone DirectComposition `F8` in-game overlay (`Hidden` -> `Mini HUD` -> `Full Dashboard`) with persistent sort/idle-demotion/HUD settings (`logs/dashboard_settings.ini`).

This avoids needing private Unreal headers (`UEPseudo`) in C++ and allows offline unit testing of the C++ data pipeline without launching the game.

---

## 2. Prerequisites & Version Alignment

Before writing C++ code, check your installed UE4SS build in `UE4SS.log`:
```text
UE4SS - v4.0.0 - Git SHA #30afe5ff
UE4SS Build Configuration: Game__Shipping__Win64 (MSVC)
```

Install the matching toolchain:
- **Visual Studio (2022 or 2026)** with:
  - Workload: **Desktop development with C++**
  - Component: **Windows 11 SDK**
  - Component: **MSVC v143 - VS 2022 C++ x64/x86 build tools** (required for ABI compatibility with `UE4SS.dll`, even on VS 2026)
  - Component: **C++ CMake tools for Windows**
- **Ninja** and **Git**

---

## 3. Clean Setup & Build Steps

### Step 1: Clone `RE-UE4SS` Headers at the Exact Installed Commit
```powershell
git clone https://github.com/UE4SS-RE/RE-UE4SS.git cpp/RE-UE4SS
git -C cpp/RE-UE4SS checkout 30afe5ff
```
*(No submodule init or `UEPseudo` access is needed for the dashboard mod.)*

### Step 2: Generate `UE4SS.lib` from Your Installed `UE4SS.dll`
```powershell
$vcBin = "C:\Program Files\Microsoft Visual Studio\2022\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64"
$dllPath = "C:\Program Files (x86)\Steam\steamapps\common\Palworld\Mods\NativeMods\UE4SS\UE4SS.dll"
New-Item -ItemType Directory -Force -Path "cpp\lib" | Out-Null

$exports = & "$vcBin\dumpbin.exe" /EXPORTS $dllPath | ForEach-Object {
    if ($_ -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(\S+)') { $matches[1] }
}
@("LIBRARY UE4SS", "EXPORTS") + $exports | Set-Content -Encoding ASCII "cpp\lib\UE4SS.def"
& "$vcBin\lib.exe" /NOLOGO /DEF:"cpp\lib\UE4SS.def" /OUT:"cpp\lib\UE4SS.lib" /MACHINE:X64
```

### Step 3: Build with MSVC `v143` + Release CRT (`/MD`)
Close Palworld first (so `dlls/main.dll` is not locked), then run:
```powershell
cmd.exe /c "call ""C:\Program Files\Microsoft Visual Studio\2022\VC\Auxiliary\Build\vcvars64.bat"" -vcvars_ver=14.44 && ""C:\Program Files\Microsoft Visual Studio\2022\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"" -S cpp -B cpp/build -G Ninja -DCMAKE_BUILD_TYPE=Release && ""C:\Program Files\Microsoft Visual Studio\2022\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"" --build cpp/build"
```

### Step 4: Verify Offline Before Launching the Game
```powershell
.\cpp\build\lua_cli.exe tests\test_tracker.lua
.\cpp\build\test_metric_store.exe
```
*(The `lua_cli` target compiles UE4SS's exact `LuaRaw` sources so `Scripts/tracker.lua`, `Scripts/sync_codec.lua`, and `Scripts/config.lua` can be unit-tested offline.)*

### Step 5: Build the Multiplayer Sync `.pak` (UE 5.1.1)
Configure local paths in `.env` (copied from `.env.example`: `UE_ROOT`, `PALWORLD_DIR`, `PALSERVER_DIR`). If modifying `pak/Pal/Content/Mods/LoggingTracker/BP_LoggingTrackerSyncComp.uasset` in Unreal Engine 5.1.1, cook, pack, verify mount paths, and install to `~mods/` via:
```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File pak\build_pak.ps1
```
*(Pass `-SkipCook` to repack and reinstall without re-running `UnrealEditor-Cmd.exe`.)*

### Step 6: Local Dev Sync & Release Packaging
Update `mod_meta.json` once to keep C++ metadata (`mod_meta.hpp`), release ZIPs, and Steam Workshop `Info.json` in sync:
```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\deploy_dev.ps1 -Status   # Check dev vs Steam Workshop status
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\deploy_dev.ps1           # Sync local build to Palworld
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\package_release.ps1      # Build Client/Server release ZIPs
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\package_workshop.ps1     # Stage Steam Workshop package
```

---

## 4. Key Rules to Avoid Common Pitfalls

- **Match ImGui versions exactly**: Check `cpp/RE-UE4SS/deps/third/CMakeLists.txt` for the exact `ocornut/imgui` tag (`v1.92.1` for UE4SS v4.0.0) and use `ImPlot` `master` (v1.0+, `ImPlotSpec` API).
- **Keep ImGui exclusive to the overlay thread**: Avoid sharing ImGui between a UE4SS `register_tab` UI and a standalone overlay; owning a single ImGui/ImPlot context on the overlay thread with standard `malloc/free` eliminates cross-thread context/allocator contention.
- **Clean stale `.obj` files after header layout changes on non-English MSVC**: Ninja parses English `Note: including file:` lines for header dependencies; on localized MSVC (e.g. Korean `참고: 포함 파일:`), rebuild with `--clean-first` or delete affected `.obj` files whenever a `.hpp` struct layout changes.
- **Use DirectComposition for transparent D3D11 overlays**: Prefer `WS_EX_NOREDIRECTIONBITMAP` + `CreateSwapChainForComposition` (`DXGI_ALPHA_MODE_PREMULTIPLIED`) over `LWA_ALPHA`/`LWA_COLORKEY` to get true per-pixel transparency without dimming the game. Lock the overlay thread to `DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2` via `SetThreadDpiAwarenessContext` before creating the window so Windows DWM does not double-scale the overlay on top of ImGui's resolution scaling.
- **Enable cross-thread click-through and focus yielding on DComp overlays**: To let mouse/keyboard input pass through a `WS_EX_NOREDIRECTIONBITMAP` overlay to Palworld, combine `WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE` with `SWP_FRAMECHANGED` (without calling `SetLayeredWindowAttributes`) plus `WM_NCHITTEST -> HTTRANSPARENT` / `WM_MOUSEACTIVATE -> MA_NOACTIVATE`. Only sync window bounds with `SWP_NOZORDER` on actual moves/resizes, and yield to `HWND_NOTOPMOST` + click-through when `GetForegroundWindow()` is another app (e.g. Snipping Tool).
- **Load item icons via Windows WIC**: Decode `assets/icons/<item_id>.png` lazily using built-in `windowscodecs.lib` (`IWICImagingFactory`) into `ID3D11ShaderResourceView` textures—no external image library needed—and defer texture release (`FlushPendingClear()`) until after `Present()`.
- **Short-circuit `OnUpdateContents` hooks**: Never run `GetOuter()` or model reflection on already-`ignored` or transient world objects (`DropItem`, `PickupItem`, `TreasureBox`); check the container GUID key first and return immediately.
- **Measure production with positive deltas only**: For output-only facilities (`PalMapObjectProductItemModel`), sum only `diff > 0` on `OnUpdateContents` so transport Pals and player withdrawals never create negative spikes. For shared input/output facilities (`PalMapObjectConvertItemModel`), enable `match_by_recipe = true` so only the active recipe output item is tracked.
- **Reset native store on save switches**: Call `LoggingTracker_Reset()` from Lua when starting a new session/save so previous save data and stale UI filters are cleared from `MetricStore`.
- **Replicate custom mod state via `ActorComponent` on `PalGameStateInGame`**: Palworld's custom `UPalReplicationGraph` drops standalone `/Game/Mods/` Actors unless `ReplicationEnabler` is installed. Attaching a replicated `ActorComponent` (`Component Replicates = true`) to `PalGameStateInGame` via `AddComponentByClass` + `SetIsReplicated(true)` and calling `FlushNetDormancy()` + `ForceNetUpdate()` on updates replicates cleanly to all clients with zero external dependencies. On UE 5.1 / UE4SS v4, load Blueprint classes via `AssetRegistryHelpers:GetAsset({ PackageName, AssetName })` rather than `LoadAsset()`.
- **Guard against UE4SS Lua `TrivialObject`**: Accessing non-existent UObject fields in Lua returns a `TrivialObject` userdata instead of `nil`. Always validate `type(x) == "number"` for GUIDs and reject `"TrivialObject"` strings.
- **Pin C++ mod DLLs that register Lua C callbacks**: When registering C++ function pointers into Lua via `on_lua_start()`, pin the DLL with `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, ...)` so UE4SS C++ mod restarts (`FreeLibrary` + `LoadLibrary`) never leave running Lua VMs with dangling function pointers.
- **Close Palworld before rebuilding `main.dll`**: Windows locks loaded DLLs; rebuilds succeed in `cpp/build/main.dll` but cannot overwrite `dlls/main.dll` while the game is running.
