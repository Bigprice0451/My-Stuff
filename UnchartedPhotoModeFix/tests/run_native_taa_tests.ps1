param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$taaRoot = Split-Path -Parent $PSScriptRoot
python (Join-Path $PSScriptRoot 'test_native_taa_adapter.py')
if ($LASTEXITCODE -ne 0) { throw 'Native TAA compatibility source guards failed' }
$taaBuild = Join-Path $taaRoot 'build\native_taa_tests'
$taaMinHook = Join-Path $taaRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4'
$taaObjects = @(& (Join-Path $taaRoot 'Build-NativeDependencies.ps1') -Compiler $Compiler -OutputDirectory $taaBuild)
$taaTest = Join-Path $taaBuild 'native_taa_runtime_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I "$taaMinHook\include" `
    (Join-Path $PSScriptRoot 'native_taa_runtime_tests.cpp') `
    (Join-Path $taaRoot 'src\native_taa_hooks.S') `
    (Join-Path $PSScriptRoot 'native_taa_hook_fixture.S') `
    @taaObjects -o $taaTest
if ($LASTEXITCODE -ne 0) { throw 'Native TAA test compilation failed' }
& $taaTest
if ($LASTEXITCODE -ne 0) { throw "Native TAA isolated test failed: $LASTEXITCODE" }
