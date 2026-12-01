$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$compiler = "C:\devkitPro\msys2\mingw64\bin\g++.exe"
if (Test-Path $compiler) {
    $env:PATH = "C:\devkitPro\msys2\mingw64\bin;$env:PATH"
    $testExe = Join-Path ([System.IO.Path]::GetTempPath()) "torrentshopnx_game_stage_utils_test.exe"
    try {
        Push-Location $repoRoot
        & $compiler -std=c++17 -Wall -Wextra -Werror pctest\test_game_stage_utils.cpp -o $testExe
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        & $testExe
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    } finally {
        Pop-Location
        Remove-Item $testExe -ErrorAction SilentlyContinue
    }
} elseif (Get-Command g++ -ErrorAction SilentlyContinue) {
    Push-Location $repoRoot
    try {
        & g++ -std=c++17 -Wall -Wextra -Werror pctest\test_game_stage_utils.cpp -o pctest\test_game_stage_utils_test
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        & .\pctest\test_game_stage_utils_test
    } finally {
        Remove-Item pctest\test_game_stage_utils_test -ErrorAction SilentlyContinue
        Pop-Location
    }
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} else {
    $docker = Get-Command docker -ErrorAction SilentlyContinue
    if (-not $docker -and (Test-Path "C:\Program Files\Docker\Docker\resources\bin\docker.exe")) {
        $docker = "C:\Program Files\Docker\Docker\resources\bin\docker.exe"
    }
    if (-not $docker) { throw "Install g++ or Docker to run this test." }
    & $docker run --rm -v "${repoRoot}:/workspace" -w /workspace devkitpro/devkita64:20260219 `
        bash -lc "g++ -std=c++17 -Wall -Wextra -Werror pctest/test_game_stage_utils.cpp -o /tmp/game_stage_utils_test && /tmp/game_stage_utils_test"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
Write-Host "Game stage utility tests passed."
