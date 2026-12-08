param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$output = Join-Path $project 'build\retained_breast_scale_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'retained_breast_scale_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) { throw 'Retained breast scale test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Retained breast scale tests failed' }
