param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$output=Join-Path $PSScriptRoot '..\build\native_photo_freeze_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_photo_freeze_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) { throw 'Native Photo freeze fixture compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Native Photo freeze parity fixture failed' }
