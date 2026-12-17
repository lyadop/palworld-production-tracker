# Production Tracker (`LoggingTracker`)

An in-game production rate overlay and dashboard mod for **Palworld** (**UE4SS Lua + C++ DirectComposition / ImGui / ImPlot**).

- **Steam Workshop**: [Production Tracker (ID: 3857290291)](https://steamcommunity.com/sharedfiles/filedetails/?id=3857290291)
- **Manual / Server Releases**: [GitHub Releases](https://github.com/lyadop/palworld-production-tracker/releases)

![In-Game Production Tracker Overlay](https://images.steamusercontent.com/ugc/15984900492597752611/15937156C0AAEE8B3E15586517564839302DF9FA/?imw=5000&imh=5000&ima=fit&impolicy=Letterbox&imcolor=%23000000&letterbox=false)

## Features

- **In-Game Overlay**: Press `F8` or `Alt+Shift+I` to cycle `Hidden` -> `Mini HUD` -> `Full Dashboard`.<br>Corner click-through HUD and full dashboard with live charts, base views, and CSV export.
- **Net Production Tracking**: Tracks **Logging & Mining**, **Smelting**, and **Milling & Crushing**.<br>Counts net output only, unaffected by transport Pals or withdrawals.
- **Power Tracking (Optional)**: Enable **Show Power Metrics** in Settings to monitor base electricity generation (`Power Gen`) and consumption (`Power Use`).
- **Customizable UI**: Custom hotkeys, English/Korean item names, icons, sorting, and HUD limits.
- **Multiplayer Support**: Works in Co-op and Dedicated Servers with per-guild sync via UE4SS.

> **Display Mode Tip**: If the overlay does not appear in Fullscreen mode on your system, switch to **Borderless Windowed** / **Windowed** mode (or ensure Windows Fullscreen Optimizations is enabled).

## Requirements

- **Palworld** (PC / Steam)
- **UE4SS v4.0.0** (`UE4SSExperimentalPW` on Steam Workshop, `Git SHA #30afe5ff`, `Game__Shipping__Win64`)

## Installation

### Option 1: Steam Workshop (Recommended for Single-player & Co-op)
1. Subscribe to **UE4SS** (`UE4SSExperimentalPW`) and **Production Tracker** on Steam Workshop.
2. Launch Palworld and enter your world.
3. Press **`F8`** (or **`Alt+Shift+I`**) to open the overlay.

### Option 2: GitHub Release — Single-player & Co-op (Host & Guest)
1. Download `LoggingTracker-v<version>.zip` from [Releases](https://github.com/lyadop/palworld-production-tracker/releases).
2. Extract it into your **Palworld** root folder (installs `Mods\NativeMods\UE4SS\Mods\LoggingTracker\` and `Pal\Content\Paks\~mods\LoggingTrackerSync_P.pak`).
3. For Co-op, both host and guests must install the mod.

### Option 3: GitHub Release — Dedicated Server (`PalServer`)
1. Ensure UE4SS is enabled on your server (`bGlobalEnableMod=True` and `ActiveModList=UE4SSExperimentalPW` in `PalServer\Mods\PalModSettings.ini`).
2. Download `LoggingTracker-v<version>-Server.zip` from [Releases](https://github.com/lyadop/palworld-production-tracker/releases).
3. Extract it into your **PalServer** root folder (installs Lua scripts + `LoggingTrackerSync_P.pak` only; `dlls/main.dll` is client-only).
4. Clients install Option 1 or Option 2. Once connected, the dashboard header shows `Source: Remote Sync (Host)`.

## Usage

- **Toggle Overlay**: Press **`F8`** (customizable in **Settings** or First-Time Setup) or **`Alt+Shift+I`**.
- **Focus Item**: Click any KPI card or table row in Full Dashboard to isolate that item on the chart.
- **CSV Export**: Open **Settings -> Export CSV** to save `logs/export_YYYYMMDD_HHMMSS.csv`.

---

## Development & Building

For full SDK setup (`RE-UE4SS` at `30afe5ff`, `UE4SS.lib` generation, and troubleshooting), see [docs/guide.md](docs/guide.md) and [docs/troubleshooting.md](docs/troubleshooting.md).

### Build Prerequisites
- Visual Studio 2022/2026 with **Desktop development with C++**, **Windows 11 SDK**, and **MSVC v143 (`14.44`)**
- **CMake (>= 3.22)**, **Ninja**, and **Git**

### Build & Test (Close Palworld first)
```powershell
cmd.exe /c "call ""C:\Program Files\Microsoft Visual Studio\2022\VC\Auxiliary\Build\vcvars64.bat"" -vcvars_ver=14.44 && ""C:\Program Files\Microsoft Visual Studio\2022\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"" -S cpp -B cpp/build -G Ninja -DCMAKE_BUILD_TYPE=Release && ""C:\Program Files\Microsoft Visual Studio\2022\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"" --build cpp/build"

.\cpp\build\lua_cli.exe tests\test_tracker.lua
.\cpp\build\test_metric_store.exe
```

### Packaging & Automation Scripts
All version metadata is managed in `mod_meta.json`:
```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File pak\build_pak.ps1             # Cook & pack LoggingTrackerSync_P.pak (UE 5.1.1)
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\deploy_dev.ps1          # Sync local dev build (-LuaOnly, -Server, -Clean, -Status)
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\package_release.ps1     # Build Client/Co-op & Dedicated Server ZIPs
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\package_workshop.ps1    # Stage Steam Workshop package
pwsh -NoProfile -ExecutionPolicy Bypass -File tools\publish_github.ps1      # Publish 1-commit snapshot & GitHub Release (-DryRun)
```

### Project Layout
```text
LoggingTracker/
├── mod_meta.json         # Single source of truth for name, version, author & Workshop ID
├── enabled.txt           # UE4SS auto-load flag
├── Scripts/              # UE4SS Lua collector, tracker, guild filter & sync codec
├── cpp/                  # C++ DirectComposition / ImGui / ImPlot overlay & unit tests
├── assets/               # Item icons (PNG) and Workshop thumbnail
├── pak/                  # UE 5.1.1 project & build script for BP_LoggingTrackerSyncComp
├── tools/                # Dev sync, release/Workshop packaging & GitHub publish scripts
├── tests/                # Offline Lua unit tests
└── docs/                 # Developer guide and troubleshooting log
```

### Extending Facilities
Edit `FACILITY_RULES` in `Scripts/config.lua` to add facilities by `exact` / `patterns` (`mapObjectId`) or `outer_classes` + `allowed_items` (use `match_by_recipe = true` for `PalMapObjectConvertItemModel` shared containers).
