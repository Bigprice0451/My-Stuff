param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$output = Join-Path $root 'build\shader_capture_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Werror -Wno-unknown-attributes -static `
    '-isystem' (Join-Path $root 'third_party\reshade\include') `
    (Join-Path $PSScriptRoot 'shader_capture_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) { throw 'Shader recorder test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Shader recorder tests failed' }
