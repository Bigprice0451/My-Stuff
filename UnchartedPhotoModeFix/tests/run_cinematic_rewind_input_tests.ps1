param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$test=Join-Path $project 'build\cinematic_rewind_input_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'cinematic_rewind_input_tests.cpp') -o $test
if($LASTEXITCODE -ne 0){throw 'Reverse input policy compilation failed'}
& $test
if($LASTEXITCODE -ne 0){throw 'Reverse input policy tests failed'}
