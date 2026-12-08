param(
    [Parameter(Mandatory=$true)][string]$Configuration,
    [Parameter(Mandatory=$true)][string]$Store,
    [Parameter(Mandatory=$true)][UInt64]$Id,
    [string]$Compiler = 'x86_64-w64-mingw32-clang++'
)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$build=Join-Path $project 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$test=Join-Path $build 'native_face_export_integration.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -municode `
    (Join-Path $PSScriptRoot 'native_face_export_integration.cpp') -lbcrypt -o $test
if($LASTEXITCODE -ne 0){throw 'Native face export integration compilation failed'}
& $test $Configuration $Store $Id
if($LASTEXITCODE -ne 0){throw 'Native face export integration failed; inspect the reported export details'}
