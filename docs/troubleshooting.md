# Production Tracker (`LoggingTracker`) Troubleshooting & Verification Log

## 1. Verification Summary

### Lua Collector (`Scripts/`)
- **Sources**: `UE4SS.log`, `logs/production_metrics.csv` (0 runtime errors)
- **Verified Behavior**:
  - Base camp ID (`base_camp_id`) is cleanly separated from world objects (`world`).
  - Logging Sites (`logging`, `Wood`) and Mining Sites (`mining`, `Stone`) are tracked simultaneously and written to time-series CSV.
  - Transport Pal withdrawals (`current_stock` decreasing) leave `produced_delta = 0` and `produced_total` unchanged, confirming zero negative distortion.

### C++ ImPlot Dashboard (`cpp/` -> `dlls/main.dll`)
- **Sources**: In-game `UE4SS Debugging Tools (v4.0.0 - 30afe5ff)` `Production Dashboard` tab, `test_metric_store.exe`
- **Verified Behavior**:
  - Live shaded line chart renders `Wood (logging)` and `Stone (mining)` `items/min` smoothly with interactive filters (`Base`, `Facility`, `Metric`, `Window`, `Auto-Fit Y`).
  - Summary table stock counts match in-game facility UI in real time (e.g. Logging Site `Wood 3/9999` == dashboard `Stock: 3`).

---

## 2. Lua Mod Issues Resolved

### (1) Empty `mapObjectId` causing `tracked_facilities=0`
- **Symptom**: Initial scan detected 52 containers, but all logged `mapObjectId=`, `baseCampId=world`, and `category=ignored`.
- **Cause**: Querying only `UPalMapObjectItemContainerModule:GetOwnerModel()` failed to reach the owning model; the module is attached through the `GetOuter()` chain.
- **Fix**: Added `CollectOwnerCandidates()` in `Scripts/pal_api.lua` to traverse `GetOuter()` -> `GetModel()` / `GetMapObjectModel()` / `GetOwnerModel()`.

### (2) `FormatGuid()` runtime error (`got TrivialObject`)
- **Symptom**: Repeated error every second: `pal_api.lua:39: bad argument #2 to 'format' (number expected, got TrivialObject)`, halting the initial scan.
- **Cause**: In UE4SS Lua, accessing a non-existent property (`.A`, `.B`, `.Id`, etc.) returns an invalid `TrivialObject` userdata rather than `nil`, bypassing `== nil` checks.
- **Fix**: Enforced `type(...) == "number"` checks in `FormatGuid()` and added `IsValidNameStr()` filtering in `ExtractMapObjectId()` and `ExtractSlotItemId()` to reject `TrivialObject` strings.

### (3) Missing `mapObjectId` on `PalMapObjectProductItemModel` and empty initial containers
- **Symptom**: Runtime errors were resolved, but `PalMapObjectProductItemModel` returned an empty `mapObjectId` and had `items={}` during initial scan, leaving it `ignored`.
- **Cause**: `PalMapObjectProductItemModel` identifies its output via `ProductItemId` and container contents rather than `GetMapObjectId()`.
- **Fix**: Added `ExtractProductItemId()` in `Scripts/pal_api.lua`, added `outer_classes` + `allowed_items` matching in `Scripts/tracker.lua`, and enabled automatic re-classification when an initially empty facility produces its first item.

---

## 3. C++ Dashboard Build & SDK Issues Resolved

### (4) Compiler ABI mismatch (MinGW vs MSVC v143)
- **Symptom**: Only MinGW (`C:\mingw64\bin`) was installed initially, which cannot link against `UE4SS.dll` (`Game__Shipping__Win64 (MSVC)`).
- **Cause**: C++ mods share `CppUserModBase` vtables, `std::wstring`, and CRT allocations with `UE4SS.dll`, requiring the matching MSVC `v143` toolset and `/MD` Release CRT.
- **Fix**: Installed Visual Studio with the **Desktop development with C++** workload, **Windows 11 SDK**, and explicitly checked **MSVC v143 - VS 2022 C++ x64/x86 build tools** (`14.44.35207`), then initialized builds via `vcvars64.bat -vcvars_ver=14.44`.

### (5) Private `UEPseudo` submodule failure (`Permission denied` / `Repository not found`)
- **Symptom**: `git submodule update --init --recursive` failed on `deps/first/Unreal` (`git@github.com:Re-UE4SS/UEPseudo.git`).
- **Cause**: `UEPseudo` is a restricted repository requiring an Epic Games-linked GitHub account and SSH authentication. Additionally, `GUITab.hpp` transitively pulled `GUI/GUI.hpp` -> `Console.hpp` (`TextEditor.h`) and `LiveView.hpp` (`fmt/core.h`, `Unreal/UFunctionStructs.hpp`).
- **Fix**:
  - Generated `cpp/lib/UE4SS.lib` directly from the installed `UE4SS.dll` using MSVC `dumpbin /EXPORTS` and `lib /DEF /MACHINE:X64`.
  - Added a minimal header override (`cpp/include_override/GUI/GUI.hpp`) ahead of `RE-UE4SS` include paths so `CppUserModBase.hpp` compiles cleanly without `UEPseudo`, `ImGuiTextEdit`, or `fmt`.
  - Forward-declared only the two exported `RC::UE4SSProgram` ImGui context/allocator getters in `cpp/src/dllmain.cpp`.

### (6) ImPlot v1.0+ API change (`ImPlotStyleVar_FillAlpha` undeclared)
- **Symptom**: `dashboard_ui.cpp`: `error C2065: 'ImPlotStyleVar_FillAlpha': undeclared identifier`.
- **Cause**: ImPlot `master` (v1.0+, required for ImGui `v1.92.1` compatibility) replaced `ImPlotStyleVar_FillAlpha` / `SetNextFillStyle` with `ImPlotSpec::FillAlpha`.
- **Fix**: Passed `ImPlotSpec` with `FillAlpha = 0.15f` directly to `ImPlot::PlotShaded(...)`.

### (7) Post-build copy failure (`Permission denied` on `dlls/main.dll`)
- **Symptom**: CMake post-build failed to overwrite `dlls/main.dll` with `Permission denied`.
- **Cause**: Palworld was still running and held a Windows DLL lock on `dlls/main.dll`.
- **Fix**: Closed Palworld before copying `cpp/build/main.dll` to `dlls/main.dll`.

### (8) Transparent D3D11 overlay dimming the game behind it
- **Symptom**: Pressing `F8` showed the dashboard, but the rest of the game viewport became black or ~90% darkened.
- **Cause**: `SetLayeredWindowAttributes(..., LWA_ALPHA)` / `LWA_COLORKEY` does not perform per-pixel alpha transparency on a standard D3D11 `DXGI_SWAP_EFFECT_DISCARD` swapchain on Windows 11.
- **Fix**: Switched `cpp/src/overlay_window.cpp` to **DirectComposition** (`IDCompositionDevice` + `CreateSwapChainForComposition` with `DXGI_ALPHA_MODE_PREMULTIPLIED` and `WS_EX_NOREDIRECTIONBITMAP`), making cleared `(0,0,0,0)` pixels 100% transparent with zero dimming.

### (9) `EXCEPTION_ACCESS_VIOLATION` inside `UE4SS` after ~25 seconds
- **Symptom**: Palworld crashed with `Unhandled Exception: EXCEPTION_ACCESS_VIOLATION` inside `UE4SS` frames on the game thread after scanning ~1,100 world containers.
- **Cause**: `OnContainerUpdated` ran speculative reflection (`GetOuter()` -> `GetModel()` / `.Model`) on every container update, including dying transient world objects (`PalMapObjectDropItemModel`, `PalMapObjectPickupItemOnLevelModel`). Lua `pcall` cannot catch native C++ access violations on invalidated UObjects. Additionally, the UE4SS tab (`SyncImGuiContext`) and `OverlayWindow` shared ImGui's global allocator pointers.
- **Fix**:
  - Added fast-path container state lookup (`GetContainerState`) in `Scripts/main.lua` / `Scripts/tracker.lua`: `ignored` containers return immediately with 0 reflection calls, and already-`tracked` facilities only read item counts (`ReadModuleItemsOnly`).
  - Short-circuited transient/world classes (`PickupItem`, `DropItem`, `TreasureBox`) immediately in `Scripts/pal_api.lua` and removed speculative `.Model` probes.
  - Isolated `OverlayWindow`'s `malloc/free` ImGui allocator via `ApplyOverlayAllocatorAndContext()` under `m_imgui_mutex`.

### (10) Mini HUD blocking game input & overlay stealing focus from Snipping Tool
- **Symptom**: (a) While `MiniHud` was visible in the top-left corner, mouse clicks/camera input did not pass through to Palworld; (b) Windows Snipping Tool (`Win+Shift+S`) and other apps lost input because the overlay stayed topmost.
- **Cause**:
  - On Windows, `WS_EX_TRANSPARENT` on a `WS_EX_NOREDIRECTIONBITMAP` window does not enable cross-thread hit-test pass-through unless `WS_EX_LAYERED` is also set and applied with `SWP_FRAMECHANGED`.
  - Calling `SetWindowPos(..., HWND_TOPMOST, ...)` every frame continuously stole Z-order back from external tools.
- **Fix**:
  - Updated `ApplyClickThrough()` in `cpp/src/overlay_window.cpp` to toggle `WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE` with `SWP_FRAMECHANGED` (without calling `SetLayeredWindowAttributes`, preserving DirectComposition alpha) and added `WM_NCHITTEST -> HTTRANSPARENT` / `WM_MOUSEACTIVATE -> MA_NOACTIVATE`.
  - Synced overlay bounds only when moved/resized using `SWP_NOZORDER`, and yielded to `HWND_NOTOPMOST` + click-through whenever `GetForegroundWindow()` is neither Palworld nor the overlay.

### (11) Stale CSV entries duplicated alongside live bridge metrics
- **Symptom**: After unifying `logging` and `mining` into `logging_mining`, old `mining`/`logging` cards from previous `logs/production_metrics.csv` sessions remained visible alongside live items (e.g., duplicate `CopperOre` cards).
- **Cause**: `CsvTailer` preloaded the existing CSV on startup, and `PushFromBridge()` stopped the tailer without clearing previously loaded rows.
- **Fix**: Called `m_store.Clear()` once in `PushFromBridge()` in `cpp/src/dllmain.cpp` right after `m_tailer->Stop()` when the live Lua bridge activates.

### (12) Access Violation after restarting the C++ mod from UE4SS GUI
- **Symptom**: Clicking Restart on `LoggingTracker` in the UE4SS GUI crashed with `0xc0000005` (`Attempt to execute non-executable address`) inside `UE4SS!RC::LuaMadeSimple::process_lua_function` ~0.3s after `Mod 'LoggingTracker' reinstalled`.
- **Cause**: Restarting the C++ mod called `FreeLibrary`/`LoadLibrary` on `main.dll` (remapping it via ASLR) without re-running `on_lua_start()` on the already-running Lua VM. On the next 1s `LoopAsync` tick, Lua invoked `LoggingTracker_PushMetric` at the unmapped old DLL address before `g_active_mod` guards could run.
- **Fix**: Added `PinModuleByAddress()` in `cpp/src/module_pin.hpp` (`GetModuleHandleExW` with `GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN`) and called it once in `DashboardMod::DashboardMod()`. `main.dll` stays mapped across `FreeLibrary`/`LoadLibrary` so bridge calls return safely during teardown and re-attach automatically after `start_mod()`.

### (13) Stale metrics persisting across Palworld save switches
- **Symptom**: Loading a different Palworld save file kept bases and resource metrics from the previous save visible in the dashboard.
- **Cause**: Lua reset its own tracker state on world transition, but the C++ `MetricStore` and UI filter selections were never cleared.
- **Fix**: Added `LoggingTracker_ResetStore()` to the Lua-to-C++ bridge so Lua clears `MetricStore` and resets stale UI base/item filters whenever a new save session initializes.

### (14) Intermittent oversized overlay UI & milky modal dim
- **Symptom**: (a) On some launches, the overlay UI rendered 1.5x–2.0x oversized and overflowed the game window; (b) opening the **Dashboard Settings** modal covered the entire viewport in a hazy grey film.
- **Cause**:
  - `OverlayWindow::ThreadMain()` could race ahead of Unreal Engine's process DPI awareness initialization and create `overlay_hwnd` as `DPI_UNAWARE`, causing Windows DWM to magnify the overlay on top of ImGui's resolution scaling.
  - `ImGui::StyleColorsDark()` defaults `ImGuiCol_ModalWindowDimBg` to light grey `(0.80, 0.80, 0.80, 0.35)`, dimming the full-screen transparent DirectComposition overlay.
- **Fix**:
  - Called `SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)` (loaded dynamically from `user32.dll`) before `RegisterClassExW`/`CreateWindowExW` in `OverlayWindow::ThreadMain()`, and added `dcomp_device->Commit()` in `D3D11State::Resize()`.
  - Set `ImGuiCol_ModalWindowDimBg = ImVec4(0, 0, 0, 0)` in `ApplyOverlayTheme()` and disabled KPI card scrollbars.

### (15) Custom replicated Actor blocked by `UPalReplicationGraph` & `LoadAsset` failure on UE 5.1
- **Symptom**: (a) Calling `LoadAsset("/Game/Mods/LoggingTracker/BP_LoggingTrackerSync.BP_LoggingTrackerSync_C")` returned `nil` on UE4SS v4.0.0; (b) after loading via `AssetRegistryHelpers:GetAsset()`, a standalone replicated Actor (`Replicates = true`, `Always Relevant = true`) spawned on `PalServer` never replicated to connected clients (`Client (Waiting for Host Sync)`).
- **Cause**:
  - On UE 5.1 / UE4SS v4, Blueprint classes in `.pak` mods must be loaded via `AssetRegistryHelpers:GetAsset({ PackageName = FName(...), AssetName = FName("..._C") })` (matching `BPModLoaderMod`).
  - Palworld's custom `UPalReplicationGraph` filters out unregistered standalone Actors under `/Game/Mods/`.
- **Fix**:
  - Replaced the standalone Actor with a replicated `ActorComponent` (`BP_LoggingTrackerSyncComp`, `Component Replicates = true`) attached dynamically to `PalGameStateInGame` via `AddComponentByClass` + `SetIsReplicated(true)`, followed by `FlushNetDormancy()` + `ForceNetUpdate()` on each 1s snapshot write.
  - Verified live on `PalServer` -> Palworld client (`127.0.0.1:8211`) with zero external dependencies (`ReplicationEnabler` not required).

### (16) Raw internal item IDs displayed instead of official Palworld names
- **Symptom**: Dashboard KPI cards, Mini HUD, ImPlot legends, and the summary table displayed Palworld's internal item IDs (`CopperOre`, `StealIngot`, `StainlessSteel`, `RainbowCrystal`, `Wood_Fine`, `SkyIslandOre`, `ManganeseOre`, `Pal_crystal_S`, etc.) instead of official in-game item names.
- **Cause**: `cpp/src/dashboard_ui.cpp` rendered `item_id` directly with no display-name mapping, and `scripts/config.lua` / C++ lookup tables also carried unused defensive alias IDs (`CoralumIngot`, `Plasteel`, `PaldiumFragment`, `HexoliteQuartz`).
- **Fix**:
  - Added `GetItemDisplayName()` and `DashboardSettings::item_lang_idx` (`item_lang=en|ko` in `logs/dashboard_settings.ini`, default `en`) in `cpp/src/dashboard_settings.hpp/cpp` with official Palworld English and Korean names (falling back to raw `item_id` for unknown items).
  - Added a **Language -> Item Names** selector (`English` / `한국어`) in **Dashboard Settings** and updated Mini HUD, KPI cards, focus button, chart legends, and summary table rows in `cpp/src/dashboard_ui.cpp`.
  - Removed redundant alias IDs from `scripts/config.lua`, `cpp/src/dashboard_ui.cpp`, and `cpp/src/dashboard_settings.cpp`.

### (17) First-Time Setup popup stuck on screen & mouse cursor lingering after close
- **Symptom**: (a) The First-Time Setup window could remain stuck on screen when Palworld retained focus/cursor lock, ignoring `Esc`, `F8`, and `Alt+Shift+I`; (b) after finishing First-Time Setup (or closing Full Dashboard), the Windows arrow cursor remained visible over the game.
- **Cause**:
  - Cross-thread `SetForegroundWindow()` calls without `AttachThreadInput` could fail to transfer focus, while `overlay_window.cpp` blocked toggle hotkeys during `OverlayMode::FirstTimeSetup` and `RenderFirstTimeSetup()` only checked ImGui-local `ImGuiKey_Escape`.
  - Unwrapped `ImGui::TextDisabled()` text inside an `AlwaysAutoResize` window widened the popup excessively.
  - Hiding the overlay called `ShowWindow(hwnd, SW_HIDE)` before restoring focus to `game_hwnd` and left ImGui's last `IDC_ARROW` cursor active without prompting `game_hwnd` to re-evaluate cursor visibility.
- **Fix**:
  - Added `FocusWindowCrossThread()` (`AttachThreadInput` + `BringWindowToTop` / `SetForegroundWindow` / `SetActiveWindow` / `SetFocus`) and a unified `hide_overlay_to_game()` path in `cpp/src/overlay_window.cpp` that restores focus to `game_hwnd` before hiding, immediately re-applies click-through + `HWND_NOTOPMOST`, clears the overlay cursor (`SetCursor(nullptr)`), and posts `WM_SETCURSOR` to `game_hwnd`.
  - Enabled closing `FirstTimeSetup` globally via `Esc`, the configured toggle hotkey, or `Alt+Shift+I` when not capturing a key, and wrapped `ImGui::TextDisabled()` lines in `cpp/src/dashboard_ui.cpp`.

### (18) Stale Full Dashboard frame flashing briefly on `Hidden -> Mini HUD`
- **Symptom**: After closing the Full Dashboard to `Hidden`, pressing the toggle hotkey (`F8`) to enter `Mini HUD` briefly flashed the previous Full Dashboard window for 1–2 frames before the Mini HUD appeared.
- **Cause**:
  - The DirectComposition `DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL` swapchain retains the last presented front buffer while the overlay window is hidden (`SW_HIDE`).
  - `OverlayWindow::ThreadMain()` called `ShowWindow(hwnd, SW_SHOWNOACTIVATE)` before rendering and presenting the new `Mini HUD` frame, causing DWM to composite the stale Full Dashboard buffer until the next VSync `Present(1, 0)`.
- **Fix**:
  - Updated `hide_overlay_to_game()` in `cpp/src/overlay_window.cpp` to clear the render target to transparent `{0, 0, 0, 0}` and `Present(0, 0)` before `ShowWindow(hwnd, SW_HIDE)`.
  - Deferred `ShowWindow()` (and focus transfer when applicable) for `Hidden -> MiniHud`, `Hidden -> FirstTimeSetup`, and minimize-restore paths until immediately after the current mode's frame is rendered and presented.

### Power Tracking: Fake Generation on Empty Floor & Stale Cards When Opt-In Is Off
- **Symptoms**:
  1. On the final tick before a generator drains to `0`, computing `generated = (curr - prev) + ConsumeEnergySpeed * dt` reported a positive generation spike because `ConsumeEnergySpeed * dt` exceeded remaining `prevStored`.
  2. When `show_power = false` (default), dismantling all regular production facilities while a generator remained kept `HasTrackedFacilities()` true, preventing `LoggingTracker_Reset()` from clearing dismantled resource cards.
- **Fix**:
  - Clamped empty-floor discharge (`stored <= 0.001` and `netDelta <= 0`) in `Scripts/tracker.lua` (`consumed = min(consumed, prevStored)`, `generated = 0`).
  - Split `HasTrackedContainers()` from `HasTrackedFacilities()` and triggered `ResetNativeBridge()` when regular container count drops to zero on both authority and Co-op guest paths (`Scripts/main.lua`).
  - Guarded `PalApi.ScanEnergyGenerators()` with `IsObjectInWorld`, skipped unresolved `baseCampId == "world"` generators, and deferred scanning until `initialScanDone` to avoid ghost `"world"` rows on world load/switch.

---

## 4. Observed Palworld UE4SS Container Classes

Reference mapping of `PalMapObjectItemContainerModule:GetOuter()` and energy model classes observed in-game for future expansion:

| Outer Class | Purpose | Notes |
| --- | --- | --- |
| `PalMapObjectProductItemModel` | Logging Sites, Stone Pits, Mining Sites, Oil Extractors | Output identified via `ProductItemId` (`Wood`, `Wood_Fine`, `Stone`, `CopperOre`, `Coal`, `Sulfur`, `Quartz`, `RainbowCrystal`, `SkyIslandOre`, `ManganeseOre`, `CrudeOil`) |
| `PalMapObjectMultiProductModel` | Multi-product gathering/extraction facilities | Produces multiple items; starts empty (`items={}`) until first output |
| `PalMapObjectConvertItemModel` | Furnace, Crusher, Mill, Campfire, Workbench, Cooking Pot | Active for `smelting` and `milling_crushing` with `match_by_recipe = true` + `allowed_items`, filtering shared container slots strictly to the active recipe's output `recipeId` so input ingredients are ignored |
| `PalMapObjectGenerateEnergyModel` | Power Generators | Tracks electricity (`EnergyType == 1`) via `StoredEnergyAmount`, `MaxEnergyStorage`, and `ConsumeEnergySpeed` (`GetBaseCampIdBelongTo()` for base ID) |
| `PalMapObjectItemChestModel` | Storage Chests | Transport destination containers |
| `PalMapObjectPalFoodBoxModel` | Feed Box | Base-camp Pal food container |
| `PalMapObjectPickupItemOnLevelModel` | World ground pickups | `baseCampId = world` (ignored) |
| `BP_MapObjectTreasureBoxModel_C` | World treasure chests | `baseCampId = world` (ignored) |
