param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$output = Join-Path $project 'build\diagnostic_history_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'diagnostic_history_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) { throw 'Diagnostic history test compilation failed' }
$evidence = Join-Path $project ('build\history-test-' + [guid]::NewGuid().ToString('N'))
& $output $evidence
if ($LASTEXITCODE -ne 0) { throw 'Diagnostic history tests failed' }
python -B (Join-Path $project '..\PoseLibrary\read_pose_history.py') --directory $evidence --last 2
if ($LASTEXITCODE -ne 0) { throw 'Diagnostic history reader failed' }
