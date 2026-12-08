param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
& python -B (Join-Path $PSScriptRoot 'test_expression_layout.py')
if ($LASTEXITCODE -ne 0) { throw 'Original-archive expression ownership check failed' }
$minHook = Join-Path $project '..\UnchartedChloeGear\third_party\minhook-1.3.4'
$output = Join-Path $project 'build\expression_pose_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I "$minHook\include" `
    (Join-Path $PSScriptRoot 'expression_pose_tests.cpp') -lbcrypt -o $output
if ($LASTEXITCODE -ne 0) { throw 'Expression runtime test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Expression runtime tests failed' }
