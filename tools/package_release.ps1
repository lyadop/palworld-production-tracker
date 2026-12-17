param(
    [string]$Version = "",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

$ModRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
. (Join-Path $ModRoot "tools\common.ps1")
$Meta = Load-ModMeta $ModRoot
$EnvMap = Load-DotEnv (Join-Path $ModRoot ".env")
if ([string]::IsNullOrWhiteSpace($Version)) { $Version = [string]$Meta.version }
$OutRoot = Join-Path $ModRoot "release_out"
$ClientStage = Join-Path $OutRoot "staging_client"
$ServerStage = Join-Path $OutRoot "staging_server"
$ClientZip = Join-Path $OutRoot "LoggingTracker-v$Version.zip"
$ServerZip = Join-Path $OutRoot "LoggingTracker-v$Version-Server.zip"

$MainDll = Join-Path $ModRoot "dlls\main.dll"
$PakFile = Join-Path $ModRoot "pak\dist\LoggingTrackerSync_P.pak"
if (-not (Test-Path $PakFile)) {
    $PalworldDir = Get-ConfigValue $EnvMap "PALWORLD_DIR"
    if (-not [string]::IsNullOrWhiteSpace($PalworldDir)) {
        $PakFile = Join-Path $PalworldDir "Pal\Content\Paks\~mods\LoggingTrackerSync_P.pak"
    }
}
$ScriptsDir = Join-Path $ModRoot "Scripts"
$IconsDir = Join-Path $ModRoot "assets\icons"
$EnabledTxt = Join-Path $ModRoot "enabled.txt"
$ReadmeFile = Join-Path $ModRoot "README.md"

Push-Location $ModRoot
try {
    # 1. Run offline unit tests
    if (-not $SkipTests) {
        Write-Host "[1/5] Running offline Lua and C++ tests..."
        & ".\cpp\build\lua_cli.exe" "tests\test_tracker.lua"
        if ($LASTEXITCODE -ne 0) { throw "Lua tests failed." }

        & ".\cpp\build\test_metric_store.exe"
        if ($LASTEXITCODE -ne 0) { throw "C++ tests failed." }
    } else {
        Write-Host "[1/5] Skipping tests (-SkipTests)."
    }

    # 2. Verify required release artifacts
    Write-Host "[2/5] Verifying required release files..."
    foreach ($req in @($MainDll, $PakFile, $ScriptsDir, $IconsDir, $EnabledTxt)) {
        if (-not (Test-Path $req)) {
            throw "Required release file/directory missing: $req"
        }
    }

    New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null
    foreach ($dir in @($ClientStage, $ServerStage)) {
        if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    }
    foreach ($zip in @($ClientZip, $ServerZip)) {
        if (Test-Path $zip) { Remove-Item -Force $zip }
    }

    # Helper to copy Scripts and disable debug flags in the staged copy only
    function Copy-ReleaseScripts([string]$DestModDir) {
        $DestScripts = Join-Path $DestModDir "Scripts"
        New-Item -ItemType Directory -Force -Path $DestScripts | Out-Null
        Copy-Item -Force (Join-Path $ScriptsDir "*.lua") $DestScripts

        $StagedConfig = Join-Path $DestScripts "config.lua"
        $cfg = Get-Content -Raw $StagedConfig
        $cfg = $cfg -replace "(?m)^(\s*ENABLE_UE4SS_LOG\s*=\s*)true", '${1}false'
        $cfg = $cfg -replace "(?m)^(\s*DEBUG_DISCOVERY\s*=\s*)true", '${1}false'
        $cfg = $cfg -replace "(?m)^(\s*SYNC_TEST_IN_STANDALONE\s*=\s*)true", '${1}false'
        Set-Content -Path $StagedConfig -Value $cfg -Encoding UTF8 -NoNewline
    }

    # 3. Stage Client / Co-op / Single-player package
    Write-Host "[3/5] Staging Client/Co-op package..."
    $ClientPakDir = Join-Path $ClientStage "Pal\Content\Paks\~mods"
    $ClientModDir = Join-Path $ClientStage "Mods\NativeMods\UE4SS\Mods\LoggingTracker"
    $ClientDllDir = Join-Path $ClientModDir "dlls"
    $ClientIconsDir = Join-Path $ClientModDir "assets\icons"
    $ClientLogsDir = Join-Path $ClientModDir "logs"

    New-Item -ItemType Directory -Force -Path $ClientPakDir, $ClientDllDir, $ClientIconsDir, $ClientLogsDir | Out-Null
    Copy-Item -Force $PakFile (Join-Path $ClientPakDir "LoggingTrackerSync_P.pak")
    Copy-Item -Force $EnabledTxt $ClientModDir
    Copy-Item -Force $MainDll $ClientDllDir
    Copy-Item -Force (Join-Path $IconsDir "*.png") $ClientIconsDir
    Set-Content -Path (Join-Path $ClientLogsDir ".gitkeep") -Value "" -Encoding ASCII
    Copy-ReleaseScripts $ClientModDir
    if (Test-Path $ReadmeFile) {
        Copy-Item -Force $ReadmeFile $ClientStage
    }

    # 4. Stage Dedicated Server lightweight package (Lua + pak only)
    Write-Host "[4/5] Staging Dedicated Server package..."
    $ServerPakDir = Join-Path $ServerStage "Pal\Content\Paks\~mods"
    $ServerModDir = Join-Path $ServerStage "Mods\NativeMods\UE4SS\Mods\LoggingTracker"
    New-Item -ItemType Directory -Force -Path $ServerPakDir, $ServerModDir | Out-Null
    Copy-Item -Force $PakFile (Join-Path $ServerPakDir "LoggingTrackerSync_P.pak")
    Copy-Item -Force $EnabledTxt $ServerModDir
    Copy-ReleaseScripts $ServerModDir
    if (Test-Path $ReadmeFile) {
        Copy-Item -Force $ReadmeFile $ServerStage
    }

    # 5. Compress and verify archives
    Write-Host "[5/5] Creating release ZIP archives..."
    Compress-Archive -Path (Join-Path $ClientStage "*") -DestinationPath $ClientZip -Force
    Compress-Archive -Path (Join-Path $ServerStage "*") -DestinationPath $ServerZip -Force

    Remove-Item -Recurse -Force $ClientStage, $ServerStage

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    foreach ($zipPath in @($ClientZip, $ServerZip)) {
        $info = Get-Item $zipPath
        $archive = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
        try {
            $count = $archive.Entries.Count
            Write-Host ("Created: {0} ({1:N1} KB, {2} entries)" -f $info.FullName, ($info.Length / 1KB), $count)
        } finally {
            $archive.Dispose()
        }
    }
} finally {
    Pop-Location
}
