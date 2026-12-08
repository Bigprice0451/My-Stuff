param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$output = Join-Path $build 'native_face_capture_tests.exe'
# Isolated memory and uniquely owned temporary files only. No game is opened.
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'native_face_capture_tests.cpp') -lbcrypt -o $output
if ($LASTEXITCODE -ne 0) { throw 'Native face test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Native face capture/storage tests failed' }
$replayOutput = Join-Path $build 'native_face_replay_bounds_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'native_face_replay_bounds_tests.cpp') -lbcrypt -o $replayOutput
if ($LASTEXITCODE -ne 0) { throw 'Native face replay validation test compilation failed' }
& python -B (Join-Path $PSScriptRoot 'test_native_face_replay_bounds.py') $replayOutput
if ($LASTEXITCODE -ne 0) { throw 'Original native face replay bounds tests failed' }
