param(
    [string]$Configuration = "Release",
    [string]$OutputDir = ".\bin\Release",
    [string]$ZipFile = ".\release\MouseClickRecorder-v2.0.zip"
)

$ErrorActionPreference = "Stop"

Write-Host "Restoring & testing MouseClickRecorder..." -ForegroundColor Cyan
dotnet test .\MouseClickRecorder.sln -c $Configuration
if ($LASTEXITCODE -ne 0) {
    throw "Tests failed."
}

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $ZipFile) | Out-Null

Write-Host "Publishing MouseClickRecorder ($Configuration)..." -ForegroundColor Cyan
dotnet publish .\src\MouseClickRecorder\MouseClickRecorder.csproj -c $Configuration -r win-x64 --self-contained false -o $OutputDir
if ($LASTEXITCODE -ne 0) {
    throw "Publish failed."
}

Write-Host "Creating archive: $ZipFile" -ForegroundColor Cyan
if (Test-Path $ZipFile) {
    Remove-Item -Force $ZipFile
}
Compress-Archive -Path "$OutputDir\*" -DestinationPath $ZipFile -Force

Write-Host "Build completed: $OutputDir\MouseClickRecorder.exe" -ForegroundColor Green
Write-Host "Archive created: $ZipFile" -ForegroundColor Green
