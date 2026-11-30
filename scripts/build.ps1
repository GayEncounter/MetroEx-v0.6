param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release",
    [string]$Target = "Build",
    [string]$Project = ""
)

$ErrorActionPreference = "Stop"

$RootDir = Split-Path -Parent $PSScriptRoot
$SolutionPath = Join-Path $RootDir "MetroEX.sln"
$PackagesDir = Join-Path $RootDir "packages"
$RefPath = Join-Path $PackagesDir "microsoft.netframework.referenceassemblies.net472\1.0.3\build\.NETFramework\v4.7.2"

# Locate MSBuild from VS 2022 (BuildTools, Community, Professional, Enterprise)
$MsBuildCandidates = @(
    "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe",
    "${env:ProgramFiles}\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe",
    "${env:ProgramFiles}\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe",
    "${env:ProgramFiles}\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe"
)
$MsBuild = $MsBuildCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $MsBuild) {
    throw "MSBuild.exe (VS 2022) not found. Install Visual Studio 2022 Build Tools with C++ and C++/CLI."
}

# Ensure .NET Framework 4.7.2 Reference Assemblies exist (system or local NuGet package)
$SystemNet472 = "${env:ProgramFiles(x86)}\Reference Assemblies\Microsoft\Framework\.NETFramework\v4.7.2"
$UseFrameworkOverride = $false
if (-not (Test-Path $SystemNet472)) {
    if (-not (Test-Path $RefPath)) {
        Write-Host "[build.ps1] Restoring Microsoft.NETFramework.ReferenceAssemblies.net472..."
        New-Item -ItemType Directory -Force -Path $PackagesDir | Out-Null
        $tmpDir = Join-Path $PackagesDir "_restore_tmp"
        New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
        @'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net472</TargetFramework>
  </PropertyGroup>
  <ItemGroup>
    <PackageReference Include="Microsoft.NETFramework.ReferenceAssemblies.net472" Version="1.0.3" />
  </ItemGroup>
</Project>
'@ | Set-Content (Join-Path $tmpDir "restore.csproj") -Encoding UTF8
        & dotnet restore (Join-Path $tmpDir "restore.csproj") --packages $PackagesDir
        Remove-Item -Recurse -Force $tmpDir
    }
    $UseFrameworkOverride = $true
}

# Ensure x64 mscoree.lib exists for C++/CLI linking when .NET 4.7.2 SDK isn't installed system-wide
$MscoreeDir = Join-Path $PackagesDir "net472_lib\x64"
$MscoreeLib = Join-Path $MscoreeDir "mscoree.lib"
$SystemSdkLib = "${env:ProgramFiles(x86)}\Microsoft SDKs\Windows\v10.0A\Lib\NETFX 4.7.2 Tools\x64\mscoree.lib"
if (-not (Test-Path $SystemSdkLib)) {
    if (-not (Test-Path $MscoreeLib)) {
        Write-Host "[build.ps1] Generating x64 mscoree.lib import library from System32\mscoree.dll..."
        $VsRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $MsBuild)))
        $VcBin = Get-ChildItem (Join-Path $VsRoot "VC\Tools\MSVC") -Directory | Sort-Object Name -Descending | Select-Object -First 1 | ForEach-Object { Join-Path $_.FullName "bin\Hostx64\x64" }
        New-Item -ItemType Directory -Force -Path $MscoreeDir | Out-Null
        $exp = & (Join-Path $VcBin "dumpbin.exe") /exports "$env:SystemRoot\System32\mscoree.dll"
        $defLines = @("LIBRARY mscoree.dll", "EXPORTS")
        foreach ($line in $exp) {
            if ($line -match '^\s+(\d+)\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([A-Za-z_][A-Za-z0-9_@?]+)') {
                $sym = $Matches[2]
                if ($sym -in @("DllCanUnloadNow","DllGetClassObject","DllRegisterServer","DllUnregisterServer")) {
                    $defLines += "    $sym PRIVATE"
                } else {
                    $defLines += "    $sym"
                }
            }
        }
        $defPath = Join-Path $MscoreeDir "mscoree.def"
        $defLines | Set-Content $defPath -Encoding ASCII
        & (Join-Path $VcBin "lib.exe") /nologo "/def:$defPath" "/out:$MscoreeLib" /machine:x64 | Out-Null
    }
    $env:LIB = if ($env:LIB) { "$MscoreeDir;$env:LIB" } else { $MscoreeDir }
}

# Safely move aside locked binaries (e.g. when metroex-headless MCP is active) so linker never fails with LNK1104
$BuildOutDir = Join-Path $RootDir "_build"
if (Test-Path $BuildOutDir) {
    Get-ChildItem $BuildOutDir -Filter "*.old.*" -ErrorAction SilentlyContinue | ForEach-Object {
        Remove-Item $_.FullName -Force -ErrorAction SilentlyContinue
    }
    foreach ($binName in @("MetroEX.exe", "MetroEX_D.exe", "MetroEXControls.dll", "MetroEXMcp.dll")) {
        $binPath = Join-Path $BuildOutDir $binName
        if (Test-Path $binPath) {
            try {
                $fs = [System.IO.File]::Open($binPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None)
                $fs.Close()
            } catch {
                $stamp = [DateTime]::UtcNow.ToString("yyyyMMddHHmmssfff")
                $moved = "$binPath.old.$stamp"
                Write-Host "[build.ps1] Moving locked $binName -> $(Split-Path -Leaf $moved)"
                Move-Item -LiteralPath $binPath -Destination $moved -Force -ErrorAction SilentlyContinue
            }
        }
    }
}

$BuildTargetFile = if ($Project) { Join-Path $RootDir $Project } else { $SolutionPath }
$MsBuildArgs = @(
    $BuildTargetFile,
    "/t:$Target",
    "/p:Configuration=$Configuration",
    "/p:Platform=x64",
    "/m",
    "/v:minimal",
    "/nologo"
)
if ($UseFrameworkOverride) {
    $MsBuildArgs += "/p:FrameworkPathOverride=$RefPath"
    $MsBuildArgs += "/p:TargetFrameworkRootPath=$PackagesDir\microsoft.netframework.referenceassemblies.net472\1.0.3\build\"
}

Write-Host "[build.ps1] Running: $MsBuild $($MsBuildArgs -join ' ')"
& $MsBuild @MsBuildArgs
if ($LASTEXITCODE -ne 0) {
    throw "MSBuild failed with exit code $LASTEXITCODE"
}
Write-Host "[build.ps1] Build succeeded ($Configuration|x64)."
