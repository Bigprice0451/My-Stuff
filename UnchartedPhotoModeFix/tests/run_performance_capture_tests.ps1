param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$testOutput = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\performance_capture_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'performance_capture_tests.cpp') -o $testOutput
if ($LASTEXITCODE -ne 0) { throw 'Recorder lifecycle test did not compile' }
& $testOutput
if ($LASTEXITCODE -ne 0) { throw 'Recorder lifecycle test failed' }
