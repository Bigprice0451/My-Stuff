param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$bridgeRoot = Split-Path -Parent $PSScriptRoot
$bridgeBuild = Join-Path $bridgeRoot 'build\pose_bridge_tests'
New-Item -ItemType Directory -Path $bridgeBuild -Force | Out-Null
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I "$bridgeRoot\..\UnchartedChloeGear\third_party\minhook-1.3.4\include" -I "$bridgeRoot\src" `
    (Join-Path $PSScriptRoot 'pose_library_bridge_fixture.cpp') -lbcrypt -o "$bridgeBuild\pose_library_bridge_fixture.exe"
if ($LASTEXITCODE -ne 0) { throw 'Pose bridge fixture compilation failed' }
python -B (Join-Path $PSScriptRoot 'test_pose_library_bridge.py')
if ($LASTEXITCODE -ne 0) { throw 'Pose bridge transport or manager integration tests failed' }
