param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$test=Join-Path $build 'native_face_export_job_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'native_face_export_job_tests.cpp') -lshell32 -o $test
if ($LASTEXITCODE -ne 0) { throw 'Native face export job compilation failed' }
& $test
if ($LASTEXITCODE -ne 0) { throw 'Native face export job tests failed' }
