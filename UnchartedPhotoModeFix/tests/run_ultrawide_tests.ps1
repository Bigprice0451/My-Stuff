param([string]$Compiler='x86_64-w64-mingw32-clang++', [switch]$Benchmark)
$ErrorActionPreference='Stop'
$photoRoot=Split-Path -Parent $PSScriptRoot
$include=Join-Path $photoRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$objects=@(& (Join-Path $photoRoot 'Build-NativeDependencies.ps1') -Compiler $Compiler)
$binary=Join-Path $photoRoot 'build\native_ultrawide_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $include `
    (Join-Path $PSScriptRoot 'native_ultrawide_tests.cpp') @objects -o $binary
if($LASTEXITCODE -ne 0){throw 'Ultrawide fixture compilation failed'}
if($Benchmark) { & $binary --benchmark } else { & $binary }
if($LASTEXITCODE -ne 0){throw 'Ultrawide fixture failed'}
