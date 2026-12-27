param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release",
    [string]$BuildDir = ".\build\msvc",
    [string]$OutputDir = ".\publish-native",
    [string]$ZipFile = ".\release-native\MouseClickRecorder-native-win-x64.zip",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

Write-Host "Configuring MouseClickRecorder (CMake, MSVC /MT, x64, $Configuration)..." -ForegroundColor Cyan
cmake -S . -B $BuildDir -A x64
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed."
}

Write-Host "Building MouseClickRecorder ($Configuration)..." -ForegroundColor Cyan
cmake --build $BuildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) {
    throw "CMake build failed."
}

if (-not $SkipTests) {
    Write-Host "Running native tests ($Configuration)..." -ForegroundColor Cyan
    ctest --test-dir $BuildDir -C $Configuration --output-on-failure
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed."
    }
}

$exePath = Join-Path (Join-Path $BuildDir $Configuration) "MouseClickRecorder.exe"
if (-not (Test-Path $exePath)) {
    throw "Expected executable not found at $exePath"
}

# Safe staging: NEVER delete $OutputDir and NEVER overwrite mouse_clicker.db or config.json.
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$destExe = Join-Path $OutputDir "MouseClickRecorder.exe"
Copy-Item -Force -Path $exePath -Destination $destExe

$zipCreated = $false
if (-not [string]::IsNullOrWhiteSpace($ZipFile)) {
    if (Test-Path -Path $ZipFile -PathType Container) {
        throw "ZipFile path points to a directory: $ZipFile"
    }
    if (-not $ZipFile.EndsWith(".zip", [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "ZipFile must end with .zip: $ZipFile"
    }
    $zipParent = Split-Path -Parent $ZipFile
    if (-not [string]::IsNullOrEmpty($zipParent)) {
        New-Item -ItemType Directory -Force -Path $zipParent | Out-Null
    }
    Compress-Archive -Path $destExe -DestinationPath $ZipFile -Force
    $zipCreated = $true
}

$size = (Get-Item $destExe).Length
Write-Host ("Build completed: {0} ({1:N2} MB)" -f $destExe, ($size / 1MB)) -ForegroundColor Green
if ($zipCreated) {
    Write-Host "Archive created: $ZipFile" -ForegroundColor Green
}
