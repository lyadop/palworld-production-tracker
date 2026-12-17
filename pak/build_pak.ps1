param(
    [string]$UeRoot = "",
    [string]$PalworldPaksDir = "",
    [string]$PalServerPaksDir = "",
    [switch]$SkipCook,
    [switch]$NoInstall
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ModRoot = Split-Path -Parent $ScriptDir
. (Join-Path $ModRoot "tools\common.ps1")
$EnvMap = Load-DotEnv (Join-Path $ModRoot ".env")

if ([string]::IsNullOrWhiteSpace($UeRoot)) {
    $UeRoot = Get-ConfigValue $EnvMap "UE_ROOT"
}
if ([string]::IsNullOrWhiteSpace($UeRoot)) {
    throw "UE_ROOT is not set. Define it in .env (see .env.example) or pass -UeRoot."
}
if ([string]::IsNullOrWhiteSpace($PalworldPaksDir)) {
    $palworldDir = Get-ConfigValue $EnvMap "PALWORLD_DIR"
    if (-not [string]::IsNullOrWhiteSpace($palworldDir)) {
        $PalworldPaksDir = Join-Path $palworldDir "Pal\Content\Paks"
    }
}
if ([string]::IsNullOrWhiteSpace($PalServerPaksDir)) {
    $palServerDir = Get-ConfigValue $EnvMap "PALSERVER_DIR"
    if (-not [string]::IsNullOrWhiteSpace($palServerDir)) {
        $PalServerPaksDir = Join-Path $palServerDir "Pal\Content\Paks"
    }
}
$ProjectDir = Join-Path $ScriptDir "Pal"
$ProjectFile = Join-Path $ProjectDir "Pal.uproject"
$SourceDir = Join-Path $ProjectDir "Content\Mods\LoggingTracker"
$CookedDir = Join-Path $ProjectDir "Saved\Cooked\Windows\Pal\Content\Mods\LoggingTracker"
$StagingRoot = Join-Path $ScriptDir "staging"
$StagingModDir = Join-Path $StagingRoot "Pal\Content\Mods\LoggingTracker"
$DistDir = Join-Path $ScriptDir "dist"
$PakFile = Join-Path $DistDir "LoggingTrackerSync_P.pak"
$FileListPath = Join-Path $ScriptDir "filelist.txt"

$EditorCmd = Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UnrealPak = Join-Path $UeRoot "Engine\Binaries\Win64\UnrealPak.exe"

if (-not (Test-Path $EditorCmd)) {
    throw "UnrealEditor-Cmd.exe not found at: $EditorCmd"
}
if (-not (Test-Path $UnrealPak)) {
    throw "UnrealPak.exe not found at: $UnrealPak"
}
if (-not (Test-Path $ProjectFile)) {
    throw "Pal.uproject not found at: $ProjectFile"
}
$SourceAssets = Get-ChildItem -Path $SourceDir -Filter "*.uasset" -ErrorAction SilentlyContinue
if (-not $SourceAssets -or $SourceAssets.Count -eq 0) {
    throw "No source Blueprint .uasset found in: $SourceDir"
}

if (-not $SkipCook) {
    Write-Host "[1/4] Cooking content with UnrealEditor-Cmd.exe..."
    & $EditorCmd $ProjectFile -run=cook -targetplatform=Windows -stdout -unattended -nopause
    if ($LASTEXITCODE -ne 0) {
        throw "Cook failed with exit code $LASTEXITCODE"
    }
} else {
    Write-Host "[1/4] Skipping cook (-SkipCook)."
}

$CookedFiles = Get-ChildItem -Path $CookedDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in @(".uasset", ".uexp") }
if (-not $CookedFiles -or $CookedFiles.Count -eq 0) {
    throw "No cooked .uasset/.uexp files found in: $CookedDir"
}

Write-Host "[2/4] Staging cooked assets ($($CookedFiles.Count) files)..."
if (Test-Path $StagingRoot) {
    Remove-Item -Recurse -Force $StagingRoot
}
New-Item -ItemType Directory -Force -Path $StagingModDir | Out-Null

$FileListLines = @()
$ExpectedPaths = @()
foreach ($File in $CookedFiles) {
    Copy-Item -Force $File.FullName $StagingModDir
    $StagedFile = Join-Path $StagingModDir $File.Name
    $FileListLines += "`"$StagedFile`" `"..\..\..\Pal\Content\Mods\LoggingTracker\$($File.Name)`""
    $ExpectedPaths += "../../../Pal/Content/Mods/LoggingTracker/$($File.Name)"
}

if (-not (Test-Path $DistDir)) {
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
}
if (Test-Path $PakFile) {
    Remove-Item -Force $PakFile
}

Set-Content -Path $FileListPath -Value $FileListLines -Encoding ASCII

Write-Host "[3/4] Packing LoggingTrackerSync_P.pak..."
& $UnrealPak $PakFile "-create=$FileListPath" -compress
if ($LASTEXITCODE -ne 0) {
    throw "UnrealPak failed with exit code $LASTEXITCODE"
}
Remove-Item -Force $FileListPath -ErrorAction SilentlyContinue

Write-Host "[4/4] Verifying pak internal paths..."
$PakListing = & $UnrealPak $PakFile -list
if ($LASTEXITCODE -ne 0) {
    throw "UnrealPak -list failed with exit code $LASTEXITCODE"
}
$PakListing | ForEach-Object { Write-Host $_ }

$MountPoint = ""
$FullPaths = @()
foreach ($Line in $PakListing) {
    if ($Line -match 'Mount point\s+(.+)$') {
        $MountPoint = $Matches[1].Trim()
    } elseif ($Line -match 'LogPakFile:\s+Display:\s+"([^"]+)"\s+offset:') {
        $FullPaths += ($MountPoint + $Matches[1])
    }
}

foreach ($Expected in $ExpectedPaths) {
    if ($FullPaths -notcontains $Expected) {
        throw "Verification failed. Missing: $Expected`nFound paths:`n$($FullPaths -join "`n")"
    }
}

Write-Host "Build succeeded: $PakFile"

if (-not $NoInstall) {
    $TargetDirs = @()
    if (-not [string]::IsNullOrWhiteSpace($PalworldPaksDir) -and (Test-Path $PalworldPaksDir)) {
        $TargetDirs += $PalworldPaksDir
    }
    if (-not [string]::IsNullOrWhiteSpace($PalServerPaksDir) -and (Test-Path $PalServerPaksDir)) {
        $TargetDirs += $PalServerPaksDir
    }
    if ($TargetDirs.Count -eq 0) {
        Write-Warning "No install target found (set PALWORLD_DIR/PALSERVER_DIR in .env or pass -PalworldPaksDir). Built pak remains in: $PakFile"
    }
    foreach ($PaksDir in $TargetDirs) {
        $ModsDir = Join-Path $PaksDir "~mods"
        if (-not (Test-Path $ModsDir)) {
            New-Item -ItemType Directory -Force -Path $ModsDir | Out-Null
        }
        $InstalledPak = Join-Path $ModsDir "LoggingTrackerSync_P.pak"
        Copy-Item -Force $PakFile $InstalledPak
        Write-Host "Installed to: $InstalledPak"
    }
}
