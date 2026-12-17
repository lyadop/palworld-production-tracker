param(
    [switch]$LuaOnly,
    [switch]$Server,
    [switch]$Clean,
    [switch]$Status
)

$ErrorActionPreference = "Stop"

$ModRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$EnvFile = Join-Path $ModRoot ".env"
. (Join-Path $ModRoot "tools\common.ps1")

function Copy-IfChanged([string]$Src, [string]$Dst, [string]$Label) {
    if (-not (Test-Path $Src)) {
        throw "Source file missing: $Src"
    }
    $dstDir = Split-Path -Parent $Dst
    if (-not (Test-Path $dstDir)) {
        New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
    }
    if (Test-Path $Dst) {
        $srcHash = (Get-FileHash -Algorithm SHA256 -Path $Src).Hash
        $dstHash = (Get-FileHash -Algorithm SHA256 -Path $Dst).Hash
        if ($srcHash -eq $dstHash) {
            Write-Host ("  [skip] {0} (unchanged)" -f $Label)
            return
        }
    }
    try {
        Copy-Item -Force $Src $Dst
        Write-Host ("  [copy] {0}" -f $Label)
    } catch {
        throw "Failed to copy $Label to $Dst (is Palworld/PalServer running and locking this file?): $($_.Exception.Message)"
    }
}

function Get-WorkshopInstallInfo([string]$GameDir, [string]$WorkshopId) {
    $info = [ordered]@{
        Installed = $false
        Path      = ""
        Version   = ""
        ModName   = ""
    }
    if ([string]::IsNullOrWhiteSpace($GameDir) -or [string]::IsNullOrWhiteSpace($WorkshopId)) {
        return [pscustomobject]$info
    }
    $commonDir = Split-Path -Parent $GameDir
    $steamAppsDir = Split-Path -Parent $commonDir
    if ([string]::IsNullOrWhiteSpace($steamAppsDir)) {
        return [pscustomobject]$info
    }
    $wsDir = Join-Path $steamAppsDir ("workshop\content\1623730\" + $WorkshopId)
    $info.Path = $wsDir
    if (Test-Path $wsDir) {
        $info.Installed = $true
        $wsInfoJson = Join-Path $wsDir "Info.json"
        if (Test-Path $wsInfoJson) {
            try {
                $parsed = Get-Content -Raw -Encoding UTF8 $wsInfoJson | ConvertFrom-Json
                if ($parsed.Version) { $info.Version = [string]$parsed.Version }
                if ($parsed.ModName) { $info.ModName = [string]$parsed.ModName }
            } catch {
                # Ignore malformed Info.json
            }
        }
    }
    return [pscustomobject]$info
}

function Show-TargetStatus([string]$GameDir, [bool]$IsServerTarget, [psobject]$Meta) {
    $TargetName = if ($IsServerTarget) { "Dedicated Server" } else { "Client" }
    $PkgName = if ([string]::IsNullOrWhiteSpace($Meta.package_name)) { "LoggingTracker" } else { [string]$Meta.package_name }
    $ModDest = Join-Path $GameDir ("Mods\NativeMods\UE4SS\Mods\" + $PkgName)
    $PakDest = Join-Path $GameDir "Pal\Content\Paks\~mods\LoggingTrackerSync_P.pak"

    $hasScripts = Test-Path (Join-Path $ModDest "Scripts\main.lua")
    $hasDll = Test-Path (Join-Path $ModDest "dlls\main.dll")
    $hasEnabled = Test-Path (Join-Path $ModDest "enabled.txt")
    $hasPak = Test-Path $PakDest
    $hasModFiles = $hasScripts -or $hasDll
    $hasDevMarkers = $hasEnabled -or $hasPak

    Write-Host ("=== Deployment Status ({0}) ===" -f $TargetName)
    Write-Host ("  Target Dir   : {0} ({1})" -f $GameDir, $(if (Test-Path $GameDir) { "exists" } else { "MISSING" }))
    Write-Host ("  Repo Version : v{0} ({1})" -f $Meta.version, $Meta.mod_name)

    if ($IsServerTarget) {
        $hasAnyDev = $hasModFiles -or $hasDevMarkers
        Write-Host ("  Dev Deploy   : {0}" -f $(if ($hasAnyDev) { "INSTALLED" } else { "not installed" }))
        Write-Host ("    - Scripts/main.lua          : {0}" -f $(if ($hasScripts) { "yes" } else { "no" }))
        Write-Host ("    - enabled.txt               : {0}" -f $(if ($hasEnabled) { "yes" } else { "no" }))
        Write-Host ("    - ~mods/...Sync_P.pak       : {0}" -f $(if ($hasPak) { "yes" } else { "no" }))
        return
    }

    $ManagedManifest = Join-Path $GameDir ("Mods\ManagedMods\" + $PkgName + "\InstallManifest.json")
    $WorkshopPakDest = Join-Path $GameDir ("Pal\Content\Paks\~WorkshopMods\" + $PkgName + "\LoggingTrackerSync_P.pak")
    $hasManaged = Test-Path $ManagedManifest
    $hasWorkshopPak = Test-Path $WorkshopPakDest

    $installState = if ($hasManaged -and $hasDevMarkers) {
        "MIXED (Dev + Workshop Managed)"
    } elseif ($hasManaged -and -not $hasModFiles) {
        "BROKEN (Workshop manifest exists, UE4SS mod folder missing)"
    } elseif ($hasManaged) {
        "WORKSHOP MANAGED"
    } elseif ($hasDevMarkers -or $hasModFiles) {
        "DEV DEPLOYED"
    } else {
        "not installed"
    }

    Write-Host ("  Active State : {0}" -f $installState)
    Write-Host ("    - Scripts/main.lua          : {0}" -f $(if ($hasScripts) { "yes" } else { "no" }))
    Write-Host ("    - dlls/main.dll             : {0}" -f $(if ($hasDll) { "yes" } else { "no" }))
    Write-Host ("    - enabled.txt (dev)         : {0}" -f $(if ($hasEnabled) { "yes" } else { "no" }))
    Write-Host ("    - ~mods/...Sync_P.pak (dev) : {0}" -f $(if ($hasPak) { "yes" } else { "no" }))
    Write-Host ("    - ManagedMods manifest      : {0}" -f $(if ($hasManaged) { "yes" } else { "no" }))
    Write-Host ("    - ~WorkshopMods/...pak      : {0}" -f $(if ($hasWorkshopPak) { "yes" } else { "no" }))

    $ws = Get-WorkshopInstallInfo $GameDir ([string]$Meta.workshop_id)
    if ($ws.Installed) {
        $verTag = if ([string]::IsNullOrWhiteSpace($ws.Version)) { "unknown version" } else { "v" + $ws.Version }
        Write-Host ("  Workshop Sub : SUBSCRIBED (ID: {0}, {1})" -f $Meta.workshop_id, $verTag)
        Write-Host ("    - Path : {0}" -f $ws.Path)
    } else {
        Write-Host ("  Workshop Sub : not subscribed (ID: {0})" -f $Meta.workshop_id)
    }

    if ($hasManaged -and $hasDevMarkers) {
        Write-Warning "Dev files and Workshop Managed install are mixed. Disable the Workshop mod in Palworld Mod Management for dev testing, or run with -Clean to reset for Workshop testing."
    } elseif ($hasManaged -and -not $hasModFiles) {
        Write-Warning "Workshop InstallManifest.json exists but UE4SS\Mods\$PkgName is missing (the mod will NOT load). Run with -Clean and relaunch Palworld (or toggle off/on in Mod Management) to reinstall."
    } elseif ($ws.Installed -and -not $hasManaged -and ($hasDevMarkers -or $hasModFiles)) {
        Write-Host "  [info] Running local dev build while Workshop subscription is inactive."
    }
}

function Deploy-Target([string]$GameDir, [bool]$IsServerTarget, [psobject]$Meta) {
    $TargetName = if ($IsServerTarget) { "Dedicated Server" } else { "Client" }
    $PkgName = if ([string]::IsNullOrWhiteSpace($Meta.package_name)) { "LoggingTracker" } else { [string]$Meta.package_name }
    $ModDest = Join-Path $GameDir ("Mods\NativeMods\UE4SS\Mods\" + $PkgName)
    $PakDest = Join-Path $GameDir "Pal\Content\Paks\~mods\LoggingTrackerSync_P.pak"

    if ($Clean) {
        Write-Host ("Cleaning deployment for {0} ({1})..." -f $TargetName, $GameDir)
        if (Test-Path $ModDest) {
            Remove-Item -Recurse -Force $ModDest
            Write-Host ("  [del ] {0}" -f $ModDest)
        } else {
            Write-Host ("  [skip] {0} (not present)" -f $ModDest)
        }
        if (Test-Path $PakDest) {
            Remove-Item -Force $PakDest
            Write-Host ("  [del ] {0}" -f $PakDest)
        } else {
            Write-Host ("  [skip] {0} (not present)" -f $PakDest)
        }
        if (-not $IsServerTarget) {
            $ManagedModDir = Join-Path $GameDir ("Mods\ManagedMods\" + $PkgName)
            $WorkshopPakDir = Join-Path $GameDir ("Pal\Content\Paks\~WorkshopMods\" + $PkgName)
            $hadManaged = Test-Path $ManagedModDir
            if ($hadManaged) {
                Remove-Item -Recurse -Force $ManagedModDir
                Write-Host ("  [del ] {0}" -f $ManagedModDir)
            }
            if (Test-Path $WorkshopPakDir) {
                Remove-Item -Recurse -Force $WorkshopPakDir
                Write-Host ("  [del ] {0}" -f $WorkshopPakDir)
            }

            $ws = Get-WorkshopInstallInfo $GameDir ([string]$Meta.workshop_id)
            if ($ws.Installed) {
                $verTag = if ([string]::IsNullOrWhiteSpace($ws.Version)) { "unknown version" } else { "v" + $ws.Version }
                if ($hadManaged) {
                    Write-Host ("  [info] Cleared Workshop install cache (ID: {0}, {1}). Launch Palworld to reinstall the clean Workshop build (if not auto-installed, toggle it off/on in Mod Management)." -f $Meta.workshop_id, $verTag)
                } else {
                    Write-Host ("  [info] Steam Workshop build detected (ID: {0}, {1}). You can enable it in Palworld Mod Management to test the Workshop release." -f $Meta.workshop_id, $verTag)
                }
            } else {
                Write-Host ("  [info] Steam Workshop build is not subscribed (ID: {0})." -f $Meta.workshop_id)
            }
        }
        return
    }

    if (-not (Test-Path $GameDir)) {
        throw "$TargetName directory not found: $GameDir"
    }

    if (-not $IsServerTarget) {
        $ws = Get-WorkshopInstallInfo $GameDir ([string]$Meta.workshop_id)
        if ($ws.Installed) {
            $verTag = if ([string]::IsNullOrWhiteSpace($ws.Version)) { "unknown version" } else { "v" + $ws.Version }
            Write-Warning ("Steam Workshop build detected (ID: {0}, {1}, dev repo is v{2}). Disable '{3}' in Palworld Mod Management to avoid duplicate loading or conflicts while testing dev builds." -f $Meta.workshop_id, $verTag, $Meta.version, $Meta.mod_name)
        }
    }

    Write-Host ("Deploying to {0}: {1}" -f $TargetName, $GameDir)

    $ScriptsDest = Join-Path $ModDest "Scripts"
    New-Item -ItemType Directory -Force -Path $ScriptsDest | Out-Null

    foreach ($lua in Get-ChildItem -Path (Join-Path $ModRoot "Scripts") -Filter "*.lua") {
        Copy-IfChanged $lua.FullName (Join-Path $ScriptsDest $lua.Name) ("Scripts/" + $lua.Name)
    }

    if (-not $IsServerTarget) {
        $IconsDest = Join-Path $ModDest "assets\icons"
        New-Item -ItemType Directory -Force -Path $IconsDest | Out-Null
        foreach ($icon in Get-ChildItem -Path (Join-Path $ModRoot "assets\icons") -Filter "*.png") {
            Copy-IfChanged $icon.FullName (Join-Path $IconsDest $icon.Name) ("assets/icons/" + $icon.Name)
        }
    }

    if ($LuaOnly) {
        Write-Host "  (-LuaOnly: skipped enabled.txt, main.dll, and .pak)"
        return
    }

    Copy-IfChanged (Join-Path $ModRoot "enabled.txt") (Join-Path $ModDest "enabled.txt") "enabled.txt"

    if (-not $IsServerTarget) {
        $MainDll = Join-Path $ModRoot "dlls\main.dll"
        if (Test-Path $MainDll) {
            Copy-IfChanged $MainDll (Join-Path $ModDest "dlls\main.dll") "dlls/main.dll"
        } else {
            Write-Warning "dlls\main.dll not found; skipping C++ overlay DLL copy."
        }
    }

    $PakSrc = Join-Path $ModRoot "pak\dist\LoggingTrackerSync_P.pak"
    if (Test-Path $PakSrc) {
        Copy-IfChanged $PakSrc $PakDest "Pal/Content/Paks/~mods/LoggingTrackerSync_P.pak"
    } else {
        Write-Warning "pak\dist\LoggingTrackerSync_P.pak not found; skipping .pak copy."
    }
}

$EnvMap = Load-DotEnv $EnvFile
if (-not (Test-Path $EnvFile)) {
    Write-Warning ".env not found at $EnvFile. Copy .env.example to .env or set PALWORLD_DIR/PALSERVER_DIR."
}

$TargetKey = if ($Server) { "PALSERVER_DIR" } else { "PALWORLD_DIR" }
$TargetDir = Get-ConfigValue $EnvMap $TargetKey
if ([string]::IsNullOrWhiteSpace($TargetDir)) {
    throw "$TargetKey is not set. Define it in .env (see .env.example) or as an environment variable."
}

$Meta = Load-ModMeta $ModRoot
if ($Status) {
    Show-TargetStatus $TargetDir ([bool]$Server) $Meta
    return
}

Deploy-Target $TargetDir ([bool]$Server) $Meta
Write-Host "Done."
