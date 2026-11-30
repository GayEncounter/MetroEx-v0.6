param(
    [string]$SourceBuildDir = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($SourceBuildDir)) {
    $SourceBuildDir = Join-Path $RepoRoot "_build"
}
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $RepoRoot "build_standalone"
}

if (-not (Test-Path (Join-Path $SourceBuildDir "MetroEX.exe"))) {
    throw "MetroEX.exe not found in $SourceBuildDir. Build Release|x64 first."
}

if (Test-Path $OutDir) {
    Remove-Item -Recurse -Force $OutDir
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# 1. Core executable, managed assemblies, and Autodesk FBX SDK
$coreFiles = @(
    "MetroEX.exe",
    "MetroEXControls.dll",
    "MetroEXMcp.dll",
    "ObjectListView.dll",
    "libfbxsdk.dll"
)
foreach ($f in $coreFiles) {
    $src = Join-Path $SourceBuildDir $f
    if (-not (Test-Path $src)) {
        throw "Required runtime file missing: $src"
    }
    Copy-Item -Path $src -Destination (Join-Path $OutDir $f) -Force
}

# 2. Bundle Microsoft Visual C++ 2015-2022 (VC143) x64 CRT DLLs for zero-prereq standalone boot
$crtDir = Get-ChildItem "C:\Program Files*\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT" -Directory -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $crtDir) {
    throw "Could not locate Microsoft.VC143.CRT x64 redistributable directory."
}
Get-ChildItem -Path $crtDir -Filter "*.dll" | ForEach-Object {
    Copy-Item -Path $_.FullName -Destination (Join-Path $OutDir $_.Name) -Force
}

# 3. Copy legacy motion repair patches if present
$patchesSrc = Join-Path $SourceBuildDir "patches"
if (Test-Path $patchesSrc) {
    Copy-Item -Path $patchesSrc -Destination (Join-Path $OutDir "patches") -Recurse -Force
}

# 4. Summary
$allFiles = Get-ChildItem -Path $OutDir -Recurse -File
$totalMb = [math]::Round((($allFiles | Measure-Object -Property Length -Sum).Sum / 1MB), 2)
Write-Host "Standalone package ready: $OutDir ($($allFiles.Count) files, $totalMb MB)"
Get-ChildItem -Path $OutDir | Select-Object Mode, Name, Length | Format-Table -AutoSize
