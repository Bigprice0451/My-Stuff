param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$testDirectory=Join-Path ([IO.Path]::GetTempPath()) ('UnchartedRewindCoordinatorTests-'+[guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $testDirectory)
try {
    $output=Join-Path $testDirectory 'cinematic_rewind_coordinator_tests.exe'
    $hookHeaders=Join-Path $PSScriptRoot '..\..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $hookHeaders (Join-Path $PSScriptRoot 'cinematic_rewind_coordinator_tests.cpp') -o $output
    if($LASTEXITCODE -ne 0){throw 'Cinematic rewind coordinator tests failed to compile.'}
    & $output
    if($LASTEXITCODE -ne 0){throw 'Cinematic rewind coordinator tests failed.'}
} finally {
    $resolved=[IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if(!$resolved.StartsWith($tempRoot,[StringComparison]::OrdinalIgnoreCase) -or
       !(Split-Path $resolved -Leaf).StartsWith('UnchartedRewindCoordinatorTests-')){
        throw 'Refusing cleanup outside the uniquely owned temporary test directory.'
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
