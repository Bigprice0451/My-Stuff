param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$output = Join-Path $project 'build\pose_editor_store_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'pose_editor_store_tests.cpp') -I (Join-Path $project 'src') -lbcrypt -o $output
if ($LASTEXITCODE -ne 0) { throw 'Pose editor storage test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Pose editor isolated storage tests failed' }
