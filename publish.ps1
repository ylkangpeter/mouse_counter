param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release",
    [string]$BuildDir = ".\build\msvc",
    [string]$OutputPath = ".\publish-native"
)

$ErrorActionPreference = "Stop"

Write-Host "Publishing native MouseClickRecorder ($Configuration)..." -ForegroundColor Green

cmake -S . -B $BuildDir -A x64
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed."
}

cmake --build $BuildDir --config $Configuration --parallel --target MouseClickRecorder
if ($LASTEXITCODE -ne 0) {
    throw "CMake build failed."
}

$exePath = Join-Path (Join-Path $BuildDir $Configuration) "MouseClickRecorder.exe"
if (-not (Test-Path $exePath)) {
    $altExe = Join-Path $BuildDir "MouseClickRecorder.exe"
    if (Test-Path $altExe) {
        $exePath = $altExe
    } else {
        throw "Expected executable not found at $exePath"
    }
}

# Safe staging: NEVER remove $OutputPath and NEVER touch existing mouse_clicker.db or config.json.
New-Item -ItemType Directory -Force -Path $OutputPath | Out-Null
$destExe = Join-Path $OutputPath "MouseClickRecorder.exe"
Copy-Item -Force -Path $exePath -Destination $destExe

$info = Get-Item $destExe
$sizeStr = if ($info.Length -gt 1MB) { "{0:N2} MB" -f ($info.Length / 1MB) }
           elseif ($info.Length -gt 1KB) { "{0:N2} KB" -f ($info.Length / 1KB) }
           else { "$($info.Length) B" }

Write-Host ""
Write-Host "Output directory: $OutputPath" -ForegroundColor Cyan
Write-Host ("  {0,-32} {1,10}" -f $info.Name, $sizeStr)
Write-Host "Safe staging succeeded (existing DB/config preserved)." -ForegroundColor Green
