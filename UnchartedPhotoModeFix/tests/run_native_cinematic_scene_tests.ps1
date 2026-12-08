param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$testDirectory=Join-Path ([IO.Path]::GetTempPath()) ('UnchartedCinematicSceneTests-'+[guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $testDirectory)
try {
    $output=Join-Path $testDirectory 'native_cinematic_scene_tests.exe'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_cinematic_scene_tests.cpp') -o $output
    if($LASTEXITCODE -ne 0){throw 'Native cinematic scene tests failed to compile.'}
    & $output
    if($LASTEXITCODE -ne 0){throw 'Native cinematic scene tests failed.'}
} finally {
    $resolved=[IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if(!$resolved.StartsWith($tempRoot,[StringComparison]::OrdinalIgnoreCase) -or
       !(Split-Path $resolved -Leaf).StartsWith('UnchartedCinematicSceneTests-')){
        throw 'Refusing cleanup outside the uniquely owned temporary test directory.'
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
