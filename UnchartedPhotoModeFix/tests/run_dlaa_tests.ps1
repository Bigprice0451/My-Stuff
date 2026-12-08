param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$dlaaRoot = Split-Path -Parent $PSScriptRoot
$dlaaBuild = Join-Path $dlaaRoot 'build\dlaa_tests'
$dlaaMinHook = Join-Path $dlaaRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4'
New-Item -ItemType Directory -Path $dlaaBuild -Force | Out-Null

# Use the same maintained MinHook compatibility preparation as native TAA.
# This script tests an isolated process only; it does not build/install the add-on.
$dlaaTrampoline = Join-Path $dlaaBuild 'trampoline.c'
python (Join-Path $dlaaRoot 'prepare_native_taa_minhook.py') `
    (Join-Path $dlaaMinHook 'src\trampoline.c') $dlaaTrampoline
if ($LASTEXITCODE -ne 0) { throw 'MinHook compatibility preparation failed' }
$dlaaSources = @(
    (Join-Path $dlaaMinHook 'src\buffer.c'),
    (Join-Path $dlaaMinHook 'src\hook.c'),
    $dlaaTrampoline,
    (Join-Path $dlaaMinHook 'src\hde\hde64.c')
)
$dlaaObjects = @()
foreach ($dlaaSource in $dlaaSources) {
    $dlaaObject = Join-Path $dlaaBuild (([IO.Path]::GetFileNameWithoutExtension($dlaaSource)) + '.o')
    & $Compiler -x c -std=c11 -O2 -I "$dlaaMinHook\include" -I "$dlaaMinHook\src" `
        -c $dlaaSource -o $dlaaObject
    if ($LASTEXITCODE -ne 0) { throw "DLAA test dependency compile failed: $dlaaSource" }
    $dlaaObjects += $dlaaObject
}
$dlaaPolicyTest = Join-Path $dlaaBuild 'dlaa_runtime_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'dlaa_runtime_tests.cpp') -o $dlaaPolicyTest
if ($LASTEXITCODE -ne 0) { throw 'DLAA parameter test compilation failed' }
& $dlaaPolicyTest
if ($LASTEXITCODE -ne 0) { throw 'DLAA parameter tests failed' }

$dlaaRefreshTest = Join-Path $dlaaBuild 'dlaa_refresh_runtime_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I "$dlaaMinHook\include" `
    (Join-Path $PSScriptRoot 'dlaa_refresh_runtime_tests.cpp') `
    (Join-Path $dlaaRoot 'src\dlaa_refresh_hook.S') `
    (Join-Path $PSScriptRoot 'dlaa_refresh_fixture.S') `
    @dlaaObjects -o $dlaaRefreshTest
if ($LASTEXITCODE -ne 0) { throw 'DLAA refresh test compilation failed' }
& $dlaaRefreshTest
if ($LASTEXITCODE -ne 0) { throw 'DLAA refresh tests failed' }

$dlaaHostTest = Join-Path $dlaaBuild 'dlaa_host_tests.exe'
# Only the fixture wraps EnableHook, so it can verify safe partial installation.
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    '-Wl,--wrap=MH_EnableHook' -I "$dlaaMinHook\include" `
    (Join-Path $PSScriptRoot 'dlaa_host_tests.cpp') `
    (Join-Path $dlaaRoot 'src\dlaa_refresh_hook.S') `
    (Join-Path $PSScriptRoot 'dlaa_refresh_fixture.S') `
    @dlaaObjects -o $dlaaHostTest
if ($LASTEXITCODE -ne 0) { throw 'DLAA host test compilation failed' }
foreach ($dlaaScenario in @('cold', 'late', 'startup-race', 'bad-refresh', 'partial-enable')) {
    foreach ($dlaaGame in @('ll', 'u4')) {
        & $dlaaHostTest $dlaaScenario $dlaaGame
        if ($LASTEXITCODE -ne 0) { throw "DLAA host scenario failed: $dlaaGame $dlaaScenario" }
    }
}
