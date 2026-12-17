param(
    [string]$Version = "",
    [string]$Author = "",
    [string]$WorkshopId = "",
    [int]$MinRevision = 0,
    [string]$ThumbnailPath = "",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

$ModRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
. (Join-Path $ModRoot "tools\common.ps1")
$Meta = Load-ModMeta $ModRoot
$EnvMap = Load-DotEnv (Join-Path $ModRoot ".env")
if ([string]::IsNullOrWhiteSpace($Version))    { $Version = [string]$Meta.version }
if ([string]::IsNullOrWhiteSpace($Author))     { $Author = [string]$Meta.author }
if ([string]::IsNullOrWhiteSpace($WorkshopId)) { $WorkshopId = [string]$Meta.workshop_id }
if ($MinRevision -le 0)                        { $MinRevision = [int]$Meta.min_revision }
$ModDisplayName = [string]$Meta.mod_name
$PackageName = [string]$Meta.package_name
$Dependencies = @($Meta.dependencies)
$Tags = @($Meta.tags)
$OutRoot = Join-Path $ModRoot "release_out\workshop"
$FolderName = if ([string]::IsNullOrWhiteSpace($WorkshopId)) { $PackageName } else { $WorkshopId }
$StageRoot = Join-Path $OutRoot $FolderName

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

if ([string]::IsNullOrWhiteSpace($ThumbnailPath)) {
    $DefaultThumb = Join-Path $ModRoot "assets\thumbnail.png"
    if (Test-Path $DefaultThumb) {
        $ThumbnailPath = $DefaultThumb
    }
}

Push-Location $ModRoot
try {
    # 1. Run offline unit tests
    if (-not $SkipTests) {
        Write-Host "[1/4] Running offline Lua and C++ tests..."
        & ".\cpp\build\lua_cli.exe" "tests\test_tracker.lua"
        if ($LASTEXITCODE -ne 0) { throw "Lua tests failed." }

        & ".\cpp\build\test_metric_store.exe"
        if ($LASTEXITCODE -ne 0) { throw "C++ tests failed." }
    } else {
        Write-Host "[1/4] Skipping tests (-SkipTests)."
    }

    # 2. Verify required release artifacts
    Write-Host "[2/4] Verifying required release files..."
    foreach ($req in @($MainDll, $PakFile, $ScriptsDir, $IconsDir, $EnabledTxt)) {
        if (-not (Test-Path $req)) {
            throw "Required release file/directory missing: $req"
        }
    }

    # Preserve existing .workshop.json (Steam Workshop Published ID) if present
    $WorkshopJsonPath = Join-Path $StageRoot ".workshop.json"
    $SavedWorkshopJson = $null
    if (Test-Path $WorkshopJsonPath) {
        $SavedWorkshopJson = [System.IO.File]::ReadAllText($WorkshopJsonPath, (New-Object System.Text.UTF8Encoding($false)))
        Write-Host "  Preserving existing .workshop.json..."
    }

    if (Test-Path $StageRoot) {
        Remove-Item -Recurse -Force $StageRoot
    }
    New-Item -ItemType Directory -Force -Path $StageRoot | Out-Null

    if ($null -ne $SavedWorkshopJson) {
        [System.IO.File]::WriteAllText($WorkshopJsonPath, $SavedWorkshopJson, (New-Object System.Text.UTF8Encoding($false)))
    }

    function Copy-ReleaseScripts([string]$DestModDir) {
        $DestScripts = Join-Path $DestModDir "Scripts"
        New-Item -ItemType Directory -Force -Path $DestScripts | Out-Null
        Copy-Item -Force (Join-Path $ScriptsDir "*.lua") $DestScripts

        $StagedConfig = Join-Path $DestScripts "config.lua"
        $cfg = Get-Content -Raw $StagedConfig
        $cfg = $cfg -replace "(?m)^(\s*ENABLE_UE4SS_LOG\s*=\s*)true", '${1}false'
        $cfg = $cfg -replace "(?m)^(\s*DEBUG_DISCOVERY\s*=\s*)true", '${1}false'
        $cfg = $cfg -replace "(?m)^(\s*SYNC_TEST_IN_STANDALONE\s*=\s*)true", '${1}false'
        [System.IO.File]::WriteAllText($StagedConfig, $cfg, (New-Object System.Text.UTF8Encoding($false)))
    }

    # 3. Stage Steam Workshop directory layout
    Write-Host "[3/4] Staging Steam Workshop package..."
    $PaksDir = Join-Path $StageRoot "Paks"
    $DllDir = Join-Path $StageRoot "dlls"
    $IconsStageDir = Join-Path $StageRoot "assets\icons"

    New-Item -ItemType Directory -Force -Path $PaksDir, $DllDir, $IconsStageDir | Out-Null

    Copy-Item -Force $PakFile (Join-Path $PaksDir "LoggingTrackerSync_P.pak")
    Copy-Item -Force $EnabledTxt $StageRoot
    Copy-Item -Force $MainDll $DllDir
    Copy-Item -Force (Join-Path $IconsDir "*.png") $IconsStageDir
    Copy-ReleaseScripts $StageRoot

    $HasThumbnail = $false
    if (-not [string]::IsNullOrWhiteSpace($ThumbnailPath)) {
        if (-not (Test-Path $ThumbnailPath)) {
            throw "Specified thumbnail file not found: $ThumbnailPath"
        }
        Copy-Item -Force $ThumbnailPath (Join-Path $StageRoot "thumbnail.png")
        $HasThumbnail = $true
    }

    # 4. Generate Info.json (UTF-8 without BOM)
    Write-Host "[4/4] Generating Info.json..."
    $InfoObj = [ordered]@{
        ModName      = $ModDisplayName
        PackageName  = $PackageName
        Thumbnail    = "thumbnail.png"
        Version      = $Version
        DebugMode    = $false
        MinRevision  = $MinRevision
        Author       = $Author
        Dependencies = $Dependencies
        Tags         = $Tags
        InstallRule  = @(
            [ordered]@{
                Type    = "Paks"
                Targets = @("./Paks/")
            },
            [ordered]@{
                Type     = "Paks"
                IsServer = $true
                Targets  = @("./Paks/")
            },
            [ordered]@{
                Type    = "Lua"
                Targets = @("./Scripts", "./dlls", "./assets", "./enabled.txt")
            },
            [ordered]@{
                Type     = "Lua"
                IsServer = $true
                Targets  = @("./Scripts", "./enabled.txt")
            }
        )
    }

    $InfoJson = $InfoObj | ConvertTo-Json -Depth 6
    $InfoPath = Join-Path $StageRoot "Info.json"
    [System.IO.File]::WriteAllText($InfoPath, $InfoJson, (New-Object System.Text.UTF8Encoding($false)))

    $FileCount = (Get-ChildItem -Recurse -File -Force $StageRoot).Count
    Write-Host ""
    Write-Host "Steam Workshop package staged successfully:"
    Write-Host ("  Folder        : {0} ({1} files)" -f $StageRoot, $FileCount)
    Write-Host ("  Manifest      : {0}" -f $InfoPath)
    Write-Host ("  .workshop.json: {0}" -f $(if (Test-Path $WorkshopJsonPath) { "preserved" } else { "not present" }))
    if (-not $HasThumbnail) {
        Write-Host ""
        Write-Warning "No thumbnail.png found. Place a thumbnail at assets\thumbnail.png (or pass -ThumbnailPath) before uploading via Palworld Mod Uploader."
    }
    Write-Host ""
    Write-Host "Next step: Click Reload in Palworld Mod Uploader, upload to Steam, and add UE4SS (Workshop ID 3625223587) as a Required Item on Steam Workshop."
}
finally {
    Pop-Location
}
