$ErrorActionPreference = "Stop"

$RootDir = Split-Path -Parent $PSScriptRoot
$BackupExe = "D:\Tools\MetroEx\MetroEx_Git_backup\_build\MetroEX.exe"
$GameDir = if ($env:METROEX_TEST_GAME_DIR) { $env:METROEX_TEST_GAME_DIR } else { "D:\GOG Games\Metro Last Light Redux" }
$VfxPath = Join-Path $GameDir "content.vfx"

$manifest = [ordered]@{
    captured_at = (Get-Date).ToString("o")
    backup_exe = [ordered]@{
        path = $BackupExe
        exists = (Test-Path $BackupExe)
        size = if (Test-Path $BackupExe) { (Get-Item $BackupExe).Length } else { 0 }
        sha256 = if (Test-Path $BackupExe) { (Get-FileHash $BackupExe -Algorithm SHA256).Hash } else { "" }
    }
    test_game = [ordered]@{
        dir = $GameDir
        vfx_exists = (Test-Path $VfxPath)
        vfx_size = if (Test-Path $VfxPath) { (Get-Item $VfxPath).Length } else { 0 }
        expected_game_version = "Redux (2033 / Last Light)"
        expected_packages = 33
        expected_files = 106325
        expected_duplicates = 31713
    }
}

$outPath = Join-Path $PSScriptRoot "baseline_manifest.json"
$manifest | ConvertTo-Json -Depth 5 | Set-Content $outPath -Encoding UTF8
Write-Host "Baseline manifest written to $outPath"
Get-Content $outPath
