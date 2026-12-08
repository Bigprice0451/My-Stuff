param([string]$Compiler='x86_64-w64-mingw32-clang++',[string]$FixtureDirectory)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
python -B (Join-Path $project '..\PoseLibrary\export_native_body_source.py') --output (Join-Path $project 'src\native_body_source.generated.hpp') --check
if($LASTEXITCODE -ne 0){throw 'Native body source verification failed'}
$output=Join-Path $project 'build\native_body_capture_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_body_capture_tests.cpp') -lbcrypt -o $output
if($LASTEXITCODE -ne 0){throw 'Native body capture test compilation failed'}
if($FixtureDirectory){& $output $FixtureDirectory}else{& $output}
if($LASTEXITCODE -ne 0){throw 'Native body capture tests failed'}
python -B (Join-Path $project '..\PoseLibrary\test_native_body_export.py')
if($LASTEXITCODE -ne 0){throw 'Native body Genesis 9 export contracts failed'}
