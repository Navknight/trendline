# Build and run the Trendline demo (Windows, MSVC + vcpkg).
# Requires VCPKG_ROOT to be set. Targets: trendline_demo (exists),
# trendline_app and trendline_backtest_cli (planned).
$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")

if (-not $env:VCPKG_ROOT) { throw "Set VCPKG_ROOT to your vcpkg checkout first." }

cmake --preset windows-msvc
cmake --build --preset windows-msvc-release

$bin = "build\windows-msvc\Release"
if (Test-Path "$bin\trendline_app.exe") {
  & "$bin\trendline_app.exe" --demo @args
} elseif (Test-Path "$bin\trendline_demo.exe") {
  & "$bin\trendline_demo.exe" @args
} else {
  throw "No demo binary found in $bin"
}
