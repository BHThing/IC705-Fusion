# Windows 10 / 11 x64. Self-contained Go module, no downloaded libraries.
param([string]$SourceSD = "", [string]$FullP1 = "")
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
$env:GOOS = 'windows'
$env:GOARCH = 'amd64'
$env:GOAMD64 = 'v1'
$env:CGO_ENABLED = '0'
$env:GOTOOLCHAIN = 'local'
$env:GOPROXY = 'off'
$env:GOWORK = 'off'
$env:STATION_DESK_WINE_PTY = ''
$env:P1_TEST_RESULT = ''
$env:DESK_REPORT_TEST = ''
$env:SDZIP = ''
$env:FULLZIP = ''
if ($SourceSD) { $env:SDZIP = (Resolve-Path -LiteralPath $SourceSD).Path }
if ($FullP1) { $env:FULLZIP = (Resolve-Path -LiteralPath $FullP1).Path }
if (-not [Environment]::Is64BitOperatingSystem -or $env:OS -ne 'Windows_NT') {
  throw 'Run this script on Windows x64.'
}
go version
if ($LASTEXITCODE -ne 0) { throw 'Go 1.26.x is required.' }
go vet ./...
if ($LASTEXITCODE -ne 0) { throw 'Go vet failed.' }
go test -count=1 -v ./...
if ($LASTEXITCODE -ne 0) { throw 'Go tests failed.' }
New-Item -ItemType Directory -Force -Path 'dist' | Out-Null
go build -buildvcs=false -trimpath -ldflags '-s -w -H=windowsgui -buildid=' -o 'dist\IC705-Station-Desk.exe' .
if ($LASTEXITCODE -ne 0) { throw 'Windows build failed.' }
Get-FileHash -LiteralPath 'dist\IC705-Station-Desk.exe' -Algorithm SHA256 | Format-List

