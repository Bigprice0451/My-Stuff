param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$shadowRoot=Split-Path -Parent $PSScriptRoot
$shadowObjects=@(& (Join-Path $shadowRoot 'Build-NativeDependencies.ps1') -Compiler $Compiler)
$shadowInclude=Join-Path $shadowRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$shadowBinary=Join-Path $shadowRoot 'build\shadow_resolution_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $shadowInclude `
    (Join-Path $PSScriptRoot 'shadow_resolution_tests.cpp') (Join-Path $PSScriptRoot 'shadow_resolution_fixture.S') `
    (Join-Path $shadowRoot 'src\native_shadow_resolution_hook.S') @shadowObjects -o $shadowBinary
if($LASTEXITCODE -ne 0){throw 'Shadow fixture compilation failed'}
& $shadowBinary
if($LASTEXITCODE -ne 0){throw 'Shadow detour fixture failed'}
foreach($shadowGuard in @('conflict') + @(0..10)) {
    & $shadowBinary $shadowGuard
    if($LASTEXITCODE -ne 0){throw "Shadow signature rejection failed: $shadowGuard"}
}

& $shadowBinary u4
if($LASTEXITCODE -ne 0){throw 'U4 shadow detour fixture failed'}
foreach($shadowGuard in @('conflict') + @(0..11)) {
    & $shadowBinary $shadowGuard u4
    if($LASTEXITCODE -ne 0){throw "U4 shadow signature rejection failed: $shadowGuard"}
}
$rangeBinary=Join-Path $shadowRoot 'build\shadow_range_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $shadowInclude `
    (Join-Path $PSScriptRoot 'shadow_range_tests.cpp') @shadowObjects -o $rangeBinary
if($LASTEXITCODE -ne 0){throw 'Shadow range fixture compilation failed'}
& $rangeBinary
if($LASTEXITCODE -ne 0){throw 'Native shadow range fixture failed'}
& $rangeBinary reject
if($LASTEXITCODE -ne 0){throw 'Native shadow range byte-guard rejection failed'}
