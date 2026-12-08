param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$poseRoot = Split-Path -Parent $PSScriptRoot
$poseBuild = Join-Path $poseRoot 'build\body_pose_tests'
$poseMinHook = Join-Path $poseRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4'
python -B (Join-Path $PSScriptRoot 'test_body_pose_native_copy.py')
if ($LASTEXITCODE -ne 0) { throw 'Body pose native copy or anatomical mask checks failed.' }
python -B (Join-Path $poseRoot '..\PlaybackResearch\test_native_cinematic_publication.py')
if ($LASTEXITCODE -ne 0) { throw 'Original cinematic publication lifecycle checks failed.' }
New-Item -ItemType Directory -Path $poseBuild -Force | Out-Null
# Reuse the exact existing guarded MinHook objects produced by the TAA tests.
$poseObjects = @('buffer.o', 'hook.o', 'trampoline.o', 'hde64.o') | ForEach-Object {
    $poseObject = Join-Path $poseRoot "build\native_taa_tests\$_"
    if (-not (Test-Path -LiteralPath $poseObject)) { throw 'Run run_native_taa_tests.ps1 first to build the existing guarded MinHook dependency.' }
    $poseObject
}
$poseTest = Join-Path $poseBuild 'body_pose_runtime_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I "$poseMinHook\include" -I "$poseRoot\src" (Join-Path $PSScriptRoot 'body_pose_runtime_tests.cpp') `
    @poseObjects -lbcrypt -o $poseTest
if ($LASTEXITCODE -ne 0) { throw 'Body pose test compilation failed' }
& $poseTest
if ($LASTEXITCODE -ne 0) { throw "Body pose isolated test failed: $LASTEXITCODE" }
& $poseTest --chapter2
if ($LASTEXITCODE -ne 0) { throw "Chapter 2 body pose isolated test failed: $LASTEXITCODE" }
# The host publishes all downstream consumers from this body boundary. Keep
# its exit-race fixtures in the normal build/test path, not an optional audit.
& (Join-Path $PSScriptRoot 'run_consumer_publication_tests.ps1') -Compiler $Compiler
