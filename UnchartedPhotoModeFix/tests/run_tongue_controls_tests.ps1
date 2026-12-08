param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$output=Join-Path $project 'build\tongue_controls_tests.exe'
& python -B (Join-Path $project '..\ExpressionLibrary\export_tongue_controls.py') --check
if ($LASTEXITCODE -ne 0) {throw 'Tongue source provenance failed'}
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'tongue_controls_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) {throw 'Tongue controls compilation failed'}
& $output
if ($LASTEXITCODE -ne 0) {throw 'Tongue controls tests failed'}
$preset=Join-Path $project 'build\tongue_preset_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -municode (Join-Path $PSScriptRoot 'tongue_preset_tests.cpp') -o $preset
if ($LASTEXITCODE -ne 0) {throw 'Tongue preset compilation failed'}
& $preset
if ($LASTEXITCODE -ne 0) {throw 'Tongue preset tests failed'}
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -municode (Join-Path $PSScriptRoot 'tongue_fixture_dump.cpp') -o (Join-Path $project 'build\tongue_fixture_dump.exe')
if ($LASTEXITCODE -ne 0) {throw 'Tongue offline fixture compilation failed'}
