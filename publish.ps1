param(
    [string]$OutputPath = ".\publish",
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"

Write-Host "Publishing MouseClickRecorder..." -ForegroundColor Green

if (Test-Path $OutputPath) {
    Remove-Item -Recurse -Force $OutputPath
}

dotnet publish .\src\MouseClickRecorder\MouseClickRecorder.csproj -c $Configuration -r win-x64 --self-contained false -o $OutputPath
if ($LASTEXITCODE -ne 0) {
    Write-Host "Publish failed." -ForegroundColor Red
    exit 1
}

Get-ChildItem -Path $OutputPath -Include "*.pdb", "log.txt" -Recurse | Remove-Item -Force -ErrorAction SilentlyContinue

$files = Get-ChildItem -Path $OutputPath -Recurse -File
$totalSize = ($files | Measure-Object -Property Length -Sum).Sum

Write-Host ""
Write-Host "Output directory: $OutputPath" -ForegroundColor Cyan
foreach ($file in $files) {
    $sizeStr = if ($file.Length -gt 1MB) { "{0:N2} MB" -f ($file.Length / 1MB) }
               elseif ($file.Length -gt 1KB) { "{0:N2} KB" -f ($file.Length / 1KB) }
               else { "$($file.Length) B" }
    Write-Host ("  {0,-40} {1,10}" -f $file.Name, $sizeStr)
}

$totalStr = if ($totalSize -gt 1MB) { "{0:N2} MB" -f ($totalSize / 1MB) }
            elseif ($totalSize -gt 1KB) { "{0:N2} KB" -f ($totalSize / 1KB) }
            else { "$totalSize B" }
Write-Host "Total size: $totalStr" -ForegroundColor Green
Write-Host "Publish succeeded." -ForegroundColor Green
