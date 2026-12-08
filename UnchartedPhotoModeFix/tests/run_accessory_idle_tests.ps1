param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$idleRoot=Split-Path -Parent $PSScriptRoot
$idleBuild=Join-Path $idleRoot 'build'
$idleInclude=Join-Path $idleRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$idleExe=Join-Path $idleBuild 'accessory_idle_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $idleInclude `
    (Join-Path $PSScriptRoot 'accessory_idle_tests.cpp') -o $idleExe -ld3d12 -ldxgi -ldxguid
if($LASTEXITCODE -ne 0){throw 'Accessory idle path tests did not compile.'}
& $idleExe
if($LASTEXITCODE -ne 0){throw 'Accessory idle path or actual WARP transfer test failed.'}
