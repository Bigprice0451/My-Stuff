param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$output = Join-Path $build 'camera_bookmarks_tests.exe'
# Only the test executable is built here. It creates and removes its own
# uniquely named temporary directory; no installed game or user store is used.
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'camera_bookmarks_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) { throw 'Camera bookmark test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Camera bookmark storage tests failed' }
