param(
    [string]$Version = "",
    [string]$Repo = "lyadop/palworld-production-tracker",
    [string]$Notes = "",
    [switch]$SkipTests,
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"

$ModRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
. (Join-Path $ModRoot "tools\common.ps1")
$Meta = Load-ModMeta $ModRoot
if ([string]::IsNullOrWhiteSpace($Version)) { $Version = [string]$Meta.version }
$Tag = "v$Version"

# Locate gh CLI (falls back to default Windows install path if PATH not refreshed)
$GhCmd = Get-Command gh -ErrorAction SilentlyContinue
if ($GhCmd) {
    $GhExe = $GhCmd.Source
} else {
    $FallbackGh = "C:\Program Files\GitHub CLI\gh.exe"
    if (Test-Path $FallbackGh) {
        $GhExe = $FallbackGh
    } else {
        throw "GitHub CLI (gh) not found. Install it via: winget install GitHub.cli"
    }
}

$ExpectedOwner = ($Repo -split "/")[0]
if ([string]::IsNullOrWhiteSpace($ExpectedOwner) -or ($Repo -split "/").Count -ne 2) {
    throw "Invalid -Repo format '$Repo'. Expected '<owner>/<repo>'."
}

$RepoUrl = "https://github.com/$Repo.git"
$GhCredHelper = '!"' + ($GhExe -replace '\\', '/') + '" auth git-credential'

function Invoke-GitIsolated {
    param(
        [Parameter(Mandatory = $true)][string[]]$Args,
        [string]$WorkDir = $ModRoot
    )
    Push-Location $WorkDir
    try {
        & git -c credential.helper= -c "credential.helper=$GhCredHelper" @Args
        if ($LASTEXITCODE -ne 0) {
            throw "git command failed (exit $LASTEXITCODE): git $($Args -join ' ')"
        }
    } finally {
        Pop-Location
    }
}

$OutRoot = Join-Path $ModRoot "release_out"
$StageDir = Join-Path $OutRoot "github_stage"
$ArchiveZip = Join-Path $OutRoot "github_snapshot.zip"
$NotesFile = Join-Path $OutRoot "release_notes_$Tag.md"

Push-Location $ModRoot
try {
    # 1. Verify clean working tree and authenticated gh account
    Write-Host "[1/6] Verifying git state and gh account ($ExpectedOwner)..."
    $dirty = & git status --porcelain
    if ($LASTEXITCODE -ne 0) { throw "Failed to query git status." }
    if (-not [string]::IsNullOrWhiteSpace(($dirty -join ""))) {
        throw "Working tree has uncommitted changes. Commit your changes first so 'git archive HEAD' matches your release."
    }

    $userJson = & $GhExe api user 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "gh is not authenticated. Run 'gh auth login' as '$ExpectedOwner' first.`n$userJson"
    }
    $ghUser = $userJson | ConvertFrom-Json
    if ($ghUser.login -ne $ExpectedOwner) {
        throw "gh is logged in as '$($ghUser.login)', expected '$ExpectedOwner'. Switch account before publishing."
    }
    $CommitName = [string]$ghUser.login
    $CommitEmail = "$($ghUser.id)+$($ghUser.login)@users.noreply.github.com"
    Write-Host "Authenticated as $CommitName ($CommitEmail)"

    # 2. Check remote tag collision before building
    Write-Host "[2/6] Checking remote repository ($Repo)..."
    $remoteTag = & git -c credential.helper= -c "credential.helper=$GhCredHelper" ls-remote --tags $RepoUrl "refs/tags/$Tag"
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to access remote repository: $RepoUrl"
    }
    if (-not [string]::IsNullOrWhiteSpace(($remoteTag -join ""))) {
        throw "Tag '$Tag' already exists on $Repo. Bump version in mod_meta.json before publishing."
    }
    $remoteMain = & git -c credential.helper= -c "credential.helper=$GhCredHelper" ls-remote --heads $RepoUrl "refs/heads/main"
    $hasRemoteMain = -not [string]::IsNullOrWhiteSpace(($remoteMain -join ""))

    # 3. Run release packager (tests + Client/Co-op & Dedicated Server ZIPs)
    Write-Host "[3/6] Packaging Client/Co-op and Dedicated Server release ZIPs..."
    $pkgScript = Join-Path $ModRoot "tools\package_release.ps1"
    if ($SkipTests) {
        & $pkgScript -Version $Version -SkipTests
    } else {
        & $pkgScript -Version $Version
    }
    if ($LASTEXITCODE -ne 0) { throw "package_release.ps1 failed." }

    $ClientZip = Join-Path $OutRoot "LoggingTracker-v$Version.zip"
    $ServerZip = Join-Path $OutRoot "LoggingTracker-v$Version-Server.zip"
    foreach ($zip in @($ClientZip, $ServerZip)) {
        if (-not (Test-Path $zip)) {
            throw "Expected release archive not found: $zip"
        }
    }

    # 4. Prepare isolated staging repo (1 commit per version, no local dev history)
    Write-Host "[4/6] Staging clean snapshot commit for $Tag..."
    if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir }
    if (Test-Path $ArchiveZip) { Remove-Item -Force $ArchiveZip }

    if ($hasRemoteMain) {
        Invoke-GitIsolated -Args @("clone", "--depth", "1", "--branch", "main", $RepoUrl, $StageDir)
        Get-ChildItem -Path $StageDir -Force | Where-Object { $_.Name -ne ".git" } | Remove-Item -Recurse -Force
    } else {
        New-Item -ItemType Directory -Force -Path $StageDir | Out-Null
        Invoke-GitIsolated -Args @("init", "-b", "main") -WorkDir $StageDir
        Invoke-GitIsolated -Args @("remote", "add", "origin", $RepoUrl) -WorkDir $StageDir
    }

    & git archive --format=zip -o $ArchiveZip HEAD
    if ($LASTEXITCODE -ne 0) { throw "git archive failed." }
    Expand-Archive -Path $ArchiveZip -DestinationPath $StageDir -Force
    Remove-Item -Force $ArchiveZip

    # Set author identity strictly inside the temporary staging repo
    Invoke-GitIsolated -Args @("config", "user.name", $CommitName) -WorkDir $StageDir
    Invoke-GitIsolated -Args @("config", "user.email", $CommitEmail) -WorkDir $StageDir
    Invoke-GitIsolated -Args @("add", "-A") -WorkDir $StageDir

    $stagedDiff = & git -C $StageDir status --porcelain
    if ([string]::IsNullOrWhiteSpace(($stagedDiff -join ""))) {
        Invoke-GitIsolated -Args @("commit", "--allow-empty", "-m", "Release $Tag") -WorkDir $StageDir
    } else {
        Invoke-GitIsolated -Args @("commit", "-m", "Release $Tag") -WorkDir $StageDir
    }
    Invoke-GitIsolated -Args @("tag", "-a", $Tag, "-m", "Release $Tag") -WorkDir $StageDir

    # 5. Build release notes
    Write-Host "[5/6] Generating release notes..."
    $noteLines = New-Object System.Collections.Generic.List[string]
    if (-not [string]::IsNullOrWhiteSpace($Notes)) {
        $noteLines.Add("## Changes")
        $noteLines.Add($Notes.Trim())
        $noteLines.Add("")
    }
    $noteLines.Add("## Downloads")
    $noteLines.Add("- **Single-player / Co-op (Host & Guest)**: ``LoggingTracker-v$Version.zip``")
    $noteLines.Add("  - Extract into your Palworld root directory (installs UE4SS mod + ``LoggingTrackerSync_P.pak``).")
    $noteLines.Add("- **Dedicated Server**: ``LoggingTracker-v$Version-Server.zip``")
    $noteLines.Add("  - Extract into your PalServer root directory (Lua collector + ``LoggingTrackerSync_P.pak``, no client DLL).")
    $noteLines.Add("")
    $noteLines.Add("Steam Workshop: https://steamcommunity.com/sharedfiles/filedetails/?id=$($Meta.workshop_id)")
    Set-Content -Path $NotesFile -Value ($noteLines -join "`n") -Encoding UTF8

    # 6. Push commit/tag and create GitHub Release
    if ($DryRun) {
        Write-Host "[6/6] DryRun enabled. Skipping git push and GitHub Release creation."
        Write-Host "  Staging repo: $StageDir"
        Write-Host "  Release notes: $NotesFile"
        Write-Host "  Assets: $ClientZip, $ServerZip"
        return
    }

    Write-Host "[6/6] Pushing $Tag to $Repo and creating GitHub Release..."
    Invoke-GitIsolated -Args @("push", "origin", "main") -WorkDir $StageDir
    Invoke-GitIsolated -Args @("push", "origin", $Tag) -WorkDir $StageDir

    & $GhExe release create $Tag $ClientZip $ServerZip --repo $Repo --title "$($Meta.mod_name) $Tag" --notes-file $NotesFile
    if ($LASTEXITCODE -ne 0) { throw "gh release create failed." }

    # Clean up temporary staging files
    Remove-Item -Recurse -Force $StageDir
    Remove-Item -Force $NotesFile

    Write-Host ""
    Write-Host "Published $Tag to https://github.com/$Repo/releases/tag/$Tag"
} finally {
    Pop-Location
}
