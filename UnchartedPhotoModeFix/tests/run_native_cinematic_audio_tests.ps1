param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$stagingRoot=Split-Path -Parent $projectRoot
$testOutput=Join-Path $projectRoot 'build'
$minHookInclude=Join-Path $stagingRoot 'UnchartedChloeGear\third_party\minhook-1.3.4\include'
# build.ps1 already builds the shared adapter objects in this directory. Using
# those same objects tests the exact hook implementation linked into the add-on.
$objects=@('buffer.o','hook.o','trampoline.o','hde64.o') | ForEach-Object {
    $objectPath=Join-Path $testOutput "native_taa_tests\$_"
    if(-not (Test-Path -LiteralPath $objectPath -PathType Leaf)) { throw "Build the native TAA tests first; required hook object is missing: $objectPath" }
    $objectPath
}
foreach($name in @('native_cinematic_audio_tests','native_cinematic_audio_hook_tests')) {
    $output=Join-Path $testOutput "$name.exe"
    $linkObjects=if($name -eq 'native_cinematic_audio_hook_tests') { $objects } else { @() }
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $minHookInclude `
        (Join-Path $PSScriptRoot "$name.cpp") @linkObjects -o $output
    if($LASTEXITCODE -ne 0) { throw "$name compilation failed" }
    & $output
    if($LASTEXITCODE -ne 0) { throw "$name failed" }
}
& python -B (Join-Path $stagingRoot 'PlaybackResearch\test_native_audio_restart.py')
if($LASTEXITCODE -ne 0) { throw 'Original executable audio/TLS fixture failed' }
