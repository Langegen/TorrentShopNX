# Builds and runs the Remote TorrServer PC integration test (pctest/test_remote_torrserver.cpp).
# Run from the repo root:  powershell -ExecutionPolicy Bypass -File pctest\run_remote_torrserver.ps1

$ErrorActionPreference = "Stop"
$env:PATH = "C:\devkitPro\msys2\mingw64\bin;C:\devkitPro\msys2\usr\bin;$env:PATH"
$GPP = "C:\devkitPro\msys2\mingw64\bin\g++.exe"
$GCC = "C:\devkitPro\msys2\mingw64\bin\gcc.exe"
if (-not (Test-Path $GPP)) { $GPP = "g++" }
if (-not (Test-Path $GCC)) { $GCC = "gcc" }

$objDir = Join-Path $env:TEMP "tsnx_obj_remote"
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

$inc = @(
    "-Iinclude",
    "-Isource",
    "-Isource\utils",
    "-Ipctest\compat",
    "-Ipctest\deps\include",
    "-I_external\libarchive-switch\include",
    "-I_external\borealis\library\include",
    "-I_external\borealis\library\include\borealis\extern",
    "-I_external\borealis\library\include\borealis\extern\nanovg",
    "-I_external\borealis\library\include\borealis\extern\tinyxml2",
    "-I_external\borealis\library\lib\extern",
    "-I_external\borealis\library\lib\extern\fmt\include",
    "-I_external\borealis\library\lib\extern\tweeny\include",
    "-I_external\borealis\library\lib\extern\yoga"
)
$defs = @("-D_WIN32_WINNT=0x0A00", "-DPOSIX=1", "-DYG_ENABLE_EVENTS=1", '-DBRLS_RESOURCES=\"./resources/\"')

$objs = @()
$cSources = Get-ChildItem "source\7zsdk\*.c"
foreach ($c in $cSources) {
    $obj = Join-Path $objDir ($c.BaseName + ".o")
    $objs += $obj
    if (-not (Test-Path $obj) -or ($c.LastWriteTime -gt (Get-Item $obj).LastWriteTime)) {
        & $GCC -O2 -w @inc @defs -c $c.FullName -o $obj
        if ($LASTEXITCODE -ne 0) { Write-Host "C BUILD FAILED: $($c.Name)"; exit 1 }
    }
}

$cppSources = @(
    "pctest\test_remote_torrserver.cpp",
    "source\torrent\torrent_manager.cpp",
    "source\datasource\remote_data_source.cpp",
    "source\datasource\external_torrserver_backend.cpp",
    "source\net\http_client.cpp",
    "source\utils\log.cpp",
    "source\utils\archive_peek.cpp",
    "source\utils\archive_utils.cpp",
    "source\utils\sevenzip_utils.cpp",
    "source\utils\file_ops.cpp",
    "source\utils\big_file.cpp",
    "source\utils\extraction_journal.cpp",
    "source\utils\posix_compat.cpp",
    "source\installer\PortInstallPlanner.cpp",
    "source\catalog\retro_layout.cpp"
)

foreach ($src in $cppSources) {
    $srcItem = Get-Item $src
    $obj = Join-Path $objDir ($srcItem.BaseName + ".o")
    $objs += $obj
    if (-not (Test-Path $obj) -or ($srcItem.LastWriteTime -gt (Get-Item $obj).LastWriteTime) -or ($src -eq "pctest\test_remote_torrserver.cpp")) {
        & $GPP -O1 -g -Wall -std=c++17 @inc @defs -c $src -o $obj
        if ($LASTEXITCODE -ne 0) { Write-Host "CXX BUILD FAILED: $src"; exit 1 }
    }
}

$exe = "pctest\test_remote_torrserver.exe"
$libs = @(
    "-Lpctest\deps\lib",
    "-lcurl", "-larchive", "-lbz2", "-llzma", "-llz4", "-lzstd", "-lexpat",
    "-lcrypto", "-lcrypt32", "-liconv", "-lz", "-lws2_32", "-liphlpapi", "-lpthread"
)
& $GPP -O1 -g -o $exe $objs @libs
if ($LASTEXITCODE -ne 0) { Write-Host "LINK FAILED"; exit 1 }

& ".\$exe"
$rc = $LASTEXITCODE
Remove-Item $exe -ErrorAction SilentlyContinue
exit $rc
