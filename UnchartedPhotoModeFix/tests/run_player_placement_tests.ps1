param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$placementRoot = Split-Path -Parent $PSScriptRoot
$placementBuild = Join-Path $placementRoot 'build\player_placement_tests'
$placementMinHook = Join-Path $placementRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4'
New-Item -ItemType Directory -Path $placementBuild -Force | Out-Null
$placementObjects = @('buffer.o', 'hook.o', 'trampoline.o', 'hde64.o') | ForEach-Object {
    $placementObject = Join-Path $placementRoot "build\native_taa_tests\$_"
    if (-not (Test-Path -LiteralPath $placementObject)) { throw 'Run the existing native TAA tests first to build the guarded MinHook dependency.' }
    $placementObject
}
foreach ($placementPythonTest in @('test_native_player_placement.py', 'test_native_player_movement.py',
    'test_native_player_frozen_jobs.py', 'test_native_player_preflight.py')) {
    python -B (Join-Path $PSScriptRoot $placementPythonTest)
    if ($LASTEXITCODE -ne 0) { throw "Native placement evidence fixture failed: $placementPythonTest" }
}
python -B (Join-Path $PSScriptRoot 'export_character_transform_fixture.py') --check
if ($LASTEXITCODE -ne 0) { throw 'Character transform native/captured fixture differs' }
foreach ($placementCase in @('native_character_refresh_tests', 'native_player_placement_tests', 'native_character_refresh_install_tests')) {
    $placementOutput = Join-Path $placementBuild "$placementCase.exe"
    $placementLinks = if ($placementCase -eq 'native_character_refresh_install_tests') { @() } else { $placementObjects }
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
        -I "$placementMinHook\include" -I "$placementRoot\src" `
        (Join-Path $PSScriptRoot "$placementCase.cpp") @placementLinks -o $placementOutput
    if ($LASTEXITCODE -ne 0) { throw "Placement fixture compilation failed: $placementCase" }
    if ($placementCase -eq 'native_character_refresh_install_tests') {
        foreach ($placementFailureKind in @('create', 'queue', 'apply')) {
            foreach ($placementFailurePoint in 0..6) {
                & $placementOutput $placementFailureKind $placementFailurePoint
                if ($LASTEXITCODE -ne 0) { throw "Partial hook rollback failed: $placementFailureKind $placementFailurePoint" }
            }
        }
    } else {
        & $placementOutput
        if ($LASTEXITCODE -ne 0) { throw "Placement runtime fixture failed: $placementCase" }
    }
}
$placementPhaseTest = Join-Path $placementBuild 'native_character_refresh_tests.exe'
foreach ($placementMode in @('guard', 'publication', 'conflict')) {
    & $placementPhaseTest $placementMode
    if ($LASTEXITCODE -ne 0) { throw "Placement native hook guard failed: $placementMode" }
}
Write-Output 'PASS: all isolated placement, native phase, rejection and hook rollback fixtures. No live game was opened or changed.'
