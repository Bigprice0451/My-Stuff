param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
& python -B (Join-Path $PSScriptRoot 'test_eye_gaze_native_hierarchy.py')
if ($LASTEXITCODE -ne 0) { throw 'Native hierarchy capacity regression failed' }
$minHook = Join-Path $project '..\UnchartedChloeGear\third_party\minhook-1.3.4'
$output = Join-Path $project 'build\eye_gaze_tests.exe'
$objects = @('buffer.o','hook.o','trampoline.o','hde64.o') | ForEach-Object {
    $object = Join-Path $project "build\native_taa_tests\$_"
    if (-not (Test-Path -LiteralPath $object)) { throw "Run run_native_taa_tests.ps1 first: missing $object" }
    $object
}
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I "$minHook\include" `
    (Join-Path $PSScriptRoot 'eye_gaze_tests.cpp') @objects -o $output
if ($LASTEXITCODE -ne 0) { throw 'Eye gaze test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Eye gaze tests failed' }
