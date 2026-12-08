# Builds and runs port release tracking, game version, library update status, and port planner tests.
# Run from repo root: powershell -ExecutionPolicy Bypass -File pctest\run_port_version_tests.ps1

$env:PATH = "C:\devkitPro\msys2\mingw64\bin;C:\devkitPro\msys2\usr\bin;$env:PATH"
$GPP = "C:\devkitPro\msys2\mingw64\bin\g++.exe"
if (-not (Test-Path $GPP)) { $GPP = "g++" }
$flags = @("-O1", "-g", "-Wall", "-Wextra", "-std=c++17", "-Isource", "-I_external\borealis\library\include")

& $GPP @flags -o pctest\test_port_version.exe pctest\test_port_version.cpp `
    source\catalog\homebrew_package.cpp source\installer\installed_ports.cpp
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED: test_port_version"; exit 1 }

& $GPP @flags -o pctest\test_game_version.exe pctest\test_game_version.cpp
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED: test_game_version"; exit 1 }

& $GPP @flags -o pctest\test_library_update_status.exe pctest\test_library_update_status.cpp
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED: test_library_update_status"; exit 1 }

$failed = 0
& .\pctest\test_port_version.exe
if ($LASTEXITCODE -ne 0) { $failed = 1 }
& .\pctest\test_game_version.exe
if ($LASTEXITCODE -ne 0) { $failed = 1 }
& .\pctest\test_library_update_status.exe
if ($LASTEXITCODE -ne 0) { $failed = 1 }

Remove-Item pctest\test_port_version.exe, pctest\test_game_version.exe, pctest\test_library_update_status.exe -ErrorAction SilentlyContinue
exit $failed
