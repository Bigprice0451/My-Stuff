param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$build=Join-Path $project 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$test=Join-Path $build 'photo_playback_runtime_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'photo_playback_runtime_tests.cpp') -o $test
if($LASTEXITCODE -ne 0){throw 'Photo playback runtime compilation failed'}
& $test
if($LASTEXITCODE -ne 0){throw 'Photo playback runtime tests failed'}
