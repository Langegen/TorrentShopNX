# Builds the PC engine test on Windows with devkitPro MSYS2.
# Run from the repo root:  powershell -ExecutionPolicy Bypass -File pctest\build.ps1

$env:PATH = "C:\devkitPro\msys2\mingw64\bin;C:\devkitPro\msys2\usr\bin;$env:PATH"

$GCC = "C:\devkitPro\msys2\mingw64\bin\gcc.exe"
$GPP = "C:\devkitPro\msys2\mingw64\bin\g++.exe"

$CFLAGS = @(
    "-O2", "-g", "-Wall",
    "-Ipctest\compat",
    "-Isource\engine",
    "-Iinclude\engine",
    "-Ipctest\deps\include"
)

$CXXFLAGS = @(
    "-O2", "-g", "-Wall", "-std=c++11", "-DPOSIX",
    "-Ipctest\compat",
    "-Isource\engine",
    "-Iinclude\engine",
    "-Ipctest\deps\include"
)

$COMMON_SOURCES = @(
    "source\engine\bencode.c",
    "source\engine\torrent_meta.c",
    "source\engine\meta_fetch.c",
    "source\engine\udp_tracker.c",
    "source\engine\bt_peer.c",
    "source\engine\torrentfs.c",
    "source\engine\magnet.c",
    "source\engine\dht.c",
    "source\engine\dhtclient.c",
    "source\engine\engine.c",
    "source\engine\engine_log.c",
    "source\engine\mse_peer.c",
    "source\engine\listen.c",
    "source\engine\upnp.c",
    "source\engine\natpmp.c",
    "pctest\utpstub.c"
)

$CPP_SOURCES = @(
    "source\engine\utp.cpp",
    "source\engine\utp_utils.cpp",
    "source\engine\utp_nb.cpp"
)

$CPP_OBJ = @(
    "pctest\utp.o",
    "pctest\utp_utils.o",
    "pctest\utp_nb.o"
)

$LIBS = @(
    "-lmbedcrypto", "-lmbedtls", "-lmbedx509",
    "-lcurl", "-lz", "-lws2_32", "-liphlpapi", "-lstdc++", "-lpthread"
)

function Build-CppObjects {
    for ($i = 0; $i -lt $CPP_SOURCES.Count; $i++) {
        & $GPP @CXXFLAGS -c $CPP_SOURCES[$i] -o $CPP_OBJ[$i]
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
}

# Builds the full app-stack test (real CustomEngineBackend/Scheduler/Health/
# Client + RingBuffer + engine) the same way the app links them.
function Build-AppTest {
    $OBJDIR = "pctest\obj"
    if (-not (Test-Path $OBJDIR)) { New-Item -ItemType Directory -Path $OBJDIR | Out-Null }

    $cobj = @()
    foreach ($src in $COMMON_SOURCES) {
        $o = Join-Path $OBJDIR ([System.IO.Path]::GetFileName($src) + ".o")
        & $GCC @CFLAGS -c $src -o $o
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $cobj += $o
    }

    $APP_CPP = @(
        "pctest\apptest.cpp",
        "source\config\config.cpp",
        "source\datasource\custom_engine_backend.cpp",
        "source\datasource\custom_engine_client.cpp",
        "source\datasource\custom_engine_scheduler.cpp",
        "source\datasource\custom_engine_health.cpp",
        "source\utils\log.cpp",
        "source\buffer\ring_buffer.cpp"
    )
    $appcpp = @()
    foreach ($src in $APP_CPP) {
        $o = Join-Path $OBJDIR ([System.IO.Path]::GetFileName($src) + ".o")
        & $GPP @CXXFLAGS -std=c++17 -pthread -DTSNX_USE_CUSTOM_ENGINE=1 -Isource -Iinclude -Isource\datasource -Isource\utils -Isource\buffer -Isource\config -c $src -o $o
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $appcpp += $o
    }

    & $GPP @CXXFLAGS -std=c++17 $cobj $appcpp $CPP_OBJ -o "pctest\apptest" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\apptest"
}

function Build-NetBrowsingTest {
    & $GPP @CXXFLAGS -std=c++17 -Ipctest\compat -Iinclude -Isource pctest\test_net_browsing.cpp source\net\http_client.cpp source\utils\log.cpp -lcurl -lws2_32 -liphlpapi -lpthread -o "pctest\test_net_browsing"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_net_browsing"
}

function Build-Test($name) {
    $src = @("pctest\$name.c") + $COMMON_SOURCES + $CPP_OBJ
    & $GCC @CFLAGS @src -o "pctest\$name" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\$name"
}

function Build-PerfTest {
    $OBJDIR = "pctest\obj"
    if (-not (Test-Path $OBJDIR)) { New-Item -ItemType Directory -Path $OBJDIR | Out-Null }
    $cobj = @()
    foreach ($src in $COMMON_SOURCES) {
        $o = Join-Path $OBJDIR ([System.IO.Path]::GetFileName($src) + ".o")
        if (-not (Test-Path $o)) {
            & $GCC @CFLAGS -c $src -o $o
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        $cobj += $o
    }
    $o_perf = Join-Path $OBJDIR "test_engine_perf.o"
    & $GPP @CXXFLAGS -std=c++17 -c pctest\test_engine_perf.cpp -o $o_perf
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $GPP @CXXFLAGS -std=c++17 $cobj $o_perf $CPP_OBJ -o "pctest\test_engine_perf" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_engine_perf"
}

# Engine registry stress test (concurrent remove/re-add, reads, status polls).
function Build-RegistryTest {
    $OBJDIR = "pctest\obj"
    if (-not (Test-Path $OBJDIR)) { New-Item -ItemType Directory -Path $OBJDIR | Out-Null }
    $cobj = @()
    foreach ($src in $COMMON_SOURCES) {
        $o = Join-Path $OBJDIR ([System.IO.Path]::GetFileName($src) + ".o")
        if (-not (Test-Path $o)) {
            & $GCC @CFLAGS -c $src -o $o
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        $cobj += $o
    }
    $o_reg = Join-Path $OBJDIR "test_registry.o"
    & $GPP @CXXFLAGS -std=c++17 -Ipctest -c pctest\test_registry.cpp -o $o_reg
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $GPP @CXXFLAGS -std=c++17 $cobj $o_reg $CPP_OBJ -o "pctest\test_registry" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_registry"

    # Multi-seeder scheduler test (hedging, CANCEL, zones, strict verify).
    # Links the app's CustomEngineScheduler (+ util log) for --appsched.
    $SW_INC = @("-Isource", "-Iinclude", "-Isource\datasource", "-Isource\utils")
    $o_sw = Join-Path $OBJDIR "test_swarm_sched.o"
    & $GPP @CXXFLAGS -std=c++17 -pthread @SW_INC -c pctest\test_swarm_sched.cpp -o $o_sw
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $o_sched = Join-Path $OBJDIR "sw_custom_engine_scheduler.o"
    & $GPP @CXXFLAGS -std=c++17 -pthread @SW_INC -c source\datasource\custom_engine_scheduler.cpp -o $o_sched
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $o_log = Join-Path $OBJDIR "sw_log.o"
    & $GPP @CXXFLAGS -std=c++17 -pthread @SW_INC -c source\utils\log.cpp -o $o_log
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $GPP @CXXFLAGS -std=c++17 $cobj $o_sw $o_sched $o_log $CPP_OBJ -o "pctest\test_swarm_sched" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_swarm_sched"

    # Peer rotation test (24 seeders, session cap): reuses the swarm test.
    $o_rot = Join-Path $OBJDIR "test_rotation.o"
    & $GPP @CXXFLAGS -std=c++17 -pthread @SW_INC -Ipctest -c pctest\test_rotation.cpp -o $o_rot
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $GPP @CXXFLAGS -std=c++17 $cobj $o_rot $o_sched $o_log $CPP_OBJ -o "pctest\test_rotation" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_rotation"

    # Peer pool index fuzz test: includes torrentfs.c, so link everything else.
    $o_pool = Join-Path $OBJDIR "test_pool.o"
    & $GCC @CFLAGS -c pctest\test_pool.c -o $o_pool
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $cobj_nofs = $cobj | Where-Object { $_ -notlike "*torrentfs.c.o" }
    & $GPP @CXXFLAGS -std=c++17 $cobj_nofs $o_pool $CPP_OBJ -o "pctest\test_pool" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_pool"

    # DHT search continuity unit test: includes dht.c, so link everything else.
    $o_dht = Join-Path $OBJDIR "test_dht.o"
    & $GCC @CFLAGS -c pctest\test_dht.c -o $o_dht
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $cobj_nodht = $cobj | Where-Object { $_ -notlike "*dht.c.o" }
    & $GPP @CXXFLAGS -std=c++17 $cobj_nodht $o_dht $CPP_OBJ -o "pctest\test_dht" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_dht"
}

function Build-MechanismsTest {
    $OBJDIR = "pctest\obj"
    if (-not (Test-Path $OBJDIR)) { New-Item -ItemType Directory -Path $OBJDIR | Out-Null }
    $cobj = @()
    foreach ($src in $COMMON_SOURCES) {
        $o = Join-Path $OBJDIR ([System.IO.Path]::GetFileName($src) + ".o")
        if (-not (Test-Path $o)) {
            & $GCC @CFLAGS -c $src -o $o
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        $cobj += $o
    }
    # Wire formats (extended handshake, ut_holepunch, MSE) + NAT-PMP mock
    # gateway, the 3-process incoming-uTP / hole-punch test, and the live MSE
    # test against python-libtorrent (pctest\run_mse_live.ps1).
    foreach ($t in @("test_ext_msgs", "test_holepunch", "test_mse_live")) {
        $o_t = Join-Path $OBJDIR "$t.o"
        & $GPP @CXXFLAGS -std=c++17 -c "pctest\$t.cpp" -o $o_t
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        & $GPP @CXXFLAGS -std=c++17 $cobj $o_t $CPP_OBJ -o "pctest\$t" @LIBS
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        Write-Host "OK -> pctest\$t"
    }

    $o_mech = Join-Path $OBJDIR "test_mechanisms.o"
    & $GPP @CXXFLAGS -std=c++17 -c pctest\test_mechanisms.cpp -o $o_mech
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $GPP @CXXFLAGS -std=c++17 $cobj $o_mech $CPP_OBJ -o "pctest\test_mechanisms" @LIBS
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_mechanisms"
}

# 7z codec pre-check + libarchive ARM64 + rollback of partial extraction.
# Needs mingw-w64-x86_64-libarchive. Run:
#   pctest\test_extract_safety.exe <dir with big_arm64.7z, small_corrupt.7z, encrypted.7z, src_big\> <workDir>
function Build-ExtractSafetyTest {
    $OBJDIR = "pctest\obj\xs"
    if (-not (Test-Path $OBJDIR)) { New-Item -ItemType Directory -Path $OBJDIR -Force | Out-Null }
    $objs = @()
    foreach ($src in (Get-ChildItem "source\7zsdk\*.c")) {
        $o = Join-Path $OBJDIR ($src.Name + ".o")
        & $GCC -O1 -DZ7_PPMD_SUPPORT -DZ7_EXTRACT_ONLY -c $src.FullName -o $o
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $objs += $o
    }
    $XS_CPP = @(
        "pctest\test_extract_safety.cpp",
        "source\utils\archive_utils.cpp",
        "source\utils\sevenzip_utils.cpp",
        "source\utils\extraction_journal.cpp",
        "source\utils\file_ops.cpp",
        "source\utils\big_file.cpp",
        "source\utils\log.cpp"
    )
    foreach ($src in $XS_CPP) {
        $o = Join-Path $OBJDIR ([System.IO.Path]::GetFileName($src) + ".o")
        & $GPP -std=gnu++20 -O1 -g -Isource -Iinclude -c $src -o $o
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $objs += $o
    }
    & $GPP $objs -o "pctest\test_extract_safety" -larchive
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "OK -> pctest\test_extract_safety"
}

Build-CppObjects

Build-Test "test_bencode"
Build-Test "test_magnet"
Build-Test "test_torrent_meta"
Build-Test "test_meta_fetch"
Build-Test "test_engine"
Build-Test "streamtest"
Build-Test "diagtest"
Build-Test "dhttest"
Build-AppTest
Build-NetBrowsingTest
Build-PerfTest
Build-RegistryTest
Build-MechanismsTest
Build-ExtractSafetyTest

