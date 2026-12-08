# Builds only the isolated test executable, never the addon or installed game.
# Test providers simulate foreground/key/raw events without touching real input.
$ErrorActionPreference = 'Stop'
$componentPath = Split-Path -Parent $PSScriptRoot
$compilerPath = (Get-Command 'x86_64-w64-mingw32-clang++.exe' -ErrorAction Stop).Source
$binaryPath = Join-Path $componentPath 'build\raw_mouse_input_tests.exe'
New-Item -ItemType Directory -Path (Split-Path -Parent $binaryPath) -Force | Out-Null
& $compilerPath -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -isystem (Join-Path $componentPath 'third_party\reshade\include') `
    (Join-Path $PSScriptRoot 'raw_mouse_input_tests.cpp') -luser32 -o $binaryPath
if ($LASTEXITCODE -ne 0) { throw 'Raw mouse test compilation failed.' }
& $binaryPath
if ($LASTEXITCODE -ne 0) { throw 'Raw mouse tests failed.' }
